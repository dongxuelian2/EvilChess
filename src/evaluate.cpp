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
int evaluate(const Position &pos) {
    auto [middle, ending, phase] = pos.totals();
    phase = std::min(24, phase);
    int score = (middle * phase + ending * (24 - phase)) / 24;
    score += pawn_score(pos.pieces(PieceType::PAWN, Color::WHITE).getBits(),
                        pos.pieces(PieceType::PAWN, Color::BLACK).getBits());
    score += 28 * ((pos.pieces(PieceType::BISHOP, Color::WHITE).count() >= 2) -
                   (pos.pieces(PieceType::BISHOP, Color::BLACK).count() >= 2));
    return (pos.sideToMove() == Color::WHITE ? score : -score) + 8;
}
}
