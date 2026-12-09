#pragma once

#include <cstdint>

#include "mooncake_ui/render/canvas.h"
#include "mooncake_ui/render/owned_surface.h"

namespace mcui::examples::cover_flow {

enum class WheelZone { kNone, kCenter, kMenu, kNext, kPlayPause, kPrev };

struct WheelAction {
  WheelZone tap = WheelZone::kNone;
  int steps = 0;
  bool was_scrolling = false;
};

class ClickWheel {
 public:
  bool Init(render::IAllocator& allocator, render::Point center, int16_t diameter);
  void Shutdown();
  void Render(render::Canvas& canvas);

  bool PointerDown(render::Point point, uint32_t now_ms);
  int PointerMove(render::Point point, uint32_t now_ms);
  WheelAction PointerUp(render::Point point, uint32_t now_ms);
  bool captured() const { return down_zone_ != WheelZone::kNone; }
  bool ring_captured() const { return captured() && down_zone_ != WheelZone::kCenter; }
  bool scrolling() const { return scrolling_; }
  uint32_t last_move_ms() const { return last_move_ms_; }
  uint32_t move_seq() const { return move_seq_; }
  int last_direction() const { return last_direction_; }

 private:
  WheelZone ZoneAt(render::Point point) const;
  float Angle(render::Point point) const;
  void PaintWheel();
  void PaintZone(WheelZone zone, bool pressed);

  render::OwnedSurface surface_;
  render::Point center_;
  render::Point down_;
  int16_t radius_ = 0;
  int16_t inner_radius_ = 0;
  WheelZone down_zone_ = WheelZone::kNone;
  WheelZone pressed_ = WheelZone::kNone;
  WheelZone painted_ = WheelZone::kNone;
  bool scrolling_ = false;
  bool tracking_angle_ = false;
  int8_t last_direction_ = 0;
  float last_angle_ = 0;
  float pending_angle_ = 0;
  uint32_t last_move_ms_ = 0;
  uint32_t move_seq_ = 0;
};

}
