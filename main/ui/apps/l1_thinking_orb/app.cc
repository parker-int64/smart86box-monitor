/*
Animation geometry adapted from https://github.com/Jakubantalik/thinking-orbs.

MIT License

Copyright (c) 2026 Jakub Antalik

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
*/

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string_view>

#include "common/example_app.h"
#include "l1_thinking_orb_assets.h"
#include "mooncake_ui/render/font.h"
#include "mooncake_ui/render/surface.h"
#include "orb_geometry.h"

namespace mcui::examples {
namespace l1_thinking_orb {
namespace {

using render::BitmapFont;
using render::Canvas;
using render::Color;
using render::DisplayCaps;
using render::PixelFormat;
using render::Point;
using render::Rect;
using render::Size;
using render::Surface;
using render::SurfaceView;

constexpr int kMaxOrbSize = 160;
constexpr int kRegularMinOrbSize = 64;
constexpr int kLabeledMinOrbSize = 24;
constexpr int kMinGap = 4;
constexpr uint32_t kStateMs = 3800;
constexpr uint32_t kFadeMs = 240;

struct Mode {
  State state;
  const char* label;
};

constexpr std::array kModes{
    Mode{State::kWorking, "Working"},       Mode{State::kSearching, "Searching"},
    Mode{State::kSolving, "Solving"},       Mode{State::kListening, "Listening"},
    Mode{State::kConnecting, "Connecting"}, Mode{State::kWeaving, "Weaving"},
    Mode{State::kComposing, "Composing"},   Mode{State::kBreathing, "Breathing"},
    Mode{State::kShaping, "Shaping"},
};
constexpr uint32_t kCycleMs = kModes.size() * kStateMs;
constexpr uint32_t kThemeCycleMs = 2 * kCycleMs;

float SmoothStep(float t) { return t * t * (3.0f - 2.0f * t); }

uint8_t MixGray(float dark, float light, float lightness) {
  return static_cast<uint8_t>(std::lerp(dark, light, lightness) + 0.5f);
}

struct Palette {
  uint8_t background;
  uint8_t label;
  float lightness;
};

struct Layout {
  Rect orb;
  Rect label;
};

Layout CenterGroup(const DisplayCaps& caps, int orb_size, int gap, Size label) {
  const int height = orb_size + gap + label.height;
  const auto top = static_cast<int16_t>((caps.height - height) / 2);
  return {{static_cast<int16_t>((caps.width - orb_size) / 2), top, static_cast<int16_t>(orb_size),
           static_cast<int16_t>(orb_size)},
          {static_cast<int16_t>((caps.width - label.width) / 2),
           static_cast<int16_t>(top + orb_size + gap), label.width, label.height}};
}

bool Fits(const DisplayCaps& caps, Rect rect) {
  if (rect.Empty()) {
    return true;
  }
  if (!Rect{0, 0, caps.width, caps.height}.Contains(rect)) {
    return false;
  }
  if (caps.mask != nullptr) {
    for (int y = rect.y; y < rect.Bottom(); ++y) {
      const auto span = caps.mask->RowSpan(static_cast<int16_t>(y));
      if (rect.x < span.x_min || rect.Right() > span.x_max) {
        return false;
      }
    }
  }
  return true;
}

Layout FitGroup(const DisplayCaps& caps, int lower, int upper, int gap, Size label) {
  Layout best{};
  while (lower <= upper) {
    const int size = (lower + upper) / 2;
    const Layout layout = CenterGroup(caps, size, gap, label);
    if (Fits(caps, layout.orb) && Fits(caps, layout.label)) {
      best = layout;
      lower = size + 1;
    } else {
      upper = size - 1;
    }
  }
  return best;
}

Size MeasureLabel(const char* label, const BitmapFont* font) {
  const auto length = std::string_view(label).size();
  if (font != nullptr) {
    return font->MeasureText(label, length);
  }
  return {static_cast<int16_t>(6 * length - 1), 7};
}

Layout MakeLayout(const DisplayCaps& caps, Size label) {
  const int limit = std::min(caps.width, caps.height);
  const int preferred = std::clamp(limit * 2 / 3, kRegularMinOrbSize, kMaxOrbSize);
  const int gap = std::clamp(preferred / 10, 12, 18);
  Layout layout = FitGroup(caps, kRegularMinOrbSize, std::min(preferred, limit), gap, label);
  if (!layout.orb.Empty()) {
    return layout;
  }
  for (int compact_gap = gap - 1; compact_gap > kMinGap; --compact_gap) {
    layout = CenterGroup(caps, kRegularMinOrbSize, compact_gap, label);
    if (Fits(caps, layout.orb) && Fits(caps, layout.label)) {
      return layout;
    }
  }
  layout = FitGroup(caps, kLabeledMinOrbSize, std::min(kRegularMinOrbSize, limit), kMinGap, label);
  return layout.orb.Empty() ? FitGroup(caps, 1, std::min(preferred, limit), 0, {}) : layout;
}

class OrbRaster {
 public:
  OrbRaster(Surface surface, Palette palette, float fade)
      : surface_(surface),
        palette_(palette),
        swapped_(surface.format == PixelFormat::kRgb565Swapped),
        fade_(fade) {}

  void Paint(const OrbFrame& frame) const {
    const int size = surface_.width;
    std::fill_n(surface_.pixels, size * size, Encode(palette_.background));
    for (std::size_t i = 0; i < frame.edge_count; ++i) {
      const auto edge = frame.edges[i];
      Stroke(frame.nodes[edge.first], frame.nodes[edge.second], edge.opacity / 255.0f);
    }
    for (std::size_t i = 0; i < frame.dot_count; ++i) {
      DrawDot(frame.dots[i]);
    }
  }

 private:
  uint16_t Encode(uint8_t gray) const {
    const Color color{gray, gray, gray};
    return swapped_ ? color.ToRgb565Swapped() : color.ToRgb565();
  }

  float Shade(float brightness) const {
    const float ink = 255.0f * std::lerp(brightness, 1.0f - brightness, palette_.lightness);
    return std::lerp(static_cast<float>(palette_.background), ink, fade_);
  }

  void Blend(uint16_t& pixel, float ink, float coverage) const {
    const float alpha = std::clamp(coverage, 0.0f, 1.0f);
    if (alpha <= 0.0f) {
      return;
    }
    const uint16_t native = swapped_ ? static_cast<uint16_t>((pixel << 8) | (pixel >> 8)) : pixel;
    const float previous = ((native >> 5) & 63) * (255.0f / 63.0f);
    pixel = Encode(static_cast<uint8_t>(std::lerp(previous, ink, alpha) + 0.5f));
  }

  int First(float coordinate) const {
    return std::max(0, static_cast<int>(std::floor(coordinate)));
  }
  int Last(float coordinate) const {
    return std::min<int>(surface_.width, static_cast<int>(std::ceil(coordinate)));
  }

  void DrawDot(const Dot& dot) const {
    const float ink = Shade(dot.brightness);
    const float extent = dot.radius + 0.5f;
    const int first_x = First(dot.center.x - extent);
    const int last_x = Last(dot.center.x + extent);
    const int first_y = First(dot.center.y - extent);
    const int last_y = Last(dot.center.y + extent);
    for (int y = first_y; y < last_y; ++y) {
      uint16_t* row = surface_.pixels + y * surface_.stride_px;
      const float dy = y + 0.5f - dot.center.y;
      for (int x = first_x; x < last_x; ++x) {
        const float dx = x + 0.5f - dot.center.x;
        const float distance = std::sqrt(dx * dx + dy * dy);
        const float coverage = std::clamp(extent - distance, 0.0f, 1.0f) * dot.opacity;
        Blend(row[x], ink, coverage);
      }
    }
  }

  void Stroke(Vec2 a, Vec2 b, float opacity) const {
    if (a.y > b.y) {
      std::swap(a, b);
    }
    constexpr float kExtent = 0.95f;
    const float ink = Shade(0.70f);
    const float sx = b.x - a.x;
    const float sy = b.y - a.y;
    const float inverse_length_sq = 1.0f / std::max(1.0e-6f, sx * sx + sy * sy);
    for (int y = First(a.y - kExtent); y < Last(b.y + kExtent); ++y) {
      uint16_t* row = surface_.pixels + y * surface_.stride_px;
      const float dy = y + 0.5f - a.y;
      const float row_start = sy > 0.001f ? std::clamp((dy - kExtent) / sy, 0.0f, 1.0f) : 0.0f;
      const float row_end = sy > 0.001f ? std::clamp((dy + kExtent) / sy, 0.0f, 1.0f) : 1.0f;
      const float left = a.x + std::min(row_start * sx, row_end * sx);
      const float right = a.x + std::max(row_start * sx, row_end * sx);
      const int end = Last(right + kExtent);
      for (int x = First(left - kExtent); x < end; ++x) {
        const float dx = x + 0.5f - a.x;
        const float t = std::clamp((dx * sx + dy * sy) * inverse_length_sq, 0.0f, 1.0f);
        const float ex = dx - sx * t;
        const float ey = dy - sy * t;
        const float coverage = std::max(0.0f, kExtent - std::sqrt(ex * ex + ey * ey));
        Blend(row[x], ink, coverage * opacity);
      }
    }
  }

  Surface surface_;
  Palette palette_;
  bool swapped_;
  float fade_;
};

class ThinkingOrbApp final : public IExampleApp {
 public:
  // Runtime construction leaves the large pixel and geometry buffers in BSS.
  ThinkingOrbApp() {}

  const char* Name() const override { return "l1_thinking_orb"; }

  bool Init(const ExampleHostContext& host) override {
    caps_ = host.caps;
    if (caps_.width <= 0 || caps_.height <= 0 ||
        (caps_.format != PixelFormat::kRgb565 && caps_.format != PixelFormat::kRgb565Swapped)) {
      return false;
    }
    elapsed_ms_ = 0;
    first_round_ = true;
    font_ = assets::LabelFont();
    for (std::size_t i = 0; i < kModes.size(); ++i) {
      layouts_[i] = MakeLayout(caps_, MeasureLabel(kModes[i].label, font_));
    }
    return true;
  }

  void Update(uint32_t dt_ms, uint32_t) override {
    if (first_round_ && dt_ms >= kCycleMs - elapsed_ms_) {
      first_round_ = false;
    }
    elapsed_ms_ = (elapsed_ms_ + dt_ms % kThemeCycleMs) % kThemeCycleMs;
  }

  void Render(Canvas& canvas) override {
    const uint32_t cycle_ms = elapsed_ms_ % kCycleMs;
    const auto index = cycle_ms / kStateMs;
    const auto phase = cycle_ms % kStateMs;
    const auto& mode = kModes[index];
    const auto& layout = layouts_[index];
    const float lightness = ThemeLightness(cycle_ms);
    const Palette palette{MixGray(0x10, 0xf0, lightness), MixGray(0xb0, 0x50, lightness),
                          lightness};
    const uint8_t background = palette.background;
    canvas.FillRect(1, {0, 0, caps_.width, caps_.height}, {background, background, background});
    if (layout.orb.Empty()) {
      return;
    }

    const float edge = static_cast<float>(std::min(phase, kStateMs - phase));
    const float fade = SmoothStep(std::min(1.0f, edge / kFadeMs));
    const int16_t size = layout.orb.width;
    Surface surface{pixels_.data(), size, size, size, caps_.format};
    frame_.Generate(mode.state, phase * 0.001f, size);
    OrbRaster(surface, palette, fade).Paint(frame_);

    if (++surface_version_ == 0) {
      ++surface_version_;
    }
    const auto saved_quality = canvas.Quality();
    canvas.SetQuality(render::QualityHint::kFast);
    canvas.BlitSurface(2, SurfaceView::FromSurface(surface), {layout.orb.x, layout.orb.y},
                       surface_version_, render::BlendMode::kSrc);
    canvas.SetQuality(saved_quality);

    if (!layout.label.Empty()) {
      const auto color = Color{palette.label, palette.label, palette.label,
                               static_cast<uint8_t>(255.0f * fade + 0.5f)};
      const Point origin{layout.label.x, layout.label.y};
      if (font_ != nullptr) {
        canvas.Text(3, origin, mode.label, *font_, color);
      } else {
        canvas.Text(3, origin, mode.label, 1, color);
      }
    }
  }

 private:
  float ThemeLightness(uint32_t cycle_ms) const {
    const float light = elapsed_ms_ < kCycleMs ? 0.0f : 1.0f;
    constexpr uint32_t kStartMs = kCycleMs - kFadeMs;
    constexpr float kTransitionMs = 2.0f * kFadeMs;
    if (cycle_ms > kStartMs) {
      return std::lerp(light, 1.0f - light, SmoothStep((cycle_ms - kStartMs) / kTransitionMs));
    }
    if (!first_round_ && cycle_ms < kFadeMs) {
      return std::lerp(1.0f - light, light, SmoothStep((cycle_ms + kFadeMs) / kTransitionMs));
    }
    return light;
  }

  std::array<uint16_t, kMaxOrbSize * kMaxOrbSize> pixels_;
  OrbFrame frame_;
  DisplayCaps caps_{};
  std::array<Layout, kModes.size()> layouts_{};
  const BitmapFont* font_ = nullptr;
  uint32_t elapsed_ms_ = 0;
  uint32_t surface_version_ = 0;
  bool first_round_ = true;
};

}  // namespace
}  // namespace l1_thinking_orb

IExampleApp& MCUI_EXAMPLE_ENTRY_FN() {
  static l1_thinking_orb::ThinkingOrbApp app;
  return app;
}

}  // namespace mcui::examples
