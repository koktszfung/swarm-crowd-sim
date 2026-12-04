# Real-Life Evacuation Simulation Roadmap

A phased plan to evolve `swarm-crowd-sim` from a 2D pixel-space particle/mob sandbox into a physically credible, socially realistic evacuation simulator with an analytical visualization layer.

---

## Video Review Workflow (Between Major Phases)

At the end of every phase, we capture short **6–10 second, 30 fps** clips from deterministic headless runs so we can visually inspect emergent behavior and compare phases side-by-side:
- **Clip capture:** `./main --headless --scenario <name> --seed <S> --steps <N> --frames <dir> --stride 3` piped/encoded with `ffmpeg` into `.mp4` (H.264) and lightweight `.gif` / `.webp` previews.
- **Side-by-side comparisons:** Use `ffmpeg` `hstack` to compare key regimes directly (e.g., *Calm $v_0$ vs. Panicked $v_0$* for Faster-Is-Slower, *Before vs. After* for lane formation, *Open vs. Smoke-Blocked Exit* for dynamic rerouting).
- **Progress tracking:** Record benchmark numbers and clip links in each phase section below as work completes.

---

## Phase 1: Real-Life Evacuation Physics & Biomechanics

**Goal:** Replace unitless soft-spring collisions with physically grounded, stable high-stiffness crowd physics that reproduces **doorway arching**, **Faster-Is-Slower (FIS)**, realistic **mass/crush pressure**, and scales to complex floorplans.

- [x] **1.1 Metric Scale & Heterogeneous Mass**
  - Add per-agent `mass` array in `Swarm` (`swarm.h` / `swarm.c`), defaulting to `1.0f` for legacy scenarios so existing CI checks (`door`, `settle`, `compress`, `funnel`) remain intact, and realistic mass (e.g., 55–95 kg, correlated with radius) for evacuation scenarios.
  - Add `world_set_evac_physics(world, enabled, substeps, px_per_meter)` so evacuation scenarios operate in calibrated metric units (`1 m = 25 px`).
- [x] **1.2 Substepped Stiff Contact Solver (Arching & Faster-Is-Slower)**
  - Add configurable physics substeps (`6` substeps -> `dt_sub = 0.00167 s`) so stiff Helbing contacts ($k = 1.2\times 10^5\text{ N/m}$, $\kappa = 2.4\times 10^5\text{ kg/(m·s)}$, damping $c$) and resistive Coulomb static/sliding friction stay numerically stable without blowups.
  - Add **wall social repulsion** ($A_w e^{(r_i - d_{iw})/B_w}$) and **wall tangential friction** ($\kappa_w$) in `repel_wall_helbing` so agents keep natural clearance when calm and lock/arch realistically against doorframes under high panic.
- [x] **1.3 Elliptical / Oriented Bodies (Torso Rotation)**
  - Add `theta` (heading/torso angle), `omega` (angular velocity), and `torque` to `Swarm`, driven by heading alignment and tangential contact friction torques, rendered as oriented shoulders + heads in `frames.c`.
- [x] **1.4 Physical Crush Pressure & Fallen Obstacles**
  - Compute true physical radial contact force (Newtons) per agent in `world->pressure`, plus sustained crush exposure tracking (`crush_time`).
  - Add `AGENT_FALLEN` state when sustained radial crush exceeds a threshold (`world_set_crush_limits`), turning crushed agents into stationary physical obstacles.
- [x] **1.5 Wall Spatial Grid Broad Phase**
  - Index wall segments into a uniform CSR spatial grid in `Walls` (`walls_build_grid`, rebuilt when `wall_epoch` bumps) so `repel_walls_helbing` and `wall_block_tunnel` run in $O(1)$ local queries instead of $O(W)$ per agent.
- [x] **1.6 Phase 1 Validation & Video**
  - Added `evac_fis` metric benchmark scenario demonstrating **Faster-Is-Slower** both with pure friction arching (`SWARM_CRUSH_N=0`: throughput peaks at $v_0 = 3.5\text{ m/s}$ with 62 exited and drops to 48 at $4.5\text{ m/s}$ and 40 at $5.5\text{ m/s}$) and with crush incapacitation (79 exited / 0 fallen at $3.0\text{ m/s}$ vs. 62 / 6 fallen at $4.0\text{ m/s}$ and 13 / 18 fallen at $5.0\text{ m/s}$).
  - Verified all 4 CI checks (`door`, `settle`, `compress`, `funnel`) pass with `-Wall -Wextra -Werror`, 0 NaNs, and 0 wall crossings.
  - Generated side-by-side Phase 1 showcase video (`v0 = 3.0 m/s` vs. `v0 = 4.5 m/s`).

---

## Phase 2: Agent Reactions to Nearby People

**Goal:** Move from purely reactive distance repulsion to anticipatory human collision avoidance and individual behavioral diversity.

- [x] **2.1 Time-to-Collision (TTC) Predictive Avoidance**
  - Implemented Karamouzas et al. (2014) Universal Power Law ($E(\tau) \propto \tau^{-2} e^{-\tau/\tau_0}$) in `compute_ttc_forces` (`mob.c`) alongside `mob_set_heading` for open-corridor flow.
  - Verified emergent **self-organizing counterflow lanes** in `evac_lanes` with `keep_right = 0`: `best_order = 0.833`, `mean_order = 0.741` (vs. `0.491` shuffled baseline, gap `+0.250`), and flow speed up **+38.4%** (`0.927 m/s` vs. `0.670 m/s` reactive baseline).
- [x] **2.2 Field-of-View (FOV) & Wall Occlusion**
  - Added grid-accelerated `walls_los_clear` (`walls.c`) and `world_set_fov(w, half_angle_deg, wall_occlusion)` (`mob.c`) so TTC avoidance, social repulsion, and social proof respect a 200° human peripheral FOV occluded by walls while physical contacts remain 360°.
- [x] **2.3 Per-Agent Heterogeneity & Pre-Evacuation Delay**
  - Promoted `v0`, `pre_evac`, and `mobility` (`ADULT`, `CHILD`, `ELDERLY`, `ASSISTED`) to per-agent SoA arrays in `Swarm` (`swarm.h` / `swarm.c`), populated via `mob_assign_heterogeneous`.
  - Implemented `AGENT_PRE_EVAC` state and **social-proof acceleration** (`world_set_social_proof` / `tick_pre_evac`) so seeing nearby evacuees accelerates reaction timers and propagates an evacuation wave across rooms.
- [x] **2.4 Phase 2 Validation & Video**
  - Verified `evac_lanes` (TTC OFF vs. ON) and `evac_react` (independent delays vs. social-proof wave) with 0 NaNs, 0 wall crossings, and all 4 CI checks green.
  - Generated two side-by-side Phase 2 showcase videos (`phase2_ttc_lanes` and `phase2_social_proof`).

---

## Phase 3: Evacuation Cognition, Social Groups & Hazards

**Goal:** Model realistic multi-room building evacuations with dynamic decision-making, social ties, and spreading hazards.

- [x] **3.1 Dynamic Panic Contagion**
  - Added per-agent dynamic arousal/panic `swarm->panic[i]` in `[0, 1]` updated by `tick_panic_contagion` (`mob.c`) from local smoke, radial crush pressure, and wall-occluded visible panicked neighbors, with calm decay in clear air.
- [x] **3.2 Social Groups (Families / Couples / Assisted)**
  - Added `group_id`, `mob_assign_groups`, `refresh_groups`, group speed matching to slowest member, regroup cohesion steering, reduced intra-group social repulsion (`0.35x`), and consensus exit voting so families stay together (`group_spread_m = 0.65 m`).
- [x] **3.3 Dynamic Multi-Exit Routing & Congestion Awareness**
  - Added multi-exit registry (`world_add_exit`, `world_set_exit_open`, `world_set_dynamic_routing`) and utility-based periodic exit re-evaluation (`tick_exits_and_routing`) combining smoke-penalized Dijkstra distance, exit queue length, exit smoke density, familiarity, and switching hysteresis.
- [x] **3.4 Smoke & Fire Hazard Grid**
  - Added wall-respecting 2D smoke diffusion grid (`tick_smoke`, `world_enable_smoke`, `world_add_fire`), Jin's visibility-speed slowdown (up to -55% in dense smoke), and translucent smoke/fire + group-tether rendering in `frames.c`.
- [x] **3.5 Phase 3 Validation & Video**
  - Added multi-room `evac_smoke` benchmark: dynamic rerouting raises 25 s evacuees by **+40%** (`66` vs. `47`), pivots `62` evacuees cleanly to the South exit when fire blocks East, cuts final mean panic from `0.99` to `0.62`, and keeps family spread at `0.65 m` with 0 NaNs and 0 wall crossings.
  - Generated side-by-side Phase 3 showcase video (`phase3_smoke_rerouting`).

---

## Phase 4: Rich Visualization & Evacuation Analytics

**Goal:** Build a clear, informative visual and analytical layer on top of the high-speed C simulation core.

- [ ] **4.1 Decoupled Snapshot / Replay Stream**
  - Export compact binary frame snapshots (`.swarmrec`) and/or live stream so the C engine stays fast while supporting rich native or web-based viewers.
- [ ] **4.2 Spatial Analytics Heatmaps**
  - Toggleable **Fruin Density (ped/m², LOS A–F)**, **Crowd Turbulence / Pressure** ($\rho \cdot \text{Var}(\mathbf{v})$), **Velocity Streamlines**, and **Smoke/Hazard** overlays.
- [ ] **4.3 Oriented Humanoid Rendering & Agent Inspector**
  - Render agents as oriented **shoulder ellipses + heads**, pressure rings, group tethers, and fallen states.
  - Click-to-inspect overlay showing driving, TTC avoidance, and contact force vectors + FOV cone.
- [ ] **4.4 Live Evacuation Dashboard (RSET & Floorplan Authoring)**
  - Real-time RSET curve (% evacuated vs. time), per-exit throughput, peak crush force, fallen count, and JSON/SVG floorplan loader with interactive mid-sim hazard/door controls.
- [ ] **4.5 Phase 4 Validation & Video**
  - Maintain ≥ 60 fps at 5k–10k agents; generate full Phase 4 showcase video.

---

## Progress Log

- **Baseline (Phase 0):** Initial codebase audited; builds cleanly with `-Wall -Wextra -Werror`. All 4 CI headless checks pass. Baseline `two_doors` shows no Faster-Is-Slower ($t_{90}$ decreases monotonically with $v_0$).
