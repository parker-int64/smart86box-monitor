#include "meters.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace mcui::examples::l3_meters {
namespace {

using render::Canvas;
using render::Color;
using render::Point;
using render::Rect;

constexpr auto kTrack = Color::FromHex(0xE8E8E8);
constexpr auto kBlue = Color::FromHex(0x2F74FF);
constexpr auto kGreen = Color::FromHex(0x27C459);
constexpr auto kPink = Color::FromHex(0xD766E8);
constexpr auto kOrange = Color::FromHex(0xFF741F);
constexpr auto kYellow = Color::FromHex(0xFFB81C);

int16_t Pixels(float value) { return static_cast<int16_t>(std::lround(value)); }

Point Polar(Point center, int radius, int angle) {
  const float radians = angle * (std::numbers::pi_v<float> / 1800.0f);
  return {Pixels(center.x + radius * std::cos(radians)),
          Pixels(center.y + radius * std::sin(radians))};
}

class Painter {
 public:
  Painter(Canvas& canvas, float visibility) : canvas_(canvas), visibility_(visibility) {}

  void Arc(Point center, int16_t radius, int16_t stroke, int16_t start, int16_t end, Color color) {
    if (end <= start) {
      next_id_ += 3;
      return;
    }
    ok_ &= canvas_.Arc(next_id_++, center, radius, stroke, start, end, Fade(color));
    if (end - start < 3600 && stroke > 1) {
      const auto first = Polar(center, radius, start);
      const auto last = Polar(center, radius, end);
      ok_ &= canvas_.Line(next_id_, first, first, stroke, Fade(color));
      ok_ &= canvas_.Line(next_id_ + 1, last, last, stroke, Fade(color));
    }
    next_id_ += 2;
  }

  void Tick(Point inner, Point outer, int16_t stroke, Color color) {
    ok_ &= canvas_.Line(next_id_++, inner, outer, stroke, Fade(color));
  }

  void Bar(int16_t x, int16_t y, int16_t width, int16_t height, int16_t radius, Color color) {
    const int16_t corner = std::min<int>({radius, width / 2, height / 2});
    ok_ &= canvas_.RoundRect(next_id_++, {x, y, width, height}, corner, Fade(color));
  }

  bool ok() const { return ok_; }

 private:
  Color Fade(Color color) const { return Color::Lerp(kBackground, color, visibility_); }

  Canvas& canvas_;
  float visibility_;
  uint32_t next_id_ = 0x4D000000;
  bool ok_ = true;
};

void DrawArc(Painter& painter, Rect rect, float level) {
  const int16_t stroke = std::max<int16_t>(1, Pixels(rect.width * 0.10f));
  const int16_t radius = std::max(0, (rect.width - stroke) / 2 - 1);
  const Point center{static_cast<int16_t>(rect.x + rect.width / 2),
                     static_cast<int16_t>(rect.y + 1 + radius + (stroke + 1) / 2)};
  painter.Arc(center, radius, stroke, 1800, 3600, kTrack);
  painter.Arc(center, radius, stroke, 1800, 1800 + Pixels(1800 * level), kBlue);
}

void DrawTicks(Painter& painter, Rect rect, float level) {
  constexpr int kTicks = 24;
  const int16_t stroke = std::max<int16_t>(1, Pixels(rect.width * 0.046f));
  const int radius = std::max(0, (rect.width - stroke) / 2 - 1);
  const int inner = std::max(0, radius - Pixels(rect.width * 0.087f));
  const Point center{static_cast<int16_t>(rect.x + rect.width / 2),
                     static_cast<int16_t>(rect.y + 1 + radius + (stroke + 1) / 2)};
  for (int i = 0; i < kTicks; ++i) {
    const int angle = 1500 + 2400 * i / (kTicks - 1);
    painter.Tick(Polar(center, inner, angle), Polar(center, radius, angle), stroke,
                 Color::Lerp(kTrack, kGreen, level * kTicks - i));
  }
}

void DrawRings(Painter& painter, Rect rect, const Levels& levels) {
  if (rect.width < 12) {
    DrawArc(painter, rect, levels[0]);
    return;
  }
  const int16_t stroke = std::max<int16_t>(1, Pixels(rect.width * 0.087f));
  const int radius = (rect.width - stroke) / 2 - 1;
  const int pitch = stroke + std::max<int16_t>(1, Pixels(rect.width * 0.037f));
  const Point center{static_cast<int16_t>(rect.x + rect.width / 2),
                     static_cast<int16_t>(rect.y + rect.height / 2)};
  constexpr std::array colors{kBlue, kPink, kOrange};
  for (int i = 0; i < static_cast<int>(colors.size()); ++i) {
    const int16_t ring = std::max(0, radius - i * pitch);
    painter.Arc(center, ring, stroke, 2700, 6300, kTrack);
    painter.Arc(center, ring, stroke, 2700, 2700 + Pixels(levels[i] * 3600), colors[i]);
  }
}

void DrawPills(Painter& painter, Rect rect, const Levels& levels) {
  const int count = std::clamp(rect.width / 2, 1, 22);
  const int16_t width = std::max<int16_t>(1, Pixels(rect.width * 0.69f / count));
  const float pitch = (rect.width - width) / static_cast<float>(std::max(1, count - 1));
  const int blue_end = Pixels(levels[0] * count);
  const int used_end = Pixels((levels[0] + levels[1]) * count);
  for (int i = 0; i < count; ++i) {
    const Color color = i < blue_end ? kBlue : i < used_end ? kPink : kTrack;
    painter.Bar(rect.x + Pixels(i * pitch), rect.y, width, rect.height, width / 2, color);
  }
}

void DrawStorage(Painter& painter, Rect rect, const Levels& levels) {
  constexpr std::array colors{kBlue, kPink, kOrange, kYellow, kGreen, kTrack};
  constexpr int kCount = colors.size();
  if (rect.width < kCount) {
    painter.Bar(rect.x, rect.y, rect.width, rect.height, 0, kBlue);
    return;
  }
  const int gap =
      std::min(std::max(1, (rect.width + 60) / 120), (rect.width - kCount) / (kCount - 1));
  const int fill_width = rect.width - gap * (kCount - 1);
  const int16_t radius = std::max(1, rect.height / 7);
  float cumulative = 0.0f;
  int offset = 0;
  for (int i = 0; i < kCount; ++i) {
    const bool last = i == kCount - 1;
    cumulative += last ? 0.0f : levels[i];
    const int end = last ? fill_width
                         : std::clamp<int>(Pixels(fill_width * cumulative), offset + 1,
                                           fill_width - (kCount - 1 - i));
    const int16_t width = end - offset;
    painter.Bar(rect.x + offset + i * gap, rect.y, width, rect.height, radius, colors[i]);
    offset = end;
  }
}

}  // namespace

bool DrawMeter(Canvas& canvas, const Rect& rect, Meter meter, const Levels& levels,
               float visibility) {
  Painter painter(canvas, visibility);
  switch (meter) {
    case Meter::kArc:
      DrawArc(painter, rect, levels[0]);
      break;
    case Meter::kTicks:
      DrawTicks(painter, rect, levels[0]);
      break;
    case Meter::kRings:
      DrawRings(painter, rect, levels);
      break;
    case Meter::kPills:
      DrawPills(painter, rect, levels);
      break;
    case Meter::kStorage:
      DrawStorage(painter, rect, levels);
      break;
  }
  return painter.ok();
}

}  // namespace mcui::examples::l3_meters
