#include "tablebase.hpp"
#include <tbprobe.h>

namespace evil::tablebase {
using namespace chess;
int configure(const std::string &path) { return tb_init(path.c_str()) ? int(TB_LARGEST) : 0; }
namespace {
int score(unsigned wdl) { return wdl == TB_WIN ? 20000 : wdl == TB_LOSS ? -20000 : 0; }
bool eligible(const Position &pos) {
    return TB_LARGEST && pos.occ().count() <= int(TB_LARGEST) && pos.castlingRights().isEmpty();
}
template <class Probe> unsigned dispatch(const Position &pos, Probe probe) {
    return probe(pos.us(Color::WHITE).getBits(), pos.us(Color::BLACK).getBits(),
                 pos.pieces(PieceType::KING).getBits(), pos.pieces(PieceType::QUEEN).getBits(),
                 pos.pieces(PieceType::ROOK).getBits(), pos.pieces(PieceType::BISHOP).getBits(),
                 pos.pieces(PieceType::KNIGHT).getBits(), pos.pieces(PieceType::PAWN).getBits(),
                 pos.halfMoveClock(), 0u,
                 pos.enpassantSq() == Square::NO_SQ ? 0u : unsigned(pos.enpassantSq().index()),
                 pos.sideToMove() == Color::WHITE);
}
}
std::optional<int> probe_wdl(const Position &pos) {
    if (pos.halfMoveClock() || !eligible(pos))
        return {};
    auto result = dispatch(pos, tb_probe_wdl);
    if (result == TB_RESULT_FAILED)
        return {};
    return score(result);
}
std::optional<std::pair<Move, int>> probe_root(const Position &pos, const Movelist &moves) {
    if (!eligible(pos))
        return {};
    auto result = dispatch(pos, [](auto... args) { return tb_probe_root(args..., nullptr); });
    if (result == TB_RESULT_FAILED || result == TB_RESULT_CHECKMATE || result == TB_RESULT_STALEMATE)
        return {};
    constexpr std::array<PieceType, 5> promotions{PieceType::NONE, PieceType::QUEEN, PieceType::ROOK,
                                                  PieceType::BISHOP, PieceType::KNIGHT};
    auto promoted = TB_GET_PROMOTES(result);
    if (promoted >= promotions.size())
        return {};
    for (Move move : moves) {
        if (unsigned(move.from().index()) != TB_GET_FROM(result) ||
            unsigned(move.to().index()) != TB_GET_TO(result) ||
            (move.typeOf() == Move::PROMOTION ? int(move.promotionType()) : int(PieceType::NONE)) !=
                int(promotions[promoted]))
            continue;
        int value = score(TB_GET_WDL(result));
        if (value > 0) {
            Position child = pos;
            child.makeMove<true>(move);
            if (child.isRepetitionFast() || (child.isHalfMoveDraw() && movegen::anylegalmoves(child)))
                return {};
        }
        return std::pair{move, value};
    }
    return {};
}
}
