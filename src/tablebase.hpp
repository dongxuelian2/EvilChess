#pragma once
#include "position.hpp"

namespace evil::tablebase {
int configure(const std::string &path);
std::optional<int> probe_wdl(const Position &pos);
std::optional<std::pair<chess::Move, int>> probe_root(const Position &pos, const chess::Movelist &moves);
}
