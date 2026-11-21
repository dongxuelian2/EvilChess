"""Optional paired-opening smoke match; requires python-chess."""
import argparse
from collections import Counter
import chess
import chess.engine


OPENINGS = ('e4 e5 Nf3 Nc6', 'd4 d5 c4 e6', 'e4 c5 Nf3 d6',
            'Nf3 d5 g3 Nf6', 'e4 e6 d4 d5', 'c4 e5 Nc3 Nf6')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('candidate')
    parser.add_argument('opponent')
    parser.add_argument('--depth', type=int, default=5)
    parser.add_argument('--opponent-depth', type=int, default=1)
    args = parser.parse_args()
    totals = Counter()
    with chess.engine.SimpleEngine.popen_uci(args.candidate) as candidate, \
         chess.engine.SimpleEngine.popen_uci(args.opponent) as opponent:
        for opening in OPENINGS:
            for side in [chess.WHITE, chess.BLACK]:
                board = chess.Board()
                game = object()
                for token in opening.split():
                    board.push_san(token)
                while not board.is_game_over(claim_draw=True) and board.ply() < 320:
                    player, depth = ((candidate, args.depth) if board.turn == side
                                     else (opponent, args.opponent_depth))
                    move = player.play(board, chess.engine.Limit(depth=depth), game=game).move
                    if move not in board.legal_moves:
                        raise ValueError(f'illegal move {move} from {board.fen()}')
                    board.push(move)
                outcome = board.outcome(claim_draw=True)
                label = ('unfinished' if not outcome else 'draw' if outcome.winner is None
                         else 'win' if outcome.winner == side else 'loss')
                totals[label] += 1
                print(opening, chess.COLOR_NAMES[side], label, board.ply(), flush=True)
    print(dict(totals))


if __name__ == '__main__':
    main()
