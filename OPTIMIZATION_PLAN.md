# Optimization Sub-Plan (Milestone W2: 220 → 5,000+ Soldiers)

## 1. Measured Baseline (`war_king`, `SWARM_WEDGE=1`, `seed=7`, `1000` steps)
- **Hardware:** 2-core Linux VM (`nproc = 2`), `-O2 -std=c17`
- **Current speed:** **`8.593 ms/step`** for **`N = 220` agents** (`~39 µs / agent / step`, slightly faster than 1× real-time at `dt = 10 ms`)
- **Target after W2:**
  - `N = 220` (`war_king`): **`< 0.6 ms/step`** (**~15× speedup**, `~2.5 µs / agent / step`)
  - `N = 2,000` (`war_cannae`): **`< 6 ms/step`** (faster than real-time on 2 cores; `< 2 ms/step` on an 8-core desktop)
  - `N = 5,000` (multi-wing *Kingdom* battle): **`< 15–20 ms/step`** (fast offline MP4 rendering, real-time on 8+ cores)
- **Hard Invariant:** All 4 legacy CI checks (`door`, `settle`, `compress`, `funnel`) must remain bit-for-bit identical (`crossings = 0`, `nan = 0`).

---

## 2. Root-Cause Bottlenecks Identified in Current Code

| # | Bottleneck | Current Cost | Why It Happens |
|---|---|---|---|
| **1** | **TTC + 2.5D Terrain LOS Raymarch at 100 Hz** (`compute_ttc_forces` → `agent_can_see` → `world_terrain_los_clear`) | ~45–55% of step | Runs every step over a `7×7`–`9×9` stencil (`rings = 3..4`) and raymarches the heightfield on every neighbor pair — even for soldiers 2 m apart or locked in formation/melee |
| **2** | **6× Spatial Hashgrid Rebuilds + Bucket Chasing per Step** (`rebuild_hash` + `hashgrid_find`) | ~20–25% of step | Rebuilds dynamically-allocated `HashGrid` once in `world_step` + 4 more times inside `step_evac_physics` substeps, even though an agent moves only `0.006 m` per substep; every stencil lookup hashes `(cx, cy)` and chases pointers |
| **3** | **Slow Forces & Terrain Re-Evaluated Inside All 5 Substeps** (`step_evac_physics`) | ~15–20% of step | Recomputes `expf()` social forces, wall social forces, and bilinear terrain gradients 5× per step (500 Hz) instead of 1× per step (100 Hz), and keeps `AGENT_DEAD`/`AGENT_CAPTURED` in grid cells |
| **4** | **100 Hz Morale Contagion (`tick_panic_contagion`)** | ~8–10% of step | Scans a `5×5`–`7×7` neighborhood + LOS checks every 10 ms for a cognitive state that evolves over seconds |
| **5** | **Per-Frame Terrain Re-Rendering (`frames.c`)** | Video bottleneck | Recomputes hillshading, bilinear height interpolation, and contour detection for all `480,000` pixels on every single output frame instead of pre-baking static terrain once |

---

## 3. Phased Optimization Sub-Plan

### Sub-Phase O1 — Algorithmic Frequency & Short-Circuiting *(Est. 4×–6× speedup, lowest risk)*
1. **Decimate Cognitive & Predictive Loops:**
   - Run `tick_panic_contagion` at **10 Hz** (`step_count % 10 == 0`, scaling `dt` by `10×`) instead of 100 Hz.
   - Run `compute_ttc_forces` at **20 Hz** (`step_count % 5 == 0`, reusing cached `ttc_ax/ay`) instead of 100 Hz.
2. **Prune Unnecessary TTC & LOS Checks:**
   - Skip `compute_ttc_forces` for `arrived`, `AGENT_DEAD`, `AGENT_CAPTURED`, and `MODE_FORMATION` soldiers.
   - Remove 2.5D terrain heightfield raymarching from short-range (`< 4 m`) TTC neighbor checks (reserve `world_terrain_los_clear` for long-range scouting, ranged fire, and Leader auras).
   - Skip `walls_los_clear` completely when `w->walls->count == 0` (open battlefields).
3. **2-Tier Force Splitting in `step_evac_physics`:**
   - Compute slow forces once per step (100 Hz) into `slow_ax/ay` (`expf` social repulsion, wall social, terrain slope gravity/traction).
   - Inside the inner substeps (reduced from `5` to `3` substeps for combat, `dt_sub = 0.00333 s`), run **only** drive damping + stiff elastic `repel_helbing` contacts + integration.
   - **Rebuild spatial grid ONCE per step** (not inside every substep) and **exclude `AGENT_DEAD` / `AGENT_CAPTURED`** from the spatial grid so corpses never pollute neighbor loops.

### Sub-Phase O2 — Flat Counting-Sort CSR Spatial Grid *(Est. 2×–3× additional speedup)*
- Add a cache-friendly, zero-allocation **Uniform CSR Grid** (`cell_count[]`, `cell_start[]`, `sorted_agents[]`, plus optional `sx/sy/svx/svy` permutation) for `evac_physics` / combat mode (keeping legacy `hashgrid` untouched for the 4 legacy CI checks).
- Every `3×3` neighbor query becomes a direct contiguous array slice `for (int k = cell_start[c]; k < cell_start[c + 1]; ++k)` — zero hash collisions, zero pointer chasing, full L1/L2 hardware prefetching.

### Sub-Phase O3 — Lock-Free Deterministic OpenMP Multithreading *(Scales linearly with CPU cores)*
- Compile with `-fopenmp`.
- Rewrite the inner contact loop from symmetric pair writes (`a1 > a2`, which creates write-races across threads) to **gather-only per-agent accumulation** (each thread writes exclusively to `a` while reading neighbors `b` in its `3×3` CSR cells):
  - **Zero mutexes / zero atomics.**
  - **100% bit-for-bit deterministic** regardless of thread count (`1`, `2`, `8`, `16` cores)!
- Parallelize `prefer_direction`, `compute_ttc_forces`, `tick_panic_contagion`, and `step_evac_physics`.

### Sub-Phase O4 — Rendering & Battlefield Scale-Up (`2,000–5,000` Soldiers)
1. **Pre-Baked Terrain Cache in `frames.c`:** Render hillshaded terrain + contours once into a cached RGB buffer and `memcpy` per frame (~10× faster frame dumps).
2. **Parameterizable Battlefield Bounds + Camera Zoom:** Allow scenarios like `war_cannae` (`N = 2,000`) to use a larger world (e.g., `1600×1200` px = `64 m × 48 m`) mapped cleanly into the output video frame.
3. **Benchmark & Verification Suite (`--bench-war`):**
   - Measure `ms/step` at `N = 220`, `N = 1,000`, `N = 2,000`, and `N = 5,000`.
   - Render a **2,000-soldier Battle of Cannae (`war_cannae`)** video showing convex center compression + double envelopment + encirclement collapse.

---

## 4. Execution Order & Checkpoints
1. **Implement O1** → re-measure `war_king` (`N = 220`, target `< 1.5 ms/step`), verify all 4 CI checks + `war_king` A/B outcomes.
2. **Implement O2 (CSR Grid)** → re-measure `N = 220` & `N = 2,000` (target `< 0.6 ms/step` at 220, `< 8 ms/step` at 2,000).
3. **Implement O3 (Deterministic OpenMP)** → verify `hash(1 thread) == hash(2 threads)` and measure scaling.
4. **Implement O4 (Terrain Cache + `war_cannae` 2,000-soldier demo)** → render comparison video & save benchmark results.
