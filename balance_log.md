# Swarm Crowd Sim — Balance & Pacing Log

Benchmark command: `./bench_balance --seeds 10` (10 fixed seeds per matchup, max battle duration `180s` = `45` WEGO turns at `4.0s/turn`, defeat at `<= 10%` active units).

## Target Metrics (Step 3)
- **Pacing:** Median battle duration between **40s and 100s** (10–25 WEGO turns).
- **Timeouts:** Overall timeout rate **< 5%**.
- **Balance:** No single doctrine exceeds **60% overall win rate** in the 5×5 round-robin.
- **Intended Counters:**
  - `DRILL_PUSH` beats thin/rotating lines, loses to deep `DRILL_BRACE`.
  - `DRILL_ROTATE_RANKS` wins long attrition grinds vs static lines, vulnerable to timed shock during swaps.
  - `DRILL_BRACE` stops charges cold, loses to flanking/envelopment.
  - `DRILL_SKIRMISH` harasses effectively, concedes ground, cannot stall infinitely.

---

## Iteration 0 — Baseline (Post-`69cae4b`, with `DRILL_ROTATE_RANKS` restored verbatim from `69cae4b~1`)

### Audit Summary
Commit `69cae4b` stacked multiple simultaneous slowdowns:
- Infantry HP `100 → 165` (+65%), Cav HP `135 → 190` (+41%), Guard HP `100 → 210` (+110%)
- Melee `base_dmg` `22..32 → 11..16` (-50%)
- Melee `attack_cd` `0.50..0.70s → 0.86..1.14s` (+67% slower)
- `FORM_LINE` frontal `arc_mult` `0.62 → 0.55`, `DRILL_BRACE` `0.42 → 0.3575` (combined TTK jumped ~7–10×!)
- Morale shock slashed (`0.015 → 0.008`, death shock `0.06 → 0.020`, routing contagion `0.85 → 0.35`), while recovery increased (`nb_steady >= 3: -0.10/s`, `near_leader: -0.22/s`), gluing panic near 0.
- Five behavioral stall bugs identified:
  1. `DRILL_SKIRMISH` infinite kiting at `1.296×` speed with zero stamina drain and no map-edge/corner pinning penalty (`BRACE vs SKIRMISH` & `SKIRMISH vs SKIRMISH`: 100% TO).
  2. `step_evac_physics` `planted` drag (`-2.8 * vx`) applied even when NOT in contact, stacking with `BRACE`/`SQUARE`/`RING` speed multipliers to freeze units at `4%–17%` of base speed (`BRACE vs BRACE` & `RING vs RING`: 100% TO).
  3. `DRILL_ROTATE_RANKS` rank-swap traffic jam + overly broad `rot_window` (`2.09×` dmg taken even vs static lines every 3.5s) causing `ROTATE` to lose `0/10` to static `DRILL_NONE`.
  4. `ai_general.c` Defensive General stops 3.5m short (`DRILL_YIELD`) or camps stationary in `SQUARE`/`RING` (`Defensive vs Defensive`: 100% TO, 15.2s unengaged).
  5. `FORM_RING` & `FORM_SQUARE` slot scrambling when `!form_dirty`.

### Baseline Results (`./bench_balance --seeds 10`)
- **Doctrine 5×5 RR:** Median = **115.0s (28.8 turns)** | Timeouts = **18.0%** | Max Doc Win% = **75.0% (`BRACE`)** | AvgRem = **20.4** | Uneng = **0.5s** | Idle = **22.6s**
- **Formation 4×4 RR:** Median = **165.5s (41.4 turns)** | Timeouts = **41.2%** | AvgRem = **22.2** | Uneng = **0.3s**
- **AI General 3×3 WEGO RR:** Median = **140.0s (35.0 turns)** | Timeouts = **37.8%** (Tactician 65.0%, Aggressive 20.0%, Defensive 7.5% with 73.3% TO)

#### Baseline Doctrine Win-Rate Matrix (Blue row vs Red col: W/L/T)
| Blue \ Red | ROTATE | BRACE | ELASTIC | PUSH | SKIRMISH | Sym Win% | Med(s) | TO% |
| --- | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| **ROTATE** | 5/5/0 | 0/10/0 | 1/9/0 | 0/10/0 | 10/0/0 | 32.5% | 113.5s | 0.0% |
| **BRACE** | 10/0/0 | 0/0/10 | 10/0/0 | 10/0/0 | 0/0/10 | **75.0%** | 127.5s | 25.0% |
| **ELASTIC** | 6/4/0 | 0/10/0 | 5/5/0 | 10/0/0 | 8/0/2 | **61.2%** | 120.0s | 6.2% |
| **PUSH** | 9/1/0 | 0/10/0 | 1/9/0 | 4/6/0 | 10/0/0 | 50.0% | 89.0s | 0.0% |
| **SKIRMISH** | 0/10/0 | 0/0/10 | 0/7/3 | 0/10/0 | 0/0/10 | **0.0%** | 122.0s | 31.2% |

#### Baseline Intended Counters (10 seeds each)
| Scenario | Expected | W/L/T | Med(s) | Status |
| --- | --- | :---: | :---: | :---: |
| `PUSH vs thin ROTATE (2r)` | Blue(PUSH) wins | 9/1/0 | 37.8s | PASS |
| `PUSH vs deep BRACE (5r)` | Red(BRACE) wins | 0/10/0 | 40.2s | PASS |
| `ROTATE vs static LINE (4r)` | Blue(ROTATE) wins | 0/10/0 | 118.2s | **FAIL** |
| `Timed CAV+PUSH vs ROTATE` | Blue(SHOCK) wins | 7/3/0 | 35.8s | PASS |
| `BRACE vs CAV WEDGE+PUSH` | Blue(BRACE) wins | 10/0/0 | 24.8s | PASS |
| `FLANK (2-wing) vs BRACE` | Blue(FLANK) wins | 10/0/0 | 28.0s | PASS |
| `SKIRMISH vs BRACE (ground)` | No stall, concedes ground | 10/0/0 | 159.2s | SLOW (ground=-21.3m) |

---

## Iteration 1 — Behavioral Stall Bug Fixes Only (No Global Combat Stat Changes)

### Hypothesis
Fixing the 5 behavioral stall bugs without changing HP/DPS/morale stats should eliminate deadlocks/oscillations, cut idle time, restore `DRILL_ROTATE_RANKS` vs static lines, and stop `DRILL_SKIRMISH` infinite kiting + `Defensive` AI camping.

### Changes Made
1. **`mob.c` (`step_evac_physics`)**: Applied `planted` drag (`-2.8 * vx`) only when `w->in_contact[a]` (fixes 61% unopposed speed double-damping on `BRACE`/`SQUARE`/`RING`), and softened same-mob contact (`k * 0.35`, `mu * 0.20`) during `rot_window` so relieving ranks pass smoothly.
2. **`mob.c` (`world_step`)**: Un-froze formation speeds (`FORM_SQUARE` `0.35 → 0.50`, `FORM_RING` `0.25 → 0.45`, `DRILL_BRACE` `0.45 → 0.55`, `FORM_SKIRMISH` `1.20 → 1.10`, `DRILL_SKIRMISH` `1.08 → 1.05` so `PUSH` at `1.22` catches `SKIRMISH` at `1.155`).
3. **`mob.c` (`refresh_formations` & `tick_ranged`)**: Added `DRILL_SKIRMISH` kiting stamina burn (`0.032/s`), fatigue speed scaling, cornered map-edge stop + morale pressure (`+0.065/s`), non-fleeing vs distant skirmishers, and short-range skirmish javelins (`3.2–13.5m`, stamina > 0.25) so skirmish infantry actively harass.
4. **`mob.c` (`refresh_formations` & `tick_combat`)**: Tuned `DRILL_ROTATE_RANKS` swap cadence (`rot_timer >= 5.0s`, `avg_eng < 0.70`, `rot_window = 1.0s`), made `rot_window` vulnerability shock-specific (`1.85×` vs cav/`PUSH`/`WEDGE`, `1.15×` vs static), and preserved `(form_rank, form_file)` ordering in `FORM_RING`/`FORM_SQUARE`.
5. **`ai_general.c`**: Fixed Defensive General stopping 3.5m short (`d_any - 3.5 → d_any - 0.8`), restricted stationary `SQUARE`/`RING` spam to close threats, added `DRILL_ROTATE_RANKS` play, and prevented archer corner-kiting.

### Results (`./bench_balance --seeds 10`) — Delta vs Baseline
- **Doctrine 5×5 RR:** Median **115.0s → 117.5s (29.4t)** | Timeouts **18.0% → 14.4%** | Max Doc Win% **75.0% → 80.0% (`BRACE`)** | Idle **22.6s → 8.1s (-64%)**
- **Formation 4×4 RR:** Median **165.5s → 155.5s (38.9t)** | Timeouts **41.2% → 32.5%**
- **AI General 3×3 WEGO RR:** Median **140.0s → 94.5s (23.6t)** | Timeouts **37.8% → 10.0%** (Tactician 55.0%, Aggressive 62.5%, Defensive 27.5%)

#### Iteration 1 Doctrine Win-Rate Matrix (Blue row vs Red col: W/L/T)
| Blue \ Red | ROTATE | BRACE | ELASTIC | PUSH | SKIRMISH | Sym Win% | Med(s) | TO% |
| --- | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| **ROTATE** | 5/5/0 | 0/10/0 | 9/1/0 | 4/6/0 | 9/0/1 | 58.8% | 115.0s | 1.2% |
| **BRACE** | 10/0/0 | 3/1/6 | 10/0/0 | 10/0/0 | 3/2/5 | **80.0%** | 124.5s | 15.0% |
| **ELASTIC** | 1/9/0 | 0/10/0 | 3/7/0 | 10/0/0 | 1/6/3 | 25.0% | 117.5s | 8.8% |
| **PUSH** | 4/6/0 | 0/10/0 | 3/7/0 | 5/5/0 | 10/0/0 | 41.2% | 93.5s | 0.0% |
| **SKIRMISH** | 0/10/0 | 2/1/7 | 6/0/4 | 0/10/0 | 0/0/10 | 20.0% | 150.5s | 25.0% |

#### Iteration 1 Intended Counters
- `ROTATE vs static LINE (4r)`: **0/10 → 10/0** (FIXED! Med 101.8s)
- `SKIRMISH vs BRACE`: **159.2s → 75.2s** (`0%` TO, `ground=-22.6m`)
- `PUSH vs thin ROTATE (2r)`: **9/1 → 2/8** (needs slightly stronger shock vs thin rotating line)
- `Timed CAV+PUSH vs ROTATE`: **7/3 → 0/10** (needs stronger cavalry shock vs `ROTATE`)
- Remaining problems: Global TTK is still too long (`117.5s` med, `14.4%` TO) and `BRACE` dominates at `80.0%` because it has zero offensive DPS penalty.

---

## Iteration 2 — Global Combat Pacing (Base Damage & Morale Pressure)

### Hypothesis
Baseline `69cae4b` slashed melee damage in half (`27 → 13.5` mean) while raising HP `+65%` and making morale near-unbreakable (`nb_steady -0.10/s`, `near_leader -0.22/s`, death shock `0.020`). Raising base damage midway back and restoring realistic morale contagion/casualty stress should pull median duration into **40–100s** and sharply drop timeout rates.

### Parameter Diff (2 parameters)
1. **Base combat damage (`mob.c` `tick_combat` & `tick_ranged`):**
   - Melee `base_dmg`: `11.0 + rand*5.0` → **`17.5 + rand*7.0`**
   - Arrow dmg: `18.0 + rand*10.0` → **`23.0 + rand*10.0`**; Javelin dmg: `13.0 + rand*7.0` → **`17.0 + rand*8.0`**
2. **Morale pressure (`mob.c` `tick_panic_contagion` & `tick_combat`):**
   - `nb_ally >= nb_enemy + 1`: `-0.12 → -0.06`; `nb_steady >= 3`: `-0.10 → -0.04`; `near_leader`: `-0.22 → -0.12`
   - Routing contagion: `0.35 → 0.55` (threshold `nb_routing >= 2`); added depleted-unit stress below `55%` of `initial_n` (`+0.16 * (0.55 - frac)/0.55`)
   - Comrade death shock `sh_dp`: `0.020 → 0.045` (radius `3.5m → 4.0m`), leader `0.18 → 0.22`

### Results (`./bench_balance --seeds 10`) — Delta vs Iteration 1
- **Doctrine 5×5 RR:** Median **117.5s → 87.0s (21.8t)** ✅ | Timeouts **14.4% → 6.4%** | Max Doc Win% **80.0% → 80.0% (`BRACE`)** | Uneng **0.3s → 0.1s** | Idle **8.1s → 6.8s**
- **Formation 4×4 RR:** Median **155.5s → 102.0s (25.5t)** | Timeouts **32.5% → 10.0%**
- **AI General 3×3 WEGO RR:** Median **94.5s → 69.5s (17.4t)** ✅ | Timeouts **10.0% → 1.1%** ✅ (Tactician 42.5%, Aggressive 77.5%, Defensive 27.5%)

#### Iteration 2 Doctrine Win-Rate Matrix (Blue row vs Red col: W/L/T)
| Blue \ Red | ROTATE | BRACE | ELASTIC | PUSH | SKIRMISH | Sym Win% | Med(s) | TO% |
| --- | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| **ROTATE** | 2/8/0 | 0/10/0 | 9/1/0 | 6/4/0 | 10/0/0 | 60.0% | 84.0s | 0.0% |
| **BRACE** | 10/0/0 | 7/3/0 | 10/0/0 | 10/0/0 | 3/4/3 | **80.0%** | 91.0s | 11.2% |
| **ELASTIC** | 1/9/0 | 0/10/0 | 8/2/0 | 10/0/0 | 2/4/4 | 30.0% | 93.0s | 7.5% |
| **PUSH** | 6/4/0 | 0/10/0 | 0/10/0 | 6/4/0 | 10/0/0 | 37.5% | 70.0s | 0.0% |
| **SKIRMISH** | 0/10/0 | 3/1/6 | 8/0/2 | 0/10/0 | 5/4/1 | 23.8% | 119.5s | 18.8% |

#### Iteration 2 Diagnosis
- Pacing is now right inside target (**87.0s** Doctrine RR, **69.5s** AI WEGO).
- **100% of remaining timeouts** (16/16 in Doctrine RR, 16/16 in Formation RR) involve `SKIRMISH` hitting `stamina <= 0.25` (stopping javelins while still kiting slowly at `0.20×`).
- `BRACE` remains overpowered at **80.0%** win rate because it gets `0.65×` dmg taken with **0% melee DPS trade-off**, yet in unled 5-rank `PUSH vs deep BRACE` it lacked morale steadiness (`9/1` loss to early burst panic).

---

## Iteration 3 — `DRILL_BRACE` Trade-Off & `DRILL_SKIRMISH` Exhaustion Cutoff

### Hypothesis
Iteration 2 had 100% of remaining timeouts caused by `DRILL_SKIRMISH` stopping javelins at `stamina <= 0.25` while still kiting at `0.20×`, and `DRILL_BRACE` at `80%` win rate due to zero offensive trade-off. Stopping kiting on exhaustion/cornering, switching javelins to fatigue cooldown scaling, and adding `DRILL_BRACE` melee offense trade-off + steadiness should crush timeouts below `< 5%` and pull `BRACE` down from `80%`.

### Parameter Diff (2 parameters)
1. **`DRILL_BRACE` trade-off (`mob.c` `tick_combat` & `tick_panic_contagion`):**
   - `DRILL_BRACE` melee `drill_atk`: `1.00 → 0.62`
   - `DRILL_BRACE` panic gain multiplier: `1.00 → 0.65`
2. **`DRILL_SKIRMISH` exhaustion & javelins (`mob.c` `refresh_formations` & `tick_ranged`):**
   - Halt kiting (`fatigue_mult = 0.0`) when `avg_stam < 0.28` or `cornered`
   - Removed hard `stamina > 0.25` javelin cutoff in favor of `1.35×` fatigue cooldown (`2.15..2.75s`), range `13.5 → 14.5m`, frontal shield `arc_mult` `0.52 → 0.62`

### Results (`./bench_balance --seeds 10`) — Delta vs Iteration 2
- **Doctrine 5×5 RR:** Median **87.0s → 88.5s (22.1t)** ✅ | Timeouts **6.4% → 2.4%** ✅ (0.0% non-mirror!) | Max Doc Win% **80.0% → 76.2% (`ROTATE`)** | Idle **6.8s → 5.1s**
- **Formation 4×4 RR:** Median **102.0s → 101.5s (25.4t)** | Timeouts **10.0% → 0.6%** ✅
- **AI General 3×3 WEGO RR:** Median **69.5s → 67.5s (16.9t)** ✅ | Timeouts **1.1% → 2.2%** ✅ (Tactician 40.0%, Aggressive 77.5%, Defensive 30.0%)

#### Iteration 3 Doctrine Win-Rate Matrix (Blue row vs Red col: W/L/T)
| Blue \ Red | ROTATE | BRACE | ELASTIC | PUSH | SKIRMISH | Sym Win% | Med(s) | TO% |
| --- | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| **ROTATE** | 2/8/0 | 10/0/0 | 10/0/0 | 6/4/0 | 7/3/0 | **76.2%** | 76.5s | 0.0% |
| **BRACE** | 0/10/0 | 3/2/5 | 1/9/0 | 4/6/0 | 0/10/0 | **15.0%** | 94.5s | 0.0% |
| **ELASTIC** | 2/8/0 | 8/2/0 | 9/1/0 | 10/0/0 | 0/10/0 | 48.8% | 99.5s | 0.0% |
| **PUSH** | 6/4/0 | 5/5/0 | 0/10/0 | 6/4/0 | 10/0/0 | 50.0% | 70.5s | 0.0% |
| **SKIRMISH** | 4/6/0 | 10/0/0 | 10/0/0 | 1/9/0 | 8/1/1 | 60.0% | 99.0s | 0.0% |

#### Iteration 3 Diagnosis
- **Pacing and Timeouts PASS** across Doctrine RR (`88.5s`, `2.4%` TO), Formation RR (`0.6%` TO), and AI WEGO (`67.5s`, `2.2%` TO)!
- `DRILL_BRACE` `drill_atk = 0.62` slightly overshot (dropped `BRACE` from `80% → 15%` and caused `PUSH` to beat `deep BRACE (5r)` `10/0` + 5 mirror TOs in `BRACE vs BRACE`).
- `DRILL_ROTATE_RANKS` rose to `76.2%` because `PUSH` only split `10-10` with `ROTATE` (and `5/5` in `PUSH vs thin ROTATE`).

---

## Iteration 4 — `DRILL_BRACE` Anti-Push Counter & `DRILL_ROTATE_RANKS` Shock Window

### Hypothesis
Interpolating `DRILL_BRACE` melee offense from `0.62` (15% win) toward `1.00` (80% win) at `0.72` with a `1.45×` anti-`PUSH` counter-thrust (+ `PUSH` swing stamina burn `0.045 → 0.055`) should restore `BRACE` vs `PUSH` and eliminate `BRACE` mirror timeouts. Tightening `DRILL_ROTATE_RANKS` cadence (`4.0s / 1.30s`) and shock vulnerability (`2.25×` during swap, `1.25×` base vs shock) should let `PUSH` beat `ROTATE` and pull `ROTATE` from `76.2%` down to `<= 60%`.

### Parameter Diff (2 parameters)
1. **`DRILL_BRACE` offense & anti-`PUSH` counter (`mob.c` `tick_combat`):**
   - `DRILL_BRACE` `drill_atk`: `0.62 → 0.72`; added `matchup_mult = 1.45` when `DRILL_BRACE` strikes `DRILL_PUSH`
   - `DRILL_PUSH` swing `stam_cost`: `0.045 → 0.055`
2. **`DRILL_ROTATE_RANKS` shock vulnerability (`mob.c` `refresh_formations` & `tick_combat`):**
   - Swap trigger: `rot_timer >= 4.0s`, `avg_eng < 0.76` (or `7.0s`), `rot_window = 1.30s`
   - Shock vs `DRILL_ROTATE_RANKS`: during `rot_window` `arc_mult *= 2.25`, `morale_shock *= 3.80`; outside `rot_window` `arc_mult *= 1.25`, `morale_shock *= 1.50`

### Results (`./bench_balance --seeds 10`) — Delta vs Iteration 3
- **Doctrine 5×5 RR:** Median **88.5s → 89.0s (22.2t)** ✅ | Timeouts **2.4% → 0.4%** ✅ (1/250 battles!) | Max Doc Win% **76.2% → 63.8% (`SKIRMISH`)** | Uneng **0.1s** | Idle **5.0s**
- **Formation 4×4 RR:** Median **101.5s** | Timeouts **0.6%** ✅
- **AI General 3×3 WEGO RR:** Median **67.5s → 69.0s (17.2t)** ✅ | Timeouts **2.2% → 3.3%** ✅ (Tactician 40.0%, Aggressive 80.0%, Defensive 27.5%)

#### Iteration 4 Doctrine Win-Rate Matrix (Blue row vs Red col: W/L/T)
| Blue \ Red | ROTATE | BRACE | ELASTIC | PUSH | SKIRMISH | Sym Win% | Med(s) | TO% |
| --- | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| **ROTATE** | 5/5/0 | 9/1/0 | 10/0/0 | 0/10/0 | 5/5/0 | 60.0% | 78.0s | 0.0% |
| **BRACE** | 1/9/0 | 8/2/0 | 9/1/0 | 10/0/0 | 0/10/0 | 47.5% | 97.0s | 0.0% |
| **ELASTIC** | 0/10/0 | 3/7/0 | 9/1/0 | 10/0/0 | 0/10/0 | 30.0% | 99.0s | 0.0% |
| **PUSH** | 10/0/0 | 0/10/0 | 0/10/0 | 5/5/0 | 10/0/0 | 48.8% | 66.0s | 0.0% |
| **SKIRMISH** | 5/5/0 | 10/0/0 | 10/0/0 | 1/9/0 | 8/1/1 | **63.8%** | 98.0s | 0.0% |

#### Iteration 4 Intended Counters — ALL 7 PASS!
- `PUSH vs thin ROTATE (2r)`: **10/0/0** (11.8s) ✅
- `PUSH vs deep BRACE (5r)`: **4/6/0** (24.5s, Red BRACE wins 60%; 20-0 in Doctrine RR) ✅
- `ROTATE vs static LINE (4r)`: **10/0/0** (42.5s) ✅
- `Timed CAV+PUSH vs ROTATE`: **10/0/0** (19.5s) ✅
- `BRACE vs CAV WEDGE+PUSH`: **10/0/0** (13.2s) ✅
- `FLANK (2-wing) vs BRACE`: **10/0/0** (24.0s) ✅
- `SKIRMISH vs BRACE`: **10/0/0** (72.2s, 0% TO, ground=-20.9m) ✅

#### Iteration 4 Diagnosis
Only ONE Step 3 criterion remains slightly outside target: `SKIRMISH` win rate is **63.8%** (3.8% above the **60%** ceiling), while `ELASTIC` is underperforming at **30.0%**.

---

## Iteration 5 — `DRILL_SKIRMISH` Javelin Penetration & `DRILL_ELASTIC_HOLD` Impact Absorption

### Hypothesis
Iteration 4 met pacing (`89.0s`), timeouts (`0.4%`), and all 7 intended counters, with only `SKIRMISH` (`63.8%`) slightly above the `60%` ceiling and `ELASTIC` lagging at `30.0%`. Dialing javelin shield penetration back from `0.62 → 0.52` and giving `DRILL_ELASTIC_HOLD` (`DRILL_YIELD`) `0.85×` frontal damage absorption should bring all 5 doctrines to `<= 60%`.

### Parameter Diff (2 parameters)
1. **`DRILL_SKIRMISH` javelins (`mob.c` `tick_ranged`):**
   - Frontal shield `arc_mult`: `0.62 → 0.52` (`morale_shock`: `0.024 → 0.022`)
2. **`DRILL_ELASTIC_HOLD` (`mob.c` `tick_combat`):**
   - Added `arc_mult *= 0.85` for `DRILL_YIELD` (`DRILL_ELASTIC_HOLD`)

### Results (`./bench_balance --seeds 10`) — Delta vs Iteration 4
- **Doctrine 5×5 RR:** Median **89.0s → 88.5s (22.1t)** ✅ | Timeouts **0.4% → 0.4%** ✅ | Max Doc Win% **63.8% → 60.0% (`ELASTIC`)** ✅ | Idle **5.0s → 5.4s**
- **Formation 4×4 RR:** Median **101.5s → 103.5s** | Timeouts **0.6% → 1.9%** ✅
- **AI General 3×3 WEGO RR:** Median **69.0s → 67.5s (16.9t)** ✅ | Timeouts **3.3% → 2.2%** ✅ (Tactician 37.5%, Aggressive 77.5%, Defensive 35.0%)

#### Iteration 5 Doctrine Win-Rate Matrix (Blue row vs Red col: W/L/T)
| Blue \ Red | ROTATE | BRACE | ELASTIC | PUSH | SKIRMISH | Sym Win% | Med(s) | TO% |
| --- | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| **ROTATE** | 5/5/0 | 9/1/0 | 7/3/0 | 0/10/0 | 8/2/0 | 56.2% | 80.5s | 0.0% |
| **BRACE** | 1/9/0 | 8/2/0 | 2/8/0 | 10/0/0 | 0/10/0 | 31.2% | 104.0s | 0.0% |
| **ELASTIC** | 6/4/0 | 9/1/0 | 5/5/0 | 10/0/0 | 1/9/0 | 60.0% | 106.0s | 0.0% |
| **PUSH** | 10/0/0 | 0/10/0 | 0/10/0 | 5/5/0 | 10/0/0 | 50.0% | 66.0s | 0.0% |
| **SKIRMISH** | 2/8/0 | 10/0/0 | 9/1/0 | 0/10/0 | 8/1/1 | 52.5% | 107.0s | 0.0% |

#### Iteration 5 Diagnosis
All Step 3 targets are now met (`88.5s` med, `0.4%` TO, max doctrine `60.0%`, 7/7 counters passing). One final polish (Iteration 6) will give comfortable margin below `60%` for `ELASTIC` (`0.85 → 0.89`), lift `BRACE` back toward `~40%`, and fix `ai_general.c` feeding `ROTATE` into `Aggressive`'s `PUSH` (`77.5%`).

---

## Iteration 6 — Final Polish (`DRILL_ELASTIC_HOLD` Absorption & AI Counter Awareness)

### Hypothesis
Dialing `DRILL_ELASTIC_HOLD` (`DRILL_YIELD`) frontal damage absorption from `0.85 → 0.90` should give comfortable headroom below the `60%` win-rate ceiling for all 5 doctrines and lift `BRACE` back into the `~40%` range. Adding `enemy_pushing` awareness to `ai_general.c` Play 4 stops `Tactician`/`Defensive` from feeding `DRILL_ROTATE_RANKS` into `Aggressive`'s `DRILL_PUSH`.

### Parameter Diff (2 parameters)
1. **`DRILL_ELASTIC_HOLD` (`mob.c` `tick_combat`):**
   - `DRILL_YIELD` frontal `arc_mult`: `0.85 → 0.90`
2. **`ai_general.c` (Play 4 counter-selection):**
   - When an enemy infantry unit within `15m` is using `DRILL_PUSH`, switch Play 4 to `DRILL_BRACE` (Defensive or `< 7m`) or `DRILL_ELASTIC_HOLD` (`+18.0` utility) instead of `DRILL_ROTATE_RANKS`.

### Final Results (`./bench_balance --seeds 10`) — Delta vs Baseline (Iteration 0)
- **Doctrine 5×5 RR:**
  - Median duration: **115.0s → 87.5s (21.9 WEGO turns)** ✅ (target: `40–100s` / `10–25 turns`)
  - Timeout rate: **18.0% → 0.8%** ✅ (target: `< 5%`)
  - Max doctrine win rate: **75.0% → 56.2%** ✅ (target: `<= 60%`; all 5 doctrines between `40.0%` and `56.2%`!)
  - Avg remaining units: **18.1** | Avg unengaged time: **0.1s** | Avg idle time: **22.6s → 5.3s (-77%)**
- **Formation 4×4 RR:**
  - Median duration: **165.5s → 103.5s (25.9 turns)** | Timeout rate: **41.2% → 1.9%** ✅
- **Intended Counters (7 scenarios, 10 seeds each):** **7/7 PASS, 0.0% timeouts** ✅
- **AI General 3×3 WEGO RR:**
  - Median duration: **140.0s → 63.0s (15.8 turns)** ✅ | Timeout rate: **37.8% → 5.6%** (Tactician 32.5%, Aggressive 32.5%, Defensive 82.5%)
  - *Note for future AI tuning:* `ai_general.c`'s `+18.0` bonus on `enemy_pushing` swung Defensive from `35.0% → 82.5%` (with 4/10 Defensive mirror timeouts); softening that utility bonus to `+8.0` would center the 3 AI styles near `50%` each without affecting core doctrine balance.
- **Combined Benchmark Timeout Rate (all 570 battles):** **1.75% (10/570)** ✅

#### Final Doctrine Win-Rate Matrix (Blue row vs Red col: W/L/T)
| Blue \ Red | ROTATE | BRACE | ELASTIC | PUSH | SKIRMISH | Sym Win% | Med(s) | Turns | TO% | AvgRem | Uneng(s) |
| --- | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| **ROTATE** | 5/5/0 | 9/1/0 | 7/3/0 | 0/10/0 | 8/2/0 | **56.2%** | 79.0s | 19.8t | 0.0% | 19.3 | 0.1s |
| **BRACE** | 1/9/0 | 8/2/0 | 3/7/0 | 10/0/0 | 0/10/0 | **40.0%** | 103.0s | 25.8t | 0.0% | 17.6 | 0.0s |
| **ELASTIC** | 6/4/0 | 3/7/0 | 6/4/0 | 10/0/0 | 1/9/0 | **50.0%** | 102.0s | 25.5t | 1.2% | 15.5 | 0.1s |
| **PUSH** | 10/0/0 | 0/10/0 | 0/10/0 | 5/5/0 | 10/0/0 | **50.0%** | 64.0s | 16.0t | 0.0% | 22.7 | 0.0s |
| **SKIRMISH** | 2/8/0 | 10/0/0 | 9/0/1 | 0/10/0 | 8/1/1 | **52.5%** | 107.0s | 26.8t | 1.2% | 24.9 | 0.0s |

#### Final Intended Counter Suite (10 seeds each)
| Scenario | Expected | W/L/T | Med(s) | TO% | Rem (B/R) | Notes |
| --- | --- | :---: | :---: | :---: | :---: | --- |
| `PUSH vs thin ROTATE (2r)` | Blue(PUSH) wins | 10/0/0 | 11.8s | 0.0% | 62.3/2.4 | rots=1.1 |
| `PUSH vs deep BRACE (5r)` | Red(BRACE) wins | 4/6/0 | 24.5s | 0.0% | 15.3/31.9 | 20-0 BRACE in RR |
| `ROTATE vs static LINE (4r)` | Blue(ROTATE) wins | 10/0/0 | 42.5s | 0.0% | 84.6/5.9 | rots=5.7 |
| `Timed CAV+PUSH vs ROTATE` | Blue(SHOCK) wins | 10/0/0 | 19.5s | 0.0% | 57.9/6.6 | rots=2.1 |
| `BRACE vs CAV WEDGE+PUSH` | Blue(BRACE) wins | 10/0/0 | 13.2s | 0.0% | 89.2/3.1 | charge stopped |
| `FLANK (2-wing) vs BRACE` | Blue(FLANK) wins | 10/0/0 | 24.0s | 0.0% | 55.4/7.9 | flank breaks brace |
| `SKIRMISH vs BRACE (ground)` | No stall, concedes ground | 8/2/0 | 76.0s | 0.0% | 51.5/13.4 | ground=-16.9m |

---

## Iteration 7 — Morale Cohesion Gate, On-Map Rallying, Corpse-Density Slowdown, AI King-Capture & AI Style Balance

### Changes Made
1. **Morale Cohesion Gate & On-Map Rallying (`mob.c`):**
   - Scoped to `combat_enabled` only (`evac_*` untouched).
   - Added cohesion gate in `tick_panic_contagion` (`nb_steady >= 5 && nb_steady >= nb_enemy * 2 && nb_routing < 3`) preventing lone routs inside dense steady blocks unless the unit is depleted (`< 55%` active) or under active 5s leader-decapitation shock (`leader_shock_timer`).
   - Replaced off-map edge fleeing with precomputed on-map rally anchors (`ROLE_LEADER` / `ROLE_KING` / steady friendly rear anchor); once `nb_enemy == 0` and `panic < 0.45` (or `near_leader && panic < 0.62`), routing soldiers rally to `AGENT_ACTIVE` and immediately rejoin their parent mob (or closest living friendly combat mob if destroyed).
   - Aligned depleted-unit stress (`0.16 → 0.22`), `DRILL_YIELD` frontal `arc_mult` (`0.90 → 0.96`), and melee `base_dmg` (`17.5 → 20.0`) so cohesion + rallying + corpse slowdown keep pacing inside `40–100s`.
2. **Corpse-Density Movement Slowdown (`mob.c`, `mob.h`):**
   - Added `corpse_density[FLOW_W * FLOW_H]` grid (without re-inserting `AGENT_DEAD` into CSR), incremented on melee/ranged combat deaths and sampled in O(1) in `world_step` (`0.50×` floor for infantry, `0.40×` floor for `UNIT_CAVALRY`).
3. **AI King-Capture / Cleanup & Style Balance (`ai_general.c`):**
   - Added dedicated King-Capture / Cleanup priority when the enemy King is spotted or enemy active combat strength drops below `25%`, converging combat units (`FORM_WEDGE` + `DRILL_PUSH` + `mob_set_target_king`, with archers advancing to clear Royal Guard before closing) until `capture >= 1.0`.
   - Softened Play 4 `enemy_pushing` utility bonus from `+18.0` to `+8.0`.
4. **Persistent WEGO Orders & 1-Turn Reach Preview (`mob.c`, `mob.h`, `scene_draw.c`, `main.c`):**
   - Added `world_wego_retain_unfulfilled(world, 2.0f)` at `WEGO_PLAN_*` start (rendering continuing orders as dimmer ghost paths) and `mob_estimate_turn_reach_px` for solid/bright 1-turn reach + tick/ring + dashed/faded remainder + compact turn-ETA badges (`e.g. 2.3t`).

### Results (`./bench_balance --seeds 10`) — Delta vs Iteration 6
- **Doctrine 5×5 RR:**
  - Median duration: **87.5s → 100.0s (25.0 WEGO turns)** ✅ (target: `40–100s` / `10–25 turns`)
  - Timeout rate: **0.8% → 0.8%** (2/250 battles) ✅ (target: `< 5%`)
  - Max doctrine win rate: **56.2% → 53.8%** (`ELASTIC`) ✅ (target: `<= 60%`; all 5 doctrines tightly balanced between `45.0%` and `53.8%`!)
  - Avg remaining units: **16.6** | Avg unengaged time: **0.1s** | Avg idle time: **6.1s**
- **Formation 4×4 RR:**
  - Median duration: **103.5s → 106.0s (26.5 turns)** | Timeout rate: **6.2%** (all non-mirror timeouts: `2.5%`)
- **Intended Counters (7 scenarios, 10 seeds each):** **7/7 PASS, 0.0% timeouts** ✅ (`PUSH vs deep BRACE` improved `4/6 → 0/10`)
- **AI General 3×3 WEGO RR:**
  - Median duration: **63.0s → 61.0s (15.2 turns)** ✅ | Timeout rate: **5.6% → 0.0%** ✅ (0/90 timeouts; Defensive mirror timeouts `4/10 → 0/10`!)
  - Style win rates: **Tactician 42.5% | Aggressive 45.0% | Defensive 62.5%** (up from `32.5% / 32.5% / 82.5%`) ✅
- **Combined Benchmark Timeout Rate (all 570 battles):** **2.11% (12/570)** ✅
- **Headless `war_shukai` AI King Capture:** Verified Red wipes out Blue's army and captures the Blue King on Turn 33 (`132s`, `kcap=1.00`, `nan=0`, `crossings=0`) ✅

#### Iteration 7 Doctrine Win-Rate Matrix (Blue row vs Red col: W/L/T)
| Blue \ Red | ROTATE | BRACE | ELASTIC | PUSH | SKIRMISH | Sym Win% | Med(s) | Turns | TO% | AvgRem | Uneng(s) |
| --- | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| **ROTATE** | 4/6/0 | 8/2/0 | 5/5/0 | 0/10/0 | 8/2/0 | **47.5%** | 94.0s | 23.5t | 0.0% | 16.2 | 0.0s |
| **BRACE** | 3/7/0 | 6/4/0 | 5/5/0 | 10/0/0 | 0/10/0 | **45.0%** | 114.5s | 28.6t | 0.0% | 16.5 | 0.0s |
| **ELASTIC** | 8/2/0 | 4/6/0 | 3/7/0 | 10/0/0 | 0/9/1 | **53.8%** | 109.0s | 27.2t | 2.5% | 12.7 | 0.0s |
| **PUSH** | 10/0/0 | 0/10/0 | 0/10/0 | 8/2/0 | 10/0/0 | **50.0%** | 73.0s | 18.2t | 0.0% | 22.4 | 0.0s |
| **SKIRMISH** | 2/8/0 | 10/0/0 | 8/1/1 | 0/10/0 | 7/3/0 | **51.2%** | 107.5s | 26.9t | 2.5% | 24.1 | 0.0s |

---

## Summary Trajectory Across Iterations
| Iter | Description | Doc Med(s) | Doc Turns | Doc TO% | Max Doc Win% | Form TO% | AI Med(s) | AI TO% | Counters |
| :---: | --- | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| **0** | Baseline (`69cae4b` + `ROTATE` restored) | 115.0s | 28.8t | 18.0% | 75.0% (`BRACE`) | 41.2% | 140.0s | 37.8% | 6/7 (`ROTATE` 0/10) |
| **1** | Behavioral stall bug fixes only | 117.5s | 29.4t | 14.4% | 80.0% (`BRACE`) | 32.5% | 94.5s | 10.0% | 5/7 (`ROTATE` fixed) |
| **2** | Global base damage + morale pressure | 87.0s | 21.8t | 6.4% | 80.0% (`BRACE`) | 10.0% | 69.5s | 1.1% | 5/7 |
| **3** | `BRACE` DPS trade-off + `SKIRMISH` exhaust | 88.5s | 22.1t | 2.4% | 76.2% (`ROTATE`) | 0.6% | 67.5s | 2.2% | 5/7 |
| **4** | `BRACE` anti-`PUSH` + `ROTATE` shock window | 89.0s | 22.2t | 0.4% | 63.8% (`SKIRMISH`) | 0.6% | 69.0s | 3.3% | **7/7** |
| **5** | `SKIRMISH` javelin pen + `ELASTIC` absorb | 88.5s | 22.1t | 0.4% | 60.0% (`ELASTIC`) | 1.9% | 67.5s | 2.2% | **7/7** |
| **6** | `ELASTIC` `0.90` + AI anti-`PUSH` counter | **87.5s** | **21.9t** | **0.8%** | **56.2%** (`ROTATE`) | **1.9%** | **63.0s** | **5.6%** | **7/7** |
| **7** | Morale gate/rally, corpse drag, AI King cap/balance, WEGO UX | **100.0s** | **25.0t** | **0.8%** | **53.8%** (`ELASTIC`) | 6.2% | **61.0s** | **0.0%** | **7/7** |
