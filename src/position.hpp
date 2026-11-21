#pragma once
#include <array>
#include <chess.hpp>
#include <optional>

namespace evil {
struct Terms {
    int middle{}, ending{}, phase{};
};
const Terms &piece_terms(chess::Piece piece, chess::Square square);

class Position final : public chess::Board {
  public:
    Position();
    bool setFen(std::string_view fen) override;
    const Terms &totals() const { return totals_; }

  private:
    Terms totals_{};
    void placePiece(chess::Piece piece, chess::Square square) override;
    void removePiece(chess::Piece piece, chess::Square square) override;
};
std::optional<chess::Move> legal_move(const Position &pos, std::string_view text);
uint64_t perft(Position &pos, int depth);
int evaluate(const Position &pos, bool positional = true, bool experimental = false);
int pawn_score_scalar(uint64_t white, uint64_t black);
int pawn_score(uint64_t white, uint64_t black);
const char *eval_backend();
}
