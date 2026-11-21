#include "position.hpp"
#include <bit>
#if EVILCHESS_SIMD && defined(__SSE2__)
#include <emmintrin.h>
#endif

namespace evil {
using namespace chess;
const Terms &piece_terms(Piece piece, Square square) {
    static const auto table = [] {
        std::array<std::array<Terms, 64>, 12> result{};
        constexpr std::array mg{100, 325, 340, 500, 950, 0}, eg{120, 305, 325, 525, 925, 0},
            phase{0, 1, 1, 2, 4, 0};
        for (int code = 0; code < 12; ++code)
            for (int index = 0; index < 64; ++index) {
                int type = code % 6, sign = code < 6 ? 1 : -1, rank = code < 6 ? index / 8 : 7 - index / 8,
                    file = index % 8;
                int center = 14 - std::abs(2 * file - 7) - std::abs(2 * rank - 7);
                int middle = mg[type], ending = eg[type];
                switch (type) {
                case 0:
                    middle += rank * 4 + center * 2;
                    ending += rank * rank * 2;
                    break;
                case 1:
                    middle += 5 * center - 14 * (rank == 0);
                    ending += 3 * center;
                    break;
                case 2:
                    middle += 3 * center - 10 * (rank == 0);
                    ending += 2 * center;
                    break;
                case 3:
                    middle += 18 * (rank == 6);
                    ending += center;
                    break;
                case 4:
                    middle += center - 4 * rank;
                    ending += 2 * center;
                    break;
                case 5:
                    middle += 24 * (rank == 0 && (file <= 2 || file >= 6)) - 12 * rank - 2 * center;
                    ending += 5 * center;
                    break;
                }
                result[code][index] = {sign * middle, sign * ending, phase[type]};
            }
        return result;
    }();
    return table[piece][square.index()];
}

constexpr uint64_t FileA = 0x0101010101010101ULL, FileH = FileA << 7;
static int scalar_side(uint64_t pawns, uint64_t opponents) {
    auto ahead = opponents >> 8;
    ahead |= ahead >> 8;
    ahead |= ahead >> 16;
    ahead |= ahead >> 32;
    auto passed = pawns & ~(ahead | ((ahead & ~FileH) << 1) | ((ahead & ~FileA) >> 1));
    return 18 * std::popcount(passed) + 25 * std::popcount(passed & 0xffff000000000000ULL) +
           8 * std::popcount(pawns & ((pawns & ~FileH) << 1));
}
static uint64_t flip_ranks(uint64_t bits) {
#if defined(__GNUC__) || defined(__clang__)
    return __builtin_bswap64(bits);
#else
    uint64_t result = 0;
    for (int rank = 0; rank < 8; ++rank) {
        result = (result << 8) | (bits & 255);
        bits >>= 8;
    }
    return result;
#endif
}
int pawn_score_scalar(uint64_t white, uint64_t black) {
    return scalar_side(white, black) - scalar_side(flip_ranks(black), flip_ranks(white));
}
int pawn_score(uint64_t white, uint64_t black) {
#if EVILCHESS_SIMD && defined(__SSE2__)
    auto pawns = _mm_set_epi64x(flip_ranks(black), white);
    auto enemy = _mm_set_epi64x(flip_ranks(white), black);
    auto ahead = _mm_srli_epi64(enemy, 8);
    ahead = _mm_or_si128(ahead, _mm_srli_epi64(ahead, 8));
    ahead = _mm_or_si128(ahead, _mm_srli_epi64(ahead, 16));
    ahead = _mm_or_si128(ahead, _mm_srli_epi64(ahead, 32));
    auto left = [](__m128i bits) {
        return _mm_slli_epi64(_mm_andnot_si128(_mm_set1_epi64x(FileH), bits), 1);
    };
    auto right = _mm_srli_epi64(_mm_andnot_si128(_mm_set1_epi64x(FileA), ahead), 1);
    uint64_t passed[2], pairs[2];
    _mm_storeu_si128(reinterpret_cast<__m128i *>(passed),
                     _mm_andnot_si128(_mm_or_si128(ahead, _mm_or_si128(left(ahead), right)), pawns));
    _mm_storeu_si128(reinterpret_cast<__m128i *>(pairs), _mm_and_si128(pawns, left(pawns)));
    return 18 * (std::popcount(passed[0]) - std::popcount(passed[1])) +
           25 * (std::popcount(passed[0] >> 48) - std::popcount(passed[1] >> 48)) +
           8 * (std::popcount(pairs[0]) - std::popcount(pairs[1]));
#else
    return pawn_score_scalar(white, black);
#endif
}
const char *eval_backend() {
#if EVILCHESS_SIMD && defined(__SSE2__)
    return "SSE2";
#else
    return "scalar";
#endif
}
namespace {
uint64_t pawn_attacks(Color side, uint64_t pawns) {
    return side == Color::WHITE ? ((pawns & ~FileA) << 7) | ((pawns & ~FileH) << 9)
                                : ((pawns & ~FileA) >> 9) | ((pawns & ~FileH) >> 7);
}
int king_distance(Square from, Square to) {
    return std::max(std::abs(int(from.file()) - int(to.file())), std::abs(int(from.rank()) - int(to.rank())));
}
struct PawnEntry {
    std::array<uint64_t, 2> pawns{}, advanced{};
    std::array<Terms, 2> terms{};
    int score{};
};
const PawnEntry &pawn_features(const Position &pos) {
    static thread_local std::array<PawnEntry, 4096> cache{};
    std::array<uint64_t, 2> pair{pos.pieces(PieceType::PAWN, Color::WHITE).getBits(),
                                 pos.pieces(PieceType::PAWN, Color::BLACK).getBits()};
    uint64_t hash = (pair[0] ^ std::rotl(pair[1], 23)) * 0x9e3779b97f4a7c15ULL;
    auto &entry = cache[hash >> 52];
    if (entry.pawns == pair)
        return entry;
    entry = {};
    entry.pawns = pair;
    entry.score = pawn_score(pair[0], pair[1]);
    for (Color side : {Color::WHITE, Color::BLACK}) {
        uint64_t pawns = pair[side], enemies = pair[~side], remaining = pawns;
        auto &term = entry.terms[side];
        while (remaining) {
            int index = std::countr_zero(remaining);
            remaining &= remaining - 1;
            auto file = FileA << (index % 8);
            auto neighbors = ((file & ~FileA) >> 1) | ((file & ~FileH) << 1);
            if (!(neighbors & pawns)) {
                term.middle -= 12;
                term.ending -= 9;
            }
            int rank = side == Color::WHITE ? index / 8 : 7 - index / 8;
            uint64_t ahead =
                side == Color::WHITE ? (~0ULL << ((index / 8 + 1) * 8)) : ((1ULL << ((index / 8) * 8)) - 1);
            if (file & ahead & pawns) {
                term.middle -= 12;
                term.ending -= 20;
            } else if (rank >= 3 && !((file | neighbors) & ahead & enemies))
                entry.advanced[side] |= 1ULL << index;
        }
    }
    return entry;
}
Terms activity(const Position &pos, Color side, const PawnEntry &structure, bool experimental) {
    Terms result = structure.terms[side];
    auto pawns = pos.pieces(PieceType::PAWN, side).getBits();
    auto enemies = pos.pieces(PieceType::PAWN, ~side).getBits();
    auto enemy_attacks = pawn_attacks(~side, enemies);
    auto safe = ~(enemy_attacks | pos.us(side).getBits());
    Square king = pos.kingSq(side), target = pos.kingSq(~side);
    auto zone = attacks::king(target).getBits();
    auto occupied = pos.occ();
    int attackers = 0, pressure = 0;
    constexpr std::array weights{0, 5, 4, 3, 1};
    constexpr std::array typical{0, 4, 6, 7, 12};
    for (PieceType type : {PieceType::KNIGHT, PieceType::BISHOP, PieceType::ROOK, PieceType::QUEEN}) {
        auto pieces = pos.pieces(type, side);
        while (pieces) {
            Square square(pieces.pop());
            auto reach = (type == PieceType::KNIGHT   ? attacks::knight(square)
                          : type == PieceType::BISHOP ? attacks::bishop(square, occupied)
                          : type == PieceType::ROOK   ? attacks::rook(square, occupied)
                                                      : attacks::queen(square, occupied))
                             .getBits();
            int mobility = std::popcount(reach & safe) - typical[type];
            result.middle += weights[type] * mobility;
            result.ending += (type == PieceType::ROOK ? 4 : weights[type]) * mobility;
            if (reach & zone) {
                ++attackers;
                pressure += std::popcount(reach & zone) * (type == PieceType::QUEEN  ? 4
                                                           : type == PieceType::ROOK ? 3
                                                                                     : 2);
            }
            if (type == PieceType::ROOK) {
                auto file = FileA << square.file();
                result.middle += (file & pawns) ? 0 : (file & enemies) ? 15 : 29;
            }
            if (experimental && (type == PieceType::KNIGHT || type == PieceType::BISHOP)) {
                auto bit = 1ULL << square.index();
                int rank = side == Color::WHITE ? int(square.rank()) : 7 - square.rank();
                if (rank >= 3 && rank <= 5 && (pawn_attacks(side, pawns) & bit) && !(enemy_attacks & bit)) {
                    auto span = (side == Color::WHITE ? ~0ULL << (8 * (square.rank() + 1))
                                                      : (1ULL << (8 * square.rank())) - 1);
                    auto file = FileA << square.file();
                    auto adjacent = ((file & ~FileA) >> 1) | ((file & ~FileH) << 1);
                    if (!(enemies & span & adjacent))
                        result.middle += type == PieceType::KNIGHT ? 24 : 12;
                }
            }
        }
    }
    if (attackers >= 2)
        result.middle += std::min(155, pressure * (attackers + 1));
    auto front = side == Color::WHITE ? pawns >> 8 : pawns << 8;
    result.middle += 12 * std::popcount((attacks::king(king).getBits() | (1ULL << king.index())) & front &
                                        (side == Color::WHITE ? 0xffffULL : 0xffff000000000000ULL));
    auto friendly_attacks = pawn_attacks(side, pawns);
    result.middle += 20 * std::popcount(friendly_attacks & pos.us(~side).getBits() & ~enemies);
    auto passed = structure.advanced[side];
    while (passed) {
        Square square(std::countr_zero(passed));
        passed &= passed - 1;
        int rank = side == Color::WHITE ? int(square.rank()) : 7 - square.rank();
        Square push(square.index() + (side == Color::WHITE ? 8 : -8));
        result.ending += (rank - 2) * (rank - 2) * 4 +
                         (rank - 2) * (king_distance(target, push) - king_distance(king, push)) * 3;
        if (pos.at(push) != Piece::NONE)
            result.ending -= 5 * (rank - 2);
    }
    return result;
}
int endgame_adjustment(const Position &pos, int score) {
    Color ahead = score >= 0 ? Color::WHITE : Color::BLACK;
    Color behind = ~ahead;
    if (pos.us(behind).count() == 1 &&
        (pos.pieces(PieceType::ROOK, ahead) || pos.pieces(PieceType::QUEEN, ahead) ||
         (pos.pieces(PieceType::BISHOP, ahead) && pos.pieces(PieceType::KNIGHT, ahead)) ||
         pos.pieces(PieceType::BISHOP, ahead).count() >= 2)) {
        auto king = pos.kingSq(behind);
        int edge = std::max(std::abs(2 * king.file() - 7), std::abs(2 * king.rank() - 7));
        int bonus = 9 * edge + 12 * (7 - king_distance(king, pos.kingSq(ahead)));
        if (pos.occ().count() == 4 && pos.pieces(PieceType::KNIGHT, ahead) &&
            pos.pieces(PieceType::BISHOP, ahead)) {
            auto bishop = pos.pieces(PieceType::BISHOP, ahead);
            bool light_pair = (bishop.getBits() & 0x55aa55aa55aa55aaULL) != 0;
            int corner = light_pair ? 7 : 0;
            bonus += 28 * (7 - std::min(king_distance(king, Square(corner)),
                                        king_distance(king, Square(63 - corner))));
        }
        return score + (ahead == Color::WHITE ? bonus : -bonus);
    }
    if (pos.pieces(PieceType::BISHOP, Color::WHITE).count() == 1 &&
        pos.pieces(PieceType::BISHOP, Color::BLACK).count() == 1 &&
        pos.pieces(PieceType::BISHOP).count() + pos.pieces(PieceType::PAWN).count() + 2 ==
            pos.occ().count() &&
        std::popcount(pos.pieces(PieceType::BISHOP).getBits() & 0x55aa55aa55aa55aaULL) == 1)
        return score * 3 / 4;
    return score;
}
}
int evaluate(const Position &pos, bool positional, bool experimental) {
    auto [middle, ending, phase] = pos.totals();
    phase = std::min(24, phase);
    int structure_score;
    if (positional) {
        auto &structure = pawn_features(pos);
        auto white = activity(pos, Color::WHITE, structure, experimental),
             black = activity(pos, Color::BLACK, structure, experimental);
        middle += white.middle - black.middle;
        ending += white.ending - black.ending;
        structure_score = structure.score;
    } else
        structure_score = pawn_score(pos.pieces(PieceType::PAWN, Color::WHITE).getBits(),
                                     pos.pieces(PieceType::PAWN, Color::BLACK).getBits());
    int score = (middle * phase + ending * (24 - phase)) / 24;
    score += structure_score;
    score += 28 * ((pos.pieces(PieceType::BISHOP, Color::WHITE).count() >= 2) -
                   (pos.pieces(PieceType::BISHOP, Color::BLACK).count() >= 2));
    if (positional && experimental && phase <= 6)
        score = endgame_adjustment(pos, score);
    return (pos.sideToMove() == Color::WHITE ? score : -score) + 8;
}
}
