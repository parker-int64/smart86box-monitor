#include "click_wheel.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace mcui::examples::cover_flow {
namespace {

using namespace render;

constexpr float kPi = std::numbers::pi_v<float>;
constexpr float kDetent = 24.0f * kPi / 180.0f;
constexpr float kAngularNoise = 0.002f;
constexpr auto kWhite = Color::FromHex(0xffffff);
constexpr auto kOutline = Color::FromHex(0xb8b8b8);
constexpr auto kCenter = Color::FromHex(0xe2e2e2);
constexpr auto kCenterPressed = Color::FromHex(0xcccccc);
constexpr auto kInk = Color::FromHex(0x9c9c9c);
constexpr auto kInkPressed = Color::FromHex(0x424242);

constexpr float Coverage(float distance) { return std::clamp(0.5f - distance, 0.0f, 1.0f); }

struct LineSegment {
  PointF from;
  PointF to;
};

float DistanceToStroke(PointF point, LineSegment line) {
  const float dx = line.to.x - line.from.x;
  const float dy = line.to.y - line.from.y;
  const float x = point.x - line.from.x;
  const float y = point.y - line.from.y;
  const float t = std::clamp((x * dx + y * dy) / (dx * dx + dy * dy), 0.0f, 1.0f);
  return std::sqrt((x - t * dx) * (x - t * dx) + (y - t * dy) * (y - t * dy)) - 1.65f;
}

// The original vector lettering is drawn on a 460 px wheel's coordinate scale.
constexpr LineSegment kMenu[] = {
    {{-33, 8}, {-33, -8}}, {{-33, -8}, {-27, 1}}, {{-27, 1}, {-21, -8}}, {{-21, -8}, {-21, 8}},
    {{-13, 8}, {-13, -8}}, {{-13, -8}, {-3, -8}}, {{-13, 0}, {-5, 0}}, {{-13, 8}, {-3, 8}},
    {{5, 8}, {5, -8}}, {{5, -8}, {16, 8}}, {{16, 8}, {16, -8}},
    {{24, -8}, {24, 3}}, {{24, 3}, {25, 6}}, {{25, 6}, {28, 8}}, {{28, 8}, {32, 8}},
    {{32, 8}, {35, 6}}, {{35, 6}, {36, 3}}, {{36, 3}, {36, -8}},
};

float TriangleDistance(float x, float y) {
  // Right-facing triangle from (-7, ±8) to (7, 0), with unit edge normals.
  return std::max(-7.0f - x, (8.0f * (x - 7.0f) + 14.0f * std::abs(y)) / 16.124515f);
}

float PillDistance(float x, float y, float center_x, float half_height) {
  return DistanceToStroke({x, y}, {{center_x, -half_height}, {center_x, half_height}});
}

float GlyphDistance(WheelZone zone, PointF point) {
  if (zone == WheelZone::kMenu) {
    point.x += 1.5f;
    float distance = 100.0f;
    for (const auto& line : kMenu) {
      distance = std::min(distance, DistanceToStroke(point, line));
    }
    return distance;
  }
  if (zone == WheelZone::kPlayPause) {
    return std::min({TriangleDistance(point.x + 6.75f, point.y),
                     PillDistance(point.x, point.y, 6.25f, 6.5f),
                     PillDistance(point.x, point.y, 12.25f, 6.5f)});
  }
  const float x = zone == WheelZone::kPrev ? -point.x : point.x;
  return std::min({TriangleDistance(x + 9.0f, point.y), TriangleDistance(x - 5.0f, point.y),
                   PillDistance(x, point.y, 14.0f, 6.5f)});
}

Point GlyphCenter(WheelZone zone, int offset) {
  const int16_t delta = static_cast<int16_t>(offset);
  switch (zone) {
    case WheelZone::kMenu: return {0, static_cast<int16_t>(-delta)};
    case WheelZone::kNext: return {delta, 0};
    case WheelZone::kPlayPause: return {0, delta};
    case WheelZone::kPrev: return {static_cast<int16_t>(-delta), 0};
    default: return {};
  }
}

}  // namespace

bool ClickWheel::Init(IAllocator& allocator, Point center, int16_t diameter) {
  Shutdown();
  center_ = center;
  radius_ = diameter / 2;
  inner_radius_ = static_cast<int16_t>(std::lround(0.375f * radius_));
  const int16_t size = 2 * radius_ + 4;
  if (surface_.Create(allocator, size, size, PixelFormat::kArgb8888) != RenderStatus::kOk) {
    return false;
  }
  PaintWheel();
  return true;
}

void ClickWheel::Shutdown() {
  surface_.Destroy();
  down_zone_ = pressed_ = painted_ = WheelZone::kNone;
}

void ClickWheel::PaintWheel() {
  const Surface surface = surface_.MutableSurface();
  const float origin = surface.width * 0.5f;
  for (int y = 0; y < surface.height; ++y) {
    auto* row = surface.RowArgb8888(y);
    const float dy = y + 0.5f - origin;
    for (int x = 0; x < surface.width; ++x) {
      const float dx = x + 0.5f - origin;
      const float distance = std::sqrt(dx * dx + dy * dy) - radius_;
      Color pixel = Color::Lerp(kOutline, kWhite, Coverage(distance + 1.5f));
      pixel.a = static_cast<uint8_t>(std::lround(255.0f * Coverage(distance)));
      row[x] = pixel.ToPremulArgb8888();
    }
  }
  for (WheelZone zone : {WheelZone::kCenter, WheelZone::kMenu, WheelZone::kNext,
                         WheelZone::kPlayPause, WheelZone::kPrev}) {
    PaintZone(zone, false);
  }
}

void ClickWheel::PaintZone(WheelZone zone, bool pressed) {
  if (zone == WheelZone::kNone) {
    return;
  }
  const Surface surface = surface_.MutableSurface();
  const int origin = surface.width / 2;
  const bool center = zone == WheelZone::kCenter;
  const Point offset = GlyphCenter(zone, std::lround(0.71f * radius_));
  const float scale = radius_ / 230.0f;
  const int half_width = center ? inner_radius_ : std::ceil(39 * scale);
  const int half_height = center ? inner_radius_ : std::ceil(11 * scale);
  for (int y = -half_height - 1; y <= half_height; ++y) {
    auto* row = surface.RowArgb8888(origin + offset.y + y);
    const float dy = y + 0.5f;
    for (int x = -half_width - 1; x <= half_width; ++x) {
      const float dx = x + 0.5f;
      Color pixel;
      if (center) {
        const float radius = std::sqrt(dx * dx + dy * dy);
        const float edge = radius - inner_radius_;
        const float light = std::clamp(0.5f - dy / (2 * inner_radius_), 0.0f, 1.0f);
        const Color rim = Color::Lerp(Color::FromHex(0xc9c9c9), Color::FromHex(0xf7f7f7), light);
        Color button = Color::Lerp(rim, pressed ? kCenterPressed : kCenter, Coverage(edge + 2.7f));
        button = Color::Lerp(kOutline, button, Coverage(edge + 1.5f));
        pixel = Color::Lerp(kWhite, button, Coverage(edge));
      } else {
        const float distance = scale * GlyphDistance(zone, {dx / scale, dy / scale});
        pixel = Color::Lerp(kWhite, pressed ? kInkPressed : kInk, Coverage(distance));
      }
      row[origin + offset.x + x] = pixel.ToPremulArgb8888();
    }
  }
}

void ClickWheel::Render(Canvas& canvas) {
  if (pressed_ != painted_) {
    PaintZone(painted_, false);
    PaintZone(pressed_, true);
    painted_ = pressed_;
    surface_.MarkDirty();
  }
  const Point top_left{static_cast<int16_t>(center_.x - radius_ - 2),
                       static_cast<int16_t>(center_.y - radius_ - 2)};
  canvas.BlitSurface(20, surface_.View(), top_left, surface_.Version());
}

WheelZone ClickWheel::ZoneAt(Point point) const {
  const float dx = point.x - center_.x;
  const float dy = point.y - center_.y;
  const float distance_squared = dx * dx + dy * dy;
  if (distance_squared > radius_ * radius_) return WheelZone::kNone;
  if (distance_squared <= inner_radius_ * inner_radius_) return WheelZone::kCenter;
  if (dy < -dx && dy <= dx) return WheelZone::kMenu;
  if (dy >= -dx && dy < dx) return WheelZone::kNext;
  if (dy >= dx && dy > -dx) return WheelZone::kPlayPause;
  return WheelZone::kPrev;
}

float ClickWheel::Angle(Point point) const {
  return std::atan2(static_cast<float>(point.y - center_.y),
                    static_cast<float>(point.x - center_.x));
}

bool ClickWheel::PointerDown(Point point, uint32_t now_ms) {
  down_zone_ = pressed_ = ZoneAt(point);
  last_direction_ = 0;
  if (!captured()) return false;
  down_ = point;
  scrolling_ = false;
  tracking_angle_ = ring_captured();
  last_angle_ = Angle(point);
  pending_angle_ = 0.0f;
  last_move_ms_ = now_ms;
  return true;
}

int ClickWheel::PointerMove(Point point, uint32_t now_ms) {
  if (!captured()) return 0;
  const WheelZone zone = ZoneAt(point);
  if (down_zone_ == WheelZone::kCenter) {
    pressed_ = zone == down_zone_ ? down_zone_ : WheelZone::kNone;
    return 0;
  }
  const float dx = point.x - down_.x;
  const float dy = point.y - down_.y;
  const float threshold = std::max(10.0f, 0.064f * radius_);
  scrolling_ |= dx * dx + dy * dy >= threshold * threshold;
  pressed_ = !scrolling_ && zone == down_zone_ ? down_zone_ : WheelZone::kNone;
  if (zone == WheelZone::kCenter || zone == WheelZone::kNone) {
    tracking_angle_ = false;
    last_direction_ = 0;
    pending_angle_ = 0.0f;
    return 0;
  }
  const float angle = Angle(point);
  if (tracking_angle_) {
    const float wrapped = std::remainder(angle - last_angle_, 2 * kPi);
    const float delta = wrapped <= -kPi ? kPi : wrapped;
    pending_angle_ += delta;
    if (std::abs(delta) >= kAngularNoise) {
      last_move_ms_ = now_ms;
      last_direction_ = delta > 0 ? 1 : -1;
      ++move_seq_;
    }
  }
  tracking_angle_ = true;
  last_angle_ = angle;
  if (!scrolling_) return 0;

  const int ticks = static_cast<int>(pending_angle_ / kDetent);
  if (ticks == 0) return 0;
  pending_angle_ -= ticks * kDetent;
  last_move_ms_ = now_ms;
  ++move_seq_;
  return ticks;
}

WheelAction ClickWheel::PointerUp(Point point, uint32_t now_ms) {
  const int steps = PointerMove(point, now_ms);
  const WheelAction action{scrolling_ ? WheelZone::kNone : pressed_, steps, scrolling_};
  down_zone_ = pressed_ = WheelZone::kNone;
  scrolling_ = false;
  return action;
}

}
