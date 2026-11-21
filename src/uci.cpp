#include "search.hpp"
#ifdef EVILCHESS_SYZYGY
#include "tablebase.hpp"
#endif
#include <charconv>
#include <iostream>
#include <sstream>
#include <syncstream>
#include <thread>

namespace evil {
using namespace chess;
namespace {
void send(const std::string &line) { std::osyncstream(std::cout) << line << std::endl; }
bool integer(const std::string &token, int &value) {
    auto [end, error] = std::from_chars(token.data(), token.data() + token.size(), value);
    return error == std::errc{} && end == token.data() + token.size() && value >= 0;
}
std::string info(const Result &result) {
    std::ostringstream out;
    out << "info depth " << result.depth << " score ";
    if (std::abs(result.score) >= Mate - MaxPly)
        out << "mate " << (result.score < 0 ? -1 : 1) * ((Mate - std::abs(result.score) + 1) / 2);
    else
        out << "cp " << result.score;
    auto ms = result.elapsed.count();
    out << " nodes " << result.nodes << " time " << ms << " nps "
        << result.nodes * 1000 / std::max<int64_t>(1, ms);
    if (result.tb_hits)
        out << " tbhits " << result.tb_hits;
    if (!result.pv.empty())
        out << " pv";
    for (Move move : result.pv)
        out << ' ' << uci::moveToUci(move);
    return out.str();
}
bool position(std::istringstream &input, Position &current) {
    Position next;
    std::string token;
    input >> token;
    if (token == "fen") {
        std::string fen;
        for (int field = 0; field < 6; ++field) {
            if (!(input >> token))
                return false;
            fen += token + " ";
        }
        if (!next.setFen(fen))
            return false;
    } else if (token != "startpos")
        return false;
    if (input >> token) {
        if (token != "moves")
            return false;
        while (input >> token) {
            auto move = legal_move(next, token);
            if (!move)
                return false;
            next.makeMove<true>(*move);
        }
    }
    current = std::move(next);
    return true;
}
class Session {
    Position board;
    Limits options;
    SearchMemory memory;
    std::atomic_bool stop{false};
    std::jthread task;
    void finish() {
        stop.store(true);
        stop.notify_all();
        if (task.joinable())
            task.join();
    }
    void go(std::istringstream &input) {
        Limits limits = options;
        bool infinite = false;
        int remaining = -1, increment = 0, moves_left = 30, movetime = -1;
        bool white = board.sideToMove() == Color::WHITE;
        std::string token, argument;
        while (input >> token) {
            if (token == "infinite") {
                infinite = true;
                continue;
            }
            int value;
            if (!(input >> argument) || !integer(argument, value)) {
                send("info string invalid go argument");
                return;
            }
            if (token == "depth")
                limits.depth = std::clamp(value, 1, MaxPly - 2);
            else if (token == "nodes")
                limits.nodes = std::max(1, value);
            else if (token == "movetime")
                movetime = value;
            else if (token == "movestogo")
                moves_left = std::max(1, value);
            else if (token == "wtime" || token == "btime") {
                if ((token == "wtime") == white)
                    remaining = value;
            } else if (token == "winc" || token == "binc") {
                if ((token == "winc") == white)
                    increment = value;
            } else {
                send("info string unsupported go argument: " + token);
                return;
            }
        }
        if (!infinite) {
            if (movetime >= 0)
                limits.time = std::chrono::milliseconds(std::max(1, movetime));
            else if (remaining >= 0) {
                int usable = std::max(1, remaining - std::min(50, remaining / 10));
                limits.time = std::chrono::milliseconds(
                    std::clamp<int64_t>(usable / moves_left + int64_t(increment) * 3 / 4, 1, usable));
                if (limits.refined) {
                    limits.soft_time = limits.time;
                    limits.time = std::min(std::chrono::milliseconds(usable), 3 * limits.soft_time);
                }
            }
        }
        stop.store(false);
        task = std::jthread([this, root = board, limits, infinite] {
            try {
                auto result =
                    search(root, limits, stop, [](const Result &update) { send(info(update)); }, &memory);
                if (infinite)
                    stop.wait(false);
                send("bestmove " +
                     (result.pv.empty() ? std::string("0000") : uci::moveToUci(result.pv.front())));
            } catch (const std::exception &error) {
                send(std::string("info string search failed: ") + error.what());
                Movelist moves;
                movegen::legalmoves(moves, root);
                send("bestmove " + (moves.empty() ? std::string("0000") : uci::moveToUci(moves[0])));
            }
        });
    }

  public:
    ~Session() { finish(); }
    void loop() {
        for (std::string line; std::getline(std::cin, line);) {
            std::istringstream input(line);
            std::string command;
            input >> command;
            if (command == "uci") {
                send("id name EvilChess 0.2\nid author EvilChess contributors\n"
#ifdef EVILCHESS_SYZYGY
                     "option name SyzygyPath type string default <empty>\n"
#endif
                     "option name Threads type spin "
                     "default 1 min 1 max 64\noption name Hash type spin default 16 min 1 max 512\n"
                     "option name SEE type check default true\noption name NullMove type check default true\n"
                     "option name LMR type check default true\noption name RefinedSearch type check default "
                     "true\n"
                     "option name PositionalEval type check default true\noption name TacticalProbes type "
                     "check default false\n"
                     "option name WarmOrdering type check default false\noption name ExperimentalExtras "
                     "type check default false\nuciok");
            } else if (command == "isready")
                send("readyok");
            else if (command == "quit")
                break;
            else if (command == "stop")
                finish();
            else if (command == "go") {
                finish();
                go(input);
            } else if (command == "ucinewgame") {
                finish();
                board = Position();
                memory = {};
            } else if (command == "position") {
                finish();
                if (!position(input, board))
                    send("info string rejected position");
            } else if (command == "setoption") {
                finish();
                std::string label, name, field, arg;
                memory = {};
                int value;
                if (input >> label >> name >> field && label == "name" && field == "value") {
#ifdef EVILCHESS_SYZYGY
                    if (name == "SyzygyPath") {
                        std::getline(input >> std::ws, arg);
                        int largest = tablebase::configure(arg == "<empty>" ? "" : arg);
                        options.tablebases = largest > 0;
                        send("info string Syzygy max pieces " + std::to_string(largest));
                        continue;
                    }
#endif
                    if (!(input >> arg))
                        continue;
                    if (arg == "true" || arg == "false") {
                        if (name == "SEE")
                            options.see = arg == "true";
                        if (name == "NullMove")
                            options.null_move = arg == "true";
                        if (name == "LMR")
                            options.lmr = arg == "true";
                        if (name == "RefinedSearch")
                            options.refined = arg == "true";
                        if (name == "PositionalEval")
                            options.positional = arg == "true";
                        if (name == "WarmOrdering")
                            options.warm_ordering = arg == "true";
                        if (name == "TacticalProbes")
                            options.tactical_probes = arg == "true";
                        if (name == "ExperimentalExtras")
                            options.experimental = arg == "true";
                    } else if (!integer(arg, value))
                        continue;
                    else if (name == "Threads")
                        options.threads = std::clamp(value, 1, 64);
                    else if (name == "Hash")
                        options.hash_mb = std::clamp(value, 1, 512);
                }
            } else if (command == "eval")
                send("info string static cp " +
                     std::to_string(evaluate(board, options.positional, options.experimental)) + " backend " +
                     eval_backend());
        }
    }
};
}
}
int main(int argc, char **argv) {
    using namespace evil;
    if (argc == 1) {
        Session{}.loop();
        return 0;
    }
    int depth, threads = 1;
    if ((argc == 3 || argc == 4) && integer(argv[2], depth)) {
        if (std::string_view(argv[1]) == "perft" && depth <= 9) {
            Position pos;
            if (argc == 4 && !pos.setFen(argv[3]))
                return 2;
            std::cout << perft(pos, depth) << '\n';
            return 0;
        }
        if (std::string_view(argv[1]) == "bench" && depth >= 1 && depth < MaxPly - 1 &&
            (argc == 3 || integer(argv[3], threads)) && threads >= 1 && threads <= 64) {
            Limits limits;
            limits.depth = depth;
            limits.threads = threads;
            std::atomic_bool stop{false};
            std::cout << "backend " << eval_backend() << " threads " << threads << '\n';
            for (auto fen :
                 {std::string(chess::constants::STARTPOS),
                  std::string("r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1"),
                  std::string("8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1")}) {
                Position pos;
                if (!pos.setFen(fen))
                    return 1;
                std::cout << info(search(pos, limits, stop)) << '\n';
            }
            return 0;
        }
    }
    std::cerr << "Usage: evilchess [perft depth [\"fen\"] | bench depth [threads]]\n";
    return 2;
}
