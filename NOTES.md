# Notes

## Funnel pour

The default scene drops `POUR_AGENTS` (32) disks of mixed radius, from 1 px up to `AGENT_RADIUS_MAX` (15), through a single-segment funnel into a single-segment beaker. Gravity is `GRAVITY` (25 px/s^2, positive y down). `wall_block_tunnel` stops a step at the first contact so a center cannot cross a segment; `repel_wall` still applies `k`, `c`, and `mu` when an agent is already overlapping. `SWARM_HARDCASE=1` fires 16 mixed-size agents at one thin segment.

# Notes on the d518e51 review

Checked against commit `d518e51` ("walls prototype") of https://github.com/koktszfung/Swarm. Each item below was verified in that snapshot before it was changed.

## Fixed

### Spatial hash rebuilt once per frame

Confirmed. `hashgrid_clear` / `hashgrid_add` ran before the accumulator loop, then every physics substep queried that same membership while positions moved. The grid is now rebuilt from the current positions before each substep, and once more after the last integration so debug queries match the positions being drawn.

### Cell size and contact cutoff were shorter than two large agents

Confirmed. `CELL_DIM` and the contact cutoff were both 20. Spawned radii reach `AGENT_RADIUS_MAX` (15), so a pair can touch at a center distance of 30. The old guard only rejected a single radius above 20, which every spawned agent passed. A 3x3 query only *guarantees* pairs within one cell: centers 19.9 and 40.1 are about 20 apart (an overlap of ~10 for two radius-15 agents) but land two cells apart when the cell is 20, so neither search sees the other.

`CELL_DIM` is now `2 * AGENT_RADIUS_MAX`. The cutoff stays equal to the cell size, and the guard rejects an agent whose diameter would exceed that. Pairs that are merely inside the cutoff and not overlapping still take the existing `delta <= 0` path, so small agents do not gain a long-range force.

### `deps/` was gitignored, so `uthash.h` was not in a clean tree

Confirmed. `.gitignore` ignored `deps/`, and `hashgrid.h` includes `deps/uthash.h`. Nothing else in the tree provided that header. uthash 2.3.0 (one header, BSD-1-Clause) is vendored at `deps/uthash.h` with `deps/uthash.LICENSE`. The ignore rule is now `deps/*` with exceptions for those two files, so other drops in `deps/` stay untracked.

### Negative cell keys

Confirmed on the insert path, under the documented `-O` build. `cell_key` assigned `floorf(...)` straight to `uint64_t` / `uint32_t`. Converting a negative float to an unsigned integer is undefined. With gcc `-O1` and `-O2` that conversion became 0, so a negative cell was stored as key 0. The neighbor walk packed `int32_t` coordinates and looked up a different key, so the agent was never found.

The walk's own packing, `((uint64_t)cx << 32) | (uint32_t)cy` with `cx` already an `int32_t`, is defined and matches a uint32 bitcast of both halves for every int32 value. It was not the broken half. Insert and lookup now both go through `cell_coord` (signed `floorf`) and `cell_key_pack`, and debug reads keys back with `cell_key_cx` / `cell_key_cy`.

### Resource leaks and incomplete failure paths

Confirmed.

- Normal exit destroyed the swarm, the hash grid, the glyph atlas, and the world camera. It did not destroy the walls, the circle atlas, or the screen camera.
- The create-failure check did not test `walls`, and neither failure path destroyed the renderer.
- `hashgrid_create`, `swarm_create`, and `walls_create` leaked the parent struct (and any arrays already allocated) when a later allocation failed or the requested capacity was 0.
- `glyphatlas_create` leaked the atlas if the rect array allocation failed, and a NULL surface or texture was not checked.
- `swarm_reserve` and `walls_reserve` assigned `realloc` results unconditionally, which drops the old block if `realloc` moves it and then fails a later field.

Exit and create-failure now share one cleanup path. Failed creates free whatever they already own. `realloc` updates a pointer only after that call succeeds; capacity changes only if every field grows. A NULL circle or glyph surface/texture is reported and freed instead of being used.

### Walls were drawn for debug and never simulated

Confirmed. `walls_add` stored one segment. The only reader was the `DEBUG_WALLS` cell rasterizer. Physics never loaded `walls`.

The stored data is already a list of segments, which is enough for circle–segment contact. `repel_wall` uses the same `k`, `c`, and `mu` terms as `repel`: distance to the closest point on the segment, spring plus damping along the normal, and the same sliding term. Only the agent accelerates. Each agent tests every segment. That covered the prototype, which stored one segment. The pour scene uses the same call, and `wall_block_tunnel` keeps the center on the incoming side of each segment. The segment is stroked in the world view.

The debug rasterizer is unchanged and still does not write the hash. It was only a visualization of cells near the segment, and it is not the collision broad phase.

### Camera speed depended on frame rate

Confirmed. WASD added `CAMERA_SPEED * PHYSICS_DT` once per rendered frame, so pixels per second scaled with the frame rate (`PHYSICS_DT` is 0.01, not the frame delta). Pan now uses the same clamped frame time as the accumulator (`min(frame, 50 ms)`). Zoom and the debug toggle stay edge-triggered. `PHYSICS_SPEEDUP` still applies only to the simulation.

### Inlined hash queries, and overflow dropped agents

Both confirmed. The 3x3 walk and its key packing were copied in the force loop and in `DEBUG_SWARM_NEIGHBOUR`. Packing now lives in `hashgrid_find`. The two call sites still walk the nine cells; they no longer each build a key.

`hashgrid_add` printed "Pool overflow" or "Cell overflow" and returned, so that agent was absent from every later lookup. A fixed `indextable` row could not grow without moving `HashCell`s that uthash already points at. Cells now come from slabs. Another slab is allocated when the current ones are full, and existing cell pointers stay where they are. Each cell's index list is reallocated when it fills. A full cell or a full pool no longer drops the agent. Running out of memory still logs and skips that insert.

## Also fixed

- Circle sprites are packed starting at index 2, but the sprite index was `(int)roundf(radius * 2 * scale) - 1` stored in a `size_t`. Radius 1, or any radius at low zoom, produced 1 or a negative value and read an uninitialized or out-of-range rect. The index is clamped to the packed range.
- `main.c` includes `<string.h>` and `<math.h>` for `memcpy`, `floorf`, and `fminf` instead of relying on a transitive include.

## Left alone

- The window-edge response and discrete timestep are unchanged, so a fast agent can still tunnel through a thin segment the same way it can tunnel through another agent.
- Sliding friction keeps the sign already used by `repel`, including on walls.
- The disabled debug neighbor lines (`DEBUG_SWARM_NEIGHBOUR` is 0) are still drawn in screen space.
- No teams, combat, or second broad phase were added.
