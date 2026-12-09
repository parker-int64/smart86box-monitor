#include "ui_runner.h"

#include <algorithm>
#include <new>
#include <array>
#include <cinttypes>
#include <cstdint>
#include <limits>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "board_display.h"
#include "dual_core_rasterizer.h"
#include "psram_allocator.h"
#include "common/example_app.h"
#include "mooncake_ui/render/compositor.h"
#include "mooncake_ui/render/frame_arena.h"
#include "mooncake_ui/render/software_rasterizer.h"
#include "mooncake_ui/render/std_allocator.h"

namespace mcui::examples {
IExampleApp& GetL1BenchmarkApp();
IExampleApp& GetL1ConfettiApp();
IExampleApp& GetL3MetersApp();
IExampleApp& GetL3SettingsApp();
IExampleApp& GetL1DynamicIslandApp();
IExampleApp& GetL1ThinkingOrbApp();
IExampleApp& GetL1M3ChatApp();
IExampleApp& GetL1CoverFlowApp();
}  // namespace mcui::examples

namespace s86 {
namespace {

using namespace mcui;
using namespace mcui::render;

const char* kTag = "ui.host";

struct AppEntry {
  const char* name;
  examples::IExampleApp& (*get)();
  /* Logical canvas. 0 = native panel size. The two asset-heavy demos are
   * designed for 320x240 / ~480 px and are upscaled by PPA instead of being
   * rasterized at 720x720 (5-7x the pixels for the same picture). */
  int16_t canvas_w;
  int16_t canvas_h;
};

constexpr AppEntry kApps[] = {
    {"l1_benchmark", examples::GetL1BenchmarkApp, 0, 0},
    {"l1_confetti", examples::GetL1ConfettiApp, 0, 0},
    {"l1_thinking_orb", examples::GetL1ThinkingOrbApp, 0, 0},
    {"l1_dynamic_island", examples::GetL1DynamicIslandApp, 0, 0},
    {"l3_meters", examples::GetL3MetersApp, 0, 0},
    {"l3_settings", examples::GetL3SettingsApp, 0, 0},
#if CONFIG_APP_UI_HEAVY_APPS
    {"l1_m3_chat", examples::GetL1M3ChatApp, 480, 480},
    {"l1_cover_flow", examples::GetL1CoverFlowApp, 320, 240},
#endif
};
constexpr std::size_t kAppCount = sizeof(kApps) / sizeof(kApps[0]);

struct Telemetry {
  uint32_t frames = 0;
  int64_t render_us = 0;
  int64_t present_us = 0;
  uint32_t dirty_pixels = 0;
  uint32_t ppa = 0;
  uint32_t cpu = 0;
  uint32_t rasterizer_splits = 0;
  int64_t draw_us = 0;
  int64_t raster_us = 0;

  void Record(const FrameStats& stats, int64_t elapsed_us, int64_t submit_us, uint32_t ppa_submits,
              uint32_t cpu_submits, int64_t draw_us, int64_t raster_us,
              uint32_t splits) {
    ++frames;
    render_us += elapsed_us - submit_us;
    present_us += submit_us;
    dirty_pixels += stats.dirty_pixels;
    ppa = ppa_submits;
    cpu = cpu_submits;
    rasterizer_splits = splits;
    this->draw_us += draw_us;
    this->raster_us += raster_us;
  }

  void Log(const char* app, int64_t elapsed_us, const BoardDisplayBackend& backend) const {
    const uint32_t divisor = frames == 0 ? 1 : frames;
    ESP_LOGI(kTag,
             "[%s] %.1f fps | render %" PRId64 " us | present %" PRId64
             " us | dirty %" PRIu32 " px | ppa %" PRIu32 " cpu %" PRIu32
             " | draw %" PRId64 " us raster %" PRId64 " us | splits %" PRIu32
             " | strips %d | free_int %u KB",
             app, frames * 1'000'000.0 / static_cast<double>(elapsed_us), render_us / divisor,
             present_us / divisor, dirty_pixels / divisor, ppa, cpu, draw_us / divisor,
             raster_us / divisor, rasterizer_splits, backend.strip_height(),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
  }
};

class Host {
 public:
  Host(BoardDisplayBackend& backend, DisplayCaps caps)
      : backend_(backend), caps_(caps) {}

  bool Init();
  void SwitchTo(std::size_t index);
  void Run();

 private:
  void FeedInput(uint32_t now_ms);
  void CreateCompositor();

  BoardDisplayBackend& backend_;
  DisplayCaps caps_;
  PsramAllocator allocator_{};
  FrameArena arena_{};
  FrameArena vector_storage_{};
  FrameArena effects_storage_{};
  DualCoreRasterizer* rasterizer_ = nullptr;  /* internal SRAM, see Init() */
  StaticDisplayList<384> current_{};
  StaticDisplayList<384> history_{};
  Compositor* compositor_ = nullptr;
  CompositorConfig config_{};
  std::size_t active_ = 0;
  int64_t switch_deadline_us_ = 0;
  render::Point touch_position_{};
  bool touched_ = false;
  bool pressed_in_corner_ = false;
  std::array<bool, kAppCount> thumbed_{};
  std::array<bool, kAppCount> initialized_{};
  int64_t app_start_us_ = 0;
  uint32_t frames_since_switch_ = 0;
  int64_t press_start_us_ = 0;
};

bool Host::Init()
{
  /* Per-draw state and the cache-line separated atomics both cores spin on:
   * this object must not live in PSRAM. */
  void* raster_mem = heap_caps_aligned_alloc(128, sizeof(DualCoreRasterizer),
                                             MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  if (raster_mem == nullptr) {
    ESP_LOGE(kTag, "no internal RAM for the rasterizer");
    return false;
  }
  rasterizer_ = new (raster_mem) DualCoreRasterizer();
  ESP_LOGI(kTag, "rasterizer in internal SRAM: %u bytes", (unsigned)sizeof(DualCoreRasterizer));
#if CONFIG_APP_UI_DUAL_CORE
  if (!rasterizer_->Init(kTag)) {
    ESP_LOGW(kTag, "CPU1 worker unavailable, rasterizing on one core");
  }
#else
  ESP_LOGI(kTag, "dual-core rasterization disabled by config (single core)");
#endif
  /* Only DMA targets stay in internal SRAM; every scratch arena is PSRAM. */
  constexpr MemoryDomain kArenaDomain = MemoryDomain::kPsramPreferred;
  if (arena_.Init(allocator_, 96 * 1024, alignof(std::max_align_t), kArenaDomain) !=
      RenderStatus::kOk) {
    ESP_LOGE(kTag, "frame arena allocation failed");
    return false;
  }
#if MCUI_RENDER_VECTOR
  constexpr std::size_t kVectorBytes = 64 * 1024;
  constexpr MemoryDomain kScratchDomain = MemoryDomain::kPsramPreferred;
  if (vector_storage_.Init(allocator_, kVectorBytes, alignof(std::max_align_t),
                           kScratchDomain) != RenderStatus::kOk) {
    ESP_LOGE(kTag, "vector scratch allocation failed");
    return false;
  }
  rasterizer_->Primary().SetVectorScratch({vector_storage_.AllocRaw(kVectorBytes), kVectorBytes});
#endif

  CompositorConfig config{};
#if MCUI_RENDER_EFFECTS
  constexpr std::size_t kEffectsBytes = 192 * 1024;
  if (effects_storage_.Init(allocator_, kEffectsBytes, alignof(std::max_align_t),
                            kScratchDomain) != RenderStatus::kOk) {
    ESP_LOGE(kTag, "effects scratch allocation failed");
    return false;
  }
  config.effects_scratch = {effects_storage_.AllocRaw(kEffectsBytes), kEffectsBytes};
#endif
  config.mode = RenderMode::kPartialStrip;
  config_ = config;
  return true;
}

void Host::CreateCompositor()
{
  delete compositor_;
  CompositorConfig config = config_;
  config.primary_surface = backend_.PrimaryStripSurface();
  config.secondary_surface = backend_.SecondaryStripSurface();
  config.prev_cmd_storage = history_.List().MutableData();
  config.prev_cmd_capacity = history_.List().Capacity();
  config.dirty_config.full_frame_threshold_percent = 85;
  compositor_ = new Compositor(backend_, *rasterizer_, config);
  compositor_->InvalidateAll();
  history_.List().Clear();
}

void Host::SwitchTo(std::size_t index)
{
  if (index >= kAppCount) {
    index = 0;
  }
  if (compositor_ != nullptr && index != active_) {
    compositor_->InvalidateAll();
    history_.List().Clear();
  }
  active_ = index;
  auto& app = kApps[active_].get();
  const AppEntry& entry = kApps[active_];
  const int16_t canvas_w = entry.canvas_w > 0 ? entry.canvas_w : 720;
  const int16_t canvas_h = entry.canvas_h > 0 ? entry.canvas_h : 720;
  if (!backend_.ConfigureCanvas(canvas_w, canvas_h, 0x0000)) {
    ESP_LOGE(kTag, "canvas %dx%d rejected by the backend", canvas_w, canvas_h);
  }
  caps_ = backend_.Caps();
  CreateCompositor();
  const int64_t switch_start = esp_timer_get_time();
  int64_t shutdown_us = 0;
  int64_t init_us = 0;
  const int64_t heap_before = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
  /* Apps stay resident after their first activation: re-running Init() on every
   * visit costs 6-12 s on the heavy demos and shows up as a frozen screen. */
  if (!initialized_[active_]) {
    if (!app.Init({.caps = caps_, .allocator = &allocator_})) {
      ESP_LOGE(kTag, "app init failed: %s", app.Name());
    }
    initialized_[active_] = true;
    init_us = esp_timer_get_time() - switch_start;
  }
  app_start_us_ = esp_timer_get_time();
  ESP_LOGI(kTag, "switch %s: shutdown %d ms, init %d ms, psram %d KB -> %d KB", app.Name(),
           (int)(shutdown_us / 1000), (int)(init_us / 1000), (int)(heap_before / 1024),
           (int)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
  frames_since_switch_ = 0;
  switch_deadline_us_ = app_start_us_ + (int64_t)CONFIG_APP_UI_AUTO_CYCLE_MS * 1000;
  ESP_LOGI(kTag, "active app %u/%u: %s (%dx%d)", (unsigned)(active_ + 1), (unsigned)kAppCount,
           app.Name(), caps_.width, caps_.height);
}

void Host::FeedInput(uint32_t now_ms)
{
  Point point;
  const bool down = backend_.ReadTouch(point);
  if (down && (!touched_ || point.x != touch_position_.x || point.y != touch_position_.y)) {
    const auto type = touched_ ? core::InputEventType::kPointerMove : core::InputEventType::kPointerDown;
    kApps[active_].get().OnInput({.type = type, .timestamp_ms = now_ms, .pos = point});
    if (!touched_) {
      press_start_us_ = esp_timer_get_time();
      pressed_in_corner_ = point.x < 96 && point.y < 96;
    }
    touch_position_ = point;
  } else if (!down && touched_) {
    kApps[active_].get().OnInput(
        {.type = core::InputEventType::kPointerUp, .timestamp_ms = now_ms, .pos = touch_position_});
    const int64_t held_ms = (esp_timer_get_time() - press_start_us_) / 1000;
    /* top-left corner: tap to advance, long press to go back */
    if (pressed_in_corner_ && touch_position_.x < 96 && touch_position_.y < 96) {
      SwitchTo(held_ms > 1200 ? (active_ + kAppCount - 1) % kAppCount : (active_ + 1) % kAppCount);
    }
  }
  touched_ = down;
}

void Host::Run()
{
  int64_t telemetry_start = esp_timer_get_time();
  uint32_t last_ms = static_cast<uint32_t>(telemetry_start / 1000);
  uint32_t last_touch_ms = last_ms;
  uint32_t last_yield_ms = last_ms;
  Telemetry telemetry;

  for (;;) {
    const auto now_ms = static_cast<uint32_t>(esp_timer_get_time() / 1000);
    if (now_ms - last_touch_ms >= 8) {
      last_touch_ms = now_ms;
      FeedInput(now_ms);
    }

    auto& app = kApps[active_].get();
    app.Update(now_ms - last_ms, now_ms);
    last_ms = now_ms;

    if (CONFIG_APP_UI_AUTO_CYCLE_MS > 0 && esp_timer_get_time() >= switch_deadline_us_ &&
        !touched_) {
      SwitchTo((active_ + 1) % kAppCount);
      continue;
    }

    bool rendered_frame = false;
    if (app.NeedsRedraw()) {
      const int64_t start_us = esp_timer_get_time();
      const int64_t draw_start = esp_timer_get_time();
      Canvas canvas(current_.List(), {0, 0, caps_.width, caps_.height}, &arena_);
      app.Render(canvas);
      const int64_t draw_us = esp_timer_get_time() - draw_start;
      const auto stats = compositor_->RenderFrameSwap(current_.List());
      arena_.Reset();
      const int64_t elapsed_us = esp_timer_get_time() - start_us;
      if (!backend_.present_ok()) {
        ESP_LOGE(kTag, "display submission failed");
        break;
      }
      const auto status = stats.status;
      if (status != RenderStatus::kOk && status != RenderStatus::kIdle) {
        /* Log and keep going: a single rejected frame must not kill the UI. */
        ESP_LOGE(kTag, "render failed: %d (%ux%u strips %dx%d)", static_cast<int>(status),
                 (unsigned)caps_.width, (unsigned)caps_.height, backend_.strip_width(),
                 backend_.strip_height());
        vTaskDelay(pdMS_TO_TICKS(50));
      }
      int64_t submit_us = 0;
      if (status == RenderStatus::kOk) {
        frames_since_switch_++;
        if (frames_since_switch_ == 1) {
          ESP_LOGI(kTag, "%s first frame: %d ms (dirty %u px, %u bands)", app.Name(),
                   (int)(elapsed_us / 1000), (unsigned)stats.dirty_pixels,
                   (unsigned)stats.dirty_rect_count);
        }
      }
      if (status == RenderStatus::kOk) {
        rendered_frame = true;
        submit_us = backend_.present_us();
        telemetry.Record(stats, elapsed_us, submit_us, backend_.ppa_submits(),
                         backend_.cpu_submits(), draw_us, elapsed_us - submit_us - draw_us,
                         rasterizer_ != nullptr ? rasterizer_->splits() : 0);
      }
      constexpr uint32_t kMaxFrameUs = std::numeric_limits<uint32_t>::max();
      const auto frame_us = static_cast<uint32_t>(std::clamp<int64_t>(elapsed_us, 0, kMaxFrameUs));
      const auto present_us = static_cast<uint32_t>(std::clamp<int64_t>(submit_us, 0, kMaxFrameUs));
      const uint32_t render_us = frame_us >= present_us ? frame_us - present_us : 0;
      app.OnFrameComplete({stats, render_us, present_us, frame_us});
    }

    const int64_t now_us = esp_timer_get_time();
    /* Sample the glass ~1.5 s into the app so the thumbnail shows the running
     * scene instead of the very first clear; idle apps keep their last frame. */
    if (!thumbed_[active_] && frames_since_switch_ > 0 &&
        now_us - app_start_us_ >= 1'500'000) {
      thumbed_[active_] = true;
      ESP_LOGI(kTag, "%s on glass (1.5 s in):", app.Name());
      backend_.DumpThumbnail();
    }
    if (now_us - telemetry_start >= 2'000'000) {
      telemetry.Log(app.Name(), now_us - telemetry_start, backend_);
      telemetry_start = now_us;
      telemetry = {};
    }
    const uint32_t post_ms = static_cast<uint32_t>(now_us / 1000);
    if (!rendered_frame || post_ms - last_yield_ms >= 25) {
      last_yield_ms = post_ms;
      vTaskDelay(1);
    }
  }
}

}  // namespace

BoardDisplayBackend& Backend()
{
  static BoardDisplayBackend backend;
  return backend;
}

void HostTask(void*)
{
  BoardDisplayBackend& backend = Backend();
  if (!backend.Init()) {
    ESP_LOGE(kTag, "display backend init failed");
    vTaskDelete(nullptr);
    return;
  }
  /* Host owns two 384-command display lists (~60 KB); keep it off the task stack. */
  heap_caps_print_heap_info(MALLOC_CAP_INTERNAL);
  auto* host = new Host(backend, backend.Caps());
  if (!host->Init()) {
    ESP_LOGE(kTag, "host init failed");
    delete host;
    vTaskDelete(nullptr);
    return;
  }
  host->SwitchTo(0);
  host->Run();
  /* Run() only returns on a fatal display error; keep the task well defined. */
  vTaskDelete(nullptr);
}

extern "C" void s86_ui_task(void* arg) { HostTask(arg); }

}  // namespace s86

extern "C" esp_err_t ui_prepare_display(void)
{
  return s86::Backend().Init() ? ESP_OK : ESP_FAIL;
}

/* UI runs on CPU0, the raster worker owns CPU1. */
extern "C" esp_err_t ui_start(void)
{
  BaseType_t ok = xTaskCreatePinnedToCore(s86::s86_ui_task, "ui", 24576, nullptr, 6, nullptr, 0);
  return ok == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}

extern "C" void ui_next_scene(void) {}

extern "C" void ui_previous_scene(void) {}
