#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "driver/ppa.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "mooncake_ui/render/display_backend.h"

namespace s86 {

/* 720x720 ST7703 host backend.
 *
 * The DPI scanout buffer lives in PSRAM (allocated by esp_lcd). MooncakeUI runs
 * Compositor in RenderMode::kPartialStrip against two 720x64 RGB565 ping-pong
 * strips in internal SRAM; every finished strip is pushed to the scanout buffer
 * by PPA SRM in non-blocking mode while the CPU rasterizes the next strip.
 */
class BoardDisplayBackend final : public mcui::render::IDisplayBackend {
 public:
  BoardDisplayBackend() = default;
  BoardDisplayBackend(const BoardDisplayBackend&) = delete;
  BoardDisplayBackend& operator=(const BoardDisplayBackend&) = delete;

  ~BoardDisplayBackend() override;

  /* Idempotent: called once early from app_main (while internal SRAM is still
   * unfragmented) and again from the UI task. */
  bool Init();

  /* Run the compositor on a smaller logical canvas and let PPA upscale it into
   * the panel. Heavy demos are designed for 320x240 / ~480 px canvases; drawing
   * them at 720x720 costs 5-7x the pixels for the same visual result. */
  struct CanvasGeometry {
    int16_t width = 0;
    int16_t height = 0;
    int16_t scale = 1;
    int16_t offset_x = 0;
    int16_t offset_y = 0;
  };
  bool ConfigureCanvas(int16_t logical_w, int16_t logical_h, uint16_t letterbox_rgb565);
  const CanvasGeometry& canvas() const { return canvas_; }

  mcui::render::DisplayCaps Caps() const override;
  mcui::render::Surface PrimaryStripSurface() const;
  mcui::render::Surface SecondaryStripSurface() const;

  bool has_touch() const;
  bool ReadTouch(mcui::render::Point& point);

  /* Reads the scanout buffer back on the CPU side and prints a 32x16 ASCII
   * luminance thumbnail plus a pixel hash: textual proof of what is on glass. */
  void DumpThumbnail();

  int64_t present_us() const { return present_us_; }
  uint32_t ppa_submits() const { return ppa_submits_; }
  uint32_t cpu_submits() const { return cpu_submits_; }
  int16_t strip_height() const { return strip_height_; }
  int16_t strip_width() const { return strip_width_; }
  bool present_ok() const { return present_ok_; }

  void BeginFrame(const mcui::render::Rect& dirty) override;
  void WaitSurfaceReady(const mcui::render::Surface& surface) override;
  void Present(const mcui::render::Rect& area, const mcui::render::Surface& src) override;
  void EndFrame() override;

 private:
  static constexpr uint8_t kPpaAlignment = 16;
  static constexpr std::size_t kStripAlignBytes = 128;
  static constexpr std::size_t kMinFreeInternalAfterStrips = 32 * 1024;
  static constexpr uint32_t kPpaWaitLogIntervalMs = 500;
  static constexpr uint32_t kPpaFatalTimeoutMs = 5000;

  static bool IRAM_ATTR OnPpaTransDone(ppa_client_handle_t, ppa_event_data_t*, void* user_data);

  mcui::render::Surface MakeStripSurface(int slot) const;
  int SlotIndex(const mcui::render::Surface& surface) const;
  bool AllocateStripBuffers();
  bool InitPpa();
  bool DisablePpa();
  void WaitSlot(int slot);
  void DrainPpa();
  bool SyncScanoutRows(int top, int bottom) const;
  esp_err_t SubmitPpaAsync(const mcui::render::Rect& area, const mcui::render::Surface& src,
                           int slot) const;
  bool SubmitCpu(const mcui::render::Rect& area, const mcui::render::Surface& src) const;

  ppa_client_handle_t ppa_client_ = nullptr;
  std::array<uint16_t*, 2> strip_buffers_{};
  std::array<StaticSemaphore_t, 2> strip_sem_storage_{};
  std::array<SemaphoreHandle_t, 2> strip_sem_{};
  std::array<bool, 2> strip_in_flight_{};
  uint16_t* scanout_buffer_ = nullptr;
  std::size_t frame_bytes_ = 0;
  std::size_t strip_bytes_ = 0;
  int64_t present_us_ = 0;
  CanvasGeometry canvas_{};
  int16_t width_ = 0;
  int16_t height_ = 0;
  int16_t strip_height_ = 0;
  int16_t strip_width_ = 0;
  bool strips_in_internal_ram_ = false;
  bool present_ok_ = true;
  bool initialized_ = false;
  uint32_t ppa_submits_ = 0;
  uint32_t cpu_submits_ = 0;
};

}  // namespace s86
