#include "exchange.hpp"

namespace evil {
using namespace chess;
namespace {
int promotion_gain(Move move) {
    return move.typeOf() == Move::PROMOTION ? exchange_values[move.promotionType()] - exchange_values[0] : 0;
}
bool can_gain(Position &pos, Square target, int64_t threshold) {
    if (threshold <= 0)
        return true;
    PieceType victim = pos.at<PieceType>(target);
    if (victim == PieceType::KING)
        return false;
    int base = exchange_values[victim];
    bool last_rank = target.rank() == (pos.sideToMove() == Color::WHITE ? Rank::RANK_8 : Rank::RANK_1);
    if (base + (last_rank ? exchange_values[4] - exchange_values[0] : 0) < threshold ||
        !pos.isAttacked(target, pos.sideToMove()))
        return false;
    Movelist moves;
    movegen::legalmoves<movegen::MoveGenType::CAPTURE>(moves, pos);
    for (Move reply : moves) {
        int gain = base + promotion_gain(reply);
        if (reply.to() != target || gain < threshold)
            continue;
        pos.makeMove<true>(reply);
        bool succeeds = !can_gain(pos, target, gain - threshold + 1);
        pos.unmakeMove(reply);
        if (succeeds)
            return true;
    }
    return false;
}
}
bool exchange_ge(Position &pos, Move move, int threshold) {
    int gain = exchange_values[pos.getCapturing<PieceType>(move)] + promotion_gain(move);
    if (gain < threshold)
        return false;
    PieceType occupant =
        move.typeOf() == Move::PROMOTION ? move.promotionType() : pos.at<PieceType>(move.from());
    int rank = move.to().rank();
    if (occupant == PieceType::KING ||
        int64_t(gain) - threshold >=
            exchange_values[occupant] +
                ((rank == 0 || rank == 7) ? exchange_values[4] - exchange_values[0] : 0))
        return true;
    pos.makeMove<true>(move);
    bool result = !can_gain(pos, move.to(), int64_t(gain) - threshold + 1);
    pos.unmakeMove(move);
    return result;
}
}
