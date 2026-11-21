#include "search.hpp"
#include <bit>
#include <memory>
#include <thread>

namespace evil {
using namespace chess;
namespace {
using Clock = std::chrono::steady_clock;
constexpr int Infinity = Mate + 1;
constexpr std::array values{100, 320, 335, 500, 950, 2000, 0};
enum Bound : uint8_t { Empty, Exact, Lower, Upper };
struct Entry {
    uint64_t key{}, history{};
    Move move{0};
    int16_t score{};
    uint8_t depth{}, bound{};
};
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
    std::vector<Entry> table;
    std::array<std::array<Move, MaxPly>, MaxPly> line{};
    std::array<int, MaxPly> length{};
    std::array<std::array<Move, 2>, MaxPly> killers{};
    int history[2][64][64]{};
    uint64_t nodes{};
    Worker(const Position &root, Control &control, size_t bytes)
        : pos(root), control(control), table(std::bit_floor(bytes / sizeof(Entry))) {}

    int negamax(int depth, int alpha, int beta, int ply, uint64_t path) {
        length[ply] = 0;
        if (!control.visit(nodes))
            return 0;
        ++nodes;
        bool check = pos.inCheck();
        if (draw(pos))
            return check && !movegen::anylegalmoves(pos) ? -Mate + ply : 0;
        if (ply == MaxPly - 1)
            return movegen::anylegalmoves(pos) ? evaluate(pos) : (check ? -Mate + ply : 0);
        bool quiet_search = depth <= 0;
        uint64_t key = pos.hash();
        Entry &slot = table[key & (table.size() - 1)];
        Move preferred{0};
        if (!quiet_search && slot.bound && slot.key == key) {
            preferred = slot.move;
            if (beta == alpha + 1 && slot.history == path && slot.depth >= depth) {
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
            best = evaluate(pos);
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
        auto &side_history = history[pos.sideToMove()];
        for (auto &move : moves) {
            auto victim = pos.getCapturing<PieceType>(move);
            int priority = side_history[move.from().index()][move.to().index()];
            if (move == preferred)
                priority = 30000;
            else if (move.typeOf() == Move::PROMOTION || victim != PieceType::NONE)
                priority = 15000 + 8 * values[victim] - values[pos.at<PieceType>(move.from())] +
                           (move.typeOf() == Move::PROMOTION ? values[move.promotionType()] : 0);
            else if (move == killers[ply][0] || move == killers[ply][1])
                priority = 12000;
            move.setScore(priority);
        }
        std::sort(moves.begin(), moves.end(),
                  [](Move left, Move right) { return left.score() > right.score(); });
        Move best_move{0};
        int searched = 0;
        for (Move move : moves) {
            bool quiet = !pos.isCapture(move) && move.typeOf() != Move::PROMOTION;
            if (quiet_search && !check && quiet)
                continue;
            pos.makeMove<true>(move);
            auto context = next_history(path, key, pos);
            int score;
            if (searched && !quiet_search) {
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
                if (!quiet_search && quiet) {
                    if (move != killers[ply][0]) {
                        killers[ply][1] = killers[ply][0];
                        killers[ply][0] = move;
                    }
                    auto &bonus = side_history[move.from().index()][move.to().index()];
                    bonus += depth * depth - (bonus * depth * depth) / 8192;
                }
                break;
            }
        }
        if (!quiet_search)
            slot = {key,
                    path,
                    best_move,
                    static_cast<int16_t>(pack_score(best, ply)),
                    static_cast<uint8_t>(depth),
                    static_cast<uint8_t>(best >= beta             ? Lower
                                         : best <= original_alpha ? Upper
                                                                  : Exact)};
        return best;
    }
};
}

Result search(const Position &root, const Limits &limits, std::atomic_bool &stop,
              const std::function<void(const Result &)> &report) {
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
    int count = std::clamp(limits.threads, 1, moves.size());
    std::vector<std::unique_ptr<Worker>> workers;
    for (int index = 0; index < count; ++index)
        workers.emplace_back(
            std::make_unique<Worker>(root, control, size_t(limits.hash_mb) * 1024 * 1024 / count));
    for (int depth = 1; depth <= limits.depth && !stop.load(); ++depth) {
        std::iter_swap(moves.begin(), std::find(moves.begin(), moves.end(), result.pv.front()));
        std::vector<int> scores(moves.size(), -Infinity);
        std::vector<std::vector<Move>> lines(moves.size());
        std::atomic_int alpha{-Infinity}, next{1};
        auto root_move = [&](Worker &worker, int index) {
            Move move = moves[index];
            worker.pos.makeMove<true>(move);
            auto path = next_history(0, root.hash(), worker.pos);
            int floor = alpha.load(std::memory_order_relaxed);
            int score = index ? -worker.negamax(depth - 1, -floor - 1, -floor, 1, path) : Infinity;
            if (!index || score > floor) {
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
        result.depth = depth;
        result.score = *best;
        result.pv = std::move(lines[best - scores.begin()]);
        result.nodes = 0;
        for (const auto &worker : workers)
            result.nodes += worker->nodes;
        result.elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - control.start);
        if (report)
            report(result);
        if (*best >= Mate - depth)
            break;
    }
    return result;
}
}
