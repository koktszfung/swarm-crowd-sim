# Phase 4: Sep-CMA-ES Multi-Fidelity Re-Training & Validation Report

This report records the Phase 4 verification, re-training, and before/after benchmark results for `GEN_CHAMPION` following the improvement plan in `docs/AI_GENERAL_IMPROVEMENT_PLAN.md`.

---

## 1. Training Configuration

- **Optimizer**: Separable CMA-ES (`Sep-CMA-ES`) over 27 tactical genes in normalized `[0, 1]^27` space with mirrored/antithetic sampling, CSA global step-size adaptation, and diagonal covariance scaling (`tools/train_general.c`).
- **Fixed Difficulty Knobs**: `randomness = 0.120f`, `cmd_hop_delay_s = 0.450f` (held strictly fixed; no handicap zeroing).
- **Multi-Fidelity Budget**:
  - `lambda = 16`, `gens = 8` (128 candidate evaluations, `mu = 8`, `sigma0 = 0.24`, `seed = 2026`).
  - **Stage A (Compact Screening)**: Stratified round-robin + Common Random Numbers (CRN) across all 4 scenarios (`war_shukai`, `war_ridge_assault`, `war_choke_pass`, `war_hammer_anvil`) × 2 sides × (3 baselines + 1 sampled HoF opponent) at `max_time = 60s` (`substeps = 2`), ~3,968 compact battles.
  - **Stage B (Full 2000-Agent Promotion)**: Top candidates each generation (`4` in Gen 1, `2` in Gens 2–8) promoted to full 2000-agent rollouts (`3600` steps, `substeps = 2`, 24 battles/candidate across all 4 scenarios × 2 sides × 3 baselines), 432 full 2000-agent promoted battles.
  - **Champion Selection Playoff**: 9 deduplicated finalists (`CMA-Mean`, `FinalGen#1..2`, `HoF(g1..g7)`) evaluated on full 2000-agent rollouts (`5400` steps, 24 battles each = 216 full battles) and cross-checked on a 7-way decisive 96s playoff (48 battles each = 336 battles).

### Per-Generation Training Trajectory (`phase4_train.csv`)

| Gen | Compact Min | Compact Mean | Compact Max | Full-2000 Max (3600s) | Sigma | HoF Size |
|---:|---:|---:|---:|---:|---:|---:|
| 1 | `+0.032` | `+0.608` | `+1.423` | `+0.428` | `0.223` | 1 |
| 2 | `-0.155` | `+0.422` | `+0.976` | `+0.399` | `0.207` | 2 |
| 3 | `+0.150` | `+0.641` | `+1.521` | `+0.420` | `0.193` | 3 |
| 4 | `+0.221` | `+0.764` | `+1.287` | `+0.413` | `0.188` | 4 |
| 5 | `+0.236` | `+0.912` | `+1.396` | `+0.409` | `0.188` | 5 |
| 6 | `+0.463` | `+1.011` | `+1.452` | `+0.413` | `0.181` | 6 |
| 7 | `+0.489` | `+0.924` | `+1.704` | `+0.392` | `0.172` | 6 |
| 8 | `+0.635` | `+1.008` | `+1.399` | `+0.392` | `0.166` | 7 |

*(Note: Gen 1 faced the 3 fixed baselines; Gens 2–8 added a sampled Hall-of-Fame champion every generation. Population minimum climbed monotonically from `-0.155` in Gen 2 to `+0.635` in Gen 8 while `sigma` converged smoothly from `0.240` to `0.166`.)*

---

## 2. Finalist Selection (`HoF(g4)`)

In the 5400-step full 2000-agent playoff, early/mid HoF entries outperformed late compact-overfit candidates (`HoF(g1)` `#1` at `+0.436`, `HoF(g4)` `#2` at `+0.419`, vs `FinalGen#1` `#9` at `+0.394`), confirming the sim-to-real gap and validating both the expanded Hall of Fame and multi-fidelity selection.

Cross-evaluation at full 96-second duration (`9600` steps, Seed 0) and on the 7-way decisive 96s playoff (48 battles/finalist) identified **`HoF(g4)`** as the Pareto-dominant Champion:
- **#1 overall on full 2000-agent 96s Seed 0**: Fit `+0.448`, Surv `78.0%`, `1` King capture (`war_choke_pass` `+0.503`), outscoring both `HoF(g1)` (`+0.441`, `0` KCap) and `HoF(g7)` (`war_shukai` `+0.385`).
- **89.6% win rate (43W / 5L / 0D) on the 48-battle decisive playoff**: Fit `+1.768`, Surv `82.8%` (highest survival of all finalists), vs `HoF(g1)` (`81.2%`, `+1.543`) and legacy `GEN_CHAMPION` (`58.3%`, `+0.914`).

---

## 3. Before vs. After Validation Metrics

### 3.1 Multi-Seed Full 2000-Agent Production-Fidelity Validation (3 Seeds = 72 Paired CRN Battles Each, 96s / `9600` Steps, Full Substeps)

| Breakdown | Legacy `GEN_CHAMPION` (Before) | New `HoF(g4)` (After) | Paired Delta (`After - Before`) |
|---|---|---|---|
| `war_shukai` (18 battles) | `0W/0L/18D`, Fit `+0.430`, Surv `63.3%` | `0W/0L/18D`, Fit **`+0.438`**, Surv **`69.6%`** | `dFit +0.008` (`11/18`), `dSurv +6.2%` (`t=+2.66`) |
| `war_ridge_assault` (18 battles) | `8W/10L/0D`, Fit `+0.242`, Surv `63.5%` | **`9W/9L/0D`**, Fit **`+0.435`**, Surv **`90.9%`** | `dFit +0.193` (`13/18`), `dSurv +27.4%` (`t=+5.24`) |
| `war_choke_pass` (18 battles) | `9W/9L/0D`, Fit `+0.475`, Surv `66.4%` | `9W/9L/0D`, Fit `+0.452`, Surv **`80.4%`** | `dFit -0.023` (`11/18`), `dSurv +14.0%` (`t=+4.05`) |
| `war_hammer_anvil` (18 battles) | `0W/0L/18D`, Fit `+0.382`, Surv `56.0%` | `0W/0L/18D`, Fit **`+0.412`**, Surv **`72.0%`** | `dFit +0.030` (`t=+3.74`), `dSurv +16.0%` (`t=+7.27`) |
| **vs Tactician** (24 battles) | `6W/6L/12D`, Fit `+0.415`, Surv `61.8%` | `6W/6L/12D`, Fit **`+0.434`**, Surv **`76.3%`** | `dFit +0.019`, `dSurv +14.5%` (`t=+4.68`, `22/24`) |
| **vs Aggressive** (24 battles) | `6W/6L/12D`, Fit `+0.471`, Surv `68.2%` | `6W/6L/12D`, Fit `+0.465`, Surv **`78.5%`** | `dFit -0.006` (`18/24` better), `dSurv +10.3%` (`t=+3.68`) |
| **vs Defensive** (24 battles) | `5W/7L/12D`, Fit `+0.262`, Surv `56.9%` | **`6W/6L/12D`**, Fit **`+0.404`**, Surv **`79.8%`** | `dFit +0.143` (`20/24`), `dSurv +22.9%` (`t=+6.14`, **`24/24`**) |
| **OVERALL (72 paired battles)** | `17W/19L/36D`, Fit `+0.382`, Surv `62.3%` | **`18W/18L/36D`, Fit `+0.434`, Surv `78.2%`** | **`dFit +0.052` (`49/72`, sign `p=0.0028`), `dSurv +15.9%` (`t=+8.19`, `63/72`)** |

### 3.2 5-Seed Decisive 96-Second Multi-Scenario Benchmark (120 Battles Each, 95% Wilson CIs)

| Matchup / Scenario | Legacy `GEN_CHAMPION` (Before) | New `HoF(g4)` (After) |
|---|---|---|
| `war_shukai` (30 battles) | `16W/7L/7D` (`53.3%` `[36.1..69.8%]`), KCap `16/30`, Fit `+0.934`, Surv `42.4%` | **`30W/0L/0D` (`100.0%` `[88.6..100.0%]`)**, KCap **`30/30`**, Fit **`+2.183`**, Surv **`98.3%`** |
| `war_ridge_assault` (30 battles) | `11W/19L/0D` (`36.7%` `[21.9..54.5%]`), KCap `9/30`, Fit `+0.195`, Surv `41.4%` | **`27W/3L/0D` (`90.0%` `[74.4..96.5%]`)**, KCap **`18/30`**, Fit **`+1.614`**, Surv **`72.6%`** |
| `war_choke_pass` (30 battles) | `19W/11L/0D` (`63.3%` `[45.5..78.1%]`), KCap `6/30`, Fit `+0.791`, Surv `66.4%` | **`29W/1L/0D` (`96.7%` `[83.3..99.4%]`)**, KCap **`27/30`**, Fit **`+2.003`**, Surv **`89.4%`** |
| `war_hammer_anvil` (30 battles) | `25W/1L/4D` (`83.3%` `[66.4..92.7%]`), KCap `22/30`, Fit `+1.741`, Surv `65.3%` | `20W/9L/1D` (`66.7%` `[48.8..80.8%]`), KCap `20/30`, Fit `+1.173`, Surv `59.6%` |
| **vs Tactician** (40 battles) | `21W/14L/5D` (`52.5%` `[37.5..67.1%]`), Fit `+0.764`, Surv `52.3%` | **`33W/6L/1D` (`82.5%` `[68.1..91.3%]`)**, KCap `29/40`, Fit **`+1.581`**, Surv **`75.1%`** |
| **vs Aggressive** (40 battles) | `25W/14L/1D` (`62.5%` `[47.0..75.8%]`), Fit `+0.944`, Surv `48.5%` | **`37W/3L/0D` (`92.5%` `[80.1..97.4%]`)**, KCap `35/40`, Fit **`+1.884`**, Surv **`82.4%`** |
| **vs Defensive** (40 battles) | `25W/10L/5D` (`62.5%` `[47.0..75.8%]`), Fit `+1.037`, Surv `60.8%` | **`36W/4L/0D` (`90.0%` `[76.9..96.0%]`)**, KCap `31/40`, Fit **`+1.764`**, Surv **`82.5%`** |
| **OVERALL (120 battles)** | `71W/38L/11D` (`59.2%` `[50.2..67.5%]`), KCap `53/120`, Fit `+0.915`, Surv `53.9%`, Dur `65.2s` | **`106W/13L/1D` (`88.3%` `[81.4..92.9%]`)**, KCap **`95/120`**, Fit **`+1.743`**, Surv **`80.0%`**, Dur **`31.8s`** |

### 3.3 Direct Head-to-Head (`New HoF(g4)` vs `Legacy GEN_CHAMPION`, 40 Battles)

- **New `HoF(g4)`**: **`39W / 1L / 0D` (`97.5%` `[87.1..99.6%]`)**, KCap `37/40 (92.5%)`, Fit `+2.052`, Surv `89.8%`.

---

## 4. Notable Behavioral & Genome Improvements

| Parameter | Legacy `GEN_CHAMPION` | New `GEN_CHAMPION` (`HoF(g4)`) | Significance |
|---|---|---|---|
| `randomness` | `0.023` (boundary exploit) | `0.120` (fixed difficulty) | No zero-noise handicap exploit |
| `cmd_hop_delay_s` | `0.264s` (minimized handicap) | `0.450s` (fixed difficulty) | Wins despite ~1.7× higher relay latency |
| `inf_ranks` | `2` (thin-line exploit) | `3` | Holds 2000-agent frontal pressure (`+15.9%` surv) |
| `cav_delay_prob / s` | `0.026 / 0.000s` (zeroed) | `0.116 / 1.103s` | Active Hammer & Anvil staggering |
| `w_agg / w_def / w_tac` | `1.607 / 1.153 / 1.210` | `1.011 / 1.732 / 0.797` | Disciplined anchor defense + decisive counter-punch |
| `wing_asymmetry` | `-0.011` | `-0.829` | Strong oblique flank concentration |
| `reserve_frac / crest_affinity` | `0.194 / 0.564` | `0.335 / 1.333` | Deeper tactical reserve & strong ridge occupation |
| `focus_fire_bias` | `0.477` | `0.705` | Concentrated ranged attrition |
