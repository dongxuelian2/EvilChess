#pragma once
#include "position.hpp"
#include <atomic>
#include <chrono>
#include <functional>

namespace evil {
constexpr int Mate = 30000, MaxPly = 96;
struct Limits {
    int depth = MaxPly - 2, threads = 1, hash_mb = 16;
    uint64_t nodes = 0;
    std::chrono::milliseconds time{0};
};
struct Result {
    int depth{}, score{};
    uint64_t nodes{};
    std::chrono::milliseconds elapsed{};
    std::vector<chess::Move> pv;
};
Result search(const Position &root, const Limits &limits, std::atomic_bool &stop,
              const std::function<void(const Result &)> &report = {});
}
