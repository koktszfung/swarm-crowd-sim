# Swarm

[![build](https://github.com/koktszfung/swarm-crowd-sim/actions/workflows/ci.yml/badge.svg)](https://github.com/koktszfung/swarm-crowd-sim/actions/workflows/ci.yml)

## Authorship

Authorship: This project was created by Tsz-Fung Kok (@koktszfung) together with AI. The original prototype is koktszfung/Swarm; the bug fixes, gravity funnel demo, wall anti-tunneling, and later work in this repository were written by AI coding agents (Cursor) directed and reviewed by Tsz-Fung Kok.

A 2D/2.5D particle swarm, metric evacuation simulator, and medieval combined-arms war simulator in C17, SDL2, and OpenMP. Agents are stored as a Structure of Arrays (`swarm.c`). Legacy crowd scenes use Helbing contact forces with a spatial hash (`hashgrid.c`), while evacuation and war scenarios use a cache-packed flat CSR spatial grid, 2-tier force splitting, Clash-Zone Substep LOD, and bit-for-bit deterministic OpenMP parallelism (`mob.c`). Segment walls (`walls.c`) use swept anti-tunneling and 2D LOS raycasting. Interactive SDL2 rendering (`render.c`) and headless PPM capture (`frames.c`) share a single canonical world renderer (`scene_draw.c`).

This repository is a copy of [Swarm](https://github.com/koktszfung/Swarm) by Don Kok, taken from commit `d518e51` ("walls prototype"). The original project is MIT licensed; see [LICENSE](LICENSE). Fixes after that snapshot are listed in [NOTES.md](NOTES.md). Design docs: [EVACUATION_PLAN.md](EVACUATION_PLAN.md), [WAR_SIM_INTEGRATION.md](WAR_SIM_INTEGRATION.md), and [OPTIMIZATION_PLAN.md](OPTIMIZATION_PLAN.md).

## Build & Test

Linux (with SDL2, SDL2_ttf, and OpenMP):

```sh
make          # builds ./main with -O2 -fopenmp -Wall -Wextra -Werror -std=c17
make test     # runs tools/test_regression.sh (legacy CI hashes, OpenMP determinism, evac/war checks)
make debug    # unoptimized debug build (-O0 -g)
make asan     # AddressSanitizer + UBSan build
```

Windows, [MSYS2](https://www.msys2.org/) `ucrt64`, with SDL2 and SDL2_ttf installed:

```sh
gcc *.c -o main.exe -O2 -fopenmp -Wall -Wextra -std=c17 -LC:/msys64/ucrt64/lib -IC:/msys64/ucrt64/include/SDL2 -lmingw32 -lSDL2main -lSDL2 -lSDL2_ttf -lm
```

`deps/uthash.h` is vendored (Troy D. Hanson, BSD-1-Clause; see [deps/uthash.LICENSE](deps/uthash.LICENSE)). A clean checkout includes that header. The Windows font tried first is `C:\Windows\Fonts\ARIAL.TTF`. If that file is missing, a few common system fonts are tried next.

The default scene is the gravity funnel: mixed-size agents (about 1–15 px) pour through single-segment walls into a beaker (`GRAVITY` in `common.h`, positive y downward). Number keys: 0 funnel, 1 door, 2 settle, 3 lanes, 4 circle pit, 5 two doors, 6 make way, 7 phantom jam, 8 desire paths, 9 herd. WASD pans the camera, `-` and `=` zoom, and R resets it. Tab cycles the selected mob, right-click sets that mob's goal, and a left-drag selects agents (G turns the selection into a mob). Space pauses and `.` steps one physics tick. F1 toggles the debug overlay.

`SWARM_SECONDS` quits after a wall-clock duration, `SWARM_LOG` writes a per-frame csv, and `SWARM_SUMMARY` writes the run summary. `SWARM_NOVSYNC=1` skips vsync. `SWARM_COUNT` overrides the funnel agent count, and `SWARM_N` overrides agent counts in evacuation and war scenarios. `SWARM_HARDCASE=1` shoots mixed-size agents at one thin segment.

## Headless

Physics steps use a fixed `dt` of 0.01 s. The RNG is seeded and OpenMP loops are gather-only, so the same seed repeats bit-for-bit across `OMP_NUM_THREADS=1` and multi-threaded runs.

```sh
./main --headless --scenario war_shukai --seed 1 --steps 2600 --csv shukai.csv --frames /tmp/frames --stride 10
```

Scenarios:
- **Legacy crowd & benchmarks:** `funnel`, `door`, `settle`, `lanes`, `compress`, `circle_pit`, `two_doors`, `make_way`, `phantom_jam`, `desire_paths`, `herd`, `sandbox`, `hardcase`.
- **Metric Evacuation & 2.5D Terrain:** `evac_fis` (Phase 1 Faster-Is-Slower arching & crush), `evac_lanes` (Phase 2 predictive TTC counterflow), `evac_react` (Phase 2 social-proof pre-evacuation wave), `evac_smoke` (Phase 3 dynamic smoke diffusion, family groups & multi-exit rerouting), `evac_terrain` (2.5D heightfield slopes, cliff falls & ridge LOS).
- **Medieval Combined-Arms War Simulator:** `war_ridge` (2.5D ridge defense & flanking), `war_king` (Leaders, King capture & vanguard succession), `war_cannae` (2,000+ soldier elastic Cannae double envelopment), `war_shukai` (2,200-soldier Shukai Plains combined-arms battle: elastic center shield wall, 2.5D hilltop archers with parabolic ballistic volleys, heavy cavalry wing charges, reactive Reserve General, and Kings on both sides).

`--steps` counts physics steps. `--frames dir --stride K` writes PPM frames.

`compress` is the contact check. Agents are placed on a hex lattice a fraction of a pixel inside contact, inside a box fitted to that lattice, and then held. Overlap is `max(0, r_i+r_j-d)/min(r_i,r_j)`. The settle run stays at 0 because `SLOW_RADIUS` covers the spawn disc and the drive never pushes through the repulsion. On seed 7, `compress` ends with about two thirds of the agents touching, peak overlap 0.061 radii, and `clamp_hits` 0 both with and without `SWARM_CLAMP_CONTACTS=1`.

Keep-right is off by default. `mob_set_keep_right(world, id, weight)` adds a drift to the right of the flow direction. No scenario turns it on. The lanes run therefore has `keep_right` 0. The best order during the crossing beats a shuffled baseline, but the time average stays close to the baseline (`forms=0`). A denser try (`SWARM_LANE_N=70`, `SWARM_ANISO=0.05`, `SWARM_VNOISE=6`) also stays at `forms=0`. Sustained lanes in this corridor need that optional bias.

Circle-pit spin on the HUD is `px²/s` (the mean of `x * vy - y * vx` for the moshers). Seed 7 ends near 3317 px²/s, with an empty core.

Desire paths: seeds 7 and 11 both wear the shortcut. Their ground-cost grids correlate at 0.90. The flow lengths are 552 px and 560 px, against a paved corner of 760 px, so it is the same route and not the same length. Seed 21 is 536 px.

Two doors, panic 0.35, 60 agents, five desired speeds and three seeds: time to 90% exited falls as `v0` rises (about 16.5 s at v0 22, 8.5 s at 45, 5.4 s at 80, 4.4 s at 110, 3.8 s at 140). The same fall shows up on a narrower door with a stiffer contact (`SWARM_FIS=1`: 10.1 s at v0 30 down to 2.8 s at v0 140). Faster-is-slower does not appear in this model, so it is not the two-doors caption. Final hashes match across speeds once everyone has been snapped to the exit pose; the per-agent exit times in `data/exits_v*_s*.csv` are what show that `v0` took effect. At the default panic (0.85, seed 7, 16 s) the doors are 10 and 41, which is the herding the caption states. A 1000 s run at panic 1 does finish, 37 and 35.

Phantom jam: the smoothed density is `docs/phantom_jam.png`. The unwrapped centroid of the density excess moves at -40.2 px/s while the mean along-track speed is +16.8 px/s.

`./main --bench` writes `data/bench.csv`. Each row is physics alone, one batched disc render (a pre-rendered disc drawn with `SDL_RenderGeometry`, plus heading ticks), and end-to-end: one physics step and one render per frame, no vsync. On this machine that end-to-end rate is 190.9 fps at 5k, 93.2 fps at 10k, and 39.9 fps at 20k. The interactive HUD prints the last physics step in milliseconds next to the frame rate.

## Mobs

A mob is a group of agents that share parameters and a weighted mix of behaviours. Goals are a cached grid flow field (Dijkstra from the goal, wall cells blocked), rebuilt when the walls change. Each behaviour contributes a desired velocity. The driving term is `(v0 * e - v) / tau`, plus `A * exp((r_ij - d_ij) / B)` weighted toward neighbours in front. Soft contacts and wall forces are unchanged.

```c
MobParams crowd = {
    .v0 = 60.0f, .tau = 0.5f, .r_min = 4.0f, .r_max = 6.0f,
    .A = 200.0f, .B = 1.5f, .panic = 0.0f, .aggression = 1.0f,
    .cohesion = 0.1f, .colour = 0xFF5A5A
};
MobId mob = mob_create(world, crowd);
mob_spawn_rect(world, mob, 80, region_rect(40, 40, 220, 400), 1);
mob_set_goal(world, mob, vec2(700, 300));
```

Also: `mob_spawn_disc`, `world_place_in_mob`, `mob_set_waypoints`, `mob_follow`, `mob_orbit`, `mob_attract`, `mob_flee`, `mob_disperse`, `mob_make_way`, `mob_hold`, `mob_stop`, `mob_set_speed`, `mob_set_tau`, `mob_set_panic`, `mob_set_aggression`, `mob_set_keep_right` (default 0), `mob_keep_right`, `mob_set_approach`, `world_set_contact`, `select_rect`, `select_radius`, `mob_from_selection`, `mob_merge`, `mob_split`, `mob_despawn_at_sink`, `mob_destroy`.

```c
mob_set_speed(world, mob, 80.0f);
mob_set_tau(world, mob, 0.4f);
mob_set_panic(world, mob, 0.5f);
mob_set_keep_right(world, mob, 0.0f);
mob_flee(world, mob, vec2(100.0f, 300.0f), 140.0f);
```

Crowd scenes use a pale ground, navy walls, and one colour per mob. Discs are anti-aliased and carry a short heading tick. `C` cycles colour by mob, speed, or pressure. The headless frames add a serif title, a caption line, and a small stats card. `--shot` writes a 1280×800 frame with the mob list. `--record` writes an 18 s 1080×1920 h264. Check logs live in `data/`, including `data/checks.txt`.

## Controls

| Key | Action |
| --- | --- |
| 0–9 | funnel, door, settle, lanes, circle pit, two doors, make way, phantom jam, desire paths, herd |
| Space | pause |
| `.` | one physics step |
| `[` `]` | simulation speed |
| Tab | cycle the selected mob |
| Up / Down | which mob field is edited: v0, tau, panic, keep-right |
| Left / Right | change that field |
| Drag | select agents |
| G | group the selection into a mob |
| Right click | set the selected mob's goal |
| F / T | flee from / attract toward the mouse |
| Y | disperse for 2 s |
| P | toggle panic |
| U | follow the first selected agent |
| C | colour by mob, speed, or pressure |
| F1 | debug overlay |
| WASD, `-` `=`, R | pan, zoom, reset the camera |

## Scenes

![funnel](docs/funnel.png)
![door](docs/door.png)
![settle](docs/settle.png)
![lanes](docs/lanes.png)
![compress](docs/compress.png)
![circle pit](docs/circle_pit.png)
![two doors](docs/two_doors.png)
![make way](docs/make_way.png)
![phantom jam](docs/phantom_jam.png)
![desire paths](docs/desire_paths.png)
![herd](docs/herd.png)

The phantom-jam density diagram is [docs/phantom_jam_density.png](docs/phantom_jam_density.png). The bench curve is [docs/bench.png](docs/bench.png).

## Architecture & Recent Milestones

- **Unified Rendering (`scene_draw.c` / `scene_draw.h`):** Both interactive SDL2 (`render.c`) and headless PPM capture (`frames.c`) share a single `DrawOps` world renderer (`scene_draw_world`), guaranteeing full visual parity for 2.5D terrain contours, smoke plumes, fire cores, exits, group tethers, unit silhouettes (Infantry shields, Archer bows, Cavalry warhorses & lances), Leader pennants, King halos & capture arcs, 3D parabolic ballistic arrow volleys, and macro unit strength banners.
- **CPU Engine (`mob.c`):** Flat counting-sort CSR spatial grid with contiguous packed hot arrays (`csr_x/y/vx/vy/r/mass/agg/faction`), 2-tier slow/fast force splitting, Clash-Zone Substep LOD (`in_contact`), and lock-free OpenMP parallel steering & Helbing contacts (`~2.9 µs/agent` at 4,000+ soldiers, bit-for-bit deterministic across thread counts).
- **Combined-Arms & Tactical AI (`mob.c`, `scenario.c`):** Elastic Push-of-War (`mob_set_formation_flex`), Reactive Generals (`AI_HOLD_COUNTER`, `AI_RESERVE`), Heavy Cavalry charge momentum & knockback (`UNIT_CAVALRY`), 2.5D LOS Archers (`UNIT_ARCHER`), frontline stamina recovery & fatigue cadence, and King encirclement surrender.

## Build check

GitHub Actions (`.github/workflows/ci.yml`) builds with `-Wall -Wextra -Werror` and runs the door, settle, compress, and funnel headless checks. Locally, `make test` runs [tools/test_regression.sh](tools/test_regression.sh) covering all 4 legacy CI hashes, OpenMP 1-vs-2 thread determinism on `war_shukai`, and all 9 `evac_*`/`war_*` scenarios.

The Python files are standalone sketches from the original project (circle raster, packing, neighbor stencil). They are not part of the build.

## License

MIT. See [LICENSE](LICENSE). The vendored uthash header keeps its own BSD-1-Clause terms.
