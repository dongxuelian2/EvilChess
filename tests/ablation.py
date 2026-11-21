"""Fixed-depth search work and decision differences (requires python-chess)."""
import argparse
import itertools
import chess
import chess.engine

POSITIONS = (
    chess.STARTING_FEN,
    'r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1',
    '8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1',
    '2q3k1/8/8/3N4/8/8/8/R3K3 w - - 0 1',
    '7k/8/5K2/8/8/4Q3/8/8 w - - 0 1',
    '8/8/8/8/3k4/3p4/3K4/8 w - - 0 1',
)


def run(engine, depth):
    flags = ('SEE', 'NullMove', 'LMR')
    reference = {}
    print('see null lmr nodes ms changed score_differences lost_on_rescore')
    for switches in itertools.product((False, True), repeat=3):
        settings = dict(zip(flags, switches))
        nodes = elapsed = changes = discrepancies = losses = 0
        for fen in POSITIONS:
            board = chess.Board(fen)
            info = engine.analyse(board, chess.engine.Limit(depth=depth), options=settings)
            nodes += info['nodes']
            elapsed += round(info['time']*1000)
            move, score = info['pv'][0], info['score']
            ref_move, ref_score = reference.setdefault(fen, (move, score))
            discrepancies += score != ref_score
            if ref_move != move:
                changes += 1
                scores = []
                for candidate in (ref_move, move):
                    board.push(candidate)
                    child = engine.analyse(board, chess.engine.Limit(depth=depth-1),
                                           options=dict.fromkeys(flags, False))
                    scores.append(child['score'].pov(not board.turn))
                    board.pop()
                losses += scores[1] < scores[0]
        print(*map(int, switches), nodes, elapsed, changes, discrepancies, losses, flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('engine')
    parser.add_argument('--depth', type=int, default=7)
    args = parser.parse_args()
    if args.depth < 2:
        parser.error('use depth >= 2 for child rescoring')
    with chess.engine.SimpleEngine.popen_uci(args.engine) as engine:
        engine.configure({'RefinedSearch': False, 'PositionalEval': False, 'ExperimentalExtras': False})
        run(engine, args.depth)
