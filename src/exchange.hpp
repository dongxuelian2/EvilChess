#pragma once
#include "position.hpp"

namespace evil {
inline constexpr std::array exchange_values{100, 320, 335, 500, 950, 2000, 0};
bool exchange_ge(Position &pos, chess::Move legal_capture_or_promotion, int threshold);
}
