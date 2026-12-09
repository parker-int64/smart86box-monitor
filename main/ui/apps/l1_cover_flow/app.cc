// Portrait iPod Classic Cover Flow layout and Click Wheel interaction partially reference
// https://github.com/tvillarete/ipod-classic-js
#include "common/example_app.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <numbers>

#include "click_wheel.h"
#include "l1_cover_flow_assets.h"
#include "mooncake_ui/core/animator.h"
#include "mooncake_ui/render/frame_arena.h"
#include "mooncake_ui/render/owned_surface.h"
#include "mooncake_ui/render/software_rasterizer.h"

namespace mcui::examples {
namespace {

using namespace render;
namespace assets = cover_flow::assets;

constexpr float kStageWidth = 320;
constexpr float kStageHeight = 240;
constexpr float kStatusBarHeight = 20;
constexpr float kCameraY = 120;
constexpr float kCoverY = 104;
constexpr float kCoverSize = 128;
constexpr float kFocalLength = 236;
constexpr float kReflectionDepth = 0.48f;
constexpr float kPi = std::numbers::pi_v<float>;
constexpr float kShelfYaw = 84 * kPi / 180;
constexpr float kSideZ = 60;
constexpr float kFirstSideX = 93.7f;
constexpr float kStackStep = 27.6f;
constexpr float kFastPullbackZ = 34.0f;

constexpr float kScrollTrackGain = 8.0f;
constexpr float kScrollAccel = 34.0f;
constexpr float kMaxScrollSpeed = 11.0f;
constexpr float kCruiseStartSpeed = 7.5f;
constexpr uint32_t kSubStepMs = 4;

// Critically damped L2 spring configs (stiffness = omega^2, damping = 2 * omega).
constexpr core::SpringConfig kCruiseAttackSpring{42.25f, 13.0f, 1e-4f};
constexpr core::SpringConfig kCruiseReleaseSpring{90.25f, 19.0f, 1e-4f};
constexpr core::SpringConfig kFlowLeanSpring{121.0f, 22.0f, 1e-4f};
constexpr core::SpringConfig kFlipSpring{256.0f, 32.0f, 0.003f};
constexpr core::SpringConfig kSlotXSpring{576.0f, 48.0f, 0.05f};
constexpr core::SpringConfig kSlotZSpring{210.25f, 29.0f, 0.05f};
constexpr core::SpringConfig kSlotYawSpring{210.25f, 29.0f, 1e-4f};

constexpr int16_t kCoverTexSize = 256;
constexpr int16_t kStatusTexWidth = 640;
constexpr int16_t kStatusTexHeight = 40;
constexpr int16_t kCardTexWidth = 524;
constexpr int16_t kCardTexHeight = 424;
constexpr float kCardY = 134;
constexpr int16_t kCaptionTexWidth = 520;
constexpr int16_t kCaptionTexHeight = 96;

constexpr uint32_t kDemoOpenMs = 1600;
constexpr uint32_t kDemoCloseMs = 4400;
constexpr uint32_t kDemoBurstMs = 5100;
constexpr uint32_t kDemoLengthMs = 6720;
constexpr uint32_t kDemoTrackMs = 600;

constexpr auto kWhite = Color::FromHex(0xffffff);
constexpr auto kBlack = Color::FromHex(0x0a0a0d);
constexpr auto kLcdBezel = Color::FromHex(0x101012);

struct Track {
  const char* title;
  const char* duration;
};

constexpr int kFallbackTrackCount = 10;
constexpr int kVisibleRows = 7;

struct FallbackAlbum {
  const char* title;
  const char* artist;
  Track tracks[kFallbackTrackCount];
};

constexpr FallbackAlbum kFallbackAlbums[] = {
    {"Hollow Sound", "Aster House",
     {{"Dry Lake", "3:37"}, {"In the Pines", "4:10"}, {"Milepost", "3:29"},
      {"Window Seat", "4:16"}, {"Hollow Sound", "3:48"}, {"Switchback", "4:01"},
      {"Overlook", "3:52"}, {"Clear Creek", "4:24"}, {"Night Crossing", "3:43"},
      {"Last Lantern", "4:35"}}},
    {"North Room", "Alma Vale",
     {{"Lamplight", "3:45"}, {"Half Closed", "3:26"}, {"April Rain", "4:05"},
      {"Written Down", "3:55"}, {"North Room", "4:22"}, {"Postscript", "3:41"},
      {"Blue Curtain", "4:18"}, {"Quiet Hall", "3:34"}, {"Morning Frost", "4:09"},
      {"Long Shadow", "4:46"}}},
    {"In the Reeds", "The Brass Fields",
     {{"River Mile", "3:48"}, {"Back Channel", "4:04"}, {"In the Reeds", "3:32"},
      {"Pale Sky", "3:57"}, {"Stone Steps", "4:12"}, {"Downstream", "3:45"},
      {"Old Pier", "4:29"}, {"Silver Marsh", "3:38"}, {"Cedar Bend", "4:15"},
      {"Harbor Bell", "4:52"}}},
    {"September", "Mara Ellis",
     {{"Dandelion", "3:10"}, {"Late Summer", "4:13"}, {"Bail Out", "3:34"},
      {"Maple Lane", "4:06"}, {"September", "3:49"}, {"Turning Leaf", "3:54"},
      {"Porch Light", "4:21"}, {"First Chill", "3:28"}, {"Open Field", "4:17"},
      {"October Wind", "4:40"}}},
    {"Low Tide", "Pacific Line",
     {{"Soundings", "3:28"}, {"Still Water", "4:12"}, {"Breakwater", "3:40"},
      {"Between Ports", "4:05"}, {"Blue Hour", "3:17"}, {"Going Ashore", "3:52"},
      {"Foghorn", "4:31"}, {"Salt Drift", "3:44"}, {"Night Ferry", "4:19"},
      {"Calm Sea", "4:55"}}},
    {"Solar Static", "Eli Voss",
     {{"Receiver", "3:14"}, {"Sunspots", "3:45"}, {"Day Signal", "4:11"},
      {"Field Notes", "3:22"}, {"Shortwave", "4:36"}, {"Afterimage", "3:56"},
      {"Carrier Wave", "4:08"}, {"Horizon Line", "3:39"}, {"Warm Drift", "4:27"},
      {"Clear Channel", "4:44"}}},
    {"Night Index", "Velvet Circuit",
     {{"First Light", "5:44"}, {"Raise the Roof", "4:53"}, {"Night Index", "5:12"},
      {"Glass Avenue", "5:58"}, {"Slow Return", "4:38"}, {"Thin Air", "4:14"},
      {"After Hours", "4:58"}, {"Signal Lamp", "4:26"}, {"Deep Echo", "5:04"},
      {"Closing Bell", "4:42"}}},
    {"Moss Radio", "Golden Hour",
     {{"Green Room", "3:18"}, {"Rain Study", "4:02"}, {"High Meadow", "3:46"},
      {"Open Window", "3:12"}, {"Sunday Drive", "4:27"}, {"Home Again", "3:51"},
      {"Fern Trail", "4:14"}, {"Woodsmoke", "3:35"}, {"Creek Bed", "4:09"},
      {"Dusk Chorus", "4:38"}}},
    {"Soft Signal", "June Reed",
     {{"Paper Moon", "3:36"}, {"Soft Signal", "4:04"}, {"Quiet Company", "3:57"},
      {"Side Street", "3:09"}, {"Out of Town", "4:22"}, {"Letters", "3:44"},
      {"Corner Cafe", "4:16"}, {"Rainy Glass", "3:52"}, {"Late Train", "4:31"},
      {"Starlight", "4:19"}}},
    {"Parallel Lines", "Lake District",
     {{"First Rail", "3:26"}, {"Northbound", "4:19"}, {"Parallel Lines", "4:06"},
      {"Passing Towns", "3:58"}, {"The Crossing", "3:25"}, {"Terminus", "4:48"},
      {"Iron Bridge", "4:11"}, {"Mile Marker", "3:47"}, {"Night Express", "4:29"},
      {"Station Glow", "4:53"}}},
    {"Daymark", "The Headlands",
     {{"Landfall", "3:43"}, {"Headland Road", "4:25"}, {"White Marker", "3:59"},
      {"West Wind", "3:27"}, {"Daymark", "4:13"}, {"The Long Walk", "3:49"},
      {"Sea Wall", "4:32"}, {"Cliff Path", "3:54"}, {"North Beacon", "4:18"},
      {"Tide Pool", "4:41"}}},
    {"Westbound", "Cedar Atlas",
     {{"Brake Lights", "3:19"}, {"Overpass", "4:40"}, {"County Line", "4:03"},
      {"Motel Sign", "3:31"}, {"Westbound", "3:52"}, {"State Road", "4:17"},
      {"Rest Stop", "3:46"}, {"Red Desert", "4:28"}, {"High Plains", "4:05"},
      {"Coastline", "4:49"}}},
    {"Still Life", "Hotel Pines",
     {{"Cut Flowers", "3:26"}, {"Still Life", "4:26"}, {"Studio Keys", "3:54"},
      {"Tungsten", "4:02"}, {"Last Exposure", "3:36"}, {"Porcelain", "3:48"},
      {"Silver Frame", "4:15"}, {"Window Shade", "3:41"}, {"Quiet Noon", "4:22"},
      {"Evening Lamp", "4:37"}}},
};
constexpr int kFallbackAlbumCount = static_cast<int>(std::size(kFallbackAlbums));

struct AlbumView {
  const char* title;
  const char* artist;
  int track_count;
  const render::SurfaceView* cover;
  const assets::BakedTrack* baked_tracks;
  const Track* fallback_tracks;

  const char* TrackTitle(int i) const {
    return baked_tracks != nullptr ? baked_tracks[i].title : fallback_tracks[i].title;
  }
  const char* TrackDuration(int i) const {
    return baked_tracks != nullptr ? baked_tracks[i].duration : fallback_tracks[i].duration;
  }
};

int CatalogCount() {
  return assets::AlbumCount() > 0 ? assets::AlbumCount() : kFallbackAlbumCount;
}

AlbumView CatalogAlbum(int index) {
  if (assets::AlbumCount() > 0) {
    const auto* a = assets::AlbumAt(index);
    return {a->title, a->artist, a->track_count, a->cover, a->tracks, nullptr};
  }
  const auto& a = kFallbackAlbums[index];
  return {a.title, a.artist, kFallbackTrackCount, nullptr, nullptr, a.tracks};
}

constexpr int kSlotRadius = 8;
constexpr int kSlotCount = 2 * kSlotRadius + 1;
constexpr int kDemoAlbum = 6;

enum class FlowState { kBrowse, kOpening, kOpen, kClosing };
enum class TextAlign { kLeft, kCenter, kRight };

struct CoverSlot {
  int item = 0;
  bool active = false;
  core::SpringState x;
  core::SpringState z;
  core::SpringState yaw;
};

struct TargetSlotPose {
  float x = 0;
  float z = 0;
  float yaw = 0;
};

int AlbumIndex(int item) {
  const int count = CatalogCount();
  return (item % count + count) % count;
}

float Smoothstep(float t) {
  t = std::clamp(t, 0.0f, 1.0f);
  return t * t * (3 - 2 * t);
}

// C-infinity soft unit clamp: linear near 0, asymptotically +/-1 with zero kink at |x| = 1.
float SoftClamp(float x) {
  const float x2 = x * x;
  const float x6 = x2 * x2 * x2;
  return x / std::pow(1.0f + x6, 1.0f / 6.0f);
}

uint8_t Byte(float value) {
  return static_cast<uint8_t>(std::lround(value));
}

void DrawText(Canvas& canvas, uint32_t id, const char* text, const BitmapFont* font,
              int x, int baseline, Color color, TextAlign align = TextAlign::kLeft,
              int max_width = 0) {
  if (font == nullptr || text == nullptr) {
    return;
  }
  char fitted[96];
  const char* draw_text = text;
  if (max_width > 0) {
    const std::size_t len = std::strlen(text);
    if (font->MeasureText(text, len).width > max_width) {
      std::size_t cut = std::min(len, sizeof(fitted) - 4);
      while (cut > 0) {
        std::memcpy(fitted, text, cut);
        std::memcpy(fitted + cut, "...", 4);
        if (font->MeasureText(fitted, cut + 3).width <= max_width) {
          break;
        }
        --cut;
      }
      if (cut == 0) {
        std::memcpy(fitted, "...", 4);
      }
      draw_text = fitted;
    }
  }
  if (align != TextAlign::kLeft) {
    const int width = font->MeasureText(draw_text, std::strlen(draw_text)).width;
    x -= align == TextAlign::kCenter ? width / 2 : width;
  }
  const Point origin{static_cast<int16_t>(x), static_cast<int16_t>(baseline - font->baseline)};
  canvas.Text(id, origin, draw_text, *font, color);
}

Color Gradient(Color top, Color middle, Color bottom, float t, float middle_at) {
  return t < middle_at ? Color::Lerp(top, middle, t / middle_at)
                       : Color::Lerp(middle, bottom, (t - middle_at) / (1 - middle_at));
}

float NoteHeadDistance(float x, float y) {
  const float major = 0.9205f * x - 0.3907f * y;
  const float minor = 0.3907f * x + 0.9205f * y;
  return (std::hypot(major / 0.115f, minor / 0.079f) - 1) * 0.079f;
}

float NoteDistance(float x, float y) {
  constexpr float kLeftStem = 0.362f;
  constexpr float kRightStem = 0.720f;
  constexpr float kHalfStem = 0.029f;
  const float beam_top = 0.215f - 0.255f * (x - kLeftStem);
  const float beam = std::max({kLeftStem - kHalfStem - x, x - kRightStem - kHalfStem,
                               beam_top - y, y - beam_top - 0.152f});
  const float left_stem = std::max({std::abs(x - kLeftStem) - kHalfStem,
                                    beam_top - y, y - 0.745f});
  const float right_stem = std::max({std::abs(x - kRightStem) - kHalfStem,
                                     beam_top - y, y - 0.682f});
  return std::min({beam, left_stem, right_stem, NoteHeadDistance(x - 0.278f, y - 0.752f),
                   NoteHeadDistance(x - 0.636f, y - 0.688f)});
}

void PaintSleeve(const Surface& surface) {
  const float pixel = 1.0f / surface.width;
  for (int y = 0; y < surface.height; ++y) {
    auto* row = surface.RowPtr(y);
    const float v = (y + 0.5f) * pixel;
    const Color slate = Gradient(Color::FromHex(0x567596), Color::FromHex(0x345274),
                                 Color::FromHex(0x1d3450), v, 0.48f);
    const Color note_fill = Color::Lerp(Color::FromHex(0xcddae6), Color::FromHex(0xb5c6d6), v);
    for (int x = 0; x < surface.width; ++x) {
      const float u = (x + 0.5f) * pixel;
      const float shadow = 1 - Smoothstep((NoteDistance(u - 0.010f, v - 0.014f) + pixel) / 0.024f);
      const Color bg = Color::Lerp(slate, Color::FromHex(0x0c192a), 0.30f * shadow);
      const float note = std::clamp(0.5f - NoteDistance(u, v) / pixel, 0.0f, 1.0f);
      row[x] = Color::Lerp(bg, note_fill, note).ToRgb565();
    }
  }
}

void PaintStatusBar(OwnedSurface& bar, bool playing) {
  const Surface surface = bar.MutableSurface();
  for (int y = 0; y < surface.height; ++y) {
    auto* row = surface.RowArgb8888(y);
    Color fill;
    if (y >= surface.height - 2) {
      fill = Color::FromHex(0x7995a3);
    } else {
      const float t = static_cast<float>(y) / (surface.height - 3);
      fill = Color::Lerp(Color::FromHex(0xfeffff), Color::FromHex(0xb1b6b9), t);
    }
    const uint32_t premul = fill.ToPremulArgb8888();
    for (int x = 0; x < surface.width; ++x) {
      row[x] = premul;
    }
  }

  if (playing) {
    const auto blue = Color::FromHex(0x3e86ae);
    for (int y = 9; y < 30; ++y) {
      auto* row = surface.RowArgb8888(y);
      for (int x = 547; x < 567; ++x) {
        const float dy = std::abs(y + 0.5f - 19.5f);
        const float distance = std::max(548.0f - (x + 0.5f),
                                        (x + 0.5f - 566.0f + dy * 1.8f) / 2.06f);
        const float coverage = std::clamp(0.5f - distance, 0.0f, 1.0f);
        row[x] = Color::Lerp(Color::FromPremulArgb8888(row[x]), blue, coverage).ToPremulArgb8888();
      }
    }
  }
  for (int bar_idx = 0; !playing && bar_idx < 2; ++bar_idx) {
    const int bx0 = 548 + bar_idx * 11;
    const int bx1 = bx0 + 7;
    for (int y = 10; y < 29; ++y) {
      auto* row = surface.RowArgb8888(y);
      const float t = static_cast<float>(y - 10) / 18.0f;
      const Color inner = Gradient(Color::FromHex(0x3e86ae), Color::FromHex(0x58c7ef),
                                   Color::FromHex(0x4381a8), t, 0.45f);
      for (int x = bx0; x < bx1; ++x) {
        const bool edge = x == bx0 || x == bx1 - 1 || y == 10 || y == 28;
        row[x] = (edge ? Color::FromHex(0x2d6485) : inner).ToPremulArgb8888();
      }
    }
  }

  constexpr int kBatX0 = 578;
  constexpr int kBatX1 = 624;
  constexpr int kBatY0 = 10;
  constexpr int kBatY1 = 29;
  constexpr int kFillX1 = 615;
  for (int y = kBatY0; y < kBatY1; ++y) {
    auto* row = surface.RowArgb8888(y);
    const float t = static_cast<float>(y - kBatY0) / (kBatY1 - kBatY0 - 1);
    const Color base_green = Color::FromHex(0xa5e07f);
    Color green;
    if (t < 0.38f) {
      green = Color::Lerp(base_green, Color::FromHex(0xd2f0bf), Smoothstep(t / 0.38f));
    } else {
      green = Color::Lerp(Color::FromHex(0x84b365), Color::FromHex(0x63874c),
                          (t - 0.38f) / 0.62f);
    }
    const Color empty = Color::Lerp(Color::FromHex(0x54585b), Color::FromHex(0xa8acb0), t);
    for (int x = kBatX0; x < kBatX1; ++x) {
      const bool border = x <= kBatX0 + 1 || x >= kBatX1 - 2 || y <= kBatY0 + 1 || y >= kBatY1 - 2;
      const Color c = border ? Color::FromHex(0x626262) : (x < kFillX1 ? green : empty);
      row[x] = c.ToPremulArgb8888();
    }
    if (y >= 15 && y < 24) {
      for (int x = kBatX1; x < kBatX1 + 4; ++x) {
        const bool cap_edge = x == kBatX1 + 3 || y == 15 || y == 23;
        row[x] = (cap_edge ? Color::FromHex(0x626262) : Color::FromHex(0xc4c4c4)).ToPremulArgb8888();
      }
    }
  }

  StaticDisplayList<1> lettering;
  Canvas canvas(lettering.List(), {0, 0, kStatusTexWidth, kStatusTexHeight});
  DrawText(canvas, 1, "Cover Flow", assets::StatusFont(), 14, 28, kBlack);
  SoftwareRasterizer rasterizer;
  (void)bar.RenderTo(rasterizer, lettering.List(), {}, false);
}

#if MCUI_COVER_FLOW_SHELL_CHROME
void PaintShell(const Surface& surface, const Rect& body) {
  constexpr auto kBackdrop = Color::FromHex(0x1c1d21);
  constexpr auto kTop = Color::FromHex(0xe5e5e5);
  constexpr auto kBottom = Color::FromHex(0xd3d3d3);
  const float half_width = body.width * 0.5f;
  const float half_height = body.height * 0.5f;
  const float radius = std::round(body.width * 0.095f);
  for (int y = 0; y < surface.height; ++y) {
    auto* row = surface.RowArgb8888(y);
    const float relative_y = y + 0.5f - body.y;
    const float qy = std::abs(relative_y - half_height) - (half_height - radius);
    const Color fill = Color::Lerp(kTop, kBottom, relative_y / body.height);
    const Color rim = Color::Lerp(Color::FromHex(0xf8f8f8), Color::FromHex(0xa8a8a8),
                                  relative_y / body.height);
    for (int x = 0; x < surface.width; ++x) {
      const float qx = std::abs(x + 0.5f - body.x - half_width) - (half_width - radius);
      const float dx = std::max(qx, 0.0f);
      const float dy = std::max(qy, 0.0f);
      const float distance = std::sqrt(dx * dx + dy * dy) + std::min(std::max(qx, qy), 0.0f)
                             - radius;
      const Color metal = Color::Lerp(rim, fill, std::clamp((-distance - 0.5f) / 3, 0.0f, 1.0f));
      row[x] = Color::Lerp(kBackdrop, metal, std::clamp(0.5f - distance, 0.0f, 1.0f))
                   .ToPremulArgb8888();
    }
  }
}
#endif

struct SleevePose {
  float x;
  float y;
  float z;
  float yaw;
  float width;
  float height;
  float left_light;
  float right_light;
  float reflection_alpha;
  bool back = false;
};

using Quad = std::array<MeshVertex, 4>;

#if MCUI_COVER_FLOW_SHELF_CACHE
constexpr int kShelfCacheSlots = 16;
constexpr float kShelfTurn = 0.75f;
constexpr int16_t kShelfWidth = kCoverTexSize;
// A non-power-of-two stride reduces cache conflicts when reading sprites by column.
constexpr int16_t kShelfStorageWidth = kShelfWidth + 16;
constexpr int16_t kShelfMirrorRows = kCoverTexSize * kReflectionDepth + 0.5f;
constexpr int16_t kShelfHeight = kCoverTexSize + kShelfMirrorRows;
constexpr uint16_t kWhitePixel = kWhite.ToRgb565();

struct ShelfEntry {
  OwnedSurface left;
  OwnedSurface right;
  OwnedSurface caption;
  Rect caption_ink;
  uint64_t last_used = 0;
  int album = -1;
};

struct Wing {
  OwnedSurface pixels;
  Rect bounds;
};

Rect QuadBounds(const Quad& quad, const Rect& clip) {
  const int left = std::max<int>(clip.x, std::floor(std::min(quad[0].x, quad[1].x)));
  const int right = std::min<int>(clip.Right(), std::ceil(std::max(quad[0].x, quad[1].x)));
  const int top = std::max<int>(clip.y, std::floor(std::min(quad[0].y, quad[1].y)));
  const int bottom = std::min<int>(clip.Bottom(), std::ceil(std::max(quad[3].y, quad[2].y)));
  return {static_cast<int16_t>(left), static_cast<int16_t>(top),
          static_cast<int16_t>(std::max(0, right - left)),
          static_cast<int16_t>(std::max(0, bottom - top))};
}

Rect CardBounds(const Quad& quad) {
  const auto pixel_edge = [](float edge) {
    return static_cast<int16_t>(std::ceil(edge - 0.5f));
  };
  const auto x0 = pixel_edge(quad[0].x);
  const auto y0 = pixel_edge(quad[0].y);
  return {x0, y0, static_cast<int16_t>(pixel_edge(quad[2].x) - x0),
          static_cast<int16_t>(pixel_edge(quad[2].y) - y0)};
}
#endif

struct ProjectedSleeve {
  Quad face;
  Quad mirror;
  SurfaceView texture{};
  uint32_t texture_version = 0;
  uint32_t id = 0;
  bool valid = false;
#if MCUI_COVER_FLOW_SHELF_CACHE
  Quad floor;
  bool combined = false;
  bool open_card = false;
  uint8_t floor_alpha = 255;
#endif
};

Rect InkBounds(const Surface& surface, Rect bounds) {
  int left = bounds.Right();
  int right = 0;
  int top = bounds.Bottom();
  int bottom = 0;
  for (int y = bounds.y; y < bounds.Bottom(); ++y) {
    const auto* row = surface.RowArgb8888(y);
    for (int x = bounds.x; x < bounds.Right(); ++x) {
      if (row[x] >> 24) {
        left = std::min(left, x);
        right = std::max(right, x + 1);
        top = std::min(top, y);
        bottom = y + 1;
      }
    }
  }
  return left < right ? Rect{static_cast<int16_t>(left), static_cast<int16_t>(top),
                             static_cast<int16_t>(right - left), static_cast<int16_t>(bottom - top)}
                      : Rect{};
}

bool BakeOverlay(OwnedSurface& output, const SurfaceView& source, const Matrix2D& transform,
                 Color clear, const Rect* clip = nullptr) {
  StaticDisplayList<1> list;
  const auto view = output.View();
  Canvas canvas(list.List(), {0, 0, view.width, view.height});
  if (clip != nullptr) {
    canvas.SetClip(*clip);
  }
  SoftwareRasterizer rasterizer;
  return canvas.BlitTransform(1, source, transform) &&
         output.RenderTo(rasterizer, list.List(), clear) == RenderStatus::kOk;
}

float EdgeY(const MeshVertex& a, const MeshVertex& b, float x) {
  return std::lerp(a.y, b.y, (x - a.x) / (b.x - a.x));
}

class CoverFlow final : public IExampleApp {
 public:
  const char* Name() const override { return "l1_cover_flow"; }

  bool Init(const ExampleHostContext& host) override {
    if (host.allocator == nullptr) {
      return false;
    }
    scale_ = std::min(host.caps.width / kStageWidth, host.caps.height / kStageHeight);
    stage_left_ = (host.caps.width - kStageWidth * scale_) * 0.5f;
    stage_top_ = (host.caps.height - kStageHeight * scale_) * 0.5f;
    portrait_ = host.caps.height > host.caps.width;
    if (portrait_ && !InitPortrait(host)) {
      Shutdown();
      return false;
    }
    center_ = {host.caps.width * 0.5f, stage_top_ + kCameraY * scale_};
    stage_clip_ = {static_cast<int16_t>(std::lround(stage_left_)),
                   static_cast<int16_t>(std::lround(stage_top_)),
                   static_cast<int16_t>(std::lround(kStageWidth * scale_)),
                   static_cast<int16_t>(std::lround(kStageHeight * scale_))};
    const int16_t bar_h = static_cast<int16_t>(std::lround(kStatusBarHeight * scale_));
    viewport_clip_ = {stage_clip_.x, static_cast<int16_t>(stage_clip_.y + bar_h),
                      stage_clip_.width, static_cast<int16_t>(stage_clip_.height - bar_h)};
    extra_x_ = (kFirstSideX - kStackStep) / SoftClamp(kXSlope);
    selected_item_ = kDemoAlbum;
    flip_item_ = kDemoAlbum;
    selected_track_ = 0;
    scroll_offset_ = 0;
    position_ = selected_item_ - 1;
    velocity_ = 0;
    cruise_.SnapTo(0);
    flow_lean_.SnapTo(0);
    flip_.SnapTo(0);
    state_ = FlowState::kBrowse;
    demo_ms_ = 0;
    demo_burst_triggered_ = false;
    interactive_ = pointer_pressed_ = false;
    playing_ = lcd_pressed_ = lcd_dragged_ = false;
    card_album_ = card_track_ = card_scroll_ = caption_album_ = -1;
    for (auto& slot : slots_) {
      slot.active = false;
    }
    SyncSlots(true);
    const float text_scale = scale_ * 0.5f;
    const float caption_x = center_.x - kCaptionTexWidth * text_scale * 0.5f;
    const float caption_y = stage_top_ + 204 * scale_ - 34 * text_scale;
    caption_origin_ = {static_cast<int16_t>(std::floor(caption_x)),
                       static_cast<int16_t>(std::floor(caption_y))};
    if (!Allocate(*host.allocator, cover_, kCoverTexSize, kCoverTexSize, PixelFormat::kRgb565) ||
        !Allocate(*host.allocator, status_art_, kStatusTexWidth, kStatusTexHeight) ||
        !Allocate(*host.allocator, status_bar_, stage_clip_.width, std::max<int16_t>(1, bar_h),
                  PixelFormat::kRgb565) ||
        !Allocate(*host.allocator, card_, kCardTexWidth, kCardTexHeight, PixelFormat::kRgb565) ||
        !Allocate(*host.allocator, caption_art_, kCaptionTexWidth, kCaptionTexHeight) ||
        !Allocate(*host.allocator, caption_,
                  static_cast<int16_t>(std::ceil(kCaptionTexWidth * text_scale) + 2),
                  static_cast<int16_t>(std::ceil(kCaptionTexHeight * text_scale) + 2)) ||
        !PrepareStatusBar()) {
      Shutdown();
      return false;
    }
    PaintSleeve(cover_.MutableSurface());
#if MCUI_COVER_FLOW_SHELF_CACHE
    cache_allocator_ = host.allocator;
    for (int album = 0; album < std::min(CatalogCount(), kShelfCacheSlots); ++album) {
      ++shelf_epoch_;
      if (GetShelf(album) == nullptr) {
        ClearShelfCache();
        shelf_unavailable_ = true;
        break;
      }
    }
#endif
    return true;
  }

  bool Resize(const ExampleHostContext& host) override {
    const int saved_item = selected_item_;
    const int saved_flip = flip_item_;
    const int saved_track = selected_track_;
    const FlowState saved_state = state_;
    const bool saved_playing = playing_;
    const bool saved_interactive = interactive_;
    const uint32_t saved_demo_ms = demo_ms_;
    const bool saved_burst = demo_burst_triggered_;
    Shutdown();
    if (!Init(host)) {
      return false;
    }
    selected_item_ = saved_item;
    flip_item_ = saved_flip;
    selected_track_ = saved_track;
    state_ = saved_state;
    playing_ = saved_playing;
    interactive_ = saved_interactive;
    demo_ms_ = saved_demo_ms;
    demo_burst_triggered_ = saved_burst;
    position_ = static_cast<double>(saved_item);
    flip_.SnapTo(saved_state == FlowState::kOpen ? 1.0f : 0.0f);
    SyncSlots(true);
    (void)PrepareStatusBar();
    return true;
  }

  void Shutdown() override {
#if MCUI_COVER_FLOW_SHELF_CACHE
    ClearShelfCache();
    left_wing_.pixels.Destroy();
    right_wing_.pixels.Destroy();
    card_screen_.Destroy();
    card_screen_version_ = 0;
    wing_status_ = WingStatus::kInvalid;
    cache_allocator_ = nullptr;
#endif
    wheel_.Shutdown();
#if MCUI_COVER_FLOW_SHELL_CHROME
    shell_.Destroy();
#endif
    cover_.Destroy();
    status_art_.Destroy();
    status_bar_.Destroy();
    card_.Destroy();
    caption_art_.Destroy();
    caption_.Destroy();
  }

  void Update(uint32_t dt_ms, uint32_t now_ms) override {
    if (interactive_) {
      if (state_ == FlowState::kBrowse && wheel_.captured() && wheel_.scrolling() &&
          !wheel_pause_braked_ && static_cast<int32_t>(now_ms - wheel_.last_move_ms()) >= 90) {
        BrakeWheel(0.0);
        wheel_pause_braked_ = true;
      }
      UpdatePhysics(dt_ms);
    } else {
      UpdateDemo(dt_ms);
    }
  }

  void OnInput(const core::InputEvent& event) override {
    using core::InputEventType;
    using core::KeyCode;
    if (portrait_ && (event.type == InputEventType::kPointerDown ||
                      event.type == InputEventType::kPointerMove ||
                      event.type == InputEventType::kPointerUp)) {
      HandlePortraitPointer(event);
      return;
    }
    switch (event.type) {
      case InputEventType::kKeyDown:
        switch (event.key) {
          case KeyCode::kLeft: MoveSelection(-1); break;
          case KeyCode::kRight: MoveSelection(1); break;
          case KeyCode::kUp:
          case KeyCode::kDown:
            if (state_ == FlowState::kOpen || state_ == FlowState::kOpening) {
              MoveSelection(event.key == KeyCode::kUp ? -1 : 1);
            }
            break;
          case KeyCode::kSelect: Toggle(); break;
          case KeyCode::kBack: CloseTracklist(); break;
          default: break;
        }
        break;
      case InputEventType::kEncoderDelta:
        if (event.encoder_delta != 0) {
          MoveSelection(event.encoder_delta);
        }
        break;
      case InputEventType::kEncoderClick:
        Toggle();
        break;
      case InputEventType::kPointerDown:
        pointer_pressed_ = HitCenter(event.pos);
        TakeControl();
        break;
      case InputEventType::kPointerUp:
        if (pointer_pressed_ && HitCenter(event.pos)) {
          Toggle();
        }
        pointer_pressed_ = false;
        break;
      default:
        break;
    }
  }

  void Render(Canvas& canvas) override {
    if (portrait_) {
#if MCUI_COVER_FLOW_SHELL_CHROME
      canvas.BlitSurface(1, shell_.View(), {}, shell_.Version(), BlendMode::kSrc, true);
#else
      canvas.Clear(1, Color::FromHex(0xdcdcdc));
#endif
      canvas.RoundRect(2, lcd_frame_, bezel_radius_, kLcdBezel);
      canvas.FillRect(3, stage_clip_, kWhite);
      wheel_.Render(canvas);
    } else {
      canvas.Clear(1, kWhite);
    }
    const auto stage_scope = canvas.EnterClipScope(stage_clip_);

    {
      const auto view_scope = canvas.EnterClipScope(viewport_clip_);
      std::array<const CoverSlot*, kSlotCount> order{};
      int count = 0;
      for (const auto& slot : slots_) {
        if (slot.active) {
          order[count++] = &slot;
        }
      }
#if MCUI_COVER_FLOW_SHELF_CACHE
      const bool flipping = Flip() > 0;
      ++shelf_epoch_;
#else
      const bool flipping = flip_.value > 0.005f;
#endif
      std::sort(order.begin(), order.begin() + count, [&](const CoverSlot* a, const CoverSlot* b) {
        const bool a_hero = flipping && a->item == flip_item_;
        const bool b_hero = flipping && b->item == flip_item_;
        if (a_hero != b_hero) {
          return b_hero;
        }
        const float ax = std::abs(a->x.value);
        const float bx = std::abs(b->x.value);
        return ax == bx ? a->item < b->item : ax > bx;
      });

      for (int i = 0; i < count; ++i) {
        sleeves_[i] = ProjectSleeve(*order[i]);
      }
      auto sample = SampleMode::kBilinear;
#if MCUI_COVER_FLOW_SHELF_CACHE
      if (InMotion()) {
        sample = SampleMode::kNearest;
      }
      DrawCachedScene(canvas, order, count, sample);
#else
      for (int i = 0; i < count; ++i) {
        DrawSleeve(canvas, i, count, true, sample);
      }
      for (int i = 0; i < count; ++i) {
        DrawSleeve(canvas, i, count, false, sample);
      }
#endif
      DrawCaption(canvas, AlbumIndex(CenteredItem()));
      canvas.ExitClipScope(view_scope);
    }

    canvas.BlitSurface(42, status_bar_.View(), {stage_clip_.x, stage_clip_.y},
                       status_bar_.Version());

    canvas.ExitClipScope(stage_scope);
    if (portrait_) {
      DrawLcdCorners(canvas);
    }
  }

 private:
#if MCUI_COVER_FLOW_SHELF_CACHE
  enum class WingStatus { kInvalid, kReady, kUnavailable };

  bool InMotion() const {
    return velocity_ != 0 || position_ != selected_item_ || cruise_.active || flow_lean_.active ||
           flip_.active || state_ == FlowState::kOpening || state_ == FlowState::kClosing ||
           std::any_of(slots_.begin(), slots_.end(), [](const CoverSlot& slot) {
             return slot.active && (slot.x.active || slot.z.active || slot.yaw.active);
           });
  }

  void ClearShelfCache() {
    for (auto& entry : shelf_cache_) {
      entry.left.Destroy();
      entry.right.Destroy();
      entry.caption.Destroy();
      entry.album = -1;
      entry.last_used = 0;
    }
    shelf_epoch_ = 0;
    shelf_unavailable_ = false;
  }

  void BakeShelf(ShelfEntry& entry, const SurfaceView& cover) {
    const auto left = entry.left.MutableSurface();
    const auto right = entry.right.MutableSurface();
    for (int y = 0; y < kShelfHeight; ++y) {
      const int mirror_y = y - kCoverTexSize;
      const int src_y = mirror_y < 0 ? y : kCoverTexSize - 1 - mirror_y;
      const auto* src = reinterpret_cast<const uint16_t*>(cover.RowBytes(src_y));
      auto* left_row = left.RowPtr(y);
      auto* right_row = right.RowPtr(y);
      const float alpha = mirror_y < 0 ? 1.0f
          : 0.30f * (1.0f - (mirror_y + 0.5f) / kShelfMirrorRows);
      for (int x = 0; x < kShelfWidth; ++x) {
        const uint16_t pixel = src[x];
        const float u = (x + 0.5f) / kShelfWidth;
        const auto shade = [&](float light) {
          const float multiplier = alpha * light / 255.0f;
          const auto channel = [&](int shift, int mask) {
            const int value = (pixel >> shift) & mask;
            return static_cast<int>(value * multiplier + mask * (1 - alpha) + 0.5f) << shift;
          };
          return static_cast<uint16_t>(channel(11, 31) | channel(5, 63) | channel(0, 31));
        };
        left_row[x] = shade(std::lerp(185.0f, 252.0f, u));
        right_row[x] = shade(std::lerp(252.0f, 185.0f, u));
      }
    }
    entry.left.MarkDirty();
    entry.right.MarkDirty();
  }

  void BakeShelfCaption(ShelfEntry& entry, int album) {
    entry.caption_ink = {};
    if (!PrepareCaption(album) || caption_ink_.Empty()) {
      return;
    }
    const auto source = caption_.MutableSurface().SubSurface(caption_ink_);
    auto target = entry.caption.MutableSurface();
    if (target.width != source.width || target.height != source.height) {
      if (!Allocate(*cache_allocator_, entry.caption, source.width, source.height)) {
        return;
      }
      target = entry.caption.MutableSurface();
    }
    for (int16_t y = 0; y < source.height; ++y) {
      std::copy_n(source.RowArgb8888(y), source.width, target.RowArgb8888(y));
    }
    entry.caption.MarkDirty();
    entry.caption_ink = caption_ink_;
  }

  ShelfEntry* GetShelf(int album) {
    ShelfEntry* oldest = nullptr;
    for (auto& entry : shelf_cache_) {
      if (entry.album == album) {
        entry.last_used = shelf_epoch_;
        return &entry;
      }
      // A projected sleeve can still borrow this slot until the frame has been rendered.
      if (entry.last_used != shelf_epoch_ &&
          (oldest == nullptr || entry.last_used < oldest->last_used)) {
        oldest = &entry;
      }
    }
    if (oldest == nullptr || shelf_unavailable_) {
      return nullptr;
    }
    if (!oldest->left.Valid() &&
        (!Allocate(*cache_allocator_, oldest->left, kShelfStorageWidth, kShelfHeight,
                   PixelFormat::kRgb565) ||
         !Allocate(*cache_allocator_, oldest->right, kShelfStorageWidth, kShelfHeight,
                   PixelFormat::kRgb565))) {
      oldest->left.Destroy();
      oldest->right.Destroy();
      shelf_unavailable_ = true;
      return nullptr;
    }
    const auto* cover = CatalogAlbum(album).cover;
    BakeShelf(*oldest, cover != nullptr ? *cover : cover_.View());
    BakeShelfCaption(*oldest, album);
    oldest->album = album;
    oldest->last_used = shelf_epoch_;
    return oldest;
  }
#endif
  static constexpr float kXSlope = 1.05f;
  static constexpr float kYawSlope = 1.24f;
  static constexpr float kZSlope = 1.34f;

  static bool Allocate(IAllocator& allocator, OwnedSurface& surface, int16_t width, int16_t height,
                       PixelFormat format = PixelFormat::kArgb8888) {
    return surface.Create(allocator, width, height, format) == RenderStatus::kOk;
  }

  void DrawLcdCorners(Canvas& canvas) const {
    const int16_t r = lcd_inner_radius_;
    const int16_t right = static_cast<int16_t>(stage_clip_.Right() - r);
    const int16_t bottom = static_cast<int16_t>(stage_clip_.Bottom() - r);
    const Rect corners[] = {
        {stage_clip_.x, stage_clip_.y, r, r}, {right, stage_clip_.y, r, r},
        {stage_clip_.x, bottom, r, r}, {right, bottom, r, r},
    };
    const int16_t bezel = stage_clip_.x - lcd_frame_.x;
    uint32_t id = 43;
    for (const Rect& corner : corners) {
      const auto scope = canvas.EnterClipScope(corner);
      canvas.RoundRect(id++, lcd_frame_, bezel + r, Color::FromHex(0, 0), bezel, kLcdBezel);
      canvas.ExitClipScope(scope);
    }
  }

  bool InitPortrait(const ExampleHostContext& host) {
    const int16_t width = host.caps.width;
    const int16_t height = host.caps.height;
    Rect body{0, 0, width, height};
#if MCUI_COVER_FLOW_SHELL_CHROME
    const int pad = std::min<int>(width / 4, std::max(16L, std::lround(width * 0.045f)));
    body.width = std::min<long>(width - 2 * pad, std::lround((height - 2 * pad) * 0.60f));
    body.height = std::min<long>(height - 2 * pad, std::lround(body.width / 0.60f));
    body.x = (width - body.width) / 2;
    body.y = (height - body.height) / 2;
#endif
    const int margin_x = std::min<int>(body.width / 8,
                                       std::max(16L, std::lround(body.width * 0.055f)));
    const int margin_y = std::min<int>(body.height / 8,
                                       std::max(16L, std::lround(body.height * 0.035f)));
    const int bezel = std::min<int>(body.width / 12,
                                    std::max(3L, std::lround(body.width * 0.011f)));
    bezel_radius_ = std::max(6L, std::lround(body.width * 0.018f));
    const int lcd_units =
        std::min((body.width - 2 * (margin_x + bezel)) / 4,
                 static_cast<int>(std::lround(body.height * 0.40f)) / 3);
    const int lcd_width = 4 * lcd_units;
    const int lcd_height = 3 * lcd_units;
    const int frame_width = lcd_width + 2 * bezel;
    scale_ = lcd_width / kStageWidth;
    lcd_inner_radius_ = std::min<long>(lcd_height / 2, std::max(4L, std::lround(scale_ * 3.5f)));
    lcd_frame_ = {static_cast<int16_t>((width - frame_width) / 2),
                  static_cast<int16_t>(body.y + margin_y), static_cast<int16_t>(frame_width),
                  static_cast<int16_t>(lcd_height + 2 * bezel)};
    stage_left_ = lcd_frame_.x + bezel;
    stage_top_ = lcd_frame_.y + bezel;
    const int wheel_region = body.Bottom() - lcd_frame_.Bottom();
    const int diameter = std::min(std::lround(body.width * 0.64f),
                                  std::lround(wheel_region * 0.72f)) & ~1;
    if (lcd_units == 0 || diameter < 16 ||
        !wheel_.Init(*host.allocator, {static_cast<int16_t>(width / 2),
                                      static_cast<int16_t>(lcd_frame_.Bottom() + wheel_region / 2)},
                    diameter)) {
      return false;
    }
#if MCUI_COVER_FLOW_SHELL_CHROME
    if (!Allocate(*host.allocator, shell_, width, height)) {
      return false;
    }
    PaintShell(shell_.MutableSurface(), body);
#endif
    return true;
  }

  void CloseTracklist() {
    TakeControl();
    if (state_ == FlowState::kOpening || state_ == FlowState::kOpen) {
      state_ = FlowState::kClosing;
    }
  }

  bool PrepareStatusBar() {
    PaintStatusBar(status_art_, playing_);
    const float scale = scale_ * 0.5f;
    return BakeOverlay(status_bar_, status_art_.View(),
                       {.a = scale,
                        .d = scale,
                        .tx = stage_left_ - stage_clip_.x,
                        .ty = stage_top_ - stage_clip_.y},
                       kWhite);
  }

  void TogglePlayback() {
    TakeControl();
    playing_ = !playing_;
    (void)PrepareStatusBar();
  }

  void HandleWheelAction(cover_flow::WheelAction action) {
    using cover_flow::WheelZone;
    if (action.steps != 0) {
      MoveWheel(action.steps);
    }
    if (action.was_scrolling && state_ == FlowState::kBrowse) {
      const double lookahead = std::abs(velocity_) < 0.1 ? 0.0
          : std::clamp(velocity_ * 0.05, -0.35, 0.35);
      BrakeWheel(lookahead);
    }
    switch (action.tap) {
      case WheelZone::kCenter:
        if (state_ == FlowState::kOpen || state_ == FlowState::kOpening) {
          TogglePlayback();
        } else {
          Toggle();
        }
        break;
      case WheelZone::kMenu: CloseTracklist(); break;
      case WheelZone::kNext: MoveSelection(1); break;
      case WheelZone::kPlayPause: TogglePlayback(); break;
      case WheelZone::kPrev: MoveSelection(-1); break;
      case WheelZone::kNone: break;
    }
  }

  void HandlePortraitPointer(const core::InputEvent& event) {
    using core::InputEventType;
    const Point point = event.pos;
    if (event.type == InputEventType::kPointerDown) {
      lcd_pressed_ = lcd_dragged_ = pointer_pressed_ = false;
      if (wheel_.PointerDown(point, event.timestamp_ms)) {
        TakeControl();
        wheel_pause_braked_ = false;
        if (wheel_.ring_captured() && state_ == FlowState::kBrowse) {
          BrakeWheel(0.0);
        }
      } else if (stage_clip_.Contains({point.x, point.y, 1, 1})) {
        lcd_pressed_ = true;
        pointer_pressed_ = HitCenter(point);
        lcd_start_ = point;
        lcd_steps_ = 0;
        lcd_tracks_ = state_ == FlowState::kOpening || state_ == FlowState::kOpen;
        TakeControl();
      }
      return;
    }
    if (wheel_.captured()) {
      if (event.type == InputEventType::kPointerUp) {
        HandleWheelAction(wheel_.PointerUp(point, event.timestamp_ms));
      } else {
        const uint32_t move_seq = wheel_.move_seq();
        const int steps = wheel_.PointerMove(point, event.timestamp_ms);
        if (wheel_.move_seq() != move_seq) {
          wheel_pause_braked_ = false;
          if (steps == 0 && wheel_.scrolling() && state_ == FlowState::kBrowse) {
            const int direction = wheel_.last_direction();
            if ((direction > 0 && (selected_item_ < position_ || velocity_ < -0.5)) ||
                (direction < 0 && (selected_item_ > position_ || velocity_ > 0.5))) {
              BrakeWheel(0.0);
            }
          }
        }
        if (steps != 0) {
          MoveWheel(steps);
        }
      }
      return;
    }
    if (!lcd_pressed_) return;

    const int dx = point.x - lcd_start_.x;
    const int dy = point.y - lcd_start_.y;
    lcd_dragged_ |= std::max(std::abs(dx), std::abs(dy)) >= std::max(8.0f, 8.0f * scale_);
    const float step_size = std::max(8.0f, (lcd_tracks_ ? 26.0f : 58.0f) * scale_);
    const int steps = static_cast<int>((lcd_tracks_ ? -dy : -dx) / step_size);
    if (steps != lcd_steps_) {
      MoveSelection(steps - lcd_steps_);
      lcd_steps_ = steps;
    }
    if (event.type == InputEventType::kPointerUp) {
      if (!lcd_dragged_ && pointer_pressed_ && stage_clip_.Contains({point.x, point.y, 1, 1}) &&
          HitCenter(point)) {
        Toggle();
      }
      lcd_pressed_ = pointer_pressed_ = false;
    }
  }

  int CenteredItem() const { return static_cast<int>(std::round(position_)); }

  float Flip() const { return std::clamp(flip_.value, 0.0f, 1.0f); }

  int CurrentTrackCount() const {
    return std::max(1, CatalogAlbum(AlbumIndex(selected_item_)).track_count);
  }

  void ClampScroll() {
    const int total = CurrentTrackCount();
    selected_track_ = std::clamp(selected_track_, 0, total - 1);
    if (selected_track_ < scroll_offset_) {
      scroll_offset_ = selected_track_;
    } else if (selected_track_ >= scroll_offset_ + kVisibleRows) {
      scroll_offset_ = selected_track_ - kVisibleRows + 1;
    }
    scroll_offset_ = std::clamp(scroll_offset_, 0, std::max(0, total - kVisibleRows));
  }

  TargetSlotPose ComputeTargetPose(int item) const {
    const float delta = static_cast<float>(item - position_);
    const float cruise = std::clamp(cruise_.value, 0.0f, 1.0f);
    const float focus = 1.0f - 0.55f * cruise;
    const float soft_x = SoftClamp(kXSlope * delta);
    const float soft_yaw = SoftClamp(kYawSlope * delta);
    const float soft_z = SoftClamp(kZSlope * delta);

    const float x = kStackStep * delta + extra_x_ * focus * soft_x;
    const float z = kSideZ * (1.0f - focus * (1.0f - soft_z * soft_z)) + kFastPullbackZ * cruise;
    const float yaw_norm = std::clamp(soft_yaw + (1.0f - focus) * flow_lean_.value, -1.0f, 1.0f);
    return {.x = x, .z = z, .yaw = kShelfYaw * yaw_norm};
  }

  void SyncSlots(bool snap) {
    const int center = CenteredItem();
    const int min_item = center - kSlotRadius;
    const int max_item = center + kSlotRadius;
    std::array<bool, kSlotCount> present{};

    for (auto& slot : slots_) {
      if (slot.active && slot.item >= min_item && slot.item <= max_item) {
        present[slot.item - min_item] = true;
      } else {
        slot.active = false;
      }
    }

    int free_idx = 0;
    for (int offset = 0; offset < kSlotCount; ++offset) {
      if (present[offset]) {
        continue;
      }
      while (free_idx < kSlotCount && slots_[free_idx].active) {
        ++free_idx;
      }
      if (free_idx >= kSlotCount) {
        break;
      }
      const int item = min_item + offset;
      const TargetSlotPose target = ComputeTargetPose(item);
      auto& slot = slots_[free_idx++];
      slot.item = item;
      slot.active = true;
      slot.x.SnapTo(target.x);
      if (!snap && velocity_ != 0.0) {
        slot.x.velocity = static_cast<float>(-velocity_) * kStackStep;
        slot.x.active = true;
      }
      slot.z.SnapTo(target.z);
      slot.yaw.SnapTo(target.yaw);
    }
  }

  void StepPhysicsSubstep(uint32_t dt_ms) {
    const double dt = dt_ms * 0.001;
    // Velocity-bounded critically damped scroll kinematics (zero overshoot, zero spike).
    const double error = static_cast<double>(selected_item_) - position_;
    const double desired_vel =
        std::clamp(error * kScrollTrackGain, static_cast<double>(-kMaxScrollSpeed),
                   static_cast<double>(kMaxScrollSpeed));
    const double alpha = 1.0 - std::exp(-static_cast<double>(kScrollAccel) * dt);
    velocity_ += (desired_vel - velocity_) * alpha;
    position_ += velocity_ * dt;
    if (std::abs(static_cast<double>(selected_item_) - position_) < 0.0004 &&
        std::abs(velocity_) < 0.004) {
      position_ = selected_item_;
      velocity_ = 0;
    }

    const float speed = static_cast<float>(std::abs(velocity_));
    const float target_cruise = std::clamp((speed - kCruiseStartSpeed) / 3.5f, 0.0f, 1.0f);
    cruise_.SetTarget(target_cruise);
    cruise_.Step(dt_ms, target_cruise > cruise_.value ? kCruiseAttackSpring : kCruiseReleaseSpring);

    const float target_lean = std::clamp(static_cast<float>(-velocity_) * 0.055f, -0.38f, 0.38f);
    flow_lean_.SetTarget(target_lean);
    flow_lean_.Step(dt_ms, kFlowLeanSpring);

    const float flip_target =
        (state_ == FlowState::kOpening || state_ == FlowState::kOpen) ? 1.0f : 0.0f;
    flip_.SetTarget(flip_target);
    flip_.Step(dt_ms, kFlipSpring);
    if (state_ == FlowState::kOpening && flip_.value >= 0.985f) {
      state_ = FlowState::kOpen;
    } else if (state_ == FlowState::kClosing && flip_.value <= 0.015f) {
      state_ = FlowState::kBrowse;
    }

    SyncSlots(false);
    for (auto& slot : slots_) {
      if (!slot.active) {
        continue;
      }
      const TargetSlotPose target = ComputeTargetPose(slot.item);
      slot.x.SetTarget(target.x);
      slot.x.Step(dt_ms, kSlotXSpring);
      slot.z.SetTarget(target.z);
      slot.z.Step(dt_ms, kSlotZSpring);
      slot.yaw.SetTarget(target.yaw);
      slot.yaw.Step(dt_ms, kSlotYawSpring);
    }
  }

  void UpdatePhysics(uint32_t dt_ms) {
    // Substep at <= 4 ms for identical physical trajectories across 30/60/120 Hz hosts.
    uint32_t remaining = std::min<uint32_t>(dt_ms, 100);
    while (remaining > 0) {
      const uint32_t step = std::min(remaining, kSubStepMs);
      StepPhysicsSubstep(step);
      remaining -= step;
    }
  }

  void UpdateDemo(uint32_t dt_ms) {
    while (dt_ms > 0) {
      const uint32_t boundary = demo_ms_ < kDemoOpenMs ? kDemoOpenMs :
                                demo_ms_ < kDemoCloseMs ? kDemoCloseMs :
                                demo_ms_ < kDemoBurstMs ? kDemoBurstMs : kDemoLengthMs;
      const uint32_t step = std::min(dt_ms, boundary - demo_ms_);
      UpdatePhysics(step);
      demo_ms_ += step;
      dt_ms -= step;
      if (demo_ms_ == kDemoOpenMs) {
        flip_item_ = selected_item_;
        state_ = FlowState::kOpening;
      } else if (demo_ms_ == kDemoCloseMs) {
        state_ = FlowState::kClosing;
      } else if (demo_ms_ == kDemoBurstMs && !demo_burst_triggered_) {
        demo_burst_triggered_ = true;
        selected_item_ += 4;
      } else if (demo_ms_ == kDemoLengthMs) {
        demo_ms_ = 0;
        demo_burst_triggered_ = false;
        ++selected_item_;
        selected_track_ = 0;
        scroll_offset_ = 0;
      } else if (state_ == FlowState::kOpen && demo_ms_ > kDemoOpenMs + 420) {
        const uint32_t open_elapsed = demo_ms_ - kDemoOpenMs - 420;
        selected_track_ = static_cast<int>(std::min<uint32_t>(open_elapsed / kDemoTrackMs, 3));
        ClampScroll();
      }
    }
  }

  void TakeControl() {
    if (interactive_) {
      return;
    }
    interactive_ = true;
    if (state_ == FlowState::kBrowse) {
      selected_item_ = CenteredItem();
    }
  }

  void MoveSelection(int delta) {
    TakeControl();
    if (state_ == FlowState::kBrowse || state_ == FlowState::kClosing) {
      state_ = FlowState::kBrowse;
      selected_item_ += delta;
    } else if (state_ == FlowState::kOpen || state_ == FlowState::kOpening) {
      selected_track_ = std::clamp(selected_track_ + delta, 0, CurrentTrackCount() - 1);
      ClampScroll();
    }
  }

  void BrakeWheel(double lookahead) {
    const int center = CenteredItem();
    selected_item_ = std::clamp(static_cast<int>(std::lround(position_ + lookahead)),
                                center - 1, center + 1);
    velocity_ = 0;
  }

  void MoveWheel(int steps) {
    if (state_ == FlowState::kOpen || state_ == FlowState::kOpening) {
      MoveSelection(steps);
      return;
    }
    state_ = FlowState::kBrowse;
    const int center = CenteredItem();
    const bool reversing = (steps > 0 && selected_item_ < position_) ||
                           (steps < 0 && selected_item_ > position_);
    if (reversing && steps * velocity_ < 0) {
      velocity_ = 0;
    }
    const int base = reversing ? center : selected_item_;
    selected_item_ = std::clamp(base + steps, center - 2, center + 2);
  }

  void Toggle() {
    TakeControl();
    switch (state_) {
      case FlowState::kBrowse: {
        const int target = CenteredItem();
        selected_item_ = target;
        if (flip_item_ != target) {
          flip_.SnapTo(0.0f);
          flip_item_ = target;
        }
        selected_track_ = 0;
        scroll_offset_ = 0;
        state_ = FlowState::kOpening;
        break;
      }
      case FlowState::kOpening:
      case FlowState::kOpen:
        state_ = FlowState::kClosing;
        break;
      case FlowState::kClosing:
        selected_item_ = flip_item_;
        state_ = FlowState::kOpening;
        break;
    }
  }

  static constexpr int16_t kBorderWidth = 2;
  static constexpr int16_t kHeaderHeight = 88;
  static constexpr int16_t kRowHeight = 48;
  static constexpr int16_t kTextLeft = 22;
  static constexpr int16_t kDurationRight = 496;
  static constexpr int16_t kScrollX0 = 508;
  static constexpr int16_t kScrollX1 = 514;

  void PaintCard(const Surface& surface, int track_count) const {
    constexpr auto kBorder = Color::FromHex(0xb0b8c2);
    constexpr auto kBody = Color::FromHex(0xffffff);
    constexpr auto kThumb = Color::FromHex(0x4b5563);
    const int selected_row = selected_track_ - scroll_offset_;
    const int selection_y = kHeaderHeight + selected_row * kRowHeight;

    const int track_top = kHeaderHeight + 8;
    const int track_bot = surface.height - 8;
    const int track_span = track_bot - track_top;
    const bool show_scroll = track_count > kVisibleRows;
    const int thumb_h =
        show_scroll ? std::max(36, (track_span * kVisibleRows) / track_count) : track_span;
    const int max_scroll = std::max(1, track_count - kVisibleRows);
    const int thumb_top = track_top + ((track_span - thumb_h) * scroll_offset_) / max_scroll;
    const int thumb_bot = thumb_top + thumb_h;

    for (int y = 0; y < surface.height; ++y) {
      Color fill = kBody;
      if (y >= kBorderWidth && y < kHeaderHeight) {
        const float t = static_cast<float>(y - kBorderWidth) / (kHeaderHeight - kBorderWidth - 1);
        fill = Color::Lerp(Color::FromHex(0x6585ad), Color::FromHex(0x789ab3), t);
        if (y >= kHeaderHeight - kBorderWidth) {
          fill = Color::FromHex(0x6d87a3);
        }
      } else if (selected_row >= 0 && selected_row < kVisibleRows &&
                 y >= selection_y && y < selection_y + kRowHeight) {
        const float t = static_cast<float>(y - selection_y) / (kRowHeight - 1);
        fill = Color::Lerp(Color::FromHex(0x3cb8ff), Color::FromHex(0x347ab5), t);
        if (y >= selection_y + kRowHeight - kBorderWidth) {
          fill = Color::FromHex(0x2b689c);
        }
      }

      auto* pixels = surface.RowPtr(y);
      std::fill_n(pixels, surface.width, (y < kBorderWidth ? kBorder : fill).ToRgb565());
      std::fill_n(pixels, kBorderWidth, kBorder.ToRgb565());
      std::fill_n(pixels + surface.width - kBorderWidth, kBorderWidth, kBorder.ToRgb565());
      if (show_scroll && y >= thumb_top && y < thumb_bot) {
        std::fill(pixels + kScrollX0, pixels + kScrollX1, kThumb.ToRgb565());
      }
    }
  }

  void PrepareCard(int index) {
    if (index == card_album_ && selected_track_ == card_track_ && scroll_offset_ == card_scroll_) {
      return;
    }
    const AlbumView album = CatalogAlbum(index);
    PaintCard(card_.MutableSurface(), album.track_count);

    StaticDisplayList<2 + 2 * kVisibleRows> lettering;
    uint8_t text_buf[1024];
    FrameArena text_arena(text_buf, sizeof(text_buf));
    Canvas canvas(lettering.List(), {0, 0, kCardTexWidth, kCardTexHeight}, &text_arena);
    constexpr int kHeaderMaxW = kCardTexWidth - 2 * kTextLeft;
    constexpr int kTrackMaxW = kDurationRight - kTextLeft - 76;
    DrawText(canvas, 1, album.title, assets::CardTitleFont(), kTextLeft, 41, kWhite,
             TextAlign::kLeft, kHeaderMaxW);
    DrawText(canvas, 2, album.artist, assets::CardArtistFont(), kTextLeft, 71,
             Color::FromHex(0xebf3fa), TextAlign::kLeft, kHeaderMaxW);

    for (int row = 0; row < kVisibleRows; ++row) {
      const int track_index = scroll_offset_ + row;
      if (track_index >= album.track_count) {
        break;
      }
      const int baseline = kHeaderHeight + row * kRowHeight + 33;
      const auto id = static_cast<uint32_t>(3 + row * 2);
      const bool selected = track_index == selected_track_;
      const Color text_color = selected ? kWhite : kBlack;
      DrawText(canvas, id, album.TrackTitle(track_index), assets::CardTrackFont(), kTextLeft,
               baseline, text_color, TextAlign::kLeft, kTrackMaxW);
      DrawText(canvas, id + 1, album.TrackDuration(track_index), assets::CardTrackFont(),
               kDurationRight, baseline, text_color, TextAlign::kRight);
    }

    SoftwareRasterizer rasterizer;
    if (card_.RenderTo(rasterizer, lettering.List(), {}, false) == RenderStatus::kOk) {
      card_album_ = index;
      card_track_ = selected_track_;
      card_scroll_ = scroll_offset_;
    }
  }

  SleevePose Pose(const CoverSlot& slot) const {
    float turn = std::clamp(std::abs(slot.yaw.value) / kShelfYaw, 0.0f, 1.0f);
#if MCUI_COVER_FLOW_SHELF_CACHE
    turn = std::min(turn / kShelfTurn, 1.0f);
#endif
    const float flip = Flip();
    const float near_light = std::lerp(255.0f, 252.0f, turn);
    const float far_light = std::lerp(255.0f, 185.0f, turn);
    const bool facing_right = slot.yaw.value < 0;
    SleevePose pose{
        .x = slot.x.value * scale_,
        .y = (kCoverY - kCameraY) * scale_,
        .z = slot.z.value * scale_,
        .yaw = slot.yaw.value,
        .width = kCoverSize * scale_,
        .height = kCoverSize * scale_,
        .left_light = facing_right ? near_light : far_light,
        .right_light = facing_right ? far_light : near_light,
        .reflection_alpha = std::lerp(0.38f, 0.30f, turn)};

    if (slot.item == flip_item_ && flip > 0.0f) {
      pose.x *= 1 - flip;
      pose.y = std::lerp(pose.y, (kCardY - kCameraY) * scale_, flip);
      pose.z = pose.z * (1 - flip) + 12 * std::sin(kPi * flip) * scale_;
      pose.yaw = std::lerp(pose.yaw, kPi, flip);
      pose.back = pose.yaw > kPi * 0.5f;
      if (pose.back) {
        pose.yaw -= kPi;
      }
      pose.width = std::lerp(kCoverSize, kCardTexWidth * 0.5f, flip) * scale_;
      pose.height = std::lerp(kCoverSize, kCardTexHeight * 0.5f, flip) * scale_;
      pose.left_light = std::lerp(pose.left_light, 255.0f, flip);
      pose.right_light = std::lerp(pose.right_light, 255.0f, flip);
      pose.reflection_alpha *= pose.back ? 0 : std::max(1 - 2 * flip, 0.0f);
#if !MCUI_COVER_FLOW_SHELF_CACHE
    } else if (flip > 0.0f) {
      const float side_sign = slot.item < flip_item_ ? -1.0f : 1.0f;
      pose.x += side_sign * 12 * flip * scale_;
#endif
    }
    return pose;
  }

  bool Project(const SleevePose& pose, int texture_width, int texture_height, bool reflection,
               Quad& quad) const {
    const auto left = Byte(pose.left_light);
    const auto right = Byte(pose.right_light);
    const auto alpha = reflection ? Byte(255 * pose.reflection_alpha) : uint8_t{255};
    const auto bottom_alpha = reflection ? uint8_t{0} : alpha;
    const float height = pose.height * (reflection ? kReflectionDepth : 1.0f);
    // Sampling to the center of the opaque last texel keeps both faces flush with the seam.
    float last_row = texture_height - 0.5f;
#if MCUI_COVER_FLOW_SHELF_CACHE
    if (!pose.back) {
      last_row = texture_height;
    }
#endif
    return ProjectQuad3D({.center = center_,
                          .width = pose.width,
                          .height = height,
                          .yaw_rad = pose.yaw,
                          .translate_x = pose.x,
                          .translate_y = pose.y + (reflection ? (pose.height + height) * 0.5f : 0),
                          .translate_z = pose.z,
                          .focal_length = kFocalLength * scale_,
                          .src_v0 = reflection ? last_row : 0.0f,
                          .src_u1 = static_cast<float>(texture_width),
                          .src_v1 = reflection ? last_row - texture_height * kReflectionDepth
                                               : last_row,
                          .top_left = {left, left, left, alpha},
                          .top_right = {right, right, right, alpha},
                          .bottom_right = {right, right, right, bottom_alpha},
                          .bottom_left = {left, left, left, bottom_alpha}}, quad.data());
  }

  ProjectedSleeve ProjectSleeve(const CoverSlot& slot) {
    const SleevePose pose = Pose(slot);
    if (std::abs(std::abs(pose.yaw) - kPi * 0.5f) < 1e-5f) {
      return {};
    }
    const int index = AlbumIndex(slot.item);
    SurfaceView view{};
    uint32_t version = 1;
    if (pose.back) {
      PrepareCard(index);
      view = card_.View();
      version = card_.Version();
    } else {
      const AlbumView album = CatalogAlbum(index);
      if (album.cover != nullptr) {
        view = *album.cover;
        version = 1;
      } else {
        view = cover_.View();
        version = cover_.Version();
      }
    }
    ProjectedSleeve sleeve;
    if (!Project(pose, view.width, view.height, false, sleeve.face) ||
        !Project(pose, view.width, view.height, true, sleeve.mirror)) {
      return {};
    }

    // Both polygons share identical projected seam vertices, including their depth.
    for (int i = 0; i < 2; ++i) {
      const auto& corner = sleeve.face[3 - i];
      sleeve.mirror[i].x = corner.x;
      sleeve.mirror[i].y = corner.y;
      sleeve.mirror[i].w = corner.w;
    }
    sleeve.texture = view;
    sleeve.texture_version = version;
    const auto slot_index = static_cast<uint32_t>(&slot - slots_.data());
    sleeve.id = 100 + 2 * slot_index;
    sleeve.valid = true;
#if MCUI_COVER_FLOW_SHELF_CACHE
    if (QuadBounds(sleeve.face, viewport_clip_).Empty() &&
        QuadBounds(sleeve.mirror, viewport_clip_).Empty()) {
      return {};
    }
    const bool flipping_hero = Flip() > 0 && slot.item == flip_item_;
    if (flipping_hero) {
      sleeve.floor_alpha = Byte(255 * std::max(1 - 2 * Flip(), 0.0f));
      sleeve.open_card = pose.back && pose.yaw == 0 && state_ == FlowState::kOpen &&
                         Flip() >= 0.999f && !flip_.active;
    } else if (std::abs(pose.yaw) >= kShelfTurn * kShelfYaw) {
      if (const auto* entry = GetShelf(index)) {
        const auto& art = pose.yaw > 0 ? entry->left : entry->right;
        sleeve.texture = art.View();
        sleeve.texture.width = kShelfWidth;
        sleeve.texture_version = art.Version();
        sleeve.face[3] = sleeve.mirror[3];
        sleeve.face[2] = sleeve.mirror[2];
        for (int i = 0; i < 4; ++i) {
          sleeve.face[i].u = (i == 1 || i == 2) ? kShelfWidth : 0.0f;
          sleeve.face[i].v = i >= 2 ? kCoverTexSize * (1 + kReflectionDepth) : 0.0f;
          sleeve.face[i].color = kWhite;
        }
        sleeve.combined = true;
      }
    }
    if (!sleeve.combined && sleeve.floor_alpha != 0) {
      sleeve.floor = sleeve.mirror;
      for (auto& vertex : sleeve.floor) {
        vertex.color = {255, 255, 255, sleeve.floor_alpha};
        vertex.u = vertex.v = 0.5f;
      }
    }
#endif
    return sleeve;
  }

  Rect VisibleSleeve(const Quad& quad, int first_occluder, int count) const {
    const float min_x = std::min(quad[0].x, quad[1].x);
    const float max_x = std::max(quad[0].x, quad[1].x);
    if (min_x == max_x) {
      return {};
    }
    int left = std::max<int>(viewport_clip_.x, std::floor(min_x));
    int right = std::min<int>(viewport_clip_.Right(), std::ceil(max_x));
    for (int j = first_occluder; j < count && left < right; ++j) {
      const auto& closer = sleeves_[j];
      const auto& face = closer.face;
      if (!closer.valid || closer.texture.format != PixelFormat::kRgb565 ||
          !std::all_of(face.begin(), face.end(), [](const auto& p) { return p.color.a == 255; })) {
        continue;
      }
      const int outer_left = static_cast<int>(std::ceil(std::min(face[0].x, face[1].x))) + 1;
      const int outer_right = static_cast<int>(std::floor(std::max(face[0].x, face[1].x))) - 1;
      const int lo = std::max(left, outer_left);
      const int hi = std::min(right, outer_right);
      if (lo >= hi || (lo > left && hi < right)) {
        continue;
      }
      const auto covered = [&](float x) {
#if MCUI_COVER_FLOW_SHELF_CACHE
        const auto& bottom = !closer.combined && closer.floor_alpha == 255
                                 ? closer.mirror : face;
#else
        const auto& bottom = face;
#endif
        return EdgeY(face[0], face[1], x) <= EdgeY(quad[0], quad[1], x) &&
               EdgeY(bottom[3], bottom[2], x) >= EdgeY(quad[3], quad[2], x);
      };
      // The projected top and bottom edges are linear across the overlap.
      if (covered(lo) && covered(hi)) {
        if (lo == left) {
          left = hi;
        } else {
          right = lo;
        }
      }
    }
    return left < right ? Rect{static_cast<int16_t>(left), viewport_clip_.y,
                               static_cast<int16_t>(right - left), viewport_clip_.height}
                        : Rect{};
  }

#if MCUI_COVER_FLOW_SHELF_CACHE
  void DrawReflectionFloor(Canvas& canvas, int index, const Rect& clip) const {
    const auto& sleeve = sleeves_[index];
    const Rect mirror_bounds = QuadBounds(sleeve.mirror, clip);
    const int middle = mirror_bounds.x + mirror_bounds.width / 2;
    Rect left;
    Rect right;
    for (int i = 0; i < index; ++i) {
      const auto& farther = sleeves_[i];
      if (!farther.valid) {
        continue;
      }
      Rect bounds = QuadBounds(farther.face, mirror_bounds);
      if (!farther.combined) {
        bounds = bounds.Union(QuadBounds(farther.mirror, mirror_bounds));
      }
      auto& side = bounds.x + bounds.width / 2 < middle ? left : right;
      side = side.Union(bounds);
    }
    if (left.Intersects(right)) {
      left = left.Union(right);
      right = {};
    }
    // Match the baked white floor only where farther sleeves can contribute pixels.
    const auto draw = [&](const Rect& bounds, uint32_t id) {
      if (!bounds.Empty()) {
        const auto scope = canvas.EnterClipScope(bounds);
        canvas.BlitQuad(id, SurfaceView::FromRgb565(&kWhitePixel, 1, 1, 1),
                        sleeve.floor.data(), SampleMode::kNearest);
        canvas.ExitClipScope(scope);
      }
    };
    draw(left, sleeve.id + 100);
    draw(right, sleeve.id + 101);
  }
#endif

  void DrawSleeve(Canvas& canvas, int index, int count, bool reflection, SampleMode sample) const {
    const auto& sleeve = sleeves_[index];
    if (!sleeve.valid) {
      return;
    }
    const auto& quad = reflection ? sleeve.mirror : sleeve.face;
#if MCUI_COVER_FLOW_SHELF_CACHE
    if (reflection && sleeve.combined) {
      return;
    }
    const int first_occluder = index + 1;
#else
    const int first_occluder = reflection ? 0 : index + 1;
#endif
    if (reflection && quad[0].color.a == 0) {
      return;
    }
    const Rect clip = VisibleSleeve(quad, first_occluder, count);
    if (clip.Empty()) {
      return;
    }
    const auto scope = canvas.EnterClipScope(clip);
#if MCUI_COVER_FLOW_SHELF_CACHE
    if (reflection && sleeve.floor_alpha != 0) {
      DrawReflectionFloor(canvas, index, clip);
    }
#endif
    // The hosts bind a FrameArena to retain the projected vertices.
    canvas.BlitQuad(sleeve.id + !reflection, sleeve.texture, quad.data(), sample,
                    sleeve.texture_version);
    canvas.ExitClipScope(scope);
  }

#if MCUI_COVER_FLOW_SHELF_CACHE
  bool PrepareScreenCard(const Quad& quad, const Rect& bounds) {
    if (card_screen_version_ == card_.Version() && card_screen_.Valid()) {
      return true;
    }
    if (!card_screen_.Valid() &&
        !Allocate(*cache_allocator_, card_screen_, bounds.width, bounds.height,
                  PixelFormat::kRgb565)) {
      return false;
    }
    StaticDisplayList<1> list;
    Canvas canvas(list.List(), bounds);
    if (!canvas.BlitQuad(1, card_.View(), quad.data(), SampleMode::kBilinear)) {
      return false;
    }
    // Move the target origin so the bake retains the live mesh's screen-space sample phase.
    SoftwareRasterizer rasterizer;
    rasterizer.Draw(card_screen_.MutableSurface(), {bounds.x, bounds.y}, bounds,
                    list.List().Data()[0], nullptr);
    card_screen_.MarkDirty();
    card_screen_version_ = card_.Version();
    return true;
  }

  bool BakeWing(Wing& wing, Rect bounds, int count) const {
    wing.bounds = bounds;
    if (bounds.Empty()) {
      return true;
    }
    const auto current = wing.pixels.View();
    if ((current.width != bounds.width || current.height != bounds.height) &&
        !Allocate(*cache_allocator_, wing.pixels, bounds.width, bounds.height,
                  PixelFormat::kRgb565)) {
      return false;
    }
    const Point origin{bounds.x, bounds.y};
    const auto target = wing.pixels.MutableSurface();
    SoftwareRasterizer rasterizer;
    rasterizer.FillRectRaw(target, origin, bounds, kWhite, nullptr);
    StaticDisplayList<4> list;
    alignas(MeshVertex) std::array<std::byte, 4 * (sizeof(Quad) + 6 * sizeof(uint16_t))> storage{};
    FrameArena arena(storage.data(), storage.size());
    for (int i = 0; i < count; ++i) {
      Canvas canvas(list.List(), bounds, &arena);
      DrawSleeve(canvas, i, count, true, SampleMode::kBilinear);
      DrawSleeve(canvas, i, count, false, SampleMode::kBilinear);
      for (std::size_t j = 0; j < list.List().Count(); ++j) {
        const auto& cmd = list.List().Data()[j];
        rasterizer.Draw(target, origin, cmd.clip, cmd, nullptr);
      }
      list.List().Clear();
      arena.Reset();
    }
    wing.pixels.MarkDirty();
    return true;
  }

  bool PrepareWings(const std::array<const CoverSlot*, kSlotCount>& order, int count) {
    const bool settled = std::none_of(order.begin(), order.begin() + count, [](const auto* slot) {
      return slot->x.active || slot->z.active || slot->yaw.active;
    });
    if (!settled || flip_item_ != wing_item_) {
      wing_status_ = WingStatus::kInvalid;
      wing_item_ = flip_item_;
    }
    if (!settled || wing_status_ != WingStatus::kInvalid) {
      return settled && wing_status_ == WingStatus::kReady;
    }
    Rect left;
    Rect right;
    for (int i = 0; i < count; ++i) {
      const auto& sleeve = sleeves_[i];
      if (!sleeve.valid) {
        continue;
      }
      auto& bounds = order[i]->item < flip_item_ ? left : right;
      bounds = bounds.Union(QuadBounds(sleeve.face, viewport_clip_));
      if (!sleeve.combined) {
        bounds = bounds.Union(QuadBounds(sleeve.mirror, viewport_clip_));
      }
    }
    if (!left.Empty()) {
      left.width = left.Right() - viewport_clip_.x;
      left.x = viewport_clip_.x;
    }
    if (!right.Empty()) {
      right.width = viewport_clip_.Right() - right.x;
    }
    const bool ready = (left.Empty() || right.Empty() || left.Right() <= right.x) &&
                       BakeWing(left_wing_, left, count) && BakeWing(right_wing_, right, count);
    wing_status_ = ready ? WingStatus::kReady : WingStatus::kUnavailable;
    return ready;
  }

  void DrawWing(Canvas& canvas, const Wing& wing, const ProjectedSleeve& hero,
               int16_t shift, uint32_t id) const {
    auto clip = wing.bounds;
    if (clip.Empty()) {
      return;
    }
    clip.x += shift;
    const Point origin{clip.x, clip.y};
    clip = clip.Intersect(viewport_clip_);
    if (hero.valid && std::max(hero.face[0].y, hero.face[1].y) <= clip.y &&
        std::min(hero.face[3].y, hero.face[2].y) >= clip.Bottom()) {
      const int left = std::ceil(std::min(hero.face[0].x, hero.face[1].x)) + 1;
      const int right = std::floor(std::max(hero.face[0].x, hero.face[1].x)) - 1;
      if (left < right && clip.Right() <= right && clip.Right() > left) {
        clip.width = std::max(0, left - clip.x);
      } else if (left < right && clip.x >= left && clip.x < right) {
        clip.width = std::max(0, clip.Right() - right);
        clip.x = right;
      }
    }
    if (!clip.Empty()) {
      const auto scope = canvas.EnterClipScope(clip);
      canvas.BlitSurface(id, wing.pixels.View(), origin, wing.pixels.Version(), BlendMode::kSrc);
      canvas.ExitClipScope(scope);
    }
  }

  void DrawCachedScene(Canvas& canvas, const std::array<const CoverSlot*, kSlotCount>& order,
                       int count, SampleMode sample) {
    const bool flipping = Flip() > 0 && count > 0 && order[count - 1]->item == flip_item_;
    int first = 0;
    if (flipping) {
      const auto shift = static_cast<int16_t>(std::lround(12 * Flip() * scale_));
      const auto& hero = sleeves_[count - 1];
      if (PrepareWings(order, count - 1)) {
        DrawWing(canvas, left_wing_, hero, -shift, 50);
        DrawWing(canvas, right_wing_, hero, shift, 51);
        first = count - 1;
      } else {
        for (int i = 0; i < count - 1; ++i) {
          const int offset = order[i]->item < flip_item_ ? -shift : shift;
          auto& sleeve = sleeves_[i];
          for (auto* quad : {&sleeve.face, &sleeve.mirror, &sleeve.floor}) {
            for (auto& vertex : *quad) {
              vertex.x += offset;
            }
          }
        }
      }
    } else if (flip_item_ != wing_item_ ||
               std::any_of(order.begin(), order.begin() + count, [&](const auto* slot) {
                 return slot->item != flip_item_ &&
                        (slot->x.active || slot->z.active || slot->yaw.active);
               })) {
      wing_status_ = WingStatus::kInvalid;
    }
    for (int i = first; i < count; ++i) {
      const auto& sleeve = sleeves_[i];
      const Rect card_bounds = sleeve.open_card ? CardBounds(sleeve.face) : Rect{};
      if (!card_bounds.Empty() && PrepareScreenCard(sleeve.face, card_bounds)) {
        canvas.BlitSurface(52, card_screen_.View(), {card_bounds.x, card_bounds.y},
                           card_screen_.Version(),
                           BlendMode::kSrc);
      } else {
        DrawSleeve(canvas, i, count, true, sample);
        DrawSleeve(canvas, i, count, false, sample);
      }
    }
  }
#endif

  const CoverSlot* FindSlot(int item) const {
    for (const auto& slot : slots_) {
      if (slot.active && slot.item == item) {
        return &slot;
      }
    }
    return nullptr;
  }

  bool HitCenter(Point point) const {
    const int item = state_ == FlowState::kBrowse ? CenteredItem() : selected_item_;
    const CoverSlot* slot = FindSlot(item);
    if (slot == nullptr) {
      return false;
    }
    const SleevePose pose = Pose(*slot);
    Quad quad;
    if (!Project(pose, kCoverTexSize, kCoverTexSize, false, quad)) {
      return false;
    }
    const auto cross = [](const MeshVertex& a, const MeshVertex& b, float x, float y) {
      return (b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x);
    };
    const float orientation = cross(quad[0], quad[1], quad[2].x, quad[2].y);
    if (std::abs(orientation) < 1.0f) {
      return false;
    }
    for (int i = 0; i < 4; ++i) {
      if (cross(quad[i], quad[(i + 1) % 4], point.x, point.y) * orientation < 0) {
        return false;
      }
    }
    return true;
  }

  bool PrepareCaption(int index) {
    if (index == caption_album_) {
      return true;
    }
    StaticDisplayList<2> lettering;
    uint8_t text_buf[256];
    FrameArena text_arena(text_buf, sizeof(text_buf));
    Canvas caption(lettering.List(), {0, 0, kCaptionTexWidth, kCaptionTexHeight}, &text_arena);
    const AlbumView album = CatalogAlbum(index);
    DrawText(caption, 1, album.title, assets::CaptionFont(), kCaptionTexWidth / 2, 34, kBlack,
             TextAlign::kCenter, kCaptionTexWidth - 16);
    DrawText(caption, 2, album.artist, assets::CaptionFont(), kCaptionTexWidth / 2, 70, kBlack,
             TextAlign::kCenter, kCaptionTexWidth - 16);
    SoftwareRasterizer rasterizer;
    const float text_scale = scale_ * 0.5f;
    const Matrix2D transform{
        .a = text_scale,
        .d = text_scale,
        .tx = center_.x - kCaptionTexWidth * text_scale * 0.5f - caption_origin_.x,
        .ty = stage_top_ + 204 * scale_ - 34 * text_scale - caption_origin_.y};
    constexpr auto transparent = Color::FromHex(0, 0);
    Rect text_bounds;
    for (std::size_t i = 0; i < lettering.List().Count(); ++i) {
      text_bounds = text_bounds.Union(lettering.List().Data()[i].bounds);
    }
    caption_ink_ = {};
    if (text_bounds.Empty()) {
      caption_album_ = index;
      return true;
    }
    const int x = static_cast<int>(std::floor((text_bounds.x - 1) * text_scale + transform.tx));
    const int y = static_cast<int>(std::floor((text_bounds.y - 1) * text_scale + transform.ty));
    const int right = std::ceil((text_bounds.Right() + 1) * text_scale + transform.tx);
    const int bottom = std::ceil((text_bounds.Bottom() + 1) * text_scale + transform.ty);
    const auto view = caption_.View();
    const auto bake_clip = Rect{static_cast<int16_t>(x), static_cast<int16_t>(y),
                                static_cast<int16_t>(right - x), static_cast<int16_t>(bottom - y)}
                               .Intersect({0, 0, view.width, view.height});
    if (caption_art_.RenderTo(rasterizer, lettering.List(), transparent) != RenderStatus::kOk ||
        !BakeOverlay(caption_, caption_art_.View(), transform, transparent, &bake_clip)) {
      return false;
    }
    caption_ink_ = InkBounds(caption_.MutableSurface(), bake_clip);
    caption_album_ = index;
    return true;
  }

  void DrawCaption(Canvas& canvas, int index) {
    const auto opacity = Byte(255 * std::max(1 - 3.5f * Flip(), 0.0f));
    if (opacity == 0) {
      return;
    }

    SurfaceView ink;
    Rect bounds;
    uint32_t version = 0;
#if MCUI_COVER_FLOW_SHELF_CACHE
    if (const auto* entry = GetShelf(index); entry != nullptr && !entry->caption_ink.Empty()) {
      ink = entry->caption.View();
      bounds = entry->caption_ink;
      version = entry->caption.Version();
    }
#endif
    if (bounds.Empty()) {
      if (!PrepareCaption(index) || caption_ink_.Empty()) {
        return;
      }
      bounds = caption_ink_;
      ink = SurfaceView::FromSurface(caption_.MutableSurface().SubSurface(bounds));
      version = caption_.Version();
    }
    const auto translation = Matrix2D::Translate(caption_origin_.x + bounds.x,
                                                 caption_origin_.y + bounds.y);
    canvas.BlitTransform(40, ink, translation, SampleMode::kNearest, version,
                         BlendMode::kSrcOver, opacity);
  }

  OwnedSurface cover_;
  OwnedSurface status_art_;
  OwnedSurface status_bar_;
  OwnedSurface card_;
  OwnedSurface caption_art_;
  OwnedSurface caption_;
  cover_flow::ClickWheel wheel_;
#if MCUI_COVER_FLOW_SHELF_CACHE
  IAllocator* cache_allocator_ = nullptr;
  std::array<ShelfEntry, kShelfCacheSlots> shelf_cache_;
  uint64_t shelf_epoch_ = 0;
  bool shelf_unavailable_ = false;
  Wing left_wing_;
  Wing right_wing_;
  WingStatus wing_status_ = WingStatus::kInvalid;
  int wing_item_ = 0;
  OwnedSurface card_screen_;
  uint32_t card_screen_version_ = 0;
#endif
#if MCUI_COVER_FLOW_SHELL_CHROME
  OwnedSurface shell_;
#endif
  std::array<CoverSlot, kSlotCount> slots_{};
  std::array<ProjectedSleeve, kSlotCount> sleeves_{};
  PointF center_;
  Rect stage_clip_;
  Rect viewport_clip_;
  Rect caption_ink_;
  Rect lcd_frame_;
  Point caption_origin_;
  Point lcd_start_;
  int lcd_steps_ = 0;
  int16_t bezel_radius_ = 0;
  int16_t lcd_inner_radius_ = 0;
  float stage_left_ = 0;
  float stage_top_ = 0;
  float scale_ = 1;
  float extra_x_ = 0;
  double position_ = 0;
  double velocity_ = 0;
  core::SpringState cruise_;
  core::SpringState flow_lean_;
  core::SpringState flip_;
  uint32_t demo_ms_ = 0;
  int selected_item_ = 0;
  int flip_item_ = 0;
  int selected_track_ = 0;
  int scroll_offset_ = 0;
  int card_album_ = -1;
  int card_track_ = -1;
  int card_scroll_ = -1;
  int caption_album_ = -1;
  FlowState state_ = FlowState::kBrowse;
  bool demo_burst_triggered_ = false;
  bool interactive_ = false;
  bool pointer_pressed_ = false;
  bool wheel_pause_braked_ = false;
  bool portrait_ = false;
  bool playing_ = false;
  bool lcd_pressed_ = false;
  bool lcd_dragged_ = false;
  bool lcd_tracks_ = false;
};

}

IExampleApp& MCUI_EXAMPLE_ENTRY_FN() {
  static CoverFlow app;
  return app;
}

}
