"""Timed, color-reversed UCI matches. Requires python-chess; no engine downloads."""
import argparse
import collections
import concurrent.futures
import datetime
import math
from pathlib import Path
import time

import chess
import chess.engine
import chess.pgn


OPENINGS = {
    'standard': (
        'e4 e5 Nf3 Nc6 Bb5 a6', 'd4 d5 c4 e6 Nc3 Nf6', 'e4 c5 Nf3 d6 d4 cxd4',
        'Nf3 d5 g3 Nf6 Bg2 e6', 'e4 e6 d4 d5 Nc3 Nf6', 'c4 e5 Nc3 Nf6 g3 d5',
        'd4 Nf6 c4 g6 Nc3 Bg7', 'e4 c6 d4 d5 Nc3 dxe4', 'e4 e5 Nf3 Nf6 Nxe5 d6',
        'd4 Nf6 c4 e6 Nc3 Bb4', 'e4 e5 Nf3 Nc6 Bc4 Bc5', 'd4 d5 c4 c6 Nf3 Nf6'),
    'alternative': (
        'e4 c5 Nc3 Nc6 f4 g6', 'd4 Nf6 Nf3 g6 Bf4 Bg7', 'e4 e5 Nf3 Nc6 d4 exd4',
        'd4 d5 Nf3 Nf6 e3 e6', 'e4 d6 d4 Nf6 Nc3 g6', 'c4 c5 Nf3 Nf6 Nc3 Nc6',
        'e4 e6 d4 d5 Nd2 c5', 'd4 Nf6 c4 c5 d5 e6', 'e4 c6 d4 d5 e5 Bf5',
        'e4 Nf6 e5 Nd5 d4 d6', 'Nf3 c5 g3 Nc6 Bg2 g6', 'd4 d5 c4 dxc4 Nf3 Nf6'),
}


def play_pair(args, index, cpu):
    prefix = ['taskset', '-c', str(cpu)] if cpu is not None else []
    with chess.engine.SimpleEngine.popen_uci(prefix + [str(args.candidate.resolve())]) as candidate, \
         chess.engine.SimpleEngine.popen_uci(prefix + [str(args.opponent.resolve())]) as opponent:
        for engine in [candidate, opponent]:
            engine.configure({key: value for key, value in
                              [('Threads', 1), ('Hash', 16), ('OwnBook', False)]
                              if key in engine.options})
        if args.elo:
            opponent.configure({'UCI_LimitStrength': True, 'UCI_Elo': args.elo})
        for white in (True, False):
            board = chess.Board()
            for token in OPENINGS[args.openings][index].split():
                board.push_san(token)
            game_id = object()
            for engine in (candidate, opponent):
                engine.analyse(chess.Board(), chess.engine.Limit(depth=1), game=game_id)
            clocks = [args.seconds, args.seconds]
            while not (outcome := board.outcome(claim_draw=True)):
                side = board.turn
                engine = candidate if side == white else opponent
                limit = chess.engine.Limit(white_clock=clocks[True], black_clock=clocks[False],
                                           white_inc=args.increment, black_inc=args.increment)
                started = time.monotonic()
                reply = engine.play(board, limit, game=game_id)
                clocks[side] -= time.monotonic() - started
                if clocks[side] <= 0:
                    result = ('1/2-1/2' if board.has_insufficient_material(not side) else
                              '0-1' if side else '1-0')
                    reason = 'time forfeit'
                    break
                if reply.move not in board.legal_moves:
                    raise ValueError(f'illegal UCI move {reply.move} at {board.fen()}')
                board.push(reply.move)
                clocks[side] += args.increment
            else:
                result, reason = outcome.result(), outcome.termination.name
            game = chess.pgn.Game.from_board(board)
            names = [opponent.id['name'] + (f' @ {args.elo}' if args.elo else ''),
                     candidate.id['name'] + ' (candidate)']
            game.headers.update(Event='EvilChess paired gauntlet', Round=str(index + 1),
                                Date=datetime.date.today().strftime('%Y.%m.%d'),
                                White=names[white], Black=names[not white], Result=result,
                                TimeControl=f'{args.seconds:g}+{args.increment:g}', Termination=reason)
            label = 'draw' if result == '1/2-1/2' else 'win' if (result == '1-0') == white else 'loss'
            yield game, label


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for field in ('candidate', 'opponent', 'pgn'):
        parser.add_argument(field, type=Path)
    parser.add_argument('--elo', type=int, help='Enable opponent UCI_LimitStrength at this setting')
    parser.add_argument('--openings', choices=OPENINGS, default='standard')
    parser.add_argument('--seconds', type=float, default=5)
    parser.add_argument('--increment', type=float, default=.05)
    parser.add_argument('--cpus', type=int, nargs='+', help='One simultaneous pair per listed Linux CPU')
    args = parser.parse_args()
    cpus = args.cpus or [None]
    if (not math.isfinite(args.seconds) or args.seconds <= 0 or
            not math.isfinite(args.increment) or args.increment < 0):
        parser.error('require finite positive clock and finite nonnegative increment')
    if len(set(cpus)) != len(cpus) or any(cpu is not None and cpu < 0 for cpu in cpus):
        parser.error('require distinct nonnegative CPU indices')
    if args.elo is not None and args.elo <= 0:
        parser.error('require positive Elo when supplied')
    totals = collections.Counter()

    def lane(lane_id):
        for index in range(lane_id, len(OPENINGS[args.openings]), len(cpus)):
            yield from play_pair(args, index, cpus[lane_id])

    with args.pgn.open('x') as stream, concurrent.futures.ThreadPoolExecutor(len(cpus)) as pool:
        futures = [pool.submit(list, lane(index)) for index in range(len(cpus))]
        for future in concurrent.futures.as_completed(futures):
            for game, label in future.result():
                print(game, file=stream, end='\n\n', flush=True)
                totals[label] += 1
                print(game.headers['Round'], label, game.headers['Termination'], flush=True)
    print(dict(totals))


if __name__ == '__main__':
    main()
