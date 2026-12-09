#pragma once

#include <atomic>
#include <cstdint>

#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "mooncake_ui/render/software_rasterizer.h"

namespace s86 {

namespace render = mcui::render;

/* Two SoftwareRasterizer instances: the caller's task keeps the top/left half of
 * each large primitive, a worker pinned to CPU1 draws the other half. ESP32-P4
 * L1 data cache is coherent between the cores, so no extra cache maintenance is
 * needed on the shared strip buffer. */
class DualCoreRasterizer final : public render::IRasterizer {
 public:
  DualCoreRasterizer() = default;
  DualCoreRasterizer(const DualCoreRasterizer&) = delete;
  DualCoreRasterizer& operator=(const DualCoreRasterizer&) = delete;

  ~DualCoreRasterizer() override { Shutdown(); }

  bool Init(const char* log_tag) {
    if (worker_task_ != nullptr) {
      return true;
    }
    const UBaseType_t priority = uxTaskPriorityGet(nullptr);
    const BaseType_t created = xTaskCreatePinnedToCore(&DualCoreRasterizer::WorkerEntry,
                                                       "mcui_cpu1", 6144, this, priority,
                                                       &worker_task_, 1);
    if (created != pdPASS) {
      worker_task_ = nullptr;
      ESP_LOGW(log_tag, "CPU1 raster worker creation failed; using single-core rendering");
      return false;
    }
    return true;
  }

  void Shutdown() {
    if (worker_task_ == nullptr) {
      return;
    }
    const uint32_t seq = Dispatch({.kind = JobKind::kExit});
    WaitWorker(seq);
    worker_task_ = nullptr;
  }

  render::SoftwareRasterizer& Primary() { return primary_; }
  uint32_t splits() const { return splits_; }

  render::RenderStatus PrepareFrame(const render::DisplayList& list,
                                    const render::Rect& viewport) override {
    return primary_.PrepareFrame(list, viewport);
  }

  void FillRectRaw(const render::Surface& target, const render::Point& target_origin,
                   const render::Rect& clip_screen, render::Color color,
                   const render::IMaskSpanProvider* mask) override {
    if (worker_task_ != nullptr && clip_screen.height >= 16 && clip_screen.Area() >= 8192) {
      const auto mid_y = static_cast<int16_t>(clip_screen.y + clip_screen.height / 2);
      const render::Rect top{clip_screen.x, clip_screen.y, clip_screen.width,
                             static_cast<int16_t>(mid_y - clip_screen.y)};
      const render::Rect bottom{clip_screen.x, mid_y, clip_screen.width,
                                static_cast<int16_t>(clip_screen.Bottom() - mid_y)};
      const uint32_t seq = Dispatch({.kind = JobKind::kFillRectRaw,
                                     .target = target,
                                     .origin = target_origin,
                                     .clip = bottom,
                                     .color = color,
                                     .mask = mask});
      primary_.FillRectRaw(target, target_origin, top, color, mask);
      WaitWorker(seq);
      return;
    }
    primary_.FillRectRaw(target, target_origin, clip_screen, color, mask);
  }

  void Draw(const render::Surface& target, const render::Point& target_origin,
            const render::Rect& clip_screen, const render::DrawCmd& cmd,
            const render::IMaskSpanProvider* mask) override {
    if (worker_task_ != nullptr) {
#if MCUI_RENDER_EFFECTS
      if (cmd.type == render::CmdType::kBlitMesh && clip_screen.width >= 20 &&
          clip_screen.Area() >= 1024) {
        auto mid_x = static_cast<int16_t>(clip_screen.x + clip_screen.width / 2);
        const auto aligned = static_cast<int16_t>(
            target_origin.x + (((mid_x - target_origin.x) + 16) & ~31));
        if (aligned > clip_screen.x + 8 && aligned < clip_screen.Right() - 8) {
          mid_x = aligned;
        }
        const render::Rect left{clip_screen.x, clip_screen.y,
                                static_cast<int16_t>(mid_x - clip_screen.x), clip_screen.height};
        const render::Rect right{mid_x, clip_screen.y,
                                 static_cast<int16_t>(clip_screen.Right() - mid_x),
                                 clip_screen.height};
        const uint32_t seq = Dispatch({.kind = JobKind::kDraw,
                                       .target = target,
                                       .origin = target_origin,
                                       .clip = right,
                                       .cmd = &cmd,
                                       .mask = mask});
        primary_.Draw(target, target_origin, left, cmd, mask);
        WaitWorker(seq);
        return;
      }
#endif
      if (CanSplitByRow(cmd.type) && clip_screen.height >= 16 && clip_screen.Area() >= 4096) {
        const auto mid_y = static_cast<int16_t>(clip_screen.y + clip_screen.height / 2);
        const render::Rect top{clip_screen.x, clip_screen.y, clip_screen.width,
                               static_cast<int16_t>(mid_y - clip_screen.y)};
        const render::Rect bottom{clip_screen.x, mid_y, clip_screen.width,
                                  static_cast<int16_t>(clip_screen.Bottom() - mid_y)};
        const uint32_t seq = Dispatch({.kind = JobKind::kDraw,
                                       .target = target,
                                       .origin = target_origin,
                                       .clip = bottom,
                                       .cmd = &cmd,
                                       .mask = mask});
        primary_.Draw(target, target_origin, top, cmd, mask);
        WaitWorker(seq);
        return;
      }
    }
    primary_.Draw(target, target_origin, clip_screen, cmd, mask);
  }

  void FinishSurface(const render::Surface& target) override { primary_.FinishSurface(target); }

 private:
  static constexpr int64_t kSpinBeforeSleepUs = 150;

  enum class JobKind : uint8_t {
    kNone = 0,
    kFillRectRaw = 1,
    kDraw = 2,
    kExit = 3,
  };

  struct Job {
    JobKind kind = JobKind::kNone;
    render::Surface target{};
    render::Point origin{};
    render::Rect clip{};
    render::Color color{};
    const render::DrawCmd* cmd = nullptr;
    const render::IMaskSpanProvider* mask = nullptr;
  };

  static bool CanSplitByRow(render::CmdType type) {
    return type == render::CmdType::kFillRect || type == render::CmdType::kRoundRect ||
           type == render::CmdType::kBlit || type == render::CmdType::kBlitSurface;
  }

  static void WorkerEntry(void* arg) {
    static_cast<DualCoreRasterizer*>(arg)->WorkerLoop();
    vTaskDelete(nullptr);
  }

  void WorkerLoop() {
    uint32_t last_seq = 0;
    for (;;) {
      uint32_t seq = job_seq_.load(std::memory_order_acquire);
      if (seq == last_seq) {
        const int64_t spin_until = esp_timer_get_time() + kSpinBeforeSleepUs;
        while (esp_timer_get_time() < spin_until) {
          seq = job_seq_.load(std::memory_order_acquire);
          if (seq != last_seq) {
            break;
          }
        }
      }
      if (seq == last_seq) {
        worker_sleeping_.store(true, std::memory_order_seq_cst);
        seq = job_seq_.load(std::memory_order_seq_cst);
        if (seq == last_seq) {
          ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
          worker_sleeping_.store(false, std::memory_order_relaxed);
          continue;
        }
        worker_sleeping_.store(false, std::memory_order_relaxed);
      }

      last_seq = seq;
      const Job job = job_;
      if (job.kind == JobKind::kExit) {
        done_seq_.store(seq, std::memory_order_release);
        return;
      }
      if (job.kind == JobKind::kFillRectRaw) {
        worker_.FillRectRaw(job.target, job.origin, job.clip, job.color, job.mask);
      } else if (job.kind == JobKind::kDraw) {
        worker_.Draw(job.target, job.origin, job.clip, *job.cmd, job.mask);
      }
      done_seq_.store(seq, std::memory_order_release);
    }
  }

  uint32_t Dispatch(const Job& job) {
    ++splits_;
    const uint32_t seq = ++next_seq_;
    job_ = job;
    job_seq_.store(seq, std::memory_order_release);
    // Pairs with WorkerLoop's seq_cst store/load so a sleep transition never misses a dispatch.
    std::atomic_thread_fence(std::memory_order_seq_cst);
    if (worker_sleeping_.load(std::memory_order_relaxed)) {
      xTaskNotifyGive(worker_task_);
    }
    return seq;
  }

  void WaitWorker(uint32_t seq) {
    while (done_seq_.load(std::memory_order_acquire) != seq) {
    }
  }

  render::SoftwareRasterizer primary_{};
  render::SoftwareRasterizer worker_{};
  Job job_{};
  uint32_t next_seq_ = 0;
  /* Both cores spin on these: keep each one on its own cache line and keep the
   * whole object in internal SRAM, otherwise PSRAM false sharing dominates. */
  alignas(128) std::atomic<uint32_t> job_seq_{0};
  alignas(128) std::atomic<uint32_t> done_seq_{0};
  alignas(128) std::atomic<bool> worker_sleeping_{false};
  uint32_t splits_ = 0;
  TaskHandle_t worker_task_ = nullptr;
};

}  // namespace s86
