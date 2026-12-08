# AI General & GA Training: Critical Review & Improvement Plan

This document summarizes how the current WEGO AI general (`ai_general.c` / `ai_general.h`) and evolutionary trainer (`tools/train_general.c`) work, provides a critical assessment of their weaknesses, and lays out a concrete step-by-step plan to fix them.

---

## 1. Current System Overview

### 1.1 AI General (`ai_general.h`, `ai_general.c`)
- **Genome (`GeneralGenome`)**: A 29-parameter struct covering personality multipliers (`w_agg`, `w_def`, `w_tac`, `randomness`), deployment posture (`wing_asymmetry`, `reserve_frac`, `crest_affinity`), formation geometry/drills (`inf_frontage_m`, `inf_ranks`, `elastic_flex_m`, `brace_bias`, `rotate_stamina_thresh`), tempo/King posture, ranged/split/merge thresholds, command hierarchy (`cmd_squad_size`, `cmd_group_by`, `cmd_hop_delay_s`), and role/echelon/focus-fire biases.
- **Pre-Battle Deployment (`world_wego_ai_deploy_genome`)**: Optionally splits large mobs, shifts posture on asymmetric maps, places infantry (center/flanks/reserves), archers (ridge-seeking via `find_zone_crest`), cavalry wings, and the King + Royal Guard ring, then builds the command tree (`world_wego_ai_build_hierarchy_genome`).
- **Per-Turn WEGO Planning (`world_wego_ai_plan_genome`)**:
  1. Gathers visible mob centroids, velocities, panic, stamina, and pinning state (`gather_mob_intel`).
  2. Runs dynamic merge/split reorganization (`ai_try_dynamic_reorg`, turn >= 2).
  3. Steers the friendly King behind the army center of mass.
  4. Loops over each combat mob independently, scores unit-specific `AiPlay` candidates, adds uniform noise (`randomness * 20.0f`), picks the top play, applies anchor jitter, and queues a `WegoOrder` with command-hierarchy relay latency.

### 1.2 Evolutionary Trainer (`tools/train_general.c`)
- Evolves a `GeneralGenome` population (default `--pop 24 --gens 12 --elite 3 --seeds 1`) across 4 scenarios (`Shukai`, `Ridge Assault`, `Choke Pass`, `Hammer & Anvil`) on compact ~280-agent arenas (`--suite compact`) using OpenMP battle-level parallelism.
- Uses tournament selection (`k = 3`), BLX-alpha / uniform crossover, and decaying Gaussian mutation against 3 hand-tuned presets + a 4-slot Hall-of-Fame ring buffer (`HOF_MAX = 4`).
- Runs Stage 2 validation on 24 full-scale (2000-agent) battles (`4 scenarios × 2 sides × 3 baselines × 1 seed`).

---

## 2. Critical Assessment

### 2.1 Weaknesses in `ai_general.c`
1. **No Army-Level Coordination (Myopic Per-Mob Scoring)**: Each mob is scored in isolation with no shared target reservation or deconfliction (except a single `king_rescuer_assigned` flag). Multiple infantry mobs can pile onto the same pinned enemy while leaving flanks exposed, and multiple cavalry units can chase the same archer target.
2. **Blind Straight-Line Movement & Centroid-Only Perception**: `gather_mob_intel` reduces wide formations to centroids `(cx, cy)`, distorting front-to-front contact distances, `pinned_by` checks (`< 12.0m`), and square/kite triggers. Movement steps blindly along the centroid vector without wall/choke awareness on maps like `war_choke_pass`.
3. **Hardcoded Magic Constants & Dominated/Handicap Genome Knobs**: Arbitrary base scores (`90.0f`, `74.0f`, `58.0f`, `56.0f`, `10.0f`) and additive bonuses fight the personality multipliers. Worse, `GEN_CHAMPION` converged to boundary exploits/zeroed handicaps (`randomness = 0.023`, `cav_delay_s = 0.000`, `inf_ranks = 2`, `split_flank_thresh = 1.000`, `cmd_hop_delay_s = 0.264`), proving several genes are strictly dominated or pure self-handicaps.
4. **No Temporal Memory (Turn-to-Turn Ping-Ponging)**: Every 4s turn (`WEGO_TURN_STEPS = 400`), the planner forgets prior orders. Cavalry mid-flank can abruptly switch to frontal charges or disengages as soon as a threshold flickers.
5. **Hardcoded 800×600 Map Constants**: Fallback King positions (`95.0f` / `705.0f`), center coordinates (`300.0f` / `400.0f`), and cavalry swing bounds (`70.0f..530.0f`) are hardcoded to an 800×600 arena.

### 2.2 Weaknesses in `tools/train_general.c`
1. **Confounded, Under-Sampled Evaluation**: With `--seeds 1`, each candidate plays only 8 battles per generation, and opponent assignment (`(gen * 3 + sc_id + side * 2 + sd) % opp_total`) pairs different scenarios with different opponents—confounding fitness with matchup luck.
2. **Broken Champion Selection**: `overall_best` is tracked across non-comparable generations (shifting HoF + seeds) and then explicitly discarded (`(void)overall_best;`), returning `pop[0]` from the final generation even if that generation regressed.
3. **Tiny Budget & Premature Convergence**: `pop = 24, gens = 12` is far too small for a 29D search space; seeding 75% of the initial population near the 3 presets plus `k = 3` tournament selection collapses diversity early.
4. **Compact-to-Full Sim-to-Real Gap**: Training on ~280-agent compact maps (`substeps = 2`, `skip_metrics = 1`, `fast_open_flow = 1`) does not match 2000-agent crowd jamming and frontage dynamics (especially `inf_ranks = 2` and choke points).
5. **Tiny FIFO Hall-of-Fame & Noisy Validation**: `HOF_MAX = 4` evicts older strong opponents every 4 generations, inviting strategy cycling. Stage 2 validation uses only 24 battles (1 seed per matchup), giving ~±17% confidence intervals on win rate.

---

## 3. Step-by-Step Improvement Plan

### Phase 1: Fix Trainer Integrity & Evaluation Rigor (`tools/train_general.c`)
- **Step 1.1 — Stratified Opponent Evaluation**: Replace the modulo opponent rotation with a full round-robin across all active opponents (or at least all 3 baselines + sampled HoF) using Common Random Numbers (`seed` fixed per `(gen, sc_id, side, opp_idx, sd)`), so every candidate is judged on identical matchups.
- **Step 1.2 — Fix Final Champion Selection**: Remove the unused `overall_best` dead code. At the end of training, run a dedicated multi-seed benchmark on the top-K candidates from the final generation and the Hall of Fame to select the true champion.
- **Step 1.3 — Expand Hall of Fame**: Increase `HOF_MAX` from `4` to `12–16` and prune by age/diversity rather than a 4-slot FIFO ring buffer.
- **Step 1.4 — Statistically Valid Stage 2 Benchmark**: Increase validation from 1 seed (24 battles) to at least 5–10 seeds per `(scenario, side, baseline)` (120–240 battles), and print per-opponent win rates and 95% confidence intervals.

### Phase 2: Fix AI General Coordination, Geometry & Memory (`ai_general.c`, `ai_general.h`)
- **Step 2.1 — Eliminate Map-Size Hardcoding**: Replace hardcoded `800×600` constants (`300.0f`, `400.0f`, `70.0f..530.0f`, `95.0f`/`705.0f`) with expressions derived from `WIN_WIDTH`, `WIN_HEIGHT`, and `world_deploy_zone`.
- **Step 2.2 — Edge-Aware Perception**: Update `gather_mob_intel` to record approximate bounding radius / frontage extent per mob so `dist_m`, `pinned_by`, square triggers, and kiting use edge-to-edge distance rather than raw centroids.
- **Step 2.3 — Army-Level Target Allocation & Saturation Caps**: Add a pre-scoring pass in `world_wego_ai_plan_genome` that tracks assigned attackers/flankers per enemy mob (`assigned_count[64]`). Penalize or cap redundant assignments so units spread across threats instead of dogpiling one target.
- **Step 2.4 — Turn-to-Turn Hysteresis**: Store each mob's last chosen play type and target mob (e.g., on `Mob` or a per-faction AI state table) and apply a `+10–15%` commitment bonus to prevent 4-second turn-to-turn ping-ponging.
- **Step 2.5 — Wall / Choke-Aware Waypointing**: When line-of-sight between a mob and its chosen `anchor` is blocked by a wall (`world_point_near_wall` / segment intersection), route the intermediate anchor toward the nearest clear choke/gap rather than pushing straight into the wall.

### Phase 3: Clean Up Genome Space & Upgrade Optimizer (`ai_general.h`, `tools/train_general.c`)
- **Step 3.1 — Separate Tactical Genes from Handicap Genes**: Fix `randomness` and `cmd_hop_delay_s` as general-difficulty/style settings (or couple `cmd_hop_delay_s` to a squad-size/officer cost) instead of letting the optimizer trivialize them to `0`. Tie `cav_delay_s` specifically to coordinated Hammer & Anvil timing rather than unconditioned delay.
- **Step 3.2 — Normalize Play Scoring**: Rescale all `AiPlay` base scores into normalized `[0, 1]` tactical feature terms weighted by `w_agg`, `w_def`, and `w_tac` so personality weights produce smooth, interpretable behavioral shifts.
- **Step 3.3 — Upgrade Search Algorithm to Sep-CMA-ES**: Replace the basic `pop=24, gens=12` BLX-alpha GA with Separable CMA-ES (`Sep-CMA-ES`) over the continuous bounded genome, giving automatic per-dimension step-size adaptation and much higher sample efficiency.
- **Step 3.4 — Multi-Fidelity Screening (Compact → Full)**: Screen each generation on `--suite compact`, then promote the top 20–25% of candidates to full-scale 2000-agent rollouts before updating elites/CMA-ES distribution, closing the sim-to-real gap.

### Phase 4: Verification & Re-Training
- **Step 4.1 — Unit & Regression Checks**: Run `make test` / `tools/test_formations` to verify no regressions in deployment, splitting/merging, or formation clamping.
- **Step 4.2 — Re-Train & Benchmark `GEN_CHAMPION`**: Run the upgraded trainer with multi-seed validation, update `GEN_CHAMPION` in `ai_general.c` only if it beats all baselines across full-scale 2000-agent scenarios with statistically significant margins, and record the before/after metrics in `builds.log` or `docs/`.
