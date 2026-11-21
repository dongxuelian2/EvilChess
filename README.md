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
| Search | Iterative-deepening negamax with alpha–beta/PVS, capture/promotion ordering, killer and history heuristics, TT bounds and mate-distance scores. Quiescence includes promotions and every legal evasion when in check. |
| Parallelism | Search last iteration's best root move first; workers then take remaining root moves and share an atomic alpha bound. Boards, TT shards, PVs and ordering state are private to workers. TT score reuse checks the search generation and reversible path context. |
| Protocol | The UCI input loop stays responsive while the coordinator searches. Time/node limits and explicit stops return the last completed iteration or a legal fallback. Threefold and fifty-move draws are scored as claimed; only history supplied by the GUI can count toward repetition. |

## Reproduce a baseline

```sh
./build/evilchess perft 5                 # start position: 4865609
./build/evilchess bench 7 1               # fixed opening, middlegame and ending
./build/evilchess bench 7 4               # compare elapsed time AND nodes
python tests/strength.py ./build/evilchess ./build/evilchess  # optional: python-chess
```

`bench` reports the final completed depth, score, nodes, wall time, NPS and PV per position. Use `-DEVILCHESS_SIMD=OFF` for a scalar control, or `-DEVILCHESS_NATIVE=ON` for a host-specific binary. Do not distribute native builds as portable binaries. Parallel search can visit more nodes; more threads or vector instructions need not win on every CPU or position.

Tests include published perft counts, make/unmake and incremental state, scalar/SIMD equivalence, mate, stalemate, draw rules, a winning knight fork, and a live UCI subprocess. The optional match alternates colors across six openings and compares depth 5 against depth 1 by default. This checks that deeper search helps in actual games; it does not establish an Elo rating.

The original nonselective reference is commit `9487ca2`. Its optional depth-5 side won all 12 games of the paired depth-1 control by checkmate.

## Playing-strength controls

The default is a classical alpha–beta engine. The following UCI options separate the evaluation from the selective search:

| Option | Default | Behavior |
| --- | --- | --- |
| PositionalEval | on | Safe mobility, open and semi-open rook files, pawn threats, king-zone pressure and shelter, isolated/doubled pawns, blocker- and king-sensitive passed pawns. Pawn structure uses a thread-local cache with both pawn bitboards as its verification key. |
| SEE / NullMove / LMR | on | Legal same-square exchange ordering, guarded null-move cutoffs and late quiet reductions with full-depth retries on improvement. |
| RefinedSearch | on | Aspiration around the previous principal move, prior subtree effort for root ordering, reply history with bonuses and maluses, improving-sensitive futility and late-move pruning, logarithmic LMR, bounded check-evasion extensions and SEE-filtered quiescence. Clock searches use soft and hard budgets; a falling score or changing best move allows more time. |
| ExperimentalExtras | off | Pawn-keyed correction history, minor-piece outposts, bare-king conversion and opposite-bishop scaling. This bundle lost its screening match; individual effects remain unmeasured. |
| WarmOrdering | off | Persistent worker TT shards with cross-search **move hints only**, TT-move-first deferred scoring and capture history. Screened separately; disabled by default. |
| TacticalProbes | off | At deep non-PV nodes, try up to three plausible captures above a raised threshold. A quiescence fail-high must pass a reduced-depth confirmation. Also reduce deep cut nodes without a hash move. Both are heuristic. |

Refined quiescence protects promotions, checks and evasions from SEE pruning. Synthetic null lines skip repetition claims and TT score reuse. No forward-pruning combination guarantees full-depth minimax. Disable RefinedSearch and PositionalEval for the previous Scheme 1 profiles; also disable SEE, NullMove and LMR for the classical nonselective control. The historical baseline binary is commit `9487ca2`.

## Test against other engines

```sh
python tests/ablation.py ./build/evilchess --depth 7
python tests/gauntlet.py ./build/evilchess /path/to/stockfish stockfish2600.pgn --elo 2600 --openings alternative
python tests/gauntlet.py ./build/evilchess /path/to/fruit fruit.pgn --openings alternative
```

The timed runner uses python-chess, 12 fixed openings, both colors, one thread per engine, 16 MiB hash, no pondering and no engine book. It enforces wall clocks, checks legality and writes PGN; append `--cpus 0 2 4 6` on Linux to play four pairs concurrently on distinct logical CPUs. Choose a new output filename per run. Omit `--elo` for a fresh opponent process at its default strength. No tablebase path is supplied.

On an i7-14650HX at **5 s + 0.05 s/move**, on the alternative suite, the retained profile scored **+21 =2 -1** against the previous Scheme 1, **+10 =10 -4** against Stockfish 18 at UCI_Elo 2600 and **+2 =12 -10** at 2800. Against unrestricted classical Fruit 2.1 it scored **+6 =5 -13**, against Stockfish 8 **+0 =0 -24**, and against unrestricted local Stockfish 18 **+0 =1 -23**. These are separate 24-game matches, not a pool rating. The retained profile matches the second candidate's fixed-depth benchmark scores, PVs and nodes. Strength-limited Stockfish is a useful ladder, not a substitute for full-strength opponents.

Representative implementation references: [Stockfish 8 classical evaluation](https://github.com/official-stockfish/Stockfish/blob/sf_8/src/evaluate.cpp), [modern Stockfish search](https://github.com/official-stockfish/Stockfish/blob/1c6f497afc176044b2feca9ce74a7bdce9e7e0cb/src/search.cpp), [Ethereal search](https://github.com/AndyGrant/Ethereal/blob/0e47e9b67f345c75eb965d9fb3e2493b6a11d09a/src/search.c), [Weiss evaluation](https://github.com/TerjeKir/weiss/blob/c735b8f3d2ddb0cdf42b135a5fb42e21c01f7a3d/src/evaluate.c), [Berserk history](https://github.com/jhonnold/berserk/blob/1d2354d3250e5ed6fe832d0c6f60eb0b684d3e49/src/history.c), [Koivisto search](https://github.com/Luecx/Koivisto/blob/6de225ad856d35c365ec5dd5789351ba1374bf59/src_files/search.cpp) and [Fruit 2.1 sources](https://deb.debian.org/debian/pool/main/f/fruit/). [Lc0's PUCT controls](https://github.com/LeelaChessZero/lc0/blob/bf15d558e178aa6415e40ab476bd1a3617828f1f/src/search/classic/params.cc) belong to a different, network-guided tree search. These engines are references and opponents; none supplies EvilChess's moves or evaluation.

## Optional Syzygy endgames

```sh
cmake -S . -B build-syzygy -DCMAKE_BUILD_TYPE=Release -DEVILCHESS_SYZYGY=ON
cmake --build build-syzygy --parallel
python tests/tablebases.py ./build-syzygy/evilchess /path/to/3-5-man-tables
```

This build fetches the pinned [Fathom prober](https://github.com/jdart1/Fathom/tree/c9c6fef0dddc05d2e242c183acf5833149ab676d). For an offline build, pass `-DFETCHCONTENT_SOURCE_DIR_FATHOM=/path/to/Fathom`. Set `SyzygyPath` in the GUI to enable existing tables; the default build needs neither the library nor data. DTZ probes select a legal root move with the actual halfmove clock. Interior WDL probes run after zeroing moves with a zero halfmove clock. Castling rights, missing files or unsupported positions fall back to search. A successful probe reports `tbhits`; ±20000 cp denotes a tablebase win/loss, not a mate distance.

---

*NeuroChess learned to think. EvilChess is asking whether thinking is strictly necessary.*
