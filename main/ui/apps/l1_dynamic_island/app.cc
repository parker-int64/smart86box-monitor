#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>

#include "common/example_app.h"
#include "l1_dynamic_island_assets.h"

namespace mcui::examples {
namespace island {
namespace {

using core::InputEvent;
using core::InputEventType;
using core::KeyCode;
using render::AlphaMaskAsset;
using render::BitmapFont;
using render::Canvas;
using render::Color;
using render::Point;
using render::Rect;

constexpr Color kLightBackdrop = Color::FromHex(0xffffff);
constexpr Color kDarkBackdrop = Color::FromHex(0x000000);
constexpr Color kBlack = Color::FromHex(0x000000);
constexpr Color kWhite = Color::FromHex(0xffffff);
constexpr Color kDarkKeyline = Color::FromHex(0x3a3a3e);
constexpr Color kArtistInk = Color::FromHex(0x8e8e93);
constexpr Color kTimeInk = Color::FromHex(0x7c7c82);
constexpr Color kTrackRail = Color::FromHex(0x2c2c30);
constexpr Color kTrackFill = Color::FromHex(0xb8b8be);
constexpr Color kControlMuted = Color::FromHex(0x7e7e84);
constexpr Color kPressHalo = Color::FromHex(0x2c2c32);
constexpr Color kToggleLightBorder = Color::FromHex(0xd6d6da);
constexpr Color kToggleLightInk = Color::FromHex(0x8a8a8e);
constexpr Color kToggleDarkBorder = Color::FromHex(0x2e2e32);
constexpr Color kToggleDarkInk = Color::FromHex(0x76767c);

// Ground-truth logical dimensions measured from iPhone 17 Pro (402 pt wide, iOS 26.5).
constexpr float kRefWidth = 402.0f;
constexpr float kTop = 14.0f;
constexpr float kIdleWidth = 125.5f;
constexpr float kCompactWidth = 186.0f;
constexpr float kExpandedWidth = 374.0f;
constexpr float kCompactHeight = 36.7f;
constexpr float kExpandedHeight = 202.0f;
// Continuous-corner superellipse (n=2.5) tangent reach fitted to iPhone 17 Pro (RMSE 0.28 pt).
constexpr float kCompactCorner = 18.35f;
constexpr float kExpandedCorner = 57.0f;
constexpr float kCompactCover = 23.0f;
constexpr float kExpandedCover = 62.0f;
constexpr float kScrubY = 114.0f;
constexpr float kControlY = 159.0f;
constexpr float kScrubHalfWidth = 123.0f;
constexpr float kToggleSize = 44.0f;
constexpr float kToggleInsetX = 22.0f;
constexpr float kToggleInsetY = 26.0f;
constexpr uint32_t kLongPressMs = 220;
constexpr int kCoverSide = 112;
constexpr int kMaxCornerLut = 192;

enum class State { kIdle, kCompact, kExpanded };
enum class Transition { kNone, kExpand, kCollapseToCompact, kCompactToIdle, kIdleToCompact };
enum class Icon { kPrevious, kNext, kPlay, kPause, kStar, kAudioRoute, kSun, kMoon };
enum class Hit {
  kNone,
  kOutside,
  kThemeToggle,
  kIsland,
  kCover,
  kScrub,
  kFavorite,
  kPrevious,
  kPlay,
  kNext,
  kRoute,
};

enum Id : uint32_t {
  kIdBackdrop = 1,
  kIdIslandBase = 4,    // 7 ids: 3 interior fills + 4 corners
  kIdKeylineBase = 16,  // 8 ids: 4 edge strips + 4 stroke corners
  kIdCover = 32,        // 8 track variants
  kIdTitle = 48,
  kIdArtist,
  kIdWave = 52,  // 6 bars
  kIdScrub = 60,
  kIdProgress,
  kIdElapsed,
  kIdRemaining,
  kIdButtonPress,
  kIdFavorite,
  kIdPrevious,
  kIdPlay,
  kIdNext,
  kIdRoute,
  kIdThemeBg,
  kIdThemeIcon,
};

struct Tier {
  const BitmapFont& title;
  const BitmapFont& artist;
  const BitmapFont& time;
  const AlphaMaskAsset* icons[8];
};

constexpr Tier kSmall{assets::kSmallTitle,
                      assets::kSmallArtist,
                      assets::kSmallTime,
                      {&assets::kSmallPrevious, &assets::kSmallNext, &assets::kSmallPlay,
                       &assets::kSmallPause, &assets::kSmallStar, &assets::kSmallAudioRoute,
                       &assets::kSmallSun, &assets::kSmallMoon}};
constexpr Tier kLarge{assets::kLargeTitle,
                      assets::kLargeArtist,
                      assets::kLargeTime,
                      {&assets::kLargePrevious, &assets::kLargeNext, &assets::kLargePlay,
                       &assets::kLargePause, &assets::kLargeStar, &assets::kLargeAudioRoute,
                       &assets::kLargeSun, &assets::kLargeMoon}};

float Unit(float value) { return std::clamp(value, 0.0f, 1.0f); }

float Smooth(float begin, float end, float value) {
  const float t = Unit((value - begin) / (end - begin));
  return t * t * (3.0f - 2.0f * t);
}

// Apple Fluid Interfaces logarithmic rubber-band curve: d = L * (1 - 1 / (|x|*k/L + 1)).
float RubberBand(float delta, float limit, float rate) {
  if (delta == 0.0f || limit <= 0.0f) {
    return 0.0f;
  }
  const float mag = std::abs(delta);
  const float damped = limit * (1.0f - 1.0f / (mag * rate / limit + 1.0f));
  return delta < 0.0f ? -damped : damped;
}

Color Fade(Color color, float opacity) {
  color.a = static_cast<uint8_t>(std::lround(Unit(opacity) * color.a));
  return color;
}

bool Contains(Rect rect, Point point) { return rect.Contains({point.x, point.y, 1, 1}); }

// WWDC23 perceptual spring: omega = 2*pi/duration, damping = 2*(1-bounce)*omega.
struct Spring {
  float value = 0.0f;
  float velocity = 0.0f;

  void Step(float target, float dt, float duration, float bounce) {
    const float omega = 6.2831853f / duration;
    const float stiffness = omega * omega;
    const float damping = 2.0f * (1.0f - bounce) * omega;
    velocity += (stiffness * (target - value) - damping * velocity) * dt;
    value += velocity * dt;
    if (std::abs(target - value) < 0.012f && std::abs(velocity) < 0.10f) {
      value = target;
      velocity = 0.0f;
    }
  }
};

struct Sprite {
  uint16_t* pixels = nullptr;
  int16_t extent = 0;
  float corner = 0.0f;
  int track = -1;
};

class App final : public IExampleApp {
 public:
  const char* Name() const override { return "l1_dynamic_island"; }

  bool Init(const ExampleHostContext& host) override {
    Shutdown();
    *this = App{};
    if (host.allocator == nullptr || host.caps.width <= 0 || host.caps.height <= 0) {
      return false;
    }
    screen_width_ = host.caps.width;
    screen_height_ = host.caps.height;
    scale_ = screen_width_ / kRefWidth;
    if (screen_width_ > screen_height_) {
      scale_ = std::min(scale_, screen_height_ / 242.0f);
    }
    tier_ = screen_width_ >= 560 ? &kLarge : &kSmall;

    compact_side_ = std::max<int16_t>(1, Px(kCompactCover));
    expanded_side_ = std::max<int16_t>(1, Px(kExpandedCover));
    max_corner_ = static_cast<int16_t>(std::min<int>(kMaxCornerLut, std::max<int>(8, Px(kExpandedCorner) + 6)));

    const size_t c_bytes = static_cast<size_t>(compact_side_) * compact_side_ * sizeof(uint16_t);
    const size_t e_bytes = static_cast<size_t>(expanded_side_) * expanded_side_ * sizeof(uint16_t);
    const size_t corner_bytes = static_cast<size_t>(max_corner_) * max_corner_;
    request_ = {c_bytes + e_bytes + corner_bytes * 8, alignof(uint16_t),
                render::MemoryDomain::kPsramPreferred};
    allocator_ = host.allocator;
    storage_ = static_cast<uint8_t*>(allocator_->Allocate(request_));
    if (storage_ == nullptr) {
      Shutdown();
      return false;
    }
    compact_.pixels = reinterpret_cast<uint16_t*>(storage_);
    expanded_.pixels = reinterpret_cast<uint16_t*>(storage_ + c_bytes);
    uint8_t* cursor = storage_ + c_bytes + e_bytes;
    for (int i = 0; i < 4; ++i) {
      corner_fill_[i] = cursor;
      cursor += corner_bytes;
    }
    for (int i = 0; i < 4; ++i) {
      corner_stroke_[i] = cursor;
      cursor += corner_bytes;
    }
    BakeEndpoints();
    return true;
  }

  bool Resize(const ExampleHostContext& host) override {
    const State saved_state = state_;
    const bool saved_dark = dark_mode_;
    const float saved_theme_t = theme_t_;
    const int saved_track = track_;
    const bool saved_playing = playing_;
    const bool saved_favorite = favorite_;
    const bool saved_route = route_;
    const float saved_elapsed = elapsed_;
    const bool saved_manual = manual_;
    const uint32_t saved_demo_ms = demo_ms_;
    const size_t saved_demo_step = demo_step_;
    if (!Init(host)) {
      return false;
    }
    state_ = saved_state;
    dark_mode_ = saved_dark;
    theme_t_ = saved_theme_t;
    track_ = saved_track;
    playing_ = saved_playing;
    favorite_ = saved_favorite;
    route_ = saved_route;
    elapsed_ = saved_elapsed;
    manual_ = saved_manual;
    demo_ms_ = saved_demo_ms;
    demo_step_ = saved_demo_step;
    accent_ = Color::FromHex(assets::kTracks[track_].accent);
    old_accent_ = accent_;
    accent_t_ = 1.0f;
    const float target_w = state_ == State::kExpanded ? kExpandedWidth
                           : state_ == State::kCompact ? kCompactWidth
                                                       : kIdleWidth;
    const float target_h = state_ == State::kExpanded ? kExpandedHeight : kCompactHeight;
    const float target_c = state_ == State::kExpanded ? kExpandedCorner : kCompactCorner;
    width_ = Spring{target_w};
    height_ = Spring{target_h};
    top_ = Spring{kTop};
    corner_ = Spring{target_c};
    BakeEndpoints();
    return true;
  }

  void Shutdown() override {
    if (storage_ != nullptr) {
      allocator_->Deallocate(storage_, request_);
      storage_ = nullptr;
    }
    allocator_ = nullptr;
  }

  void Update(uint32_t dt_ms, uint32_t now_ms) override {
    now_ms_ = now_ms;
    if (manual_ && now_ms - last_input_ms_ >= 18000) {
      manual_ = false;
      demo_ms_ = 0;
      demo_step_ = 0;
      SetState(State::kIdle);
    }
    if (!manual_) {
      demo_ms_ += dt_ms;
      RunDemo();
    }

    // Authentic iOS: ONLY touch-and-hold on Compact expands live while finger stays down.
    if (pointer_down_ && state_ == State::kCompact && held_ == Hit::kIsland &&
        !long_press_fired_ && !dragged_far_ && (now_ms_ - down_ms_ >= kLongPressMs)) {
      long_press_fired_ = true;
      SetState(State::kExpanded);
      down_ = last_ptr_;
      drag_dx_ = 0.0f;
      drag_dy_ = 0.0f;
    }

    const float dt = std::min<uint32_t>(dt_ms, 80) / 1000.0f;
    const int substeps = std::max(1, static_cast<int>(std::ceil(dt / 0.004f)));

    float target_w = state_ == State::kIdle      ? kIdleWidth
                     : state_ == State::kCompact ? kCompactWidth
                                                 : kExpandedWidth;
    float target_h = state_ == State::kExpanded ? kExpandedHeight : kCompactHeight;
    float target_top = kTop;
    float target_c = state_ == State::kExpanded ? kExpandedCorner : kCompactCorner;

    const bool active_expanded_drag =
        pointer_down_ && state_ == State::kExpanded && dragging_island_;
    const bool compact_touch_hold =
        pointer_down_ && state_ != State::kExpanded && held_ == Hit::kIsland && !dragged_far_;

    if (active_expanded_drag) {
      if (drag_dy_ < 0.0f) {
        const float up = -drag_dy_;
        target_h -= RubberBand(up, 76.0f, 0.58f);
        target_top -= RubberBand(up, 5.0f, 0.06f);
        target_w -= RubberBand(up, 18.0f, 0.14f);
        target_c = std::lerp(kExpandedCorner, 44.0f, Unit(up / 140.0f));
      } else if (drag_dy_ > 0.0f) {
        target_h += RubberBand(drag_dy_, 18.0f, 0.16f);
      }
    } else if (compact_touch_hold) {
      const float hold_ramp = Unit((now_ms_ - down_ms_) / static_cast<float>(kLongPressMs));
      const float swell_w = 9.5f + 3.5f * hold_ramp;
      const float swell_h = 2.4f + 2.0f * hold_ramp;
      target_w += swell_w;
      target_h += swell_h;
      target_top -= swell_h * 0.5f;
      target_c = target_h * 0.5f;
    }

    for (int i = 0; i < substeps; ++i) {
      const float step = dt / substeps;
      if (active_expanded_drag) {
        width_.Step(target_w, step, 0.075f, 0.0f);
        height_.Step(target_h, step, 0.075f, 0.0f);
        top_.Step(target_top, step, 0.075f, 0.0f);
        corner_.Step(target_c, step, 0.075f, 0.0f);
      } else if (compact_touch_hold) {
        width_.Step(target_w, step, 0.14f, 0.0f);
        height_.Step(target_h, step, 0.14f, 0.0f);
        top_.Step(target_top, step, 0.14f, 0.0f);
        corner_.Step(target_c, step, 0.14f, 0.0f);
      } else {
        switch (transition_) {
          case Transition::kExpand:
            // Organic liquid expand: smooth acceleration from rest, width subtly leads height,
            // lush elastic overshoot without abrupt frame-1 velocity kick.
            width_.Step(target_w, step, 0.44f, 0.22f);
            height_.Step(target_h, step, 0.48f, 0.26f);
            top_.Step(target_top, step, 0.42f, 0.18f);
            corner_.Step(target_c, step, 0.46f, 0.20f);
            break;
          case Transition::kCollapseToCompact:
            width_.Step(target_w, step, 0.56f, 0.50f);
            height_.Step(target_h, step, 0.42f, 0.12f);
            top_.Step(target_top, step, 0.44f, 0.20f);
            corner_.Step(target_c, step, 0.40f, 0.16f);
            if (!pinch_passed_ && width_.value < 156.0f && width_.velocity > 0.0f) {
              pinch_passed_ = true;
              height_.velocity += 38.0f;
            }
            break;
          case Transition::kCompactToIdle:
          case Transition::kIdleToCompact:
            width_.Step(target_w, step, 0.34f, 0.26f);
            height_.Step(target_h, step, 0.32f, 0.18f);
            top_.Step(target_top, step, 0.32f, 0.16f);
            corner_.Step(target_c, step, 0.32f, 0.18f);
            break;
          case Transition::kNone:
            width_.Step(target_w, step, 0.36f, 0.22f);
            height_.Step(target_h, step, 0.36f, 0.22f);
            top_.Step(target_top, step, 0.34f, 0.18f);
            corner_.Step(target_c, step, 0.36f, 0.20f);
            break;
        }
      }
      cover_pop_.Step(1.0f, step, 0.34f, 0.24f);
      cover_shift_x_.Step(0.0f, step, 0.32f, 0.24f);
      press_.Step(IsControl(held_) && inside_ ? 1.0f : 0.0f, step, 0.20f, 0.16f);
    }

    if (!active_expanded_drag && !compact_touch_hold && transition_ != Transition::kNone &&
        std::abs(width_.value - target_w) < 0.05f && std::abs(width_.velocity) < 0.2f &&
        std::abs(height_.value - target_h) < 0.05f && std::abs(height_.velocity) < 0.2f &&
        std::abs(top_.value - target_top) < 0.05f) {
      transition_ = Transition::kNone;
      pinch_passed_ = false;
    }

    theme_t_ = std::lerp(theme_t_, dark_mode_ ? 1.0f : 0.0f, Unit(dt * 16.0f));
    if (std::abs(theme_t_ - (dark_mode_ ? 1.0f : 0.0f)) < 0.004f) {
      theme_t_ = dark_mode_ ? 1.0f : 0.0f;
    }

    scrub_height_ =
        std::lerp(scrub_height_, held_ == Hit::kScrub ? 10.5f : 7.0f, Unit(dt * 24.0f));
    scrub_bright_ =
        std::lerp(scrub_bright_, held_ == Hit::kScrub ? 1.0f : 0.0f, Unit(dt * 20.0f));

    accent_t_ = Unit(accent_t_ + dt / 0.24f);
    accent_ = Color::Lerp(old_accent_, Color::FromHex(Track().accent), accent_t_);

    if (playing_ && held_ != Hit::kScrub) {
      elapsed_ += dt;
      if (elapsed_ >= Track().seconds) {
        Skip(1);
      }
    }
    if (playing_) {
      phase_ += dt;
      if (phase_ > 3600.0f) {
        phase_ -= 3600.0f;
      }
    }

    // Per-track musical BPM (matching the 8 tracks) driving a 6-band rhythmic audio envelope:
    // kick (bars 0-1), vocal/snare groove (bars 2-3), syncopated hi-hat/air (bars 4-5), with
    // fast attack + smooth gravity decay and wide dynamic contrast down to near-dots.
    constexpr std::array<float, 8> kBpm{116.0f, 84.0f, 117.0f, 128.0f, 171.0f, 138.0f, 123.0f, 136.0f};
    const float bpm = kBpm[static_cast<size_t>(track_) % kBpm.size()];
    const float beat = phase_ * (bpm / 60.0f);
    const float beat_frac = beat - std::floor(beat);
    const float half_beat = beat * 2.0f - std::floor(beat * 2.0f);
    const float bar_pos = std::fmod(beat, 4.0f);
    const float phrase = 0.62f + 0.38f * std::sin(beat * 0.3927f);  // 4-bar swell

    // Sharp exponential percussive transients (kick on every beat, snare on beats 2 & 4, hi-hat on 8ths).
    const float kick = std::exp(-beat_frac * 6.5f);
    const float snare_pos = bar_pos >= 1.0f && bar_pos < 2.0f   ? (bar_pos - 1.0f)
                            : bar_pos >= 3.0f && bar_pos < 4.0f ? (bar_pos - 3.0f)
                                                                : 1.0f;
    const float snare = snare_pos < 0.99f ? std::exp(-snare_pos * 7.5f) : 0.0f;
    const float hat = std::exp(-half_beat * 10.0f) *
                      (0.45f + 0.55f * std::max(0.0f, std::sin(beat * 3.14159f + 0.7f)));
    const float vocal = 0.5f + 0.5f * std::sin(beat * 1.5708f + 0.4f) *
                                   std::cos(beat * 2.3562f + track_ * 0.9f);
    const float sub_groove = 0.5f + 0.5f * std::sin(beat * 3.14159f - 0.5f);

    const std::array<float, 6> bands{
        Unit(kick * 0.88f + sub_groove * 0.16f - 0.06f),
        Unit((kick * 0.68f + vocal * 0.42f) * phrase),
        Unit((snare * 0.72f + vocal * 0.52f + kick * 0.25f) * (0.75f + 0.25f * phrase)),
        Unit((snare * 0.60f + vocal * 0.62f + hat * 0.25f) * phrase),
        Unit((hat * 0.72f + snare * 0.35f + vocal * 0.22f) * (0.70f + 0.30f * phrase)),
        Unit(hat * 0.82f * (0.45f + 0.55f * sub_groove)),
    };

    for (size_t i = 0; i < wave_.size(); ++i) {
      const float target = playing_ ? bands[i] : 0.0f;
      // Audio-meter ballistics: snappy upward punch on transients, smooth downward decay.
      const float rate = target > wave_[i] ? 36.0f : 9.5f;
      wave_[i] = std::lerp(wave_[i], target, Unit(dt * rate));
    }
  }

  void Render(Canvas& canvas) override {
    const Rect body = Body();
    const int16_t corner = std::clamp<int16_t>(
        Px(corner_.value), 1, std::min<int16_t>(max_corner_, std::min(body.width, body.height) / 2));
    const float raw_expand = (height_.value - kCompactHeight) / (kExpandedHeight - kCompactHeight);
    const float raw_width = (width_.value - kCompactWidth) / (kExpandedWidth - kCompactWidth);
    // Preserve natural spring curve (no extra cubic S-curve wall) for matched-geometry motion.
    const float expand = Unit(raw_expand);

    float music = Smooth(kIdleWidth + 8.0f, kCompactWidth - 10.0f, width_.value);
    if (transition_ == Transition::kCollapseToCompact) {
      music = pinch_passed_ ? Smooth(148.0f, 182.0f, width_.value)
                            : Smooth(154.0f, 186.0f, width_.value);
      music = std::max(music, Smooth(0.18f, 0.42f, raw_expand));
    }

    canvas.Clear(kIdBackdrop, Color::Lerp(kLightBackdrop, kDarkBackdrop, theme_t_));

    // Unified continuous corners across Idle, Compact, and Expanded (zero primitive-switch pop).
    // Calibrated to iPhone 17 Pro: n_eff=2.05 (shape_q=2, RMSE 0.20pt) on small pills ramping
    // smoothly to n=2.50 (shape_q=20, RMSE 0.28pt) on the expanded card.
    const int16_t border = theme_t_ > 0.02f ? std::max<int16_t>(1, Px(1.25f)) : 0;
    const Color keyline = Fade(kDarkKeyline, theme_t_);
    const int16_t shape_q =
        static_cast<int16_t>(std::lround(std::lerp(2.0f, 20.0f, Smooth(0.0f, 0.55f, raw_expand))));
    BakeCorners(corner, border, shape_q);
    if (theme_t_ < 0.99f) {
      DrawSquircleFill(canvas, kIdIslandBase, body, corner, kBlack);
    }
    if (border > 0) {
      DrawSquircleStroke(canvas, kIdKeylineBase, body, corner, border, keyline);
    }

    if (canvas.PushClip(body)) {
      if (music > 0.02f) {
        DrawCover(canvas, expand, music);
        DrawWave(canvas, expand, music);
      }

      const bool opening = transition_ == Transition::kExpand ||
                           (state_ == State::kExpanded &&
                            transition_ != Transition::kCollapseToCompact);
      const float fit = std::min(raw_width, raw_expand);
      // Wide overlapping fade-ins during expand while inner rows scale & fan out with the card.
      float header_alpha =
          opening ? Smooth(0.20f, 0.76f, fit) : Smooth(0.70f, 0.96f, raw_expand);
      float scrub_alpha =
          opening ? Smooth(0.32f, 0.86f, fit) : Smooth(0.78f, 0.98f, raw_expand);
      float ctrl_alpha =
          opening ? Smooth(0.42f, 0.92f, fit) : Smooth(0.84f, 0.98f, raw_expand);

      if (pointer_down_ && dragging_island_ && state_ == State::kExpanded && drag_dy_ < 0.0f) {
        const float dim = 1.0f - 0.72f * Unit((kExpandedHeight - height_.value) / 54.0f);
        header_alpha *= dim;
        scrub_alpha *= dim;
        ctrl_alpha *= dim;
      }

      if (header_alpha > 0.01f) {
        DrawDetails(canvas, header_alpha, scrub_alpha, ctrl_alpha);
      }
      canvas.PopClip();
    }

    DrawThemeToggle(canvas);
  }

  void OnInput(const InputEvent& event) override {
    manual_ = true;
    last_input_ms_ = now_ms_;
    switch (event.type) {
      case InputEventType::kPointerDown:
        HandlePointerDown(event.pos);
        break;
      case InputEventType::kPointerMove:
        HandlePointerMove(event.pos);
        break;
      case InputEventType::kPointerUp:
        HandlePointerUp(event.pos);
        break;
      case InputEventType::kKeyDown:
        HandleKey(event.key);
        break;
      default:
        break;
    }
  }

  bool NeedsRedraw() const override {
    const float target_w = state_ == State::kIdle      ? kIdleWidth
                           : state_ == State::kCompact ? kCompactWidth
                                                       : kExpandedWidth;
    const float target_h = state_ == State::kExpanded ? kExpandedHeight : kCompactHeight;
    const float theme_target = dark_mode_ ? 1.0f : 0.0f;
    const bool springs_moving =
        std::abs(width_.value - target_w) > 0.02f || width_.velocity != 0.0f ||
        std::abs(height_.value - target_h) > 0.02f || height_.velocity != 0.0f ||
        std::abs(top_.value - kTop) > 0.02f || top_.velocity != 0.0f || cover_pop_.value != 1.0f ||
        cover_pop_.velocity != 0.0f || cover_shift_x_.value != 0.0f ||
        cover_shift_x_.velocity != 0.0f || press_.value != 0.0f || press_.velocity != 0.0f ||
        theme_t_ != theme_target;
    const bool wave_active =
        playing_ || std::any_of(wave_.begin(), wave_.end(), [](float v) { return v > 0.005f; });
    return !manual_ || pointer_down_ || springs_moving || accent_t_ < 1.0f ||
           (state_ != State::kIdle && wave_active);
  }

 private:
  int16_t Px(float pt) const { return static_cast<int16_t>(std::lround(pt * scale_)); }

  int16_t X(float pt) const {
    return static_cast<int16_t>(std::lround(screen_width_ / 2.0f + pt * scale_));
  }

  int16_t Y(float pt) const { return static_cast<int16_t>(std::lround(pt * scale_)); }

  Rect Box(float x, float y, float w, float h) const {
    const int16_t left = X(x);
    const int16_t top = Y(y);
    return {left, top, static_cast<int16_t>(X(x + w) - left), static_cast<int16_t>(Y(y + h) - top)};
  }

  Rect Body() const { return Box(-width_.value * 0.5f, top_.value, width_.value, height_.value); }

  Rect ThemeToggleRect() const {
    const int16_t size = Px(kToggleSize);
    const int16_t x = static_cast<int16_t>(screen_width_ - Px(kToggleInsetX) - size);
    const int16_t y = static_cast<int16_t>(screen_height_ - Px(kToggleInsetY) - size);
    return {x, y, size, size};
  }

  // Fast 1:1 continuous-corner bake with 1D LUTs (blends u^2 -> u^2.5 via shape_q/20).
  void BakeCorners(int16_t c, int16_t border, int16_t shape_q) {
    if (c == baked_corner_ && border == baked_border_ && shape_q == baked_shape_) {
      return;
    }
    baked_corner_ = c;
    baked_border_ = border;
    baked_shape_ = shape_q;
    ++corner_ver_;

    const float blend = static_cast<float>(shape_q) / 20.0f;
    std::array<float, kMaxCornerLut> u_f{};
    std::array<float, kMaxCornerLut> u_df2{};
    const float inv_c = 1.0f / static_cast<float>(c);
    for (int i = 0; i < c; ++i) {
      const float u = std::max(0.0f, 1.0f - (i + 0.5f) * inv_c);
      const float su = std::sqrt(u);
      const float u2 = u * u;
      u_f[i] = std::lerp(u2, u2 * su, blend);
      const float df = std::lerp(2.0f * u, 2.5f * u * su, blend);
      u_df2[i] = df * df;
    }

    const float bf = static_cast<float>(border);
    for (int y = 0; y < c; ++y) {
      const float vf = u_f[y];
      const float vdf2 = u_df2[y];
      const int ry = c - 1 - y;
      const int row = y * c;
      const int rrow = ry * c;
      for (int x = 0; x < c; ++x) {
        const float val = u_f[x] + vf;
        uint8_t fa = 0;
        uint8_t sa = 0;
        if (val <= 0.72f) {
          fa = 255;
        } else if (val < 1.32f) {
          const float grad = std::sqrt(std::max(1e-6f, u_df2[x] + vdf2));
          const float dist = (1.0f - val) / grad * static_cast<float>(c);
          const float f = Unit(dist + 0.5f);
          fa = static_cast<uint8_t>(std::lround(f * 255.0f));
          if (border > 0) {
            const float s = f * Unit(bf - dist + 0.5f);
            sa = static_cast<uint8_t>(std::lround(s * 255.0f));
          }
        }
        const int rx = c - 1 - x;
        corner_fill_[0][row + x] = fa;
        corner_fill_[1][row + rx] = fa;
        corner_fill_[2][rrow + x] = fa;
        corner_fill_[3][rrow + rx] = fa;
        if (border > 0) {
          corner_stroke_[0][row + x] = sa;
          corner_stroke_[1][row + rx] = sa;
          corner_stroke_[2][rrow + x] = sa;
          corner_stroke_[3][rrow + rx] = sa;
        }
      }
    }
  }

  void DrawCornerQuads(Canvas& canvas, uint32_t id_base, Rect rect, int16_t c,
                       uint8_t* const masks[4], Color color) const {
    const int16_t xs[4] = {rect.x, static_cast<int16_t>(rect.x + rect.width - c), rect.x,
                           static_cast<int16_t>(rect.x + rect.width - c)};
    const int16_t ys[4] = {rect.y, rect.y, static_cast<int16_t>(rect.y + rect.height - c),
                           static_cast<int16_t>(rect.y + rect.height - c)};
    for (int i = 0; i < 4; ++i) {
      const render::SurfaceView view{masks[i], c, c, c, render::PixelFormat::kAlpha8};
      // Integer translation hits DrawTranslatedSurface fast 1:1 path with content_version diffing.
      canvas.AlphaMaskTransform(
          id_base + static_cast<uint32_t>(i), view,
          render::Matrix2D::Translate(static_cast<float>(xs[i]), static_cast<float>(ys[i])), color,
          render::SampleMode::kNearest, corner_ver_);
    }
  }

  void DrawSquircleFill(Canvas& canvas, uint32_t id_base, Rect rect, int16_t c, Color fill) const {
    const int16_t mid_w = static_cast<int16_t>(rect.width - c * 2);
    const int16_t mid_h = static_cast<int16_t>(rect.height - c * 2);
    if (mid_w > 0) {
      canvas.FillRect(id_base + 0, {static_cast<int16_t>(rect.x + c), rect.y, mid_w, rect.height},
                      fill);
    }
    if (mid_h > 0) {
      canvas.FillRect(id_base + 1, {rect.x, static_cast<int16_t>(rect.y + c), c, mid_h}, fill);
      canvas.FillRect(id_base + 2,
                      {static_cast<int16_t>(rect.x + rect.width - c),
                       static_cast<int16_t>(rect.y + c), c, mid_h},
                      fill);
    }
    DrawCornerQuads(canvas, id_base + 3, rect, c, corner_fill_, fill);
  }

  void DrawSquircleStroke(Canvas& canvas, uint32_t id_base, Rect rect, int16_t c, int16_t border,
                          Color stroke) const {
    const int16_t mid_w = static_cast<int16_t>(rect.width - c * 2);
    const int16_t mid_h = static_cast<int16_t>(rect.height - c * 2);
    if (mid_w > 0) {
      canvas.FillRect(id_base + 0, {static_cast<int16_t>(rect.x + c), rect.y, mid_w, border},
                      stroke);
      canvas.FillRect(id_base + 1,
                      {static_cast<int16_t>(rect.x + c),
                       static_cast<int16_t>(rect.y + rect.height - border), mid_w, border},
                      stroke);
    }
    if (mid_h > 0) {
      canvas.FillRect(id_base + 2, {rect.x, static_cast<int16_t>(rect.y + c), border, mid_h},
                      stroke);
      canvas.FillRect(id_base + 3,
                      {static_cast<int16_t>(rect.x + rect.width - border),
                       static_cast<int16_t>(rect.y + c), border, mid_h},
                      stroke);
    }
    DrawCornerQuads(canvas, id_base + 4, rect, c, corner_stroke_, stroke);
  }

  const assets::Track& Track() const { return assets::kTracks[track_]; }

  void SetState(State next) {
    if (next == state_) {
      return;
    }
    const State prev = state_;
    pinch_passed_ = false;
    if (next == State::kExpanded) {
      transition_ = Transition::kExpand;
    } else if (prev == State::kExpanded && next == State::kCompact) {
      transition_ = Transition::kCollapseToCompact;
      width_.velocity = std::min(width_.velocity, -260.0f) - 240.0f;
      top_.velocity = std::min(top_.velocity, -12.0f) - 26.0f;
    } else if (next == State::kIdle) {
      transition_ = Transition::kCompactToIdle;
    } else {
      transition_ = Transition::kIdleToCompact;
    }
    if (prev == State::kIdle && next != State::kIdle) {
      playing_ = true;
    }
    state_ = next;
  }

  void MicroBreath(float w_kick = 36.0f, float h_kick = 20.0f) {
    width_.velocity += w_kick;
    height_.velocity += state_ == State::kExpanded ? h_kick : h_kick * 0.45f;
    corner_.velocity += 6.0f;
  }

  void TogglePlay() {
    if (state_ == State::kIdle) {
      SetState(State::kCompact);
      return;
    }
    playing_ = !playing_;
    MicroBreath(28.0f, 16.0f);
  }

  void SelectTrack(int index, int direction) {
    old_accent_ = accent_;
    track_ = index;
    accent_t_ = 0.0f;
    elapsed_ = 0.0f;
    cover_pop_ = {0.88f, 0.0f};
    cover_shift_x_ = {direction >= 0 ? 7.5f : -7.5f, 0.0f};
    BakeEndpoints();
    MicroBreath(direction >= 0 ? 34.0f : -28.0f, 18.0f);
  }

  void Skip(int delta) {
    const int count = static_cast<int>(std::size(assets::kTracks));
    SelectTrack((track_ + delta + count) % count, delta);
    if (state_ == State::kIdle) {
      SetState(State::kCompact);
    }
    playing_ = true;
  }

  void RunDemo() {
    constexpr std::array<uint32_t, 11> times{700,  2200, 4600,  5800,  7100, 8200,
                                             9200, 10400, 12200, 13400, 14400};
    while (demo_step_ < times.size() && demo_ms_ >= times[demo_step_]) {
      switch (demo_step_++) {
        case 0:
          SetState(State::kCompact);
          break;
        case 1:
          SetState(State::kExpanded);
          break;
        case 2:
          favorite_ = true;
          MicroBreath(26.0f, 16.0f);
          break;
        case 3:
          Skip(1);
          break;
        case 4:
          route_ = true;
          MicroBreath(24.0f, 14.0f);
          break;
        case 5:
          TogglePlay();
          break;
        case 6:
          TogglePlay();
          break;
        case 7:
          route_ = false;
          favorite_ = false;
          SetState(State::kCompact);
          break;
        case 8:
          SetState(State::kIdle);
          break;
        case 9:
          Skip(1);
          break;
        case 10:
          demo_ms_ -= times.back();
          demo_step_ = 0;
          break;
      }
    }
  }

  static void Text(Canvas& canvas, uint32_t id, Point origin, const char* text,
                   const BitmapFont& font, Color ink, int max_width) {
    // Keep within Canvas::Text's 24-byte inline limit so ellipsis works even without FrameArena.
    std::array<char, 25> line{};
    size_t length = std::min(std::strlen(text), line.size() - 1);
    std::memcpy(line.data(), text, length);
    if (text[length] != '\0' || font.MeasureText(line.data(), length).width > max_width) {
      length = std::min(length, line.size() - 4);
      while (true) {
        std::memcpy(line.data() + length, "...", 4);
        if (font.MeasureText(line.data(), length + 3).width <= max_width) {
          break;
        }
        if (length == 0) {
          return;
        }
        --length;
      }
    }
    canvas.Text(id, origin, line.data(), font, ink);
  }

  void DrawIcon(Canvas& canvas, uint32_t id, Icon icon, Point center, Color ink) const {
    const AlphaMaskAsset& mask = *tier_->icons[static_cast<int>(icon)];
    const Point origin{static_cast<int16_t>(center.x - mask.width / 2),
                       static_cast<int16_t>(center.y - mask.height / 2)};
    canvas.AlphaMask(id, origin, mask, ink);
  }

  // Understated hairline outline button so it never competes visually with the Dynamic Island.
  void DrawThemeToggle(Canvas& canvas) const {
    const Rect rect = ThemeToggleRect();
    const Color fill = Color::Lerp(kLightBackdrop, kDarkBackdrop, theme_t_);
    const Color border = Color::Lerp(kToggleLightBorder, kToggleDarkBorder, theme_t_);
    const Color ink = Color::Lerp(kToggleLightInk, kToggleDarkInk, theme_t_);
    canvas.RoundRect(kIdThemeBg, rect, static_cast<int16_t>(rect.height / 2), fill,
                     std::max<int16_t>(1, Px(1.25f)), border);
    const Point center{static_cast<int16_t>(rect.x + rect.width / 2),
                       static_cast<int16_t>(rect.y + rect.height / 2)};
    DrawIcon(canvas, kIdThemeIcon, dark_mode_ ? Icon::kSun : Icon::kMoon, center, ink);
  }

  // Fast powf-free superellipse (n=2.5) cover bake; runs only on Init and track changes.
  void BakeCover(Sprite& sprite, int16_t extent, float corner) const {
    if (sprite.extent == extent && sprite.corner == corner && sprite.track == track_) {
      return;
    }
    sprite.extent = extent;
    sprite.corner = corner;
    sprite.track = track_;
    const float half = extent * 0.5f;
    const float c = std::clamp(corner, 1.0f, half);
    const float inv_c = 1.0f / c;
    for (int y = 0; y < extent; ++y) {
      const int sy = y * kCoverSide / extent;
      const float dy = std::max(0.0f, std::abs(y + 0.5f - half) - (half - c));
      const float v = dy * inv_c;
      const float v2 = v * v;
      const float vp = v2 * std::sqrt(v);
      const float v3 = v2 * v;
      for (int x = 0; x < extent; ++x) {
        const int sx = x * kCoverSide / extent;
        const uint16_t pixel = Track().cover[sy * kCoverSide + sx];
        const float dx = std::max(0.0f, std::abs(x + 0.5f - half) - (half - c));
        if (dx == 0.0f || dy == 0.0f) {
          sprite.pixels[y * extent + x] = pixel;
          continue;
        }
        const float u = dx * inv_c;
        const float u2 = u * u;
        const float val = u2 * std::sqrt(u) + vp;
        if (val <= 0.72f) {
          sprite.pixels[y * extent + x] = pixel;
          continue;
        }
        if (val >= 1.32f) {
          sprite.pixels[y * extent + x] = 0;
          continue;
        }
        const float grad = 2.5f * std::sqrt(std::max(1e-6f, u2 * u + v3));
        const float dist = (1.0f - val) / grad * c;
        const float coverage = Unit(dist + 0.5f);
        const auto red = static_cast<uint16_t>(std::lround((pixel >> 11) * coverage));
        const auto green = static_cast<uint16_t>(std::lround(((pixel >> 5) & 63) * coverage));
        const auto blue = static_cast<uint16_t>(std::lround((pixel & 31) * coverage));
        sprite.pixels[y * extent + x] = static_cast<uint16_t>((red << 11) | (green << 5) | blue);
      }
    }
  }

  void BakeEndpoints() {
    BakeCover(compact_, compact_side_, 8.2f * scale_);
    BakeCover(expanded_, expanded_side_, 18.2f * scale_);
  }

  // Zero-bake morph cover: 1:1 Blit at rest, dual-core fixed-point BlitTransform while morphing.
  void DrawCover(Canvas& canvas, float expand, float music) const {
    const float size = std::lerp(kCompactCover, kExpandedCover, expand);
    const float inset_x = std::lerp(7.0f, 22.0f, expand);
    const float inset_y = std::lerp((kCompactHeight - kCompactCover) * 0.5f, 22.0f, expand);
    const float left = -width_.value * 0.5f + inset_x + cover_shift_x_.value;
    const float top = top_.value + inset_y;
    const float pop = Unit(cover_pop_.value) * music;
    const float dst_px = size * pop * scale_;
    if (dst_px < 1.0f) {
      return;
    }
    const float dst_x = screen_width_ * 0.5f + (left + size * (1.0f - pop) * 0.5f) * scale_;
    const float dst_y = (top + size * (1.0f - pop) * 0.5f) * scale_;
    const Point origin{static_cast<int16_t>(std::lround(dst_x)),
                       static_cast<int16_t>(std::lround(dst_y))};
    if (expand <= 0.001f && pop >= 0.999f) {
      canvas.Blit(kIdCover + track_, origin, compact_.pixels, compact_side_, compact_side_,
                  compact_side_);
      return;
    }
    if (expand >= 0.999f && pop >= 0.999f) {
      canvas.Blit(kIdCover + track_, origin, expanded_.pixels, expanded_side_, expanded_side_,
                  expanded_side_);
      return;
    }
    const render::SurfaceView view{expanded_.pixels, expanded_side_, expanded_side_,
                                   static_cast<int16_t>(expanded_side_ * 2),
                                   render::PixelFormat::kRgb565};
    const float s = dst_px / static_cast<float>(expanded_side_);
    const render::Matrix2D transform{.a = s, .d = s, .tx = dst_x, .ty = dst_y};
    // BlendMode::kSrc + EdgeMode::kClamp hits DrawAxisAlignedRgb565Surface fixed-point fast path.
    canvas.BlitTransform(kIdCover + track_, view, transform, render::SampleMode::kBilinear,
                         static_cast<uint32_t>(track_), render::BlendMode::kSrc, 255, false, {},
                         render::EdgeMode::kClamp);
  }

  void DrawWave(Canvas& canvas, float expand, float music) const {
    const float bar_w = std::lerp(2.3f, 2.7f, expand);
    const float spacing = bar_w + std::lerp(2.0f, 2.4f, expand);
    const float right = width_.value * 0.5f - std::lerp(11.0f, 24.0f, expand);
    const float cy = top_.value + std::lerp(kCompactHeight * 0.5f, 53.0f, expand);
    const float min_h = bar_w;
    const float max_h = std::lerp(15.5f, 22.0f, expand);
    const Color bar_color = Fade(accent_, music);
    for (size_t i = 0; i < wave_.size(); ++i) {
      const float h = std::lerp(min_h, max_h, wave_[i]) * music;
      const float x = right - bar_w - spacing * (wave_.size() - 1 - i);
      canvas.RoundRect(kIdWave + i, Box(x, cy - h * 0.5f, bar_w, h), Px(bar_w * 0.5f), bar_color);
    }
  }

  void DrawDetails(Canvas& canvas, float header_alpha, float scrub_alpha, float ctrl_alpha) const {
    // Scale inner rows proportionally with the live capsule dimensions so content rides the
    // spring expansion & overshoot as one cohesive liquid body without popping in late.
    const float h_ratio = height_.value / kExpandedHeight;
    const float w_ratio = width_.value / kExpandedWidth;
    const float h_delta = height_.value - kExpandedHeight;
    const float half_w = width_.value * 0.5f;

    const Color header_white = Fade(kWhite, header_alpha);
    const Color artist_ink = Fade(kArtistInk, header_alpha);
    const float text_x = -half_w + std::lerp(72.0f, 102.0f, Unit(w_ratio));
    const float header_cy = top_.value + 53.0f * std::clamp(h_ratio, 0.55f, 1.04f);
    const int max_text_w = Px(std::max(80.0f, 204.0f * std::min(1.0f, w_ratio)));
    Text(canvas, kIdTitle,
         {X(text_x), static_cast<int16_t>(Y(header_cy - 10.5f) - tier_->title.line_height / 2)},
         Track().title, tier_->title, header_white, max_text_w);
    Text(canvas, kIdArtist,
         {X(text_x), static_cast<int16_t>(Y(header_cy + 11.5f) - tier_->artist.line_height / 2)},
         Track().artist, tier_->artist, artist_ink, max_text_w);

    if (scrub_alpha > 0.01f) {
      const float scrub_y =
          h_delta >= 0.0f ? kScrubY + h_delta * 0.34f : kScrubY * std::clamp(h_ratio, 0.45f, 1.0f);
      const float scrub_cy = top_.value + scrub_y;
      const Color time_ink = Fade(kTimeInk, scrub_alpha);
      const int elapsed = static_cast<int>(elapsed_);
      const int remaining = std::max(0, Track().seconds - elapsed);
      std::array<char, 20> buf{};
      const int16_t time_y = static_cast<int16_t>(Y(scrub_cy) - tier_->time.line_height / 2);
      const float time_edge = half_w - 24.0f;
      std::snprintf(buf.data(), buf.size(), "%d:%02d", elapsed / 60, elapsed % 60);
      canvas.Text(kIdElapsed, {X(-time_edge), time_y}, buf.data(), tier_->time, time_ink);
      std::snprintf(buf.data(), buf.size(), "-%d:%02d", remaining / 60, remaining % 60);
      const int rem_w = tier_->time.MeasureText(buf.data(), std::strlen(buf.data())).width;
      canvas.Text(kIdRemaining, {static_cast<int16_t>(X(time_edge) - rem_w), time_y}, buf.data(),
                  tier_->time, time_ink);

      const float rail_half = std::max(36.0f, half_w - 64.0f);
      const Rect rail =
          Box(-rail_half, scrub_cy - scrub_height_ * 0.5f, rail_half * 2.0f, scrub_height_);
      const float frac = Unit(elapsed_ / Track().seconds);
      canvas.RoundRect(kIdScrub, rail, Px(scrub_height_ * 0.5f), Fade(kTrackRail, scrub_alpha));
      if (frac > 0.0005f) {
        const auto raw_fill = static_cast<int16_t>(std::lround(rail.width * frac));
        const int16_t fill = std::max<int16_t>(rail.height, raw_fill);
        const Color fill_color = Color::Lerp(kTrackFill, kWhite, scrub_bright_);
        canvas.RoundRect(kIdProgress, {rail.x, rail.y, fill, rail.height},
                         Px(scrub_height_ * 0.5f), Fade(fill_color, scrub_alpha));
      }
    }

    if (ctrl_alpha > 0.01f) {
      const float ctrl_y = h_delta >= 0.0f ? kControlY + h_delta * 0.65f
                                           : kControlY * std::clamp(h_ratio, 0.50f, 1.0f);
      const float ctrl_cy = top_.value + ctrl_y;
      const float fan = std::clamp(w_ratio, 0.68f, 1.04f);
      const Color ctrl_white = Fade(kWhite, ctrl_alpha);
      const Color star_color = Fade(favorite_ ? kWhite : kControlMuted, ctrl_alpha);
      const Color route_color = Fade(route_ ? accent_ : kControlMuted, ctrl_alpha);
      DrawControl(canvas, Hit::kFavorite, kIdFavorite, Icon::kStar, -141.0f * fan, ctrl_cy,
                  star_color);
      DrawControl(canvas, Hit::kPrevious, kIdPrevious, Icon::kPrevious, -71.0f * fan, ctrl_cy,
                  ctrl_white);
      DrawControl(canvas, Hit::kPlay, kIdPlay, playing_ ? Icon::kPause : Icon::kPlay, 0.0f, ctrl_cy,
                  ctrl_white);
      DrawControl(canvas, Hit::kNext, kIdNext, Icon::kNext, 71.0f * fan, ctrl_cy, ctrl_white);
      DrawControl(canvas, Hit::kRoute, kIdRoute, Icon::kAudioRoute, 141.0f * fan, ctrl_cy,
                  route_color);
    }
  }

  void DrawControl(Canvas& canvas, Hit hit, uint32_t id, Icon icon, float x, float cy,
                   Color color) const {
    const float press = pressed_control_ == hit ? Unit(press_.value) : 0.0f;
    if (press > 0.01f) {
      const float diameter = 44.0f - 5.0f * press;
      canvas.RoundRect(kIdButtonPress,
                       Box(x - diameter * 0.5f, cy - diameter * 0.5f, diameter, diameter),
                       Px(diameter * 0.5f), Fade(kPressHalo, press * color.a / 255.0f));
    }
    const Point center{X(x), Y(cy)};
    if (press <= 0.01f) {
      DrawIcon(canvas, id, icon, center, color);
      return;
    }
    const AlphaMaskAsset& mask = *tier_->icons[static_cast<int>(icon)];
    const render::SurfaceView surface{mask.data, mask.width, mask.height, mask.stride_bytes,
                                      render::PixelFormat::kAlpha8};
    const float scale = 1.0f - 0.14f * press;
    const render::Matrix2D transform{.a = scale,
                                     .d = scale,
                                     .tx = center.x - mask.width * scale * 0.5f,
                                     .ty = center.y - mask.height * scale * 0.5f};
    canvas.AlphaMaskTransform(id, surface, transform, color);
  }

  static bool IsControl(Hit hit) { return hit >= Hit::kFavorite && hit <= Hit::kRoute; }

  Hit HitAt(Point point) const {
    const Rect toggle = ThemeToggleRect();
    const int16_t t_slop = Px(8.0f);
    if (Contains({static_cast<int16_t>(toggle.x - t_slop), static_cast<int16_t>(toggle.y - t_slop),
                  static_cast<int16_t>(toggle.width + t_slop * 2),
                  static_cast<int16_t>(toggle.height + t_slop * 2)},
                 point)) {
      return Hit::kThemeToggle;
    }
    const Rect body = Body();
    const int16_t slop = state_ == State::kExpanded ? 0 : Px(12.0f);
    const Rect touch_body{static_cast<int16_t>(body.x - slop), static_cast<int16_t>(body.y - slop),
                          static_cast<int16_t>(body.width + slop * 2),
                          static_cast<int16_t>(body.height + slop * 2)};
    if (!Contains(touch_body, point)) {
      return Hit::kOutside;
    }
    if (state_ != State::kExpanded) {
      return Hit::kIsland;
    }
    if (Contains(Box(-kScrubHalfWidth - 8.0f, top_.value + kScrubY - 14.0f,
                     (kScrubHalfWidth + 8.0f) * 2.0f, 28.0f),
                 point)) {
      return Hit::kScrub;
    }
    if (Contains(Box(-kExpandedWidth * 0.5f + 18.0f, top_.value + 18.0f, kExpandedCover + 8.0f,
                     kExpandedCover + 8.0f),
                 point)) {
      return Hit::kCover;
    }
    if (Contains(Box(-172.0f, top_.value + kControlY - 24.0f, 344.0f, 48.0f), point)) {
      constexpr std::array<float, 5> centers{-141.0f, -71.0f, 0.0f, 71.0f, 141.0f};
      for (size_t i = 0; i < centers.size(); ++i) {
        if (std::abs(point.x - X(centers[i])) <= Px(26.0f)) {
          return static_cast<Hit>(static_cast<int>(Hit::kFavorite) + static_cast<int>(i));
        }
      }
    }
    return Hit::kIsland;
  }

  void Scrub(Point point) {
    const float left = X(-kScrubHalfWidth);
    const float width = static_cast<float>(Px(kScrubHalfWidth * 2.0f));
    elapsed_ = Track().seconds * Unit((point.x - left) / width);
  }

  void HandlePointerDown(Point point) {
    pointer_down_ = true;
    down_ = point;
    last_ptr_ = point;
    down_ms_ = now_ms_;
    last_ptr_ms_ = now_ms_;
    drag_dx_ = 0.0f;
    drag_dy_ = 0.0f;
    drag_vx_ = 0.0f;
    drag_vy_ = 0.0f;
    dragged_far_ = false;
    long_press_fired_ = false;
    held_ = HitAt(point);
    inside_ = true;
    dragging_island_ = (state_ == State::kExpanded && transition_ == Transition::kNone) &&
                       (held_ == Hit::kIsland || held_ == Hit::kCover);
    if (IsControl(held_)) {
      pressed_control_ = held_;
    } else if (held_ == Hit::kScrub) {
      Scrub(point);
    }
  }

  void HandlePointerMove(Point point) {
    if (!pointer_down_) {
      return;
    }
    const float dt = std::max<uint32_t>(1, now_ms_ - last_ptr_ms_) / 1000.0f;
    drag_vx_ = std::lerp(drag_vx_, ((point.x - last_ptr_.x) / scale_) / dt, 0.45f);
    drag_vy_ = std::lerp(drag_vy_, ((point.y - last_ptr_.y) / scale_) / dt, 0.45f);
    last_ptr_ = point;
    last_ptr_ms_ = now_ms_;

    if (held_ == Hit::kScrub) {
      Scrub(point);
      return;
    }
    drag_dx_ = (point.x - down_.x) / scale_;
    drag_dy_ = (point.y - down_.y) / scale_;
    if (std::abs(drag_dx_) > 10.0f || std::abs(drag_dy_) > 10.0f) {
      dragged_far_ = true;
    }
    if (IsControl(held_)) {
      if (state_ == State::kExpanded && std::abs(drag_dy_) > 12.0f) {
        held_ = Hit::kIsland;
        inside_ = false;
        dragging_island_ = true;
      } else {
        inside_ = HitAt(point) == held_;
      }
      return;
    }
    // Never hijack an active Expand spring with the 75 ms drag tracker on finger micro-jitter.
    if (state_ == State::kExpanded && transition_ == Transition::kNone && held_ == Hit::kIsland &&
        std::abs(drag_dy_) > 8.0f) {
      dragging_island_ = true;
    }
  }

  void HandlePointerUp(Point point) {
    if (!pointer_down_) {
      return;
    }
    pointer_down_ = false;
    const Hit hit = held_;
    held_ = Hit::kNone;
    inside_ = false;
    dragging_island_ = false;

    if (hit == Hit::kScrub) {
      Scrub(point);
      return;
    }

    const float dx_pt = (point.x - down_.x) / scale_;
    const float dy_pt = (point.y - down_.y) / scale_;

    if (long_press_fired_) {
      long_press_fired_ = false;
      if (state_ == State::kExpanded && (dy_pt < -34.0f || drag_vy_ < -220.0f)) {
        height_.velocity += std::clamp(drag_vy_ * 0.35f, -320.0f, 0.0f);
        SetState(State::kCompact);
      }
      return;
    }

    if (hit == Hit::kIsland || hit == Hit::kCover || IsControl(hit)) {
      if (state_ == State::kCompact &&
          (std::abs(dx_pt) > 34.0f || std::abs(drag_vx_) > 240.0f) &&
          std::abs(dx_pt) > std::abs(dy_pt) * 1.15f) {
        SetState(State::kIdle);
        return;
      }
      if (state_ == State::kIdle && (std::abs(dx_pt) > 28.0f || std::abs(drag_vx_) > 220.0f) &&
          std::abs(dx_pt) > std::abs(dy_pt) * 1.15f) {
        SetState(State::kCompact);
        return;
      }
      if (state_ == State::kExpanded && (dy_pt < -34.0f || drag_vy_ < -220.0f)) {
        height_.velocity += std::clamp(drag_vy_ * 0.35f, -340.0f, 0.0f);
        SetState(State::kCompact);
        return;
      }
    }

    if (hit != HitAt(point) || std::abs(dx_pt) > 14.0f || std::abs(dy_pt) > 14.0f) {
      return;
    }

    switch (hit) {
      case Hit::kThemeToggle:
        dark_mode_ = !dark_mode_;
        break;
      case Hit::kOutside:
        if (state_ == State::kExpanded) {
          SetState(State::kCompact);
        }
        break;
      case Hit::kIsland:
        // No tap-to-activate on Idle and no tap-to-expand on Compact.
        if (state_ == State::kCompact) {
          MicroBreath(22.0f, 10.0f);
        }
        break;
      case Hit::kCover:
        MicroBreath(30.0f, 18.0f);
        break;
      case Hit::kFavorite:
        favorite_ = !favorite_;
        MicroBreath(24.0f, 14.0f);
        break;
      case Hit::kPrevious:
        Skip(-1);
        break;
      case Hit::kPlay:
        TogglePlay();
        break;
      case Hit::kNext:
        Skip(1);
        break;
      case Hit::kRoute:
        route_ = !route_;
        MicroBreath(24.0f, 14.0f);
        break;
      default:
        break;
    }
  }

  void HandleKey(KeyCode key) {
    switch (key) {
      case KeyCode::kUp:
        if (state_ != State::kIdle) {
          SetState(state_ == State::kExpanded ? State::kCompact : State::kIdle);
        }
        break;
      case KeyCode::kDown:
        if (state_ != State::kExpanded) {
          SetState(state_ == State::kIdle ? State::kCompact : State::kExpanded);
        }
        break;
      case KeyCode::kLeft:
        Skip(-1);
        break;
      case KeyCode::kRight:
        Skip(1);
        break;
      case KeyCode::kSelect:
        TogglePlay();
        break;
      case KeyCode::kBack:
        dark_mode_ = !dark_mode_;
        break;
      default:
        break;
    }
  }

  const Tier* tier_ = &kSmall;
  render::IAllocator* allocator_ = nullptr;
  render::AllocRequest request_{};
  uint8_t* storage_ = nullptr;
  int16_t compact_side_ = 1;
  int16_t expanded_side_ = 1;
  int16_t max_corner_ = 1;
  Sprite compact_{}, expanded_{};
  uint8_t* corner_fill_[4]{};
  uint8_t* corner_stroke_[4]{};
  int16_t baked_corner_ = -1;
  int16_t baked_border_ = -1;
  int16_t baked_shape_ = -1;
  uint32_t corner_ver_ = 0;
  int16_t screen_width_ = 0;
  int16_t screen_height_ = 0;
  float scale_ = 1.0f;
  State state_ = State::kIdle;
  Transition transition_ = Transition::kNone;
  bool pinch_passed_ = false;
  bool dark_mode_ = false;
  float theme_t_ = 0.0f;
  Spring width_{kIdleWidth};
  Spring height_{kCompactHeight};
  Spring top_{kTop};
  Spring corner_{kCompactCorner};
  Spring cover_pop_{1.0f};
  Spring cover_shift_x_{0.0f};
  Spring press_{0.0f};
  std::array<float, 6> wave_{};
  float elapsed_ = 42.0f;
  float phase_ = 0.0f;
  float scrub_height_ = 7.0f;
  float scrub_bright_ = 0.0f;
  float accent_t_ = 1.0f;
  Color accent_ = Color::FromHex(assets::kTracks[0].accent);
  Color old_accent_ = accent_;
  int track_ = 0;
  bool playing_ = false;
  bool favorite_ = false;
  bool route_ = false;
  bool pointer_down_ = false;
  bool dragging_island_ = false;
  bool dragged_far_ = false;
  bool long_press_fired_ = false;
  bool inside_ = false;
  bool manual_ = false;
  Hit held_ = Hit::kNone;
  Hit pressed_control_ = Hit::kNone;
  Point down_{};
  Point last_ptr_{};
  uint32_t now_ms_ = 0;
  uint32_t down_ms_ = 0;
  uint32_t last_ptr_ms_ = 0;
  uint32_t last_input_ms_ = 0;
  float drag_dx_ = 0.0f;
  float drag_dy_ = 0.0f;
  float drag_vx_ = 0.0f;
  float drag_vy_ = 0.0f;
  uint32_t demo_ms_ = 0;
  size_t demo_step_ = 0;
};

}  // namespace
}  // namespace island

IExampleApp& MCUI_EXAMPLE_ENTRY_FN() {
  static island::App app;
  return app;
}

}  // namespace mcui::examples
