# Integrating `swarm-crowd-sim` into a 2D War Simulator

This document outlines how to adapt and embed the physics, crowd cognition, hazard, and spatial-indexing systems built in `swarm-crowd-sim` (Phases 1–3) into a 2D tactical or historical war simulator (e.g., top-down melee/pike-and-shot, Napoleonic/line-battle, or modern urban CQB).

---

## 1. Direct System Mapping (Evacuation → 2D War Sim)

Most mechanisms needed for realistic large-scale 2D warfare are already implemented in `swarm-crowd-sim` and map cleanly to battlefield mechanics:

| Existing `swarm-crowd-sim` System | Codebase Location | 2D War Sim Role |
| :--- | :--- | :--- |
| **Metric SoA + Heterogeneous Mass + Helbing Contacts** | `swarm.h`, `swarm.c` (`repel_helbing`), `mob.c` (`step_evac_physics`) | **Shield-wall pushing (*othismos*), cavalry charge momentum, choke-point defense.** Heavy armored infantry (`mass = 110 kg`) physically displace light skirmishers (`65 kg`); Coulomb + viscous friction locks melee frontlines in narrow gaps. |
| **Torso Orientation & Contact Torque** | `Swarm.theta`, `omega`, `torque` (`swarm.h`, `mob.c`) | **Facing arcs & flanking.** Determines whether a hit lands on a soldier's shielded front arc vs. exposed flank/rear, and aligns weapon/firing cones. |
| **Radial Crush Pressure & `AGENT_FALLEN`** | `World.pressure`, `Swarm.crush_time`, `AGENT_FALLEN` (`mob.c`) | **Battlefield crush, trampling & corpse obstacles.** Encircled formations (e.g., Cannae) suffer crush incapacitation; fallen/dead soldiers remain physical obstacles that slow charges and disrupt ranks. |
| **TTC Predictive Avoidance** | `compute_ttc_forces` (`mob.c`) | **Smooth friendly maneuvering.** Allows columns to pass through friendly ranks, skirmishers to fall back through infantry gaps, and squads to march without clumping—while disabled/inverted against enemies during a charge. |
| **200° FOV & Grid-Accelerated Wall LOS** | `walls_los_clear` (`walls.c`), `agent_can_see` (`mob.c`) | **Spotting, ranged LOS, cover & ambush.** Blocks ranged fire and visual detection behind fortifications, buildings, and corners in $O(1)$ per check via `Walls` CSR spatial grid. |
| **Dynamic Panic Contagion** | `Swarm.panic`, `tick_panic_contagion` (`mob.c`) | **Morale, suppression & chain-routs.** Panic rises from nearby casualties, flank attacks, incoming fire, and visible routing allies; crossing a threshold flips soldiers into a contagious rout. |
| **Pre-Evacuation Delay + Social Proof** | `Swarm.pre_evac`, `tick_pre_evac` (`mob.c`) | **Command & Control (C2) order lag.** Orders from an officer/bugler ripple across a formation with reaction delay, accelerated as soldiers see adjacent squadmates move. |
| **Social Groups (`group_id`)** | `mob_assign_groups`, `refresh_groups` (`mob.c`) | **Fireteams / squads / buddy pairs.** Keeps squads cohesive, prevents fast individuals from outrunning heavy weapons/officers, and shares morale/routing decisions. |
| **Wall-Respecting 2D Smoke Grid** | `tick_smoke`, `world_smoke_at_pos` (`mob.c`) | **Black-powder smoke, artillery dust, smoke grenades & burning terrain.** Blocks LOS, degrades ranged accuracy, slows movement (Jin curve), and drives AI flanking via smoke-penalized Dijkstra. |
| **Multi-Exit Dynamic Routing** | `tick_exits_and_routing`, `flow_for_goal` (`mob.c`) | **Retreat paths, breach selection & objective switching.** Routing units pick the safest unblocked retreat edge; assault squads dynamically pivot from blocked/heavy-fire breaches to open flanks. |

---

## 2. Architecture: Embedding `swarm-crowd-sim` as a Core Library

### 2.1 Separate Simulation Core from SDL2 Frontend
Split the C sources into two clean targets:
- **`libswarm_core` (zero external dependencies, pure C17 + `-lm`):**
  `swarm.c`, `walls.c`, `hashgrid.c`, `mob.c` (plus new `combat.c`, `formation.c`).
- **Host Game / Viewer:** Links `libswarm_core` statically or via C ABI (FFI from Rust/C++/Go/C#/Godot GDExtension/Unity Native Plugin, or your own OpenGL/SDL2 renderer).
- **Zero-copy rendering:** Expose read-only pointers to the SoA arrays (`x`, `y`, `theta`, `r`, `state`, `faction`, `panic`, `hp`) so the renderer uploads them straight into an instanced GPU vertex buffer each frame.

### 2.2 Tick-Rate Stratification (Scaling to 5,000–20,000 Soldiers)
Keep the existing `PHYSICS_DT = 0.01 s` outer step, but stagger subsystems by physical timescale:

| Subsystem | Rate | Reason |
| :--- | :---: | :--- |
| **Helbing contact physics + wall tunnel block** | 200–400 Hz (`2–4` substeps) | Stability for stiff shield-wall compression & cavalry impact |
| **Formation slot steering + TTC avoidance** | 20–50 Hz (every 2–5 steps) | Human reaction time (~200 ms); big CPU win at 10k+ units |
| **Melee / ranged combat resolution** | 10 Hz (every 10 steps) | Attack swings, hit rolls, knockback impulses, morale shocks |
| **Morale contagion & C2 order ripple** | 10–20 Hz | Smooth rout propagation without per-substep overhead |
| **Smoke diffusion & threat-map Dijkstra** | 2–5 Hz | Tactical pathing around kill zones & smoke clouds |

---

## 3. Minimal Data & Code Extensions Needed

### 3.1 Per-Soldier Combat & Allegiance Fields (`Swarm`)
Add lightweight SoA arrays to `Swarm` (`swarm.h` / `swarm.c`):
```c
uint8_t *faction;     /* 0 = Blue, 1 = Red, ... */
uint8_t *unit_type;   /* INFANTRY, SPEAR, ARCHER, CAVALRY, OFFICER */
float   *hp;          /* health points */
float   *stamina;     /* 0..1; drains in melee/sprinting, lowers speed & combat skill */
float   *armor;       /* damage reduction */
float   *attack_cd;   /* melee/reload cooldown (s) */
float   *slot_x, *slot_y; /* assigned world-space formation slot */
```
Extend `Swarm.state`:
```c
#define AGENT_ACTIVE   0  /* marching / holding formation */
#define AGENT_FALLEN   1  /* knocked down / trampled */
#define AGENT_PRE_EVAC 2  /* awaiting C2 order reaction */
#define AGENT_COMBAT   3  /* engaged in melee */
#define AGENT_ROUTING  4  /* broken morale, fleeing to retreat edge */
#define AGENT_DEAD     5  /* corpse obstacle (optional decay) */
```

### 3.2 Faction-Aware Steering & TTC (`mob.c`)
Modify `compute_ttc_forces` and `social_on` to check `faction[a] == faction[b]`:
- **Friendly–Friendly:** Keep full TTC predictive avoidance + reduced intra-squad repulsion (`0.35×`) so ranks stay tight yet fluid when reforming or letting skirmishers pass through.
- **Friendly–Enemy (Engaging / Charging):** Disable TTC avoidance and social repulsion so soldiers close to physical contact (`d <= r_a + r_b`), letting `repel_helbing` resolve the literal physical collision and pushback!
- **Friendly–Enemy (Skirmishing / Routing):** Keep TTC + strong flee steering so archers kite and routers push past or away from enemies.

### 3.3 Formation Slot Steering (Extending `Mob`)
Currently a `Mob` steers all members toward a single goal (`MODE_GOAL`) or heading (`MODE_HEADING`). Add `MODE_FORMATION`:
- Store formation anchor `(cx, cy)`, facing angle `dir_theta`, width (files), spacing `(dx, dy)`, and shape (`LINE`, `PHALANX`, `WEDGE`, `SQUARE`, `SKIRMISH`).
- Each tick, compute `(slot_x[a], slot_y[a])` for each alive member (skipping dead/routing soldiers so rear ranks automatically **step forward to fill gaps** in the frontline!).
- In `prefer_direction`:
  - If far from the formation anchor (> 6 m), follow the unit's Dijkstra `flow_for_goal(cx, cy)` around walls/obstacles.
  - Once near the anchor, steer directly to `(slot_x[a], slot_y[a])` with proportional arrival damping (`slow_radius ≈ 1.5 m`).
  - Align `theta[a]` toward the formation's `dir_theta` when holding position!

### 3.4 Combat Resolution Module (`combat.c`)
Run a clean pass at 10 Hz using the existing `HashGrid`:
- **Melee:** For each `AGENT_ACTIVE`/`AGENT_COMBAT` soldier `a`, scan 3×3 hashgrid cells for closest enemy `b` within weapon reach (`r[a] + r[b] + reach`).
  - **Charge bonus:** Relative closing velocity along normal `v_n` × `mass[a]` adds impact damage and knockback impulse (makes downhill & cavalry charges devastating!).
  - **Flank / Rear multiplier:** Check `dot(dir_to_a, facing(theta[b]))`. Front = shielded (`1.0×`), flank = `1.6×`, rear = `2.5×` damage + large morale shock!
  - **Morale shock:** On hit or kill, add `panic[b] += shock`, and pulse nearby friendlies of `b` within 4 m (`panic += 0.12` on seeing a comrade fall).
- **Ranged / Firepower:** For archers/muskets/rifles with `attack_cd <= 0`:
  - Verify LOS with `walls_los_clear(walls, xa, ya, xb, yb)`.
  - Sample `world_smoke_at_pos` along the ray to penalize accuracy in smoke.
  - Either spawn a lightweight SoA projectile (for arrows/artillery with flight time & arc) or resolve hitscan suppression (for modern CQB), adding local suppression to `panic` even on near-misses!

### 3.5 Morale, Officers & Rout Cascades (Extending `tick_panic_contagion`)
Reuse `tick_panic_contagion` directly as the **morale engine**:
- **Panic increases from:** nearby friendly deaths, taking flank/rear damage, sustained crush pressure, incoming ranged suppression, low stamina, and seeing visible friendlies in `AGENT_ROUTING`.
- **Panic decreases from:** being near an alive `OFFICER` / standard-bearer (rally aura within 6 m), high unit cohesion (surrounded by steady friendlies), and cover.
- **Rout trigger:** When `panic[a] > 0.85` (hysteresis: rallies only if `panic[a] < 0.45` and safe), switch `state[a] = AGENT_ROUTING` and assign `exit_choice[a]` to the nearest friendly map-edge retreat zone via the existing `exits[]` system!

### 3.6 Tactical Threat Map & Cover-Aware Pathfinding
Generalize `w->ground` + `w->smoke` into a **per-faction Threat / Cost Grid** (`FLOW_W × FLOW_H`):
- Base `ground[c]` encodes terrain cost (road `0.7`, grass `1.0`, mud/uphill `2.2`, shallow water `3.0`).
- Add dynamic **enemy threat / kill-zone cost** (cells under enemy ranged fire or occupied by enemy spearwalls) and **smoke obscuration**.
- Because `flow_for_goal` already runs weighted Dijkstra over `ground[ni]`, flanking units automatically **route around kill zones and use smoke/cover** without any extra pathfinding code!

---

## 4. Key Engineering Gotchas to Watch Out For

1. **Melee Lock-In vs. Rank Rotation:** High Helbing friction (`mu`, `kappa`) is awesome for holding a shield wall, but if too high between *friendlies*, rear ranks can't step up to replace fallen front-rankers. Use **lower friction between friendlies** (`mu_friendly = 0.15`) and **higher friction against enemies** (`mu_enemy = 0.65`).
2. **Cavalry / High-Speed Tunneling:** Keep `wall_block_tunnel` active and ensure `substeps` scales so `v_max * dt_sub < 0.5 * r_min` (e.g., at `10 m/s` cavalry gallop and `r = 0.25 m`, `dt_sub <= 0.005 s` — already satisfied by 4 substeps!).
3. **Agent Indexing on Death:** Do **not** call `swarm_remove` mid-battle if squads/officers hold agent indices (since `swarm_remove` swap-pops the last index). Instead, mark dead soldiers `AGENT_DEAD`, zero their velocity, optionally keep them as low-friction obstacles for N seconds, and only compact dead slots at safe checkpoints or reuse slots from a free-list.
4. **Determinism for Multiplayer & Replays:** Keep all combat RNG routed through `world_randf(world)` (never `rand()`) and iterate agents/pairs in deterministic index order so `world_state_hash(world)` stays bit-for-bit identical across lockstep clients and replays.

---

## 5. Recommended Integration Sequence

1. **2.5D Terrain Foundation (Slopes & Cliffs)** *(implemented)*: Heightfield + cliff extraction, Tobler slope speed + traction/gravity, anisotropic Dijkstra, 2.5D ridge LOS, and ballistic cliff falls.
2. **Extract `libswarm_core`** and add `faction`, `hp`, `stamina`, `slot_x/y`, and `AGENT_COMBAT`/`AGENT_ROUTING`/`AGENT_DEAD`.
3. **Add `MODE_FORMATION`** (line/phalanx/wedge slot assignment + gap filling) and faction-filtered TTC.
4. **Add `combat.c` (melee + facing arcs + charge momentum + high-ground bonus)** wired into `panic` morale shocks and rout-to-exit transitions.
5. **Add ranged fire + smoke/ridge LOS obscuration + per-faction threat cost fields** for tactical flanking and urban CQB.

---

## 6. 2.5D Terrain: Slopes, Ridges & Cliffs

Integrating elevation into a 2D crowd/war simulator is cleanest as a **2.5D hybrid layer**—keeping the 2D SoA spatial hash and contact solver while evaluating elevation $z(x, y)$ where it affects movement, forces, pathfinding, and visibility.

### 6.1 Hybrid Representation
- **Heightfield (`World.height[FLOW_W * FLOW_H]`, in meters):** Bilinearly interpolated at any `(x, y)` with central-difference gradient $\mathbf{g} = (\partial z/\partial x, \partial z/\partial y)$. Smooth hills, valleys, ridges, and ramps need zero extra wall segments.
- **Cliffs (Auto-extracted or explicit directed edges):** Any cell transition with $|\Delta z| > \Delta z_{\text{cliff}}$ or $\|\mathbf{g}\| > \tan(\theta_{\max})$ (e.g., $35^\circ$) acts asymmetrically:
  - **Bottom (uphill side):** Impassable wall segment (`repel_wall_helbing` + `wall_block_tunnel`)—nobody can climb a vertical cliff.
  - **Top (cliff lip):** Blocked in pathfinding + cliff-edge avoidance for calm agents; if extreme crush/push force knocks an agent over the lip, they enter `AGENT_FALLING` with ballistic vertical integration ($z, v_z$, $a_z = -9.81\text{ m/s}^2$) until landing at $z \le z_{\text{ground}}(x, y)$ (triggering `AGENT_FALLEN` / fall damage if landing $|v_z|$ is high).

### 6.2 Slope Physics & Biomechanics
Given terrain gradient $\mathbf{g} = \nabla z$ and directional slope $s_{\parallel} = \mathbf{e}_{\text{des}} \cdot \mathbf{g}$:
- **Tobler's Walking Speed Curve:** $v_{\text{eff}}(s_{\parallel}) = v_0 \cdot e^{-3.5 |s_{\parallel} + 0.05|}$ (peaks at $-5\%$ gentle downhill; halves on steep climbs and brakes on steep descents), scaled by horizontal projection $\cos\theta = 1 / \sqrt{1 + \|\mathbf{g}\|^2}$.
- **Downslope Gravity & Foot Traction:** Downslope acceleration $\mathbf{a}_g = -g \frac{\mathbf{g}}{1 + \|\mathbf{g}\|^2}$ is resisted by static boot traction up to $\mu_{\text{boot}} g \cos\theta$. Excess gravity (steep scree/mud, or staggered/fallen agents) slides bodies downhill and gives uphill defenders a natural anchoring advantage in shield-wall pushes.

### 6.3 Anisotropic (Directional) Pathfinding
Because `flow_for_goal` runs Dijkstra backward from the goal (`node` → `ni`), the walking agent moves from `ni` to `node` with elevation change $\Delta z = z(\text{node}) - z(\text{ni})$:
- Reject edges where $|\Delta z| > \Delta z_{\text{cliff}}$ or $|s_{\text{edge}}| > s_{\max}$ (automatically routes around cliffs and up ramps/passes).
- Weight traversable edges by $1 / v_{\text{tobler}}(s_{\text{edge}}) = e^{3.5 |s_{\text{edge}} + 0.05|}$ so switchbacks and gentler passes emerge naturally.

### 6.4 2.5D Line-of-Sight (Reverse-Slope & High Ground)
Pair `walls_los_clear` with a heightfield raymarch (`world_terrain_los_clear`) comparing straight 3D ray height $z_{\text{ray}}(t) = (z_0 + h_{\text{eye}})(1 - t) + (z_1 + h_{\text{eye}})t$ against $z_{\text{ground}}(x(t), y(t))$:
- Unlocks **reverse-slope defense** (troops behind a ridge crest are hidden from enemy fire/spotting) and **high-ground overwatch** (hilltop archers see over lower ranks).

