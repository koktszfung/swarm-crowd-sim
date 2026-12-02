# Swarm

A 2D particle swarm in C and SDL2. Agents are a structure of arrays, overlaps use Helbing contact forces (body force, damping, and sliding friction), and a spatial hash is the broad phase. Segment walls use the same contact force.

This repository is a copy of [Swarm](https://github.com/koktszfung/Swarm) by Don Kok, taken from commit `d518e51` ("walls prototype"). The original project is MIT licensed; see [LICENSE](LICENSE). Fixes after that snapshot are listed in [NOTES.md](NOTES.md).

## Build

Windows, [MSYS2](https://www.msys2.org/) `ucrt64`, with SDL2 and SDL2_ttf installed:

```sh
gcc *.c -o main.exe -g -O -Wall -Wextra -std=c17 -LC:/msys64/ucrt64/lib -IC:/msys64/ucrt64/include/SDL2 -lmingw32 -lSDL2main -lSDL2 -lSDL2_ttf
```

`deps/uthash.h` is vendored (Troy D. Hanson, BSD-1-Clause; see [deps/uthash.LICENSE](deps/uthash.LICENSE)). A clean checkout includes that header. The Windows font tried first is `C:\Windows\Fonts\ARIAL.TTF`. If that file is missing, a few common system fonts are tried next.

The default scene is a pour. Agents spawn above a funnel, fall under constant gravity (`GRAVITY` in `common.h`, positive y downward), and collect in the beaker. The funnel and beaker are layered circle–segment walls so the soft contact spring can hold them. WASD pans the camera, `-` and `=` zoom, Tab toggles the debug overlay, and R resets the camera.

`SWARM_SECONDS` quits after a wall-clock duration, `SWARM_LOG` writes a per-frame csv, and `SWARM_SUMMARY` writes the run summary. `SWARM_NOVSYNC=1` skips vsync. `SWARM_COUNT` overrides the default agent count.

The Python files are standalone sketches from the original project (circle raster, packing, neighbor stencil). They are not part of the build.

## License

MIT. See [LICENSE](LICENSE). The vendored uthash header keeps its own BSD-1-Clause terms.
