# Swarm

[![build](https://github.com/koktszfung/swarm-crowd-sim/actions/workflows/ci.yml/badge.svg)](https://github.com/koktszfung/swarm-crowd-sim/actions/workflows/ci.yml)

## Authorship

Authorship: This project was created by Tsz-Fung Kok (@koktszfung) together with AI. The original prototype is koktszfung/Swarm; the bug fixes, wall anti-tunneling, metric evacuation engine, medieval war simulator, evolutionary AI general, and visual overhaul in this repository were written by AI coding agents directed and reviewed by Tsz-Fung Kok.

A 2D/2.5D metric crowd evacuation and ancient/medieval combined-arms war simulator in C17, SDL2, and OpenMP. Agents are stored as a Structure of Arrays (`swarm.c`). The unified physics engine (`mob.c`) runs metric Helbing social-force + contact physics over a cache-packed flat CSR spatial grid, 2-tier force splitting, Clash-Zone Substep LOD, and bit-for-bit deterministic OpenMP parallelism. Segment walls (`walls.c`) use swept anti-tunneling and 2D LOS raycasting. Interactive SDL2 rendering (`render.c`) and headless PPM capture (`frames.c`) share a single canonical world renderer (`scene_draw.c`) and geometric general portrait renderer (`portrait_draw.c`).

This repository is based on [Swarm](https://github.com/koktszfung/Swarm) by Don Kok (MIT licensed; see [LICENSE](LICENSE)). Design docs: [EVACUATION_PLAN.md](EVACUATION_PLAN.md), [WAR_SIM_INTEGRATION.md](WAR_SIM_INTEGRATION.md), [OPTIMIZATION_PLAN.md](OPTIMIZATION_PLAN.md), [STRATEGY_AND_WEGO_PLAN.md](STRATEGY_AND_WEGO_PLAN.md), and [EVOLUTIONARY_GENERAL_PLAN.md](EVOLUTIONARY_GENERAL_PLAN.md).

## Screenshots

| Ridge Assault (`war_ridge_assault` — Uphill Siege) | Gorge Choke Pass (`war_choke_pass` — Narrow Defile) |
| --- | --- |
| ![Ridge Assault](docs/war_ridge_assault.png) | ![Gorge Choke Pass](docs/war_choke_pass.png) |

| Shukai Plains (`war_shukai` — Combined Arms) | Active Clash Close-Up (Silhouettes, Shields & Badges) |
| --- | --- |
| ![Shukai Plains](docs/war_shukai.png) | ![Combat Close-Up](docs/combat_closeup.png) |

*Snapshots show unobstructed `WEGO_RESOLVE` combat, repelled NATO unit banners, distinct infantry/cavalry/archer silhouettes with combat action cues, and reactive geometric general portraits (`STRATEGIST` vs. `WARLORD` across `NEUTRAL`, `TRIUMPH`, and `ALARMED` states).*

## Build & Test

Linux (with SDL2, SDL2_ttf, and OpenMP):

```sh
make          # builds ./main with -O2 -fopenmp -Wall -Wextra -Werror -std=c17
make test     # runs tools/test_formations.c and tools/test_regression.sh (OpenMP determinism, PPM shots)
make bench    # builds & runs ./bench_balance --seeds 10 (headless round-robin pacing & balance benchmark)
make train    # builds & runs ./train_general (headless GA trainer for GeneralGenome)
make debug    # unoptimized debug build (-O0 -g)
make asan     # AddressSanitizer + UBSan build
```

Windows, [MSYS2](https://www.msys2.org/) `ucrt64`, with SDL2 and SDL2_ttf installed:

```sh
gcc main.c swarm.c mob.c walls.c scenario.c scene_draw.c portrait_draw.c frames.c render.c ai_general.c -o main.exe -O2 -fopenmp -Wall -Wextra -std=c17 -LC:/msys64/ucrt64/lib -IC:/msys64/ucrt64/include/SDL2 -lmingw32 -lSDL2main -lSDL2 -lSDL2_ttf -lm
```

Zero third-party C source dependencies beyond SDL2, SDL2_ttf, and libm. The Windows font tried first is `C:\Windows\Fonts\ARIAL.TTF`; on Linux, Liberation Sans and DejaVu Sans are probed automatically.

## Scenarios

Four combined-arms battlefields are selectable via `--scenario NAME` or hotkeys `F5`–`F8` (total soldier count overridable via `SWARM_N`, minimum `400`):

- **`war_shukai` (`F5`, default `2,200` soldiers):** Symmetric Shukai Plains combined arms — elastic center shield walls, 2.5D hilltop archers with parabolic ballistic volleys, heavy cavalry wings, reactive Reserve Generals, and Kings with Royal Guard Rings on both sides.
- **`war_ridge_assault` (`F6`, `2,100` soldiers):** Asymmetric uphill siege — Blue Attacker (`1.4×`) assaults an elevated eastern ridge held by an entrenched Red Defender (`0.7×`); timeout favors Defender.
- **`war_choke_pass` (`F7`, `2,000` soldiers):** Asymmetric gorge defile — impassable canyon walls create a narrow central pass and northern flank trail; Red braces the choke with high-ground archers; timeout favors Defender.
- **`war_hammer_anvil` (`F8`, `2,000` soldiers):** Asymmetric mobile shock vs. heavy infantry — Blue fields dual heavy cavalry wings and a pinning screen against Red's dense infantry anvil and anti-cavalry square.

*(Note: Legacy single-purpose scenarios `evac_*`, `war_ridge`, `war_king`, and `war_cannae` were removed from `scenario.c` during UI streamlining, though the underlying evacuation physics, smoke/fire, multi-exit routing, and 2.5D terrain subsystems remain intact in `mob.c`. Standalone formation, doctrine, counter, and AI-vs-AI arena matchups are exercised via `tools/test_formations.c` and `tools/bench_balance.c`.)*

Environment overrides: `SWARM_SECONDS` quits after a wall-clock duration, `SWARM_LOG` writes a per-frame CSV, `SWARM_SUMMARY` writes the run summary, `SWARM_NOVSYNC=1` skips vsync, and `SWARM_N` overrides total soldier count.

## Headless & Media Capture

Physics steps use a fixed `dt` of 0.01 s. The RNG (`xorshift32` in `common.h`) is seeded and OpenMP loops are gather-only, so the same seed repeats bit-for-bit across `OMP_NUM_THREADS=1` and multi-threaded runs.

```sh
# Headless WEGO simulation + CSV + PPM frames
./main --headless --wego --scenario war_shukai --seed 1 --steps 2600 --csv shukai.csv --frames /tmp/frames --stride 10

# Interactive AI-vs-AI WEGO spectator with preset or evolved genomes
./main --scenario war_ridge_assault --ai-vs-ai --blue-general champion --red-general defensive
./main --scenario war_shukai --ai-vs-ai --blue-genome data/champion.h --red-general aggressive

# Single 1280x800 HUD snapshot (supports --wego and --steps for mid-battle capture)
./main --shot war_ridge_assault --wego --seed 1 --steps 7200 --out ridge_t18.ppm

# 18 s 1080x1920 H.264 video capture (requires ffmpeg)
./main --record war_shukai --seed 1 --out shukai.mp4

# Physics + SDL2 render throughput benchmark (writes data/bench.csv)
./main --bench
```

## Architecture

| Module | Responsibility |
| --- | --- |
| `common.h` | Shared constants, `xorshift32` PRNG, window/physics parameters |
| `swarm.h` / `swarm.c` | Structure-of-Arrays (SoA) agent storage (75 kg metric default mass, kinematics, states, combat, morale, stamina, formations, visual-only animation state) |
| `walls.h` / `walls.c` | Segment wall storage, swept anti-tunneling (`wall_block_tunnel`), and 2D LOS raycasting |
| `mob.h` / `mob.c` | Unified metric Helbing + CSR spatial grid + OpenMP engine, Dijkstra flow fields, smoke, 2.5D terrain, corpse-density grid, combined-arms combat, dynamic split/merge, morale cohesion & on-map rallying, tactical AI, WEGO orders |
| `ai_general.h` / `ai_general.c` | Utility-scored & GA-evolvable AI General (`GeneralGenome` with 28 knobs; `GEN_TACTICIAN`, `GEN_AGGRESSIVE`, `GEN_DEFENSIVE`, `GEN_CHAMPION`) for pre-battle deployment, hierarchy construction, and blind WEGO planning |
| `scenario.h` / `scenario.c` | `war_shukai`, `war_ridge_assault`, `war_choke_pass`, and `war_hammer_anvil` setups, deploy zones, timeout rules, metrics, HUD state, and CSV/CLI reporting |
| `scene_draw.h` / `scene_draw.c` | Canonical `DrawOps` world renderer (terrain, smoke, damped soldier silhouettes & combat cues, ballistic arrows, King halos, repelled NATO banners, tiered WEGO overlays) |
| `portrait_draw.h` / `portrait_draw.c` | Ancient-era geometric general portraits (`STRATEGIST`, `WARLORD`, `BASTION`) with live battlefield mood evaluation (`NEUTRAL`, `TRIUMPH`, `ALARMED`) |
| `render.h` / `render.c` | Interactive SDL2 backend (alpha/polygon geometry, dashed rings, portrait backend, camera, glyph atlas) |
| `frames.c` | Headless software rasterizer + PPM/video frame composer backed by `scene_draw_world` and `portrait_draw_general` |
| `main.c` | CLI (`--headless`, `--shot`, `--record`, `--bench`, `--wego`, `--ai-vs-ai`, `--*-general`, `--*-genome`) and interactive SDL2 loop |

### Highlights
- **Visual Readability & Combat Feedback (`scene_draw.c`, `portrait_draw.c`, `render.c`, `frames.c`):**
  - **Tiered Indicator Hierarchy:** `WEGO_RESOLVE` hides order arrows, formation brackets, and anchor rings by default (hold `Alt` or `Tab` to peek); `WEGO_PLAN` dims unselected orders to ~`25%` opacity while highlighting the selected or hovered unit. Selection and King aura rings use thin low-opacity dashed rings, and NATO unit banners run 3-pass screen-space repulsion so stacked melee icons separate cleanly.
  - **Anti-Spin Damping & Distinct Silhouettes:** A visual-only damped `render_facing` angle (`5.2 rad/s` infantry/archers, `3.0 rad/s` cavalry) with a `< 0.20 m/s` low-speed jitter deadzone eliminates spin-in-place jitter without altering simulation physics. Infantry display capsule shoulders, walking sway, curved front shield arcs (thickened and locked wide in `DRILL_BRACE` / `FORM_SQUARE` / `FORM_RING`), weapon jabs + slash wedges, and white/gold shield-block sparks; Cavalry display elongated warhorses, saddle cloths, and extended lances; Archers display quivers and curved bows in faction-cohesive tints; dying soldiers play a `0.10 s` hit-flash and `0.25 s` knockback slide into muted fallen silhouettes.
  - **Reactive General Portraits:** Pure geometric vector portraits (triangles, quads, circles) sit in the top-left (Blue) and top-right (Red) HUD corners in both SDL2 and headless PPM output, shifting dynamically between `NEUTRAL`, `TRIUMPH` (enemy routs / momentum), and `ALARMED` (heavy casualties / friendly routs / isolated or pinned King, with a dramatic half-face shadow cut and pulsing crimson border).
- **CPU Engine & Corpse-Density Slowdown (`mob.c`):** Flat counting-sort CSR spatial grid with contiguous packed hot arrays (`csr_x/y/vx/vy/r/mass/agg/faction`), 2-tier slow/fast force splitting, Clash-Zone Substep LOD (`in_contact`), and lock-free OpenMP parallel steering & Helbing contacts (`~2.9 µs/agent` at 4,000+ soldiers, bit-for-bit deterministic across thread counts). Fallen soldiers increment a lightweight `corpse_density[FLOW_W * FLOW_H]` grid (without re-inserting dead into CSR), smoothly bogging down movement over dense carnage (`0.50×` floor for infantry, `0.40×` for cavalry).
- **Arbitrary-$N$ Parametric Formations & Dynamic Split/Merge (`mob.c`, `swarm.c`):** `mob_set_formation_auto` scales `FORM_LINE`, `FORM_WEDGE`, `FORM_RING`, `FORM_SQUARE` (hollow anti-cavalry square), and `FORM_SKIRMISH` (loose 2.2× staggered order) smoothly for any soldier count $N \ge 1$, with persistent `(form_file, form_rank)` file-closing. Units can dynamically split into wings (`[U]`) or front/rear echelons (`[Shift+U]`) and merge adjacent same-type mobs (`[M]`) with size guardrails and 3-turn reorganization cooldowns.
- **Soldier Micro-AI, Unit Doctrines & Morale Cohesion (`mob.c`):** `mob_set_doctrine` equips units with automatic drill: `DRILL_ROTATE_RANKS`, `DRILL_BRACE`, `DRILL_ELASTIC_HOLD` / `DRILL_YIELD`, `DRILL_PUSH`, and `DRILL_SKIRMISH`. A morale cohesion gate prevents lone routs inside dense steady blocks unless depleted or under leader-decapitation shock, while routing soldiers retreat on-map to friendly Leaders/King/rear anchors and rally back once safe.
- **Player-Designed Command Hierarchies (`mob.c`):** `world_cmd_build_hierarchy` and `world_cmd_issue_order` let players compose *Kingdom*-style org charts (e.g., 5-man *Go* squads → Companies → Regiments → General) or flat instant-reaction strike units, balancing per-hop order relay latency against decapitation panic resilience.
- **Simultaneous Turn-Based WEGO & Evolutionary AI General (`mob.c`, `ai_general.c`, `tools/train_general.c`):** Launch with `--wego` or click `[V] WEGO` to deploy inside your pre-battle zone (`WEGO_DEPLOY`), then plan blind turns (`PLAN BLUE` → optional `PLAN RED` hotseat or automatic AI General response → `4.0 s` simultaneous `RESOLVE`). Unfulfilled orders farther than `2.0 m` persist automatically as dimmer ghost paths, and `make train` evolves `GeneralGenome` weights across all four scenarios.

## Balance & Pacing Benchmark

Run the deterministic headless round-robin suite (`tools/bench_balance.c`) to verify combat pacing, timeout rates, doctrine balance, formation matchups, intended tactical counters, and AI General WEGO battles:

```sh
make bench                           # 10 fixed seeds/matchup (~590 deterministic battles)
./bench_balance --seeds 12           # custom seed count
```

Latest verified results (full iteration log in [balance_log.md](balance_log.md)):
- **5×5 Core Doctrine Round-Robin:** Median duration **104.0 s (26.0 WEGO turns)**, timeout rate **4.4%**, symmetric overall win rates between **40.0% and 57.5%** (`SKIRMISH` 57.5%, `PUSH` 51.2%, `ROTATE` 50.0%, `BRACE` 50.0%, `ELASTIC` 40.0%).
- **Intended Counter Suite (9/9 passing, 0.0% timeouts):** `PUSH` beats thin/rotating lines (`10/0`) and loses to deep `BRACE` (`0/10`); `ROTATE` beats static lines (`10/0`) and loses to timed `CAV+PUSH` shock (`10/0`); `BRACE` stops cavalry charges (`10/0`) and loses to 2-wing flanking (`10/0`); `SKIRMISH` harasses while conceding ground without stalling; `BRACE+CAV` beats Archer-Heavy (`10/0`); and `PIN+FLANK ARCHERS` beats infantry (`7/3`).
- **AI General 3×3 WEGO Round-Robin:** Median duration **58.0 s (14.5 turns)**, **0.0% timeouts** (`Defensive` 75.0%, `Aggressive` 45.0%, `Tactician` 30.0%).

## Controls

| Key / Mouse | Action |
| --- | --- |
| `1–8` (`Shift+1–8`) | Select friendly roster unit (hold `Shift` to toggle multi-select) |
| Left-click / Left-drag | Select unit banner/soldier or box-select friendly units |
| `Tab` | During planning: cycle to next unordered friendly unit. During `WEGO_RESOLVE`: hold to peek all active orders |
| `Alt` (hold) | Peek all active orders during `WEGO_RESOLVE` (or `Alt+Left-drag` to pan camera) |
| Right-click / Right-drag | Issue move/attack order or deploy formation line & facing (with 1-turn reach preview) |
| `U` / `Shift+U` / `M` | Split selected unit into Left/Right Wings / Front/Rear Echelons / Merge 2 adjacent same-type units |
| `V` / `H` / `B` / `N` | Toggle WEGO mode / 2P hotseat / AI-vs-AI spectator / AI-vs-AI auto-advance |
| `Q` / `E` / `X` | (WEGO) Cycle Formation (`LINE`, `WEDGE`, `RING`, `SQUARE`, `SKIRMISH`), Doctrine, Timing Delay |
| `T` / `Y` | (`WEGO_DEPLOY`) Cycle target ranks (`2–6`) / Auto-deploy inside friendly zone |
| `J` / `K` | (WEGO) Cycle Blue / Red AI General style (`Tactician`, `Aggressive`, `Defensive`, `Champion`) |
| `Enter` | (WEGO) Start battle (from `WEGO_DEPLOY`) or commit simultaneous `4.0 s` turn |
| `Backspace` / `Del` / `Esc` | Cancel selected unit's WEGO order (`Shift+Backspace/Del` clears all friendly orders; `Esc` clears selection) |
| `Space` / `.` | Pause / step one physics tick |
| `[` `]` | Decrease / increase simulation speed (`0.25×`–`8×`) |
| `G` / `C` / `F1` | Toggle Command Hierarchy overlay / cycle colour mode / toggle debug overlay |
| `F5` / `F6` / `F7` / `F8` | Load `war_shukai` / `war_ridge_assault` / `war_choke_pass` / `war_hammer_anvil` |
| `WASD`, Mouse wheel, Mid-drag | Pan & zoom camera |
| `F` / `-` `=` / `R` (`Home`) | Focus camera on selection / zoom / reset camera |

## CI & Regression Tests

GitHub Actions ([.github/workflows/ci.yml](.github/workflows/ci.yml)) runs `make test`, which compiles with `-O2 -fopenmp -Wall -Wextra -Werror -std=c17` and executes:
1. [tools/test_formations.c](tools/test_formations.c) — Arbitrary-$N$ formations ($N \in \{1, 7, 15, 50, 137, 250\}$ across all 5 shapes), file-closing, Roman rank rotation, Shield Wall vs. Cavalry, Skirmish kiting, *Kingdom*-style command hierarchy trade-offs, WEGO simultaneous commits, `GeneralGenome` & `WEGO_DEPLOY`, dynamic King surrender & fleeing pursuit, Phase 3A asymmetric deploy rects & timeout rules, and Phase 3B dynamic split/merge & cooldown sync.
2. [tools/test_regression.sh](tools/test_regression.sh) — Bit-for-bit OpenMP determinism (`OMP_NUM_THREADS=1` vs `2` across `war_shukai`, `war_ridge_assault`, `war_choke_pass`, and `war_hammer_anvil`), `crossings=0 nan=0` health checks, timeout winner assertions, and headless PPM render smoke tests.

## License

MIT. See [LICENSE](LICENSE).
