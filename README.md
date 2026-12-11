# Swarm

[![build](https://github.com/koktszfung/swarm-crowd-sim/actions/workflows/ci.yml/badge.svg)](https://github.com/koktszfung/swarm-crowd-sim/actions/workflows/ci.yml)

## Authorship

This project was created by Tsz-Fung Kok (@koktszfung) together with AI. The original prototype is [koktszfung/Swarm](https://github.com/koktszfung/Swarm) (MIT licensed; see [LICENSE](LICENSE)); the metric evacuation engine, wall anti-tunneling, medieval combined-arms war simulator, evolutionary AI general, and visual overhaul in this repository were written by AI coding agents directed and reviewed by Tsz-Fung Kok.

---

## Overview

Swarm is a deterministic 2D/2.5D metric crowd and ancient/medieval combined-arms war simulator written in C17, SDL2, and OpenMP.

- **Design Philosophy:** *Player = Grand Strategy; Soldiers = Micro-Doctrine.* The player designs command posture, deploys formations, selects unit doctrines, and issues simultaneous turn-based (**WEGO**) orders while soldiers execute local drill automatically through emergent physics (Helbing contacts, stamina, morale contagion, 2.5D slopes, terrain cover/drag, and 2.5D line-of-sight).
- **Engine:** Agents live in a Structure of Arrays (`swarm.c`) across a grand `1600×1000` (`168 m × 105 m`) battlefield. The unified physics engine (`mob.c`) runs metric Helbing social-force and stiff contact physics over a cache-packed flat CSR spatial grid, 2-tier slow/fast force splitting, Clash-Zone Substep LOD, landscape physics (lakes, fords, woods, bushes, castles, towers), and bit-for-bit deterministic gather-only OpenMP parallelism.
- **Rendering:** Interactive SDL2 rendering (`render.c`) and headless PPM/video capture (`frames.c`) share a single canonical world renderer (`scene_draw.c`) and geometric general portrait renderer (`portrait_draw.c`), baking golden-hour terrain, lakes, roads, crenellated castles, bushes, and translucent 2.5D tree canopies.

## Screenshots

| Citadel of Highwatch (`war_castle_siege` — Castle Siege) | Procedural Random Map (`war_random` — Watchtower Defile) |
| --- | --- |
| ![Castle Siege](docs/war_castle_siege.png) | ![Random Map](docs/war_random.png) |

| Shukai Grand Plains (`war_shukai` — Combined Arms) | Active Clash Close-Up (Silhouettes, Shields & Badges) |
| --- | --- |
| ![Shukai Plains](docs/war_shukai.png) | ![Combat Close-Up](docs/combat_closeup.png) |

| Ridge Assault (`war_ridge_assault` — Uphill Siege) | Gorge Choke Pass (`war_choke_pass` — Narrow Defile) |
| --- | --- |
| ![Ridge Assault](docs/war_ridge_assault.png) | ![Gorge Choke Pass](docs/war_choke_pass.png) |

*Snapshots show unobstructed `WEGO_RESOLVE` combat, grand `168 m × 105 m` landscapes (castles, watchtowers, lakes, woods, bushes, feathered roads), repelled NATO unit banners, distinct infantry/cavalry/archer silhouettes with combat action cues, and reactive geometric general portraits (`STRATEGIST` vs. `WARLORD` across `NEUTRAL`, `TRIUMPH`, and `ALARMED` states).*

---

## Build & Test

Linux (with SDL2, SDL2_ttf, and OpenMP):

```sh
make          # builds ./main with -O3 -fopenmp -Wall -Wextra -Werror -std=c17
make test     # runs tools/test_formations.c and tools/test_regression.sh (OpenMP determinism, PPM shots)
make bench    # builds & runs ./bench_balance --seeds 10 (headless round-robin pacing & balance benchmark)
make train    # builds & runs ./train_general (headless GA trainer for GeneralGenome)
make debug    # unoptimized debug build (-O0 -g)
make asan     # AddressSanitizer + UBSan build
```

Windows ([MSYS2](https://www.msys2.org/) `ucrt64`, with SDL2 and SDL2_ttf installed):

```sh
gcc main.c swarm.c mob.c walls.c scenario.c scene_draw.c portrait_draw.c frames.c render.c vfx.c ai_general.c -o main.exe -O3 -fopenmp -Wall -Wextra -std=c17 -LC:/msys64/ucrt64/lib -IC:/msys64/ucrt64/include/SDL2 -lmingw32 -lSDL2main -lSDL2 -lSDL2_ttf -lm
```

Zero third-party C source dependencies beyond SDL2, SDL2_ttf, and `libm`. On Windows, `C:\Windows\Fonts\ARIAL.TTF` is tried first; on Linux, Liberation Sans and DejaVu Sans are probed automatically.

---

## Scenarios

Six grand `1600×1000` (`168 m × 105 m`) combined-arms battlefields are selectable via `--scenario NAME`, `--random-map`, or hotkeys `F5`–`F10` (total soldier count overridable via `SWARM_N`, minimum `400`). All scenarios separate opposing deployment zones by `>= 58 m` so archers must maneuver before engaging instead of sniping on tick 0:

- **`war_shukai` (`F5`, default `2,200` soldiers):** Symmetric Shukai Grand Plains combined arms — twin archer plateaus, northern mirror lake with ford, flanking oak/autumn woods, ambush thickets, central dirt road, elastic shield walls, heavy cavalry wings, Reserve Generals, and Kings with Royal Guard Rings.
- **`war_ridge_assault` (`F6`, `2,100` soldiers):** Asymmetric uphill siege — Blue Attacker (`1.4×`) assaults an elevated eastern ridge crowned with stone watchtowers and flanked by timberlands and southern shallows held by an entrenched Red Defender (`0.7×`); timeout favors Defender.
- **`war_choke_pass` (`F7`, `2,000` soldiers):** Asymmetric gorge defile — impassable canyon monoliths create a narrow central pass and northern flank trail with flanking ponds, woodland groves, and high-ground Red archers; timeout favors Defender.
- **`war_hammer_anvil` (`F8`, `2,000` soldiers):** Asymmetric mobile shock vs. heavy infantry — Blue fields dual heavy cavalry wings and a pinning screen across open meadows, brush cover, and flanking copses against Red's dense infantry anvil and anti-cavalry square.
- **`war_castle_siege` (`F9`, `2,200` soldiers):** *Citadel of Highwatch* — asymmetric fortress assault against crenellated stone curtain walls, 6 round towers, 2 inner square keep towers, a central gatehouse, a northern wall breach, elevated barbican archer terraces, a southern moat lake, siege road, and flanking woods; timeout favors Defender.
- **`war_random` / `--random-map` (`F10`, `2,200` soldiers):** Deterministic seeded procedural battlefield generator featuring 5 archetypes (*Lakeside Fortress*, *Twin Lakes & Fords*, *Highland Timberlands*, *Watchtower Defile*, *Emerald River Valley*) with automatic BFS connectivity verification (`world_is_connected`) that carves a dry ford/causeway if obstacles ever divide the map. Pressing `F10` rolls a fresh seed on the fly.

*(Note: Underlying crowd evacuation subsystems—smoke/fire diffusion, multi-exit dynamic routing, social groups, pre-evacuation social proof, and crush incapacitation—remain intact in `mob.c` even though legacy single-purpose `evac_*` scenarios were removed from `scenario.c`.)*

Environment overrides: `SWARM_SECONDS` quits after a wall-clock duration, `SWARM_LOG` writes a per-frame CSV, `SWARM_SUMMARY` writes the run summary, `SWARM_NOVSYNC=1` skips vsync, and `SWARM_N` overrides total soldier count.

---

## Headless & Media Capture

Physics steps use a fixed `dt` of `0.01 s`. The PRNG (`xorshift32` in `common.h`) is seeded and OpenMP loops are gather-only, so the same seed repeats bit-for-bit across `OMP_NUM_THREADS=1` and multi-threaded runs.

```sh
# Launch Castle Siege or a seeded/fresh procedural random map interactively
./main --scenario war_castle_siege --wego
./main --random-map --wego                     # rolls a fresh random seed
./main --random-map --seed 42 --wego           # deterministic replayable random map

# Headless WEGO simulation + CSV + PPM frames
./main --headless --wego --scenario war_shukai --seed 1 --steps 2600 --csv shukai.csv --frames /tmp/frames --stride 10

# Interactive AI-vs-AI WEGO spectator with preset or evolved genomes
./main --scenario war_castle_siege --ai-vs-ai --blue-general champion --red-general defensive
./main --scenario war_shukai --ai-vs-ai --blue-genome data/champion.h --red-general aggressive

# Single 1280x800 HUD snapshot (supports --wego and --steps for mid-battle capture)
./main --shot war_castle_siege --wego --seed 1 --steps 7200 --out castle_siege.ppm
./main --shot war_random --seed 5 --out random_map.ppm

# 18 s 1080x1920 H.264 video capture (requires ffmpeg)
./main --record war_shukai --seed 1 --out shukai.mp4

# Physics + SDL2 render throughput benchmark (writes data/bench.csv)
./main --bench
```

---

## Architecture & Simulation Systems

### Module Map

| Module | Responsibility |
| --- | --- |
| `common.h` | Shared constants (`1600×1000` world / `1280×800` default viewport), `xorshift32` PRNG, physics parameters |
| `swarm.h` / `swarm.c` | Structure-of-Arrays (SoA) agent storage (metric mass, kinematics, states, combat, morale, stamina, formations, visual-only animation state) |
| `walls.h` / `walls.c` | Segment wall storage, CSR wall spatial grid, swept anti-tunneling (`wall_block_tunnel`), and 2D LOS raycasting (`walls_los_clear`) |
| `mob.h` / `mob.c` | Unified metric Helbing + CSR spatial grid + OpenMP engine, anisotropic 2.5D Dijkstra flow fields, landscape physics (water depth, tree spatial grid, bush cover, castle walls/towers, BFS connectivity), smoke/fire & corpse-density grids, combined-arms combat, dynamic split/merge, morale cohesion & rallying, command hierarchies, tactical AI, WEGO orders |
| `ai_general.h` / `ai_general.c` | Utility-scored & GA-evolvable AI General (`GeneralGenome` with 28 knobs; `GEN_TACTICIAN`, `GEN_AGGRESSIVE`, `GEN_DEFENSIVE`, `GEN_CHAMPION`) for pre-battle deployment, hierarchy construction, obstacle/lake-aware choke routing, and blind WEGO planning |
| `scenario.h` / `scenario.c` | `war_shukai`, `war_ridge_assault`, `war_choke_pass`, `war_hammer_anvil`, `war_castle_siege`, and 5-archetype procedural `war_random` setups, deployment rects, timeout rules, metrics, HUD state, and CSV/CLI reporting |
| `scene_draw.h` / `scene_draw.c` | Canonical `DrawOps` world renderer and cached golden-hour 2.5D diorama terrain baker (lakes, feathered roads, flagstone courtyards, crenellated stone castle walls, canyon bastions, bushes, cast shadows, 3D towers, translucent 2.5D tree canopies) |
| `portrait_draw.h` / `portrait_draw.c` | Chiaroscuro sculpted general portraits (`STRATEGIST`, `WARLORD`, `BASTION`) with live battlefield mood evaluation (`NEUTRAL`, `TRIUMPH`, `ALARMED`) |
| `vfx.h` / `vfx.c` | Visual-only real-time particle & decal engine (hoof/march dust, additive steel clash sparks, slash crescents, shield-block flares, battle scars, golden-hour motes, subtle impact shake) |
| `render.h` / `render.c` | Single-atlas batched SDL2 `StudioRenderer` (procedural `1024x640` miniature, tree, tower & VFX atlas rendered via `SDL_RenderGeometry`), cached portrait textures, smooth damped camera, studio UI primitives |
| `frames.c` | Headless software rasterizer + obsidian-gold PPM/video frame composer backed by `scene_draw_world` and `portrait_draw_general` |
| `main.c` | CLI (`--headless`, `--random-map`, `--shot`, `--record`, `--bench`, `--wego`, `--ai-vs-ai`, `--*-general`, `--*-genome`) and interactive SDL2 loop |
| `tools/bench_balance.c` | Headless deterministic pacing, doctrine/formation round-robin, intended-counter, and AI General benchmark suite |
| `tools/train_general.c` | Headless OpenMP battle-parallel Genetic Algorithm trainer for `GeneralGenome` with Hall-of-Fame evaluation |
| `tools/test_formations.c` | Unit and integration test suite for formations, doctrines, hierarchies, WEGO, King surrender, scenarios, split/merge, and grand landscape physics |

### Physics, 2.5D Terrain & Grand Landscapes

- **CPU Engine (`mob.c`):** Flat counting-sort CSR spatial grid with contiguous packed hot arrays (`csr_x/y/vx/vy/r/mass/agg/faction`), 2-tier slow/fast force splitting, decimated TTC avoidance (`20 Hz`) and morale contagion (`10 Hz`), Clash-Zone Substep LOD (`in_contact`), and lock-free gather-only OpenMP parallelism (bit-for-bit deterministic across thread counts).
- **2.5D Terrain (`mob.c`, `walls.c`):** Bilinearly interpolated heightfield (`World.height`) with Tobler's walking speed curve ($v_{\text{eff}} = v_0 e^{-3.5 |s + 0.05|}$), downslope gravity vs. boot traction, auto-extracted cliff walls and ballistic cliff falls, anisotropic slope-weighted Dijkstra flow fields, and 2.5D heightfield LOS raymarching (`world_terrain_los_clear`) for reverse-slope shelter and high-ground overwatch. Archer elevation bonus is capped (`+3.0 m/m`, max `+12.0 m` → `40.0 m` max range) so armies must advance into bowshot rather than firing from initial spawns.
- **Lakes & Fords (`water_depth`):** Deep water (`>= 0.85 m`) blocks Dijkstra pathfinding, applies shoreline hydrostatic repulsion in substeps, and hard-clamps agents out. Shallow water (`0.05–0.85 m`) slows wading (`0.82× → 0.42×` infantry, `0.68× → 0.34×` cavalry), drains extra stamina, and damps cavalry shock (`0.55×`) without obstructing arrow LOS.
- **Trees & Woods (`world_add_tree`):** Solid trunks use a gather-only `40×25` coarse spatial grid for Helbing contact & sliding repulsion; forest floor penalizes movement (`0.78×` infantry, `0.50×` cavalry) and cavalry charges (`0.40×`); woods conceal non-fighting troops beyond `15.5 m`; canopies intercept volleys (`0.56×` cover + `0.88^n` per forest cell traversed, blocking dense `>= 6`-cell shots).
- **Bushes (`world_add_bush`):** Viscous brush drag (`0.68×` infantry, `0.60×` cavalry), `0.55×` cavalry charge damping, ambush concealment beyond `12.5 m` when not actively fighting, and `0.68×` arrow cover.
- **Castles, Towers & Roads (`world_add_castle_wall`, `world_add_castle_tower`):** Stone curtain walls and solid round/square towers block movement, Dijkstra routing, and arrow LOS (`castle_towers_los_clear`) with substepped repulsion and anti-tunnel pushout; dirt roads and flagstone courtyards grant `1.06×` firm-footing speed and lower Dijkstra cost.
- **Corpse-Density Slowdown (`mob.c`):** Fallen soldiers increment a lightweight `corpse_density[FLOW_W * FLOW_H]` grid (without re-inserting `AGENT_DEAD` into CSR), smoothly slowing movement over dense carnage (`0.50×` floor for infantry, `0.40×` for cavalry).

### Formations, Unit Doctrines & Combat

- **Arbitrary-$N$ Parametric Formations & File-Closing (`mob.c`, `swarm.c`):** `mob_set_formation_auto` scales `FORM_LINE`, `FORM_WEDGE`, `FORM_RING`, `FORM_SQUARE` (hollow anti-cavalry square), and `FORM_SKIRMISH` (`2.2×` loose staggered order) for any soldier count $N \ge 1$. Persistent `(form_file, form_rank)` coordinates ensure rear-rank soldiers step straight forward to plug frontline gaps without cross-streaming.
- **Dynamic Split & Merge:** Units can split on the fly into Left/Right Wings (`[U]`) or Front/Rear Echelons (`[Shift+U]`) and merge adjacent same-type mobs (`[M]`) with size guardrails, command-tree/WEGO sync, and 3-turn reorganization cooldowns.
- **Unit Doctrines (`mob_set_doctrine`):**

| Doctrine | Automatic Soldier Drill | Physical Trade-Off |
| --- | --- | --- |
| `DRILL_ROTATE_RANKS` | Cyclically rotates fatigued front-rank files to the rear (`stamina` recovery). | Wins long attrition grinds vs. static lines; vulnerable to timed cavalry/`PUSH` shock during swaps. |
| `DRILL_BRACE` | Tighter spacing, locked frontal shields, high knockback resistance and anti-`PUSH` counter-thrust. | Stops cavalry charges and frontal pushes cold; slower movement and turning (vulnerable to flanking). |
| `DRILL_ELASTIC_HOLD` | Yields linearly under heavy frontal pressure (`mob_set_formation_flex`) without breaking ranks. | Absorbs shock and draws enemies into double-envelopment pockets; surrenders ground if mistimed. |
| `DRILL_PUSH` | High aggression and momentum impact bonus; burns stamina rapidly. | Shatters thin or rotating lines; stalls and exhausts against deep braced infantry. |
| `DRILL_SKIRMISH` | Maintains standoff range with javelin harassment; halts kiting on exhaustion or cornering. | Harasses safely while conceding ground; cannot stall infinitely. |

- **Morale Cohesion & On-Map Rallying:** A cohesion gate prevents lone routs inside dense steady blocks unless depleted (`< 55%`) or under leader-decapitation shock. Routing soldiers retreat on-map toward friendly Leaders, Kings, or rear anchors and rally back into combat once safe.
- **Tactical Leaders & Physics-Driven King Surrender:** Unit `ROLE_LEADER`s anchor dynamic wheeling and project morale/rally auras (triggering decapitation shock and succession delay on death). Faction `ROLE_KING`s are unkillable by HP damage and are instead **captured via physical encirclement** (`AGENT_CAPTURED`), scaling capture speed with Royal Guard loss, outnumbering, and army collapse to trigger army-wide surrender.

### Command Hierarchies, WEGO & Evolutionary AI General

- **Command Hierarchies (`world_cmd_build_hierarchy`):** Supports *Kingdom*-style org charts (e.g., 5-man *Go* squads via `group_id` → Companies → Regiments → General) or flat instant-reaction strike units, balancing per-hop order relay latency (`cmd_hop_delay_s`) against decapitation panic resilience.
- **Simultaneous WEGO Loop:** `WEGO_DEPLOY` (pre-battle repositioning, facing, ranks, and auto-deploy inside faction zones) → `WEGO_PLAN_BLUE` (optional `WEGO_PLAN_RED` hotseat or automatic AI response) → `4.0 s` (`400`-tick) simultaneous `WEGO_RESOLVE`. Unfulfilled orders farther than `2.0 m` persist automatically as dimmer ghost paths with 1-turn reach previews.
- **Parametric AI General (`GeneralGenome`, 28 knobs):** Drives both pre-battle deployment and blind WEGO planning across 7 knob groups: *Personality & Stochasticity*, *Deployment & Wing Posture*, *Formation Geometry & Drill*, *Tempo/Risk & King Posture*, *Ranged & Split/Merge Control*, *Command Hierarchy Organization*, and *Role Adaptation / Focus-Fire / Echelon Timing*. Includes presets `GEN_TACTICIAN`, `GEN_AGGRESSIVE`, `GEN_DEFENSIVE`, and GA-evolved `GEN_CHAMPION`, plus runtime `--blue-genome` / `--red-genome` loading and `make train` (`tools/train_general.c`) with battle-level OpenMP parallelism and Hall-of-Fame evaluation.

### Visual Readability & Portraits

- **Tiered Indicator Hierarchy (`scene_draw.c`):** `WEGO_RESOLVE` hides order arrows, formation brackets, and anchor rings by default (hold `Alt` or `Tab` to peek); `WEGO_PLAN` dims unselected orders to ~`25%` opacity while highlighting selected/hovered units. NATO banners run 3-pass screen-space repulsion to stay readable in dense melees.
- **Anti-Spin Silhouettes & Combat Cues:** Visual-only damped `render_facing` (`5.2 rad/s` infantry/archers, `3.0 rad/s` cavalry) with a `< 0.20 m/s` deadzone removes spin jitter without altering physics. Distinct silhouettes show shields, weapon jabs/slash wedges, shield-block sparks, warhorse lances, bows/quivers, and `0.10 s` hit-flash + `0.25 s` knockback death slides.
- **Reactive General Portraits (`portrait_draw.c`):** Geometric vector portraits (`STRATEGIST`, `WARLORD`, `BASTION`) sit in the top-left/top-right HUD corners and dynamically react (`NEUTRAL`, `TRIUMPH`, `ALARMED`) to momentum, routs, casualties, and King danger.

### Engineering Invariants

- **Friendly vs. Enemy Friction:** Keep lower contact friction between friendlies (`mu_friendly`) than against enemies (`mu_enemy`) so rear ranks can step forward to close files while frontlines lock against opposing shield walls.
- **Cavalry Anti-Tunneling Bound:** Substep size must satisfy $v_{\max} \cdot \Delta t_{\text{sub}} < 0.5 \, r_{\min}$ alongside `wall_block_tunnel` so galloping cavalry never tunnel through thin walls or ranks.
- **Stable Agent Indices:** Never swap-pop (`swarm_remove`) dead soldiers mid-battle while mobs/command nodes reference agent indices; mark them `AGENT_DEAD`, exclude them from CSR, and record them in `corpse_density`.
- **Determinism:** Route all simulation randomness through `world_randf(world)` (never `rand()`) and keep OpenMP loops gather-only so `world_state_hash(world)` stays bit-for-bit identical across thread counts.

---

## Balance & Pacing Benchmark

Run the deterministic headless suite (`tools/bench_balance.c`) to verify combat pacing (`40–100 s` / `10–25` WEGO turns), timeout rate (`< 5%`), doctrine parity (`<= 60%` max win rate), intended counters, and AI General matchups:

```sh
make bench                           # 10 fixed seeds/matchup (~590 deterministic battles)
./bench_balance --seeds 12           # custom seed count
```

Latest verified results:
- **5×5 Core Doctrine Round-Robin:** Median duration **104.0 s (26.0 WEGO turns)**, timeout rate **4.4%**, symmetric overall win rates between **40.0% and 57.5%** (`SKIRMISH` 57.5%, `PUSH` 51.2%, `ROTATE` 50.0%, `BRACE` 50.0%, `ELASTIC` 40.0%).
- **Intended Counter Suite (9/9 passing, 0.0% timeouts):** `PUSH` beats thin/rotating lines (`10/0`) and loses to deep `BRACE` (`0/10`); `ROTATE` beats static lines (`10/0`) and loses to timed `CAV+PUSH` shock (`10/0`); `BRACE` stops cavalry charges (`10/0`) and loses to 2-wing flanking (`10/0`); `SKIRMISH` harasses while conceding ground without stalling; `BRACE+CAV` beats Archer-Heavy (`10/0`); and `PIN+FLANK ARCHERS` beats infantry (`7/3`).
- **AI General 3×3 WEGO Round-Robin:** Median duration **58.0 s (14.5 turns)**, **0.0% timeouts** (`Defensive` 75.0%, `Aggressive` 45.0%, `Tactician` 30.0%).

---

## Controls

| Key / Mouse | Action |
| --- | --- |
| `1–8` (`Shift+1–8`) | Select friendly roster unit (hold `Shift` to toggle multi-select) |
| Left-click / Left-drag | Select unit banner/soldier or box-select friendly units |
| `Tab` | During planning: cycle to next unordered friendly unit. During `WEGO_RESOLVE`: hold to peek all active orders |
| `Alt` (hold) | Peek all active orders during `WEGO_RESOLVE` (or `Alt+Left-drag` to pan camera) |
| Right-click / Right-drag | Issue move/attack order, focus-fire/pursue enemy (including routing units), or deploy formation line & facing (with 1-turn reach preview) |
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
| `F5`–`F9` | Load `war_shukai` / `war_ridge_assault` / `war_choke_pass` / `war_hammer_anvil` / `war_castle_siege` |
| `F10` | Generate a fresh procedural random landscape (`war_random`, new seed each press) |
| `WASD`, Mouse wheel, Mid-drag | Pan & zoom camera |
| `F` / `-` `=` / `R` (`Home`) | Focus camera on selection / zoom / reset camera |

---

## CI & Regression Tests

GitHub Actions ([.github/workflows/ci.yml](.github/workflows/ci.yml)) runs `make test`, compiling with `-O2 -fopenmp -Wall -Wextra -Werror -std=c17` and executing:
1. [tools/test_formations.c](tools/test_formations.c) — Arbitrary-$N$ formations ($N \in \{1, 7, 15, 50, 137, 250\}$ across all 5 shapes), file-closing, Roman rank rotation, Shield Wall vs. Cavalry, Skirmish kiting, *Kingdom*-style command hierarchy trade-offs, WEGO simultaneous commits, `GeneralGenome` & `WEGO_DEPLOY`, dynamic King surrender & fleeing pursuit, asymmetric deploy rects & timeout rules, dynamic split/merge & cooldown sync, and **grand landscape physics** (lake impassability & BFS connectivity, wading/forest/bush cavalry drag, solid tree trunks & castle towers, bush concealment, and start-of-battle archer range safety).
2. [tools/test_regression.sh](tools/test_regression.sh) — Bit-for-bit OpenMP determinism (`OMP_NUM_THREADS=1` vs `2` across all 5 fixed battlefields plus `war_random` seeds 1–5), `crossings=0 nan=0` health checks, zero start-of-battle archer sniping assertions, timeout winner checks, and headless PPM render smoke tests.

---

## Upcoming Plan

Prioritized next phases building on the current deterministic WEGO war simulator:

### Phase U1 — True Fog of War & Per-Faction Tactical Threat Maps
- **2.5D Fog of War & Last-Known Ghosts:** Combine `world_terrain_los_clear`, `walls_los_clear`, and smoke density to hide unspotted enemy units behind ridges and canyon walls during `WEGO_PLAN` / `WEGO_RESOLVE`, rendering faded last-known-position markers until re-spotted by cavalry scouts or hilltop overwatch.
- **Per-Faction Threat / Kill-Zone Cost Grid:** Extend `flow_for_goal` Dijkstra costs with per-faction enemy spearwall, archer kill-zone, and high-carnage penalties so flanking orders automatically route around heavy fire and congested melees.

### Phase U2 — Deterministic Turn Replay & Tactical Analytics Overlays
- **WEGO Turn Replay & `.swarmrec` Stream:** Snapshot turn-start state (or seed + order log) so players can instantly replay the previous `4.0 s` resolution turn, scrub back through key clashes, or export compact binary replays decoupled from SDL2.
- **Toggleable Battlefield Heatmaps:** Add hotkey-toggleable overlays in `scene_draw.c` for unit density, morale/panic pressure, corpse-drag / crush pressure, and archer LOS/range arcs, plus click-to-inspect force/stamina/morale breakdowns.

### Phase U3 — Interactive Command Hierarchy Designer & Data-Driven Scenarios
- **In-UI Org Chart & Army Customizer (`WEGO_DEPLOY`):** Let human players configure per-corps command depth (flat instant-reaction strike wings vs. deep panic-resilient decimal trees `5 → 25 → 100 → 1000`) and point-budgeted force compositions before Turn 1.
- **External Scenario & Map Loader:** Load heightfields, wall polylines, deployment zones, and unit rosters from compact text/JSON files so new battlefields (e.g., river bridgehead, walled siege breach, forest ambush) can be authored without recompiling `scenario.c`.

### Phase U4 — Co-Evolutionary AI Generals & Expanded Asymmetric Matchups
- **Elo Ladder & Specialist Genomes (`tools/train_general.c`):** Evolve Attacker/Defender role-specialist and generalist champions against a rolling Hall-of-Fame Elo pool, and add lightweight in-battle opponent adaptation (detecting repeated cavalry flanks or archer focus-fire across WEGO turns).
- **AI Style Re-Centering:** Tune baseline `GEN_TACTICIAN` / `GEN_AGGRESSIVE` / `GEN_DEFENSIVE` utility weights so all three hand-crafted personalities sit closer to ~`50%` in the 3×3 WEGO round-robin while preserving distinct playstyles.

### Phase U5 — Core Library Boundary & Audio Feedback
- **`libswarm_core` Target:** Split pure C17 simulation files (`swarm.c`, `walls.c`, `mob.c`, `ai_general.c`, `scenario.c`) into a zero-dependency static library with a clean read-only SoA view for external renderers or FFI.
- **Tactical Audio Cues:** Add optional lightweight SDL2 audio feedback (order-relay horns, shield-wall impact, bowstring/arrow volleys, rout and King-capture stingers).

---

## License

MIT. See [LICENSE](LICENSE).
