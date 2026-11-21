#include "position.hpp"
#include <charconv>
#include <sstream>

namespace evil {
using namespace chess;

Position::Position() {
    auto occupied = occ();
    while (occupied) {
        Square square(occupied.pop());
        const auto &term = piece_terms(at(square), square);
        totals_.middle += term.middle;
        totals_.ending += term.ending;
        totals_.phase += term.phase;
    }
}

static bool number(const std::string &text, int minimum, int maximum) {
    int value{};
    auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    return error == std::errc{} && end == text.data() + text.size() && value >= minimum && value <= maximum;
}

bool Position::setFen(std::string_view fen) {
    std::istringstream input{std::string(fen)};
    std::string layout, turn, rights, ep, half, full, extra;
    if (!(input >> layout >> turn >> rights >> ep >> half >> full) || input >> extra ||
        (turn != "w" && turn != "b") || !number(half, 0, 150) || !number(full, 1, 32767))
        return false;
    std::array<char, 64> squares{};
    int rank = 7, file = 0, white = 0, black = 0, white_pawns = 0, black_pawns = 0;
    for (char token : layout) {
        if (token == '/') {
            if (file != 8 || rank == 0)
                return false;
            --rank;
            file = 0;
        } else if (token >= '1' && token <= '8') {
            file += token - '0';
            if (file > 8)
                return false;
        } else {
            if (file >= 8 || std::string_view("prnbqkPRNBQK").find(token) == std::string_view::npos)
                return false;
            if ((rank == 0 || rank == 7) && (token == 'p' || token == 'P'))
                return false;
            squares[rank * 8 + file++] = token;
            (token < 'a' ? white : black)++;
            white_pawns += token == 'P';
            black_pawns += token == 'p';
        }
    }
    if (rank != 0 || file != 8 || white > 16 || black > 16 || white_pawns > 8 || black_pawns > 8 ||
        std::count(layout.begin(), layout.end(), 'K') != 1 ||
        std::count(layout.begin(), layout.end(), 'k') != 1)
        return false;
    if (rights != "-")
        for (char token : rights) {
            auto index = std::string_view("KQkq").find(token);
            if (index == std::string_view::npos || std::count(rights.begin(), rights.end(), token) != 1 ||
                squares[index < 2 ? 4 : 60] != (index < 2 ? 'K' : 'k') ||
                squares[std::array{7, 0, 63, 56}[index]] != (index < 2 ? 'R' : 'r'))
                return false;
        }
    if (ep != "-") {
        if (ep.size() != 2 || ep[0] < 'a' || ep[0] > 'h' || ep[1] != (turn == "w" ? '6' : '3'))
            return false;
        int target = (ep[1] - '1') * 8 + ep[0] - 'a', step = turn == "w" ? 8 : -8;
        if (squares[target] || squares[target + step] || squares[target - step] != (turn == "w" ? 'p' : 'P'))
            return false;
    }
    Position candidate;
    candidate.totals_ = {};
    if (!candidate.Board::setFen(layout + " " + turn + " " + rights + " " + ep + " " + half + " " + full) ||
        candidate.isAttacked(candidate.kingSq(~candidate.sideToMove()), candidate.sideToMove()))
        return false;
    *this = std::move(candidate);
    return true;
}

void Position::placePiece(Piece piece, Square square) {
    Board::placePiece(piece, square);
    const auto &term = piece_terms(piece, square);
    totals_.middle += term.middle;
    totals_.ending += term.ending;
    totals_.phase += term.phase;
}
void Position::removePiece(Piece piece, Square square) {
    Board::removePiece(piece, square);
    const auto &term = piece_terms(piece, square);
    totals_.middle -= term.middle;
    totals_.ending -= term.ending;
    totals_.phase -= term.phase;
}
std::optional<Move> legal_move(const Position &pos, std::string_view text) {
    Movelist moves;
    movegen::legalmoves(moves, pos);
    for (Move move : moves)
        if (uci::moveToUci(move) == text)
            return move;
    return {};
}
uint64_t perft(Position &pos, int depth) {
    if (!depth)
        return 1;
    Movelist moves;
    movegen::legalmoves(moves, pos);
    if (depth == 1)
        return moves.size();
    uint64_t nodes = 0;
    for (Move move : moves) {
        pos.makeMove<true>(move);
        nodes += perft(pos, depth - 1);
        pos.unmakeMove(move);
    }
    return nodes;
}
}
