#include "search.hpp"
#include "exchange.hpp"
#ifdef EVILCHESS_SYZYGY
#include "tablebase.hpp"
#endif
#include <bit>
#include <cmath>
#include <memory>
#include <thread>

namespace evil {
using namespace chess;
namespace {
using Clock = std::chrono::steady_clock;
constexpr int Infinity = Mate + 1;
enum Bound : uint8_t { Empty, Exact, Lower, Upper };
int pack_score(int score, int ply) {
    return score >= Mate - MaxPly ? score + ply : score <= -Mate + MaxPly ? score - ply : score;
}
bool draw(const Position &pos) {
    return pos.isHalfMoveDraw() || pos.isInsufficientMaterial() || pos.isRepetitionFast();
}
struct Control {
    const Limits &limits;
    std::atomic_bool &stop;
    Clock::time_point start;
    std::atomic<uint64_t> counted{0};
    bool visit(uint64_t local) {
        if (stop.load(std::memory_order_relaxed))
            return false;
        if ((local & 127) == 0 && limits.time.count() && Clock::now() - start >= limits.time) {
            stop.store(true);
            return false;
        }
        if (limits.nodes) {
            auto used = counted.load(std::memory_order_relaxed);
            do {
                if (used >= limits.nodes) {
                    stop.store(true);
                    return false;
                }
            } while (!counted.compare_exchange_weak(used, used + 1, std::memory_order_relaxed));
        }
        return true;
    }
};
uint64_t next_history(uint64_t history, uint64_t parent, const Position &child) {
    return child.halfMoveClock() ? std::rotl(history, 11) ^ parent : 0;
}
struct Worker {
    Position pos;
    Control &control;
    std::vector<HashEntry> &table;
    uint16_t generation;
    std::array<std::array<Move, MaxPly>, MaxPly> line{};
    std::array<int, MaxPly> length{};
    std::array<std::array<Move, 2>, MaxPly> killers{};
    int history[2][64][64]{};
    uint64_t nodes{};
    uint64_t tb_hits{};
    bool synthetic{};
    int iteration{};
    static constexpr int Contexts = 6 * 64;
    std::array<int, MaxPly> context_moves{}, static_scores{};
    std::array<std::array<int16_t, Contexts>, Contexts + 1> follow{};
    std::array<std::array<int16_t, 7>, Contexts> capture_scores{};
    struct CacheEntry {
        uint64_t key{};
        int score{};
        bool valid{};
    };
    std::array<CacheEntry, 32768> evaluations{};
    std::array<std::array<int16_t, 8192>, 2> pawn_residual{};
    int16_t &residual() {
        uint64_t pawns = pos.pieces(PieceType::PAWN, Color::WHITE).getBits() ^
                         std::rotl(pos.pieces(PieceType::PAWN, Color::BLACK).getBits(), 29);
        return pawn_residual[pos.sideToMove()][(pawns * 0xc2b2ae3d27d4eb4fULL) >> 51];
    }
    int static_eval() {
        auto key = pos.hash();
        auto &entry = evaluations[key & (evaluations.size() - 1)];
        if (!entry.valid || entry.key != key)
            entry = {key, evaluate(pos, control.limits.positional, control.limits.experimental), true};
        return entry.score;
    }
    int move_id(Move move) const { return int(pos.at<PieceType>(move.from())) * 64 + move.to().index(); }
    template <class Integer> static void reward(Integer &entry, int delta) {
        entry += delta - entry * std::abs(delta) / 8192;
    }
    Worker(const Position &root, Control &control, std::vector<HashEntry> &table, uint16_t generation)
        : pos(root), control(control), table(table), generation(generation) {}

    int negamax(int depth, int alpha, int beta, int ply, uint64_t path) {
        length[ply] = 0;
        if (!control.visit(nodes))
            return 0;
        ++nodes;
        bool check = pos.inCheck();
        if (synthetic ? pos.isInsufficientMaterial() : draw(pos))
            return check && !movegen::anylegalmoves(pos) ? -Mate + ply : 0;
        if (ply == MaxPly - 1)
            return movegen::anylegalmoves(pos) ? static_eval() : (check ? -Mate + ply : 0);
        bool quiet_search = depth <= 0;
#ifdef EVILCHESS_SYZYGY
        if (control.limits.tablebases && !synthetic && !check && !quiet_search) {
            if (auto value = tablebase::probe_wdl(pos)) {
                ++tb_hits;
                return *value;
            }
        }
#endif
        int requested_depth = std::max(0, depth);
        uint64_t key = pos.hash();
        HashEntry &slot = table[key & (table.size() - 1)];
        const bool refined = control.limits.refined;
        Move preferred{0};
        if (!synthetic && (refined || !quiet_search) && slot.bound && slot.key == key) {
            preferred = slot.move;
            if (beta == alpha + 1 && slot.generation == generation && slot.history == path &&
                slot.depth >= std::max(depth, 0)) {
                int score = pack_score(slot.score, -ply);
                if (slot.bound == Exact || (slot.bound == Lower && score >= beta) ||
                    (slot.bound == Upper && score <= alpha))
                    return score;
            }
        }
        Movelist moves;
        int best = -Infinity, original_alpha = alpha;
        if (quiet_search && !check) {
            if (!movegen::anylegalmoves(pos))
                return 0;
            best =
                static_eval() + (refined && control.limits.experimental && !synthetic ? residual() / 32 : 0);
            if (best >= beta)
                return best;
            alpha = std::max(alpha, best);
            const uint64_t seventh = pos.sideToMove() == Color::WHITE ? 0xff000000000000ULL : 0xff00ULL;
            if (pos.pieces(PieceType::PAWN, pos.sideToMove()).getBits() & seventh) {
                movegen::legalmoves(moves, pos);
            } else
                movegen::legalmoves<movegen::MoveGenType::CAPTURE>(moves, pos);
        } else {
            movegen::legalmoves(moves, pos);
            if (moves.empty())
                return check ? -Mate + ply : 0;
        }
        if (refined && !quiet_search && check && moves.size() <= 2 && ply < iteration && depth < MaxPly - 2)
            ++depth;
        const bool narrow = beta == alpha + 1 && std::abs(beta) < Mate - MaxPly;
        int estimate =
            !quiet_search && !check && (refined || control.limits.null_move)
                ? static_eval() + (refined && control.limits.experimental && !synthetic ? residual() / 32 : 0)
                : -Infinity;
        static_scores[ply] = estimate;
        bool improving = ply >= 3 && static_scores[ply - 2] != -Infinity && estimate > static_scores[ply - 2];
        if (refined && narrow && !quiet_search && !check && depth <= 5 && !synthetic &&
            pos.halfMoveClock() + depth < 100 && estimate >= beta + 96 * depth - 40 * improving &&
            (pos.us(pos.sideToMove()) &
             pos.pieces(PieceType::KNIGHT, PieceType::BISHOP, PieceType::ROOK, PieceType::QUEEN)))
            return beta;
        if (control.limits.null_move && !synthetic && depth >= 3 && beta == alpha + 1 && !check &&
            std::abs(beta) < Mate - MaxPly && pos.halfMoveClock() + depth < 100 &&
            (pos.us(pos.sideToMove()) &
             pos.pieces(PieceType::KNIGHT, PieceType::BISHOP, PieceType::ROOK, PieceType::QUEEN))
                    .count() >= 2 &&
            estimate >= beta) {
            pos.makeNullMove();
            synthetic = true;
            context_moves[ply] = Contexts;
            int probe = -negamax(depth - 1 - (2 + depth / 5), -beta, 1 - beta, ply + 1, 0);
            synthetic = false;
            pos.unmakeNullMove();
            if (!control.stop.load(std::memory_order_relaxed) && probe >= beta)
                return beta;
        }
        auto &side_history = history[pos.sideToMove()];
        if (refined && control.limits.tactical_probes && !synthetic && !check && narrow && depth >= 5 &&
            std::abs(beta) < Mate - MaxPly - 256 && pos.halfMoveClock() + depth < 90) {
            int raised = beta + (improving ? 145 : 185);
            int tried = 0;
            for (Move capture : moves) {
                if (!pos.isCapture(capture) || !exchange_ge(pos, capture, std::max(0, raised - estimate)))
                    continue;
                context_moves[ply] = move_id(capture);
                pos.makeMove<true>(capture);
                int probe = -negamax(0, -raised, 1 - raised, ply + 1, 0);
                if (probe >= raised)
                    probe = -negamax(depth - 4, -raised, 1 - raised, ply + 1, 0);
                pos.unmakeMove(capture);
                if (control.stop.load(std::memory_order_relaxed))
                    return 0;
                if (probe >= raised)
                    return beta;
                if (++tried >= 3)
                    break;
            }
            if (!preferred.move() && depth >= 6)
                requested_depth = --depth;
        }
        auto &continuation = follow[context_moves[ply - 1]];
        auto order = [&](auto first) {
            for (auto iter = first; iter != moves.end(); ++iter) {
                auto &move = *iter;
                auto victim = pos.getCapturing<PieceType>(move);
                int priority = side_history[move.from().index()][move.to().index()];
                if (refined)
                    priority = std::clamp(priority + int(continuation[move_id(move)]), -8192, 10000);
                if (move == preferred)
                    priority = 30000;
                else if (move.typeOf() == Move::PROMOTION || victim != PieceType::NONE) {
                    priority = 15000 + 8 * exchange_values[victim] -
                               exchange_values[pos.at<PieceType>(move.from())] +
                               (move.typeOf() == Move::PROMOTION ? exchange_values[move.promotionType()] : 0);
                    if (control.limits.see && moves.size() > 1 && !quiet_search && !exchange_ge(pos, move, 0))
                        priority -= 24000;
                    if (refined && control.limits.warm_ordering)
                        priority += capture_scores[move_id(move)][victim] / 4;
                } else if (move == killers[ply][0] || move == killers[ply][1])
                    priority = 12000;
                move.setScore(priority);
            }
            std::sort(first, moves.end(), [](Move left, Move right) { return left.score() > right.score(); });
        };
        int first_unsorted = 0;
        if (refined && control.limits.warm_ordering && preferred.move()) {
            auto found = std::find(moves.begin(), moves.end(), preferred);
            if (found != moves.end()) {
                std::iter_swap(moves.begin(), found);
                first_unsorted = 1;
            }
        }
        Move best_move{0};
        int searched = 0;
        std::array<Move, 32> quiet_tried;
        int quiet_count = 0;
        for (int index = 0; index < moves.size(); ++index) {
            if (index == first_unsorted)
                order(moves.begin() + index);
            Move move = moves[index];
            bool quiet = !pos.isCapture(move) && move.typeOf() != Move::PROMOTION;
            if (quiet_search && !check && quiet)
                continue;
            if (refined && control.limits.see && quiet_search && !check && !quiet &&
                move.typeOf() != Move::PROMOTION &&
                exchange_values[pos.getCapturing<PieceType>(move)] <
                    exchange_values[pos.at<PieceType>(move.from())] &&
                pos.givesCheck(move) == CheckType::NO_CHECK && !exchange_ge(pos, move, -64))
                continue;
            int identity = context_moves[ply] = move_id(move);
            bool advanced_push = identity / 64 == int(PieceType::PAWN) &&
                                 (pos.sideToMove() == Color::WHITE ? move.to().rank() >= Rank::RANK_6
                                                                   : move.to().rank() <= Rank::RANK_3);
            int quiet_history = side_history[move.from().index()][move.to().index()] + continuation[identity];
            pos.makeMove<true>(move);
            if (refined && narrow && !quiet_search && depth <= 3 && !check && quiet &&
                searched >= (3 + depth * depth) * (1 + improving) && quiet_history <= 0 && !advanced_push &&
                best > -Mate + MaxPly && !pos.inCheck()) {
                pos.unmakeMove(move);
                continue;
            }
            auto context = next_history(path, key, pos);
            int score;
            if (searched && !quiet_search) {
                bool reduce = control.limits.lmr && depth >= 3 && searched >= 3 && quiet && !check &&
                              !pos.inCheck() && move != preferred && move != killers[ply][0] &&
                              move != killers[ply][1] && std::abs(alpha) < Mate - MaxPly;
                int reduction = reduce ? 1 + (searched >= 10 && depth >= 6 && beta == alpha + 1) : 0;
                if (reduce && refined && advanced_push)
                    reduction = 0;
                else if (reduce && refined) {
                    static const auto rates = [] {
                        std::array<std::array<uint8_t, 256>, MaxPly> table{};
                        for (int level = 3; level < MaxPly; ++level)
                            for (int index = 3; index < 256; ++index)
                                table[level][index] =
                                    static_cast<uint8_t>(std::log(level) * std::log(index + 1) / 2.25);
                        return table;
                    }();
                    reduction = std::clamp(int(rates[depth][searched]) + int(!improving && narrow) -
                                               int(!narrow) - quiet_history / 2500,
                                           0, depth - 2);
                }
                score = -negamax(depth - 1 - reduction, -alpha - 1, -alpha, ply + 1, context);
                if (reduction && score > alpha)
                    score = -negamax(depth - 1, -alpha - 1, -alpha, ply + 1, context);
                if (score > alpha && score < beta)
                    score = -negamax(depth - 1, -beta, -alpha, ply + 1, context);
            } else
                score = -negamax(depth - 1, -beta, -alpha, ply + 1, context);
            pos.unmakeMove(move);
            if (control.stop.load(std::memory_order_relaxed))
                return 0;
            ++searched;
            if (score > best) {
                best = score;
                best_move = move;
            }
            if (score > alpha) {
                alpha = score;
                line[ply][0] = move;
                std::copy_n(line[ply + 1].begin(), length[ply + 1], line[ply].begin() + 1);
                length[ply] = 1 + length[ply + 1];
            }
            if (alpha >= beta) {
                if (refined && control.limits.warm_ordering && !synthetic && !quiet && !quiet_search)
                    reward(capture_scores[identity][pos.getCapturing<PieceType>(move)],
                           std::min(1400, 32 * depth * depth));
                if (!quiet_search && quiet) {
                    if (move != killers[ply][0]) {
                        killers[ply][1] = killers[ply][0];
                        killers[ply][0] = move;
                    }
                    auto &bonus = side_history[move.from().index()][move.to().index()];
                    if (refined && !synthetic) {
                        int amount = std::min(1600, 32 * depth * depth);
                        reward(bonus, amount);
                        reward(continuation[identity], amount);
                        for (int index = 0; index < quiet_count; ++index) {
                            Move earlier = quiet_tried[index];
                            reward(side_history[earlier.from().index()][earlier.to().index()], -amount / 2);
                            reward(continuation[move_id(earlier)], -amount / 2);
                        }
                    } else if (!refined)
                        bonus += depth * depth - (bonus * depth * depth) / 8192;
                }
                break;
            }
            if (refined && quiet && !quiet_search && quiet_count < int(quiet_tried.size()))
                quiet_tried[quiet_count++] = move;
        }
        if (refined && control.limits.experimental && !synthetic && !quiet_search && !check &&
            std::abs(best) < Mate - MaxPly && best_move.move() && !pos.isCapture(best_move) &&
            best_move.typeOf() != Move::PROMOTION && (best > original_alpha || best < estimate) &&
            (best < beta || best > estimate)) {
            auto &bias = residual();
            int target = std::clamp(best - static_eval(), -180, 180) * 32;
            bias += (target - bias) * std::min(depth + 1, 12) / 64;
        }
        if ((!quiet_search || (refined && (slot.depth == 0 || slot.generation != generation))) && !synthetic)
            slot = {key,
                    path,
                    best_move.move(),
                    generation,
                    static_cast<int16_t>(pack_score(best, ply)),
                    static_cast<uint8_t>(requested_depth),
                    static_cast<uint8_t>(best >= beta             ? Lower
                                         : best <= original_alpha ? Upper
                                                                  : Exact)};
        return best;
    }
};
}

Result search(const Position &root, const Limits &limits, std::atomic_bool &stop,
              const std::function<void(const Result &)> &report, SearchMemory *memory) {
    Control control{limits, stop, Clock::now()};
    Movelist moves;
    movegen::legalmoves(moves, root);
    Result result;
    if (moves.empty() || draw(root)) {
        if (!moves.empty())
            result.pv.push_back(moves[0]);
        else if (root.inCheck())
            result.score = -Mate;
        if (report)
            report(result);
        return result;
    }
    result.pv = {moves[0]};
#ifdef EVILCHESS_SYZYGY
    if (limits.tablebases) {
        if (auto answer = tablebase::probe_root(root, moves)) {
            result.pv = {answer->first};
            result.score = answer->second;
            result.tb_hits = 1;
            if (report)
                report(result);
            return result;
        }
    }
#endif
    int count = std::clamp(limits.threads, 1, moves.size());
    SearchMemory temporary;
    if (!memory || !limits.refined || !limits.warm_ordering)
        memory = &temporary;
    if (++memory->generation == 0) {
        memory->shards.clear();
        ++memory->generation;
    }
    auto entries = std::bit_floor(size_t(limits.hash_mb) * 1024 * 1024 / count / sizeof(HashEntry));
    if (memory->shards.size() != size_t(count) || memory->shards.front().size() != entries) {
        memory->shards.clear();
        memory->shards.resize(count);
        for (auto &shard : memory->shards)
            shard.resize(entries);
    }
    std::vector<std::unique_ptr<Worker>> workers;
    for (int index = 0; index < count; ++index)
        workers.emplace_back(
            std::make_unique<Worker>(root, control, memory->shards[index], memory->generation));
    int stability = 0;
    std::vector<std::pair<uint64_t, Move>> effort(moves.size());
    for (int depth = 1; depth <= limits.depth && !stop.load(); ++depth) {
        if (limits.refined && depth > 1) {
            std::stable_sort(effort.begin(), effort.end(),
                             [](auto left, auto right) { return left.first > right.first; });
            for (int index = 0; index < moves.size(); ++index)
                moves[index] = effort[index].second;
        }
        std::iter_swap(moves.begin(), std::find(moves.begin(), moves.end(), result.pv.front()));
        std::vector<int> scores(moves.size(), -Infinity);
        std::vector<std::vector<Move>> lines(moves.size());
        std::atomic_int alpha{-Infinity}, next{1};
        auto root_move = [&](Worker &worker, int index) {
            Move move = moves[index];
            auto before = worker.nodes;
            worker.iteration = depth;
            worker.context_moves[0] = worker.move_id(move);
            worker.pos.makeMove<true>(move);
            auto path = next_history(0, root.hash(), worker.pos);
            int floor = alpha.load(std::memory_order_relaxed);
            int score = index ? -worker.negamax(depth - 1, -floor - 1, -floor, 1, path) : Infinity;
            if (!index || score > floor) {
                if (!index && limits.refined && depth >= 5 && std::abs(result.score) < Mate - MaxPly) {
                    int width = 28;
                    do {
                        int low = std::max(-Infinity, result.score - width);
                        int high = std::min(Infinity, result.score + width);
                        score = -worker.negamax(depth - 1, -high, -low, 1, path);
                        if (score > low && score < high)
                            break;
                        width = std::min(2 * Infinity, 3 * width);
                    } while (!stop.load(std::memory_order_relaxed));
                } else
                    score = -worker.negamax(depth - 1, -Infinity, -floor, 1, path);
                if (score > floor) {
                    scores[index] = score;
                    lines[index] = {move};
                    lines[index].insert(lines[index].end(), worker.line[1].begin(),
                                        worker.line[1].begin() + worker.length[1]);
                    while (score > floor &&
                           !alpha.compare_exchange_weak(floor, score, std::memory_order_relaxed)) {
                    }
                }
            }
            worker.pos.unmakeMove(move);
            effort[index] = {worker.nodes - before, move};
        };
        root_move(*workers.front(), 0);
        auto run = [&](int id) {
            while (!stop.load(std::memory_order_relaxed)) {
                int index = next.fetch_add(1, std::memory_order_relaxed);
                if (index >= moves.size())
                    break;
                root_move(*workers[id], index);
            }
        };
        std::vector<std::jthread> helpers;
        for (int id = 1; id < count && !stop.load(); ++id)
            helpers.emplace_back(run, id);
        run(0);
        helpers.clear();
        if (stop.load())
            break;
        auto best = std::max_element(scores.begin(), scores.end());
        bool dropped = result.depth && *best < result.score - 35;
        stability = result.pv.front() == lines[best - scores.begin()].front() ? stability + 1 : 0;
        result.depth = depth;
        result.score = *best;
        result.pv = std::move(lines[best - scores.begin()]);
        result.nodes = 0;
        result.tb_hits = 0;
        for (const auto &worker : workers) {
            result.nodes += worker->nodes;
            result.tb_hits += worker->tb_hits;
        }
        result.elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - control.start);
        if (report)
            report(result);
        if (*best >= Mate - depth)
            break;
        if (limits.soft_time.count() && result.elapsed >= limits.soft_time *
                                                              (dropped          ? 160
                                                               : stability >= 3 ? 70
                                                                                : 110) /
                                                              100)
            break;
    }
    return result;
}
}
