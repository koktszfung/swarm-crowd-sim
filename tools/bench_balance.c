/* Headless Deterministic Round-Robin Balance & Pacing Benchmark */
#define _POSIX_C_SOURCE 200809L
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _OPENMP
#include <omp.h>
#endif

#include "common.h"
#include "mob.h"
#include "ai_general.h"

#define PI_F 3.14159265f
#define WEGO_TURN_S 4.0f
#define WEGO_TURN_STEPS 400
#define MAX_SEEDS 64

typedef struct {
    int winner;          /* 1 = Blue, 2 = Red, 0 = Timeout */
    float duration_s;    /* simulated seconds until end or timeout */
    int rem_blue;        /* remaining active Blue soldiers */
    int rem_red;         /* remaining active Red soldiers */
    int dead_blue;
    int dead_red;
    float unengaged_s;   /* seconds with zero combat activity (no swings/shots) */
    float avg_idle_s;    /* average seconds per active unit spent idle/unengaged */
    float blue_ground_m; /* net ground gained (+x) by Blue main corps in meters */
    uint32_t blue_rots;
    uint32_t red_rots;
} BattleResult;

static int cmp_float(const void *a, const void *b) {
    float fa = *(const float *)a;
    float fb = *(const float *)b;
    return (fa > fb) - (fa < fb);
}

static float median_of(float *vals, int n) {
    if (n <= 0) return 0.0f;
    qsort(vals, (size_t)n, sizeof(float), cmp_float);
    if (n & 1) return vals[n / 2];
    return 0.5f * (vals[n / 2 - 1] + vals[n / 2]);
}

static float clampf_b(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static Vec2 clamp_arena(float x, float y) {
    return vec2(clampf_b(x, 42.0f, (float)WIN_WIDTH - 42.0f),
                clampf_b(y, 42.0f, (float)WIN_HEIGHT - 42.0f));
}

static MobParams bench_params(float v0, float tau, float r, float S, uint32_t col) {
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

static int mob_centroid_alive(World *w, MobId id, float *cx, float *cy) {
    Swarm *s = world_swarm(w);
    float sx = 0.0f, sy = 0.0f;
    int n = 0;
    for (size_t a = 0; a < s->count; ++a) {
        if (s->state[a] == AGENT_ACTIVE && world_agent_mob(w, a) == id) {
            sx += s->x[a];
            sy += s->y[a];
            n++;
        }
    }
    if (n > 0) {
        *cx = sx / (float)n;
        *cy = sy / (float)n;
    }
    return n;
}

static int first_agent_of(World *w, MobId id) {
    Swarm *s = world_swarm(w);
    for (size_t a = 0; a < s->count; ++a) {
        if (world_agent_mob(w, a) == id) return (int)a;
    }
    return -1;
}

static World *create_arena_world(uint32_t seed, float S) {
    World *w = world_create(400, 32);
    if (!w) return NULL;
    world_seed(w, seed);
    world_set_gravity(w, 0.0f);
    world_set_evac_physics(w, 1, 2, S);
    world_set_contact(w, 1.1e5f, 4800.0f, 0.65f, 2.2e5f);
    world_set_wall_social(w, 300.0f, 0.07f);
    world_set_ttc(w, 1, 1.4f, 2.5f, 2.2f);
    world_set_fov(w, 100.0f, 0);
    world_set_panic_contagion(w, 1);
    world_enable_combat(w, 1);
    world_set_skip_metrics(w, 1);
    return w;
}

static void sample_engagement(World *w, float S, float sample_dt,
                              float *unengaged_s, float *idle_acc_s, int *samples) {
    Swarm *s = world_swarm(w);
    int any_combat = 0;
    int active_n = 0;
    int idle_n = 0;
    float near_r2 = (3.5f * S) * (3.5f * S);
    float spd_min2 = (0.25f * S) * (0.25f * S);

    for (size_t a = 0; a < s->count; ++a) {
        if (s->state[a] != AGENT_ACTIVE) continue;
        active_n++;
        if (s->attack_cd[a] > 0.0f) {
            any_combat = 1;
            continue;
        }
        float v2 = s->vx[a] * s->vx[a] + s->vy[a] * s->vy[a];
        if (v2 >= spd_min2) continue;
        int near_en = 0;
        for (size_t b = 0; b < s->count; ++b) {
            if (s->state[b] != AGENT_ACTIVE || s->faction[b] == s->faction[a]) continue;
            float dx = s->x[b] - s->x[a];
            float dy = s->y[b] - s->y[a];
            if (dx * dx + dy * dy <= near_r2) {
                near_en = 1;
                break;
            }
        }
        if (!near_en) idle_n++;
    }
    if (!any_combat) *unengaged_s += sample_dt;
    if (active_n > 0) *idle_acc_s += sample_dt * ((float)idle_n / (float)active_n);
    (*samples)++;
}

/* ============================================================================
 * 1. Core Doctrine & Formation Round-Robin Arena (100 vs 100 symmetric armies)
 *    Each side: 72 Infantry (with 1 Leader) + 28 Archers
 * ============================================================================ */
static void issue_doctrine_turn_orders(World *w, float S,
                                       MobId my_inf, MobId my_arch,
                                       MobId en_inf, MobId en_arch,
                                       int my_drill, int my_shape,
                                       int ranks, uint8_t fac) {
    float ix = 0, iy = 0, ax = 0, ay = 0;
    float eix = 0, eiy = 0, eax = 0, eay = 0;
    int ni = mob_centroid_alive(w, my_inf, &ix, &iy);
    int na = mob_centroid_alive(w, my_arch, &ax, &ay);
    int nei = mob_centroid_alive(w, en_inf, &eix, &eiy);
    int nea = mob_centroid_alive(w, en_arch, &eax, &eay);
    if (nei == 0 && nea == 0) return;

    float tx = nei > 0 ? eix : eax;
    float ty = nei > 0 ? eiy : eay;
    float dir_home = (fac == 1) ? -1.0f : 1.0f;

    if (ni > 0) {
        float dx = tx - ix;
        float dy = ty - iy;
        float d = hypotf(dx, dy);
        float ux = d > 1e-3f ? dx / d : -dir_home;
        float uy = d > 1e-3f ? dy / d : 0.0f;
        float d_m = d / S;
        float face = atan2f(uy, ux);
        Vec2 anc;

        if (my_drill == DRILL_SKIRMISH) {
            /* Skirmish doctrine screens at ~9m standoff, falling back if pressed */
            float want_m = 9.0f;
            float shift_m = clampf_b(d_m - want_m, -6.5f, 5.5f);
            anc = clamp_arena(ix + ux * shift_m * S, iy + uy * shift_m * S);
        } else if (my_drill == DRILL_PUSH) {
            /* Push aggressively drives through enemy front */
            float adv_m = fminf(9.0f, d_m + 2.0f);
            anc = clamp_arena(ix + ux * adv_m * S, iy + uy * adv_m * S);
        } else if (my_drill == DRILL_BRACE) {
            /* Brace closes into contact, then holds firm against impact */
            float adv_m = (d_m > 2.2f) ? fminf(4.5f, d_m - 1.2f) : 0.4f;
            anc = clamp_arena(ix + ux * adv_m * S, iy + uy * adv_m * S);
        } else if (my_drill == DRILL_ELASTIC_HOLD) {
            /* Elastic Hold closes into melee so center can bow back while flanks envelop */
            float adv_m = fminf(6.5f, fmaxf(0.5f, d_m - 0.8f));
            anc = clamp_arena(ix + ux * adv_m * S, iy + uy * adv_m * S);
        } else {
            /* ROTATE_RANKS / NONE / pure formations: steady advance into melee contact */
            float adv_m = fminf(6.5f, fmaxf(0.5f, d_m - 0.5f));
            anc = clamp_arena(ix + ux * adv_m * S, iy + uy * adv_m * S);
        }
        float sp_m = (my_shape == FORM_WEDGE) ? 0.90f : 0.78f;
        mob_set_formation_auto(w, my_inf, anc, face, my_shape, 0.0f, ranks, sp_m);
        if (my_drill == DRILL_ELASTIC_HOLD) mob_set_formation_flex(w, my_inf, 5.0f);
        mob_set_doctrine(w, my_inf, my_drill);
    }

    if (na > 0) {
        /* Archers maintain firing range (~16-21m) behind friendly screen or kite if rushed.
           When dry of arrows, fall back behind friendly infantry or engage as light melee if alone. */
        float atx = nei > 0 ? eix : eax;
        float aty = nei > 0 ? eiy : eay;
        if (nea > 0 && nei > 0) {
            float di = hypotf(eix - ax, eiy - ay);
            float da = hypotf(eax - ax, eay - ay);
            if (da < di) { atx = eax; aty = eay; }
        }
        float dx = atx - ax;
        float dy = aty - ay;
        float d = hypotf(dx, dy);
        float ux = d > 1e-3f ? dx / d : -dir_home;
        float uy = d > 1e-3f ? dy / d : 0.0f;
        float d_m = d / S;
        float face = atan2f(uy, ux);
        if (mob_ammo_remaining(w, my_arch) <= 0) {
            if (ni > 0) {
                Vec2 aanc = clamp_arena(ix + dir_home * 8.0f * S, iy);
                mob_set_formation_auto(w, my_arch, aanc, face, FORM_SKIRMISH, 0.0f, 2, 0.80f);
                mob_set_doctrine(w, my_arch, DRILL_SKIRMISH);
            } else {
                Vec2 aanc = clamp_arena(atx, aty);
                mob_set_formation_auto(w, my_arch, aanc, face, FORM_LINE, 0.0f, 3, 0.80f);
                mob_set_doctrine(w, my_arch, DRILL_NONE);
            }
        } else {
            Vec2 aanc;
            if (d_m < 11.0f) {
                aanc = clamp_arena(ax - ux * 6.5f * S, ay - uy * 6.5f * S);
            } else if (d_m > 22.0f) {
                float step = fminf(6.0f, d_m - 19.0f);
                aanc = clamp_arena(ax + ux * step * S, ay + uy * step * S);
            } else {
                aanc = clamp_arena(ax, ay);
            }
            mob_set_formation_auto(w, my_arch, aanc, face, FORM_SKIRMISH, 0.0f, 2, 0.80f);
            mob_set_doctrine(w, my_arch, DRILL_SKIRMISH);
        }
    }
}

static BattleResult run_duel(int b_drill, int b_shape, int r_drill, int r_shape,
                             uint32_t seed, float max_time_s) {
    BattleResult res;
    memset(&res, 0, sizeof(res));
    float S = 14.0f; /* 800x600 = 57.1m x 42.9m */
    World *w = create_arena_world(seed, S);
    if (!w) return res;

    MobParams b_inf_p = bench_params(1.35f * S, 0.55f, 0.22f * S, S, 0x2B59C3u);
    MobParams r_inf_p = bench_params(1.35f * S, 0.55f, 0.22f * S, S, 0xD1495Bu);
    MobParams b_arc_p = bench_params(1.55f * S, 0.55f, 0.22f * S, S, 0x38BDF8u);
    MobParams r_arc_p = bench_params(1.55f * S, 0.55f, 0.22f * S, S, 0xF59E0Bu);

    MobId b_inf  = mob_create(w, b_inf_p);
    MobId b_arch = mob_create(w, b_arc_p);
    MobId r_inf  = mob_create(w, r_inf_p);
    MobId r_arch = mob_create(w, r_arc_p);

    const int N_INF = 44;
    const int N_ARC = 16;
    const int N_TOT = N_INF + N_ARC;

    mob_spawn_rect(w, b_inf,  (size_t)N_INF, region_rect(265.0f, 225.0f, 60.0f, 150.0f), seed * 17u + 1u);
    mob_spawn_rect(w, b_arch, (size_t)N_ARC, region_rect(195.0f, 245.0f, 40.0f, 110.0f), seed * 17u + 2u);
    mob_spawn_rect(w, r_inf,  (size_t)N_INF, region_rect(475.0f, 225.0f, 60.0f, 150.0f), seed * 17u + 3u);
    mob_spawn_rect(w, r_arch, (size_t)N_ARC, region_rect(565.0f, 245.0f, 40.0f, 110.0f), seed * 17u + 4u);

    mob_assign_masses(w, b_inf, 85.0f, 95.0f);
    mob_assign_masses(w, r_inf, 85.0f, 95.0f);
    mob_assign_masses(w, b_arch, 70.0f, 80.0f);
    mob_assign_masses(w, r_arch, 70.0f, 80.0f);

    mob_set_faction(w, b_inf, 1);  mob_set_unit_type(w, b_inf, UNIT_INFANTRY);
    mob_set_faction(w, b_arch, 1); mob_set_unit_type(w, b_arch, UNIT_ARCHER);
    mob_set_faction(w, r_inf, 2);  mob_set_unit_type(w, r_inf, UNIT_INFANTRY);
    mob_set_faction(w, r_arch, 2); mob_set_unit_type(w, r_arch, UNIT_ARCHER);

    /* One unit officer per side */
    int b_ldr = first_agent_of(w, b_inf);
    int r_ldr = first_agent_of(w, r_inf);
    if (b_ldr >= 0) world_set_agent_role(w, (size_t)b_ldr, ROLE_LEADER, 280.0f, 100.0f, 0.25f * S);
    if (r_ldr >= 0) world_set_agent_role(w, (size_t)r_ldr, ROLE_LEADER, 280.0f, 100.0f, 0.25f * S);

    mob_set_retreat(w, b_inf,  vec2(30.0f, 300.0f));
    mob_set_retreat(w, b_arch, vec2(30.0f, 300.0f));
    mob_set_retreat(w, r_inf,  vec2(770.0f, 300.0f));
    mob_set_retreat(w, r_arch, vec2(770.0f, 300.0f));

    Swarm *sw = world_swarm(w);
    for (size_t a = 0; a < sw->count; ++a) {
        sw->theta[a] = (sw->faction[a] == 1) ? 0.0f : PI_F;
    }

    float start_bx = 295.0f, start_by = 300.0f;
    mob_centroid_alive(w, b_inf, &start_bx, &start_by);

    int max_steps = (int)(max_time_s / PHYSICS_DT);
    int samples = 0;
    float idle_acc_s = 0.0f;
    int defeat_thresh = N_TOT / 10; /* <= 10% active = shattered */

    for (int step = 0; step < max_steps; ++step) {
        if ((step % WEGO_TURN_STEPS) == 0) {
            issue_doctrine_turn_orders(w, S, b_inf, b_arch, r_inf, r_arch, b_drill, b_shape, 4, 1);
            issue_doctrine_turn_orders(w, S, r_inf, r_arch, b_inf, b_arch, r_drill, r_shape, 4, 2);
        }
        world_step(w);

        if (((step + 1) % 100) == 0) {
            sample_engagement(w, S, 1.0f, &res.unengaged_s, &idle_acc_s, &samples);
            int ba = 0, br = 0, bd = 0, ra = 0, rr = 0, rd = 0;
            world_faction_stats(w, 1, &ba, &br, &bd);
            world_faction_stats(w, 2, &ra, &rr, &rd);
            if (ba <= defeat_thresh || ra <= defeat_thresh) {
                res.duration_s = (float)(step + 1) * PHYSICS_DT;
                res.rem_blue = ba;
                res.rem_red = ra;
                res.dead_blue = bd;
                res.dead_red = rd;
                if (ba > ra) res.winner = 1;
                else if (ra > ba) res.winner = 2;
                else res.winner = (bd < rd) ? 1 : ((rd < bd) ? 2 : 0);
                goto done;
            }
        }
    }

    /* Timeout */
    res.winner = 0;
    res.duration_s = max_time_s;
    {
        int ba = 0, br = 0, bd = 0, ra = 0, rr = 0, rd = 0;
        world_faction_stats(w, 1, &ba, &br, &bd);
        world_faction_stats(w, 2, &ra, &rr, &rd);
        res.rem_blue = ba;
        res.rem_red = ra;
        res.dead_blue = bd;
        res.dead_red = rd;
    }

done:
    {
        float end_bx = start_bx, end_by = start_by;
        mob_centroid_alive(w, b_inf, &end_bx, &end_by);
        res.blue_ground_m = (end_bx - start_bx) / S;
    }
    res.avg_idle_s = idle_acc_s;
    res.blue_rots = mob_rotation_count(w, b_inf);
    res.red_rots = mob_rotation_count(w, r_inf);
    world_destroy(w);
    return res;
}

/* ============================================================================
 * 2. Intended Counter Scenarios (Step 3 Verification)
 * ============================================================================ */
enum CounterId {
    CTR_PUSH_VS_THIN_ROTATE = 0,
    CTR_PUSH_VS_DEEP_BRACE,
    CTR_ROTATE_VS_STATIC,
    CTR_SHOCK_VS_ROTATE,
    CTR_BRACE_VS_CAV_CHARGE,
    CTR_FLANK_VS_BRACE,
    CTR_SKIRMISH_VS_BRACE,
    CTR_SHIELD_CAV_VS_ARCHERS,
    CTR_ARCHERS_FLANK_INF,
    CTR_COUNT
};

static const char *counter_names[CTR_COUNT] = {
    "PUSH vs thin ROTATE (2r)",
    "PUSH vs deep BRACE (5r)",
    "ROTATE vs static LINE (4r)",
    "Timed CAV+PUSH vs ROTATE",
    "BRACE vs CAV WEDGE+PUSH",
    "FLANK (2-wing) vs BRACE",
    "SKIRMISH vs BRACE (ground)",
    "BRACE+CAV vs Archer-Heavy",
    "PIN+FLANK ARCHERS vs INF"
};

static const char *counter_expected[CTR_COUNT] = {
    "Blue(PUSH) wins",
    "Red(BRACE) wins",
    "Blue(ROTATE) wins",
    "Blue(SHOCK) wins",
    "Blue(BRACE) wins",
    "Blue(FLANK) wins",
    "No stall, concedes ground",
    "Blue(BRACE+CAV) wins",
    "Blue(FLANK ARC) wins"
};

static BattleResult run_counter_scenario(int cid, uint32_t seed, float max_time_s) {
    BattleResult res;
    memset(&res, 0, sizeof(res));
    float S = 14.0f;
    World *w = create_arena_world(seed, S);
    if (!w) return res;

    MobParams b_inf_p = bench_params(1.35f * S, 0.55f, 0.22f * S, S, 0x2B59C3u);
    MobParams r_inf_p = bench_params(1.35f * S, 0.55f, 0.22f * S, S, 0xD1495Bu);
    MobParams b_cav_p = bench_params(3.45f * S, 0.85f, 0.35f * S, S, 0x1D4ED8u);
    MobParams r_cav_p = bench_params(3.45f * S, 0.85f, 0.35f * S, S, 0xB91C1Cu);
    MobParams b_arc_p = bench_params(1.55f * S, 0.55f, 0.22f * S, S, 0x38BDF8u);
    MobParams r_arc_p = bench_params(1.55f * S, 0.55f, 0.22f * S, S, 0xF97316u);

    MobId b1 = MOB_NONE, b2 = MOB_NONE, r1 = MOB_NONE, r2 = MOB_NONE;
    int init_b = 0, init_r = 0;

    if (cid == CTR_PUSH_VS_THIN_ROTATE) {
        b1 = mob_create(w, b_inf_p);
        r1 = mob_create(w, r_inf_p);
        mob_spawn_rect(w, b1, 80, region_rect(280.0f, 190.0f, 75.0f, 220.0f), seed * 13u + 1u);
        mob_spawn_rect(w, r1, 80, region_rect(445.0f, 170.0f, 55.0f, 260.0f), seed * 13u + 2u);
        mob_assign_masses(w, b1, 85.0f, 95.0f); mob_assign_masses(w, r1, 85.0f, 95.0f);
        mob_set_faction(w, b1, 1); mob_set_unit_type(w, b1, UNIT_INFANTRY);
        mob_set_faction(w, r1, 2); mob_set_unit_type(w, r1, UNIT_INFANTRY);
        init_b = 80; init_r = 80;
    } else if (cid == CTR_PUSH_VS_DEEP_BRACE) {
        b1 = mob_create(w, b_inf_p);
        r1 = mob_create(w, r_inf_p);
        mob_spawn_rect(w, b1, 90, region_rect(260.0f, 200.0f, 80.0f, 200.0f), seed * 13u + 1u);
        mob_spawn_rect(w, r1, 90, region_rect(460.0f, 200.0f, 80.0f, 200.0f), seed * 13u + 2u);
        mob_assign_masses(w, b1, 85.0f, 95.0f); mob_assign_masses(w, r1, 85.0f, 95.0f);
        mob_set_faction(w, b1, 1); mob_set_unit_type(w, b1, UNIT_INFANTRY);
        mob_set_faction(w, r1, 2); mob_set_unit_type(w, r1, UNIT_INFANTRY);
        init_b = 90; init_r = 90;
    } else if (cid == CTR_ROTATE_VS_STATIC) {
        b1 = mob_create(w, b_inf_p);
        r1 = mob_create(w, r_inf_p);
        mob_spawn_rect(w, b1, 100, region_rect(260.0f, 190.0f, 80.0f, 220.0f), seed * 13u + 1u);
        mob_spawn_rect(w, r1, 100, region_rect(460.0f, 190.0f, 80.0f, 220.0f), seed * 13u + 2u);
        mob_assign_masses(w, b1, 85.0f, 95.0f); mob_assign_masses(w, r1, 85.0f, 95.0f);
        mob_set_faction(w, b1, 1); mob_set_unit_type(w, b1, UNIT_INFANTRY);
        mob_set_faction(w, r1, 2); mob_set_unit_type(w, r1, UNIT_INFANTRY);
        init_b = 100; init_r = 100;
    } else if (cid == CTR_SHOCK_VS_ROTATE) {
        /* Blue: 60 pinning infantry + 30 timed shock cavalry hitting during rotation vs Red 100 rotating infantry */
        b1 = mob_create(w, b_inf_p);
        b2 = mob_create(w, b_cav_p);
        r1 = mob_create(w, r_inf_p);
        mob_spawn_rect(w, b1, 60, region_rect(275.0f, 210.0f, 65.0f, 180.0f), seed * 13u + 1u);
        mob_spawn_rect(w, b2, 30, region_rect(185.0f, 240.0f, 70.0f, 120.0f), seed * 13u + 2u);
        mob_spawn_rect(w, r1, 100, region_rect(455.0f, 190.0f, 80.0f, 220.0f), seed * 13u + 3u);
        mob_assign_masses(w, b1, 85.0f, 95.0f); mob_assign_masses(w, r1, 85.0f, 95.0f);
        mob_set_faction(w, b1, 1); mob_set_unit_type(w, b1, UNIT_INFANTRY);
        mob_set_faction(w, b2, 1); mob_set_unit_type(w, b2, UNIT_CAVALRY);
        mob_set_faction(w, r1, 2); mob_set_unit_type(w, r1, UNIT_INFANTRY);
        init_b = 90; init_r = 100;
    } else if (cid == CTR_BRACE_VS_CAV_CHARGE) {
        /* Blue: 90 braced infantry (5 ranks) vs Red: 50 heavy cavalry wedge charging */
        b1 = mob_create(w, b_inf_p);
        r1 = mob_create(w, r_cav_p);
        mob_spawn_rect(w, b1, 90, region_rect(260.0f, 210.0f, 75.0f, 180.0f), seed * 13u + 1u);
        mob_spawn_rect(w, r1, 50, region_rect(520.0f, 210.0f, 95.0f, 180.0f), seed * 13u + 2u);
        mob_assign_masses(w, b1, 85.0f, 95.0f);
        mob_set_faction(w, b1, 1); mob_set_unit_type(w, b1, UNIT_INFANTRY);
        mob_set_faction(w, r1, 2); mob_set_unit_type(w, r1, UNIT_CAVALRY);
        init_b = 90; init_r = 50;
    } else if (cid == CTR_FLANK_VS_BRACE) {
        /* Blue: 50 pinning line + 50 flanking wing vs Red: 100 braced line */
        b1 = mob_create(w, b_inf_p);
        b2 = mob_create(w, b_inf_p);
        r1 = mob_create(w, r_inf_p);
        mob_spawn_rect(w, b1, 50, region_rect(265.0f, 230.0f, 65.0f, 140.0f), seed * 13u + 1u);
        mob_spawn_rect(w, b2, 50, region_rect(290.0f, 95.0f, 80.0f, 85.0f), seed * 13u + 2u);
        mob_spawn_rect(w, r1, 100, region_rect(445.0f, 200.0f, 75.0f, 200.0f), seed * 13u + 3u);
        mob_assign_masses(w, b1, 85.0f, 95.0f);
        mob_assign_masses(w, b2, 85.0f, 95.0f);
        mob_assign_masses(w, r1, 85.0f, 95.0f);
        mob_set_faction(w, b1, 1); mob_set_unit_type(w, b1, UNIT_INFANTRY);
        mob_set_faction(w, b2, 1); mob_set_unit_type(w, b2, UNIT_INFANTRY);
        mob_set_faction(w, r1, 2); mob_set_unit_type(w, r1, UNIT_INFANTRY);
        init_b = 100; init_r = 100;
    } else if (cid == CTR_SKIRMISH_VS_BRACE) {
        /* Blue: 30 skirmish screen + 50 archers vs Red: 80 braced infantry advancing */
        b1 = mob_create(w, b_inf_p);
        b2 = mob_create(w, b_arc_p);
        r1 = mob_create(w, r_inf_p);
        mob_spawn_rect(w, b1, 30, region_rect(310.0f, 220.0f, 55.0f, 160.0f), seed * 13u + 1u);
        mob_spawn_rect(w, b2, 50, region_rect(240.0f, 200.0f, 55.0f, 200.0f), seed * 13u + 2u);
        mob_spawn_rect(w, r1, 80, region_rect(470.0f, 210.0f, 75.0f, 180.0f), seed * 13u + 3u);
        mob_assign_masses(w, b1, 78.0f, 88.0f);
        mob_assign_masses(w, b2, 70.0f, 80.0f);
        mob_assign_masses(w, r1, 85.0f, 95.0f);
        mob_set_faction(w, b1, 1); mob_set_unit_type(w, b1, UNIT_INFANTRY);
        mob_set_faction(w, b2, 1); mob_set_unit_type(w, b2, UNIT_ARCHER);
        mob_set_faction(w, r1, 2); mob_set_unit_type(w, r1, UNIT_INFANTRY);
        init_b = 80; init_r = 80;
    } else if (cid == CTR_SHIELD_CAV_VS_ARCHERS) {
        /* Blue: 55 braced shielded infantry + 25 heavy cavalry vs Red: 20 screen inf + 60 archers */
        b1 = mob_create(w, b_inf_p);
        b2 = mob_create(w, b_cav_p);
        r1 = mob_create(w, r_inf_p);
        r2 = mob_create(w, r_arc_p);
        mob_spawn_rect(w, b1, 55, region_rect(225.0f, 220.0f, 65.0f, 160.0f), seed * 13u + 1u);
        mob_spawn_rect(w, b2, 25, region_rect(210.0f, 415.0f, 75.0f, 95.0f), seed * 13u + 2u);
        mob_spawn_rect(w, r1, 20, region_rect(470.0f, 240.0f, 45.0f, 120.0f), seed * 13u + 3u);
        mob_spawn_rect(w, r2, 60, region_rect(535.0f, 190.0f, 55.0f, 220.0f), seed * 13u + 4u);
        mob_assign_masses(w, b1, 85.0f, 95.0f);
        mob_assign_masses(w, r1, 80.0f, 90.0f);
        mob_assign_masses(w, r2, 70.0f, 80.0f);
        mob_set_faction(w, b1, 1); mob_set_unit_type(w, b1, UNIT_INFANTRY);
        mob_set_faction(w, b2, 1); mob_set_unit_type(w, b2, UNIT_CAVALRY);
        mob_set_faction(w, r1, 2); mob_set_unit_type(w, r1, UNIT_INFANTRY);
        mob_set_faction(w, r2, 2); mob_set_unit_type(w, r2, UNIT_ARCHER);
        init_b = 80; init_r = 80;
    } else if (cid == CTR_ARCHERS_FLANK_INF) {
        /* Blue: 65 pinning braced infantry (West) + 35 rear-flank archers (East) vs Red: 100 line infantry */
        b1 = mob_create(w, b_inf_p);
        b2 = mob_create(w, b_arc_p);
        r1 = mob_create(w, r_inf_p);
        mob_spawn_rect(w, b1, 65, region_rect(260.0f, 200.0f, 60.0f, 200.0f), seed * 13u + 1u);
        mob_spawn_rect(w, b2, 35, region_rect(615.0f, 215.0f, 55.0f, 170.0f), seed * 13u + 2u);
        mob_spawn_rect(w, r1, 100, region_rect(385.0f, 200.0f, 75.0f, 200.0f), seed * 13u + 3u);
        mob_assign_masses(w, b1, 85.0f, 95.0f);
        mob_assign_masses(w, b2, 70.0f, 80.0f);
        mob_assign_masses(w, r1, 85.0f, 95.0f);
        mob_set_faction(w, b1, 1); mob_set_unit_type(w, b1, UNIT_INFANTRY);
        mob_set_faction(w, b2, 1); mob_set_unit_type(w, b2, UNIT_ARCHER);
        mob_set_faction(w, r1, 2); mob_set_unit_type(w, r1, UNIT_INFANTRY);
        init_b = 100; init_r = 100;
    }

    if (b1 != MOB_NONE) mob_set_retreat(w, b1, vec2(30.0f, 300.0f));
    if (b2 != MOB_NONE) mob_set_retreat(w, b2, vec2(30.0f, 300.0f));
    if (r1 != MOB_NONE) mob_set_retreat(w, r1, vec2(770.0f, 300.0f));
    if (r2 != MOB_NONE) mob_set_retreat(w, r2, vec2(770.0f, 300.0f));

    Swarm *sw = world_swarm(w);
    for (size_t a = 0; a < sw->count; ++a) sw->theta[a] = (sw->faction[a] == 1) ? 0.0f : PI_F;

    float start_bx = 310.0f, start_by = 300.0f;
    if (b1 != MOB_NONE) mob_centroid_alive(w, b1, &start_bx, &start_by);

    int max_steps = (int)(max_time_s / PHYSICS_DT);
    int samples = 0;
    float idle_acc_s = 0.0f;

    for (int step = 0; step < max_steps; ++step) {
        if ((step % WEGO_TURN_STEPS) == 0) {
            int turn = step / WEGO_TURN_STEPS;
            float b1x = 300, b1y = 300, b2x = 250, b2y = 300, r1x = 500, r1y = 300, r2x = 560, r2y = 300;
            int nb1 = (b1 != MOB_NONE) ? mob_centroid_alive(w, b1, &b1x, &b1y) : 0;
            int nb2 = (b2 != MOB_NONE) ? mob_centroid_alive(w, b2, &b2x, &b2y) : 0;
            int nr1 = (r1 != MOB_NONE) ? mob_centroid_alive(w, r1, &r1x, &r1y) : 0;
            int nr2 = (r2 != MOB_NONE) ? mob_centroid_alive(w, r2, &r2x, &r2y) : 0;

            if (cid == CTR_PUSH_VS_THIN_ROTATE) {
                mob_set_formation_auto(w, b1, vec2(r1x + 15.0f, r1y), 0.0f, FORM_LINE, 0.0f, 4, 0.78f);
                mob_set_doctrine(w, b1, DRILL_PUSH);
                mob_set_formation_auto(w, r1, vec2(0.5f * (b1x + r1x) + 6.0f, 300.0f), PI_F, FORM_LINE, 0.0f, 2, 0.80f);
                mob_set_doctrine(w, r1, DRILL_ROTATE_RANKS);
            } else if (cid == CTR_PUSH_VS_DEEP_BRACE) {
                mob_set_formation_auto(w, b1, vec2(r1x + 15.0f, r1y), 0.0f, FORM_LINE, 0.0f, 4, 0.78f);
                mob_set_doctrine(w, b1, DRILL_PUSH);
                mob_set_formation_auto(w, r1, vec2(435.0f, 300.0f), PI_F, FORM_LINE, 0.0f, 5, 0.76f);
                mob_set_doctrine(w, r1, DRILL_BRACE);
            } else if (cid == CTR_ROTATE_VS_STATIC) {
                float midx = 0.5f * (b1x + r1x);
                mob_set_formation_auto(w, b1, vec2(midx - 3.0f, 300.0f), 0.0f, FORM_LINE, 0.0f, 4, 0.78f);
                mob_set_doctrine(w, b1, DRILL_ROTATE_RANKS);
                mob_set_formation_auto(w, r1, vec2(midx + 3.0f, 300.0f), PI_F, FORM_LINE, 0.0f, 4, 0.78f);
                mob_set_doctrine(w, r1, DRILL_NONE);
            } else if (cid == CTR_SHOCK_VS_ROTATE) {
                float midx = 0.5f * (b1x + r1x);
                if (nb1 > 0) {
                    mob_set_formation_auto(w, b1, vec2(midx - 2.0f, 300.0f), 0.0f, FORM_LINE, 0.0f, 3, 0.78f);
                    mob_set_doctrine(w, b1, DRILL_NONE);
                }
                if (nb2 > 0) {
                    /* Timed cavalry wedge punch on turn 1+ into the rotating line */
                    Vec2 cdest = (turn == 0) ? vec2(270.0f, 300.0f) : vec2(r1x + 25.0f, r1y);
                    mob_set_formation_auto(w, b2, cdest, 0.0f, FORM_WEDGE, 0.0f, 0, 0.95f);
                    mob_set_doctrine(w, b2, DRILL_PUSH);
                }
                if (nr1 > 0) {
                    mob_set_formation_auto(w, r1, vec2(midx + 4.0f, 300.0f), PI_F, FORM_LINE, 0.0f, 4, 0.78f);
                    mob_set_doctrine(w, r1, DRILL_ROTATE_RANKS);
                }
            } else if (cid == CTR_BRACE_VS_CAV_CHARGE) {
                mob_set_formation_auto(w, b1, vec2(340.0f, 300.0f), 0.0f, FORM_SQUARE, 0.0f, 4, 0.74f);
                mob_set_doctrine(w, b1, DRILL_BRACE);
                mob_set_formation_auto(w, r1, vec2(b1x - 10.0f, b1y), PI_F, FORM_WEDGE, 0.0f, 0, 1.00f);
                mob_set_doctrine(w, r1, DRILL_PUSH);
            } else if (cid == CTR_FLANK_VS_BRACE) {
                /* Blue b1 pins front, Blue b2 swings around northern flank into Red's flank/rear */
                if (nb1 > 0) {
                    mob_set_formation_auto(w, b1, vec2(r1x - 14.0f, r1y), 0.0f, FORM_LINE, 0.0f, 3, 0.78f);
                    mob_set_doctrine(w, b1, DRILL_NONE);
                }
                if (nb2 > 0) {
                    Vec2 fdst = (turn == 0) ? vec2(r1x + 35.0f, 125.0f)
                              : (turn == 1) ? vec2(r1x + 55.0f, 220.0f)
                                            : vec2(r1x + 15.0f, r1y - 10.0f);
                    float fface = atan2f(r1y - b2y, r1x - b2x);
                    mob_set_formation_auto(w, b2, fdst, fface, FORM_LINE, 0.0f, 3, 0.78f);
                    mob_set_doctrine(w, b2, DRILL_PUSH);
                }
                if (nr1 > 0) {
                    /* Red holds braced facing West (cannot rapidly wheel against simultaneous pin + rear flank) */
                    mob_set_formation_auto(w, r1, vec2(430.0f, 300.0f), PI_F, FORM_LINE, 0.0f, 4, 0.76f);
                    mob_set_doctrine(w, r1, DRILL_BRACE);
                }
            } else if (cid == CTR_SKIRMISH_VS_BRACE) {
                if (nb1 > 0) {
                    float d_m = hypotf(r1x - b1x, r1y - b1y) / S;
                    float shift = clampf_b(d_m - 9.0f, -6.5f, 4.0f);
                    Vec2 sdst = clamp_arena(b1x + shift * S, 300.0f);
                    mob_set_formation_auto(w, b1, sdst, 0.0f, FORM_SKIRMISH, 0.0f, 2, 0.80f);
                    mob_set_doctrine(w, b1, DRILL_SKIRMISH);
                }
                if (nb2 > 0) {
                    float d_m = hypotf(r1x - b2x, r1y - b2y) / S;
                    float shift = (d_m < 12.0f) ? -6.5f : (d_m > 22.0f ? 5.0f : 0.0f);
                    Vec2 adst = clamp_arena(b2x + shift * S, 300.0f);
                    mob_set_formation_auto(w, b2, adst, 0.0f, FORM_SKIRMISH, 0.0f, 2, 0.80f);
                    mob_set_doctrine(w, b2, DRILL_SKIRMISH);
                }
                if (nr1 > 0) {
                    float tx = nb1 > 0 ? b1x : b2x;
                    float ty = nb1 > 0 ? b1y : b2y;
                    float d_m = hypotf(tx - r1x, ty - r1y) / S;
                    float ux = d_m > 1e-3f ? (tx - r1x) / (d_m * S) : -1.0f;
                    float uy = d_m > 1e-3f ? (ty - r1y) / (d_m * S) : 0.0f;
                    Vec2 rdst = clamp_arena(r1x + ux * fminf(5.5f, d_m) * S, r1y + uy * fminf(5.5f, d_m) * S);
                    mob_set_formation_auto(w, r1, rdst, atan2f(uy, ux), FORM_LINE, 0.0f, 4, 0.78f);
                    mob_set_doctrine(w, r1, DRILL_BRACE);
                }
            } else if (cid == CTR_SHIELD_CAV_VS_ARCHERS) {
                /* Blue braced shield line advances steadily; cavalry swings south into Red archers */
                if (nb1 > 0) {
                    float tx = nr1 > 0 ? r1x : r2x;
                    float ty = nr1 > 0 ? r1y : r2y;
                    float d_m = hypotf(tx - b1x, ty - b1y) / S;
                    float ux = d_m > 1e-3f ? (tx - b1x) / (d_m * S) : 1.0f;
                    float uy = d_m > 1e-3f ? (ty - b1y) / (d_m * S) : 0.0f;
                    Vec2 bdst = clamp_arena(b1x + ux * fminf(6.0f, d_m) * S, b1y + uy * fminf(6.0f, d_m) * S);
                    mob_set_formation_auto(w, b1, bdst, atan2f(uy, ux), FORM_LINE, 0.0f, 4, 0.76f);
                    mob_set_doctrine(w, b1, DRILL_BRACE);
                }
                if (nb2 > 0) {
                    float tx = nr2 > 0 ? r2x : r1x;
                    float ty = nr2 > 0 ? r2y : r1y;
                    Vec2 cdst = (turn == 0) ? clamp_arena(tx - 15.0f, 470.0f) : clamp_arena(tx + 15.0f, ty);
                    float cface = atan2f(cdst.y - b2y, cdst.x - b2x);
                    mob_set_formation_auto(w, b2, cdst, cface, FORM_WEDGE, 0.0f, 0, 0.95f);
                    mob_set_doctrine(w, b2, DRILL_PUSH);
                }
                if (nr1 > 0) {
                    float tx = nb1 > 0 ? b1x : b2x;
                    mob_set_formation_auto(w, r1, vec2(0.5f * (tx + r1x) + 20.0f, 300.0f), PI_F, FORM_LINE, 0.0f, 2, 0.80f);
                    mob_set_doctrine(w, r1, DRILL_NONE);
                }
                if (nr2 > 0) {
                    float tx = nb2 > 0 ? b2x : b1x;
                    float ty = nb2 > 0 ? b2y : b1y;
                    float face_b = atan2f(ty - r2y, tx - r2x);
                    if (mob_ammo_remaining(w, r2) > 0) {
                        float d_m = hypotf(tx - r2x, ty - r2y) / S;
                        float shift = (d_m < 14.0f) ? 6.0f : 0.0f;
                        Vec2 adst = clamp_arena(r2x + shift * S, 270.0f);
                        mob_set_formation_auto(w, r2, adst, face_b, FORM_SKIRMISH, 0.0f, 2, 0.80f);
                        mob_set_doctrine(w, r2, DRILL_SKIRMISH);
                    } else {
                        mob_set_formation_auto(w, r2, vec2(tx, ty), face_b, FORM_LINE, 0.0f, 3, 0.80f);
                        mob_set_doctrine(w, r2, DRILL_NONE);
                    }
                }
            } else if (cid == CTR_ARCHERS_FLANK_INF) {
                /* Blue b1 pins Red front; Blue b2 archers pour enfilade volleys into Red's rear-flank */
                if (nb1 > 0) {
                    mob_set_formation_auto(w, b1, vec2(r1x - 16.0f, r1y), 0.0f, FORM_LINE, 0.0f, 3, 0.78f);
                    mob_set_doctrine(w, b1, DRILL_BRACE);
                }
                if (nb2 > 0) {
                    float fface = atan2f(r1y - b2y, r1x - b2x);
                    if (mob_ammo_remaining(w, b2) > 0) {
                        Vec2 adst = clamp_arena(r1x + 14.0f * S, r1y);
                        mob_set_formation_auto(w, b2, adst, fface, FORM_SKIRMISH, 0.0f, 2, 0.82f);
                        mob_set_doctrine(w, b2, DRILL_NONE);
                    } else {
                        mob_set_formation_auto(w, b2, vec2(r1x, r1y), fface, FORM_LINE, 0.0f, 3, 0.80f);
                        mob_set_doctrine(w, b2, DRILL_NONE);
                    }
                }
                if (nr1 > 0) {
                    /* Red fights pinned front facing West, exposing its flank/rear to Blue archers */
                    float tx = nb1 > 0 ? b1x + 14.0f : b2x;
                    float ty = nb1 > 0 ? b1y : b2y;
                    float rface = nb1 > 0 ? PI_F : atan2f(ty - r1y, tx - r1x);
                    mob_set_formation_auto(w, r1, vec2(tx, ty), rface, FORM_LINE, 0.0f, 4, 0.78f);
                    mob_set_doctrine(w, r1, DRILL_NONE);
                }
            }
        }

        world_step(w);
        if (((step + 1) % 50) == 0) {
            sample_engagement(w, S, 0.5f, &res.unengaged_s, &idle_acc_s, &samples);
            int ba = 0, br = 0, bd = 0, ra = 0, rr = 0, rd = 0;
            world_faction_stats(w, 1, &ba, &br, &bd);
            world_faction_stats(w, 2, &ra, &rr, &rd);
            if (ba <= init_b / 10 || ra <= init_r / 10) {
                res.duration_s = (float)(step + 1) * PHYSICS_DT;
                res.rem_blue = ba;
                res.rem_red = ra;
                res.dead_blue = bd;
                res.dead_red = rd;
                if (ba * init_r > ra * init_b) res.winner = 1;
                else if (ra * init_b > ba * init_r) res.winner = 2;
                else res.winner = 0;
                goto done_ctr;
            }
        }
    }

    res.winner = 0;
    res.duration_s = max_time_s;
    {
        int ba = 0, br = 0, bd = 0, ra = 0, rr = 0, rd = 0;
        world_faction_stats(w, 1, &ba, &br, &bd);
        world_faction_stats(w, 2, &ra, &rr, &rd);
        res.rem_blue = ba;
        res.rem_red = ra;
        res.dead_blue = bd;
        res.dead_red = rd;
    }

done_ctr:
    if (b1 != MOB_NONE) {
        float ex = start_bx, ey = start_by;
        mob_centroid_alive(w, b1, &ex, &ey);
        res.blue_ground_m = (ex - start_bx) / S;
        res.blue_rots = mob_rotation_count(w, b1);
    }
    if (r1 != MOB_NONE) res.red_rots = mob_rotation_count(w, r1);
    res.avg_idle_s = idle_acc_s;
    world_destroy(w);
    return res;
}

/* ============================================================================
 * 3. AI General Round-Robin (Symmetric 200 vs 200 Combined Arms WEGO)
 * ============================================================================ */
static BattleResult run_ai_wego_battle(GeneralStyle b_style, GeneralStyle r_style,
                                       uint32_t seed, float max_time_s) {
    BattleResult res;
    memset(&res, 0, sizeof(res));
    float S = 12.0f;
    World *w = create_arena_world(seed, S);
    if (!w) return res;

    /* Symmetric 200 vs 200: Center Inf (90) + Flank Inf (50) + Archers (30) + Cavalry (30) */
    MobParams b_inf_p = bench_params(1.35f * S, 0.55f, 0.22f * S, S, 0x2B59C3u);
    MobParams r_inf_p = bench_params(1.35f * S, 0.55f, 0.22f * S, S, 0xD1495Bu);
    MobParams b_arc_p = bench_params(1.55f * S, 0.55f, 0.22f * S, S, 0x38BDF8u);
    MobParams r_arc_p = bench_params(1.55f * S, 0.55f, 0.22f * S, S, 0xF59E0Bu);
    MobParams b_cav_p = bench_params(3.45f * S, 0.85f, 0.35f * S, S, 0x1D4ED8u);
    MobParams r_cav_p = bench_params(3.45f * S, 0.85f, 0.35f * S, S, 0xB91C1Cu);

    MobId b_ctr = mob_create(w, b_inf_p);
    MobId b_flk = mob_create(w, b_inf_p);
    MobId b_arc = mob_create(w, b_arc_p);
    MobId b_cav = mob_create(w, b_cav_p);

    MobId r_ctr = mob_create(w, r_inf_p);
    MobId r_flk = mob_create(w, r_inf_p);
    MobId r_arc = mob_create(w, r_arc_p);
    MobId r_cav = mob_create(w, r_cav_p);

    mob_spawn_rect(w, b_ctr, 56, region_rect(225.0f, 225.0f, 65.0f, 150.0f), seed * 31u + 1u);
    mob_spawn_rect(w, b_flk, 28, region_rect(190.0f, 105.0f, 60.0f,  85.0f), seed * 31u + 2u);
    mob_spawn_rect(w, b_arc, 18, region_rect(150.0f, 245.0f, 40.0f, 110.0f), seed * 31u + 3u);
    mob_spawn_rect(w, b_cav, 18, region_rect(185.0f, 425.0f, 70.0f,  80.0f), seed * 31u + 4u);

    mob_spawn_rect(w, r_ctr, 56, region_rect(510.0f, 225.0f, 65.0f, 150.0f), seed * 31u + 5u);
    mob_spawn_rect(w, r_flk, 28, region_rect(550.0f, 105.0f, 60.0f,  85.0f), seed * 31u + 6u);
    mob_spawn_rect(w, r_arc, 18, region_rect(610.0f, 245.0f, 40.0f, 110.0f), seed * 31u + 7u);
    mob_spawn_rect(w, r_cav, 18, region_rect(545.0f, 425.0f, 70.0f,  80.0f), seed * 31u + 8u);

    MobId b_mobs[4] = {b_ctr, b_flk, b_arc, b_cav};
    MobId r_mobs[4] = {r_ctr, r_flk, r_arc, r_cav};
    uint8_t types[4] = {UNIT_INFANTRY, UNIT_INFANTRY, UNIT_ARCHER, UNIT_CAVALRY};
    for (int k = 0; k < 4; ++k) {
        mob_set_faction(w, b_mobs[k], 1); mob_set_unit_type(w, b_mobs[k], types[k]);
        mob_set_faction(w, r_mobs[k], 2); mob_set_unit_type(w, r_mobs[k], types[k]);
        mob_set_retreat(w, b_mobs[k], vec2(30.0f, 300.0f));
        mob_set_retreat(w, r_mobs[k], vec2(770.0f, 300.0f));
    }
    int b_ldr = first_agent_of(w, b_ctr);
    int r_ldr = first_agent_of(w, r_ctr);
    if (b_ldr >= 0) world_set_agent_role(w, (size_t)b_ldr, ROLE_LEADER, 320.0f, 100.0f, 0.25f * S);
    if (r_ldr >= 0) world_set_agent_role(w, (size_t)r_ldr, ROLE_LEADER, 320.0f, 100.0f, 0.25f * S);

    Swarm *sw = world_swarm(w);
    for (size_t a = 0; a < sw->count; ++a) sw->theta[a] = (sw->faction[a] == 1) ? 0.0f : PI_F;

    const int N_TOT = 120;
    int max_steps = (int)(max_time_s / PHYSICS_DT);
    int samples = 0;
    float idle_acc_s = 0.0f;

    for (int step = 0; step < max_steps; ++step) {
        if ((step % WEGO_TURN_STEPS) == 0) {
            int turn = step / WEGO_TURN_STEPS + 1;
            world_wego_clear_orders(w, 0);
            world_wego_set_phase(w, WEGO_PLAN_BLUE, turn, 0);
            world_wego_ai_plan(w, 1, b_style, 0.22f);
            world_wego_set_phase(w, WEGO_PLAN_RED, turn, 0);
            world_wego_ai_plan(w, 2, r_style, 0.22f);
            world_wego_commit(w);
            world_wego_set_phase(w, WEGO_RESOLVE, turn, WEGO_TURN_STEPS);
        }
        world_step(w);
        if (((step + 1) % 100) == 0) {
            sample_engagement(w, S, 1.0f, &res.unengaged_s, &idle_acc_s, &samples);
            int ba = 0, br = 0, bd = 0, ra = 0, rr = 0, rd = 0;
            world_faction_stats(w, 1, &ba, &br, &bd);
            world_faction_stats(w, 2, &ra, &rr, &rd);
            if (ba <= N_TOT / 10 || ra <= N_TOT / 10) {
                res.duration_s = (float)(step + 1) * PHYSICS_DT;
                res.rem_blue = ba;
                res.rem_red = ra;
                res.dead_blue = bd;
                res.dead_red = rd;
                res.winner = (ba > ra) ? 1 : ((ra > ba) ? 2 : 0);
                goto done_ai;
            }
        }
    }

    res.winner = 0;
    res.duration_s = max_time_s;
    {
        int ba = 0, br = 0, bd = 0, ra = 0, rr = 0, rd = 0;
        world_faction_stats(w, 1, &ba, &br, &bd);
        world_faction_stats(w, 2, &ra, &rr, &rd);
        res.rem_blue = ba;
        res.rem_red = ra;
        res.dead_blue = bd;
        res.dead_red = rd;
    }

done_ai:
    res.avg_idle_s = idle_acc_s;
    world_destroy(w);
    return res;
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    int n_seeds = 10;
    float max_time_s = 180.0f;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--seeds") == 0 && i + 1 < argc) {
            n_seeds = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--max-time") == 0 && i + 1 < argc) {
            max_time_s = (float)atof(argv[++i]);
        } else if (strcmp(argv[i], "--quick") == 0) {
            n_seeds = 6;
        }
    }
    if (n_seeds < 1) n_seeds = 1;
    if (n_seeds > MAX_SEEDS) n_seeds = MAX_SEEDS;

    double wall_t0 = 0.0;
#ifdef _OPENMP
    wall_t0 = omp_get_wtime();
#endif

    printf("================================================================================\n");
    printf("SWARM CROWD SIM — HEADLESS ROUND-ROBIN BALANCE BENCHMARK\n");
    printf("Seeds/matchup: %d | Max time: %.0fs (%.0f WEGO turns @ 4.0s) | Defeat <=10%% active\n",
           n_seeds, max_time_s, max_time_s / WEGO_TURN_S);
    printf("================================================================================\n\n");

    /* ---------------- SECTION 1: 5x5 CORE DOCTRINE ROUND-ROBIN ---------------- */
    const int ND = 5;
    const int drills[5] = {
        DRILL_ROTATE_RANKS, DRILL_BRACE, DRILL_ELASTIC_HOLD, DRILL_PUSH, DRILL_SKIRMISH
    };
    const int d_shapes[5] = {
        FORM_LINE, FORM_LINE, FORM_LINE, FORM_LINE, FORM_SKIRMISH
    };
    const char *d_names[5] = {
        "ROTATE", "BRACE", "ELASTIC", "PUSH", "SKIRMISH"
    };

    int total_d_jobs = ND * ND * n_seeds;
    BattleResult *d_res = calloc((size_t)total_d_jobs, sizeof(BattleResult));
    if (!d_res) return 1;

#ifdef _OPENMP
    #pragma omp parallel for schedule(dynamic)
#endif
    for (int job = 0; job < total_d_jobs; ++job) {
        int pair = job / n_seeds;
        int si   = job % n_seeds;
        int bi   = pair / ND;
        int ri   = pair % ND;
        uint32_t seed = 1001u + (uint32_t)si * 37u;
        d_res[job] = run_duel(drills[bi], d_shapes[bi], drills[ri], d_shapes[ri], seed, max_time_s);
    }

    printf("--- [1] 5x5 CORE DOCTRINE ROUND-ROBIN (Blue row vs Red col: W/L/T) ---\n");
    printf("%-10s", "Blue\\Red");
    for (int j = 0; j < ND; ++j) printf(" | %-10s", d_names[j]);
    printf(" | Overall W%%  Med(s)  TO%%   Rem  Uneng(s)\n");
    printf("---------------------------------------------------------------------------------------------------------\n");

    float *all_d_durs = malloc(sizeof(float) * (size_t)total_d_jobs);
    int all_d_to = 0;
    double all_d_rem = 0.0, all_d_uneng = 0.0, all_d_idle = 0.0;
    float max_doc_wr = 0.0f;

    /* Compute overall stats per doctrine across BOTH Blue and Red roles (excluding mirrors for pure win rate) */
    int doc_wins[5] = {0}, doc_losses[5] = {0}, doc_tos[5] = {0}, doc_games[5] = {0};
    double doc_rem_sum[5] = {0}, doc_uneng_sum[5] = {0};
    float *doc_durs[5];
    int doc_dur_n[5] = {0};
    for (int i = 0; i < ND; ++i) doc_durs[i] = malloc(sizeof(float) * (size_t)(2 * ND * n_seeds));

    for (int bi = 0; bi < ND; ++bi) {
        printf("%-10s", d_names[bi]);
        for (int ri = 0; ri < ND; ++ri) {
            int w_cnt = 0, l_cnt = 0, t_cnt = 0;
            for (int si = 0; si < n_seeds; ++si) {
                int idx = (bi * ND + ri) * n_seeds + si;
                BattleResult *r = &d_res[idx];
                all_d_durs[idx] = r->duration_s;
                if (r->winner == 1) w_cnt++;
                else if (r->winner == 2) l_cnt++;
                else { t_cnt++; all_d_to++; }
                all_d_rem += (double)(r->rem_blue + r->rem_red) * 0.5;
                all_d_uneng += (double)r->unengaged_s;
                all_d_idle += (double)r->avg_idle_s;

                if (bi != ri) {
                    doc_games[bi]++; doc_games[ri]++;
                    if (r->winner == 1) { doc_wins[bi]++; doc_losses[ri]++; }
                    else if (r->winner == 2) { doc_losses[bi]++; doc_wins[ri]++; }
                    else { doc_tos[bi]++; doc_tos[ri]++; }
                    doc_rem_sum[bi] += (double)r->rem_blue;
                    doc_rem_sum[ri] += (double)r->rem_red;
                    doc_uneng_sum[bi] += (double)r->unengaged_s;
                    doc_uneng_sum[ri] += (double)r->unengaged_s;
                    doc_durs[bi][doc_dur_n[bi]++] = r->duration_s;
                    doc_durs[ri][doc_dur_n[ri]++] = r->duration_s;
                }
            }
            char cell[40];
            snprintf(cell, sizeof(cell), "%2d/%2d/%2d", w_cnt, l_cnt, t_cnt);
            printf(" | %-10s", cell);
        }
        /* Print row-specific quick view; overall symmetric summary printed right below */
        int rw = 0, rl = 0, rt = 0;
        float row_durs[MAX_SEEDS * 5];
        int rn = 0;
        double rrem = 0, runeng = 0;
        for (int ri = 0; ri < ND; ++ri) {
            for (int si = 0; si < n_seeds; ++si) {
                BattleResult *r = &d_res[(bi * ND + ri) * n_seeds + si];
                row_durs[rn++] = r->duration_s;
                if (r->winner == 1) rw++;
                else if (r->winner == 2) rl++;
                else rt++;
                rrem += (double)r->rem_blue;
                runeng += (double)r->unengaged_s;
            }
        }
        float rmed = median_of(row_durs, rn);
        printf(" | %5.1f%%    %5.1fs %4.1f%% %4.1f %5.1fs\n",
               100.0f * (float)rw / (float)rn, rmed,
               100.0f * (float)rt / (float)rn, rrem / (double)rn, runeng / (double)rn);
    }

    printf("\nDoctrine Symmetric Overall (non-mirror, both Blue & Red sides combined):\n");
    printf("  %-10s  %6s  %6s  %6s  %8s  %8s  %7s  %8s\n",
           "Doctrine", "Win%", "Loss%", "TO%", "Med(s)", "Turns", "AvgRem", "Uneng(s)");
    for (int i = 0; i < ND; ++i) {
        float wr = 100.0f * (float)doc_wins[i] / (float)doc_games[i];
        float lr = 100.0f * (float)doc_losses[i] / (float)doc_games[i];
        float tr = 100.0f * (float)doc_tos[i] / (float)doc_games[i];
        float med = median_of(doc_durs[i], doc_dur_n[i]);
        if (wr > max_doc_wr) max_doc_wr = wr;
        printf("  %-10s  %5.1f%%  %5.1f%%  %5.1f%%  %6.1fs   %5.1ft   %5.1f   %6.1fs\n",
               d_names[i], wr, lr, tr, med, med / WEGO_TURN_S,
               doc_rem_sum[i] / (double)doc_games[i], doc_uneng_sum[i] / (double)doc_games[i]);
        free(doc_durs[i]);
    }
    float med_d_all = median_of(all_d_durs, total_d_jobs);
    float to_d_all = 100.0f * (float)all_d_to / (float)total_d_jobs;
    printf("  >> DOCTRINE RR TOTAL: Med=%.1fs (%.1f turns) | TO=%.1f%% | MaxDocWin=%.1f%% | AvgRem=%.1f | Uneng=%.1fs | Idle=%.1fs\n\n",
           med_d_all, med_d_all / WEGO_TURN_S, to_d_all, max_doc_wr,
           all_d_rem / (double)total_d_jobs, all_d_uneng / (double)total_d_jobs, all_d_idle / (double)total_d_jobs);
    free(all_d_durs);
    free(d_res);

    /* ---------------- SECTION 2: 4x4 FORMATION ROUND-ROBIN ---------------- */
    const int NF = 4;
    const int forms[4] = {FORM_LINE, FORM_WEDGE, FORM_RING, FORM_SKIRMISH};
    const char *f_names[4] = {"LINE", "WEDGE", "RING", "SKIRMISH"};
    int total_f_jobs = NF * NF * n_seeds;
    BattleResult *f_res = calloc((size_t)total_f_jobs, sizeof(BattleResult));
    if (!f_res) return 1;

#ifdef _OPENMP
    #pragma omp parallel for schedule(dynamic)
#endif
    for (int job = 0; job < total_f_jobs; ++job) {
        int pair = job / n_seeds;
        int si   = job % n_seeds;
        int bi   = pair / NF;
        int ri   = pair % NF;
        uint32_t seed = 2001u + (uint32_t)si * 41u;
        int bd = (forms[bi] == FORM_SKIRMISH) ? DRILL_SKIRMISH : DRILL_NONE;
        int rd = (forms[ri] == FORM_SKIRMISH) ? DRILL_SKIRMISH : DRILL_NONE;
        f_res[job] = run_duel(bd, forms[bi], rd, forms[ri], seed, max_time_s);
    }

    printf("--- [2] 4x4 FORMATION ROUND-ROBIN (Blue row vs Red col: W/L/T) ---\n");
    printf("%-10s", "Blue\\Red");
    for (int j = 0; j < NF; ++j) printf(" | %-10s", f_names[j]);
    printf(" | RowWin%%  Med(s)  TO%%   Rem  Uneng(s)\n");
    printf("-------------------------------------------------------------------------------------------------\n");

    float *all_f_durs = malloc(sizeof(float) * (size_t)total_f_jobs);
    int all_f_to = 0;
    double all_f_rem = 0.0, all_f_uneng = 0.0;
    for (int bi = 0; bi < NF; ++bi) {
        printf("%-10s", f_names[bi]);
        int rw = 0, rt = 0, rn = 0;
        float row_durs[MAX_SEEDS * 4];
        double rrem = 0, runeng = 0;
        for (int ri = 0; ri < NF; ++ri) {
            int wc = 0, lc = 0, tc = 0;
            for (int si = 0; si < n_seeds; ++si) {
                int idx = (bi * NF + ri) * n_seeds + si;
                BattleResult *r = &f_res[idx];
                all_f_durs[idx] = r->duration_s;
                row_durs[rn++] = r->duration_s;
                if (r->winner == 1) { wc++; rw++; }
                else if (r->winner == 2) { lc++; }
                else { tc++; rt++; all_f_to++; }
                all_f_rem += (double)(r->rem_blue + r->rem_red) * 0.5;
                all_f_uneng += (double)r->unengaged_s;
                rrem += (double)r->rem_blue;
                runeng += (double)r->unengaged_s;
            }
            char cell[40];
            snprintf(cell, sizeof(cell), "%2d/%2d/%2d", wc, lc, tc);
            printf(" | %-10s", cell);
        }
        float rmed = median_of(row_durs, rn);
        printf(" | %5.1f%%  %5.1fs %4.1f%% %4.1f %5.1fs\n",
               100.0f * (float)rw / (float)rn, rmed,
               100.0f * (float)rt / (float)rn, rrem / (double)rn, runeng / (double)rn);
    }
    float med_f_all = median_of(all_f_durs, total_f_jobs);
    float to_f_all = 100.0f * (float)all_f_to / (float)total_f_jobs;
    printf("  >> FORMATION RR TOTAL: Med=%.1fs (%.1f turns) | TO=%.1f%% | AvgRem=%.1f | Uneng=%.1fs\n\n",
           med_f_all, med_f_all / WEGO_TURN_S, to_f_all,
           all_f_rem / (double)total_f_jobs, all_f_uneng / (double)total_f_jobs);
    free(all_f_durs);
    free(f_res);

    /* ---------------- SECTION 3: INTENDED COUNTER VERIFICATION ---------------- */
    int total_c_jobs = CTR_COUNT * n_seeds;
    BattleResult *c_res = calloc((size_t)total_c_jobs, sizeof(BattleResult));
    if (!c_res) return 1;

#ifdef _OPENMP
    #pragma omp parallel for schedule(dynamic)
#endif
    for (int job = 0; job < total_c_jobs; ++job) {
        int cid = job / n_seeds;
        int si  = job % n_seeds;
        uint32_t seed = 3001u + (uint32_t)si * 53u;
        c_res[job] = run_counter_scenario(cid, seed, max_time_s);
    }

    printf("--- [3] INTENDED COUNTER VERIFICATION SUITE (%d seeds each) ---\n", n_seeds);
    printf("%-28s | %-25s | W/L/T    | Med(s) | TO%%   | Rem(B/R)  | Notes\n",
           "Scenario", "Expected");
    printf("-----------------------------------------------------------------------------------------------------------------\n");
    for (int cid = 0; cid < CTR_COUNT; ++cid) {
        int wc = 0, lc = 0, tc = 0;
        float durs[MAX_SEEDS];
        double rb = 0, rr = 0, gr = 0, rots = 0, uneng = 0;
        for (int si = 0; si < n_seeds; ++si) {
            BattleResult *r = &c_res[cid * n_seeds + si];
            durs[si] = r->duration_s;
            if (r->winner == 1) wc++;
            else if (r->winner == 2) lc++;
            else tc++;
            rb += (double)r->rem_blue;
            rr += (double)r->rem_red;
            gr += (double)r->blue_ground_m;
            rots += (double)(r->blue_rots + r->red_rots);
            uneng += (double)r->unengaged_s;
        }
        float med = median_of(durs, n_seeds);
        printf("%-28s | %-25s | %2d/%2d/%2d | %5.1fs | %4.1f%% | %4.1f/%4.1f | uneng=%.1fs",
               counter_names[cid], counter_expected[cid], wc, lc, tc, med,
               100.0f * (float)tc / (float)n_seeds,
               rb / (double)n_seeds, rr / (double)n_seeds, uneng / (double)n_seeds);
        if (cid == CTR_SKIRMISH_VS_BRACE) printf(" ground=%+.1fm", gr / (double)n_seeds);
        if (rots > 0.5) printf(" rots=%.1f", rots / (double)n_seeds);
        printf("\n");
    }
    free(c_res);

    /* ---------------- SECTION 4: AI GENERAL 3x3 WEGO ROUND-ROBIN ---------------- */
    const int NG = 3;
    const GeneralStyle g_styles[3] = {GEN_TACTICIAN, GEN_AGGRESSIVE, GEN_DEFENSIVE};
    const char *g_names[3] = {"Tactician", "Aggressive", "Defensive"};
    int ai_seeds = n_seeds > 10 ? 10 : n_seeds;
    int total_g_jobs = NG * NG * ai_seeds;
    BattleResult *g_res = calloc((size_t)total_g_jobs, sizeof(BattleResult));
    if (!g_res) return 1;

#ifdef _OPENMP
    #pragma omp parallel for schedule(dynamic)
#endif
    for (int job = 0; job < total_g_jobs; ++job) {
        int pair = job / ai_seeds;
        int si   = job % ai_seeds;
        int bi   = pair / NG;
        int ri   = pair % NG;
        uint32_t seed = 4001u + (uint32_t)si * 59u;
        g_res[job] = run_ai_wego_battle(g_styles[bi], g_styles[ri], seed, max_time_s);
    }

    printf("\n--- [4] AI GENERAL 3x3 WEGO ROUND-ROBIN (200v200 Combined Arms, %d seeds/pair) ---\n", ai_seeds);
    printf("%-11s", "Blue\\Red");
    for (int j = 0; j < NG; ++j) printf(" | %-10s", g_names[j]);
    printf(" | SymWin%%  Med(s)  TO%%   Uneng(s)\n");
    printf("---------------------------------------------------------------------------------------\n");
    int g_w[3] = {0}, g_n[3] = {0}, g_to = 0;
    float *all_g_durs = malloc(sizeof(float) * (size_t)total_g_jobs);
    for (int bi = 0; bi < NG; ++bi) {
        for (int ri = 0; ri < NG; ++ri) {
            for (int si = 0; si < ai_seeds; ++si) {
                int idx = (bi * NG + ri) * ai_seeds + si;
                BattleResult *r = &g_res[idx];
                all_g_durs[idx] = r->duration_s;
                if (r->winner == 0) g_to++;
                if (bi != ri) {
                    g_n[bi]++; g_n[ri]++;
                    if (r->winner == 1) g_w[bi]++;
                    else if (r->winner == 2) g_w[ri]++;
                }
            }
        }
    }
    for (int bi = 0; bi < NG; ++bi) {
        printf("%-11s", g_names[bi]);
        float row_durs[MAX_SEEDS * 3];
        int rn = 0, rt = 0;
        double runeng = 0;
        for (int ri = 0; ri < NG; ++ri) {
            int wc = 0, lc = 0, tc = 0;
            for (int si = 0; si < ai_seeds; ++si) {
                int idx = (bi * NG + ri) * ai_seeds + si;
                BattleResult *r = &g_res[idx];
                row_durs[rn++] = r->duration_s;
                if (r->winner == 1) wc++;
                else if (r->winner == 2) lc++;
                else { tc++; rt++; }
                runeng += (double)r->unengaged_s;
            }
            char cell[40];
            snprintf(cell, sizeof(cell), "%2d/%2d/%2d", wc, lc, tc);
            printf(" | %-10s", cell);
        }
        float rmed = median_of(row_durs, rn);
        printf(" | %5.1f%%  %5.1fs %4.1f%% %6.1fs\n",
               g_n[bi] > 0 ? 100.0f * (float)g_w[bi] / (float)g_n[bi] : 0.0f,
               rmed, 100.0f * (float)rt / (float)rn, runeng / (double)rn);
    }
    float med_g_all = median_of(all_g_durs, total_g_jobs);
    printf("  >> AI WEGO TOTAL: Med=%.1fs (%.1f turns) | TO=%.1f%%\n",
           med_g_all, med_g_all / WEGO_TURN_S, 100.0f * (float)g_to / (float)total_g_jobs);
    free(all_g_durs);
    free(g_res);

#ifdef _OPENMP
    printf("\nBenchmark wall time: %.2fs (threads=%d)\n", omp_get_wtime() - wall_t0, omp_get_max_threads());
#endif
    return 0;
}
