#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <utility>

#include "common/example_app.h"
#include "l3_meters_assets.h"
#include "meters.h"
#include "mooncake_ui/core/animator.h"
#include "mooncake_ui/kit/builder.h"
#include "mooncake_ui/kit/number_flow.h"
#include "mooncake_ui/render/frame_arena.h"

namespace mcui::examples {
namespace {

using l3_meters::Levels;
using l3_meters::Meter;
using render::Canvas;
using render::Color;
using render::Rect;

constexpr uint32_t kPageMs = 4200;
constexpr uint32_t kFadeMs = 280;
constexpr uint32_t kPageGapMs = 48;
constexpr uint32_t kPageContentMs = kPageMs - kPageGapMs;
constexpr int kMaxMeterSide = 480;
constexpr std::array<uint32_t, 3> kKeyframeMs{0, 1300, 2700};
constexpr core::SpringConfig kMeterSpring{
    .stiffness = 180.0f, .damping = 26.0f, .rest_epsilon = 0.0001f};
constexpr auto kValueColor = Color::FromHex(0x181818);
constexpr auto kCaptionColor = Color::FromHex(0x686868);
constexpr double kStorageCapacity = 200.0;
constexpr char kCapacityCaption[] = "of 200K";

struct ReadoutFormat {
  const char* suffix = nullptr;
  uint8_t integer_digits = 2;
  uint8_t precision = 0;
};

struct MeterPage {
  Meter meter;
  int width_percent;
  ReadoutFormat readout;
  std::array<Levels, kKeyframeMs.size()> samples;
};

constexpr std::array<MeterPage, 5> kPages{{
    {Meter::kArc, 92, {.suffix = "%"}, {{{0.68f}, {0.89f}, {0.43f}}}},
    {Meter::kTicks, 79, {}, {{{0.74f}, {0.49f}, {0.92f}}}},
    {Meter::kRings,
     72,
     {},
     {{{0.84f, 0.69f, 0.47f}, {0.66f, 0.85f, 0.32f}, {0.90f, 0.50f, 0.73f}}}},
    {Meter::kPills,
     87,
     {.suffix = "%", .precision = 1},
     {{{0.464f, 0.260f}, {0.35f, 0.20f}, {0.52f, 0.36f}}}},
    {Meter::kStorage,
     94,
     {.suffix = "K", .integer_digits = 3, .precision = 1},
     {{{0.510f, 0.220f, 0.080f, 0.038f, 0.030f},
       {0.282f, 0.164f, 0.087f, 0.048f, 0.069f},
       {0.423f, 0.236f, 0.119f, 0.073f, 0.066f}}}},
}};

double Readout(Meter meter, const Levels& levels) {
  double total = 0.0;
  for (float level : levels) {
    total += level;
  }
  return total * (meter == Meter::kStorage ? kStorageCapacity : 100.0);
}

Rect Centered(Rect bounds, int16_t width, int16_t height) {
  return {static_cast<int16_t>(bounds.x + (bounds.width - width) / 2),
          static_cast<int16_t>(bounds.y + (bounds.height - height) / 2), width, height};
}

Rect SafeViewport(Rect viewport, const render::IMaskSpanProvider* mask) {
  if (mask == nullptr) {
    return viewport;
  }
  int low = 0;
  int high = std::min(viewport.width, viewport.height);
  while (low < high) {
    const int side = (low + high + 1) / 2;
    const Rect square = Centered(viewport, side, side);
    bool fits = true;
    for (int y = square.y; y < square.y + square.height && fits; ++y) {
      const auto span = mask->RowSpan(y);
      fits = span.x_min <= square.x && span.x_max >= square.x + square.width;
    }
    if (fits) {
      low = side;
    } else {
      high = side - 1;
    }
  }
  return Centered(viewport, low, low);
}

struct TextFace {
  const render::BitmapFont* font;
  uint8_t scale;

  int Width(const char* text) const {
    if (text == nullptr || *text == '\0') {
      return 0;
    }
    const auto length = std::strlen(text);
    return font == nullptr ? (6 * static_cast<int>(length) - 1) * scale
                           : font->MeasureText(text, length).width;
  }

  int Height() const { return font == nullptr ? 7 * scale : font->line_height; }
  int Baseline() const { return font == nullptr ? Height() : font->baseline; }

  int DigitCenter() const {
    const auto* zero = font == nullptr ? nullptr : font->FindGlyph('0');
    return zero == nullptr ? Height() / 2 : Baseline() + zero->y_offset + zero->height / 2;
  }

  bool Draw(Canvas& canvas, uint32_t id, render::Point origin, const char* text,
            Color color) const {
    return font == nullptr ? canvas.Text(id, origin, text, scale, color)
                           : canvas.Text(id, origin, text, *font, color);
  }
};

int ReadoutWidth(const TextFace& face, const ReadoutFormat& format) {
  int digit_width = 0;
  for (char digit = '0'; digit <= '9'; ++digit) {
    const char text[]{digit, '\0'};
    digit_width = std::max(digit_width, face.Width(text));
  }
  const int decimal_width = format.precision == 0 ? 0 : face.Width(".");
  return (format.integer_digits + format.precision) * digit_width + decimal_width +
         face.Width(format.suffix);
}

struct CaptionPlacement {
  const char* text = nullptr;
  int x = 0;
  int y = 0;
};

struct MeterLayout {
  Rect bounds{};
  int16_t chart_top = 0;
  int16_t chart_height = 0;
  int16_t value_top = 0;
  int16_t value_height = 0;
  std::array<CaptionPlacement, 2> captions{};
};

MeterLayout LayoutMeter(Rect safe, const MeterPage& page, const kit::Theme& theme,
                        bool show_captions = true) {
  if (safe.Empty()) {
    return {};
  }
  const int side = std::min({int{safe.width}, int{safe.height}, kMaxMeterSide});
  const int width = std::max(1, side * page.width_percent / 100);
  const TextFace value{theme.title_font, theme.title_scale};
  const TextFace caption{theme.caption_font, 1};
  const int value_width = page.meter == Meter::kRings ? 0 : ReadoutWidth(value, page.readout);
  const int value_height = value.Height();
  MeterLayout layout;
  switch (page.meter) {
    case Meter::kArc:
    case Meter::kTicks: {
      const bool arc = page.meter == Meter::kArc;
      layout.chart_height = std::min(side, width * (arc ? 55 : 77) / 100 + 2);
      const int anchor = width * (arc ? 34 : 44) / 100;
      const int top = std::max(0, anchor - value.DigitCenter());
      const char* text = arc ? "Usage" : "Score";
      const int caption_width = show_captions ? caption.Width(text) : 0;
      const int caption_top = top + value_height + std::clamp(width / 96, 1, 4);
      const int bottom = show_captions ? caption_top + caption.Height() : top + value_height;
      if (std::max(value_width, caption_width) <= width * 62 / 100 &&
          value_height <= width * 32 / 100 && bottom <= layout.chart_height) {
        layout.value_height = value_height;
        layout.value_top = top;
        if (show_captions) {
          layout.captions[0] = {text, (width - caption_width) / 2, caption_top};
        }
      }
      break;
    }
    case Meter::kRings:
      layout.chart_height = width;
      break;
    case Meter::kPills: {
      layout.chart_height = std::max(1, width * 21 / 100);
      const int chart_top = value_height + std::clamp(width / 30, 2, 10);
      const int caption_top = chart_top + layout.chart_height + std::clamp(width / 36, 2, 8);
      const int right_width = caption.Width("100");
      const bool captions_fit = caption.Width("0") + right_width + 2 <= width &&
                                caption_top + caption.Height() <= safe.height;
      if (value_width + 1 <= width && chart_top + layout.chart_height <= safe.height &&
          (!show_captions || captions_fit)) {
        layout.value_height = value_height;
        layout.chart_top = chart_top;
        if (show_captions) {
          layout.captions = {{{"0", 0, caption_top}, {"100", width - right_width, caption_top}}};
        }
      }
      break;
    }
    case Meter::kStorage: {
      layout.chart_height = std::max(1, width * 10 / 100);
      const int caption_x = value_width + std::clamp(width / 22, 3, 14);
      const int line_baseline =
          show_captions ? std::max(value.Baseline(), caption.Baseline()) : value.Baseline();
      const int value_top = line_baseline - value.Baseline();
      const int caption_top = line_baseline - caption.Baseline();
      const int line_bottom =
          show_captions ? std::max(value_top + value_height, caption_top + caption.Height())
                        : value_top + value_height;
      const int chart_top = line_bottom + std::clamp(width / 30, 2, 12);
      const bool caption_fits = caption_x + caption.Width(kCapacityCaption) <= width;
      if (value_width + 1 <= width && chart_top + layout.chart_height <= safe.height &&
          (!show_captions || caption_fits)) {
        layout.value_height = value_height;
        layout.value_top = value_top;
        layout.chart_top = chart_top;
        if (show_captions) {
          layout.captions[0] = {kCapacityCaption, caption_x, caption_top};
        }
      }
      break;
    }
  }
  int group_height =
      std::max(layout.chart_top + layout.chart_height, layout.value_top + layout.value_height);
  for (const auto& label : layout.captions) {
    if (label.text != nullptr) {
      group_height = std::max(group_height, label.y + caption.Height());
    }
  }
  layout.bounds = Centered(safe, width, group_height);
  if (page.meter == Meter::kArc || page.meter == Meter::kTicks || page.meter == Meter::kStorage) {
    layout.bounds.y = std::max<int>(safe.y, layout.bounds.y - side / 40);
  }
  return layout;
}

float Visibility(uint32_t elapsed_ms) {
  const float t = std::min({elapsed_ms, kPageContentMs - elapsed_ms, kFadeMs}) / float{kFadeMs};
  return t * t * (3.0f - 2.0f * t);
}

class MetersApp final : public IExampleApp {
 public:
  const char* Name() const override { return "l3_meters"; }

  bool Init(const ExampleHostContext& host) override {
    const Rect viewport{0, 0, host.caps.width, host.caps.height};
    if (viewport.Empty()) {
      return false;
    }
    safe_ = SafeViewport(viewport, host.caps.mask);
    theme_ = kit::DefaultLightTheme();
    theme_.gap = 0;
    elapsed_ms_ = 0;
    frame_ms_ = 0;
    arena_index_ = 0;
    EnterPage(0);
    return true;
  }

  void Update(uint32_t dt_ms, uint32_t) override {
    const uint64_t elapsed = uint64_t{elapsed_ms_} + dt_ms;
    if (elapsed >= kPageMs) {
      EnterPage((page_index_ + elapsed / kPageMs) % kPages.size());
    }
    elapsed_ms_ = elapsed % kPageMs;
    const auto& page = kPages[page_index_];
    const std::size_t keyframe = elapsed_ms_ >= kKeyframeMs[2]   ? 2
                                 : elapsed_ms_ >= kKeyframeMs[1] ? 1
                                                                 : 0;
    const auto& sample = page.samples[keyframe];
    for (std::size_t i = 0; i < springs_.size(); ++i) {
      springs_[i].SetTarget(sample[i]);
      springs_[i].Step(dt_ms, kMeterSpring);
    }
    value_ = Readout(page.meter, sample);
    frame_ms_ = dt_ms;
  }

  void Render(Canvas& canvas) override {
    bool recorded = canvas.Clear(0x4DFFFF00, l3_meters::kBackground);
    const auto& page = kPages[page_index_];
    const auto meter = page.meter;
    const auto& layout = layout_;
    if (layout.bounds.Empty() || elapsed_ms_ >= kPageContentMs) {
      assert(recorded);
      return;
    }

    // Keep the current and previous display lists' text storage disjoint.
    auto& arena = arenas_[arena_index_];
    arena_index_ ^= 1;
    arena.Reset();
    const float visibility = Visibility(elapsed_ms_);
    Levels levels{};
    for (std::size_t i = 0; i < springs_.size(); ++i) {
      levels[i] = std::clamp(springs_[i].value, 0.0f, 1.0f);
    }
    const auto truncated_before = canvas.TruncatedTextCount();
    kit::PageBuilder builder({.canvas = &canvas,
                              .viewport = layout.bounds,
                              .dt_ms = std::exchange(frame_ms_, 0),
                              .theme = &theme_,
                              .frame_arena = &arena});
    const auto draw_chart = [&] {
      builder.Spacer(layout.chart_top);
      builder.CustomCanvas(
          {.height = layout.chart_height}, [&](Canvas& target, const Rect& bounds, core::WidgetId) {
            recorded &= l3_meters::DrawMeter(target, bounds, meter, levels, visibility);
          });
    };
    builder.ZStack({}, [&] {
      builder.VStack({}, draw_chart);
      if (layout.value_height > 0) {
        builder.VStack({}, [&] {
          builder.Spacer(layout.value_top);
          builder.NumberFlow(
              {.id = core::HashId("meters.value"),
               .value = value_,
               .precision = page.readout.precision,
               .min_integer_digits = page.readout.integer_digits,
               .suffix = page.readout.suffix,
               .color_override = Color::Lerp(l3_meters::kBackground, kValueColor, visibility),
               .use_color_override = true,
               .align = meter == Meter::kPills || meter == Meter::kStorage
                            ? render::TextAlign::kLeft
                            : render::TextAlign::kCenter,
               .stagger_ms = 18,
               .state = &number_state_,
               .height = layout.value_height,
               .motion = kit::MotionMode::kEnabled});
        });
      }
      if (layout.captions.front().text != nullptr) {
        builder.CustomCanvas(
            {.height = layout.bounds.height},
            [&](Canvas& target, const Rect& bounds, core::WidgetId) {
              const TextFace face{theme_.caption_font, 1};
              const auto color = Color::Lerp(l3_meters::kBackground, kCaptionColor, visibility);
              for (std::size_t i = 0; i < layout.captions.size(); ++i) {
                const auto& label = layout.captions[i];
                if (label.text != nullptr) {
                  const render::Point origin{static_cast<int16_t>(bounds.x + label.x),
                                             static_cast<int16_t>(bounds.y + label.y)};
                  recorded &= face.Draw(target, 0x4DFFFF10 + i, origin, label.text, color);
                }
              }
            });
      }
    });
    assert(recorded && builder.Diagnostics().dropped_cmds == 0 &&
           canvas.TruncatedTextCount() == truncated_before);
    (void)truncated_before;
  }

 private:
  void EnterPage(std::size_t index) {
    page_index_ = index;
    const auto& page = kPages[index];
    const int side = std::min(safe_.width, safe_.height);
    const auto* compact_font = side < 80 ? nullptr : l3_meters::assets::ValueFontCompact();
    const auto* large_font = page.meter == Meter::kPills || compact_font == nullptr
                                 ? nullptr
                                 : l3_meters::assets::ValueFontLarge();
    theme_.title_font = large_font == nullptr ? compact_font : large_font;
    theme_.caption_font = side < 80 ? nullptr : l3_meters::assets::CaptionFont();
    theme_.title_scale = side < 144 ? 1 : 2;
    layout_ = LayoutMeter(safe_, page, theme_);
    if (page.meter != Meter::kRings && layout_.value_height == 0) {
      if (large_font != nullptr) {
        theme_.title_font = compact_font;
        layout_ = LayoutMeter(safe_, page, theme_);
      }
      if (layout_.value_height == 0) {
        theme_.title_font = nullptr;
        theme_.caption_font = nullptr;
        theme_.title_scale = 1;
        layout_ = LayoutMeter(safe_, page, theme_);
      }
      if (layout_.value_height == 0) {
        layout_ = LayoutMeter(safe_, page, theme_, false);
      }
    }
    const auto& sample = page.samples.front();
    for (std::size_t i = 0; i < springs_.size(); ++i) {
      springs_[i].SnapTo(sample[i]);
    }
    value_ = Readout(page.meter, sample);
    number_state_.SnapTo(value_, page.readout.precision, page.readout.integer_digits);
  }

  Rect safe_{};
  MeterLayout layout_{};
  kit::Theme theme_{};
  std::size_t page_index_ = 0;
  uint32_t elapsed_ms_ = 0;
  uint32_t frame_ms_ = 0;
  double value_ = 0.0;
  std::array<core::SpringState, Levels{}.size()> springs_{};
  kit::NumberFlowState number_state_{};
  std::size_t arena_index_ = 0;
  alignas(std::max_align_t) std::byte arena_storage_[2][2048]{};
  render::FrameArena arenas_[2]{{arena_storage_[0], sizeof(arena_storage_[0])},
                                {arena_storage_[1], sizeof(arena_storage_[1])}};
};

}  // namespace

IExampleApp& MCUI_EXAMPLE_ENTRY_FN() {
  static MetersApp app;
  return app;
}

}  // namespace mcui::examples
