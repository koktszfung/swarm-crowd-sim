# Strategy, Micro-AI, Command Hierarchies & WEGO Plan

Design plan for evolving Swarm's war simulator from scripted battles into a player-commanded tactical wargame built on top of our deterministic C17 + OpenMP physics engine (`mob.c`, `swarm.c`, `scene_draw.c`).

---

## 1. Core Design Philosophy

- **Player = Grand Strategy; Soldiers = Micro-Doctrine:** The player never micromanages individual soldiers or clicks at 200 APM. The player designs the army's command structure, positions formations, chooses doctrines, and commits macro orders. Soldiers execute local drill automatically within clear, legible physical trade-offs.
- **Simultaneous Turn-Based ("WEGO"):** Both sides plan blindly while paused, commit simultaneously, and watch `3–5 seconds` (`300–500` physics steps) of continuous deterministic physics resolve in real time.
- **Emergent Physics First:** Every tactical concept (formations, rank rotation, command trees, decapitation strikes) must map to real physical mechanics already in the engine (Helbing contacts, stamina, morale, 2.5D slopes, 2.5D LOS) — no opaque dice rolls.

---

## 2. Arbitrary-$N$ Parametric Formations & File-Closing

Current [`mob_set_formation`](mob.h) uses a fixed column count (`cols`), which leaves ragged gaps or causes cross-streaming as casualties reduce $N$ (e.g., $200 \to 137 \to 41$).

### Parametric Slot Generators (`formation_slot(shape, idx, alive_n, params)`)
Define formations by **proportions** rather than exact soldier counts:
- **`FORM_LINE` (Line / Phalanx):** Parameterized by target *frontage* (meters) or *depth* (ranks). Auto-computes `cols = clamp(ceil(frontage / spacing), 1, N)` and centers any partial rear rank cleanly behind the front.
- **`FORM_WEDGE` (Wedge / Boar's Snout):** Row $r$ holds $1 + 2r$ (or $w_0 + 2r$) soldiers, scaling smoothly via triangular numbers for any $N \ge 1$, with the unit leader at the apex.
- **`FORM_RING` / `FORM_SQUARE` (Hollow Shield Ring / Anti-Cavalry Square):** Perimeter-first concentric rings — fills the outer ring to `ceil(perimeter / spacing)` first, packing remaining soldiers into inner support rings.
- **`FORM_SKIRMISH` (Loose Order):** `2.2×` spacing; halves incoming arrow hits at the cost of melee push mass.

### File-Preserving Assignment (No Cross-Streaming)
- Store each agent's `(file, rank)` in `Swarm`.
- When a front-rank soldier falls, **only their file steps forward** (`rank--`) to plug the gap (*file-closing*).
- Re-balance files laterally only when a file becomes completely empty or when the player explicitly changes frontage/formation.

---

## 3. Soldier Micro-AI ("Unit Doctrines")

Extend [`mob_set_tactical_ai`](mob.h) with a `Doctrine` enum governing automatic local drill:

| Doctrine | Automatic Soldier Behavior | Physical Trade-Off |
| --- | --- | --- |
| **`DRILL_ROTATE_RANKS` (Roman Relief)** | Uses existing `stamina` (`swarm.h`). When front-rank stamina drops below threshold (or on a `4 s` cadence), each file cyclically shifts `rank 0 → rear` and `rank 1 → front`. Rear ranks recover stamina out of melee. | Dominates long attrition grinds & prevents exhaustion routs; brief density dip during swap is vulnerable to timed heavy cavalry shock. |
| **`DRILL_BRACE` (Shield Wall)** | Tighter `0.85×` spacing, higher frontal knockback resistance, shields oriented toward threat. | Stops cavalry charges cold; `0.5×` move speed and slow turning (vulnerable to flanking). |
| **`DRILL_ELASTIC_HOLD` (Cannae Yield)** | Uses existing `mob_set_formation_flex` to yield linearly under heavy pressure without breaking ranks. | Draws enemy center into a double-envelopment pocket; surrenders high ground if mistimed. |
| **`DRILL_PUSH` (Shock Charge)** | High aggression + momentum impact bonus; burns stamina rapidly. | Shatters thin or rotating lines; stalls and exhausts against deep braced infantry. |
| **`DRILL_SKIRMISH` (Kite & Screen)** | Maintains standoff range from approaching melee; falls back behind friendly heavy lines. | Harasses safely with minimal losses; concedes ground immediately. |

**Universal Disciplined Micro:** All active soldiers automatically close file gaps, turn toward local flanking threats, and maintain cohesion with their immediate commander/banner.

---

## 4. Player-Designed Hierarchical Command (*Kingdom*-Style 5s / 100s / 1000s)

### Evaluation
Modelling a **player-designed command hierarchy** (inspired by the Qin military decimal system in *Kingdom*: 5-man *Go* → 100-man → 1,000-man → General) is a **high-value mechanic** that fits our engine naturally — *provided* it is kept clean and template-driven:

- **Why it works:**
  1. **Real Strategic Trade-Offs (Org Chart as Gameplay):**
     - *Deep hierarchy* (e.g., `5 → 25 → 100 → 1000`): Extremely resilient in chaotic melee. 5-man *Go* squads stick together back-to-back (using our existing `group_id` tether!) and resist panic; losing a 1,000-man commander still leaves ten 100-man units fighting coherently. **Cost:** Order relay latency — every command tier adds messenger/signal delay (e.g., `+0.5 s`–`1.0 s`) before a grand pivot reaches the leaves.
     - *Flat hierarchy* (e.g., `1000` directly under one General): Fast, crisp reaction to orders (one horn blast turns the whole block). **Cost:** Decapitation fragility — snipe the General (classic *Kingdom* duel/cavalry thrust) and the entire block suffers a massive morale shock and stalls because no intermediate officers exist to hold it together.
     - *Asymmetric design:* Players can build a **flat, instant-reaction 100-man elite strike unit** (Hi Shin style) alongside a **deep, unbreakable 1,000-man infantry anvil** (`5 → 50 → 250 → 1000`).
  2. **Natural Control Scaling:** In WEGO, the player selects and orders *any node* in the tree (typically 100-man or 1,000-man banners), and orders propagate downward automatically.

- **Pitfalls to Avoid:**
  1. **No tedious manual wiring:** Players should design a **branching template** per division (e.g., `Center (800): 200 → 20 → 5`, `Cavalry Wing (200): flat`), not manually drag 400 individual 5-man squads.
  2. **One clear physical job per tier** (avoid spreadsheet bloat):
     - **Leaf Squad (e.g., 5-man *Go*):** Local survival tether (`group_id`), flank-watch, and small-group anti-panic buffer.
     - **Tactical Unit (e.g., 50–100-man):** Owns a **Formation** and **Doctrine** (rotates ranks, braces, flanks as one cohesive block).
     - **Corps / Wing (e.g., 500–1,000-man):** Owns **Macro Orders**, rallies nearby routing child units, and relays orders downward with realistic delay.
     - **Supreme Commander / King:** Army-wide morale anchor and victory condition (already implemented).

### Data Structure Sketch (Near-Zero Runtime Cost)
```c
typedef struct {
    int   id;
    int   parent_id;        /* -1 for army root / King */
    int   tier;             /* 0=Go/squad, 1=company(100), 2=regiment(1000), 3=general */
    int   leader_agent;     /* index in Swarm; auto-promotes veteran on death after delay */
    float succession_timer; /* chaos window while dead leader is being replaced */
    float relay_delay_s;    /* time for parent order to reach this node */
    int   mob_id;           /* linked Mob for leaf/tactical nodes */
} CommandNode;
```
A 2,000-soldier army needs only ~20–60 `CommandNode`s (plus lightweight `group_id` for 5-man *Go* leaves), adding negligible CPU overhead while unlocking leadership decapitation, succession chaos, order latency, and local rallying.

---

## 5. Simultaneous Turn-Based ("WEGO") Loop

### State Machine (`main.c`)
1. **`PHASE_PLAN_BLUE`** (and **`PHASE_PLAN_RED`** for 2P hotseat, or AI planner for 1P):
   - Physics paused.
   - Click a **command banner** (100-man, 1,000-man, or General) and **drag** on the map to set destination + frontage/facing in a single gesture.
   - Select **Formation** (`Line`, `Wedge`, `Ring`, `Skirmish`), **Doctrine** (`Rotate`, `Brace`, `Push`, `Yield`, `Skirmish`), and optional **Delay** (`0 s`, `1.5 s`, `3.0 s`).
   - Only the active player's ghost arrows and formation footprints are drawn; opponent orders remain hidden (*fog of intent*).
2. **`PHASE_RESOLVE` (`4.0 s` = `400` physics ticks):**
   - Both sides' orders execute simultaneously through [`world_step`](mob.c).
   - Orders arrive at child units after `relay_delay_s` (modulated by distance / living commanders).
   - Optional **Turn Replay** (trivially supported via deterministic replay from turn-start snapshot).

---

## 6. Phased Implementation Roadmap

1. **Stage 1 — Parametric Formations & File-Closing:** Arbitrary-$N$ `FORM_LINE`/`WEDGE`/`RING`/`SKIRMISH` + `(file, rank)` preservation in `swarm.h` & `mob.c`.
2. **Stage 2 — Unit Doctrines & Roman Rank Rotation:** `DRILL_ROTATE_RANKS`, `DRILL_BRACE`, `DRILL_PUSH`, `DRILL_SKIRMISH` with headless A/B validation (e.g., 150 rotating vs. 150 static infantry).
3. **Stage 3 — Player-Designed Command Hierarchy:** `CommandNode` tree + template builder (`5 → 100 → 1000` or custom), leader aura, decapitation shock, succession delay, and order relay lag.
4. **Stage 4 — WEGO Turn Loop & Banner UI:** `PHASE_PLAN` / `PHASE_RESOLVE` state machine in `main.c`, drag-to-deploy formation footprints and ghost order arrows in `scene_draw.c`.
