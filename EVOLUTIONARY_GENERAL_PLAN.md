# Evolutionary General, Deployment, Asymmetric Scenarios & Training Plan

Design plan for transforming the rule-based AI generals (`ai_general.c`) into **knob-driven, trainable personalities** (`GeneralGenome`), paired with **pre-battle unit deployment**, **asymmetric terrain/force scenarios**, **on-the-fly team splitting/merging**, **general-specific command hierarchies**, and a **fast headless Genetic Algorithm (GA) trainer**.

---

## 1. Parametric General Knobs (`GeneralGenome`)

Replace the three hardcoded `GeneralStyle` multiplier branches in `ai_general.h` / `ai_general.c` with a flat, bounded `GeneralGenome` struct. Existing styles (`GEN_TACTICIAN`, `GEN_AGGRESSIVE`, `GEN_DEFENSIVE`) become named preset `GeneralGenome` initializers, and any general can be tuned manually or evolved via GA.

### Proposed Knob Groups
1. **Personality & Stochasticity**
   - `w_agg`, `w_def`, `w_tac` (`0.40 – 2.00`): Utility weights for aggressive, defensive, and tactical plays.
   - `randomness` (`0.00 – 0.60`): Per-play score noise and anchor jitter (e.g., `0.05` for rigid tacticians, `0.45` for instinctive chargers).
2. **Pre-Battle Deployment & Wing Posture**
   - `wing_asymmetry` (`-1.00 – +1.00`): Bias toward overloading left/right flank vs symmetric line.
   - `reserve_frac` (`0.00 – 0.45`): Fraction of combat mobs held in rear reserve (`AI_RESERVE` / delayed commitment) until enemy engagement or fatigue.
   - `crest_affinity` (`0.00 – 2.00`): Weight for seizing elevated terrain during deployment and battle.
3. **Formation Geometry & Drill Preferences**
   - `inf_frontage_m` (`7.0 – 18.0`), `inf_ranks` (`2 – 6`): Signature infantry block shape (deep shock column vs wide shield wall).
   - `elastic_flex_m` (`0.0 – 8.0`): `mob_set_formation_flex` yield distance for `DRILL_ELASTIC_HOLD`.
   - `brace_bias` (`0.00 – 1.00`): Preference for `DRILL_BRACE` vs `DRILL_ELASTIC_HOLD` under enemy `DRILL_PUSH`.
   - `rotate_stamina_thresh` (`0.50 – 0.95`): Stamina level at which infantry switches to `DRILL_ROTATE_RANKS`.
4. **Tempo, Risk & King Posture**
   - `cav_delay_prob` (`0.00 – 1.00`), `cav_delay_s` (`0.0 – 3.0`): Wing timing stagger for Hammer & Anvil strikes.
   - `cleanup_broken_frac` (`0.10 – 0.50`): Enemy remaining strength fraction that triggers all-out King capture convergence.
   - `king_guard_radius_m` (`4.0 – 12.0`): Protection radius around friendly King and willingness to commit Royal Guard.
   - `retreat_panic_thresh` (`0.25 – 0.85`): Mean panic threshold to pull a battered mob back behind fresh units.
5. **Ranged & Dynamic Team Control**
   - `archer_standoff_m` (`14.0 – 24.0`), `kite_dist_m` (`8.0 – 16.0`): Archer engagement and fallback distances.
   - `split_flank_thresh` (`0.00 – 1.00`): Tendency to split a healthy mob on the fly to flank/envelop or chase a routing King.
   - `merge_depleted_frac` (`0.00 – 0.50`): Casualties threshold below which two adjacent same-type mobs merge.
6. **Command Hierarchy Organization**
   - `cmd_squad_size` (`5 – 25`), `cmd_group_by` (`1 – 6`), `cmd_hop_delay_s` (`0.2 – 1.2`): Controls flat/fast-reaction vs deep/panic-resilient command trees.

---

## 2. Pre-Start Unit Deployment Phase (`WEGO_DEPLOY`)

Add an optional pre-battle phase (`WEGO_DEPLOY`) before Turn 1 (`WEGO_PLAN_BLUE` / `WEGO_RESOLVE`) so both human players and AI generals can shape the opening disposition:
- **Player Deployment (`main.c` / `scene_draw.c`):**
  - Drag/reposition friendly mobs within their faction's deployment zone.
  - Adjust initial `facing_rad`, `shape` (`FORM_LINE`, `FORM_WEDGE`, `FORM_SQUARE`, `FORM_SKIRMISH`), `frontage_m`, `target_ranks`, and `doctrine` before step 0.
  - Re-snap agents cleanly into their formation slots (`mob_set_formation_auto`) at the new anchor so Turn 1 begins in crisp order without collision spikes.
- **AI Deployment (`world_wego_ai_deploy`):**
  - Uses the general's `GeneralGenome` (`wing_asymmetry`, `reserve_frac`, `crest_affinity`, `inf_frontage_m`, `inf_ranks`) to position vanguard, refused/overloaded wings, archers on high ground, and reserves before Turn 1.

---

## 3. Asymmetric Scenarios (Terrain & Numerical Asymmetry)

Extend `scenario.c` beyond `war_shukai` with scenarios that break mirror symmetry so generals must adapt to uneven odds and ground:
1. **`war_ridge_assault`:** Defender holds an elevated ridge/crest with fewer soldiers (e.g., `0.7×` force); attacker has numerical superiority (`1.4×`) and must flank or absorb uphill stamina drain.
2. **`war_choke_pass`:** Narrow valley/wall pass with flanking high ground; tests `DRILL_BRACE` + `FORM_SQUARE` choke defense vs `FORM_WEDGE` breakthroughs and archer elevation.
3. **`war_hammer_anvil`:** Asymmetric unit composition (e.g., cavalry-heavy mobile force vs infantry-heavy braced phalanx) testing combined-arms counters.
4. **Scenario Metadata for Fair Evaluation:**
   - Store `expected_strength_ratio` or role tags (`attacker` / `defender`) per scenario so the GA fitness function scores performance relative to starting disadvantage rather than raw win count alone.

---

## 4. Dynamic Team Splitting & Merging On the Fly

Leverage existing `mob_split` and `mob_merge` in `mob.h` (`mob.c`) during live WEGO planning and AI turns:
- **Player Controls:**
  - **Split:** Split a selected mob into two equal halves (left/right wings or front/rear echelons), preserving `unit_type`, `doctrine`, and assigning clean `FORM_LINE` slots.
  - **Merge:** Merge two selected adjacent friendly mobs of the same `unit_type` into one cohesive block to restore mass after casualties.
- **AI General Usage:**
  - Driven by `split_flank_thresh` (e.g., split a large unengaged infantry/cavalry mob to wrap an exposed flank or pursue the King while pinning the front) and `merge_depleted_frac` (combine two depleted `< 40%` mobs to prevent routs).
- **Command Tree & WEGO Sync:**
  - Update `CommandNode` links (`mob_id`) and cancel/re-target pending `WegoOrder`s cleanly whenever a mob splits or merges.

---

## 5. General-Specific Command Hierarchy Numbers

Use `world_cmd_build_hierarchy` (`mob.h`) parameterized per general instead of a single uniform tree:
- **Flat / Elite Structure** (e.g., `group_by = 1` or `2`, larger `squad_size`, low total relay delay): Fast pivots and immediate charges, but vulnerable to morale shock if a top commander falls.
- **Deep / Resilient Structure** (e.g., `squad_size = 5`, `group_by = 4` or `5`): Slower multi-hop order propagation (`hop_delay_s`), but high panic resistance and graceful succession when leaders are sniped.
- **Integration:** Wire `ai_general.c` to optionally issue orders through `cmd_node` (or account for `relay_delay_s`) rather than bypassing hierarchies with `CMD_NONE`.

---

## 5.5. Dynamic King Capture/Surrender & Pursuit of Fleeing Soldiers

Refine endgame combat feel and player agency before scaling up asymmetric scenarios and headless GA training:
- **Dynamic King Capture & Surrender (`mob.c`, `mob.h`, `scene_draw.c`):**
  - Keep `ROLE_KING` unkillable by normal HP damage (neither melee nor ranged attacks deal lethal HP damage, and stray arrows never snipe or add capture progress from afar).
  - Melee hits and close-range contact inside the King's encirclement zone directly accelerate `capture` progress.
  - Scale `tick_king_capture` speed by isolation and local odds:
    - **2.5×–3.5× faster capture** once the Royal Guard ring is dead or routed.
    - **Near-immediate surrender (~1–2s)** once friendly active combat strength collapses below `10%–15%` of initial strength and any enemy reaches him, eliminating endgame stalling.
    - Scale capture rate upward with local enemy outnumbering inside the encirclement radius.
  - **Cornered / Surrendering Visual Cues (`scene_draw.c`):** Expose `world_king_isolated(w, faction)`; render a smooth crimson capture arc + track ring, warning-tinted halo, and a lowered/defensive cornered posture (plus surrender indicator at high capture progress) when isolated or under heavy capture pressure.
- **Player Targeting of Fleeing/Routing Soldiers (`mob.c`, `mob.h`, `main.c`):**
  - Allow players to explicitly Right-Click any enemy mob—including fleeing/routing (`AGENT_ROUTING`) soldiers—in both Live and WEGO modes to set an explicit pursuit/focus-fire target (`target_mob`).
  - Pursuing melee units dynamically track the target mob's live centroid (active + routing soldiers), and archers/skirmishers with an explicit `target_mob` fire at routing soldiers inside that unit (while uncommanded/AI default targeting remains unchanged to preserve balance metrics).

---

## 6. Genetic Algorithm (GA) General Trainer (`tools/train_general.c`)

Build a standalone headless C trainer (similar to `tools/bench_balance.c` in `Makefile`, no SDL2 dependency):
- **Genome Representation & Initialization:**
  - Population of `P = 24–48` `GeneralGenome` individuals, seeded from the 3 hand-tuned presets + uniform/Gaussian perturbations within knob bounds.
- **Fitness Evaluation (Anti-Overfitting):**
  - Evaluate each candidate across a **suite of scenarios** (`war_shukai` + asymmetric scenarios), **multiple random seeds**, and **both factions (Blue & Red)**.
  - Play against a **fixed baseline pool** (Tactician, Aggressive, Defensive) plus **Hall-of-Fame champions** from earlier generations to prevent rock-paper-scissors cycling.
  - **Composite Fitness:** Weighted sum of win/draw outcome, King capture speed bonus, friendly casualty ratio (`alive / initial`), and enemy casualties inflicted (normalized by scenario asymmetry).
- **Evolutionary Loop:**
  - Elitism (keep top 2–4 unchanged) + tournament selection + blend/uniform crossover + Gaussian mutation with decaying step size.
  - Log per-generation min/mean/max fitness to CSV and emit the best `GeneralGenome` as a copy-pasteable C struct initializer.

---

## 7. Speeding Up Headless Training (Bypassing Unnecessary Work)

To run thousands of full WEGO battles in seconds/minutes:
1. **Zero-GUI Headless Compilation:** Link only `swarm.c`, `mob.c`, `walls.c`, `scenario.c`, `ai_general.c`, and `tools/train_general.c` (no SDL2, `frames.c`, `render.c`, or `scene_draw.c`).
2. **Disable Diagnostic Metrics:** Call `world_set_skip_metrics(w, 1)` (`mob.h`) during all GA rollouts to skip overlap peak/p99 and pressure accounting.
3. **Early-Exit Battle Termination:** Abort a rollout immediately when `world_king_captured(w, 1 || 2)` is true, when either faction reaches `0` active combat agents, or when a decisive rout occurs—never simulate dead time to `max_steps`.
4. **Conditional Subsystem Bypass:**
   - Skip smoke/fire and exit-routing loops when `world_smoke_enabled(w) == 0` / `world_exit_count(w) == 0`.
   - Skip `walls_los_clear` when `w->walls->count == 0`.
5. **Parallelize Across Battles, Not Inside Small Battles:**
   - For `N ≈ 200–500` agents, OpenMP inner-loop barriers add overhead. Instead, run **single-threaded deterministic rollouts in parallel** across `(genome × scenario × seed)` using `#pragma omp parallel for schedule(dynamic)`—achieving near-linear core scaling with zero lock contention and full L1/L2 cache locality.
6. **Two-Stage Fidelity Screening (Optional):**
   - Screen early generations with reduced physics substeps (e.g., `2` instead of `3–5`) or faster WEGO turn cadence, then **re-validate top elites at full 100 Hz production fidelity** so evolved generals do not exploit coarse-step artifacts.

---

## 8. Suggested Implementation Order & Kickoff Prompt

1. **Phase 1 (Done):** Refactor `ai_general.h/.c` to `GeneralGenome` knobs + preset initializers (`GEN_TACTICIAN`, `GEN_AGGRESSIVE`, `GEN_DEFENSIVE`).
2. **Phase 2 (Done):** Add `WEGO_DEPLOY` pre-battle repositioning + `world_wego_ai_deploy` + general-specific `world_cmd_build_hierarchy` parameters.
3. **Phase 2.5 (Next):** Dynamic `ROLE_KING` capture/surrender scaling + cornered King visual cues (`mob.c`, `scene_draw.c`), plus explicit player targeting/pursuit of fleeing (`AGENT_ROUTING`) soldiers (`mob.c`, `main.c`).
4. **Phase 3:** Add 2–3 asymmetric scenarios in `scenario.c` (`war_ridge_assault`, `war_choke_pass`, `war_hammer_anvil`) and wire dynamic `mob_split` / `mob_merge` for player & AI.
5. **Phase 4:** Implement `tools/train_general.c` with OpenMP battle-level parallelism, `world_set_skip_metrics(w, 1)`, early-exit termination, and Hall-of-Fame evaluation; run training and save top evolved presets.

### Kickoff Prompt (Copy-Paste to Start Implementation)
> Read `EVOLUTIONARY_GENERAL_PLAN.md`, `ai_general.h`, `ai_general.c`, `scenario.c`, and `mob.h`. Implement **Phase 1 & Phase 2** first:
> 1. Introduce `GeneralGenome` in `ai_general.h` / `ai_general.c` with all personality, formation, reserve, timing, split/merge, and hierarchy knobs, keeping `GEN_TACTICIAN`, `GEN_AGGRESSIVE`, and `GEN_DEFENSIVE` as preset `GeneralGenome` initializers so existing behavior and tests remain intact.
> 2. Add `world_wego_ai_deploy` and a `WEGO_DEPLOY` pre-start phase in `main.c` allowing units to be repositioned and re-slotted cleanly before Turn 1, plus general-specific command hierarchy construction via `world_cmd_build_hierarchy`.
> 3. Build and run `make test` and `make bench` to verify zero regressions, then report what changed and ask before starting Phase 3 (asymmetric scenarios + on-the-fly split/merge) and Phase 4 (headless GA trainer).
