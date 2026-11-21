import queue
import subprocess
import sys
import threading


def main():
    with subprocess.Popen([sys.argv[1]], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                          text=True, bufsize=1) as proc:
        lines = queue.Queue()

        def reader():
            for line in proc.stdout:
                lines.put(line.strip())
            lines.put(None)

        threading.Thread(target=reader, daemon=True).start()

        def send(command):
            proc.stdin.write(command + '\n')
            proc.stdin.flush()

        def until(prefix):
            seen = []
            while True:
                line = lines.get(timeout=5)
                assert line is not None, (prefix, seen)
                seen.append(line)
                if line.startswith(prefix):
                    return seen

        try:
            send('uci')
            options = '\n'.join(until('uciok'))
            for name in ('Threads', 'PositionalEval', 'RefinedSearch', 'ExperimentalExtras'):
                assert 'name ' + name in options
            send('setoption name Threads value 4')
            send('ucinewgame')
            send('position fen r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1')
            evaluations = []
            for setting in ['true', 'false', 'true']:
                send('setoption name PositionalEval value ' + setting)
                send('eval')
                evaluations.append(until('info string static cp')[-1])
            assert evaluations[0] == evaluations[2] != evaluations[1]
            send('position startpos moves f2f3 e7e5 g2g4')
            for invalid in ['startpos moves e2e5', 'fen 8/8/8/8/8/8/8/8 w - - 0 1']:
                send('position ' + invalid)
                until('info string rejected')
            send('go depth 4')
            output = until('bestmove')
            assert output[-1] == 'bestmove d8h4' and any('score mate 1' in line for line in output)
            send('position startpos moves f2f3 e7e5 g2g4 d8h4')
            send('go depth 2')
            assert until('bestmove')[-1] == 'bestmove 0000'
            send('position startpos')
            for command in ['movetime 30', 'wtime 500 btime 500 winc 2 binc 2 movestogo 20', 'nodes 1000']:
                send('go ' + command)
                output = until('bestmove')
                assert output[-1] != 'bestmove 0000'
                if command.startswith('nodes'):
                    assert all(int(line.split(' nodes ')[1].split()[0]) <= 1000 for line in output[:-1])
            send('go infinite')
            until('info depth')
            send('isready')
            until('readyok')
            send('stop')
            until('bestmove')
        finally:
            send('quit')
            proc.wait(timeout=5)
        assert proc.returncode == 0


if __name__ == '__main__':
    main()
