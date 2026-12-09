#include "common/example_app.h"

#include <algorithm>
#include <array>
#include <cinttypes>
#include <cstddef>
#include <cstdio>
#include <cstring>

#include "mooncake_ui/render/frame_arena.h"
#include "mooncake_ui/render/surface.h"

namespace mcui::examples {
namespace {

using render::Canvas;
using render::Color;
using render::FrameArena;
using render::PixelFormat;
using render::Point;
using render::Rect;
using render::RenderStatus;
using render::SurfaceView;

constexpr int kWarmupFrames = 4;
constexpr int kSampleFrames = 40;
constexpr int kAssetSize = 32;
constexpr int kGlyphAdvance = 6;
constexpr int kLineHeight = 8;
constexpr auto kBgColor = Color::FromHex(0x101722);
constexpr auto kTextColor = Color::FromHex(0xEAF1F8);
constexpr std::array kPalette{
    Color::FromHex(0xF47D75), Color::FromHex(0xFBC76E), Color::FromHex(0x6ED6AC),
    Color::FromHex(0x69B9F0), Color::FromHex(0xB49AF4), Color::FromHex(0xED8AB7),
};

enum class Case : std::size_t {
  kSolidRect,
  kAlphaRect,
  kSdfRoundRect,
  kArcLine,
  kBlitNineSlice,
  kMaskText,
  kStatic,
  kSmallPatch,
  kFragmented,
  kOverlapAlpha,
  kCov01,
  kCov10,
  kCov25,
  kCov50,
  kCov100,
  kCount,
};

constexpr std::array kCaseNames{
    "P01_SolidRect", "P02_AlphaRect", "P03_SdfRoundRect", "P04_ArcLine", "P05_BlitNineSlice",
    "P06_MaskText", "C01_Static", "C02_SmallPatch", "C03_Fragmented", "C04_OverlapAlpha",
    "C05_Cov01", "C05_Cov10", "C05_Cov25", "C05_Cov50", "C05_Cov100",
};
constexpr std::array kCoverageSides{10, 32, 50, 71, 100};
constexpr std::array kCompactCases{
    Case::kStatic, Case::kCov100, Case::kCov01, Case::kCov10, Case::kCov25, Case::kCov50,
};
constexpr std::size_t kCaseCount = static_cast<std::size_t>(Case::kCount);
static_assert(kCaseNames.size() == kCaseCount);
static_assert(static_cast<std::size_t>(Case::kCov01) + kCoverageSides.size() == kCaseCount);

enum class State { kRunning, kSummary };

struct CaseStats {
  std::array<uint32_t, kSampleFrames> frame_us{};
  uint64_t render_us = 0;
  uint64_t present_us = 0;
  uint64_t dirty_rects = 0;
  uint64_t dirty_pixels = 0;
  uint64_t replayed_pixels = 0;
  int idle_frames = 0;
  int errors = 0;

  void Record(int sample, const ExampleFrameReport& report, bool canvas_error) {
    frame_us[sample] = report.frame_us;
    render_us += report.render_us;
    present_us += report.present_us;
    dirty_rects += report.stats.dirty_rect_count;
    dirty_pixels += report.stats.dirty_pixels;
    replayed_pixels += report.stats.replayed_pixels;
    idle_frames += report.stats.status == RenderStatus::kIdle;
    const auto status = report.stats.status;
    errors += canvas_error || (status != RenderStatus::kOk && status != RenderStatus::kIdle);
  }

  uint32_t Percentile(int pct) const { return frame_us[(pct * kSampleFrames - 1) / 100]; }

  double DirtyPercent(int screen_pixels) const {
    return 100.0 * dirty_pixels / (static_cast<double>(kSampleFrames) * screen_pixels);
  }
};

Point At(int x, int y) { return {static_cast<int16_t>(x), static_cast<int16_t>(y)}; }

Rect Bounds(int x, int y, int width, int height) {
  return {static_cast<int16_t>(x), static_cast<int16_t>(y), static_cast<int16_t>(width),
          static_cast<int16_t>(height)};
}

Rect Cell(const Rect& area, int index, int columns, int rows) {
  const int col = index % columns;
  const int row = index / columns;
  const int x = area.width * col / columns;
  const int y = area.height * row / rows;
  return Bounds(area.x + x, area.y + y, area.width * (col + 1) / columns - x,
                area.height * (row + 1) / rows - y);
}

Point Center(const Rect& area) { return At(area.x + area.width / 2, area.y + area.height / 2); }

Rect Place(const Rect& area, Point center, int width, int height) {
  width = std::clamp(width, 1, int{area.width});
  height = std::clamp(height, 1, int{area.height});
  return Bounds(std::clamp(center.x - width / 2, int{area.x}, area.Right() - width),
                std::clamp(center.y - height / 2, int{area.y}, area.Bottom() - height),
                width, height);
}

Point Origin(const Rect& area) { return {area.x, area.y}; }

Color Tint(int index, uint8_t alpha = 255) {
  auto color = kPalette[index % kPalette.size()];
  color.a = alpha;
  return color;
}

int Radius(const Rect& area) { return std::max(1, std::min(area.width, area.height) / 3); }

class BenchmarkApp final : public IExampleApp {
 public:
  const char* Name() const override { return "l1_benchmark"; }

  bool Init(const ExampleHostContext& host) override {
    const auto& caps = host.caps;
    if (caps.width < 64 || caps.height < 64 ||
        (caps.format != PixelFormat::kRgb565 && caps.format != PixelFormat::kRgb565Swapped)) {
      return false;
    }
    screen_ = {0, 0, caps.width, caps.height};
    const int margin_x = caps.mask == nullptr ? 1 : caps.width / 6;
    const int margin_y = caps.mask == nullptr ? 1 : caps.height / 6;
    safe_ = Bounds(margin_x, margin_y, caps.width - 2 * margin_x, caps.height - 2 * margin_y);
    MakeAssets(caps.format);
    texture_view_ =
        SurfaceView::FromRgb565(texture_.data(), kAssetSize, kAssetSize, kAssetSize, caps.format);
    Restart();
    return true;
  }

  void Update(uint32_t, uint32_t) override {}

  void Render(Canvas& canvas) override {
    if (screen_.Empty()) {
      return;
    }
    frame_error_ = false;
    arena_.Reset();
    auto* previous_arena = canvas.GetFrameArena();
    canvas.SetFrameArena(&arena_);
    Draw(canvas.Clear(1, kBgColor));
    if (state_ == State::kSummary) {
      DrawSummary(canvas);
      needs_redraw_ = false;
    } else {
      DrawCase(canvas);
    }
    frame_error_ |= canvas.TruncatedTextCount() != 0 || canvas.IgnoredTransformCount() != 0;
    canvas.SetFrameArena(previous_arena);
  }

  void OnFrameComplete(const ExampleFrameReport& report) override {
    if (!needs_redraw_ || state_ != State::kRunning) {
      return;
    }
    auto& stats = results_[case_index_];
    if (case_frame_index_ >= kWarmupFrames) {
      stats.Record(case_frame_index_ - kWarmupFrames, report, frame_error_);
    }
    if (++case_frame_index_ == kWarmupFrames + kSampleFrames) {
      std::sort(stats.frame_us.begin(), stats.frame_us.end());
      case_frame_index_ = 0;
      if (++case_index_ == kCaseCount) {
        state_ = State::kSummary;
        PrintReport();
      }
    }
  }

  void OnInput(const core::InputEvent& event) override {
    if (state_ == State::kSummary &&
        (event.type == core::InputEventType::kPointerDown ||
         event.type == core::InputEventType::kKeyDown)) {
      Restart();
    }
  }

  bool NeedsRedraw() const override { return needs_redraw_; }

 private:
  void Restart() {
    results_.fill({});
    case_index_ = 0;
    case_frame_index_ = 0;
    state_ = State::kRunning;
    needs_redraw_ = true;
    frame_error_ = false;
  }

  void MakeAssets(PixelFormat format) {
    for (int y = 0; y < kAssetSize; ++y) {
      for (int x = 0; x < kAssetSize; ++x) {
        const int index = y * kAssetSize + x;
        const int edge = std::min({x, y, kAssetSize - 1 - x, kAssetSize - 1 - y});
        const bool light = (x / 4 + y / 4) % 2 == 0;
        const uint16_t rgb = edge < 3 ? static_cast<uint16_t>((x << 11) | (y << 6) | (31 - x))
                                      : (light ? 0xF64C : 0x2477);
        if (format == PixelFormat::kRgb565Swapped) {
          auto* bytes = reinterpret_cast<unsigned char*>(&texture_[index]);
          bytes[0] = static_cast<unsigned char>(rgb >> 8);
          bytes[1] = static_cast<unsigned char>(rgb);
        } else {
          texture_[index] = rgb;
        }
        const int dx = 2 * x - (kAssetSize - 1);
        const int dy = 2 * y - (kAssetSize - 1);
        mask_[index] = static_cast<uint8_t>(
            std::clamp((31 * 31 - dx * dx - dy * dy) * 255 / (31 * 31 - 21 * 21), 0, 255));
      }
    }
  }

  int Wave(int offset, int extent) const {
    const int phase = (case_frame_index_ + offset) % (4 * extent);
    return std::min(phase, 4 * extent - phase) - extent;
  }

  Point Move(Point center, int index, int extent_x, int extent_y) const {
    return At(center.x + Wave(index * 3, extent_x), center.y + Wave(index * 5 + 1, extent_y));
  }

  void Draw(bool ok) { frame_error_ |= !ok; }

  void DrawCase(Canvas& canvas) {
    switch (static_cast<Case>(case_index_)) {
      case Case::kSolidRect:
        DrawSolidRects(canvas);
        break;
      case Case::kAlphaRect:
        DrawAlphaRects(canvas);
        break;
      case Case::kSdfRoundRect:
        DrawRoundRects(canvas);
        break;
      case Case::kArcLine:
        DrawArcsAndLines(canvas);
        break;
      case Case::kBlitNineSlice:
        DrawBlits(canvas);
        break;
      case Case::kMaskText:
        DrawMasksAndText(canvas);
        break;
      case Case::kStatic:
        DrawBackground(canvas, 6, 4);
        break;
      case Case::kSmallPatch:
        DrawSmallPatch(canvas);
        break;
      case Case::kFragmented:
        DrawFragments(canvas);
        break;
      case Case::kOverlapAlpha:
        DrawOverlaps(canvas);
        break;
      case Case::kCov01:
      case Case::kCov10:
      case Case::kCov25:
      case Case::kCov50:
      case Case::kCov100:
        DrawCoverage(canvas, kCoverageSides[case_index_ - static_cast<std::size_t>(Case::kCov01)]);
        break;
      case Case::kCount:
        break;
    }
  }

  void DrawSolidRects(Canvas& canvas) {
    for (int i = 0; i < 24; ++i) {
      const Rect cell = Cell(safe_, i, 6, 4);
      const Point center = Move(Center(cell), i, std::max(1, cell.width / 8),
                                std::max(1, cell.height / 8));
      Draw(canvas.FillRect(2 + i, Place(cell, center, cell.width * 2 / 3, cell.height * 2 / 3),
                           Tint(i)));
    }
  }

  void DrawAlphaRects(Canvas& canvas) {
    for (int i = 0; i < 16; ++i) {
      const Point center = Move(Center(Cell(safe_, i, 4, 4)), i, std::max(1, safe_.width / 18),
                                std::max(1, safe_.height / 18));
      Draw(canvas.FillRect(2 + i, Place(safe_, center, safe_.width / 3, safe_.height / 3),
                           Tint(i, i % 2 == 0 ? 96 : 160)));
    }
  }

  void DrawRoundRects(Canvas& canvas) {
    for (int i = 0; i < 16; ++i) {
      const Rect cell = Cell(safe_, i, 4, 4);
      const Point center = Move(Center(cell), i, std::max(1, cell.width / 10),
                                std::max(1, cell.height / 10));
      const Rect rect = Place(cell, center, cell.width * 3 / 4, cell.height * 3 / 4);
      Draw(canvas.RoundRect(2 + i, rect, Radius(rect), Tint(i, i % 4 < 2 ? 255 : 160),
                            i % 2 == 0 ? 0 : 2, Tint(i + 2)));
    }
  }

  void DrawArcsAndLines(Canvas& canvas) {
    for (int i = 0; i < 8; ++i) {
      const Rect cell = Cell(safe_, i, 4, 2);
      const int start = (i * 460 + case_frame_index_ * 85) % 3600;
      Draw(canvas.Arc(2 + i, Center(cell), Radius(cell), 2 + i % 3, start, start + 2150, Tint(i)));
    }
    for (int i = 0; i < 12; ++i) {
      const Rect cell = Cell(safe_, i, 4, 3);
      const int extent = std::max(1, cell.height / 6);
      const int offset = 3 + extent + Wave(i, extent);
      Draw(canvas.Line(10 + i, At(cell.x + 3, cell.Bottom() - 4),
                       At(cell.Right() - 4, cell.y + offset), 2 + i % 3, Tint(i + 2)));
    }
  }

  void DrawBlits(Canvas& canvas) {
    for (int i = 0; i < 12; ++i) {
      const Rect cell = Cell(safe_, i, 4, 3);
      const Point center = Move(Center(cell), i, std::max(1, cell.width / 10),
                                std::max(1, cell.height / 10));
      Draw(canvas.BlitSurface(2 + i, texture_view_,
                              Origin(Place(safe_, center, kAssetSize, kAssetSize))));
    }
    for (int i = 0; i < 3; ++i) {
      const Rect cell = Cell(safe_, i + 3, 3, 2);
      const Point center = Move(Center(cell), i, std::max(1, cell.width / 10),
                                std::max(1, cell.height / 10));
      const Rect dst = Place(safe_, center, std::max(18, cell.width * 3 / 4),
                             std::max(18, cell.height / 2));
      Draw(canvas.BlitNineSlice(16 + i * 16, texture_view_, {0, 0, kAssetSize, kAssetSize},
                                {8, 8, 8, 8}, dst));
    }
  }

  void DrawMasksAndText(Canvas& canvas) {
    for (int i = 0; i < 10; ++i) {
      const Rect cell = Cell(safe_, i, 5, 2);
      const Point center = Move(Center(cell), i, std::max(1, cell.width / 16),
                                std::max(1, cell.height / 16));
      const Point dst = Origin(Place(safe_, center, kAssetSize, kAssetSize));
      Draw(canvas.AlphaMask(2 + i, dst, mask_.data(), kAssetSize, kAssetSize, kAssetSize, 8,
                            Tint(i)));
    }
    for (int i = 0; i < 12; ++i) {
      const Rect cell = Cell(safe_, i, 2, 6);
      char label[32];
      if (cell.width >= 18 * kGlyphAdvance) {
        std::snprintf(label, sizeof(label), "MASK %02d FRAME %02d", i + 1, case_frame_index_);
      } else {
        std::snprintf(label, sizeof(label), "%c%02d", 'A' + i, case_frame_index_);
      }
      const int width = static_cast<int>(std::strlen(label)) * kGlyphAdvance - 1;
      Draw(canvas.Text(12 + i, Origin(Place(cell, Center(cell), width, 7)), label, 1, kTextColor));
    }
  }

  void DrawBackground(Canvas& canvas, int columns, int rows) {
    for (int i = 0; i < columns * rows; ++i) {
      const Rect cell = Cell(safe_, i, columns, rows);
      const Rect rect = Place(cell, Center(cell), cell.width * 4 / 5, cell.height * 4 / 5);
      const Color color = Color::Lerp(kBgColor, Tint(i), 0.55f);
      Draw(i % 2 == 0 ? canvas.FillRect(2 + i, rect, color)
                      : canvas.RoundRect(2 + i, rect, Radius(rect), color));
    }
  }

  void DrawSmallPatch(Canvas& canvas) {
    DrawBackground(canvas, 6, 4);
    const Point center = Move(Center(safe_), 0, std::max(1, safe_.width / 5),
                              std::max(1, safe_.height / 5));
    Draw(canvas.FillRect(26, Place(safe_, center, screen_.width / 5, screen_.height / 5), Tint(1)));
  }

  void DrawFragments(Canvas& canvas) {
    DrawBackground(canvas, 4, 4);
    for (int i = 0; i < 10; ++i) {
      const Rect cell = Cell(safe_, i, 5, 2);
      const Point center = Move(Center(cell), i, std::max(1, cell.width / 16),
                                std::max(1, cell.height / 20));
      Draw(canvas.FillRect(18 + i, Place(cell, center, cell.width / 5, cell.height / 10), Tint(i)));
    }
  }

  void DrawOverlaps(Canvas& canvas) {
    DrawBackground(canvas, 5, 4);
    const Point center = Center(safe_);
    const int x = (2 * case_frame_index_ - (kWarmupFrames + kSampleFrames - 1)) * safe_.width /
                  (4 * (kWarmupFrames + kSampleFrames));
    const int y = (2 * case_frame_index_ - (kWarmupFrames + kSampleFrames - 1)) * safe_.height /
                  (4 * (kWarmupFrames + kSampleFrames));
    for (int i = 0; i < 4; ++i) {
      const Point offset = At(center.x + (i % 2 == 0 ? x : -x),
                              center.y + (i < 2 ? y : -y));
      const Rect rect = Place(safe_, offset, safe_.width / 3, safe_.height / 3);
      Draw(canvas.RoundRect(22 + i, rect, Radius(rect), Tint(i, 128)));
    }
  }

  void DrawCoverage(Canvas& canvas, int side_pct) {
    const Rect rect = Place(screen_, Center(screen_), (screen_.width * side_pct + 50) / 100,
                            (screen_.height * side_pct + 50) / 100);
    Draw(canvas.FillRect(2, rect, Tint(case_frame_index_ % 2 == 0 ? 2 : 3)));
  }

  bool Passed() const {
    const auto& static_result = results_[static_cast<std::size_t>(Case::kStatic)];
    return (static_result.idle_frames == kSampleFrames || static_result.dirty_pixels == 0) &&
           std::all_of(results_.begin(), results_.end(),
                       [](const CaseStats& result) { return result.errors == 0; });
  }

  template <typename... Args>
  void AppendReport(std::size_t& used, const char* format, Args... args) {
    const std::size_t available = report_.size() - used;
    const int written = std::snprintf(report_.data() + used, available, format, args...);
    if (written > 0) {
      used += std::min(static_cast<std::size_t>(written), available - 1);
    }
  }

  void PrintReport() {
    std::size_t used = 0;
    AppendReport(used, "MCUI L1 benchmark | %dx%d | %s | %d samples per case\n",
                 screen_.width, screen_.height,
                 texture_view_.format == PixelFormat::kRgb565 ? "RGB565" : "RGB565Swapped",
                 kSampleFrames);
    AppendReport(used, "%-18s %10s %10s %10s %10s %12s %12s %11s %10s %12s %5s %5s\n",
                 "case", "p50_us", "p95_us", "p99_us", "max_us", "render_us", "present_us",
                 "dirty_rects", "dirty_pct", "replayed_px", "idle", "err");
    for (std::size_t i = 0; i < kCaseCount; ++i) {
      constexpr double kSamples = kSampleFrames;
      const auto& stats = results_[i];
      AppendReport(used,
                   "%-18s %10" PRIu32 " %10" PRIu32 " %10" PRIu32 " %10" PRIu32
                   " %12.1f %12.1f %11.1f %9.1f%% %12.1f %5d %5d\n",
                   kCaseNames[i], stats.Percentile(50), stats.Percentile(95), stats.Percentile(99),
                   stats.frame_us.back(), stats.render_us / kSamples, stats.present_us / kSamples,
                   stats.dirty_rects / kSamples, stats.DirtyPercent(screen_.Area()),
                   stats.replayed_pixels / kSamples, stats.idle_frames, stats.errors);
    }
    const auto& static_result = results_[static_cast<std::size_t>(Case::kStatic)];
    if (static_result.idle_frames != kSampleFrames && static_result.dirty_pixels != 0) {
      AppendReport(used, "%s", "C01_Static failed the zero-damage check.\n");
    }
    if (std::any_of(results_.begin(), results_.end(),
                    [](const CaseStats& result) { return result.errors != 0; })) {
      AppendReport(used, "%s", "One or more cases recorded frame errors.\n");
    }
    AppendReport(used, "RESULT: %s\n", Passed() ? "PASS" : "FAIL");
    std::printf("%s", report_.data());
  }

  void DrawSummary(Canvas& canvas) {
    const bool pass = Passed();
    const Color result_color = pass ? Tint(2) : Tint(0);
    constexpr int kMetricChars = 22;
    constexpr int kFullHeight = (1 + static_cast<int>(kCaseCount)) * kLineHeight + 2;
    const int scale = std::clamp(std::min(safe_.width / (kMetricChars * kGlyphAdvance),
                                         safe_.height / kFullHeight), 1, 4);
    const int advance = kGlyphAdvance * scale;
    const int line_height = kLineHeight * scale;
    const int chars = (safe_.width + scale) / advance;
    uint32_t id = 2;
    int y = safe_.y;
    const auto heading = [&](const char* text) {
      Draw(canvas.Text(id++, At(safe_.x, y), text, scale, result_color));
      y += line_height;
    };
    if (chars >= 18) {
      heading(pass ? "MCUI L1 BENCH PASS" : "MCUI L1 BENCH FAIL");
    } else {
      heading("MCUI L1");
      if (chars >= 10) {
        heading(pass ? "BENCH PASS" : "BENCH FAIL");
      } else {
        heading("BENCH");
        heading(pass ? "PASS" : "FAIL");
      }
    }

    y += 2 * scale;
    const int rows = (safe_.Bottom() - y) / line_height;
    const int columns = rows < static_cast<int>(kCaseCount) && chars >= 34 ? 2 : 1;
    const int column_width = safe_.width / columns;
    const int line_chars = (column_width + scale) / advance;
    const bool all_cases = rows * columns >= static_cast<int>(kCaseCount);
    const int count = all_cases ? static_cast<int>(kCaseCount)
                                : std::min(rows * columns, static_cast<int>(kCompactCases.size()));
    for (int i = 0; i < count; ++i) {
      const auto index = all_cases ? static_cast<std::size_t>(i)
                                   : static_cast<std::size_t>(kCompactCases[i]);
      char text[48];
      SummaryLine(text, sizeof(text), index, line_chars);
      Draw(canvas.Text(id++, At(safe_.x + i / rows * column_width, y + i % rows * line_height),
                       text, scale, kTextColor));
    }
  }

  void SummaryLine(char* text, std::size_t size, std::size_t index, int chars) const {
    const auto& stats = results_[index];
    const auto dirty_pct = static_cast<int>(stats.DirtyPercent(screen_.Area()) + 0.5);
    const auto first_coverage = static_cast<std::size_t>(Case::kCov01);
    const bool coverage = index >= first_coverage;
    const char* label = kCaseNames[index] + (coverage ? sizeof("C05_Cov") - 1 : 0);
    const int label_length = coverage ? static_cast<int>(std::strlen(label)) : 3;
    const int length = std::snprintf(text, size, "%.*s P50=%" PRIu32 "US D=%d%%", label_length,
                                     label, stats.Percentile(50), dirty_pct);
    if (length <= chars) {
      return;
    }
    if (index == static_cast<std::size_t>(Case::kStatic)) {
      std::snprintf(text, size, "%.*s=%d", label_length, label, stats.idle_frames);
    } else if (coverage) {
      std::snprintf(text, size, "D=%d%%", dirty_pct);
    } else {
      std::snprintf(text, size, "%.*s %d%%", label_length, label, dirty_pct);
    }
  }

  Rect screen_{};
  Rect safe_{};
  std::array<uint16_t, kAssetSize * kAssetSize> texture_{};
  std::array<uint8_t, kAssetSize * kAssetSize> mask_{};
  SurfaceView texture_view_{};
  std::array<std::byte, 2048> arena_bytes_{};
  FrameArena arena_{arena_bytes_.data(), arena_bytes_.size()};
  std::array<CaseStats, kCaseCount> results_{};
  std::array<char, 4096> report_{};
  std::size_t case_index_ = 0;
  int case_frame_index_ = 0;
  State state_ = State::kRunning;
  bool frame_error_ = false;
  bool needs_redraw_ = false;
};

}

IExampleApp& MCUI_EXAMPLE_ENTRY_FN() {
  static BenchmarkApp app;
  return app;
}

}
