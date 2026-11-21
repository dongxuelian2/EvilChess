#include "exchange.hpp"
#include "search.hpp"
#include <iostream>
#include <random>
#include <stdexcept>

using namespace evil;
using namespace chess;
static void require(bool condition, std::string_view what) {
    if (!condition)
        throw std::runtime_error(std::string(what));
}
static Position load(std::string_view fen) {
    Position pos;
    require(pos.setFen(fen), fen);
    return pos;
}
static void verify(const Position &pos) {
    Terms reference{};
    for (int index = 0; index < 64; ++index)
        if (pos.at(index) != Piece::NONE) {
            const auto &term = piece_terms(pos.at(index), index);
            reference.middle += term.middle;
            reference.ending += term.ending;
            reference.phase += term.phase;
        }
    require(pos.hash() == pos.zobrist(), "incremental hash");
    require(reference.middle == pos.totals().middle && reference.ending == pos.totals().ending &&
                reference.phase == pos.totals().phase,
            "incremental evaluation");
}
static Result analyze(Position pos, int threads, int depth, bool selective = true) {
    std::atomic_bool stop{false};
    Limits limits;
    limits.threads = threads;
    limits.depth = depth;
    limits.hash_mb = 2;
    limits.null_move = limits.lmr = selective;
    limits.refined = selective;
    Result result = search(pos, limits, stop);
    for (Move move : result.pv) {
        require(legal_move(pos, uci::moveToUci(move)) == move, "legal PV");
        pos.makeMove<true>(move);
    }
    return result;
}
static int exchange_oracle(Position &pos, Move move) {
    int gain = exchange_values[pos.getCapturing<PieceType>(move)];
    if (move.typeOf() == Move::PROMOTION)
        gain += exchange_values[move.promotionType()] - exchange_values[0];
    pos.makeMove<true>(move);
    Movelist replies;
    movegen::legalmoves(replies, pos);
    int best = 0;
    for (Move reply : replies)
        if (pos.isCapture(reply) && reply.to() == move.to())
            best = std::max(best, exchange_oracle(pos, reply));
    pos.unmakeMove(move);
    return gain - best;
}
static void test_exchange() {
    for (auto fen : {"r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1",
                     "4k3/8/8/3pP3/8/8/8/4K3 w - d6 0 2", "1r2k3/P7/8/8/8/8/8/4K3 w - - 0 1",
                     "4k3/4n3/8/5p2/6P1/8/8/K3R3 w - - 0 1", "r3k3/1P6/2b5/8/8/8/8/R3K3 b - - 0 1"}) {
        auto pos = load(fen), original = pos;
        Movelist moves;
        movegen::legalmoves(moves, pos);
        for (Move move : moves) {
            if (!pos.isCapture(move) && move.typeOf() != Move::PROMOTION)
                continue;
            int exact = exchange_oracle(pos, move);
            require(exchange_ge(pos, move, exact) && !exchange_ge(pos, move, exact + 1),
                    "exchange threshold");
            verify(pos);
            require(pos.fullyEquals(original), "exchange state restoration");
        }
    }
}
int main() {
    test_exchange();
    for (const auto &[original, mirror] : std::array{
             std::pair{"r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1",
                       "r3k2r/pppbbppp/2n2q1P/1P2p3/3pn3/BN2PNP1/P1PPQPB1/R3K2R b KQkq - 0 1"},
             std::pair{"7k/8/5N2/8/8/8/1B6/K7 w - - 0 1", "k7/1b6/8/8/8/5n2/8/7K b - - 0 1"},
             std::pair{"8/1p5k/1p1P4/P7/P7/7K/8/8 w - - 0 1", "8/8/7k/p7/p7/1P1p4/1P5K/8 b - - 0 1"}}) {
        for (bool extras : {false, true})
            require(evaluate(load(original), true, extras) == evaluate(load(mirror), true, extras),
                    "colored evaluation symmetry");
    }
    {
        auto root = load("2q3k1/8/8/3N4/8/8/8/R3K3 w - - 0 1");
        std::atomic_bool stop{false};
        SearchMemory memory;
        Limits limits;
        limits.depth = 5;
        limits.hash_mb = 1;
        limits.warm_ordering = true;
        for (int count : {1, 1, 4, 1}) {
            limits.threads = count;
            auto found = search(root, limits, stop, {}, &memory);
            require(!found.pv.empty() && uci::moveToUci(found.pv.front()) == "d5e7",
                    "TT hints across searches");
            require(memory.shards.size() == size_t(count), "TT shard resizing");
        }
    }
    Position pos;
    for (const auto &[fen, depth, expected] : std::vector<std::tuple<std::string, int, int>>{
             {constants::STARTPOS, 5, 4865609},
             {"r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1", 4, 4085603},
             {"8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1", 4, 43238},
             {"rnbq1k1r/pp1Pbppp/2p5/8/2B5/8/PPP1NnPP/RNBQK2R w KQ - 1 8", 3, 62379}}) {
        pos = load(fen);
        auto before = pos;
        require(perft(pos, depth) == static_cast<uint64_t>(expected), fen);
        require(pos.fullyEquals(before), "perft restores state");
        verify(pos);
    }
    for (std::string fen : {"r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1", "4k3/8/8/3pP3/8/8/8/4K3 w - d6 0 2",
                            "1r2k3/P7/8/8/8/8/8/4K3 w - - 0 1"}) {
        pos = load(fen);
        auto before = pos;
        Movelist moves;
        movegen::legalmoves(moves, pos);
        for (Move move : moves) {
            pos.makeMove<true>(move);
            verify(pos);
            pos.unmakeMove(move);
            verify(pos);
            require(pos.fullyEquals(before), "round trip");
        }
    }
    pos = load("k3r3/8/8/3pP3/8/8/8/4K3 w - d6 0 1");
    require(!legal_move(pos, "e5d6"), "en passant may not expose king");
    std::mt19937_64 random(71);
    for (int index = 0; index < 10000; ++index) {
        uint64_t white = random(), black = random() & ~white;
        require(pawn_score_scalar(white, black) == pawn_score(white, black), "scalar/SIMD mismatch");
    }
    pos = Position();
    require(analyze(pos, 1, 5, false).score == analyze(pos, 4, 5, false).score, "full-depth parallel score");
    pos = load("2q3k1/8/8/3N4/8/8/8/R3K3 w - - 0 1");
    for (int threads : {1, 4}) {
        auto result = analyze(pos, threads, 5);
        require(result.pv.size() >= 3 && uci::moveToUci(result.pv[0]) == "d5e7" &&
                    uci::moveToUci(result.pv[2]) == "e7c8",
                "knight fork");
        require(analyze(load("7k/8/5K2/8/8/4Q3/8/8 w - - 0 1"), threads, 4).score == Mate - 3, "mate in two");
    }
    require(analyze(load("7k/6Q1/5K2/8/8/8/8/8 b - - 100 50"), 1, 2).score == -Mate, "mate before draw");
    require(analyze(load("7k/5K2/6Q1/8/8/8/8/8 b - - 0 1"), 1, 2).pv.empty(), "stalemate");
    for (auto fen : {"6k1/8/8/8/8/8/8/B3K3 w - - 0 1", "7k/8/8/8/8/8/8/R3K3 w - - 100 51"})
        require(analyze(load(fen), 1, 2).depth == 0, "draw at root");
    pos = Position();
    for (int cycle = 0; cycle < 2; ++cycle)
        for (auto text : {"g1f3", "g8f6", "f3g1", "f6g8"})
            pos.makeMove<true>(*legal_move(pos, text));
    require(analyze(pos, 1, 2).depth == 0 && pos.isRepetition(), "threefold history");
    std::cout << "ok (" << eval_backend() << ")\n";
}
