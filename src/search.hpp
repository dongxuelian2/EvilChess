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
    bool see = true, null_move = true, lmr = true;
    bool positional = true, refined = true;
    bool experimental = false;
    bool warm_ordering = false;
    bool tactical_probes = false;
    bool tablebases = false;
    std::chrono::milliseconds soft_time{0};
};
struct Result {
    int depth{}, score{};
    uint64_t nodes{};
    std::chrono::milliseconds elapsed{};
    std::vector<chess::Move> pv;
    uint64_t tb_hits{};
};
struct HashEntry {
    uint64_t key{}, history{};
    uint16_t move{}, generation{};
    int16_t score{};
    uint8_t depth{}, bound{};
};
struct SearchMemory {
    std::vector<std::vector<HashEntry>> shards;
    uint16_t generation{};
};
Result search(const Position &root, const Limits &limits, std::atomic_bool &stop,
              const std::function<void(const Result &)> &report = {}, SearchMemory *memory = nullptr);
}
