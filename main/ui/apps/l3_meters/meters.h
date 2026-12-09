#pragma once

#include <array>
#include <cstdint>

#include "mooncake_ui/render/canvas.h"

namespace mcui::examples::l3_meters {

enum class Meter : uint8_t { kArc, kTicks, kRings, kPills, kStorage };

using Levels = std::array<float, 5>;

inline constexpr auto kBackground = render::Color::FromHex(0xF8F8F8);

bool DrawMeter(render::Canvas& canvas, const render::Rect& rect, Meter meter, const Levels& levels,
               float visibility);

}  // namespace mcui::examples::l3_meters
