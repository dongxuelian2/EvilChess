# EvilChess

<p align="center">
  <img src="assets/what-evil.webp" alt="A deeply unimpressed catgirl asking what is so evil about chess" width="440">
</p>
<p align="center"><em>“What do you mean, train?”</em></p>

**NeuroChess:** A 155.7-million-parameter Transformer, carefully trained to understand the board.

**EvilChess:** *Have you considered simply calculating harder?*

EvilChess is an experimental chess-engine project and a deliberately contrary sibling to [NeuroChess](https://github.com/ddy314/NeuroChess). Where NeuroChess invests in learned representations, EvilChess explores explicit mathematics, search, algorithms, and unapologetically aggressive computation.

We are investigating the opposite end of the design space, not claiming that it will win. A weird idea that fails spectacularly is still a useful experiment. A weird idea that works is even funnier.

## Philosophy

- **Mathematics first, machinery second.** The theoretical work belongs in [chess-endgame-cgt](https://github.com/dongxuelian2/chess-endgame-cgt). We will let the research inform the engine rather than choose the algorithm in advance.
- **Zero training budget.** No machine-learning training pipeline. Explicit algorithms and direct computation take priority; existing pretrained components remain optional if an experiment genuinely calls for them.
- **All compute is fair game.** CPUs, GPUs, vector units, parallel systems, accelerators, intrinsics, and assembly are welcome. Silicon is meant to be used.
- **No sacred implementation.** The architecture may be elegant, grotesque, or both. A measurable result matters more than adherence to a favorite technique.
- **Extreme experiments encouraged.** Unconventional representations, unusual search regimes, exact subproblem solvers, and mathematically ambitious approaches are all on the table.
- **Keep the repository lean.** Retain working source, necessary build inputs, direct tests, and concise documentation when implementation begins. No administrative confetti.

## Build and play

EvilChess is a standalone classical C++20 UCI engine for standard chess. It needs no weights, network connection, opening book or tablebases. Build with CMake 3.20+ and a C++20 compiler; the protocol test uses Python 3 (standard library only). Use `-DBUILD_TESTING=OFF` for an engine-only build.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
./build/evilchess
```

Select the executable in a UCI GUI, or enter these lines interactively. `score cp` is from the side to move; `score mate` is in moves, not plies. `pv` gives the calculated continuation. `bestmove 0000` means there is no legal move.

```text
uci
setoption name Threads value 4
isready
position startpos moves f2f3 e7e5 g2g4
go depth 5
```

Here Black finds `d8h4`, mate in one. The engine accepts `position fen ... moves ...`, `ucinewgame`, `go depth`, `go nodes`, `go movetime`, game clocks and increments (`wtime/btime/winc/binc/movestogo`), `go infinite`, `stop` and `quit`. The nonstandard `eval` command prints the static score without searching. `Hash` is the total TT budget in MiB, split among active workers. Defaults: one thread, 16 MiB. Ponder, MultiPV, Chess960 and `searchmoves` are not implemented.

## What is under the hood?

The [Stockfish source layout](https://github.com/official-stockfish/Stockfish/tree/master/src) is an architectural reference, not a runtime dependency. The engine has its own search and evaluation. The board/legality layer uses the unmodified MIT-licensed [Disservin chess-library](https://github.com/Disservin/chess-library/tree/f18bea612c553fd331ddabe979a89f07eb577af9); the exact header and its license are in `third_party/chess-library/`.

| Layer | Implementation |
| --- | --- |
| Position | 64-bit bitboards, sliding attack lookups, legal move generation, incremental Zobrist keys, reversible make/unmake. Piece-square totals update on piece placement/removal, including special moves. |
| Evaluation | Tapered material and piece-square scores, bishop pair, passed and connected pawns, tempo. On SSE2 builds the pawn evaluator handles both sides in parallel; the portable scalar path computes the same score. |
| Search | Iterative-deepening negamax with alpha–beta/PVS, capture/promotion ordering, killer and history heuristics, TT bounds and mate-distance scores. Quiescence searches captures, all promotions and every legal evasion when in check. |
| Parallelism | Search last iteration's best root move first; workers then take remaining root moves and share an atomic alpha bound. Boards, TT shards, PVs and ordering state are private to workers. TT score reuse checks reversible path context; the shards live for one `go`. |
| Protocol | The UCI input loop stays responsive while the coordinator searches. Time/node limits and explicit stops return the last completed iteration or a legal fallback. Threefold and fifty-move draws are scored as claimed; only history supplied by the GUI can count toward repetition. |

## Reproduce a baseline

```sh
./build/evilchess perft 5                 # start position: 4865609
./build/evilchess bench 7 1               # fixed opening, middlegame and ending
./build/evilchess bench 7 4               # compare elapsed time AND nodes
python tests/strength.py ./build/evilchess ./build/evilchess  # optional: python-chess
```

`bench` reports the final completed depth, score, nodes, wall time, NPS and PV per position. Use `-DEVILCHESS_SIMD=OFF` for a scalar control, or `-DEVILCHESS_NATIVE=ON` for a host-specific binary. Do not distribute native builds as portable binaries. Parallel search can visit more nodes; more threads or vector instructions need not win on every CPU or position.

Tests include published perft counts, make/unmake and incremental state, scalar/SIMD equivalence, mate, stalemate, draw rules, a winning knight fork, and a live UCI subprocess. The optional match alternates colors across six openings and compares depth 5 against depth 1 by default. This checks that deeper search helps in actual games; it does not establish an Elo rating. No neural evaluation or speculative pruning (null move, LMR) is enabled in this reference baseline.

Local baseline on an Intel Core i7-14650HX, GCC 16.2.1, portable Release build, 16 MiB total hash: at depth 7, median summed search time over the three bench positions (five runs) was 260 ms for one scalar thread, 253 ms for one SSE2 thread and 185 ms for four SSE2 threads. All configurations returned the same three scores; the four-thread search visited more nodes. The small scalar/SSE2 difference overlaps run-to-run variation. The depth-5 side won all 12 games of the paired depth-1 control by checkmate.

---

*NeuroChess learned to think. EvilChess is asking whether thinking is strictly necessary.*
