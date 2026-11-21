"""Cross-check the optional Fathom build against python-chess on local 3–5 man data."""
import argparse
import random
import tempfile
from pathlib import Path
import chess
import chess.engine
import chess.syzygy


def sampled_positions():
    rng = random.Random(16377)
    for material in ('KPk', 'KBNk', 'KRkp', 'KPPkp', 'KBNkr'):
        produced = 0
        while produced < 20:
            board = chess.Board.empty()
            board.turn = bool(rng.getrandbits(1))
            for square, symbol in zip(rng.sample(range(64), len(material)), material):
                board.set_piece_at(square, chess.Piece.from_symbol(symbol))
            if board.is_valid() and not board.is_game_over():
                produced += 1
                yield board


def sign(wdl):
    return (wdl == 2) - (wdl == -2)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('engine')
    parser.add_argument('tables')
    args = parser.parse_args()
    with chess.syzygy.open_tablebase(args.tables) as oracle, chess.engine.SimpleEngine.popen_uci(args.engine) as engine:
        engine.configure({'SyzygyPath': args.tables})
        for board in sampled_positions():
            expected = sign(oracle.probe_wdl(board))
            answer = engine.analyse(board, chess.engine.Limit(depth=3))
            assert answer['tbhits'] == 1 and answer['depth'] == 0
            actual = answer['score'].pov(board.turn).score()
            assert actual == expected*20000, (board.fen(), actual, expected)
            board.push(answer['pv'][0])
            assert -sign(oracle.probe_wdl(board)) == expected
        for fen in ['7k/8/5K2/8/8/4Q3/8/8 w - - 99 51',
                    'r3k3/8/8/8/8/8/8/4K2R w Kq - 0 1']:
            board = chess.Board(fen)
            answer = engine.analyse(board, chess.engine.Limit(depth=2))
            if board.castling_rights:
                assert answer['depth'] > 0
            else:
                assert answer['tbhits'] and answer['score'].relative.score() == 0
        engine.configure({'SyzygyPath': '<empty>'})
        answer = engine.analyse(chess.Board('7k/8/5K2/8/8/4Q3/8/8 w - - 0 1'), chess.engine.Limit(depth=2))
        assert answer['depth'] > 0 and not answer.get('tbhits')
        with tempfile.TemporaryDirectory() as directory:
            (Path(directory)/'KQRvKR.rtbw').symlink_to((Path(args.tables)/'KQRvKR.rtbw').resolve())
            for name in ['KQvKR', 'KQRvK', 'KRvKR', 'KQvK', 'KRvK']:
                (Path(directory)/(name+'.rtbw')).symlink_to((Path(args.tables)/(name+'.rtbw')).resolve())
            engine.configure({'SyzygyPath':directory})
            board = chess.Board('8/8/6kQ/8/6Rr/K7/8/8 b - - 0 1')
            answer = engine.analyse(board,chess.engine.Limit(depth=3))
            assert answer['depth'] == 3 and answer['tbhits'] > 0 and answer['pv'][0] in board.legal_moves
    print('100 root decisions and clock, castling, disabled-path and WDL-only controls passed')


if __name__ == '__main__':
    main()
