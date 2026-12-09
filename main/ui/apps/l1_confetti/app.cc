// Falling confetti showcase inspired by https://github.com/catdad/canvas-confetti.

#include "common/example_app.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>

namespace mcui::examples {
namespace {

using render::Canvas;
using render::Color;
using render::Matrix2D;
using render::PixelFormat;
using render::SurfaceView;

constexpr std::size_t kPieceCount = 90;
static_assert(1 + kPieceCount <= 96);

constexpr uint32_t kSeed = 0x51A7C0DE;
constexpr uint32_t kMaxUpdateMs = 100;
constexpr float kTurn = 2.0f * std::numbers::pi_v<float>;
constexpr auto kBackground = Color::FromHex(0x101622);
constexpr std::array<std::array<Color, 2>, 7> kPaperColors{{
    {Color::FromHex(0xFF638B), Color::FromHex(0xAD3D68)},
    {Color::FromHex(0xFF9362), Color::FromHex(0xBB5D43)},
    {Color::FromHex(0xFFDA62), Color::FromHex(0xB58D42)},
    {Color::FromHex(0x74DFAC), Color::FromHex(0x3B9A7D)},
    {Color::FromHex(0x51CDD9), Color::FromHex(0x308A9F)},
    {Color::FromHex(0x71A5FF), Color::FromHex(0x4664AE)},
    {Color::FromHex(0xC891FA), Color::FromHex(0x8455B5)},
}};

constexpr auto PackPalette(PixelFormat format) {
  std::array<std::array<uint16_t, 2>, kPaperColors.size()> pixels{};
  for (std::size_t i = 0; i < pixels.size(); ++i) {
    for (std::size_t side = 0; side < pixels[i].size(); ++side) {
      const Color color = kPaperColors[i][side];
      pixels[i][side] = format == PixelFormat::kRgb565Swapped ? color.ToRgb565Swapped()
                                                            : color.ToRgb565();
    }
  }
  return pixels;
}

constexpr auto kPaperPixels = PackPalette(PixelFormat::kRgb565);
constexpr auto kSwappedPaperPixels = PackPalette(PixelFormat::kRgb565Swapped);

struct Piece {
  float x;
  float y;
  float drift;
  float fall_speed;
  float length;
  float width;
  float wobble;
  float wobble_speed;
  float tilt;
  float tilt_speed;
  float heading;
  float spin;
  std::size_t color;
};

float AdvanceAngle(float angle, float speed, float dt) {
  angle += speed * dt;
  if (angle >= kTurn) {
    return angle - kTurn;
  }
  return angle < 0.0f ? angle + kTurn : angle;
}

void DrawPiece(Canvas& canvas, uint32_t id, const Piece& piece, PixelFormat format) {
  const float wobble_x = std::cos(piece.wobble);
  const float wobble_y = std::sin(piece.wobble);
  const float tilt_cos = std::cos(piece.tilt);
  const float tilt_sin = std::sin(piece.tilt);
  const float x = piece.x + 0.55f * piece.length * wobble_x;
  const float y = piece.y + 0.12f * piece.length * wobble_y;

  // The second paper edge foreshortens during a flip and shears as the sheet turns.
  const float width = std::max(1.15f, piece.width * std::abs(tilt_cos));
  const float shear = 0.27f * piece.width * tilt_sin;
  Matrix2D transform = Matrix2D::Multiply(
      Matrix2D::Rotate(piece.heading + 0.35f * wobble_y),
      {.a = piece.length, .c = shear, .d = width});
  transform.tx = x - 0.5f * (transform.a + transform.c);
  transform.ty = y - 0.5f * (transform.b + transform.d);

  const auto& palette = format == PixelFormat::kRgb565Swapped ? kSwappedPaperPixels : kPaperPixels;
  const uint16_t& pixel = palette[piece.color][tilt_cos < 0.0f];
  // The command borrows a permanent opaque texel. Nearest sampling keeps the edges binary.
  canvas.BlitTransform(id, SurfaceView::FromRgb565(&pixel, 1, 1, 1, format), transform,
                       render::SampleMode::kNearest, 0, render::BlendMode::kSrc);
}

class ConfettiApp final : public IExampleApp {
 public:
  const char* Name() const override { return "l1_confetti"; }

  bool Init(const ExampleHostContext& host) override {
    if (host.caps.width <= 0 || host.caps.height <= 0) {
      return false;
    }
    width_ = host.caps.width;
    height_ = host.caps.height;
    format_ = host.caps.format == PixelFormat::kRgb565Swapped ? PixelFormat::kRgb565Swapped
                                                            : PixelFormat::kRgb565;
    scale_ = std::clamp(std::sqrt(std::min(width_, height_) / 240.0f), 0.5f, 2.5f);
    margin_ = 18.0f * scale_;
    rng_ = kSeed;

    const std::size_t columns = width_ > 1.5f * height_ ? 15 : 9;
    const std::size_t rows = pieces_.size() / columns;
    for (std::size_t i = 0; i < pieces_.size(); ++i) {
      const float x = (i % columns + RandomBetween(0.0f, 1.0f)) * width_ / columns;
      const float y = (i / columns + RandomBetween(0.0f, 1.0f)) * height_ / rows;
      pieces_[i] = MakePiece(x, y);
    }
    needs_redraw_ = true;
    return true;
  }

  void Update(uint32_t dt_ms, uint32_t) override {
    if (dt_ms == 0) {
      return;
    }
    const float dt = std::min(dt_ms, kMaxUpdateMs) * 0.001f;
    const float x_span = width_ + 2.0f * margin_;
    const float y_span = height_ + 2.0f * margin_;
    for (auto& piece : pieces_) {
      piece.y += piece.fall_speed * dt;
      if (piece.y >= height_ + margin_) {
        piece = MakePiece(RandomBetween(0.0f, width_), piece.y - y_span);
        continue;
      }

      piece.x += piece.drift * dt;
      if (piece.x < -margin_) {
        piece.x += x_span;
      } else if (piece.x >= width_ + margin_) {
        piece.x -= x_span;
      }
      piece.wobble = AdvanceAngle(piece.wobble, piece.wobble_speed, dt);
      piece.tilt = AdvanceAngle(piece.tilt, piece.tilt_speed, dt);
      piece.heading = AdvanceAngle(piece.heading, piece.spin, dt);
    }
    needs_redraw_ = true;
  }

  void Render(Canvas& canvas) override {
    canvas.Clear(1, kBackground);
    for (std::size_t i = 0; i < pieces_.size(); ++i) {
      DrawPiece(canvas, static_cast<uint32_t>(10 + i), pieces_[i], format_);
    }
    needs_redraw_ = false;
  }

  bool NeedsRedraw() const override { return needs_redraw_; }

 private:
  uint32_t Random() {
    rng_ ^= rng_ << 13;
    rng_ ^= rng_ >> 17;
    rng_ ^= rng_ << 5;
    return rng_;
  }

  float RandomBetween(float low, float high) {
    const float unit = static_cast<float>(Random() >> 8) * (1.0f / 16777216.0f);
    return low + (high - low) * unit;
  }

  Piece MakePiece(float x, float y) {
    const float length = RandomBetween(5.5f, 13.0f) * scale_;
    const float spin = RandomBetween(0.55f, 1.45f);
    return {
        .x = x,
        .y = y,
        .drift = RandomBetween(-24.0f, 24.0f) * scale_,
        .fall_speed = RandomBetween(59.0f, 99.0f) * scale_,
        .length = length,
        .width = length * RandomBetween(0.35f, 0.82f),
        .wobble = RandomBetween(0.0f, kTurn),
        .wobble_speed = RandomBetween(3.0f, 6.6f),
        .tilt = RandomBetween(0.0f, kTurn),
        .tilt_speed = RandomBetween(3.4f, 7.5f),
        .heading = RandomBetween(0.0f, kTurn),
        .spin = (Random() & 1u) != 0 ? spin : -spin,
        .color = (Random() >> 8) % kPaperColors.size(),
    };
  }

  std::array<Piece, kPieceCount> pieces_{};
  float width_ = 0.0f;
  float height_ = 0.0f;
  float scale_ = 1.0f;
  float margin_ = 0.0f;
  PixelFormat format_ = PixelFormat::kRgb565;
  uint32_t rng_ = kSeed;
  bool needs_redraw_ = false;
};

}

IExampleApp& MCUI_EXAMPLE_ENTRY_FN() {
  static ConfettiApp app;
  return app;
}

}
