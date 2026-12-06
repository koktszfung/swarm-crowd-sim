# Swarm

[![build](https://github.com/koktszfung/swarm-crowd-sim/actions/workflows/ci.yml/badge.svg)](https://github.com/koktszfung/swarm-crowd-sim/actions/workflows/ci.yml)

## Authorship

Authorship: This project was created by Tsz-Fung Kok (@koktszfung) together with AI. The original prototype is koktszfung/Swarm; the bug fixes, wall anti-tunneling, metric evacuation engine, medieval war simulator, and later work in this repository were written by AI coding agents directed and reviewed by Tsz-Fung Kok.

A 2D/2.5D metric crowd evacuation and medieval combined-arms war simulator in C17, SDL2, and OpenMP. Agents are stored as a Structure of Arrays (`swarm.c`). The unified physics engine (`mob.c`) runs metric Helbing social-force + contact physics over a cache-packed flat CSR spatial grid, 2-tier force splitting, Clash-Zone Substep LOD, and bit-for-bit deterministic OpenMP parallelism. Segment walls (`walls.c`) use swept anti-tunneling and 2D LOS raycasting. Interactive SDL2 rendering (`render.c`) and headless PPM capture (`frames.c`) share a single canonical world renderer (`scene_draw.c`).

This repository is based on [Swarm](https://github.com/koktszfung/Swarm) by Don Kok (MIT licensed; see [LICENSE](LICENSE)). Design docs: [EVACUATION_PLAN.md](EVACUATION_PLAN.md), [WAR_SIM_INTEGRATION.md](WAR_SIM_INTEGRATION.md), [OPTIMIZATION_PLAN.md](OPTIMIZATION_PLAN.md), and [STRATEGY_AND_WEGO_PLAN.md](STRATEGY_AND_WEGO_PLAN.md).

## Build & Test

Linux (with SDL2, SDL2_ttf, and OpenMP):

```sh
make          # builds ./main with -O2 -fopenmp -Wall -Wextra -Werror -std=c17
make test     # runs tools/test_formations.c and tools/test_regression.sh (OpenMP determinism, PPM shot)
make bench    # builds & runs ./bench_balance --seeds 10 (headless round-robin pacing & balance benchmark)
make debug    # unoptimized debug build (-O0 -g)
make asan     # AddressSanitizer + UBSan build
```

Windows, [MSYS2](https://www.msys2.org/) `ucrt64`, with SDL2 and SDL2_ttf installed:

```sh
gcc main.c swarm.c mob.c walls.c scenario.c scene_draw.c frames.c render.c ai_general.c -o main.exe -O2 -fopenmp -Wall -Wextra -std=c17 -LC:/msys64/ucrt64/lib -IC:/msys64/ucrt64/include/SDL2 -lmingw32 -lSDL2main -lSDL2 -lSDL2_ttf -lm
```

Zero third-party C source dependencies beyond SDL2, SDL2_ttf, and libm. The Windows font tried first is `C:\Windows\Fonts\ARIAL.TTF`; on Linux, Liberation Sans and DejaVu Sans are probed automatically.

## Scenario

The interactive and headless entry point runs **`war_shukai`** (Shukai Plains Combined Arms, default `2,200` soldiers via `SWARM_N`, minimum `400`): symmetric elastic center shield walls, 2.5D hilltop archers with parabolic ballistic volleys, heavy cavalry wings, reactive Reserve Generals, and Kings with Royal Guard Rings on both sides.

*(Note: Legacy single-purpose scenarios `evac_*`, `war_ridge`, `war_king`, and `war_cannae` were removed from `scenario.c` during UI streamlining, though the underlying evacuation physics, smoke/fire, multi-exit routing, and 2.5D terrain subsystems remain intact in `mob.c`. Standalone formation, doctrine, counter, and AI-vs-AI arena matchups are exercised via `tools/test_formations.c` and `tools/bench_balance.c`.)*

Environment overrides: `SWARM_SECONDS` quits after a wall-clock duration, `SWARM_LOG` writes a per-frame CSV, `SWARM_SUMMARY` writes the run summary, `SWARM_NOVSYNC=1` skips vsync, and `SWARM_N` overrides total soldier count in `war_shukai`.

## Headless & Media Capture

Physics steps use a fixed `dt` of 0.01 s. The RNG (`xorshift32` in `common.h`) is seeded and OpenMP loops are gather-only, so the same seed repeats bit-for-bit across `OMP_NUM_THREADS=1` and multi-threaded runs.

```sh
# Headless simulation + CSV + PPM frames
./main --headless --scenario war_shukai --seed 1 --steps 2600 --csv shukai.csv --frames /tmp/frames --stride 10

# Single 1280x800 HUD snapshot
./main --shot war_shukai --seed 1 --out shukai.ppm

# 18 s 1080x1920 H.264 video capture (requires ffmpeg)
./main --record war_shukai --seed 1 --out shukai.mp4

# Physics + SDL2 render throughput benchmark (writes data/bench.csv)
./main --bench
```

## Architecture

| Module | Responsibility |
| --- | --- |
| `common.h` | Shared constants, `xorshift32` PRNG, window/physics parameters |
| `swarm.h` / `swarm.c` | Structure-of-Arrays (SoA) agent storage (75 kg metric default mass, kinematics, states, combat, morale, stamina, formations) |
| `walls.h` / `walls.c` | Segment wall storage, swept anti-tunneling (`wall_block_tunnel`), and 2D LOS raycasting |
| `mob.h` / `mob.c` | Unified metric Helbing + CSR spatial grid + OpenMP engine, Dijkstra flow fields, smoke, 2.5D terrain, corpse-density grid, combined-arms combat, morale cohesion & on-map rallying, tactical AI, WEGO orders |
| `ai_general.h` / `ai_general.c` | Utility-scored rule-based AI General (`GEN_TACTICIAN`, `GEN_AGGRESSIVE`, `GEN_DEFENSIVE`) with King-capture cleanup & controlled seeded randomness for 1P WEGO and AI-vs-AI |
| `scenario.h` / `scenario.c` | `war_shukai` combined-arms battlefield setup, metrics, HUD state, and CSV/CLI reporting |
| `scene_draw.h` / `scene_draw.c` | Canonical `DrawOps` world renderer (terrain, smoke, units, ballistic arrows, King halos, banners, WEGO ghost orders & 1-turn reach preview) |
| `render.h` / `render.c` | Interactive SDL2 backend + camera + glyph atlas |
| `frames.c` | Headless software rasterizer + PPM/video frame composer backed by `scene_draw_world` |
| `main.c` | CLI (`--headless`, `--shot`, `--record`, `--bench`, `--wego`) and interactive SDL2 loop |

### Highlights
- **Unified Rendering (`scene_draw.c`):** Both interactive SDL2 (`render.c`) and headless PPM capture (`frames.c`) share `scene_draw_world`, guaranteeing full visual parity for 2.5D terrain contours, smoke plumes, fire cores, exits, group tethers, unit silhouettes (Infantry shields, Archer bows, Cavalry warhorses & lances), Leader pennants, King halos & capture arcs, 3D parabolic ballistic arrow volleys, and macro unit strength banners.
- **CPU Engine & Corpse-Density Slowdown (`mob.c`):** Flat counting-sort CSR spatial grid with contiguous packed hot arrays (`csr_x/y/vx/vy/r/mass/agg/faction`), 2-tier slow/fast force splitting, Clash-Zone Substep LOD (`in_contact`), and lock-free OpenMP parallel steering & Helbing contacts (`~2.9 µs/agent` at 4,000+ soldiers, bit-for-bit deterministic across thread counts). Fallen soldiers increment a lightweight `corpse_density[FLOW_W * FLOW_H]` grid (without re-inserting dead into CSR), smoothly bogging down movement over dense carnage (`0.50×` floor for infantry, `0.40×` for cavalry).
- **Arbitrary-$N$ Parametric Formations & File-Closing (`mob.c`, `swarm.c`):** `mob_set_formation_auto` scales `FORM_LINE`, `FORM_WEDGE`, `FORM_RING`, `FORM_SQUARE` (hollow anti-cavalry square), and `FORM_SKIRMISH` (loose 2.2× staggered order) smoothly for any soldier count $N \ge 1$. Persistent `(form_file, form_rank)` coordinates let rear ranks step straight forward into front-rank casualty gaps without lateral cross-streaming.
- **Soldier Micro-AI, Unit Doctrines & Morale Cohesion (`mob.c`):** `mob_set_doctrine` equips units with automatic drill: `DRILL_ROTATE_RANKS` (Roman rank relief — cyclic file swap when front ranks tire, with faster rear-rank stamina recovery and a shock-vulnerable swap window), `DRILL_BRACE` (tight locked shield wall that blunts frontal charges and counters reckless pushes at 0.55× speed and reduced melee offense), `DRILL_ELASTIC_HOLD` / `DRILL_YIELD` (Cannae-style elastic center bowing under frontal pressure to draw enemies into a pocket), `DRILL_PUSH` (aggressive shock assault that shatters thin/rotating lines while burning stamina rapidly), and `DRILL_SKIRMISH` (short-range javelin harassment & kiting bounded by stamina exhaustion and map-edge cornering). In combat mode, a morale cohesion gate prevents lone routs inside dense steady blocks unless depleted or under leader-decapitation shock, while routing soldiers retreat on-map to friendly Leaders/King/rear anchors and rally back into their parent (or nearest living friendly) mob once safe.
- **Player-Designed Command Hierarchies (`mob.c`):** `world_cmd_build_hierarchy` and `world_cmd_issue_order` let players compose *Kingdom*-style org charts (e.g., 5-man *Go* squads → Companies → Regiments → General) or flat instant-reaction strike units, with real trade-offs between per-hop order relay latency and decapitation panic resilience, automatic veteran succession, and senior commander rally auras.
- **Simultaneous Turn-Based WEGO & Rule-Based AI General (`mob.c`, `ai_general.c`, `scene_draw.c`, `main.c`):** Launch with `--wego` or click `[V] WEGO` to plan blind turns (`PLAN BLUE` → optional `PLAN RED` hotseat or automatic AI General response → `4.0 s` simultaneous `RESOLVE`). Unfulfilled orders farther than `2.0 m` persist automatically into the next planning phase as dimmer ghost paths, and both dragged and queued arrows preview 1-turn movement reach (solid/bright up to the 1-turn tick/ring, dashed/faded beyond) with compact turn-ETA badges (e.g., `2.3t`). The AI General includes a dedicated King-Capture / Cleanup priority when the enemy King is spotted or enemy combat strength drops below `25%`. Record 8×-skip scripted or AI-vs-AI WEGO battles with `tools/record_wego.c` (`--ai`).
- **Combined-Arms & Tactical AI (`mob.c`, `scenario.c`):** Elastic Push-of-War (`mob_set_formation_flex`), Reactive Generals (`AI_HOLD_COUNTER`, `AI_RESERVE`), Heavy Cavalry charge momentum & knockback (`UNIT_CAVALRY`), 2.5D LOS Archers (`UNIT_ARCHER`), frontline stamina recovery & fatigue cadence, and King encirclement surrender.

## Balance & Pacing Benchmark

Run the deterministic headless round-robin suite (`tools/bench_balance.c`) to verify combat pacing, timeout rates, doctrine balance, formation matchups, intended tactical counters, and AI General WEGO battles:

```sh
make bench                           # 10 fixed seeds/matchup (~570 deterministic battles)
./bench_balance --seeds 12           # custom seed count
```

Latest verified results (Iteration 7; full iteration log in [balance_log.md](balance_log.md)):
- **5×5 Core Doctrine Round-Robin:** Median duration **100.0 s (25.0 WEGO turns)**, timeout rate **0.8%**, all 5 doctrines tightly balanced between **45.0% and 53.8%** overall win rate (`ELASTIC` 53.8%, `SKIRMISH` 51.2%, `PUSH` 50.0%, `ROTATE` 47.5%, `BRACE` 45.0%).
- **Intended Counter Suite (7/7 passing, 0.0% timeouts):** `PUSH` beats thin/rotating lines and loses to deep `BRACE`; `ROTATE` beats static lines and is vulnerable to timed shock; `BRACE` stops cavalry charges and loses to flanking; `SKIRMISH` harasses while conceding ground without stalling infinitely.
- **AI General 3×3 WEGO Round-Robin:** Median duration **61.0 s (15.2 turns)**, **0.0% timeouts** (`Tactician` 42.5%, `Aggressive` 45.0%, `Defensive` 62.5%).

## Controls

| Key / Mouse | Action |
| --- | --- |
| `1–8` (`Shift+1–8`) | Select friendly roster unit (hold `Shift` to toggle multi-select) |
| Left-click / Left-drag | Select unit banner/soldier or box-select friendly units |
| `Tab` | Cycle to next unordered friendly unit (or next friendly unit) |
| Right-click / Right-drag | Issue move/attack order or deploy formation line & facing (with 1-turn reach preview) |
| `V` / `H` / `B` / `N` | Toggle WEGO mode / 2P hotseat / AI-vs-AI spectator / AI-vs-AI auto-advance |
| `Q` / `E` / `X` | (WEGO) Cycle Formation (`LINE`, `WEDGE`, `RING`, `SQUARE`, `SKIRMISH`), Doctrine, Timing Delay |
| `J` / `K` | (WEGO) Cycle Blue / Red AI General style (`Tactician`, `Aggressive`, `Defensive`) |
| `Enter` | (WEGO) Commit simultaneous `4.0 s` turn |
| `Backspace` / `Del` / `Esc` | Cancel selected unit's WEGO order (`Shift+Backspace/Del` clears all friendly orders; `Esc` clears selection) |
| `Space` / `.` | Pause / step one physics tick |
| `[` `]` | Decrease / increase simulation speed (`0.25×`–`8×`) |
| `G` / `C` / `F1` | Toggle Command Hierarchy overlay / cycle colour mode / toggle debug overlay |
| `F5` | Restart `war_shukai` |
| `WASD`, Mouse wheel, Mid-drag | Pan & zoom camera |
| `F` / `-` `=` / `R` (`Home`) | Focus camera on selection / zoom / reset camera |

## CI & Regression Tests

GitHub Actions ([.github/workflows/ci.yml](.github/workflows/ci.yml)) runs `make test`, which compiles with `-O2 -fopenmp -Wall -Wextra -Werror -std=c17` and executes:
1. [tools/test_formations.c](tools/test_formations.c) — Arbitrary-$N$ formations ($N \in \{1, 7, 15, 50, 137, 250\}$ across all 5 shapes), file-closing, Roman rank rotation, Shield Wall vs. Cavalry, Skirmish kiting, *Kingdom*-style command hierarchy trade-offs, WEGO simultaneous commits (including order persistence & 1-turn reach), and AI General anti-cavalry response + AI-vs-AI determinism.
2. [tools/test_regression.sh](tools/test_regression.sh) — Bit-for-bit OpenMP determinism (`OMP_NUM_THREADS=1` vs `2` on `war_shukai`), `crossings=0 nan=0` health check, and headless PPM render smoke test (`--shot war_shukai`).

## License

MIT. See [LICENSE](LICENSE).
