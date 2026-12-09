// Material 3 Expressive chat bubbles, dynamic color themes, and spring motion
// inspired by https://m3.material.io/blog/building-with-m3-expressive and https://m3.material.io/

#include "common/example_app.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string_view>

#include "l1_m3_chat_assets.h"
#include "mooncake_ui/core/animator.h"
#include "mooncake_ui/core/gesture.h"
#include "mooncake_ui/render/frame_arena.h"
#include "mooncake_ui/render/owned_surface.h"
#include "mooncake_ui/render/software_rasterizer.h"

#ifndef MCUI_M3_CHAT_RGB565_CACHE
#ifdef ESP_PLATFORM
#define MCUI_M3_CHAT_RGB565_CACHE 1
#else
#define MCUI_M3_CHAT_RGB565_CACHE 0
#endif
#endif

namespace mcui::examples {
namespace {
namespace assets = m3_chat::assets;

using core::GestureEvent;
using core::GestureRecognizer;
using core::GestureType;
using core::InputEvent;
using core::InputEventType;
using core::KeyCode;
using core::ScrollConfig;
using core::ScrollState;
using core::SpringConfig;
using core::SpringState;
using render::BitmapFont;
using render::BlendMode;
using render::Canvas;
using render::Color;
using render::IAllocator;
using render::OwnedSurface;
using render::PixelFormat;
using render::Point;
using render::Rect;
using render::RenderStatus;
using render::SoftwareRasterizer;
using render::StaticDisplayList;
using render::Surface;
using render::SurfaceView;

// Match opaque primitives to the RGB565 stamps on hosts that composite in 32-bit color.
constexpr Color Quantized565(Color color) {
  const int r = (color.r * 31 + 127) / 255;
  const int g = (color.g * 63 + 127) / 255;
  const int b = (color.b * 31 + 127) / 255;
  return Color::FromRgb((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2));
}

constexpr Color Quantized565(uint32_t hex) {
  return Quantized565(Color::FromHex(hex));
}

constexpr SpringConfig kFastSpatial{800.0f, 33.94f};
constexpr SpringConfig kDefaultSpatial{380.0f, 31.19f};
constexpr SpringConfig kSlowSpatial{200.0f, 22.63f};
constexpr SpringConfig kFastEffects{3800.0f, 123.29f};
constexpr uint32_t kStepMs = 4;
constexpr uint32_t kResumeStillMs = 900;
constexpr int kTopFrames = 9;
constexpr int kTailFrames = 13;
constexpr int kBridgeFrames = 9;
constexpr int kTopStart = 4;
constexpr int kTailStart = kTopStart + kTopFrames;
constexpr int kBridgeStart = kTailStart + kTailFrames;
constexpr std::size_t kHistory = 24;
constexpr std::size_t kMaxLines = 4;

enum Speaker { kJames, kMe, kAisha };

struct Persona {
  const char* name;
  const BitmapFont* compact;
  const BitmapFont* portrait;
};

constexpr Persona kPersonas[]{
    {"James", &assets::kJamesCompact, &assets::kJamesPortrait},
    {nullptr, &assets::kMeCompact, &assets::kMePortrait},
    {"Aisha", &assets::kAishaCompact, &assets::kAishaPortrait},
};

struct PersonaColors {
  constexpr PersonaColors(uint32_t fill_hex, uint32_t ink_hex, uint32_t label_hex = 0)
      : fill(Quantized565(fill_hex)), ink(Quantized565(ink_hex)), label(Quantized565(label_hex)) {}

  Color fill;
  Color ink;
  Color label;
};

struct Theme {
  constexpr Theme(uint32_t bg_hex, uint32_t bar_hex, uint32_t border_hex,
                  PersonaColors james, PersonaColors me, PersonaColors aisha)
      : bg(Quantized565(bg_hex)), bar_bg(Quantized565(bar_hex)),
        bar_border(Quantized565(border_hex)), personas{james, me, aisha} {}

  Color bg;
  Color bar_bg;
  Color bar_border;
  PersonaColors personas[3];
};

constexpr Theme kThemes[]{
    // Ice Cyan
    {0xe3f8ff, 0xceeefc, 0xb3e1f5,
     {0xb1b2ff, 0x141474, 0x5b737b}, {0x03c5ff, 0x00347c}, {0xb4dcff, 0x1a4e78, 0x587179}},
    // Sakura Berry
    {0xfff0f5, 0xfce0ea, 0xf5c6d8,
     {0xf4b8d4, 0x5c1036, 0x7d5665}, {0xff6b9e, 0x4a001e}, {0xffd0b8, 0x5c2208, 0x7d5665}},
    // Matcha Botanical
    {0xeafbe9, 0xd5f2d4, 0xb5e3b3,
     {0xb4e4b0, 0x114217, 0x4e6d54}, {0x3ad66e, 0x053816}, {0xbee9d6, 0x0d4732, 0x4e6d54}},
    // Sunlit Amber
    {0xfff6e5, 0xfce9c8, 0xf2d29d,
     {0xffd099, 0x542800, 0x7a6248}, {0xffab2e, 0x472100}, {0xffe187, 0x4d3300, 0x7a6248}},
    // Dusk Midnight
    {0x12131c, 0x1f2233, 0x323752,
     {0x433e85, 0xebe9ff, 0x98a0bc}, {0x009ce0, 0xe8f9ff}, {0x284c75, 0xdceeff, 0x98a0bc}},
};
constexpr int kThemeCount = std::size(kThemes);

struct Beat {
  Speaker speaker;
  uint32_t wait_ms;
  const char* text;
};

constexpr Beat kScript[]{
    {kJames, 1720, "Wait, is this really running\non an MCU without a GPU?"},
    {kMe, 1420, "Pure software RGB565!"},
    {kMe, 680, "Zero malloc in the render loop"},
    {kAisha, 1680, "Hold on, those bubble tails\nactually morph like jelly"},
    {kAisha, 780, "How are the curves so crisp?"},
    {kJames, 1340, "Pre-baked SDF corner stamps"},
    {kMe, 1960, "Four tiny cached corners"},
    {kMe, 580, "Three opaque fill rects"},
    {kMe, 740, "Zero vector math per frame!"},
    {kAisha, 1280, "Okay that’s a clever hack"},
    {kJames, 2480, "Did you tune the springs\nby hand or use the spec?"},
    {kAisha, 1520, "Material 3 Expressive tokens"},
    {kAisha, 720, "k = 800, zeta = 0.6 for pop"},
    {kMe, 1760, "Try tapping the theme pills\nup top while it’s moving"},
    {kJames, 1460, "Whoa, instant palette swap"},
    {kJames, 640, "Not even a frame hiccup"},
    {kMe, 1880, "17-entry LUT recolor"},
    {kMe, 560, "Reuses the same buffers"},
    {kAisha, 920, "And the avatar glides down\nto the newest bubble!"},
    {kAisha, 660, "Wait, try flinging the list"},
    {kJames, 2240, "Ooh, inertial scroll + bounce"},
    {kMe, 1120, "Auto-chat pauses politely"},
    {kMe, 620, "Resumes back at the bottom"},
    {kAisha, 2120, "Okay, stop tweaking damping\nand push the branch already"},
    {kJames, 1560, "One more spring tweak?"},
    {kJames, 680, "Just 5% more bounce..."},
    {kMe, 1820, "You said that an hour ago,\nlet’s flash the board!"},
    {kAisha, 1320, "Green across all 6 gates"},
    {kAisha, 760, "37% flash partition still free"},
    {kJames, 2960, "Ship it. Best tiny screen ever"},
};

Point At(int x, int y) {
  return {static_cast<int16_t>(x), static_cast<int16_t>(y)};
}

Rect Box(int x, int y, int width, int height) {
  return {static_cast<int16_t>(x), static_cast<int16_t>(y), static_cast<int16_t>(width),
          static_cast<int16_t>(height)};
}

int Round(float value) {
  return static_cast<int>(std::lround(value));
}

bool Corner(float x, float y, float radius) {
  const float dx = std::max(radius - x, 0.0f);
  const float dy = std::max(radius - y, 0.0f);
  return dx * dx + dy * dy <= radius * radius;
}

// Coordinates measure inward from the sender side and upward from the bottom edge.
bool Tail(float x, float y, float small, float extension, float scale, float amount) {
  if (amount == 0.0f) {
    return Corner(x, y, small);
  }
  const float lip = extension * amount;
  const float rise = 14.0f * scale * amount;
  const float foot = std::min(lip * 0.5f, 3.5f * scale);
  const float shoulder = std::min(lip * 0.94f, rise - foot);
  float inset = 0.0f;
  if (y < foot) {
    const float dy = foot - y;
    inset = -lip + foot - std::sqrt(std::max(foot * foot - dy * dy, 0.0f));
  } else if (y > rise - shoulder) {
    const float drop = rise - y;
    const float dy = std::clamp(1.0f - drop / shoulder, 0.0f, 1.0f);
    // A short tangent fillet joins the body to the convex shoulder of the ear.
    const float fillet = std::min(drop / (scale * amount), 1.0f);
    inset = -lip * std::sqrt(1.0f - dy * dy) * fillet * (2.0f - fillet);
  } else {
    inset = -lip;
  }
  const float radius = small * (1.0f - amount);
  if (y < radius) {
    const float dy = radius - y;
    inset += radius - std::sqrt(std::max(radius * radius - dy * dy, 0.0f));
  }
  return x >= inset;
}

template <typename Pixel>
uint16_t BakePixel(int x, int y, Pixel sample) {
  int r = 0;
  int g = 0;
  int b = 0;
  for (int sy = 0; sy < 4; ++sy) {
    for (int sx = 0; sx < 4; ++sx) {
      const Color color = sample(x + (sx + 0.5f) / 4, y + (sy + 0.5f) / 4);
      r += color.r;
      g += color.g;
      b += color.b;
    }
  }
  return Quantized565(Color::FromRgb((r + 8) / 16, (g + 8) / 16, (b + 8) / 16)).ToRgb565();
}

Color Portrait(float x, float y, Speaker speaker, Color bg) {
  const auto oval = [=](float cx, float cy, float rx, float ry) {
    const float dx = (x - cx) / rx;
    const float dy = (y - cy) / ry;
    return dx * dx + dy * dy <= 1.0f;
  };
  if (!oval(50, 50, 50, 50)) {
    return bg;
  }

  if (speaker == kJames) {
    Color pixel = Color::FromHex(0xf3d49c);
    if (oval(50, 99, 44, 28)) {
      pixel = Color::FromHex(0xc6623b);
    }
    if (oval(50, 95, 21, 18)) {
      pixel = Color::FromHex(0xfbe8c8);
    }
    if (oval(50, 72, 11, 16)) {
      pixel = Color::FromHex(0x8d5238);
    }
    if (oval(52, 34, 24, 21)) {
      pixel = Color::FromHex(0x2c1d1a);
    }
    const bool face = oval(48, 47, 19.5f, 23.5f);
    if (face || oval(67, 49, 4.5f, 6.5f)) {
      pixel = Color::FromHex(0xb8764d);
    }
    if (face && y > 54.0f && !oval(44, 48, 13.5f, 11.5f)) {
      pixel = Color::FromHex(0x3a251f);
    }
    if (oval(40, 44, 2.3f, 2.6f) || oval(52, 43.5f, 2.3f, 2.6f)) {
      pixel = Color::FromHex(0x2c1d1a);
    }
    if (oval(45.5f, 55.5f, 4.4f, 1.4f)) {
      pixel = Color::FromHex(0x6d3b2b);
    }
    return pixel;
  }

  Color pixel = Color::FromHex(0xc76be2);
  if (oval(50, 49, 32, 34)) {
    pixel = Color::FromHex(0x311554);
  }
  if (oval(52, 100, 40, 28)) {
    pixel = Color::FromHex(0x6a2999);
  }
  if (oval(52, 95, 19, 17)) {
    pixel = Color::FromHex(0xf2b7f4);
  }
  if (oval(51, 72, 10, 15)) {
    pixel = Color::FromHex(0xc974b8);
  }
  if (oval(51, 47, 19, 23)) {
    pixel = Color::FromHex(0xeea1d5);
  }
  if ((oval(45, 28, 26, 17) || oval(31, 44, 12, 20)) && !oval(55, 50, 18, 20)) {
    pixel = Color::FromHex(0x311554);
  }
  if (oval(46, 47, 2.4f, 2.7f) || oval(59.5f, 46.5f, 2.4f, 2.7f)) {
    pixel = Color::FromHex(0x311554);
  }
  if (oval(53.5f, 57, 4.6f, 1.7f)) {
    pixel = Color::FromHex(0x9b2c78);
  }
  return pixel;
}

struct Geometry {
  float scale = 1.0f;
  int radius = 25;
  int small = 5;
  int tail = 7;
  int gap = 4;
  int avatar = 38;

  int Px(float value) const { return Round(scale * value); }

  Rect Tile(int stamp) const {
    if (stamp < kBridgeStart) {
      return Box(0, radius * stamp, stamp < kTailStart ? radius : radius + tail, radius);
    }
    return Box(0, radius * kBridgeStart + gap * (stamp - kBridgeStart), radius + tail, gap);
  }
};

class SpriteCache {
 public:
  void Bake(IAllocator& allocator, const Geometry& g, const Theme& theme,
            const BitmapFont* label_font) {
    for (int i = 0; i < 3; ++i) {
      const auto speaker = static_cast<Speaker>(i);
      const auto& colors = theme.personas[i];
      BakeSkin(allocator, g, speaker, colors.fill, theme.bg);
      if (speaker != kMe) {
        BakeAvatar(allocator, g.avatar, speaker, theme.bg);
        if (label_font != nullptr) {
          BakeLabel(allocator, speaker, *label_font, colors.label, theme.bg);
        }
      }
    }
  }

  uint32_t SkinVersion(Speaker speaker) const { return skins_[speaker].Version(); }
  uint32_t AvatarVersion(Speaker speaker) const { return avatars_[speaker].Version(); }

  SurfaceView Stamp(const Geometry& g, Speaker speaker, int stamp) const {
    const auto atlas = skins_[speaker].View();
    const auto tile = g.Tile(stamp);
    return {atlas.RowBytes(tile.y), tile.width, tile.height, atlas.stride_bytes, atlas.format};
  }

  SurfaceView Avatar(Speaker speaker) const { return avatars_[speaker].View(); }

  bool DrawLabel(Canvas& canvas, Speaker speaker, uint32_t id, Point origin) const {
    const auto& label = labels_[speaker];
    const auto offset = label_offsets_[speaker];
    return label.Valid() &&
           canvas.BlitSurface(id, label.View(), At(origin.x + offset.x, origin.y + offset.y),
                              label.Version(), BlendMode::kSrc);
  }

  void Release() {
    for (auto& skin : skins_) {
      skin.Destroy();
    }
    for (auto& coverage : coverage_) {
      coverage.Destroy();
    }
    for (auto& avatar : avatars_) {
      avatar.Destroy();
    }
    for (auto& label : labels_) {
      label.Destroy();
    }
  }

 private:
  void BakeSkin(IAllocator& allocator, const Geometry& g, Speaker speaker, Color fill, Color bg) {
    auto& skin = skins_[speaker];
    const int width = g.radius + g.tail;
    const int height = g.Tile(kBridgeStart + kBridgeFrames - 1).Bottom();
    if (!skin.Valid() &&
        skin.Create(allocator, width, height, PixelFormat::kRgb565) != RenderStatus::kOk) {
      return;
    }
    auto& coverage = coverage_[speaker];
    const bool bake_coverage = !coverage.Valid() &&
        coverage.Create(allocator, width, height, PixelFormat::kAlpha8) == RenderStatus::kOk;
    const auto coverage_surface = coverage.MutableSurface();
    const auto surface = skin.MutableSurface();
    std::array<uint16_t, 17> palette;
    for (int i = 0; i <= 16; ++i) {
      const auto mix = [i](int a, int b) { return (a * (16 - i) + b * i + 8) / 16; };
      palette[i] = Quantized565(Color::FromRgb(mix(bg.r, fill.r), mix(bg.g, fill.g),
                                               mix(bg.b, fill.b))).ToRgb565();
    }
    for (int stamp = 0; stamp < kBridgeStart + kBridgeFrames; ++stamp) {
      const auto tile = g.Tile(stamp);
      for (int y = 0; y < tile.height; ++y) {
        auto* row = surface.RowPtr(tile.y + y);
        auto* coverage_row = coverage_surface.RowAlpha8(tile.y + y);
        for (int x = 0; x < tile.width; ++x) {
          int samples = 0;
          if (bake_coverage || coverage_row == nullptr) {
            for (int sy = 0; sy < 4; ++sy) {
              for (int sx = 0; sx < 4; ++sx) {
                samples += Inside(g, speaker, stamp, x + (sx + 0.5f) / 4, y + (sy + 0.5f) / 4);
              }
            }
            if (coverage_row != nullptr) {
              coverage_row[x] = static_cast<uint8_t>(samples);
            }
          } else {
            samples = coverage_row[x];
          }
          row[x] = palette[samples];
        }
      }
    }
    skin.MarkDirty();
  }

  void BakeAvatar(IAllocator& allocator, int d, Speaker speaker, Color bg) {
    auto& avatar = avatars_[speaker];
    if (!avatar.Valid() &&
        avatar.Create(allocator, d, d, PixelFormat::kRgb565) != RenderStatus::kOk) {
      return;
    }
    const auto surface = avatar.MutableSurface();
    const float factor = 100.0f / d;
    for (int y = 0; y < d; ++y) {
      auto* row = surface.RowPtr(y);
      for (int x = 0; x < d; ++x) {
        row[x] = BakePixel(x, y, [=](float sx, float sy) {
          return Portrait(sx * factor, sy * factor, speaker, bg);
        });
      }
    }
    avatar.MarkDirty();
  }

  void BakeLabel(IAllocator& allocator, Speaker speaker, const BitmapFont& font, Color ink,
                 Color bg) {
    const auto& persona = kPersonas[speaker];
    StaticDisplayList<1> commands;
    Canvas measure(commands.List(), Box(0, 0, 1, 1));
    if (!measure.Text(1, {}, persona.name, font, ink)) {
      return;
    }
    const auto bounds = commands.List().Data()[0].bounds;
    auto& label = labels_[speaker];
    if (!label.Valid() &&
        label.Create(allocator, bounds.width, bounds.height, PixelFormat::kRgb565) !=
            RenderStatus::kOk) {
      return;
    }
    commands.List().Clear();
    Canvas canvas(commands.List(), Box(0, 0, bounds.width, bounds.height));
    SoftwareRasterizer rasterizer;
    if (canvas.Text(1, At(-bounds.x, -bounds.y), persona.name, font, ink) &&
        label.RenderTo(rasterizer, commands.List(), bg) == RenderStatus::kOk) {
      label_offsets_[speaker] = At(bounds.x, bounds.y);
    } else {
      label.Destroy();
    }
  }

  static bool Inside(const Geometry& g, Speaker speaker, int stamp, float x, float y) {
    if (stamp < kTopStart) {
      const float from_side = stamp % 2 == 0 ? x : g.radius - x;
      const float from_end = stamp < 2 ? y : g.radius - y;
      return Corner(from_side, from_end, g.radius);
    }
    const bool left = speaker != kMe;
    if (stamp < kTailStart) {
      const float from_side = left ? x : g.radius - x;
      const float t = (stamp - kTopStart) / static_cast<float>(kTopFrames - 1);
      return Corner(from_side, y, std::lerp(g.radius, g.small, t));
    }
    const float inward = (left ? x : g.radius + g.tail - x) - g.tail;
    if (stamp < kBridgeStart) {
      const float t = (stamp - kTailStart) / static_cast<float>(kTailFrames - 1);
      return Tail(inward, g.radius - y, g.small, g.tail, g.scale, t);
    }
    const float amount = (stamp - kBridgeStart) / static_cast<float>(kBridgeFrames - 1);
    const float waist = std::sin(3.14159265f * y / g.gap);
    const float reach = (g.radius + g.tail * amount * 0.55f) * std::sqrt(amount);
    return inward >= g.radius - reach * (1.0f - 0.52f * waist);
  }

  // OwnedSurface exposes the atlas through a borrowed, read-only view at record time.
  std::array<OwnedSurface, 3> skins_;
  std::array<OwnedSurface, 3> coverage_;
  std::array<OwnedSurface, 3> avatars_;
  std::array<OwnedSurface, 3> labels_;
  std::array<Point, 3> label_offsets_{};
};

struct LineLayout {
  std::array<char, 80> bytes{};
};

struct Bubble {
  uint32_t id = 0;
  Speaker speaker = kJames;
  int y = 0;
  int width = 0;
  int height = 0;
  bool first = true;
  std::array<LineLayout, kMaxLines> lines{};
  int line_count = 0;
  SpringState top;
  SpringState tail;
  SpringState bridge;
  SpringState entry;
  SpringState ink;
  SpringState avatar;
  OwnedSurface cache;
  bool cache_valid = false;
  bool cache_attempted = false;
};

void WrapText(Bubble& bubble, const BitmapFont& font, std::string_view text, int max_width) {
  while (!text.empty() && bubble.line_count < static_cast<int>(bubble.lines.size())) {
    auto& line = bubble.lines[bubble.line_count++].bytes;
    std::size_t cursor = 0;
    std::size_t fit = 0;
    std::size_t space = 0;
    int width = 0;
    while (cursor < text.size() && text[cursor] != '\n') {
      if (text[cursor] == ' ') {
        space = cursor;
      }
      const auto* glyph = font.FindGlyph(render::DecodeUtf8Next(text.data(), text.size(), cursor));
      width += glyph != nullptr ? glyph->x_advance : 0;
      if ((width > max_width || cursor >= line.size()) && fit != 0) {
        break;
      }
      fit = cursor;
    }
    const bool wrapped = fit < text.size() && text[fit] != '\n';
    const std::size_t end = wrapped && space > 0 ? space : fit;
    std::copy_n(text.data(), end, line.data());
    const int measured = font.MeasureText(line.data(), end).width;
    bubble.width = std::max(bubble.width, measured);
    text.remove_prefix(end);
    while (!text.empty() && (text.front() == ' ' || text.front() == '\n')) {
      text.remove_prefix(1);
    }
  }
}

int Quantize(float value, int frames) {
  return Round(std::clamp(value, 0.0f, 1.0f) * (frames - 1));
}

void Step(SpringState& state, const SpringConfig& spring) {
  if (state.active) {
    state.Step(kStepMs, spring);
  }
}

class ChatApp final : public IExampleApp {
 public:
  const char* Name() const override { return "l1_m3_chat"; }

  bool Init(const ExampleHostContext& host) override {
    Shutdown();
    width_ = host.caps.width;
    height_ = host.caps.height;
    if (width_ < 64 || height_ <= 0) {
      return false;
    }
    geometry_.scale = std::clamp(width_ / 490.0f, 0.75f, 1.85f);
    geometry_.radius = std::min({Px(25), Px(51) / 2, std::max(width_ / 5, 1)});
    geometry_.small = std::min(Px(5), geometry_.radius);
    geometry_.tail = Px(7);
    geometry_.gap = Px(4);
    geometry_.avatar = Px(38);
    const bool portrait_font = geometry_.scale >= 1.25f;
    label_font_ = portrait_font ? &assets::kMePortraitLabel : &assets::kMeCompactLabel;
    for (int i = 0; i < 3; ++i) {
      fonts_[i] = portrait_font ? kPersonas[i].portrait : kPersonas[i].compact;
    }

    gesture_ = GestureRecognizer({host.caps.width, host.caps.height});
    // The precomposited glyphs require an RGB565 target and a gutter clear of the avatars.
    if (MCUI_M3_CHAT_RGB565_CACHE && host.caps.format == PixelFormat::kRgb565 &&
        Left() - geometry_.tail >= Px(8) + geometry_.avatar) {
      allocator_ = host.allocator;
    }
    sprite_allocator_ = host.allocator;
    toolbar_capture_ = false;
    for (auto& morph : swatch_morph_) {
      morph.SnapTo(0.0f);
    }
    theme_index_ = 0;
    swatch_morph_[theme_index_].SnapTo(1.0f);
    BakeTheme();
    start_ = count_ = next_beat_ = remainder_ms_ = resume_ms_ = 0;
    auto_paused_ = caught_scroll_ = false;
    drag_last_y_ = 0;
    drag_last_ms_ = 0;
    drag_velocity_ = 0.0f;
    next_id_ = 32;
    scroll_config_ = {
        .deceleration = 4.2f,
        .min_velocity = 8.0f,
        .max_overscroll = static_cast<float>(Px(48)),
        .bounce_spring = kDefaultSpatial,
    };
    scroll_ = {};
    follow_.SnapTo(0.0f);
    Append(false);
    return true;
  }

  bool Resize(const ExampleHostContext& host) override {
    const int saved_theme = theme_index_;
    const std::size_t saved_beat = next_beat_;
    const bool saved_paused = auto_paused_;
    if (!Init(host)) {
      return false;
    }
    if (saved_theme >= 0 && saved_theme < static_cast<int>(swatch_morph_.size())) {
      theme_index_ = saved_theme;
      for (auto& morph : swatch_morph_) {
        morph.SnapTo(0.0f);
      }
      swatch_morph_[theme_index_].SnapTo(1.0f);
      BakeTheme();
    }
    while (next_beat_ < saved_beat) {
      Append(false);
    }
    auto_paused_ = saved_paused;
    return true;
  }

  void Shutdown() override {
    for (auto& bubble : bubbles_) {
      bubble = {};
    }
    sprites_.Release();
    sprite_allocator_ = nullptr;
    allocator_ = nullptr;
  }

  void Update(uint32_t dt_ms, uint32_t now_ms) override {
    GestureEvent gestures[2];
    (void)gesture_.Tick(now_ms, gestures, std::size(gestures));
    // Fixed ticks keep spring and script timing independent of the host frame cadence.
    remainder_ms_ += std::min<uint32_t>(dt_ms, 250);
    while (remainder_ms_ >= kStepMs) {
      remainder_ms_ -= kStepMs;
      Tick();
    }
  }

  void OnInput(const InputEvent& event) override {
    if (HandleToolbarInput(event)) {
      return;
    }
    if ((event.type == InputEventType::kKeyDown && event.key == KeyCode::kSelect) ||
        event.type == InputEventType::kEncoderClick) {
      Advance();
    } else if (event.type == InputEventType::kKeyDown &&
               (event.key == KeyCode::kUp || event.key == KeyCode::kDown) && !scroll_.dragging) {
      auto_paused_ = true;
      resume_ms_ = kResumeStillMs;
      follow_.SnapTo(scroll_.offset);
      SyncScrollRange();
      const float kick = static_cast<float>(event.key == KeyCode::kUp ? -1 : 1) * Px(560);
      const float next_velocity = std::clamp(scroll_.velocity + kick, -3200.0f, 3200.0f);
      scroll_.EndDrag(next_velocity);
    } else if (event.type == InputEventType::kEncoderDelta && event.encoder_delta != 0 &&
               !scroll_.dragging) {
      auto_paused_ = true;
      resume_ms_ = kResumeStillMs;
      follow_.SnapTo(scroll_.offset);
      SyncScrollRange();
      const float kick = static_cast<float>(-event.encoder_delta) * Px(420);
      const float next_velocity = std::clamp(scroll_.velocity + kick, -3200.0f, 3200.0f);
      scroll_.EndDrag(next_velocity);
    }

    if (event.type == InputEventType::kPointerDown) {
      caught_scroll_ = scroll_.active;
      drag_last_y_ = event.pos.y;
      drag_last_ms_ = event.timestamp_ms;
      drag_velocity_ = 0.0f;
      if (caught_scroll_) {
        auto_paused_ = true;
        resume_ms_ = kResumeStillMs;
        follow_.SnapTo(scroll_.offset);
        SyncScrollRange();
        scroll_.BeginDrag();
      }
    }

    GestureEvent gestures[2];
    if (event.type == InputEventType::kPointerUp) {
      (void)gesture_.Tick(event.timestamp_ms, gestures, std::size(gestures));
    }
    const auto size = gesture_.ProcessPointer(event, gestures, std::size(gestures));
    for (std::size_t i = 0; i < size; ++i) {
      const auto& item = gestures[i];
      switch (item.type) {
        case GestureType::kTap:
          if (!caught_scroll_) {
            Advance();
          }
          caught_scroll_ = false;
          break;
        case GestureType::kDragStart:
          caught_scroll_ = false;
          auto_paused_ = true;
          resume_ms_ = kResumeStillMs;
          follow_.SnapTo(scroll_.offset);
          SyncScrollRange();
          scroll_.BeginDrag();
          ApplyDragDelta(static_cast<float>(-item.delta.y));
          RecordDragMotion(item.delta.y, event.timestamp_ms);
          drag_last_y_ = item.pos.y;
          break;
        case GestureType::kDragMove:
          if (scroll_.dragging) {
            auto_paused_ = true;
            resume_ms_ = kResumeStillMs;
            const int dy = item.pos.y - drag_last_y_;
            ApplyDragDelta(static_cast<float>(-dy));
            RecordDragMotion(dy, event.timestamp_ms);
            if (dy != 0) {
              drag_last_y_ = item.pos.y;
            }
          }
          break;
        case GestureType::kDragEnd:
          if (scroll_.dragging) {
            auto_paused_ = true;
            resume_ms_ = kResumeStillMs;
            const int dy = item.pos.y - drag_last_y_;
            ApplyDragDelta(static_cast<float>(-dy));
            RecordDragMotion(dy, event.timestamp_ms);
            const int32_t pause_ms = static_cast<int32_t>(event.timestamp_ms - drag_last_ms_);
            const float release_vel = pause_ms >= 80 ? 0.0f : drag_velocity_;
            scroll_.EndDrag(release_vel);
            drag_velocity_ = 0.0f;
          }
          break;
        default:
          break;
      }
    }
    if (event.type == InputEventType::kPointerUp) {
      if (scroll_.dragging) {
        scroll_.EndDrag(0.0f);
      }
      caught_scroll_ = false;
    }
  }

  void Render(Canvas& canvas) override {
    canvas.Clear(1, CurrentTheme().bg);
    DrawToolbar(canvas);
    auto* host_arena = canvas.GetFrameArena();
    if (host_arena == nullptr) {
      text_arena_.Reset();
      canvas.SetFrameArena(&text_arena_);
    }
    const int top_inset = FeedTop();
    const auto feed_clip =
        canvas.EnterClipScope(Box(0, top_inset, width_, std::max(0, height_ - top_inset)));
    const int scroll = Round(scroll_.offset);
    for (std::size_t i = 0; i < count_; ++i) {
      auto& bubble = AtIndex(i);
      const int y = bubble.y - scroll;
      if (!bubble.first && y > top_inset && y - geometry_.gap < height_) {
        DrawBridge(canvas, bubble, y);
      }
      const int slide = bubble.first ? Round((1.0f - Progress(bubble.entry)) * Px(9)) : 0;
      if (y + slide < height_ && y + slide + bubble.height > top_inset) {
        DrawBubble(canvas, bubble, y + slide);
      }
      if (bubble.first && bubble.speaker != kMe) {
        DrawSender(canvas, bubble, y);
      }
    }
    canvas.ExitClipScope(feed_clip);
    canvas.SetFrameArena(host_arena);
  }

 private:
  static float Progress(const SpringState& spring) {
    return std::clamp(spring.value, 0.0f, 1.0f);
  }

  int Px(float value) const { return geometry_.Px(value); }
  int Left() const { return std::min(Px(57), width_ / 4); }
  int Right() const { return width_ - std::min(Px(21), width_ / 8); }

  const Theme& CurrentTheme() const { return kThemes[theme_index_]; }

  void BakeTheme() {
    if (sprite_allocator_ != nullptr) {
      sprites_.Bake(*sprite_allocator_, geometry_, CurrentTheme(),
                    allocator_ != nullptr ? label_font_ : nullptr);
    }
  }

  void SelectTheme(int index) {
    if (index == theme_index_) {
      return;
    }
    theme_index_ = index;
    for (int i = 0; i < kThemeCount; ++i) {
      swatch_morph_[i].SetTarget(i == index ? 1.0f : 0.0f);
    }
    BakeTheme();
    for (std::size_t i = 0; i < count_; ++i) {
      auto& bubble = AtIndex(i);
      bubble.cache_valid = bubble.cache_attempted = false;
    }
  }

  int SwatchDiameter() const { return std::min(Px(28), width_ / 9); }
  int SwatchGap() const { return SwatchDiameter() / 2; }

  Rect ToolbarBounds() const {
    const int d = SwatchDiameter();
    const int width = kThemeCount * d + Round(d * 0.8f) + (kThemeCount - 1) * SwatchGap() +
                      2 * std::min(Px(12), d / 2);
    return Box((width_ - width) / 2, Px(10), width, Px(44));
  }

  int FeedTop() const { return ToolbarBounds().Bottom() + Px(8); }
  int FirstBubbleY(Speaker speaker) const {
    return FeedTop() + Px(8) + (speaker == kMe ? 0 : Px(18));
  }

  std::array<Rect, kThemeCount> SwatchBounds(const Rect& bar) const {
    const int d = SwatchDiameter();
    const int gap = SwatchGap();
    int total = (kThemeCount - 1) * gap;
    std::array<int, kThemeCount> widths;
    for (int i = 0; i < kThemeCount; ++i) {
      const float morph = std::clamp(swatch_morph_[i].value, 0.0f, 1.15f);
      widths[i] = Round(d * (1.0f + 0.55f * morph));
      total += widths[i];
    }
    int x = bar.x + (bar.width - total) / 2;
    const int y = bar.y + (bar.height - d) / 2;
    std::array<Rect, kThemeCount> swatches;
    for (int i = 0; i < kThemeCount; ++i) {
      swatches[i] = Box(x, y, widths[i], d);
      x += widths[i] + gap;
    }
    return swatches;
  }

  bool HandleToolbarInput(const InputEvent& event) {
    if (event.type == InputEventType::kKeyDown &&
        (event.key == KeyCode::kLeft || event.key == KeyCode::kRight)) {
      const int delta = event.key == KeyCode::kLeft ? -1 : 1;
      SelectTheme((theme_index_ + kThemeCount + delta) % kThemeCount);
      return true;
    }
    if (event.type != InputEventType::kPointerDown &&
        event.type != InputEventType::kPointerMove && event.type != InputEventType::kPointerUp) {
      return false;
    }

    const auto bar = ToolbarBounds();
    const int pad = Px(4);
    const auto hit = Box(bar.x, bar.y - pad, bar.width, bar.height + 2 * pad);
    const bool inside = hit.Contains(Box(event.pos.x, event.pos.y, 1, 1));
    if (event.type == InputEventType::kPointerDown) {
      toolbar_capture_ = inside;
    }
    if (!toolbar_capture_) {
      return false;
    }
    if (event.type == InputEventType::kPointerUp) {
      toolbar_capture_ = false;
      if (inside) {
        const auto swatches = SwatchBounds(bar);
        int index = 0;
        while (index + 1 < kThemeCount &&
               event.pos.x >= (swatches[index].Right() + swatches[index + 1].x) / 2) {
          ++index;
        }
        SelectTheme(index);
      }
    }
    return true;
  }

  void DrawToolbar(Canvas& canvas) const {
    const auto bar = ToolbarBounds();
    const auto& theme = CurrentTheme();
    canvas.RoundRect(2, bar, bar.height / 2, theme.bar_bg, 1, theme.bar_border);
    const auto swatches = SwatchBounds(bar);
    const int d = SwatchDiameter();
    for (int i = 0; i < kThemeCount; ++i) {
      const auto& shape = swatches[i];
      const auto& colors = kThemes[i].personas;
      const auto primary = colors[kMe].fill;
      const float amount = Progress(swatch_morph_[i]);
      const int radius = Round(std::lerp(d / 2, d * 0.34f, swatch_morph_[i].value));
      const auto outer = Quantized565(Color::Lerp(colors[kJames].fill, primary, amount));
      const uint32_t id = 3 + 4 * i;
      canvas.RoundRect(id, shape, radius, outer);
      const int cx = shape.x + shape.width / 2;
      const int cy = shape.y + d / 2;
      if (amount < 1.0f) {
        const int r = Round(d * 0.32f);
        canvas.RoundRect(id + 1, Box(cx - r, cy - r, 2 * r, 2 * r), r, primary);
      }
      if (amount > 0.0f) {
        auto check = colors[kMe].ink;
        check.a = static_cast<uint8_t>(Round(255.0f * amount));
        const int thickness = std::max(1, Round(d * 0.09f));
        const auto joint = At(cx - Round(d * 0.05f), cy + Round(d * 0.14f));
        canvas.Line(id + 2, At(cx - Round(d * 0.21f), cy), joint, thickness, check);
        canvas.Line(id + 3, joint, At(cx + Round(d * 0.23f), cy - Round(d * 0.15f)),
                    thickness, check);
      }
    }
  }

  Bubble& AtIndex(std::size_t index) { return bubbles_[(start_ + index) % kHistory]; }

  float OldestOffset() {
    const auto& oldest = AtIndex(0);
    return std::max(oldest.y - FirstBubbleY(oldest.speaker), 0);
  }

  float LatestOffset() {
    if (count_ == 0) {
      return 0.0f;
    }
    const auto& newest = AtIndex(count_ - 1);
    const int bottom = newest.y + newest.height + Px(13);
    return std::max(OldestOffset(), static_cast<float>(bottom - height_));
  }

  void SyncScrollRange() {
    scroll_.SetRange(OldestOffset(), LatestOffset());
  }

  void RecordDragMotion(int dy, uint32_t timestamp_ms) {
    const int32_t dt = static_cast<int32_t>(timestamp_ms - drag_last_ms_);
    if (dy != 0 && dt >= 0) {
      const float inst = -dy * 1000.0f / static_cast<float>(std::max<int32_t>(dt, 4));
      const float blended =
          drag_velocity_ == 0.0f ? inst : drag_velocity_ * 0.45f + inst * 0.55f;
      drag_velocity_ = std::clamp(blended, -3200.0f, 3200.0f);
      drag_last_ms_ = timestamp_ms;
    }
  }

  void ApplyDragDelta(float delta) {
    const bool pulling_past_min = scroll_.offset < scroll_.min_offset && delta < 0.0f;
    const bool pulling_past_max = scroll_.offset > scroll_.max_offset && delta > 0.0f;
    const float resisted = (pulling_past_min || pulling_past_max) ? delta * 0.42f : delta;
    scroll_.DragBy(resisted, scroll_config_);
    follow_.SnapTo(scroll_.offset);
  }

  bool AtBottom() {
    const float latest = LatestOffset();
    return !scroll_.dragging && !scroll_.active && !follow_.active &&
           std::abs(latest - scroll_.offset) <= 1.0f;
  }

  void ScrollTo(float target) {
    SyncScrollRange();
    scroll_.dragging = false;
    scroll_.velocity = 0.0f;
    scroll_.active = false;
    follow_.value = scroll_.offset;
    follow_.SetTarget(std::clamp(target, OldestOffset(), LatestOffset()));
  }

  void Advance() {
    auto_paused_ = false;
    resume_ms_ = 0;
    Append(true);
  }

  void Tick() {
    for (auto& morph : swatch_morph_) {
      Step(morph, kFastSpatial);
    }
    if (gesture_.IsPointerDown()) {
      auto_paused_ = true;
      resume_ms_ = kResumeStillMs;
    } else if (auto_paused_) {
      if (AtBottom()) {
        if (resume_ms_ > 0) {
          resume_ms_ -= kStepMs;
        }
        if (resume_ms_ == 0) {
          auto_paused_ = false;
        }
      } else {
        resume_ms_ = kResumeStillMs;
      }
    }
    if (!auto_paused_) {
      if (time_until_next_ > 0) {
        time_until_next_ -= kStepMs;
      }
      if (time_until_next_ == 0) {
        Append(true);
      }
    }

    if (follow_.active) {
      Step(follow_, kSlowSpatial);
      scroll_.offset = follow_.value;
    } else if (scroll_.active) {
      (void)scroll_.Step(kStepMs, scroll_config_);
      follow_.SnapTo(scroll_.offset);
    }
    for (std::size_t i = 0; i < count_; ++i) {
      auto& bubble = AtIndex(i);
      Step(bubble.top, kFastSpatial);
      Step(bubble.tail, kFastSpatial);
      Step(bubble.bridge, kFastSpatial);
      Step(bubble.entry, kDefaultSpatial);
      Step(bubble.ink, kFastEffects);
      Step(bubble.avatar, kDefaultSpatial);
    }
  }

  void MakeRoom() {
    if (count_ < kHistory) {
      return;
    }
    // Drop the full oldest turn so the first retained bubble still owns its sender label.
    do {
      AtIndex(0) = {};
      start_ = (start_ + 1) % kHistory;
      --count_;
    } while (!AtIndex(0).first);

    // Rebase positions without changing screen-space rectangles or spring velocities.
    const int shift = AtIndex(0).y - FirstBubbleY(AtIndex(0).speaker);
    for (std::size_t i = 0; i < count_; ++i) {
      AtIndex(i).y -= shift;
    }
    scroll_.offset -= shift;
    SyncScrollRange();
    follow_.value -= shift;
    follow_.target -= shift;
  }

  void Append(bool animate) {
    MakeRoom();
    const auto& beat = kScript[next_beat_];
    const bool outgoing = beat.speaker == kMe;
    auto* previous = count_ > 0 ? &AtIndex(count_ - 1) : nullptr;
    auto& bubble = AtIndex(count_);
    bubble = {};
    bubble.id = next_id_;
    next_id_ += 32;
    if (next_id_ == 0) {
      next_id_ = 32;
    }
    bubble.speaker = beat.speaker;
    bubble.first = previous == nullptr || previous->speaker != beat.speaker;
    const int header = outgoing ? 0 : Px(18);
    const int max_width = std::min(Px(348), Right() - Left());
    const int padding = std::min(Px(20), max_width / 4);
    WrapText(bubble, *fonts_[beat.speaker], beat.text, max_width - padding * 2);
    bubble.width = std::clamp(bubble.width + padding * 2, geometry_.radius * 2 + 1, max_width);
    bubble.height = Px(51) + (bubble.line_count - 1) * Px(28);
    bubble.y = previous == nullptr ? FirstBubbleY(bubble.speaker)
                                  : previous->y + previous->height +
                                        (bubble.first ? Px(18) + header : geometry_.gap);
    bubble.tail.SnapTo(1.0f);
    bubble.entry.SnapTo(animate ? 0.0f : 1.0f);
    bubble.entry.SetTarget(1.0f);
    bubble.ink = bubble.entry;
    bubble.avatar.SnapTo(bubble.height);
    if (!bubble.first) {
      previous->tail.SetTarget(0.0f);
      previous->cache_valid = false;
      previous->cache_attempted = false;
      bubble.top.SetTarget(1.0f);
      bubble.bridge.SnapTo(1.0f);
      bubble.bridge.SetTarget(0.0f);
      std::size_t first = count_ - 1;
      while (!AtIndex(first).first) {
        --first;
      }
      auto& sender = AtIndex(first);
      sender.avatar.SetTarget(bubble.y + bubble.height - sender.y);
    }
    ++count_;
    next_beat_ = (next_beat_ + 1) % std::size(kScript);
    time_until_next_ = kScript[next_beat_].wait_ms;
    ScrollTo(LatestOffset());
  }

  void DrawSender(Canvas& canvas, const Bubble& bubble, int y) const {
    const auto& persona = kPersonas[bubble.speaker];
    const auto& colors = CurrentTheme().personas[bubble.speaker];
    const int label_top = y - Px(6) - label_font_->baseline;
    if (y - Px(6) + label_font_->line_height - label_font_->baseline > FeedTop() &&
        label_top < height_) {
      const auto origin = At(Left() + Px(15), label_top);
      if (!sprites_.DrawLabel(canvas, bubble.speaker, bubble.id + 17, origin)) {
        canvas.Text(bubble.id + 17, origin, persona.name, *label_font_, colors.label);
      }
    }
    const int d = geometry_.avatar;
    const int avatar_y = y + Round(bubble.avatar.value) - d;
    if (avatar_y >= height_ || avatar_y + d <= FeedTop()) {
      return;
    }
    const auto view = sprites_.Avatar(bubble.speaker);
    if (view.Valid()) {
      canvas.BlitSurface(bubble.id + 18, view, At(Px(8), avatar_y),
                         sprites_.AvatarVersion(bubble.speaker), BlendMode::kSrc);
    } else {
      const Color fallback_bg =
          bubble.speaker == kJames ? Color::FromHex(0xf3d49c) : Color::FromHex(0xc76be2);
      const Color fallback_ink =
          bubble.speaker == kJames ? Color::FromHex(0x2c1d1a) : Color::FromHex(0x311554);
      canvas.RoundRect(bubble.id + 18, Box(Px(8), avatar_y, d, d), d / 2, fallback_bg);
      const char initial[]{persona.name[0], '\0'};
      const auto& font = *fonts_[bubble.speaker];
      const int glyph = font.MeasureText(initial, 1).width;
      canvas.Text(bubble.id + 19, At(Px(8) + (d - glyph) / 2,
                  avatar_y + (d - font.line_height) / 2), initial, font, fallback_ink);
    }
  }

  void DrawBridge(Canvas& canvas, const Bubble& bubble, int y) const {
    const int frame = Quantize(bubble.bridge.value, kBridgeFrames);
    if (frame == 0) {
      return;
    }
    const int x = bubble.speaker == kMe ? Right() - geometry_.radius : Left() - geometry_.tail;
    const int top = y - geometry_.gap;
    const auto stamp = sprites_.Stamp(geometry_, bubble.speaker, kBridgeStart + frame);
    if (stamp.Valid()) {
      canvas.BlitSurface(bubble.id + 16, stamp, At(x, top), sprites_.SkinVersion(bubble.speaker),
                         BlendMode::kSrc);
    } else {
      const int narrow = std::max(1, geometry_.radius * frame / (2 * (kBridgeFrames - 1)));
      const int edge = bubble.speaker == kMe ? x : Left() + geometry_.radius - narrow;
      canvas.RoundRect(bubble.id + 16, Box(edge, top, narrow, geometry_.gap),
                       geometry_.gap / 2, CurrentTheme().personas[bubble.speaker].fill);
    }
  }

  void BakeBubble(Bubble& bubble, bool right) const {
    bubble.cache_attempted = true;
    const auto bounds = Box(0, 0, bubble.width + geometry_.tail, bubble.height);
    if (!bubble.cache.Valid() &&
        bubble.cache.Create(*allocator_, bounds.width, bounds.height, PixelFormat::kRgb565) !=
            RenderStatus::kOk) {
      return;
    }
    StaticDisplayList<7 + kMaxLines> commands;
    std::array<char, kMaxLines * sizeof(LineLayout)> text_storage;
    render::FrameArena arena(text_storage.data(), text_storage.size());
    Canvas canvas(commands.List(), bounds, &arena);
    DrawBubbleParts(canvas, bubble, right ? 0 : geometry_.tail, 0);
    SoftwareRasterizer rasterizer;
    bubble.cache_valid = bubble.cache.RenderTo(rasterizer, commands.List(), CurrentTheme().bg) ==
                         RenderStatus::kOk;
  }

  void DrawBubble(Canvas& canvas, Bubble& bubble, int y) const {
    const bool right = bubble.speaker == kMe;
    const int x = right ? Right() - bubble.width : Left();
    if (allocator_ != nullptr && !bubble.cache_attempted && !bubble.top.active &&
        !bubble.tail.active && !bubble.entry.active && !bubble.ink.active &&
        !bubble.bridge.active) {
      BakeBubble(bubble, right);
    }
    if (bubble.cache_valid) {
      canvas.BlitSurface(bubble.id, bubble.cache.View(), At(right ? x : x - geometry_.tail, y),
                         bubble.cache.Version(), BlendMode::kSrc);
      return;
    }
    DrawBubbleParts(canvas, bubble, x, y);
  }

  void DrawBubbleParts(Canvas& canvas, const Bubble& bubble, int x, int y) const {
    const auto& colors = CurrentTheme().personas[bubble.speaker];
    const bool right = bubble.speaker == kMe;
    const int r = geometry_.radius;
    const int bottom = y + bubble.height - r;
    const int end = x + bubble.width;
    const uint32_t id = bubble.id;
    const int top_frame = Quantize(bubble.top.value, kTopFrames);
    const int tail_frame = Quantize(bubble.tail.value, kTailFrames);

    if (sprites_.Stamp(geometry_, bubble.speaker, 0).Valid()) {
      // Tile rectangles meet edge-to-edge. Only glyphs are drawn on top of the opaque body.
      canvas.FillRect(id, Box(x, y + r, bubble.width, bubble.height - 2 * r), colors.fill);
      canvas.FillRect(id + 1, Box(x + r, y, bubble.width - 2 * r, r), colors.fill);
      canvas.FillRect(id + 2, Box(x + r, bottom, bubble.width - 2 * r, r), colors.fill);
      Stamp(canvas, bubble, id + 3, right ? 0 : kTopStart + top_frame, x, y);
      Stamp(canvas, bubble, id + 4, right ? kTopStart + top_frame : 1, end - r, y);
      Stamp(canvas, bubble, id + 5, right ? 2 : kTailStart + tail_frame,
            right ? x : x - geometry_.tail, bottom);
      Stamp(canvas, bubble, id + 6, right ? kTailStart + tail_frame : 3, end - r, bottom);
    } else {
      DrawLiveBubble(canvas, bubble, x, y);
    }

    auto ink = colors.ink;
    ink.a = static_cast<uint8_t>(Round(255.0f * Progress(bubble.ink)));
    const auto& font = *fonts_[bubble.speaker];
    const int padding = std::min(Px(20), std::min(Px(348), Right() - Left()) / 4);
    const int settle = bubble.first ? 0 : Round((1.0f - Progress(bubble.entry)) * Px(5));
    const int text_y = y + Px(32) + settle - font.baseline;
    for (int line = 0; line < bubble.line_count; ++line) {
      canvas.Text(id + 7 + line, At(x + padding, text_y + line * Px(28)),
                  bubble.lines[line].bytes.data(), font, ink);
    }
  }

  void Stamp(Canvas& canvas, const Bubble& bubble, uint32_t id, int stamp, int x, int y) const {
    canvas.BlitSurface(id, sprites_.Stamp(geometry_, bubble.speaker, stamp), At(x, y),
                       sprites_.SkinVersion(bubble.speaker), BlendMode::kSrc);
  }

  void DrawLiveBubble(Canvas& canvas, const Bubble& bubble, int x, int y) const {
    const int r = geometry_.radius;
    const int right_x = x + bubble.width - r;
    const int bottom_y = y + bubble.height - r;
    const auto fill = CurrentTheme().personas[bubble.speaker].fill;
    const bool right = bubble.speaker == kMe;
    const auto body = Box(x, y, bubble.width, bubble.height);
    canvas.RoundRect(bubble.id, body, r, fill);
    const int side_x = right ? right_x : x;
    const int top = Round(std::lerp(r, geometry_.small, Progress(bubble.top)));
    const int bottom = Round(std::lerp(geometry_.small, 0, Progress(bubble.tail)));
    if (top < r && canvas.PushClip(Box(side_x, y, r, r))) {
      canvas.RoundRect(bubble.id + 1, body, top, fill);
      canvas.PopClip();
    }
    if (canvas.PushClip(Box(side_x, bottom_y, r, r))) {
      canvas.RoundRect(bubble.id + 2, body, bottom, fill);
      canvas.PopClip();
    }
    const int lip = Round(geometry_.tail * Progress(bubble.tail));
    if (lip > 0) {
      const int tail_x = right ? x + bubble.width - lip : x - lip;
      canvas.RoundRect(bubble.id + 3, Box(tail_x, y + bubble.height - Px(14), lip * 2, Px(14)),
                       Px(3.5f), fill);
    }
  }

  Geometry geometry_;
  SpriteCache sprites_;
  IAllocator* sprite_allocator_ = nullptr;
  std::array<SpringState, kThemeCount> swatch_morph_;
  int theme_index_ = 0;
  bool toolbar_capture_ = false;
  IAllocator* allocator_ = nullptr;
  GestureRecognizer gesture_{{}};
  std::array<const BitmapFont*, 3> fonts_{};
  const BitmapFont* label_font_ = nullptr;
  std::array<Bubble, kHistory> bubbles_{};
  std::array<char, kHistory * 100> text_storage_{};
  render::FrameArena text_arena_{text_storage_.data(), text_storage_.size()};
  std::size_t start_ = 0;
  std::size_t count_ = 0;
  std::size_t next_beat_ = 0;
  uint32_t time_until_next_ = 0;
  uint32_t next_id_ = 0;
  uint32_t remainder_ms_ = 0;
  uint32_t resume_ms_ = 0;
  bool auto_paused_ = false;
  bool caught_scroll_ = false;
  ScrollConfig scroll_config_{};
  ScrollState scroll_{};
  SpringState follow_{};
  int drag_last_y_ = 0;
  uint32_t drag_last_ms_ = 0;
  float drag_velocity_ = 0.0f;
  int width_ = 0;
  int height_ = 0;
};

}  // namespace

IExampleApp& MCUI_EXAMPLE_ENTRY_FN() {
  static ChatApp app;
  return app;
}

}  // namespace mcui::examples
