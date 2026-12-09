#include "board_display.h"

#include <algorithm>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <cinttypes>
#include <cstdio>

#include "esp_cache.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_private/esp_cache_private.h"
#include "esp_timer.h"

#include "app_board.h"
#include "display.h"
#include "touch.h"

namespace s86 {

using mcui::render::DisplayCaps;
using mcui::render::PixelFormat;
using mcui::render::Point;
using mcui::render::Rect;
using mcui::render::Surface;

static const char* TAG = "ui.display";

BoardDisplayBackend::~BoardDisplayBackend()
{
    DrainPpa();
    if (DisablePpa()) {
        for (auto*& buf : strip_buffers_) {
            heap_caps_free(buf);
            buf = nullptr;
        }
    }
}

bool BoardDisplayBackend::Init()
{
    if (initialized_) {
        return present_ok_;
    }
    scanout_buffer_ = display_framebuffer();
    frame_bytes_ = display_framebuffer_bytes();
    width_ = BOARD_LCD_H_RES;
    height_ = BOARD_LCD_V_RES;
    if (scanout_buffer_ == nullptr || width_ <= 0 || height_ <= 0 ||
        frame_bytes_ < (std::size_t)width_ * height_ * sizeof(uint16_t)) {
        ESP_LOGE(TAG, "invalid DPI scanout buffer (%p, %u bytes)", (void*)scanout_buffer_,
                 (unsigned)frame_bytes_);
        return false;
    }
    std::memset(scanout_buffer_, 0, frame_bytes_);
    if (!SyncScanoutRows(0, height_)) {
        return false;
    }

    for (std::size_t i = 0; i < strip_sem_.size(); ++i) {
        strip_sem_[i] = xSemaphoreCreateBinaryStatic(&strip_sem_storage_[i]);
    }

    InitPpa();
    /* Strips live for the whole boot: 720 wide x 24 rows, reused by every
     * canvas size (the compositor packs narrower canvases into them). */
    canvas_ = {width_, height_, 1, 0, 0};
    if (!AllocateStripBuffers()) {
        return false;
    }
    if (!ConfigureCanvas(width_, height_, 0x0000)) {
        return false;
    }
    initialized_ = true;
    ESP_LOGI(TAG,
             "DPI %dx%d ready, 2x %dx%d %s strips (%u B each), scanout %s, free_int %u KB",
             width_, height_, width_, strip_height_, strips_in_internal_ram_ ? "SRAM" : "PSRAM",
             (unsigned)strip_bytes_, ppa_client_ != nullptr ? "PPA SRM" : "CPU",
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA) / 1024));
    return true;
}

DisplayCaps BoardDisplayBackend::Caps() const
{
    const int16_t w = canvas_.width > 0 ? canvas_.width : width_;
    const int16_t h = canvas_.height > 0 ? canvas_.height : height_;
    if (ppa_client_ == nullptr) {
        return {w, h, 1, 1, PixelFormat::kRgb565, nullptr};
    }
    return {w, h, kPpaAlignment, 1, PixelFormat::kRgb565, nullptr};
}

bool BoardDisplayBackend::ConfigureCanvas(int16_t logical_w, int16_t logical_h,
                                          uint16_t letterbox_rgb565)
{
    if (logical_w <= 0 || logical_h <= 0 || logical_w > width_ || logical_h > height_) {
        return false;
    }
    DrainPpa();

    int16_t scale = std::min<int16_t>(width_ / logical_w, height_ / logical_h);
    if (scale < 1) {
        scale = 1;
    }
    canvas_.width = logical_w;
    canvas_.height = logical_h;
    canvas_.scale = scale;
    canvas_.offset_x = static_cast<int16_t>((width_ - logical_w * scale) / 2);
    canvas_.offset_y = static_cast<int16_t>((height_ - logical_h * scale) / 2);

    /* Strips are allocated once for the largest canvas (panel width x 24 rows)
     * and reused: the compositor packs any narrower canvas into the buffer, and
     * reallocating on every switch makes the internal-RAM fit a lottery
     * (it once landed on 64 rows, which is the slow configuration). */

    /* Letterbox first: the app only paints inside its own canvas. */
    for (std::size_t i = 0; i < frame_bytes_ / 2; i++) {
        scanout_buffer_[i] = letterbox_rgb565;
    }
    if (!SyncScanoutRows(0, height_)) {
        return false;
    }

    ESP_LOGI(TAG, "canvas %dx%d -> x%d at (%d,%d), strips %dx%d, %u B each", canvas_.width,
             canvas_.height, canvas_.scale, canvas_.offset_x, canvas_.offset_y, canvas_.width,
             strip_height_, (unsigned)strip_bytes_);
    return true;
}

Surface BoardDisplayBackend::PrimaryStripSurface() const { return MakeStripSurface(0); }

Surface BoardDisplayBackend::SecondaryStripSurface() const { return MakeStripSurface(1); }

bool BoardDisplayBackend::has_touch() const { return true; }

bool BoardDisplayBackend::ReadTouch(Point& point)
{
    touch_state_t state = {};
    if (touch_read(&state) != ESP_OK || state.points == 0) {
        return false;
    }
    const int scale = canvas_.scale > 0 ? canvas_.scale : 1;
    const int lx = (static_cast<int>(state.x) - canvas_.offset_x) / scale;
    const int ly = (static_cast<int>(state.y) - canvas_.offset_y) / scale;
    const int16_t max_x = (canvas_.width > 0 ? canvas_.width : width_) - 1;
    const int16_t max_y = (canvas_.height > 0 ? canvas_.height : height_) - 1;
    point = {static_cast<int16_t>(std::clamp<int>(lx, 0, max_x)),
             static_cast<int16_t>(std::clamp<int>(ly, 0, max_y))};
    return true;
}

void BoardDisplayBackend::BeginFrame(const Rect&) { present_us_ = 0; }

void BoardDisplayBackend::WaitSurfaceReady(const Surface& surface)
{
    const int slot = SlotIndex(surface);
    if (slot >= 0) {
        WaitSlot(slot);
    }
}

void BoardDisplayBackend::Present(const Rect& area, const Surface& src)
{
    if (!present_ok_ || area.Empty()) {
        return;
    }
    const int64_t start_us = esp_timer_get_time();
    const int slot = SlotIndex(src);
    if (slot >= 0) {
        WaitSlot(slot);
    }

    if (ppa_client_ != nullptr && slot >= 0 &&
        src.EffectiveStrideBytes() == static_cast<int32_t>(area.width) * 2) {
        const esp_err_t result = SubmitPpaAsync(area, src, slot);
        if (result == ESP_OK) {
            strip_in_flight_[slot] = true;
            ppa_submits_++;
            present_us_ += esp_timer_get_time() - start_us;
            return;
        }
        ESP_LOGW(TAG, "PPA submit failed: %s, falling back to CPU copy", esp_err_to_name(result));
        DrainPpa();
        if (!DisablePpa()) {
            present_ok_ = false;
            present_us_ += esp_timer_get_time() - start_us;
            return;
        }
    }

    if (!SubmitCpu(area, src)) {
        present_ok_ = false;
    } else {
        cpu_submits_++;
    }
    present_us_ += esp_timer_get_time() - start_us;
}

void BoardDisplayBackend::EndFrame() { DrainPpa(); }

void BoardDisplayBackend::DumpThumbnail()
{
    DrainPpa();
    if (esp_cache_msync(scanout_buffer_, frame_bytes_, ESP_CACHE_MSYNC_FLAG_DIR_M2C) != ESP_OK) {
        ESP_LOGE(TAG, "thumbnail readback failed");
        return;
    }

    static const char* kRamp = " .:-=+*#%@";
    constexpr int kCols = 32;
    constexpr int kRows = 16;
    const int cell_w = width_ / kCols;
    const int cell_h = height_ / kRows;
    uint32_t hash = 2166136261u;
    char line[kCols + 1];
    for (int row = 0; row < kRows; row++) {
        for (int col = 0; col < kCols; col++) {
            uint32_t luma = 0;
            uint32_t count = 0;
            for (int y = row * cell_h; y < (row + 1) * cell_h; y += 3) {
                const uint16_t* pixels = scanout_buffer_ + (std::size_t)y * width_ + col * cell_w;
                for (int x = 0; x < cell_w; x += 3) {
                    const uint16_t c = pixels[x];
                    const uint32_t r = (c >> 11) & 0x1F;
                    const uint32_t g = (c >> 5) & 0x3F;
                    const uint32_t b = c & 0x1F;
                    /* 5/6/5 -> luma 0..537 (weighted, unscaled) */
                    luma += r * 26 + g * 51 + b * 9;
                    count++;
                }
            }
            const uint32_t value = count ? luma / count : 0;
            line[col] = kRamp[std::min<uint32_t>(9, value * 10 / 4299)];
            hash = (hash ^ (value & 0xFF)) * 16777619u;
        }
        line[kCols] = '\0';
        ESP_LOGI(TAG, "|%s|", line);
    }
    ESP_LOGI(TAG, "thumbnail hash %08" PRIx32, hash);

    /* Row profile: average RGB565 per sampled row. Horizontal stripes, tearing
     * bands and stale scanlines show up here even when the 32x16 thumbnail
     * averages them away. */
    char profile[512];
    int offset = 0;
    constexpr int kProfileRows = 36;
    for (int i = 0; i < kProfileRows; i++) {
        const int y = (height_ - 1) * i / (kProfileRows - 1);
        const uint16_t* row = scanout_buffer_ + (std::size_t)y * width_;
        uint32_t r = 0;
        uint32_t g = 0;
        uint32_t b = 0;
        for (int x = 0; x < width_; x += 7) {
            r += (row[x] >> 11) & 0x1F;
            g += (row[x] >> 5) & 0x3F;
            b += row[x] & 0x1F;
        }
        const uint32_t n = (width_ + 6) / 7;
        const uint32_t packed = (((r / n) & 0x1F) << 11) | (((g / n) & 0x3F) << 5) | ((b / n) & 0x1F);
        offset += snprintf(profile + offset, sizeof(profile) - offset, "%04x ", (unsigned)packed);
        if (offset > (int)sizeof(profile) - 16) {
            break;
        }
    }
    ESP_LOGI(TAG, "row profile (y=0..719): %s", profile);
    if (esp_cache_msync(scanout_buffer_, frame_bytes_, ESP_CACHE_MSYNC_FLAG_DIR_C2M) != ESP_OK) {
        ESP_LOGE(TAG, "thumbnail writeback failed");
    }
}

bool IRAM_ATTR BoardDisplayBackend::OnPpaTransDone(ppa_client_handle_t, ppa_event_data_t*,
                                                   void* user_data)
{
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(static_cast<SemaphoreHandle_t>(user_data), &woken);
    return woken == pdTRUE;
}

Surface BoardDisplayBackend::MakeStripSurface(int slot) const
{
    return Surface::FromBytes(strip_buffers_[slot], width_, strip_height_,
                              static_cast<int32_t>(width_) * 2, PixelFormat::kRgb565);
}

int BoardDisplayBackend::SlotIndex(const Surface& surface) const
{
    const void* data = surface.BytesData();
    if (data == strip_buffers_[0]) {
        return 0;
    }
    if (data == strip_buffers_[1]) {
        return 1;
    }
    return -1;
}

bool BoardDisplayBackend::AllocateStripBuffers()
{
    for (auto*& buf : strip_buffers_) {
        heap_caps_free(buf);
        buf = nullptr;
    }
    /* Measured on this board: 24 rows (34.5 KB) is the sweet spot. 32 rows
     * (46 KB) is ~4x slower end to end, 16 rows is ~5% slower than 24. */
    constexpr std::array<int16_t, 2> kCandidateHeights = {24, 16};
    const std::size_t free_internal = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    const int16_t canvas_h = height_;
    for (int16_t candidate : kCandidateHeights) {
        const int16_t rows = std::min(candidate, canvas_h);
        const std::size_t raw_bytes = static_cast<std::size_t>(width_) * rows * sizeof(uint16_t);
        const std::size_t aligned_bytes = (raw_bytes + kStripAlignBytes - 1) & ~(kStripAlignBytes - 1);
        if (aligned_bytes * 2 + kMinFreeInternalAfterStrips > free_internal) {
            continue;
        }
        auto* a = static_cast<uint16_t*>(heap_caps_aligned_alloc(
            kStripAlignBytes, aligned_bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT));
        auto* b = static_cast<uint16_t*>(heap_caps_aligned_alloc(
            kStripAlignBytes, aligned_bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT));
        if (a != nullptr && b != nullptr) {
            strip_buffers_ = {a, b};
            strip_height_ = rows;
            strip_width_ = width_;
            strip_bytes_ = aligned_bytes;
            strips_in_internal_ram_ = true;
            return true;
        }
        heap_caps_free(a);
        heap_caps_free(b);
    }

    const int16_t fallback_rows = std::min<int16_t>(64, canvas_h);
    const std::size_t raw_bytes = static_cast<std::size_t>(width_) * fallback_rows * sizeof(uint16_t);
    const std::size_t aligned_bytes = (raw_bytes + kStripAlignBytes - 1) & ~(kStripAlignBytes - 1);
    auto* a = static_cast<uint16_t*>(
        heap_caps_aligned_alloc(kStripAlignBytes, aligned_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    auto* b = static_cast<uint16_t*>(
        heap_caps_aligned_alloc(kStripAlignBytes, aligned_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (a == nullptr || b == nullptr) {
        heap_caps_free(a);
        heap_caps_free(b);
        ESP_LOGE(TAG, "strip buffer allocation failed (%u bytes x2)", (unsigned)aligned_bytes);
        return false;
    }
    strip_buffers_ = {a, b};
    strip_height_ = fallback_rows;
    strip_width_ = width_;
    strip_bytes_ = aligned_bytes;
    strips_in_internal_ram_ = false;
    return true;
}

bool BoardDisplayBackend::InitPpa()
{
    std::size_t alignment = 0;
    if (width_ % kPpaAlignment != 0 || height_ % kPpaAlignment != 0 ||
        esp_cache_get_alignment(MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA, &alignment) != ESP_OK ||
        alignment == 0 ||
        reinterpret_cast<std::uintptr_t>(scanout_buffer_) % alignment != 0 ||
        frame_bytes_ % alignment != 0) {
        ESP_LOGW(TAG, "DPI scanout does not meet PPA requirements, using CPU copy");
        return false;
    }

    ppa_client_config_t config = {};
    config.oper_type = PPA_OPERATION_SRM;
    config.max_pending_trans_num = 2;
    config.data_burst_length = PPA_DATA_BURST_LENGTH_64;
    const esp_err_t result = ppa_register_client(&config, &ppa_client_);
    if (result != ESP_OK) {
        ESP_LOGW(TAG, "PPA registration failed: %s, using CPU copy", esp_err_to_name(result));
        ppa_client_ = nullptr;
        return false;
    }
    ppa_event_callbacks_t cbs = {};
    cbs.on_trans_done = &BoardDisplayBackend::OnPpaTransDone;
    const esp_err_t cb_result = ppa_client_register_event_callbacks(ppa_client_, &cbs);
    if (cb_result != ESP_OK) {
        ESP_LOGW(TAG, "PPA callback registration failed: %s, using CPU copy",
                 esp_err_to_name(cb_result));
        DisablePpa();
        return false;
    }
    return true;
}

bool BoardDisplayBackend::DisablePpa()
{
    if (ppa_client_ == nullptr) {
        return true;
    }
    const esp_err_t result = ppa_unregister_client(ppa_client_);
    if (result != ESP_OK) {
        ESP_LOGE(TAG, "PPA unregister failed: %s", esp_err_to_name(result));
        return false;
    }
    ppa_client_ = nullptr;
    return true;
}

/* Compositor reuses the strip buffer the moment Present() returns, and the
 * semaphores live inside this object: never leave a transaction in flight. */
void BoardDisplayBackend::WaitSlot(int slot)
{
    if (!strip_in_flight_[slot]) {
        return;
    }
    const int64_t wait_start = esp_timer_get_time();
    uint32_t waited_ms = 0;
    while (xSemaphoreTake(strip_sem_[slot], pdMS_TO_TICKS(kPpaWaitLogIntervalMs)) != pdTRUE) {
        waited_ms += kPpaWaitLogIntervalMs;
        if (waited_ms >= kPpaFatalTimeoutMs) {
            ESP_LOGE(TAG, "PPA strip hung for %" PRIu32 " ms (slot=%d)", waited_ms, slot);
            std::abort();
        }
        ESP_LOGW(TAG, "PPA strip wait pending %" PRIu32 " ms (slot=%d)", waited_ms, slot);
    }
    strip_in_flight_[slot] = false;
    present_us_ += esp_timer_get_time() - wait_start;
}

void BoardDisplayBackend::DrainPpa()
{
    WaitSlot(0);
    WaitSlot(1);
}

bool BoardDisplayBackend::SyncScanoutRows(int top, int bottom) const
{
    const std::size_t row_bytes = static_cast<std::size_t>(width_) * sizeof(uint16_t);
    auto* scanout = reinterpret_cast<uint8_t*>(scanout_buffer_);
    constexpr auto kSyncFlags = ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED;
    const esp_err_t result =
        esp_cache_msync(scanout + top * row_bytes, (bottom - top) * row_bytes, kSyncFlags);
    if (result != ESP_OK) {
        ESP_LOGE(TAG, "DPI cache sync failed: %s", esp_err_to_name(result));
    }
    return result == ESP_OK;
}

esp_err_t BoardDisplayBackend::SubmitPpaAsync(const Rect& area, const Surface& src, int slot) const
{
    ppa_srm_oper_config_t config = {};
    config.in.buffer = src.BytesData();
    config.in.pic_w = static_cast<uint32_t>(area.width);
    config.in.pic_h = static_cast<uint32_t>(area.height);
    config.in.block_w = static_cast<uint32_t>(area.width);
    config.in.block_h = static_cast<uint32_t>(area.height);
    config.in.block_offset_x = 0;
    config.in.block_offset_y = 0;
    config.in.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
    config.out.buffer = scanout_buffer_;
    config.out.buffer_size = static_cast<uint32_t>(frame_bytes_);
    config.out.pic_w = static_cast<uint32_t>(width_);
    config.out.pic_h = static_cast<uint32_t>(height_);
    config.out.block_offset_x =
        static_cast<uint32_t>(canvas_.offset_x + area.x * canvas_.scale);
    config.out.block_offset_y =
        static_cast<uint32_t>(canvas_.offset_y + area.y * canvas_.scale);
    config.out.srm_cm = PPA_SRM_COLOR_MODE_RGB565;
    config.rotation_angle = PPA_SRM_ROTATION_ANGLE_0;
    config.scale_x = canvas_.scale;
    config.scale_y = canvas_.scale;
    config.alpha_update_mode = PPA_ALPHA_NO_CHANGE;
    config.mode = PPA_TRANS_MODE_NON_BLOCKING;
    config.user_data = strip_sem_[slot];
    return ppa_do_scale_rotate_mirror(ppa_client_, &config);
}

bool BoardDisplayBackend::SubmitCpu(const Rect& area, const Surface& src) const
{
    const int scale = canvas_.scale > 0 ? canvas_.scale : 1;
    for (int y = 0; y < area.height; ++y) {
        const auto* row = reinterpret_cast<const uint16_t*>(src.RowBytes(y));
        if (row == nullptr) {
            return false;
        }
        for (int dy = 0; dy < scale; ++dy) {
            uint16_t* out = scanout_buffer_ +
                            (std::size_t)(canvas_.offset_y + (area.y + y) * scale + dy) * width_ +
                            canvas_.offset_x + area.x * scale;
            for (int x = 0; x < area.width; ++x) {
                const uint16_t color = row[x];
                for (int dx = 0; dx < scale; ++dx) {
                    out[x * scale + dx] = color;
                }
            }
        }
    }
    return SyncScanoutRows(canvas_.offset_y + area.y * scale,
                           canvas_.offset_y + area.Bottom() * scale);
}

}  // namespace s86
