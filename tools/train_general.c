/*
 * tools/train_general.c — Headless Evolutionary GA General Trainer (Phase 4)
 *
 * Evolves GeneralGenome personalities across symmetric and asymmetric WEGO
 * battles using battle-level OpenMP parallelism, skip_metrics fast-paths,
 * early-exit battle termination, Hall-of-Fame anti-cycling opponents, and
 * optional full-scale production-fidelity re-validation.
 *
 * Zero SDL2 dependency. Build via: make train_general
 */
#include "ai_general.h"
#include "common.h"
#include "mob.h"
#include "scenario.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _OPENMP
#include <omp.h>
#endif

#define PI_F 3.14159265f
#define WEGO_TURN_STEPS 400 /* 4.0s @ 100 Hz */
#define BASELINE_OPPS 3
#define HOF_MAX 16
#define MAX_OPPS (BASELINE_OPPS + HOF_MAX)
#define MAX_POP 128

/* ============================================================================
 * 1. Deterministic PRNG (SplitMix64 + Box-Muller Gaussian)
 * ============================================================================ */
static uint64_t sm64_next(uint64_t *state) {
    uint64_t z = (*state += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

static float rng_f01(uint64_t *s) {
    return (float)((sm64_next(s) >> 40) & 0xFFFFFFu) / (float)0x1000000u;
}

static float rng_gauss(uint64_t *s) {
    float u1 = rng_f01(s);
    float u2 = rng_f01(s);
    if (u1 < 1.0e-6f) u1 = 1.0e-6f;
    return sqrtf(-2.0f * logf(u1)) * cosf(2.0f * PI_F * u2);
}

/* Common Random Numbers (CRN) seed fixed strictly per (tag, gen, sc_id, side, opp_uid, sd). */
static uint32_t crn_seed(uint32_t master_seed, uint32_t tag, uint32_t gen,
                         uint32_t sc_id, uint32_t side, uint32_t opp_uid, uint32_t sd) {
    uint64_t s = ((uint64_t)master_seed + 1ull) * 0x9E3779B97F4A7C15ull;
    s ^= ((uint64_t)tag + 1ull) * 0xBF58476D1CE4E5B9ull;
    s = sm64_next(&s) ^ ((uint64_t)(gen + 1u) * 0x94D049BB133111EBull);
    s = sm64_next(&s) ^ ((uint64_t)sc_id * 0x9E3779B1ull) ^
        ((uint64_t)side * 0x85EBCA77ull) ^ ((uint64_t)opp_uid * 0xC2B2AE3Dull);
    s = sm64_next(&s) ^ ((uint64_t)(sd + 1u) * 0x27D4EB2F165667C5ull);
    uint32_t out = (uint32_t)(s ^ (s >> 32));
    return out ? out : 1u;
}

/* Wilson score 95% confidence interval for binomial win rates. */
static void wilson_ci95(int wins, int n, float *lo_pct, float *hi_pct) {
    if (n <= 0) {
        *lo_pct = 0.0f;
        *hi_pct = 0.0f;
        return;
    }
    const float z = 1.959964f;
    const float z2 = z * z;
    float p = (float)wins / (float)n;
    float denom = 1.0f + z2 / (float)n;
    float center = (p + z2 / (2.0f * (float)n)) / denom;
    float rad = (z / denom) * sqrtf((p * (1.0f - p) + z2 / (4.0f * (float)n)) / (float)n);
    float lo = center - rad;
    float hi = center + rad;
    if (lo < 0.0f) lo = 0.0f;
    if (hi > 1.0f) hi = 1.0f;
    *lo_pct = lo * 100.0f;
    *hi_pct = hi * 100.0f;
}

static double wall_seconds(void) {
#ifdef _OPENMP
    return omp_get_wtime();
#else
    return (double)clock() / (double)CLOCKS_PER_SEC;
#endif
}

/* ============================================================================
 * 2. GeneralGenome Gene Descriptor Table (All 29 Knobs)
 * ============================================================================ */
typedef struct {
    const char *name;
    size_t offset;
    int is_int;
    float lo;
    float hi;
    float sigma;
} GeneSpec;

#define GENE_F(field, lo, hi, sig) { #field, offsetof(GeneralGenome, field), 0, (lo), (hi), (sig) }
#define GENE_I(field, lo, hi, sig) { #field, offsetof(GeneralGenome, field), 1, (lo), (hi), (sig) }

static const GeneSpec GENES[] = {
    GENE_F(w_agg,                  0.40f,  2.00f, 0.22f),
    GENE_F(w_def,                  0.40f,  2.00f, 0.22f),
    GENE_F(w_tac,                  0.40f,  2.00f, 0.22f),
    GENE_F(randomness,             0.00f,  0.60f, 0.08f),

    GENE_F(wing_asymmetry,        -1.00f,  1.00f, 0.30f),
    GENE_F(reserve_frac,           0.00f,  0.45f, 0.08f),
    GENE_F(crest_affinity,         0.00f,  2.00f, 0.30f),

    GENE_F(inf_frontage_m,         7.00f, 18.00f, 1.60f),
    GENE_I(inf_ranks,              2.00f,  6.00f, 1.00f),
    GENE_F(elastic_flex_m,         0.00f,  8.00f, 1.20f),
    GENE_F(brace_bias,             0.00f,  1.00f, 0.18f),
    GENE_F(rotate_stamina_thresh,  0.50f,  0.95f, 0.08f),

    GENE_F(cav_delay_prob,         0.00f,  1.00f, 0.20f),
    GENE_F(cav_delay_s,            0.00f,  3.00f, 0.50f),
    GENE_F(cleanup_broken_frac,    0.10f,  0.50f, 0.07f),
    GENE_F(king_guard_radius_m,    4.00f, 12.00f, 1.20f),
    GENE_F(retreat_panic_thresh,   0.25f,  0.85f, 0.10f),

    GENE_F(archer_standoff_m,     14.00f, 24.00f, 1.60f),
    GENE_F(kite_dist_m,            8.00f, 16.00f, 1.40f),
    GENE_F(split_flank_thresh,     0.00f,  1.00f, 0.18f),
    GENE_F(merge_depleted_frac,    0.00f,  0.50f, 0.09f),

    GENE_I(cmd_squad_size,         5.00f, 25.00f, 3.50f),
    GENE_I(cmd_group_by,           1.00f,  6.00f, 1.00f),
    GENE_F(cmd_hop_delay_s,        0.20f,  1.20f, 0.16f),

    GENE_F(defender_posture_shift,-0.50f,  0.80f, 0.20f),
    GENE_F(inf_wedge_bias,         0.00f,  1.00f, 0.18f),
    GENE_F(focus_fire_bias,        0.00f,  1.00f, 0.18f),
    GENE_F(split_echelon_bias,     0.00f,  1.00f, 0.18f),
    GENE_F(order_delay_s,          0.00f,  2.00f, 0.35f)
};

static const int NUM_GENES = (int)(sizeof(GENES) / sizeof(GENES[0]));

static float gene_get(const GeneralGenome *g, int idx) {
    const unsigned char *base = (const unsigned char *)g;
    if (GENES[idx].is_int) {
        int v = 0;
        memcpy(&v, base + GENES[idx].offset, sizeof(int));
        return (float)v;
    }
    float v = 0.0f;
    memcpy(&v, base + GENES[idx].offset, sizeof(float));
    return v;
}

static void gene_set(GeneralGenome *g, int idx, float val) {
    unsigned char *base = (unsigned char *)g;
    if (val < GENES[idx].lo) val = GENES[idx].lo;
    if (val > GENES[idx].hi) val = GENES[idx].hi;
    if (GENES[idx].is_int) {
        int iv = (int)lroundf(val);
        memcpy(base + GENES[idx].offset, &iv, sizeof(int));
    } else {
        memcpy(base + GENES[idx].offset, &val, sizeof(float));
    }
}

static GeneralGenome genome_random(uint64_t *rng) {
    GeneralGenome g;
    memset(&g, 0, sizeof(g));
    for (int i = 0; i < NUM_GENES; ++i) {
        float v = GENES[i].lo + rng_f01(rng) * (GENES[i].hi - GENES[i].lo);
        gene_set(&g, i, v);
    }
    ai_general_clamp_genome(&g);
    return g;
}

static void genome_mutate(GeneralGenome *g, uint64_t *rng, float mut_rate, float sigma_scale) {
    for (int i = 0; i < NUM_GENES; ++i) {
        if (rng_f01(rng) < mut_rate) {
            float cur = gene_get(g, i);
            float nv = cur + rng_gauss(rng) * GENES[i].sigma * sigma_scale;
            gene_set(g, i, nv);
        }
    }
    ai_general_clamp_genome(g);
}

static GeneralGenome genome_crossover(const GeneralGenome *a, const GeneralGenome *b, uint64_t *rng) {
    GeneralGenome c;
    memset(&c, 0, sizeof(c));
    int blend = (rng_f01(rng) < 0.65f);
    for (int i = 0; i < NUM_GENES; ++i) {
        float va = gene_get(a, i);
        float vb = gene_get(b, i);
        float vc;
        if (blend) {
            /* BLX-alpha (alpha = 0.25) */
            float lo = va < vb ? va : vb;
            float hi = va > vb ? va : vb;
            float span = hi - lo;
            float alpha = 0.25f * span;
            vc = (lo - alpha) + rng_f01(rng) * (span + 2.0f * alpha);
        } else {
            vc = (rng_f01(rng) < 0.5f) ? va : vb;
        }
        gene_set(&c, i, vc);
    }
    ai_general_clamp_genome(&c);
    return c;
}

static void genome_print_c_initializer(FILE *fp, const char *var_name, const GeneralGenome *g) {
    fprintf(fp, "static const GeneralGenome %s = {\n", var_name);
    for (int i = 0; i < NUM_GENES; ++i) {
        if (GENES[i].is_int) {
            fprintf(fp, "    .%-22s = %d%s\n", GENES[i].name, (int)lroundf(gene_get(g, i)),
                    (i + 1 < NUM_GENES) ? "," : "");
        } else {
            fprintf(fp, "    .%-22s = %.3ff%s\n", GENES[i].name, gene_get(g, i),
                    (i + 1 < NUM_GENES) ? "," : "");
        }
    }
    fprintf(fp, "};\n");
}

/* ============================================================================
 * 3. Compact Scaled Training Scenarios (Fast ~260-300 Soldier Archetypes)
 *    + Full-Scale Real Scenarios (scenario_begin)
 * ============================================================================ */
enum {
    GA_SC_SHUKAI = 0,
    GA_SC_RIDGE_ASSAULT,
    GA_SC_CHOKE_PASS,
    GA_SC_HAMMER_ANVIL,
    GA_SC_COUNT
};

static const char *REAL_SCENARIO_NAMES[GA_SC_COUNT] = {
    "war_shukai",
    "war_ridge_assault",
    "war_choke_pass",
    "war_hammer_anvil"
};

static const char *COMPACT_SCENARIO_NAMES[GA_SC_COUNT] = {
    "ga_shukai",
    "ga_ridge_assault",
    "ga_choke_pass",
    "ga_hammer_anvil"
};

static MobParams ga_params(float v0, float tau, float r, float S, uint32_t col) {
    MobParams p;
    p.v0 = v0;
    p.tau = tau;
    p.r_min = r;
    p.r_max = r;
    p.A = 2.0f * S;
    p.B = 0.06f * S;
    p.panic = 0.0f;
    p.aggression = 1.0f;
    p.cohesion = 0.0f;
    p.colour = col;
    return p;
}

static void ga_add_hill(World *w, float hx, float hy, float rad, float peak_m) {
    int fw = world_flow_width();
    int fh = world_flow_height();
    float cw = (float)WIN_WIDTH / (float)fw;
    float ch = (float)WIN_HEIGHT / (float)fh;
    float inv_r2 = 1.0f / (rad * rad);
    for (int cy = 0; cy < fh; ++cy) {
        float y = ((float)cy + 0.5f) * ch;
        for (int cx = 0; cx < fw; ++cx) {
            float x = ((float)cx + 0.5f) * cw;
            float dx = x - hx, dy = y - hy;
            float d2 = dx * dx + dy * dy;
            if (d2 > 4.0f * rad * rad) continue;
            float add = peak_m * expf(-d2 * inv_r2);
            float cur = 0.0f;
            world_sample_terrain(w, x, y, &cur, NULL, NULL);
            world_set_height(w, cx, cy, cur + add);
        }
    }
}

static int first_agent_of(const World *w, MobId m) {
    const Swarm *s = world_swarm((World *)w);
    for (size_t a = 0; a < s->count; ++a) {
        if (world_agent_mob(w, a) == m) return (int)a;
    }
    return -1;
}

static void add_ga_box_wall(World *w, float x0, float y0, float x1, float y1) {
    world_add_wall(w, x0, y0, x1, y0);
    world_add_wall(w, x1, y0, x1, y1);
    world_add_wall(w, x1, y1, x0, y1);
    world_add_wall(w, x0, y1, x0, y0);
}

static void add_ga_king_and_guard(World *w, uint8_t fac, float S, float kx, float ky,
                                  int guard_n, uint32_t seed) {
    uint32_t col_k = (fac == 1) ? 0xFACC15u : 0xFDE047u;
    uint32_t col_g = (fac == 1) ? 0x1E3A8Au : 0x7F1D1Du;
    MobParams pk = ga_params(1.55f * S, 0.55f, 0.25f * S, S, col_k);
    MobParams pg = ga_params(1.40f * S, 0.55f, 0.22f * S, S, col_g);
    MobId km = mob_create(w, pk);
    MobId gm = mob_create(w, pg);
    world_place_in_mob(w, km, 0.25f * S, kx, ky);
    mob_set_faction(w, km, fac);
    mob_set_unit_type(w, km, UNIT_INFANTRY);
    mob_set_retreat(w, km, vec2(kx, ky));
    int ka = first_agent_of(w, km);
    if (ka >= 0) world_set_agent_role(w, (size_t)ka, ROLE_KING, 450.0f, 100.0f, 0.26f * S);

    mob_spawn_disc(w, gm, (size_t)guard_n, region_disc(kx, ky, 2.8f * S), seed);
    mob_set_faction(w, gm, fac);
    mob_set_unit_type(w, gm, UNIT_INFANTRY);
    mob_set_doctrine(w, gm, DRILL_BRACE);
    mob_set_retreat(w, gm, vec2(kx, ky));
    mob_deploy_formation(w, gm, vec2(kx, ky), (fac == 1) ? 0.0f : PI_F, FORM_RING, 0.0f, 2, 0.80f);
    if (ka >= 0) mob_set_formation_shape(w, gm, FORM_RING, ka, 2.2f * S);
}

/* Build fast ~260-300 agent arena mirroring one of the 4 scenario archetypes */
static World *build_compact_scenario(int sc_id, uint32_t seed, int substeps, ScenarioMeta *out_meta) {
    float S = 11.0f;
    World *w = world_create(420, 40);
    if (!w) return NULL;
    world_seed(w, seed);
    world_enable_combat(w, 1);
    world_set_evac_physics(w, 1, substeps, S);
    world_set_contact(w, 1.0e5f, 2400.0f, 0.45f, 1.5e5f);
    world_set_wall_social(w, 260.0f, 0.08f);
    world_enable_terrain(w, 1, 0.72f, 0.90f);
    world_set_skip_metrics(w, 1);

    MobParams b_inf_p = ga_params(1.35f * S, 0.55f, 0.22f * S, S, 0x2B59C3u);
    MobParams r_inf_p = ga_params(1.35f * S, 0.55f, 0.22f * S, S, 0xD1495Bu);
    MobParams b_arc_p = ga_params(1.55f * S, 0.55f, 0.22f * S, S, 0x38BDF8u);
    MobParams r_arc_p = ga_params(1.55f * S, 0.55f, 0.22f * S, S, 0xF59E0Bu);
    MobParams b_cav_p = ga_params(3.45f * S, 0.85f, 0.34f * S, S, 0x1D4ED8u);
    MobParams r_cav_p = ga_params(3.45f * S, 0.85f, 0.34f * S, S, 0xB91C1Cu);

    ScenarioMeta meta;
    memset(&meta, 0, sizeof(meta));

    if (sc_id == GA_SC_SHUKAI) {
        /* Symmetric 140v140 + Kings & Royal Guards, North & South hills */
        ga_add_hill(w, 260.0f, 120.0f, 120.0f, 2.2f);
        ga_add_hill(w, 540.0f, 120.0f, 120.0f, 2.2f);
        ga_add_hill(w, 260.0f, 480.0f, 110.0f, 1.8f);
        ga_add_hill(w, 540.0f, 480.0f, 110.0f, 1.8f);
        meta.expected_strength_ratio = 1.0f;
        meta.faction_role[0] = ROLE_SYMMETRIC;
        meta.faction_role[1] = ROLE_SYMMETRIC;
        meta.timeout_winner = 0;
        meta.deploy_rect[0] = (DeployRect){ 45.0f, 45.0f, 340.0f, 555.0f };
        meta.deploy_rect[1] = (DeployRect){ 460.0f, 45.0f, 755.0f, 555.0f };

        MobId b1 = mob_create(w, b_inf_p), b2 = mob_create(w, b_inf_p);
        MobId ba = mob_create(w, b_arc_p), bc = mob_create(w, b_cav_p);
        MobId r1 = mob_create(w, r_inf_p), r2 = mob_create(w, r_inf_p);
        MobId ra = mob_create(w, r_arc_p), rc = mob_create(w, r_cav_p);
        mob_spawn_rect(w, b1, 56, region_rect(220.0f, 210.0f, 70.0f, 160.0f), seed * 17u + 1u);
        mob_spawn_rect(w, b2, 30, region_rect(170.0f, 390.0f, 65.0f,  90.0f), seed * 17u + 2u);
        mob_spawn_rect(w, ba, 22, region_rect(170.0f, 100.0f, 65.0f,  80.0f), seed * 17u + 3u);
        mob_spawn_rect(w, bc, 22, region_rect(180.0f, 460.0f, 65.0f,  70.0f), seed * 17u + 4u);
        mob_spawn_rect(w, r1, 56, region_rect(510.0f, 210.0f, 70.0f, 160.0f), seed * 17u + 5u);
        mob_spawn_rect(w, r2, 30, region_rect(565.0f, 390.0f, 65.0f,  90.0f), seed * 17u + 6u);
        mob_spawn_rect(w, ra, 22, region_rect(565.0f, 100.0f, 65.0f,  80.0f), seed * 17u + 7u);
        mob_spawn_rect(w, rc, 22, region_rect(555.0f, 460.0f, 65.0f,  70.0f), seed * 17u + 8u);

        MobId bm[4] = {b1, b2, ba, bc}, rm[4] = {r1, r2, ra, rc};
        uint8_t ut[4] = {UNIT_INFANTRY, UNIT_INFANTRY, UNIT_ARCHER, UNIT_CAVALRY};
        for (int k = 0; k < 4; ++k) {
            mob_set_faction(w, bm[k], 1); mob_set_unit_type(w, bm[k], ut[k]); mob_set_retreat(w, bm[k], vec2(70.0f, 300.0f));
            mob_set_faction(w, rm[k], 2); mob_set_unit_type(w, rm[k], ut[k]); mob_set_retreat(w, rm[k], vec2(730.0f, 300.0f));
        }
        add_ga_king_and_guard(w, 1, S, 110.0f, 300.0f, 10, seed * 17u + 9u);
        add_ga_king_and_guard(w, 2, S, 690.0f, 300.0f, 10, seed * 17u + 10u);
    } else if (sc_id == GA_SC_RIDGE_ASSAULT) {
        /* Attacker Blue (~190) low ground vs Defender Red (~110) elevated ridge */
        ga_add_hill(w, 555.0f, 300.0f, 155.0f, 3.8f);
        ga_add_hill(w, 575.0f, 155.0f, 120.0f, 3.0f);
        ga_add_hill(w, 575.0f, 445.0f, 120.0f, 3.0f);
        meta.expected_strength_ratio = 1.72f;
        meta.faction_role[0] = ROLE_ATTACKER;
        meta.faction_role[1] = ROLE_DEFENDER;
        meta.timeout_winner = 2;
        meta.deploy_rect[0] = (DeployRect){ 45.0f, 45.0f, 330.0f, 555.0f };
        meta.deploy_rect[1] = (DeployRect){ 475.0f, 55.0f, 755.0f, 545.0f };

        MobId b1 = mob_create(w, b_inf_p), b2 = mob_create(w, b_inf_p), b3 = mob_create(w, b_inf_p);
        MobId ba = mob_create(w, b_arc_p), bc = mob_create(w, b_cav_p);
        MobId r1 = mob_create(w, r_inf_p), ra = mob_create(w, r_arc_p), rc = mob_create(w, r_cav_p);
        mob_spawn_rect(w, b1, 64, region_rect(220.0f, 220.0f, 70.0f, 150.0f), seed * 19u + 1u);
        mob_spawn_rect(w, b2, 42, region_rect(170.0f,  95.0f, 70.0f,  95.0f), seed * 19u + 2u);
        mob_spawn_rect(w, b3, 34, region_rect(150.0f, 390.0f, 70.0f,  95.0f), seed * 19u + 3u);
        mob_spawn_rect(w, ba, 22, region_rect(120.0f, 250.0f, 55.0f,  95.0f), seed * 19u + 4u);
        mob_spawn_rect(w, bc, 28, region_rect(210.0f, 455.0f, 75.0f,  75.0f), seed * 19u + 5u);

        mob_spawn_rect(w, r1, 56, region_rect(510.0f, 220.0f, 70.0f, 160.0f), seed * 19u + 6u);
        mob_spawn_rect(w, ra, 28, region_rect(565.0f, 115.0f, 65.0f,  90.0f), seed * 19u + 7u);
        mob_spawn_rect(w, rc, 16, region_rect(565.0f, 425.0f, 65.0f,  85.0f), seed * 19u + 8u);

        MobId bm[5] = {b1, b2, b3, ba, bc};
        uint8_t but[5] = {UNIT_INFANTRY, UNIT_INFANTRY, UNIT_INFANTRY, UNIT_ARCHER, UNIT_CAVALRY};
        for (int k = 0; k < 5; ++k) {
            mob_set_faction(w, bm[k], 1); mob_set_unit_type(w, bm[k], but[k]); mob_set_retreat(w, bm[k], vec2(70.0f, 300.0f));
        }
        MobId rm[3] = {r1, ra, rc};
        uint8_t rut[3] = {UNIT_INFANTRY, UNIT_ARCHER, UNIT_CAVALRY};
        for (int k = 0; k < 3; ++k) {
            mob_set_faction(w, rm[k], 2); mob_set_unit_type(w, rm[k], rut[k]); mob_set_retreat(w, rm[k], vec2(730.0f, 300.0f));
        }
        add_ga_king_and_guard(w, 1, S, 100.0f, 300.0f, 10, seed * 19u + 9u);
        add_ga_king_and_guard(w, 2, S, 690.0f, 300.0f, 10, seed * 19u + 10u);
    } else if (sc_id == GA_SC_CHOKE_PASS) {
        /* Stone gorge pass with central gap + secondary North flank pass */
        add_ga_box_wall(w, 372.0f, 120.0f, 428.0f, 238.0f);
        add_ga_box_wall(w, 372.0f, 362.0f, 428.0f, 578.0f);
        ga_add_hill(w, 515.0f, 165.0f, 105.0f, 2.6f);
        ga_add_hill(w, 515.0f, 435.0f, 105.0f, 2.6f);
        meta.expected_strength_ratio = 1.25f;
        meta.faction_role[0] = ROLE_ATTACKER;
        meta.faction_role[1] = ROLE_DEFENDER;
        meta.timeout_winner = 2;
        meta.deploy_rect[0] = (DeployRect){ 45.0f, 45.0f, 336.0f, 555.0f };
        meta.deploy_rect[1] = (DeployRect){ 464.0f, 45.0f, 755.0f, 555.0f };

        MobId b1 = mob_create(w, b_inf_p), b2 = mob_create(w, b_inf_p);
        MobId ba = mob_create(w, b_arc_p), bc = mob_create(w, b_cav_p);
        MobId r1 = mob_create(w, r_inf_p), r2 = mob_create(w, r_inf_p);
        MobId ra = mob_create(w, r_arc_p), rc = mob_create(w, r_cav_p);
        mob_spawn_rect(w, b1, 70, region_rect(225.0f, 235.0f, 70.0f, 130.0f), seed * 23u + 1u);
        mob_spawn_rect(w, b2, 38, region_rect(210.0f,  55.0f, 75.0f,  60.0f), seed * 23u + 2u);
        mob_spawn_rect(w, ba, 24, region_rect(140.0f, 170.0f, 55.0f,  95.0f), seed * 23u + 3u);
        mob_spawn_rect(w, bc, 28, region_rect(155.0f, 380.0f, 75.0f,  85.0f), seed * 23u + 4u);

        mob_spawn_rect(w, r1, 56, region_rect(495.0f, 235.0f, 70.0f, 130.0f), seed * 23u + 5u);
        mob_spawn_rect(w, r2, 24, region_rect(510.0f,  55.0f, 70.0f,  60.0f), seed * 23u + 6u);
        mob_spawn_rect(w, ra, 28, region_rect(510.0f, 385.0f, 65.0f,  85.0f), seed * 23u + 7u);
        mob_spawn_rect(w, rc, 18, region_rect(585.0f, 150.0f, 65.0f,  75.0f), seed * 23u + 8u);

        MobId bm[4] = {b1, b2, ba, bc}, rm[4] = {r1, r2, ra, rc};
        uint8_t ut[4] = {UNIT_INFANTRY, UNIT_INFANTRY, UNIT_ARCHER, UNIT_CAVALRY};
        for (int k = 0; k < 4; ++k) {
            mob_set_faction(w, bm[k], 1); mob_set_unit_type(w, bm[k], ut[k]); mob_set_retreat(w, bm[k], vec2(70.0f, 300.0f));
            mob_set_faction(w, rm[k], 2); mob_set_unit_type(w, rm[k], ut[k]); mob_set_retreat(w, rm[k], vec2(730.0f, 300.0f));
        }
        add_ga_king_and_guard(w, 1, S, 100.0f, 300.0f, 10, seed * 23u + 9u);
        add_ga_king_and_guard(w, 2, S, 695.0f, 300.0f, 10, seed * 23u + 10u);
    } else {
        /* GA_SC_HAMMER_ANVIL: Cav-heavy mobile Blue (140) vs Phalanx+Archer Red (160) */
        ga_add_hill(w, 400.0f, 110.0f, 130.0f, 1.5f);
        ga_add_hill(w, 400.0f, 490.0f, 130.0f, 1.5f);
        meta.expected_strength_ratio = 0.88f;
        meta.faction_role[0] = ROLE_SYMMETRIC;
        meta.faction_role[1] = ROLE_SYMMETRIC;
        meta.timeout_winner = 0;
        meta.deploy_rect[0] = (DeployRect){ 45.0f, 45.0f, 340.0f, 555.0f };
        meta.deploy_rect[1] = (DeployRect){ 460.0f, 45.0f, 755.0f, 555.0f };

        MobId b1 = mob_create(w, b_inf_p), ba = mob_create(w, b_arc_p);
        MobId bc1 = mob_create(w, b_cav_p), bc2 = mob_create(w, b_cav_p);
        MobId r1 = mob_create(w, r_inf_p), r2 = mob_create(w, r_inf_p);
        MobId ra = mob_create(w, r_arc_p), rc = mob_create(w, r_cav_p);

        mob_spawn_rect(w, b1,  52, region_rect(225.0f, 225.0f, 70.0f, 145.0f), seed * 29u + 1u);
        mob_spawn_rect(w, ba,  18, region_rect(145.0f, 250.0f, 55.0f, 100.0f), seed * 29u + 2u);
        mob_spawn_rect(w, bc1, 30, region_rect(210.0f,  85.0f, 75.0f,  85.0f), seed * 29u + 3u);
        mob_spawn_rect(w, bc2, 30, region_rect(210.0f, 430.0f, 75.0f,  85.0f), seed * 29u + 4u);

        mob_spawn_rect(w, r1,  70, region_rect(505.0f, 210.0f, 75.0f, 175.0f), seed * 29u + 5u);
        mob_spawn_rect(w, r2,  36, region_rect(550.0f, 405.0f, 70.0f,  95.0f), seed * 29u + 6u);
        mob_spawn_rect(w, ra,  32, region_rect(555.0f, 105.0f, 70.0f,  95.0f), seed * 29u + 7u);
        mob_spawn_rect(w, rc,  12, region_rect(610.0f, 260.0f, 55.0f,  75.0f), seed * 29u + 8u);

        MobId bm[4] = {b1, ba, bc1, bc2};
        uint8_t but[4] = {UNIT_INFANTRY, UNIT_ARCHER, UNIT_CAVALRY, UNIT_CAVALRY};
        for (int k = 0; k < 4; ++k) {
            mob_set_faction(w, bm[k], 1); mob_set_unit_type(w, bm[k], but[k]); mob_set_retreat(w, bm[k], vec2(70.0f, 300.0f));
        }
        MobId rm[4] = {r1, r2, ra, rc};
        uint8_t rut[4] = {UNIT_INFANTRY, UNIT_INFANTRY, UNIT_ARCHER, UNIT_CAVALRY};
        for (int k = 0; k < 4; ++k) {
            mob_set_faction(w, rm[k], 2); mob_set_unit_type(w, rm[k], rut[k]); mob_set_retreat(w, rm[k], vec2(730.0f, 300.0f));
        }
        add_ga_king_and_guard(w, 1, S, 100.0f, 300.0f, 10, seed * 29u + 9u);
        add_ga_king_and_guard(w, 2, S, 700.0f, 300.0f, 10, seed * 29u + 10u);
    }

    world_set_deploy_zone(w, 1, region_rect(meta.deploy_rect[0].min_x, meta.deploy_rect[0].min_y,
                                            meta.deploy_rect[0].max_x - meta.deploy_rect[0].min_x,
                                            meta.deploy_rect[0].max_y - meta.deploy_rect[0].min_y));
    world_set_deploy_zone(w, 2, region_rect(meta.deploy_rect[1].min_x, meta.deploy_rect[1].min_y,
                                            meta.deploy_rect[1].max_x - meta.deploy_rect[1].min_x,
                                            meta.deploy_rect[1].max_y - meta.deploy_rect[1].min_y));
    world_set_faction_role(w, 1, (int)meta.faction_role[0]);
    world_set_faction_role(w, 2, (int)meta.faction_role[1]);
    world_set_timeout_winner(w, meta.timeout_winner);
    if (out_meta) *out_meta = meta;
    return w;
}

/* ============================================================================
 * 4. Single Headless Battle Rollout + Asymmetry-Normalized Fitness
 * ============================================================================ */
typedef struct {
    int winner;          /* 0=draw, 1=Blue, 2=Red */
    int king_captured;   /* 1 if winner captured enemy King */
    int steps_taken;
    int max_steps;
    int blue_init;
    int red_init;
    int blue_active;
    int red_active;
    float expected_ratio;
    int nan_events;
} RolloutOutcome;

static RolloutOutcome run_battle_rollout(int use_full_scenarios, int sc_id, uint32_t seed,
                                         const GeneralGenome *g_blue, const GeneralGenome *g_red,
                                         int max_steps, int screen_substeps, int use_skip_metrics) {
    RolloutOutcome out;
    memset(&out, 0, sizeof(out));
    out.max_steps = max_steps;

    World *w = NULL;
    Scenario *sc = NULL;
    ScenarioMeta meta;
    memset(&meta, 0, sizeof(meta));

    if (use_full_scenarios) {
        w = world_create(2400, 64);
        if (!w) return out;
        sc = scenario_begin(w, REAL_SCENARIO_NAMES[sc_id], seed);
        if (!sc) { world_destroy(w); return out; }
        const ScenarioMeta *sm = scenario_meta(sc);
        if (sm) meta = *sm;
        world_set_skip_metrics(w, use_skip_metrics);
        world_set_fast_open_flow(w, use_skip_metrics);
        if (screen_substeps > 0) {
            world_set_evac_physics(w, 1, screen_substeps, world_px_per_meter(w));
        }
    } else {
        int sub = (screen_substeps > 0) ? screen_substeps : 2;
        w = build_compact_scenario(sc_id, seed, sub, &meta);
        if (!w) return out;
        world_set_skip_metrics(w, use_skip_metrics);
        world_set_fast_open_flow(w, use_skip_metrics);
    }

    out.expected_ratio = (meta.expected_strength_ratio > 0.05f) ? meta.expected_strength_ratio : 1.0f;

    /* Pre-battle WEGO_DEPLOY disposition & general-specific command hierarchy */
    world_wego_set_phase(w, WEGO_DEPLOY, 0, 0);
    world_wego_ai_deploy_genome(w, 1, g_blue);
    world_wego_ai_deploy_genome(w, 2, g_red);

    int ba0 = 0, br0 = 0, bd0 = 0, ra0 = 0, rr0 = 0, rd0 = 0;
    world_faction_stats(w, 1, &ba0, &br0, &bd0);
    world_faction_stats(w, 2, &ra0, &rr0, &rd0);
    out.blue_init = ba0 > 0 ? ba0 : 1;
    out.red_init  = ra0 > 0 ? ra0 : 1;

    int winner = 0;
    int outcome_code = OUTCOME_ONGOING;
    int step = 0;
    for (step = 0; step < max_steps; ++step) {
        if ((step % WEGO_TURN_STEPS) == 0) {
            int turn = step / WEGO_TURN_STEPS + 1;
            world_wego_clear_orders(w, 0);
            world_wego_set_phase(w, WEGO_PLAN_BLUE, turn, 0);
            world_wego_ai_plan_genome(w, 1, g_blue, -1.0f);
            world_wego_set_phase(w, WEGO_PLAN_RED, turn, 0);
            world_wego_ai_plan_genome(w, 2, g_red, -1.0f);
            world_wego_commit(w);
            world_wego_set_phase(w, WEGO_RESOLVE, turn, WEGO_TURN_STEPS);
        }
        world_step(w);
        if (sc) scenario_after_step(sc, w, step + 1);

        /* Early-exit termination check every 0.5s (50 steps) */
        if (((step + 1) % 50) == 0) {
            winner = world_battle_winner(w, 0, &outcome_code);
            if (winner != 0) {
                step++;
                break;
            }
            /* Also exit early on decisive army collapse (<= 8% active left, excluding solo King) */
            int ba = 0, br = 0, bd = 0, ra = 0, rr = 0, rd = 0;
            world_faction_stats(w, 1, &ba, &br, &bd);
            world_faction_stats(w, 2, &ra, &rr, &rd);
            if (ba <= (int)(0.08f * (float)out.blue_init) && ra > ba * 2) {
                winner = 2;
                outcome_code = OUTCOME_ARMY_WIPE;
                step++;
                break;
            }
            if (ra <= (int)(0.08f * (float)out.red_init) && ba > ra * 2) {
                winner = 1;
                outcome_code = OUTCOME_ARMY_WIPE;
                step++;
                break;
            }
        }
    }

    if (winner == 0) {
        winner = world_battle_winner(w, 1, &outcome_code);
    }

    int ba = 0, br = 0, bd = 0, ra = 0, rr = 0, rd = 0;
    world_faction_stats(w, 1, &ba, &br, &bd);
    world_faction_stats(w, 2, &ra, &rr, &rd);

    out.winner = winner;
    out.king_captured = (outcome_code == OUTCOME_KING_CAPTURE) ? 1 : 0;
    out.steps_taken = step;
    out.blue_active = ba;
    out.red_active  = ra;
    out.nan_events  = (int)world_nan_events(w);

    if (sc) scenario_free(sc);
    world_destroy(w);
    return out;
}

static float compute_fitness_for_side(const RolloutOutcome *r, uint8_t my_fac,
                                      int *out_win, int *out_kcap, float *out_surv) {
    float my_init = (my_fac == 1) ? (float)r->blue_init : (float)r->red_init;
    float en_init = (my_fac == 1) ? (float)r->red_init  : (float)r->blue_init;
    float my_act  = (my_fac == 1) ? (float)r->blue_active : (float)r->red_active;
    float en_act  = (my_fac == 1) ? (float)r->red_active  : (float)r->blue_active;
    float my_surv = my_act / (my_init > 1.0f ? my_init : 1.0f);
    float en_loss = (en_init - en_act) / (en_init > 1.0f ? en_init : 1.0f);
    if (en_loss < 0.0f) en_loss = 0.0f;

    /* Normalize by scenario strength asymmetry: winning as underdog earns extra credit */
    float my_ratio = (my_fac == 1) ? r->expected_ratio : (1.0f / r->expected_ratio);
    float underdog_mult = 1.0f / sqrtf(my_ratio > 0.1f ? my_ratio : 0.1f);
    if (underdog_mult < 0.72f) underdog_mult = 0.72f;
    if (underdog_mult > 1.40f) underdog_mult = 1.40f;

    float speed_bonus = 1.0f - (float)r->steps_taken / (float)(r->max_steps > 1 ? r->max_steps : 1);
    if (speed_bonus < 0.0f) speed_bonus = 0.0f;

    float fit = 0.0f;
    int won = (r->winner == (int)my_fac);
    int lost = (r->winner != 0 && r->winner != (int)my_fac);
    if (won) {
        fit += 1.00f * underdog_mult;
        fit += 0.30f * speed_bonus;
        if (r->king_captured) fit += 0.15f;
    } else if (lost) {
        fit -= 1.00f / underdog_mult;
    } else {
        /* Draw: slight penalty if strongly favored */
        if (my_ratio > 1.15f) fit -= 0.15f;
    }

    /* Casualty preservation + enemy attrition */
    fit += 0.40f * my_surv + 0.40f * en_loss;
    if (r->nan_events > 0) fit -= 5.0f;

    if (out_win)  *out_win  = won ? 1 : 0;
    if (out_kcap) *out_kcap = (won && r->king_captured) ? 1 : 0;
    if (out_surv) *out_surv = my_surv;
    return fit;
}

/* ============================================================================
 * 5. GA Population, Hall-of-Fame, Battle-Level OpenMP Evaluation & Evolution
 * ============================================================================ */
typedef struct {
    GeneralGenome genome;
    float fitness;
    float win_rate;
    float kcap_rate;
    float avg_surv;
} Individual;

typedef struct {
    GeneralGenome genome;
    int born_gen;
    uint32_t uid;
    float birth_fit;
} HofEntry;

typedef struct {
    GeneralGenome genome;
    char label[32];
    float fitness;
    float win_rate;
    float kcap_rate;
    float avg_surv;
} Finalist;

typedef struct {
    int indiv_idx;
    int sc_id;
    uint8_t cand_fac;
    int opp_idx;
    uint32_t seed;
} EvalJob;

typedef struct {
    float fit;
    int win;
    int kcap;
    float surv;
} EvalResult;

static const char *BASELINE_NAMES[BASELINE_OPPS] = {
    "Tactician",
    "Aggressive",
    "Defensive"
};

static int cmp_indiv_desc(const void *a, const void *b) {
    const Individual *ia = (const Individual *)a;
    const Individual *ib = (const Individual *)b;
    if (ib->fitness > ia->fitness) return 1;
    if (ib->fitness < ia->fitness) return -1;
    return 0;
}

static int cmp_finalist_desc(const void *a, const void *b) {
    const Finalist *fa = (const Finalist *)a;
    const Finalist *fb = (const Finalist *)b;
    if (fb->fitness > fa->fitness) return 1;
    if (fb->fitness < fa->fitness) return -1;
    if (fb->win_rate > fa->win_rate) return 1;
    if (fb->win_rate < fa->win_rate) return -1;
    return 0;
}

static float genome_norm_dist(const GeneralGenome *a, const GeneralGenome *b) {
    float sum_sq = 0.0f;
    for (int i = 0; i < NUM_GENES; ++i) {
        float span = GENES[i].hi - GENES[i].lo;
        if (span < 1e-6f) continue;
        float d = (gene_get(a, i) - gene_get(b, i)) / span;
        sum_sq += d * d;
    }
    return sqrtf(sum_sq / (float)NUM_GENES);
}

/* Insert generation champion into 16-slot Hall of Fame with duplicate refresh
   and age/diversity pruning instead of a small FIFO ring buffer. */
static void hof_insert(HofEntry *hof, int *hof_count, uint32_t *next_uid,
                       const GeneralGenome *cand, int gen, float fit,
                       const GeneralGenome baselines[BASELINE_OPPS]) {
    const float dup_thresh = 0.03f;
    int n = *hof_count;

    /* Refresh near-duplicate slot instead of bloating HoF with clones */
    for (int i = 0; i < n; ++i) {
        if (genome_norm_dist(cand, &hof[i].genome) < dup_thresh) {
            hof[i].born_gen = gen;
            if (fit >= hof[i].birth_fit) {
                hof[i].genome = *cand;
                hof[i].birth_fit = fit;
            }
            return;
        }
    }

    if (n < HOF_MAX) {
        hof[n].genome = *cand;
        hof[n].born_gen = gen;
        hof[n].uid = (*next_uid)++;
        hof[n].birth_fit = fit;
        *hof_count = n + 1;
        return;
    }

    /* Full HoF: prune the entry with lowest combined diversity + recency score */
    int evict_idx = 0;
    float worst_keep = 1e9f;
    float gen_denom = (float)(gen > 0 ? gen : 1);
    for (int i = 0; i < HOF_MAX; ++i) {
        /* Protect the immediately previous generation's entry from instant eviction */
        if (hof[i].born_gen >= gen - 1) continue;
        float nn = 1e9f;
        for (int j = 0; j < HOF_MAX; ++j) {
            if (j == i) continue;
            float d = genome_norm_dist(&hof[i].genome, &hof[j].genome);
            if (d < nn) nn = d;
        }
        for (int b = 0; b < BASELINE_OPPS; ++b) {
            float d = genome_norm_dist(&hof[i].genome, &baselines[b]);
            if (d < nn) nn = d;
        }
        float age_frac = (float)(gen - hof[i].born_gen) / gen_denom;
        if (age_frac < 0.0f) age_frac = 0.0f;
        if (age_frac > 1.0f) age_frac = 1.0f;
        float keep_score = nn + 0.15f * (1.0f - age_frac);
        if (keep_score < worst_keep) {
            worst_keep = keep_score;
            evict_idx = i;
        }
    }

    hof[evict_idx].genome = *cand;
    hof[evict_idx].born_gen = gen;
    hof[evict_idx].uid = (*next_uid)++;
    hof[evict_idx].birth_fit = fit;
}

/* Build active opponent list for generation `gen`:
   All 3 fixed baselines + up to `hof_opps_per_gen` (0 = all) diverse HoF entries. */
static int build_active_opponents(const GeneralGenome baselines[BASELINE_OPPS],
                                  const HofEntry *hof, int hof_count,
                                  int hof_opps_per_gen, uint32_t master_seed, int gen,
                                  GeneralGenome out_opps[MAX_OPPS],
                                  uint32_t out_uids[MAX_OPPS]) {
    int n = 0;
    for (int b = 0; b < BASELINE_OPPS; ++b) {
        out_opps[n] = baselines[b];
        out_uids[n] = (uint32_t)b;
        n++;
    }
    if (hof_count <= 0) return n;

    int want_hof = (hof_opps_per_gen <= 0 || hof_count <= hof_opps_per_gen)
                   ? hof_count : hof_opps_per_gen;
    if (want_hof == hof_count) {
        for (int i = 0; i < hof_count; ++i) {
            out_opps[n] = hof[i].genome;
            out_uids[n] = (uint32_t)BASELINE_OPPS + hof[i].uid;
            n++;
        }
        return n;
    }

    /* Always include the newest HoF champion, then deterministically sample remaining slots */
    int newest = 0;
    for (int i = 1; i < hof_count; ++i) {
        if (hof[i].born_gen > hof[newest].born_gen ||
            (hof[i].born_gen == hof[newest].born_gen && hof[i].uid > hof[newest].uid)) {
            newest = i;
        }
    }
    out_opps[n] = hof[newest].genome;
    out_uids[n] = (uint32_t)BASELINE_OPPS + hof[newest].uid;
    n++;

    int rem_idx[HOF_MAX];
    int rem_n = 0;
    for (int i = 0; i < hof_count; ++i) {
        if (i != newest) rem_idx[rem_n++] = i;
    }
    uint64_t srng = ((uint64_t)master_seed << 32) ^ ((uint64_t)(gen + 1) * 0x9E3779B97F4A7C15ull);
    for (int i = rem_n - 1; i > 0; --i) {
        int j = (int)(sm64_next(&srng) % (uint64_t)(i + 1));
        int tmp = rem_idx[i];
        rem_idx[i] = rem_idx[j];
        rem_idx[j] = tmp;
    }
    for (int k = 0; k < want_hof - 1 && k < rem_n; ++k) {
        int idx = rem_idx[k];
        out_opps[n] = hof[idx].genome;
        out_uids[n] = (uint32_t)BASELINE_OPPS + hof[idx].uid;
        n++;
    }
    return n;
}

static int tournament_select(const Individual *pop, int pop_n, int k, uint64_t *rng) {
    int best = (int)(sm64_next(rng) % (uint64_t)pop_n);
    for (int t = 1; t < k; ++t) {
        int cand = (int)(sm64_next(rng) % (uint64_t)pop_n);
        if (pop[cand].fitness > pop[best].fitness) best = cand;
    }
    return best;
}

static void run_stage2_validation(const GeneralGenome *champ,
                                  const GeneralGenome baselines[BASELINE_OPPS],
                                  uint32_t master_seed, int val_seeds, int validate_steps) {
    double t_val = wall_seconds();
    int per_sc = 2 * BASELINE_OPPS * val_seeds;
    int per_opp = GA_SC_COUNT * 2 * val_seeds;
    int val_jobs = GA_SC_COUNT * per_sc;

    printf("\n================================================================================\n");
    printf("STAGE 2: PRODUCTION-FIDELITY VALIDATION (Full 2000-Agent Scenarios, Full Substeps)\n");
    printf("Champion vs Tactician / Aggressive / Defensive (Blue & Red, %d seeds, %d battles, %d steps)\n",
           val_seeds, val_jobs, validate_steps);
    printf("================================================================================\n");

    EvalJob *vjobs = (EvalJob *)malloc(sizeof(EvalJob) * (size_t)val_jobs);
    EvalResult *vres = (EvalResult *)malloc(sizeof(EvalResult) * (size_t)val_jobs);
    if (!vjobs || !vres) {
        fprintf(stderr, "Out of memory allocating Stage 2 validation buffers\n");
        free(vjobs);
        free(vres);
        return;
    }

    int k = 0;
    for (int sc_id = 0; sc_id < GA_SC_COUNT; ++sc_id) {
        for (int side = 0; side < 2; ++side) {
            for (int op = 0; op < BASELINE_OPPS; ++op) {
                for (int sd = 0; sd < val_seeds; ++sd) {
                    vjobs[k].indiv_idx = 0;
                    vjobs[k].sc_id = sc_id;
                    vjobs[k].cand_fac = (side == 0) ? 1 : 2;
                    vjobs[k].opp_idx = op;
                    vjobs[k].seed = crn_seed(master_seed, 3u, 0u, (uint32_t)sc_id,
                                             (uint32_t)side, (uint32_t)op, (uint32_t)sd);
                    k++;
                }
            }
        }
    }

#ifdef _OPENMP
    #pragma omp parallel for schedule(dynamic)
#endif
    for (int j = 0; j < val_jobs; ++j) {
        const EvalJob *jb = &vjobs[j];
        const GeneralGenome *gb = (jb->cand_fac == 1) ? champ : &baselines[jb->opp_idx];
        const GeneralGenome *gr = (jb->cand_fac == 1) ? &baselines[jb->opp_idx] : champ;
        /* screen_substeps = 0, use_skip_metrics = 0: full 100% production fidelity */
        RolloutOutcome r = run_battle_rollout(1, jb->sc_id, jb->seed, gb, gr, validate_steps, 0, 0);
        EvalResult er;
        er.fit = compute_fitness_for_side(&r, jb->cand_fac, &er.win, &er.kcap, &er.surv);
        vres[j] = er;
    }

    int tot_w = 0, tot_k = 0;
    float tot_f = 0.0f, tot_s = 0.0f;
    int opp_w[BASELINE_OPPS] = {0}, opp_k[BASELINE_OPPS] = {0};
    float opp_f[BASELINE_OPPS] = {0.0f}, opp_s[BASELINE_OPPS] = {0.0f};

    for (int sc_id = 0; sc_id < GA_SC_COUNT; ++sc_id) {
        int sw = 0, sk = 0;
        float sf = 0.0f, ss = 0.0f;
        for (int m = 0; m < per_sc; ++m) {
            int idx = sc_id * per_sc + m;
            int op = vjobs[idx].opp_idx;
            sw += vres[idx].win;
            sk += vres[idx].kcap;
            sf += vres[idx].fit;
            ss += vres[idx].surv;
            opp_w[op] += vres[idx].win;
            opp_k[op] += vres[idx].kcap;
            opp_f[op] += vres[idx].fit;
            opp_s[op] += vres[idx].surv;
        }
        tot_w += sw; tot_k += sk; tot_f += sf; tot_s += ss;
        float lo_ci = 0.0f, hi_ci = 0.0f;
        wilson_ci95(sw, per_sc, &lo_ci, &hi_ci);
        printf("  %-18s | Wins: %3d/%-3d (%5.1f%% [%4.1f..%5.1f%%]) | KCap: %3d/%-3d | Fit: %+6.3f | Surv: %5.1f%%\n",
               REAL_SCENARIO_NAMES[sc_id], sw, per_sc, 100.0f * (float)sw / (float)per_sc,
               lo_ci, hi_ci, sk, per_sc, sf / (float)per_sc, 100.0f * ss / (float)per_sc);
    }

    printf("  ----------------------------------------------------------------------------------------------\n");
    for (int op = 0; op < BASELINE_OPPS; ++op) {
        float lo_ci = 0.0f, hi_ci = 0.0f;
        wilson_ci95(opp_w[op], per_opp, &lo_ci, &hi_ci);
        char lbl[32];
        snprintf(lbl, sizeof(lbl), "vs %s", BASELINE_NAMES[op]);
        printf("  %-18s | Wins: %3d/%-3d (%5.1f%% [%4.1f..%5.1f%%]) | KCap: %3d/%-3d | Fit: %+6.3f | Surv: %5.1f%%\n",
               lbl, opp_w[op], per_opp, 100.0f * (float)opp_w[op] / (float)per_opp,
               lo_ci, hi_ci, opp_k[op], per_opp, opp_f[op] / (float)per_opp,
               100.0f * opp_s[op] / (float)per_opp);
    }

    float o_lo = 0.0f, o_hi = 0.0f;
    wilson_ci95(tot_w, val_jobs, &o_lo, &o_hi);
    printf("  ----------------------------------------------------------------------------------------------\n");
    printf("  %-18s | Wins: %3d/%-3d (%5.1f%% [%4.1f..%5.1f%%]) | KCap: %3d/%-3d | Fit: %+6.3f | Surv: %5.1f%% (%.1fs)\n",
           "OVERALL", tot_w, val_jobs, 100.0f * (float)tot_w / (float)val_jobs,
           o_lo, o_hi, tot_k, val_jobs, tot_f / (float)val_jobs,
           100.0f * tot_s / (float)val_jobs, wall_seconds() - t_val);

    free(vjobs);
    free(vres);
}

static void print_usage(const char *prog) {
    fprintf(stderr,
            "Usage: %s [options]\n"
            "  --pop <N>              Population size (default 24, max %d)\n"
            "  --gens <G>             Number of generations (default 12)\n"
            "  --elite <E>            Elites preserved unchanged each gen (default 3)\n"
            "  --seeds <S>            Seeds per (scenario, side, opponent) during training (default 1)\n"
            "  --hof-opps <K>         HoF opponents sampled per gen alongside all 3 baselines (default 3, 0=all)\n"
            "  --finalists <K>        Top-K final-gen candidates merged with HoF for champion selection (default 4)\n"
            "  --champ-seeds <S>      Seeds per (scenario, side, baseline) in champion selection (default 3)\n"
            "  --max-time <sec>       Max battle time per rollout in seconds (default 96)\n"
            "  --suite compact|full   compact (~280-agent archetypes) or full (2000-agent maps) [default compact]\n"
            "  --substeps <K>         Physics substeps during screening (default 2 compact, 2 full)\n"
            "  --seed <U>             Master GA RNG seed (default 42)\n"
            "  --csv <path>           Write per-generation metrics CSV\n"
            "  --out <path>           Write best evolved GeneralGenome C initializer to file\n"
            "  --validate-seeds <S>   Seeds per (scenario, side, baseline) in Stage 2 validation (default 5)\n"
            "  --validate-steps <N>   Steps per battle for production-fidelity validation (default 2400)\n"
            "  --validate-only <arg>  Skip training; run Stage 2 on preset name (champion/tactician/...) or genome file\n"
            "  --no-validate          Skip post-training full-scale validation\n",
            prog, MAX_POP);
}

int main(int argc, char **argv) {
    int pop_n = 24;
    int gens = 12;
    int elite_n = 3;
    int seeds_per_sc = 1;
    int hof_opps_per_gen = 3;
    int finalists_k = 4;
    int champ_seeds = 3;
    float max_time_s = 96.0f;
    int use_full = 0;
    int screen_substeps = 2;
    uint32_t master_seed = 42u;
    const char *csv_path = NULL;
    const char *out_path = NULL;
    int do_validate = 1;
    int val_seeds = 5;
    int validate_steps = 2400;
    const char *validate_only = NULL;

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--pop") == 0 && i + 1 < argc) {
            pop_n = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--gens") == 0 && i + 1 < argc) {
            gens = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--elite") == 0 && i + 1 < argc) {
            elite_n = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--seeds") == 0 && i + 1 < argc) {
            seeds_per_sc = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--hof-opps") == 0 && i + 1 < argc) {
            hof_opps_per_gen = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--finalists") == 0 && i + 1 < argc) {
            finalists_k = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--champ-seeds") == 0 && i + 1 < argc) {
            champ_seeds = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--max-time") == 0 && i + 1 < argc) {
            max_time_s = (float)atof(argv[++i]);
        } else if (strcmp(argv[i], "--suite") == 0 && i + 1 < argc) {
            const char *m = argv[++i];
            if (strcmp(m, "full") == 0) use_full = 1;
            else if (strcmp(m, "compact") == 0) use_full = 0;
            else { print_usage(argv[0]); return 1; }
        } else if (strcmp(argv[i], "--substeps") == 0 && i + 1 < argc) {
            screen_substeps = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--seed") == 0 && i + 1 < argc) {
            master_seed = (uint32_t)strtoul(argv[++i], NULL, 10);
        } else if (strcmp(argv[i], "--csv") == 0 && i + 1 < argc) {
            csv_path = argv[++i];
        } else if (strcmp(argv[i], "--out") == 0 && i + 1 < argc) {
            out_path = argv[++i];
        } else if (strcmp(argv[i], "--validate-seeds") == 0 && i + 1 < argc) {
            val_seeds = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--validate-steps") == 0 && i + 1 < argc) {
            validate_steps = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--validate-only") == 0 && i + 1 < argc) {
            validate_only = argv[++i];
        } else if (strcmp(argv[i], "--no-validate") == 0) {
            do_validate = 0;
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            print_usage(argv[0]);
            return 0;
        } else {
            fprintf(stderr, "Unknown option: %s\n", argv[i]);
            print_usage(argv[0]);
            return 1;
        }
    }

    if (pop_n < 6) pop_n = 6;
    if (pop_n > MAX_POP) pop_n = MAX_POP;
    if (gens < 1) gens = 1;
    if (elite_n < 1) elite_n = 1;
    if (elite_n >= pop_n) elite_n = pop_n - 1;
    if (seeds_per_sc < 1) seeds_per_sc = 1;
    if (hof_opps_per_gen < 0) hof_opps_per_gen = 0;
    if (hof_opps_per_gen > HOF_MAX) hof_opps_per_gen = HOF_MAX;
    if (finalists_k < 1) finalists_k = 1;
    if (finalists_k > pop_n) finalists_k = pop_n;
    if (champ_seeds < 1) champ_seeds = 1;
    if (val_seeds < 1) val_seeds = 1;
    if (max_time_s < 16.0f) max_time_s = 16.0f;
    int max_steps = (int)(max_time_s / PHYSICS_DT);

#ifdef _OPENMP
    /* Battle-level parallelism only: keep inner world_step single-threaded per worker */
    omp_set_max_active_levels(1);
    int n_threads = omp_get_max_threads();
#else
    int n_threads = 1;
#endif

    /* Fixed baseline opponent pool (3 hand-tuned presets) */
    GeneralGenome baselines[BASELINE_OPPS];
    baselines[0] = ai_general_preset(GEN_TACTICIAN);
    baselines[1] = ai_general_preset(GEN_AGGRESSIVE);
    baselines[2] = ai_general_preset(GEN_DEFENSIVE);

    if (validate_only) {
        GeneralGenome eval_g;
        GeneralStyle st = GEN_CHAMPION;
        if (ai_general_parse_style(validate_only, &st)) {
            eval_g = ai_general_preset(st);
            printf("Running standalone Stage 2 validation for preset '%s' (Threads: %d)\n",
                   ai_general_style_name(st), n_threads);
        } else if (ai_general_load_genome(validate_only, &eval_g)) {
            printf("Running standalone Stage 2 validation for genome file '%s' (Threads: %d)\n",
                   validate_only, n_threads);
        } else {
            fprintf(stderr, "Failed to parse preset or load genome file: %s\n", validate_only);
            return 1;
        }
        run_stage2_validation(&eval_g, baselines, master_seed, val_seeds, validate_steps);
        (void)COMPACT_SCENARIO_NAMES;
        return 0;
    }

    FILE *csv_fp = NULL;
    if (csv_path) {
        csv_fp = fopen(csv_path, "w");
        if (!csv_fp) {
            fprintf(stderr, "Failed to open CSV file: %s\n", csv_path);
            return 1;
        }
        fprintf(csv_fp, "gen,min_fit,mean_fit,max_fit,best_win_pct,best_kcap_pct,best_surv_pct,wall_s\n");
    }

    printf("================================================================================\n");
    printf("SWARM CROWD SIM — EVOLUTIONARY GENERAL GA TRAINER (Phase 1 Upgraded)\n");
    printf("Suite: %s | Pop: %d | Gens: %d | Elite: %d | Seeds: %d | HoF: max %d (sample %s) | Threads: %d\n",
           use_full ? "FULL (2000-agent)" : "COMPACT (~280-agent)",
           pop_n, gens, elite_n, seeds_per_sc, HOF_MAX,
           hof_opps_per_gen == 0 ? "all" : "stratified", n_threads);
    printf("Genes: %d bounded GeneralGenome knobs | Eval: Stratified Round-Robin + CRN | MaxTime: %.0fs | Substeps: %d\n",
           NUM_GENES, max_time_s, screen_substeps);
    printf("================================================================================\n\n");

    uint64_t ga_rng = ((uint64_t)master_seed << 32) ^ 0xA5A5F00D12345678ull;

    HofEntry hof[HOF_MAX];
    memset(hof, 0, sizeof(hof));
    int hof_count = 0;
    uint32_t hof_next_uid = 1u;

    /* Initialize population: 3 exact presets + perturbed variants + uniform exploration */
    Individual pop[MAX_POP];
    Individual next_pop[MAX_POP];
    memset(pop, 0, sizeof(pop));
    pop[0].genome = baselines[0];
    pop[1].genome = baselines[1];
    pop[2].genome = baselines[2];
    for (int i = 3; i < pop_n; ++i) {
        if (i < (pop_n * 3) / 4) {
            pop[i].genome = baselines[i % BASELINE_OPPS];
            genome_mutate(&pop[i].genome, &ga_rng, 0.45f, 1.0f);
        } else {
            pop[i].genome = genome_random(&ga_rng);
        }
    }

    double t_start_all = wall_seconds();

    int max_active_opps = BASELINE_OPPS + ((hof_opps_per_gen == 0) ? HOF_MAX : hof_opps_per_gen);
    int max_matches_per_indiv = GA_SC_COUNT * 2 * max_active_opps * seeds_per_sc;
    int max_jobs = pop_n * max_matches_per_indiv;
    EvalJob *jobs = (EvalJob *)malloc(sizeof(EvalJob) * (size_t)max_jobs);
    EvalResult *results = (EvalResult *)malloc(sizeof(EvalResult) * (size_t)max_jobs);
    if (!jobs || !results) {
        fprintf(stderr, "Out of memory allocating evaluation buffers\n");
        free(jobs);
        free(results);
        if (csv_fp) fclose(csv_fp);
        return 1;
    }

    for (int gen = 0; gen < gens; ++gen) {
        double t_gen = wall_seconds();

        GeneralGenome active_opps[MAX_OPPS];
        uint32_t active_uids[MAX_OPPS];
        int active_n = build_active_opponents(baselines, hof, hof_count, hof_opps_per_gen,
                                              master_seed, gen, active_opps, active_uids);
        int matches_per_indiv = GA_SC_COUNT * 2 * active_n * seeds_per_sc;

        /* Stratified round-robin with Common Random Numbers: every candidate faces
           the exact same (scenario, side, active_opponent, seed) battle matrix. */
        int n_jobs = 0;
        for (int p = 0; p < pop_n; ++p) {
            for (int sc_id = 0; sc_id < GA_SC_COUNT; ++sc_id) {
                for (int side = 0; side < 2; ++side) {
                    for (int oi = 0; oi < active_n; ++oi) {
                        for (int sd = 0; sd < seeds_per_sc; ++sd) {
                            EvalJob *jb = &jobs[n_jobs++];
                            jb->indiv_idx = p;
                            jb->sc_id = sc_id;
                            jb->cand_fac = (side == 0) ? 1 : 2;
                            jb->opp_idx = oi;
                            jb->seed = crn_seed(master_seed, 1u, (uint32_t)gen,
                                                (uint32_t)sc_id, (uint32_t)side,
                                                active_uids[oi], (uint32_t)sd);
                        }
                    }
                }
            }
        }

        /* Parallelize across independent battles for near-linear core scaling & bit-exact determinism */
#ifdef _OPENMP
        #pragma omp parallel for schedule(dynamic)
#endif
        for (int j = 0; j < n_jobs; ++j) {
            const EvalJob *jb = &jobs[j];
            const GeneralGenome *cg = &pop[jb->indiv_idx].genome;
            const GeneralGenome *og = &active_opps[jb->opp_idx];
            const GeneralGenome *gb = (jb->cand_fac == 1) ? cg : og;
            const GeneralGenome *gr = (jb->cand_fac == 1) ? og : cg;
            RolloutOutcome r = run_battle_rollout(use_full, jb->sc_id, jb->seed,
                                                  gb, gr, max_steps, screen_substeps, 1);
            EvalResult er;
            er.fit = compute_fitness_for_side(&r, jb->cand_fac, &er.win, &er.kcap, &er.surv);
            results[j] = er;
        }

        /* Aggregate fitness per individual in deterministic order */
        for (int p = 0; p < pop_n; ++p) {
            float sum_f = 0.0f, sum_s = 0.0f;
            int sum_w = 0, sum_k = 0;
            int base = p * matches_per_indiv;
            for (int m = 0; m < matches_per_indiv; ++m) {
                sum_f += results[base + m].fit;
                sum_w += results[base + m].win;
                sum_k += results[base + m].kcap;
                sum_s += results[base + m].surv;
            }
            float inv = 1.0f / (float)matches_per_indiv;
            pop[p].fitness   = sum_f * inv;
            pop[p].win_rate  = 100.0f * (float)sum_w * inv;
            pop[p].kcap_rate = 100.0f * (float)sum_k * inv;
            pop[p].avg_surv  = 100.0f * sum_s * inv;
        }

        qsort(pop, (size_t)pop_n, sizeof(Individual), cmp_indiv_desc);

        float min_f = pop[pop_n - 1].fitness;
        float max_f = pop[0].fitness;
        float mean_f = 0.0f;
        for (int p = 0; p < pop_n; ++p) mean_f += pop[p].fitness;
        mean_f /= (float)pop_n;

        /* Update age/diversity-pruned Hall of Fame */
        hof_insert(hof, &hof_count, &hof_next_uid, &pop[0].genome, gen, pop[0].fitness, baselines);

        double gen_s = wall_seconds() - t_gen;
        printf("Gen %2d/%2d | Opps=%2d (%2d/cand) | Fit min=%+6.3f mean=%+6.3f max=%+6.3f | Best W=%5.1f%% KCap=%4.1f%% Surv=%4.1f%% | HoF=%2d/%d | %.2fs\n",
               gen + 1, gens, active_n, matches_per_indiv, min_f, mean_f, max_f,
               pop[0].win_rate, pop[0].kcap_rate, pop[0].avg_surv,
               hof_count, HOF_MAX, gen_s);
        fflush(stdout);

        if (csv_fp) {
            fprintf(csv_fp, "%d,%.4f,%.4f,%.4f,%.2f,%.2f,%.2f,%.3f\n",
                    gen + 1, min_f, mean_f, max_f,
                    pop[0].win_rate, pop[0].kcap_rate, pop[0].avg_surv, gen_s);
            fflush(csv_fp);
        }

        if (gen + 1 == gens) break;

        /* Breed next generation: Elitism + Tournament Selection + Crossover + Decaying Gaussian Mutation */
        float prog = (gens > 1) ? ((float)gen / (float)(gens - 1)) : 1.0f;
        float sigma_scale = 1.0f - 0.70f * prog; /* 1.0 -> 0.30 */
        float mut_rate = 0.28f - 0.10f * prog;   /* 0.28 -> 0.18 */

        for (int e = 0; e < elite_n; ++e) {
            next_pop[e] = pop[e];
        }
        for (int p = elite_n; p < pop_n; ++p) {
            int pa = tournament_select(pop, pop_n, 3, &ga_rng);
            int pb = tournament_select(pop, pop_n, 3, &ga_rng);
            GeneralGenome child = genome_crossover(&pop[pa].genome, &pop[pb].genome, &ga_rng);
            genome_mutate(&child, &ga_rng, mut_rate, sigma_scale);
            memset(&next_pop[p], 0, sizeof(Individual));
            next_pop[p].genome = child;
        }
        memcpy(pop, next_pop, sizeof(Individual) * (size_t)pop_n);
    }

    /* Dedicated multi-seed Champion Selection Benchmark across top-K final-gen + HoF */
    Finalist finalists[MAX_POP + HOF_MAX];
    int n_finalists = 0;
    for (int i = 0; i < finalists_k && i < pop_n; ++i) {
        int dup = 0;
        for (int f = 0; f < n_finalists; ++f) {
            if (genome_norm_dist(&pop[i].genome, &finalists[f].genome) < 0.02f) { dup = 1; break; }
        }
        if (dup) continue;
        memset(&finalists[n_finalists], 0, sizeof(Finalist));
        finalists[n_finalists].genome = pop[i].genome;
        snprintf(finalists[n_finalists].label, sizeof(finalists[n_finalists].label), "FinalGen#%d", i + 1);
        n_finalists++;
    }
    for (int i = 0; i < hof_count; ++i) {
        int dup = 0;
        for (int f = 0; f < n_finalists; ++f) {
            if (genome_norm_dist(&hof[i].genome, &finalists[f].genome) < 0.02f) { dup = 1; break; }
        }
        if (dup) continue;
        memset(&finalists[n_finalists], 0, sizeof(Finalist));
        finalists[n_finalists].genome = hof[i].genome;
        snprintf(finalists[n_finalists].label, sizeof(finalists[n_finalists].label), "HoF(g%d)", hof[i].born_gen + 1);
        n_finalists++;
    }

    double t_sel = wall_seconds();
    int sel_matches_per_cand = GA_SC_COUNT * 2 * BASELINE_OPPS * champ_seeds;
    int sel_jobs_n = n_finalists * sel_matches_per_cand;
    EvalJob *sel_jobs = (EvalJob *)malloc(sizeof(EvalJob) * (size_t)sel_jobs_n);
    EvalResult *sel_res = (EvalResult *)malloc(sizeof(EvalResult) * (size_t)sel_jobs_n);

    if (sel_jobs && sel_res && n_finalists > 0) {
        int sj = 0;
        for (int f = 0; f < n_finalists; ++f) {
            for (int sc_id = 0; sc_id < GA_SC_COUNT; ++sc_id) {
                for (int side = 0; side < 2; ++side) {
                    for (int op = 0; op < BASELINE_OPPS; ++op) {
                        for (int sd = 0; sd < champ_seeds; ++sd) {
                            EvalJob *jb = &sel_jobs[sj++];
                            jb->indiv_idx = f;
                            jb->sc_id = sc_id;
                            jb->cand_fac = (side == 0) ? 1 : 2;
                            jb->opp_idx = op;
                            jb->seed = crn_seed(master_seed, 2u, 0u, (uint32_t)sc_id,
                                                (uint32_t)side, (uint32_t)op, (uint32_t)sd);
                        }
                    }
                }
            }
        }
#ifdef _OPENMP
        #pragma omp parallel for schedule(dynamic)
#endif
        for (int j = 0; j < sel_jobs_n; ++j) {
            const EvalJob *jb = &sel_jobs[j];
            const GeneralGenome *cg = &finalists[jb->indiv_idx].genome;
            const GeneralGenome *og = &baselines[jb->opp_idx];
            const GeneralGenome *gb = (jb->cand_fac == 1) ? cg : og;
            const GeneralGenome *gr = (jb->cand_fac == 1) ? og : cg;
            RolloutOutcome r = run_battle_rollout(use_full, jb->sc_id, jb->seed,
                                                  gb, gr, max_steps, screen_substeps, 1);
            EvalResult er;
            er.fit = compute_fitness_for_side(&r, jb->cand_fac, &er.win, &er.kcap, &er.surv);
            sel_res[j] = er;
        }

        for (int f = 0; f < n_finalists; ++f) {
            float sum_f = 0.0f, sum_s = 0.0f;
            int sum_w = 0, sum_k = 0;
            int base = f * sel_matches_per_cand;
            for (int m = 0; m < sel_matches_per_cand; ++m) {
                sum_f += sel_res[base + m].fit;
                sum_w += sel_res[base + m].win;
                sum_k += sel_res[base + m].kcap;
                sum_s += sel_res[base + m].surv;
            }
            float inv = 1.0f / (float)sel_matches_per_cand;
            finalists[f].fitness   = sum_f * inv;
            finalists[f].win_rate  = 100.0f * (float)sum_w * inv;
            finalists[f].kcap_rate = 100.0f * (float)sum_k * inv;
            finalists[f].avg_surv  = 100.0f * sum_s * inv;
        }
        qsort(finalists, (size_t)n_finalists, sizeof(Finalist), cmp_finalist_desc);

        printf("\n--- CHAMPION SELECTION BENCHMARK (%d finalists x %d battles, %.2fs) ---\n",
               n_finalists, sel_matches_per_cand, wall_seconds() - t_sel);
        int show_n = n_finalists < 8 ? n_finalists : 8;
        for (int f = 0; f < show_n; ++f) {
            printf("  #%d %-12s | Fit=%+6.3f | Win=%5.1f%% | KCap=%4.1f%% | Surv=%4.1f%%\n",
                   f + 1, finalists[f].label, finalists[f].fitness,
                   finalists[f].win_rate, finalists[f].kcap_rate, finalists[f].avg_surv);
        }
    }
    free(sel_jobs);
    free(sel_res);

    const GeneralGenome *champ = (n_finalists > 0) ? &finalists[0].genome : &pop[0].genome;
    double total_train_s = wall_seconds() - t_start_all;

    printf("\n--- TRAINING COMPLETE (%.2fs wall time) ---\n", total_train_s);
    if (n_finalists > 0) {
        printf("Selected Champion [%s]: Fit=%+.3f | Win=%.1f%% | KCap=%.1f%% | Surv=%.1f%%\n\n",
               finalists[0].label, finalists[0].fitness, finalists[0].win_rate,
               finalists[0].kcap_rate, finalists[0].avg_surv);
    }

    printf("/* Evolved Champion GeneralGenome (copy-pasteable C initializer) */\n");
    genome_print_c_initializer(stdout, "GEN_EVOLVED_CHAMPION", champ);

    if (out_path) {
        FILE *ofp = fopen(out_path, "w");
        if (ofp) {
            fprintf(ofp, "/* Generated by tools/train_general (seed=%u, pop=%d, gens=%d, suite=%s) */\n",
                    master_seed, pop_n, gens, use_full ? "full" : "compact");
            genome_print_c_initializer(ofp, "GEN_EVOLVED_CHAMPION", champ);
            fclose(ofp);
            printf("\nSaved champion initializer to %s\n", out_path);
        } else {
            fprintf(stderr, "Warning: could not write champion file %s\n", out_path);
        }
    }

    /* Stage 2: Production-Fidelity Re-Validation on real 2000-agent scenarios (full substeps, 100 Hz) */
    if (do_validate) {
        run_stage2_validation(champ, baselines, master_seed, val_seeds, validate_steps);
    }

    (void)COMPACT_SCENARIO_NAMES;
    free(jobs);
    free(results);
    if (csv_fp) fclose(csv_fp);
    return 0;
}
