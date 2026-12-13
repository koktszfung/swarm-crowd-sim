#pragma once

#include <stdint.h>
#include "mob.h"

typedef enum {
    GEN_TACTICIAN   = 0, /* Riboku-style: flank/trap discipline, anti-cav squares, delayed wings */
    GEN_AGGRESSIVE  = 1, /* Duke Hyou-style: bold wedge charges, shock push, high unpredictability */
    GEN_DEFENSIVE   = 2, /* Roman-style: high ground, Roman rank rotation, early shield squares */
    GEN_CHAMPION    = 3, /* GA-evolved Champion general (Phase 4 trained genome) */
    GEN_STYLE_COUNT = 4
} GeneralStyle;

/* Flat, bounded parametric personality for rule-based and Sep-CMA-ES-evolved AI generals.
   Tactical genes (27) govern deployment, geometry, drills, tempo, and coordination.
   Style/difficulty settings (`randomness`, `cmd_hop_delay_s`) are kept fixed during
   optimization so the trainer cannot trivialize handicaps to zero. */
typedef struct {
    /* 1. Personality & Style/Difficulty Stochasticity */
    float w_agg;                 /* [0.40, 2.00] aggressive play multiplier */
    float w_def;                 /* [0.40, 2.00] defensive play multiplier */
    float w_tac;                 /* [0.40, 2.00] tactical/flank play multiplier */
    float randomness;            /* [0.00, 0.60] STYLE/DIFFICULTY (fixed in training): score noise & anchor jitter */

    /* 2. Pre-Battle Deployment & Wing Posture */
    float wing_asymmetry;        /* [-1.00, +1.00] negative=North overload, positive=South overload */
    float reserve_frac;          /* [0.00, 0.45] combat soldier fraction held in rear reserve */
    float crest_affinity;        /* [0.00, 2.00] preference for seizing elevated ground */

    /* 3. Formation Geometry & Drill Preferences */
    float inf_frontage_m;        /* [7.0, 18.0] signature infantry frontage (m) */
    int   inf_ranks;             /* [2, 6] signature infantry rank depth */
    float elastic_flex_m;        /* [0.0, 8.0] yield distance for DRILL_ELASTIC_HOLD */
    float brace_bias;            /* [0.00, 1.00] DRILL_BRACE vs DRILL_ELASTIC_HOLD under PUSH */
    float rotate_stamina_thresh; /* [0.50, 0.95] stamina threshold for DRILL_ROTATE_RANKS */

    /* 4. Tempo, Risk & King Posture */
    float cav_delay_prob;        /* [0.00, 1.00] chance to stagger cavalry Hammer & Anvil timing on unpinned infantry */
    float cav_delay_s;           /* [0.0, 3.0] Hammer & Anvil stagger delay (s) waiting for friendly infantry pin */
    float cleanup_broken_frac;   /* [0.10, 0.50] enemy active fraction triggering King convergence */
    float king_guard_radius_m;   /* [4.0, 12.0] Royal Guard keep radius & rescue sensitivity */
    float retreat_panic_thresh;  /* [0.25, 0.85] mean panic threshold to pull a battered mob back */

    /* 5. Ranged & Dynamic Team Control */
    float archer_standoff_m;     /* [14.0, 24.0] preferred archer volley standoff distance */
    float kite_dist_m;           /* [8.0, 16.0] archer fallback trigger distance */
    float split_flank_thresh;    /* [0.00, 1.00] tendency to split healthy mob to flank/pursue */
    float merge_depleted_frac;   /* [0.00, 0.50] strength fraction below which adjacent mobs merge */

    /* 6. Command Hierarchy Organization */
    int   cmd_squad_size;        /* [5, 25] micro-squad size (Swarm.group_id) */
    int   cmd_group_by;          /* [1, 6] companies per regiment (1 = flat 2-tier) */
    float cmd_hop_delay_s;       /* [0.20, 1.20] STYLE/DIFFICULTY (fixed in training): per-hop relay latency (s) */

    /* 7. Role Adaptation, Breakthrough, Focus-Fire & Echelon Timing */
    float defender_posture_shift;/* [-0.50, +0.80] extra def/agg shift on asymmetric Defender/Attacker maps */
    float inf_wedge_bias;        /* [0.00, 1.00] infantry FORM_WEDGE+PUSH breakthrough tendency */
    float focus_fire_bias;       /* [0.00, 1.00] explicit target_mob lock for focus-fire & fleeing pursuit */
    float split_echelon_bias;    /* [0.00, 1.00] Echelon (front/rear) vs Wings (left/right) split preference */
    float order_delay_s;         /* [0.00, 2.00] staggered timing delay (s) for reserve/flank infantry waves */
} GeneralGenome;

#include <stdio.h>
#include <stddef.h>

typedef struct {
    const char *name;
    size_t offset;
    int is_int;
    int optimizable;
    float lo;
    float hi;
} GeneralGeneSpec;

int                    ai_general_gene_count(void);
const GeneralGeneSpec *ai_general_gene_spec(int idx);
float                  ai_general_gene_get(const GeneralGenome *genome, int idx);
void                   ai_general_gene_set(GeneralGenome *genome, int idx, float val);
void                   ai_general_print_genome(FILE *fp, const GeneralGenome *genome, const char *var_name);

const char   *ai_general_style_name(GeneralStyle style);
int           ai_general_parse_style(const char *name, GeneralStyle *out);
GeneralGenome ai_general_preset(GeneralStyle style);
void          ai_general_clamp_genome(GeneralGenome *genome);
/* Apply difficulty/style settings (randomness, cmd_hop_delay_s) without altering tactical genes. */
void          ai_general_apply_difficulty(GeneralGenome *genome, float randomness, float cmd_hop_delay_s);
/* Load a GeneralGenome from a C initializer file emitted by train_general --out (or key=value text). */
int           ai_general_load_genome(const char *path, GeneralGenome *out);

/* Build (or rebuild) a faction's command hierarchy via world_cmd_build_hierarchy using genome knobs.
   Returns the Army root CommandNode id (or CMD_NONE if no combat mobs exist). */
int  world_wego_ai_build_hierarchy_genome(World *world, uint8_t faction, const GeneralGenome *genome);
int  world_wego_ai_build_hierarchy(World *world, uint8_t faction, GeneralStyle style);

/* Pre-battle disposition during WEGO_DEPLOY: repositions & snaps combat mobs cleanly into
   formation slots inside the faction's deployment zone and builds the general's command hierarchy. */
void world_wego_ai_deploy_genome(World *world, uint8_t faction, const GeneralGenome *genome);
void world_wego_ai_deploy(World *world, uint8_t faction, GeneralStyle style);

/* Utility-scored rule engine with seeded controlled randomness.
   Queues one blind WegoOrder per alive mob of `faction` using only visible battlefield state.
   If randomness_override >= 0.0f, it overrides genome->randomness. */
void world_wego_ai_plan_genome(World *world, uint8_t faction, const GeneralGenome *genome,
                               float randomness_override);
void world_wego_ai_plan(World *world, uint8_t faction, GeneralStyle style, float randomness);

/* Execute a full simultaneous AI-vs-AI WEGO planning phase + commit for one turn. */
void world_wego_plan_turn_genomes(World *world, int turn, int turn_steps,
                                  const GeneralGenome *blue_g, float blue_rand,
                                  const GeneralGenome *red_g, float red_rand);
