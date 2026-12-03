# Swarm

## Authorship

Authorship: This project was created by Tsz-Fung Kok (@koktszfung) together with AI. The original prototype is koktszfung/Swarm; the bug fixes, gravity funnel demo, wall anti-tunneling, and later work in this repository were written by AI coding agents (Cursor) directed and reviewed by Tsz-Fung Kok.

A 2D particle swarm in C and SDL2, extended with mobs for crowd control. Agents are a structure of arrays. Overlaps use Helbing contact forces (body force, damping, and sliding friction), and a spatial hash is the broad phase. Segment walls use the same contact force, and a swept test stops a centre from crossing a wall in one tick. Crowd mobs add a driving force and a short-range anisotropic repulsion on top of those contacts. Gravity is per scenario: the funnel uses it, top-down crowd scenes do not.

This repository is a copy of [Swarm](https://github.com/koktszfung/Swarm) by Don Kok, taken from commit `d518e51` ("walls prototype"). The original project is MIT licensed; see [LICENSE](LICENSE). Fixes after that snapshot are listed in [NOTES.md](NOTES.md).

## Build

Windows, [MSYS2](https://www.msys2.org/) `ucrt64`, with SDL2 and SDL2_ttf installed:

```sh
gcc *.c -o main.exe -g -O -Wall -Wextra -std=c17 -LC:/msys64/ucrt64/lib -IC:/msys64/ucrt64/include/SDL2 -lmingw32 -lSDL2main -lSDL2 -lSDL2_ttf
```

Linux, with the SDL2 and SDL2_ttf development packages:

```sh
gcc *.c -o main -g -O -Wall -Wextra -std=c17 -lSDL2 -lSDL2_ttf -lm
```

`deps/uthash.h` is vendored (Troy D. Hanson, BSD-1-Clause; see [deps/uthash.LICENSE](deps/uthash.LICENSE)). A clean checkout includes that header. The Windows font tried first is `C:\Windows\Fonts\ARIAL.TTF`. If that file is missing, a few common system fonts are tried next.

The default scene is the gravity funnel: mixed-size agents (about 1–15 px) pour through single-segment walls into a beaker (`GRAVITY` in `common.h`, positive y downward). Number keys: 0 funnel, 1 door, 2 settle, 3 lanes, 4 circle pit, 5 two doors, 6 make way, 7 phantom jam, 8 desire paths, 9 herd. WASD pans the camera, `-` and `=` zoom, and R resets it. Tab cycles the selected mob, right-click sets that mob's goal, and a left-drag selects agents (G turns the selection into a mob). Space pauses and `.` steps one physics tick. F1 toggles the debug overlay.

`SWARM_SECONDS` quits after a wall-clock duration, `SWARM_LOG` writes a per-frame csv, and `SWARM_SUMMARY` writes the run summary. `SWARM_NOVSYNC=1` skips vsync. `SWARM_COUNT` overrides the funnel agent count. `SWARM_HARDCASE=1` shoots mixed-size agents at one thin segment.

## Headless

Physics steps use a fixed `dt` of 0.01 s. The RNG is seeded, so the same seed repeats the same state.

```sh
./main --headless --scenario door --seed 7 --steps 1200 --csv door.csv
```

Scenarios: `funnel`, `door`, `settle`, `lanes`, `compress`, `circle_pit`, `two_doors`, `make_way`, `phantom_jam`, `desire_paths`, `herd`, `sandbox`, `hardcase`. `--steps` counts physics steps. `--frames dir --stride 5` writes PPM frames.

`compress` is the contact check: 200 agents, goal at the centre, no slow or stop radius, panic 1, for about 10 s. Overlap is `max(0, r_i+r_j-d)/min(r_i,r_j)` on every near pair every step. The settle run stays at 0 because `SLOW_RADIUS` covers the spawn disc and the drive never pushes through the repulsion. `compress` is where contact is supposed to happen.

Keep-right is off by default. `mob_set_keep_right(world, id, weight)` adds a drift to the right of the flow direction. No scenario turns it on. The lanes run therefore has `keep_right` 0. In that run the best order during the crossing beats a shuffled baseline, but the time average over the whole shared-interval window stays close to the baseline. Sustained lanes in this corridor need that optional bias; the social force alone does not hold them.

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

Also: `mob_spawn_disc`, `mob_set_waypoints`, `mob_follow`, `mob_orbit`, `mob_attract`, `mob_flee`, `mob_disperse`, `mob_make_way`, `mob_hold`, `mob_stop`, `mob_set_speed`, `mob_set_panic`, `mob_set_aggression`, `mob_set_keep_right` (default 0), `mob_set_approach`, `select_rect`, `select_radius`, `mob_from_selection`, `mob_merge`, `mob_split`, `mob_despawn_at_sink`, `mob_destroy`.

Crowd scenes use a pale ground, navy walls, and one colour per mob. The headless frames add a serif title, a caption line, and a small stats card. Check logs live in `data/`.

The Python files are standalone sketches from the original project (circle raster, packing, neighbor stencil). They are not part of the build.

## License

MIT. See [LICENSE](LICENSE). The vendored uthash header keeps its own BSD-1-Clause terms.
