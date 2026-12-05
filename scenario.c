#include "scenario.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define LANE_BAND_Y 18.0f
#define LANE_BAND_X 30.0f

struct Scenario {
    char name[32];
    int lane_a;
    int lane_b;
    float best_order;
    float best_base;
    float best_gap;
    int best_step;
    float cur_order;
    float cur_base;
    float cur_gap;
    int cur_valid;
    double lane_order_sum;
    double lane_base_sum;
    int lane_samples;
    char title[80];
    char caption[180];
    int door_a, door_b, exited, crowd0;
    int last_exit;
    int clog_events;
    int clog_arm;
    float ahead;
    float behind;
    float spark[96];
    int spark_n;
    int *exit_step;
    int exit_cap;
    double speed_sum;
    int speed_n;
};

static int name_is(const char *name, const char *want) {
    return name && strcmp(name, want) == 0;
}

static float env_float(const char *key, float fallback) {
    const char *v = getenv(key);
    if (!v || !v[0]) return fallback;
    return strtof(v, NULL);
}

static int env_int(const char *key, int fallback) {
    const char *v = getenv(key);
    if (!v || !v[0]) return fallback;
    return atoi(v);
}

static void build_evac_fis(World *w, Scenario *sc, uint32_t seed);
static void build_evac_lanes(World *w, Scenario *sc, uint32_t seed);
static void build_evac_react(World *w, Scenario *sc, uint32_t seed);
static void build_evac_smoke(World *w, Scenario *sc, uint32_t seed);
static void build_evac_terrain(World *w, Scenario *sc, uint32_t seed);
static void build_war_ridge(World *w, Scenario *sc, uint32_t seed);
static void build_war_king(World *w, Scenario *sc, uint32_t seed);
static void build_war_cannae(World *w, Scenario *sc, uint32_t seed);
static void build_war_shukai(World *w, Scenario *sc, uint32_t seed);
static void step_metrics(Scenario *sc, World *w, int step);
static void set_copy(Scenario *sc, const char *title, const char *caption);

static MobParams params_of(float v0, float tau, float r0, float r1, float A, float B,
                           float panic, float aggression, float cohesion, uint32_t colour) {
    MobParams p;
    p.v0 = v0;
    p.tau = tau;
    p.r_min = r0;
    p.r_max = r1;
    p.A = A;
    p.B = B;
    p.panic = panic;
    p.aggression = aggression;
    p.cohesion = cohesion;
    p.colour = colour;
    return p;
}

static int first_agent(World *w, MobId id) {
    Swarm *s = world_swarm(w);
    for (size_t i = 0; i < s->count; ++i) {
        if (world_agent_mob(w, i) == id) return (int)i;
    }
    return -1;
}

Scenario *scenario_begin(World *world, const char *name, uint32_t seed) {
    if (!world) return NULL;
    if (!name || !name[0]) name = "war_shukai";
    Scenario *sc = calloc(1, sizeof(*sc));
    if (!sc) return NULL;
    snprintf(sc->name, sizeof(sc->name), "%s", name);
    sc->lane_a = MOB_NONE;
    sc->lane_b = MOB_NONE;
    if (name_is(name, "evac_fis")) {
        build_evac_fis(world, sc, seed);
    } else if (name_is(name, "evac_lanes")) {
        build_evac_lanes(world, sc, seed);
    } else if (name_is(name, "evac_react")) {
        build_evac_react(world, sc, seed);
    } else if (name_is(name, "evac_smoke")) {
        build_evac_smoke(world, sc, seed);
    } else if (name_is(name, "evac_terrain")) {
        build_evac_terrain(world, sc, seed);
    } else if (name_is(name, "war_ridge")) {
        build_war_ridge(world, sc, seed);
    } else if (name_is(name, "war_king")) {
        build_war_king(world, sc, seed);
    } else if (name_is(name, "war_cannae")) {
        build_war_cannae(world, sc, seed);
    } else if (name_is(name, "war_shukai")) {
        build_war_shukai(world, sc, seed);
    } else {
        fprintf(stderr, "Unknown scenario '%s'\n", name);
        free(sc);
        return NULL;
    }
    if (!sc->title[0]) set_copy(sc, name, name);
    Swarm *swarm = world_swarm(world);
    for (size_t i = 0; i < swarm->count; ++i) {
        if (swarm->r[i] * 2.0f > CELL_DIM) {
            fprintf(stderr, "Agent %zu radius %.1f exceeds CELL_DIM\n", i, swarm->r[i]);
            free(sc);
            return NULL;
        }
    }
    return sc;
}

void scenario_free(Scenario *scenario) {
    if (!scenario) return;
    free(scenario->exit_step);
    free(scenario);
}

const char *scenario_name(const Scenario *scenario) {
    return scenario ? scenario->name : "";
}

static float lane_order(const World *w, const int *labels, int mob_a, int mob_b, float x0, float x1) {
    const Swarm *s = world_swarm((World *)w);
    float sum = 0.0f;
    int used = 0;
    for (size_t i = 0; i < s->count; ++i) {
        int li = labels[i];
        if (li != mob_a && li != mob_b) continue;
        if (s->x[i] < x0 || s->x[i] > x1) continue;
        int same = 0;
        int tot = 0;
        for (size_t j = 0; j < s->count; ++j) {
            if (i == j) continue;
            int lj = labels[j];
            if (lj != mob_a && lj != mob_b) continue;
            float dx = s->x[j] - s->x[i];
            float dy = s->y[j] - s->y[i];
            if (fabsf(dy) > LANE_BAND_Y || fabsf(dx) > LANE_BAND_X) continue;
            tot++;
            if (lj == li) same++;
        }
        if (tot == 0) continue;
        sum += (float)same / (float)tot;
        used++;
    }
    if (used < 10) return -1.0f;
    return sum / (float)used;
}

/* Order parameter while the two mobs still share an x interval, plus a
   baseline that shuffles those same direction labels and repeats the measure. */
static int measure_lanes(const Scenario *sc, World *w, float *order, float *baseline) {
    if (sc->lane_a == MOB_NONE || sc->lane_b == MOB_NONE) return 0;
    Swarm *s = world_swarm(w);
    if (s->count == 0 || s->count > 4096) return 0;
    int labels[4096];
    int idx[4096];
    int nlab = 0;
    float ax0 = 1.0e9f, ax1 = -1.0e9f, bx0 = 1.0e9f, bx1 = -1.0e9f;
    int na = 0, nb = 0;
    for (size_t i = 0; i < s->count; ++i) {
        labels[i] = world_agent_mob(w, i);
        if (labels[i] == sc->lane_a) {
            if (s->x[i] < ax0) ax0 = s->x[i];
            if (s->x[i] > ax1) ax1 = s->x[i];
        } else if (labels[i] == sc->lane_b) {
            if (s->x[i] < bx0) bx0 = s->x[i];
            if (s->x[i] > bx1) bx1 = s->x[i];
        }
    }
    float x0 = ax0 > bx0 ? ax0 : bx0;
    float x1 = ax1 < bx1 ? ax1 : bx1;
    if (x1 - x0 < 36.0f) return 0;
    for (size_t i = 0; i < s->count; ++i) {
        if (s->x[i] < x0 || s->x[i] > x1) continue;
        if (labels[i] == sc->lane_a) na++;
        else if (labels[i] == sc->lane_b) nb++;
        else continue;
        idx[nlab++] = (int)i;
    }
    if (na < 8 || nb < 8) return 0;
    float ord = lane_order(w, labels, sc->lane_a, sc->lane_b, x0, x1);
    if (ord < 0.0f) return 0;
    float base_sum = 0.0f;
    int base_n = 0;
    int shuffled[4096];
    int bag[4096];
    for (int trial = 0; trial < 4; ++trial) {
        for (int i = 0; i < nlab; ++i) bag[i] = labels[idx[i]];
        uint32_t rng = 0xC0FFEEu ^ (uint32_t)(trial * 997 + 1);
        for (int i = nlab - 1; i > 0; --i) {
            int j = (int)(xorshift32_u32(&rng) % (uint32_t)(i + 1));
            int tmp = bag[i];
            bag[i] = bag[j];
            bag[j] = tmp;
        }
        for (size_t i = 0; i < s->count; ++i) shuffled[i] = labels[i];
        for (int i = 0; i < nlab; ++i) shuffled[idx[i]] = bag[i];
        float b = lane_order(w, shuffled, sc->lane_a, sc->lane_b, x0, x1);
        if (b < 0.0f) continue;
        base_sum += b;
        base_n++;
    }
    if (base_n == 0) return 0;
    *order = ord;
    *baseline = base_sum / (float)base_n;
    return 1;
}

static void exit_percentiles(const Scenario *sc, int *t50, int *t90) {
    *t50 = -1;
    *t90 = -1;
    if (!sc->exit_step || sc->exit_cap <= 0) return;
    int need50 = (int)(0.5f * (float)(sc->crowd0 > 0 ? sc->crowd0 : 1));
    int need90 = (int)(0.9f * (float)(sc->crowd0 > 0 ? sc->crowd0 : 1));
    int *tmp = malloc(sizeof(int) * (size_t)sc->exit_cap);
    if (!tmp) return;
    int n = 0;
    for (int i = 0; i < sc->exit_cap; ++i) if (sc->exit_step[i] >= 0) tmp[n++] = sc->exit_step[i];
    for (int i = 1; i < n; ++i) {
        int v = tmp[i];
        int j = i;
        while (j > 0 && tmp[j - 1] > v) { tmp[j] = tmp[j - 1]; j--; }
        tmp[j] = v;
    }
    if (n >= need50 && need50 > 0) *t50 = tmp[need50 - 1];
    if (n >= need90 && need90 > 0) *t90 = tmp[need90 - 1];
    free(tmp);
}

void scenario_after_step(Scenario *sc, World *w, int step) {
    if (!sc || !w) return;
    if (sc->lane_a != MOB_NONE) {
        float order = 0.0f;
        float baseline = 0.0f;
        sc->cur_valid = measure_lanes(sc, w, &order, &baseline);
        if (!sc->cur_valid) {
            sc->cur_order = 0.0f;
            sc->cur_base = 0.0f;
            sc->cur_gap = 0.0f;
        } else {
            sc->cur_order = order;
            sc->cur_base = baseline;
            sc->cur_gap = order - baseline;
            sc->lane_order_sum += order;
            sc->lane_base_sum += baseline;
            sc->lane_samples++;
            if (sc->cur_gap > sc->best_gap) {
                sc->best_gap = sc->cur_gap;
                sc->best_order = order;
                sc->best_base = baseline;
                sc->best_step = step;
            }
        }
    }
    step_metrics(sc, w, step);
}

void scenario_csv_header(const Scenario *sc, FILE *fp) {
    if (!fp || !sc) return;
    fprintf(fp, "step,agents,nan,wall_crossings,overlap_peak\n");
}

void scenario_csv_row(Scenario *sc, World *w, int step, FILE *fp) {
    if (!fp || !sc || !w) return;
    Swarm *s = world_swarm(w);
    fprintf(fp, "%d,%zu,%u,%u,%.5f\n",
            step, s->count, world_nan_events(w), world_wall_crossings(w), world_overlap_peak(w));
}

void scenario_report(const Scenario *sc, const World *w, FILE *fp) {
    if (!fp || !sc || !w) return;
    uint64_t hash = world_state_hash(w);
    if (strcmp(sc->name, "evac_fis") == 0) {
        int t50 = -1, t90 = -1;
        exit_percentiles(sc, &t50, &t90);
        fprintf(fp,
                "RESULT evac_fis v0_ms=%.2f n=%d exited=%d t50_s=%.2f t90_s=%.2f clog=%d peak_N=%.1f fallen=%u crossings=%u nan=%u hash=%llu\n",
                env_float("SWARM_V0_MS", 1.5f), sc->crowd0, sc->exited,
                t50 < 0 ? -1.0 : t50 * 0.01, t90 < 0 ? -1.0 : t90 * 0.01,
                sc->clog_events, world_pressure_peak(w), world_fallen_count(w),
                world_wall_crossings(w), world_nan_events(w), (unsigned long long)hash);
    } else if (strcmp(sc->name, "evac_lanes") == 0) {
        float mean_o = sc->lane_samples ? (float)(sc->lane_order_sum / sc->lane_samples) : 0.0f;
        float mean_b = sc->lane_samples ? (float)(sc->lane_base_sum / sc->lane_samples) : 0.0f;
        float mean_v = sc->speed_n ? (float)(sc->speed_sum / sc->speed_n) : 0.0f;
        int forms = mean_o >= mean_b + 0.12f && sc->best_order >= 0.65f;
        fprintf(fp,
                "RESULT evac_lanes ttc=%d keep_right=0 best_order=%.4f mean_order=%.4f mean_base=%.4f gap=%.4f flow_ms=%.3f forms=%d crossings=%u nan=%u hash=%llu\n",
                env_int("SWARM_TTC", 1), sc->best_order, mean_o, mean_b, mean_o - mean_b,
                mean_v, forms, world_wall_crossings(w), world_nan_events(w), (unsigned long long)hash);
    } else if (strcmp(sc->name, "evac_react") == 0) {
        int t50 = -1, t90 = -1;
        exit_percentiles(sc, &t50, &t90);
        fprintf(fp,
                "RESULT evac_react social_proof=%d n=%d exited=%d pre_evac_left=%u t50_s=%.2f t90_s=%.2f peak_N=%.1f crossings=%u nan=%u hash=%llu\n",
                env_int("SWARM_SOCIAL_PROOF", 1), sc->crowd0, sc->exited, world_pre_evac_count(w),
                t50 < 0 ? -1.0 : t50 * 0.01, t90 < 0 ? -1.0 : t90 * 0.01,
                world_pressure_peak(w), world_wall_crossings(w), world_nan_events(w),
                (unsigned long long)hash);
    } else if (strcmp(sc->name, "evac_smoke") == 0) {
        int t50 = -1, t90 = -1;
        exit_percentiles(sc, &t50, &t90);
        fprintf(fp,
                "RESULT evac_smoke reroute=%d n=%d exited=%d east=%d south=%d t50_s=%.2f t90_s=%.2f mean_panic=%.2f group_spread_m=%.2f crossings=%u nan=%u hash=%llu\n",
                env_int("SWARM_REROUTE", 1), sc->crowd0, sc->exited, sc->door_a, sc->door_b,
                t50 < 0 ? -1.0 : t50 * 0.01, t90 < 0 ? -1.0 : t90 * 0.01,
                world_mean_panic(w), world_group_mean_spread_m(w),
                world_wall_crossings(w), world_nan_events(w), (unsigned long long)hash);
    } else if (strcmp(sc->name, "evac_terrain") == 0) {
        int los_blocked = !world_terrain_los_clear(w, 460.0f, 296.0f, 1.65f, 628.0f, 296.0f, 1.65f);
        fprintf(fp,
                "RESULT evac_terrain v0_ms=%.2f n=%d reached=%d cliff_falls=%u fallen=%u ridge_los_blocked=%d crossings=%u nan=%u hash=%llu\n",
                env_float("SWARM_V0_MS", 1.5f), sc->crowd0, sc->exited,
                world_cliff_falls(w), world_fallen_count(w), los_blocked,
                world_wall_crossings(w), world_nan_events(w), (unsigned long long)hash);
    } else if (strcmp(sc->name, "war_ridge") == 0) {
        int b_act = 0, b_rt = 0, b_dead = 0;
        int r_act = 0, r_rt = 0, r_dead = 0;
        world_faction_stats(w, 1, &b_act, &b_rt, &b_dead);
        world_faction_stats(w, 2, &r_act, &r_rt, &r_dead);
        fprintf(fp,
                "RESULT war_ridge flank=%d blue_active=%d blue_routing=%d blue_dead=%d red_active=%d red_routing=%d red_dead=%d crossings=%u nan=%u hash=%llu\n",
                env_int("SWARM_FLANK", 1), b_act, b_rt, b_dead, r_act, r_rt, r_dead,
                world_wall_crossings(w), world_nan_events(w), (unsigned long long)hash);
    } else if (strcmp(sc->name, "war_king") == 0) {
        int b_act = 0, b_rt = 0, b_dead = 0;
        int r_act = 0, r_rt = 0, r_dead = 0;
        world_faction_stats(w, 1, &b_act, &b_rt, &b_dead);
        world_faction_stats(w, 2, &r_act, &r_rt, &r_dead);
        fprintf(fp,
                "RESULT war_king wedge=%d king_captured=%d king_cap=%.2f blue_ldr=%d red_ldr=%d blue_active=%d blue_routing=%d blue_dead=%d red_active=%d red_routing=%d red_dead=%d crossings=%u nan=%u hash=%llu\n",
                env_int("SWARM_WEDGE", 1), world_king_captured(w, 1), world_king_capture(w, 1),
                world_leaders_alive(w, 1), world_leaders_alive(w, 2),
                b_act, b_rt, b_dead, r_act, r_rt, r_dead,
                world_wall_crossings(w), world_nan_events(w), (unsigned long long)hash);
    } else if (strcmp(sc->name, "war_cannae") == 0 || strcmp(sc->name, "war_shukai") == 0) {
        int b_act = 0, b_rt = 0, b_dead = 0;
        int r_act = 0, r_rt = 0, r_dead = 0;
        world_faction_stats(w, 1, &b_act, &b_rt, &b_dead);
        world_faction_stats(w, 2, &r_act, &r_rt, &r_dead);
        int kcap = world_king_captured(w, 1) ? 1 : (world_king_captured(w, 2) ? 2 : 0);
        fprintf(fp,
                "RESULT %s n=%zu king_captured=%d blue_active=%d blue_routing=%d blue_dead=%d red_active=%d red_routing=%d red_dead=%d crossings=%u nan=%u hash=%llu\n",
                sc->name, world_swarm((World *)w)->count, kcap,
                b_act, b_rt, b_dead, r_act, r_rt, r_dead,
                world_wall_crossings(w), world_nan_events(w), (unsigned long long)hash);
    } else {
        fprintf(fp, "RESULT %s agents=%zu nan=%u crossings=%u overlap_peak=%.5f escapes=%u hash=%llu\n",
                sc->name, world_swarm((World *)w)->count, world_nan_events(w),
                world_wall_crossings(w), world_overlap_peak(w), world_escapes(w),
                (unsigned long long)hash);
    }
}

static void set_copy(Scenario *sc, const char *title, const char *caption) {
    snprintf(sc->title, sizeof(sc->title), "%s", title);
    snprintf(sc->caption, sizeof(sc->caption), "%s", caption);
}

static void build_evac_fis(World *w, Scenario *sc, uint32_t seed) {
    world_set_gravity(w, 0.0f);
    float S = 25.0f; /* 25 px = 1 meter */
    float v0_ms = env_float("SWARM_V0_MS", 1.5f);
    int n = env_int("SWARM_N", 100);
    float crush_n = env_float("SWARM_CRUSH_N", 2400.0f);
    float door_m = env_float("SWARM_DOOR_M", 1.12f);
    float half_door = 0.5f * door_m * S;

    char title[80];
    snprintf(title, sizeof(title), "Phase 1 FIS  (v0 = %.1f m/s)", v0_ms);
    set_copy(sc, title,
             "Metric Helbing contacts + friction: pushing harder arches and clogs the 1.1 m exit.");

    /* 20 m x 17.6 m room with a single metric doorway on the right wall (x = 590) */
    world_add_wall(w, 90.0f, 80.0f, 590.0f, 80.0f);
    world_add_wall(w, 90.0f, 80.0f, 90.0f, 520.0f);
    world_add_wall(w, 90.0f, 520.0f, 590.0f, 520.0f);
    world_add_wall(w, 590.0f, 80.0f, 590.0f, 300.0f - half_door);
    world_add_wall(w, 590.0f, 300.0f + half_door, 590.0f, 520.0f);

    /* Metric evacuation physics: 6 substeps (dt = 0.00167 s), Helbing SI stiffness + friction */
    world_set_evac_physics(w, 1, 6, S);
    world_set_contact(w, 1.2e5f, 2400.0f, 0.65f, 2.4e5f);
    world_set_wall_social(w, 350.0f, 0.06f);
    world_set_crush_limits(w, crush_n, 1.5f);

    /* A/m = 10 m/s^2, B = 0.08 m, r in [0.22, 0.28] m, mass in [52, 92] kg */
    MobParams p = params_of(v0_ms * S, 0.5f, 0.22f * S, 0.28f * S,
                            10.0f * S, 0.08f * S, 0.0f, 1.0f, 0.0f, 0x2B3A67u);
    MobId id = mob_create(w, p);
    size_t got = mob_spawn_rect(w, id, (size_t)n, region_rect(120.0f, 110.0f, 430.0f, 380.0f), seed);
    mob_assign_masses(w, id, 52.0f, 92.0f);
    mob_set_goal(w, id, vec2(740.0f, 300.0f));
    mob_set_approach(w, id, 0.0f, 0.0f);
    mob_set_keep_right(w, id, 0.0f);
    sc->crowd0 = (int)got;
    sc->last_exit = 0;
    sc->clog_arm = 1;
}

static void build_evac_lanes(World *w, Scenario *sc, uint32_t seed) {
    world_set_gravity(w, 0.0f);
    float S = 25.0f; /* 25 px = 1 m */
    int use_ttc = env_int("SWARM_TTC", 1);
    int each = env_int("SWARM_LANE_N", 55);
    if (each < 10) each = 10;

    if (use_ttc) {
        set_copy(sc, "Phase 2 TTC Counterflow  (keep_right = 0)",
                 "Anticipatory time-to-collision avoidance self-organizes opposing lanes.");
    } else {
        set_copy(sc, "Baseline Reactive Counterflow  (TTC = OFF)",
                 "Distance-only repulsion stalls head-on without predictive sidestepping.");
    }

    /* 28 m x 5.2 m corridor */
    world_add_wall(w, 40.0f, 235.0f, 760.0f, 235.0f);
    world_add_wall(w, 40.0f, 365.0f, 760.0f, 365.0f);

    world_set_evac_physics(w, 1, 4, S);
    world_set_contact(w, 1.0e5f, 2200.0f, 0.35f, 1.2e5f);
    world_set_wall_social(w, 350.0f, 0.08f);
    world_set_fov(w, 100.0f, 1);
    if (use_ttc) {
        world_set_ttc(w, 1, 4.5f, 3.0f, 3.5f);
    }

    /* Calm personal space: light short-range social force + TTC predictive avoidance */
    MobParams east = params_of(1.35f * S, 0.5f, 0.21f * S, 0.25f * S,
                               use_ttc ? 3.0f * S : 10.0f * S, 0.08f * S,
                               0.0f, 1.0f, 0.0f, 0xD1495Bu);
    MobParams west = params_of(1.35f * S, 0.5f, 0.21f * S, 0.25f * S,
                               use_ttc ? 3.0f * S : 10.0f * S, 0.08f * S,
                               0.0f, 1.0f, 0.0f, 0x2B59C3u);
    MobId a = mob_create(w, east);
    MobId b = mob_create(w, west);
    Region box = region_rect(75.0f, 248.0f, 650.0f, 104.0f);
    mob_spawn_rect(w, a, (size_t)each, box, seed);
    mob_spawn_rect(w, b, (size_t)each, box, seed + 29u);
    mob_assign_heterogeneous(w, a, 1.15f * S, 1.50f * S, 0.0f, 0.0f, seed + 101u);
    mob_assign_heterogeneous(w, b, 1.15f * S, 1.50f * S, 0.0f, 0.0f, seed + 202u);

    mob_set_heading(w, a, vec2(1.0f, 0.0f));
    mob_set_heading(w, b, vec2(-1.0f, 0.0f));
    mob_set_keep_right(w, a, 0.0f);
    mob_set_keep_right(w, b, 0.0f);
    sc->lane_a = a;
    sc->lane_b = b;
}

static void build_evac_react(World *w, Scenario *sc, uint32_t seed) {
    world_set_gravity(w, 0.0f);
    float S = 25.0f;
    int sp = env_int("SWARM_SOCIAL_PROOF", 1);
    int n = env_int("SWARM_N", 100);

    if (sp) {
        set_copy(sc, "Phase 2 Social-Proof Pre-Evacuation Wave",
                 "Grey = waiting; seeing nearby movers accelerates reaction and starts a wave.");
    } else {
        set_copy(sc, "Independent Pre-Evacuation Delays  (No Social Proof)",
                 "Each person waits for their own timer regardless of nearby evacuees.");
    }

    /* 20 m x 17.6 m hall with an interior partition wall (tests FOV wall occlusion) */
    world_add_wall(w, 90.0f, 80.0f, 590.0f, 80.0f);
    world_add_wall(w, 90.0f, 80.0f, 90.0f, 520.0f);
    world_add_wall(w, 90.0f, 520.0f, 590.0f, 520.0f);
    world_add_wall(w, 590.0f, 80.0f, 590.0f, 282.0f);
    world_add_wall(w, 590.0f, 318.0f, 590.0f, 520.0f);
    /* Interior partial divider */
    world_add_wall(w, 330.0f, 80.0f, 330.0f, 260.0f);
    world_add_wall(w, 330.0f, 340.0f, 330.0f, 520.0f);

    world_set_evac_physics(w, 1, 5, S);
    world_set_contact(w, 1.1e5f, 2400.0f, 0.50f, 2.0e5f);
    world_set_wall_social(w, 350.0f, 0.07f);
    world_set_ttc(w, 1, 1.4f, 3.0f, 3.0f);
    world_set_fov(w, 100.0f, 1);
    world_set_social_proof(w, sp, 4.5f, 0.20f, 3.5f);

    MobParams p = params_of(1.5f * S, 0.5f, 0.21f * S, 0.26f * S,
                            5.0f * S, 0.08f * S, 0.0f, 1.0f, 0.0f, 0x2A9D8Fu);
    MobId id = mob_create(w, p);
    /* Front zone (near exit) has some early reactors; back zone has longer initial delays */
    size_t n_front = (size_t)(n / 2);
    size_t n_back = (size_t)n - n_front;
    size_t g1 = mob_spawn_rect(w, id, n_front, region_rect(355.0f, 110.0f, 210.0f, 380.0f), seed);
    size_t g2 = mob_spawn_rect(w, id, n_back, region_rect(115.0f, 110.0f, 190.0f, 380.0f), seed + 19u);
    mob_assign_heterogeneous(w, id, 1.35f * S, 1.85f * S, 1.5f, 11.0f, seed + 55u);

    /* Make 8 early reactors near the right side react immediately (0.2-1.0 s) to seed the wave */
    Swarm *sw = world_swarm(w);
    for (size_t i = 0; i < sw->count && i < 10; ++i) {
        if (sw->x[i] > 440.0f) {
            sw->pre_evac[i] = 0.2f + 0.08f * (float)i;
        }
    }

    mob_set_goal(w, id, vec2(740.0f, 300.0f));
    mob_set_approach(w, id, 0.0f, 0.0f);
    mob_set_keep_right(w, id, 0.0f);
    sc->crowd0 = (int)(g1 + g2);
    sc->last_exit = 0;
    sc->clog_arm = 1;
}

static void build_evac_smoke(World *w, Scenario *sc, uint32_t seed) {
    world_set_gravity(w, 0.0f);
    float S = 25.0f;
    int reroute = env_int("SWARM_REROUTE", 1);
    int n = env_int("SWARM_N", 100);

    if (reroute) {
        set_copy(sc, "Phase 3 Smoke Rerouting + Family Groups",
                 "Fire blocks East exit: panic spreads, families stay linked and reroute South.");
    } else {
        set_copy(sc, "Static Single-Exit Baseline  (No Rerouting)",
                 "Crowd keeps pushing into dense East smoke; Jin visibility slowdown stalls flow.");
    }

    /* 24 m x 17.6 m two-room building: x in [70, 670], y in [70, 510] */
    world_add_wall(w, 70.0f, 70.0f, 670.0f, 70.0f);   /* North */
    world_add_wall(w, 70.0f, 70.0f, 70.0f, 510.0f);   /* West */
    /* South wall with 1.76 m Secondary Exit (x in [248, 292]) */
    world_add_wall(w, 70.0f, 510.0f, 248.0f, 510.0f);
    world_add_wall(w, 292.0f, 510.0f, 670.0f, 510.0f);
    /* East wall with 1.76 m Main Exit (y in [268, 312]) */
    world_add_wall(w, 670.0f, 70.0f, 670.0f, 268.0f);
    world_add_wall(w, 670.0f, 312.0f, 670.0f, 510.0f);
    /* Interior divider wall at x = 370 with two wide doorways */
    world_add_wall(w, 370.0f, 70.0f, 370.0f, 145.0f);
    world_add_wall(w, 370.0f, 205.0f, 370.0f, 355.0f);
    world_add_wall(w, 370.0f, 415.0f, 370.0f, 510.0f);

    world_set_evac_physics(w, 1, 5, S);
    world_set_contact(w, 1.1e5f, 2400.0f, 0.45f, 1.8e5f);
    world_set_wall_social(w, 320.0f, 0.07f);
    world_set_ttc(w, 1, 2.2f, 3.0f, 3.0f);
    world_set_fov(w, 100.0f, 1);
    world_set_panic_contagion(w, 1);
    world_set_dynamic_routing(w, reroute);

    /* Register East (0) and South (1) exits */
    world_clear_exits(w);
    world_add_exit(w, 710.0f, 290.0f, 1.76f);
    world_add_exit(w, 270.0f, 550.0f, 1.76f);

    /* Enable smoke hazard: fire ignites near the East main exit at t = 2.0 s */
    world_enable_smoke(w, 1);
    world_add_fire(w, 628.0f, 276.0f, 2.2f, 2.8f, 2.0f);

    MobParams p = params_of(1.5f * S, 0.5f, 0.21f * S, 0.26f * S,
                            4.5f * S, 0.08f * S, 0.0f, 1.0f, 0.0f, 0x2A9D8Fu);
    MobId id = mob_create(w, p);
    size_t n_west = (size_t)(n / 2);
    size_t n_east = (size_t)n - n_west;
    size_t g1 = mob_spawn_rect(w, id, n_west, region_rect(100.0f, 100.0f, 240.0f, 375.0f), seed);
    size_t g2 = mob_spawn_rect(w, id, n_east, region_rect(400.0f, 100.0f, 210.0f, 375.0f), seed + 23u);
    mob_assign_heterogeneous(w, id, 1.30f * S, 1.75f * S, 0.0f, 0.0f, seed + 61u);
    mob_assign_groups(w, id, 0.60f, 2, 3, seed + 77u);

    /* Everyone initially heads toward the familiar East main exit */
    Swarm *sw = world_swarm(w);
    for (size_t i = 0; i < sw->count; ++i) {
        sw->exit_choice[i] = 0;
        sw->familiarity[i] = 0.65f;
    }

    mob_set_goal(w, id, vec2(710.0f, 290.0f));
    mob_set_approach(w, id, 0.0f, 0.0f);
    mob_set_keep_right(w, id, 0.0f);
    sc->crowd0 = (int)(g1 + g2);
    sc->last_exit = 0;
    sc->clog_arm = 1;
}

static void build_evac_terrain(World *w, Scenario *sc, uint32_t seed) {
    world_set_gravity(w, 0.0f);
    float S = 25.0f;
    float v0_ms = env_float("SWARM_V0_MS", 1.5f);
    int n = env_int("SWARM_N", 120);

    char title[80];
    snprintf(title, sizeof(title), "2.5D Terrain: Slopes & Cliffs  (v0 = %.1f m/s)", v0_ms);
    set_copy(sc, title,
             "4 m plateau cliff with N/S ramps & East ridge: anisotropic routing + cliff-push falls.");

    world_set_evac_physics(w, 1, 5, S);
    world_set_contact(w, 1.1e5f, 2400.0f, 0.45f, 1.8e5f);
    world_set_wall_social(w, 300.0f, 0.07f);
    world_set_ttc(w, 1, 2.0f, 3.0f, 3.0f);
    world_set_fov(w, 100.0f, 1);
    world_enable_terrain(w, 1, 0.65f, 0.85f);

    int fw = world_flow_width();
    int fh = world_flow_height();
    for (int cy = 0; cy < fh; ++cy) {
        for (int cx = 0; cx < fw; ++cx) {
            float z = (cx < 44) ? 4.0f : 0.0f;

            /* North gentle ramp (cy in [15, 22], 4.0 m -> 0.0 m over 32 cells ~ 10.2 m) */
            if (cy >= 15 && cy <= 22) {
                if (cx >= 32 && cx <= 64) {
                    float t = (float)(cx - 32) / 32.0f;
                    z = 4.0f * (1.0f - t);
                } else if (cx < 32) {
                    z = 4.0f;
                } else {
                    z = 0.0f;
                }
            }
            /* South steeper pass (cy in [52, 58], 4.0 m -> 0.0 m over 26 cells ~ 8.3 m) */
            if (cy >= 52 && cy <= 58) {
                if (cx >= 36 && cx <= 62) {
                    float t = (float)(cx - 36) / 26.0f;
                    z = 4.0f * (1.0f - t);
                } else if (cx < 36) {
                    z = 4.0f;
                } else {
                    z = 0.0f;
                }
            }
            /* East valley hill / reverse-slope ridge centered at (68, 37) */
            float dx = (float)(cx - 68);
            float dy = (float)(cy - 37);
            float r2 = dx * dx + dy * dy;
            float hill = 3.2f * expf(-r2 / 95.0f);
            if (cx >= 46 && z + hill > z) z += hill;

            world_set_height(w, cx, cy, z);
        }
    }

    MobParams p = params_of(v0_ms * S, 0.5f, 0.21f * S, 0.26f * S,
                            4.5f * S, 0.08f * S, 0.0f, 1.0f, 0.0f, 0x2A9D8Fu);
    MobId id = mob_create(w, p);
    size_t got = mob_spawn_rect(w, id, (size_t)n, region_rect(140.0f, 110.0f, 200.0f, 380.0f), seed);
    mob_assign_heterogeneous(w, id, v0_ms * 0.88f * S, v0_ms * 1.12f * S, 0.0f, 0.0f, seed + 41u);
    /* Initialize agent z to ground height */
    Swarm *sw = world_swarm(w);
    for (size_t i = 0; i < sw->count; ++i) {
        float zg = 0.0f;
        world_sample_terrain(w, sw->x[i], sw->y[i], &zg, NULL, NULL);
        sw->z[i] = zg;
    }

    mob_set_goal(w, id, vec2(720.0f, 300.0f));
    mob_set_approach(w, id, 0.0f, 0.0f);
    mob_set_keep_right(w, id, 0.0f);
    sc->crowd0 = (int)got;
    sc->last_exit = 0;
}

static void build_war_ridge(World *w, Scenario *sc, uint32_t seed) {
    world_set_gravity(w, 0.0f);
    float S = 25.0f;
    int flank = env_int("SWARM_FLANK", 1);

    if (flank) {
        set_copy(sc, "War Sim Prototype: Hammer & Anvil Flank",
                 "Red pins Blue's ridge shield wall while flankers swing South into Blue's rear.");
    } else {
        set_copy(sc, "War Sim Prototype: Frontal Uphill Assault",
                 "Red charges straight uphill into Blue's ridge shield wall and suffers high-ground rout.");
    }

    world_set_evac_physics(w, 1, 5, S);
    world_set_contact(w, 1.1e5f, 2400.0f, 0.55f, 2.0e5f);
    world_set_wall_social(w, 300.0f, 0.07f);
    world_set_ttc(w, 1, 1.8f, 2.5f, 2.5f);
    world_set_fov(w, 100.0f, 1);
    world_set_panic_contagion(w, 1);
    world_enable_combat(w, 1);
    world_enable_terrain(w, 1, 0.72f, 0.90f);

    /* Central North-South ridge at cx = 56 (x = 448), height 2.1 m, max slope ~0.29 (~16 deg) */
    int fw = world_flow_width();
    int fh = world_flow_height();
    for (int cy = 0; cy < fh; ++cy) {
        for (int cx = 0; cx < fw; ++cx) {
            float dx = (float)(cx - 56);
            float ridge = 2.1f * expf(-(dx * dx) / 380.0f);
            /* North flank rises into a steeper spur; South side tapers into flat open ground */
            if (cy < 10) ridge += 0.9f * (float)(10 - cy) / 10.0f;
            if (cy > 46) ridge *= fmaxf(0.0f, 1.0f - (float)(cy - 46) / 14.0f);
            world_set_height(w, cx, cy, ridge);
        }
    }

    /* Blue Army (Defender, faction 1): 110 heavy shield-wall infantry holding the ridge crest */
    MobParams blue_p = params_of(1.9f * S, 0.45f, 0.23f * S, 0.26f * S,
                                 2.5f * S, 0.06f * S, 0.0f, 1.0f, 0.0f, 0x2B59C3u);
    MobId blue = mob_create(w, blue_p);
    mob_spawn_rect(w, blue, 110, region_rect(444.0f, 165.0f, 105.0f, 230.0f), seed);
    mob_assign_masses(w, blue, 82.0f, 98.0f);
    mob_set_faction(w, blue, 1);
    mob_set_formation(w, blue, vec2(444.0f, 280.0f), 3.14159265f, 16, 0.68f);
    mob_set_retreat(w, blue, vec2(760.0f, 280.0f));

    /* Red Army (Attacker, faction 2): 110 infantry */
    MobParams red_p = params_of(2.35f * S, 0.42f, 0.22f * S, 0.25f * S,
                                2.5f * S, 0.06f * S, 0.0f, 1.0f, 0.0f, 0xD1495Bu);
    if (!flank) {
        MobId red = mob_create(w, red_p);
        mob_spawn_rect(w, red, 110, region_rect(210.0f, 170.0f, 120.0f, 220.0f), seed + 17u);
        mob_assign_masses(w, red, 72.0f, 88.0f);
        mob_set_faction(w, red, 2);
        mob_set_goal(w, red, vec2(455.0f, 280.0f));
        mob_set_approach(w, red, 0.0f, 0.0f);
        mob_set_retreat(w, red, vec2(35.0f, 280.0f));
    } else {
        MobId red_main = mob_create(w, red_p);
        mob_spawn_rect(w, red_main, 60, region_rect(225.0f, 175.0f, 100.0f, 195.0f), seed + 17u);
        mob_assign_masses(w, red_main, 74.0f, 88.0f);
        mob_set_faction(w, red_main, 2);
        mob_set_goal(w, red_main, vec2(442.0f, 270.0f));
        mob_set_approach(w, red_main, 0.0f, 0.0f);
        mob_set_retreat(w, red_main, vec2(35.0f, 270.0f));

        MobParams flank_p = red_p;
        flank_p.v0 = 2.95f * S;
        flank_p.colour = 0xE76F51u;
        MobId red_flank = mob_create(w, flank_p);
        mob_spawn_rect(w, red_flank, 50, region_rect(215.0f, 415.0f, 115.0f, 105.0f), seed + 31u);
        mob_assign_masses(w, red_flank, 72.0f, 86.0f);
        mob_set_faction(w, red_flank, 2);
        Vec2 wps[3] = { vec2(420.0f, 510.0f), vec2(575.0f, 455.0f), vec2(505.0f, 280.0f) };
        mob_set_waypoints(w, red_flank, wps, 3, 0);
        mob_set_approach(w, red_flank, 0.0f, 0.0f);
        mob_set_retreat(w, red_flank, vec2(35.0f, 465.0f));
    }

    /* Initialize soldier elevations & initial facing */
    Swarm *sw = world_swarm(w);
    for (size_t i = 0; i < sw->count; ++i) {
        float zg = 0.0f;
        world_sample_terrain(w, sw->x[i], sw->y[i], &zg, NULL, NULL);
        sw->z[i] = zg;
        sw->theta[i] = (sw->faction[i] == 1) ? 3.14159265f : 0.0f;
    }
    sc->crowd0 = (int)sw->count;
}

static void build_war_king(World *w, Scenario *sc, uint32_t seed) {
    world_set_gravity(w, 0.0f);
    float S = 25.0f;
    int wedge = env_int("SWARM_WEDGE", 1);

    if (wedge) {
        set_copy(sc, "War W1: General Spearhead & King Capture",
                 "Red's General leads a wedge around the ridge to encircle Blue's King and force surrender.");
    } else {
        set_copy(sc, "War W1: Frontal Assault (King Safe)",
                 "Without a flanking spearhead, Blue's General holds the ridge and protects the King.");
    }

    world_set_evac_physics(w, 1, 5, S);
    world_set_contact(w, 1.1e5f, 2400.0f, 0.55f, 2.0e5f);
    world_set_wall_social(w, 300.0f, 0.07f);
    world_set_ttc(w, 1, 1.8f, 2.5f, 2.5f);
    world_set_fov(w, 100.0f, 1);
    world_set_panic_contagion(w, 1);
    world_enable_combat(w, 1);
    world_enable_terrain(w, 1, 0.72f, 0.90f);

    /* Central 2.0 m ridge at cx = 50 (x = 400) + gentle rear command knoll at (76, 34) for Blue's King */
    int fw = world_flow_width();
    int fh = world_flow_height();
    for (int cy = 0; cy < fh; ++cy) {
        for (int cx = 0; cx < fw; ++cx) {
            float dx = (float)(cx - 50);
            float ridge = 2.0f * expf(-(dx * dx) / 360.0f);
            if (cy < 10) ridge += 0.8f * (float)(10 - cy) / 10.0f;
            if (cy > 45) ridge *= fmaxf(0.0f, 1.0f - (float)(cy - 45) / 14.0f);
            float kdx = (float)(cx - 76);
            float kdy = (float)(cy - 34);
            float knoll = 1.2f * expf(-(kdx * kdx + kdy * kdy) / 90.0f);
            world_set_height(w, cx, cy, ridge + knoll);
        }
    }

    /* Blue Front General (ROLE_LEADER) holding the ridge crest behind the shield wall */
    MobParams blue_ldr_p = params_of(1.85f * S, 0.45f, 0.28f * S, 0.28f * S,
                                     2.0f * S, 0.06f * S, 0.0f, 1.0f, 0.0f, 0x1D4ED8u);
    MobId blue_ldr_mob = mob_create(w, blue_ldr_p);
    world_place_in_mob(w, blue_ldr_mob, 0.28f * S, 452.0f, 268.0f);
    int blue_ldr = first_agent(w, blue_ldr_mob);
    mob_set_faction(w, blue_ldr_mob, 1);
    if (blue_ldr >= 0) world_set_agent_role(w, (size_t)blue_ldr, ROLE_LEADER, 320.0f, 115.0f, 0.28f * S);
    mob_set_goal(w, blue_ldr_mob, vec2(452.0f, 268.0f));
    mob_set_approach(w, blue_ldr_mob, 6.0f, 22.0f);
    mob_set_retreat(w, blue_ldr_mob, vec2(760.0f, 268.0f));

    /* Blue Shield Wall (95 heavy infantry, FORM_LINE anchored 1.95 m ahead of Blue Front General) */
    MobParams blue_p = params_of(1.9f * S, 0.45f, 0.23f * S, 0.26f * S,
                                 2.5f * S, 0.06f * S, 0.0f, 1.0f, 0.0f, 0x2B59C3u);
    MobId blue = mob_create(w, blue_p);
    mob_spawn_rect(w, blue, 95, region_rect(400.0f, 155.0f, 95.0f, 225.0f), seed);
    mob_assign_masses(w, blue, 82.0f, 96.0f);
    mob_set_faction(w, blue, 1);
    mob_set_formation(w, blue, vec2(403.0f, 268.0f), 3.14159265f, 15, 0.68f);
    mob_set_formation_shape(w, blue, FORM_LINE, blue_ldr, 1.95f);
    mob_set_retreat(w, blue, vec2(760.0f, 268.0f));

    /* Blue King (ROLE_KING) on rear command knoll + 16-man Royal Guard FORM_RING */
    MobParams king_p = params_of(1.65f * S, 0.45f, 0.30f * S, 0.30f * S,
                                 2.0f * S, 0.06f * S, 0.0f, 1.0f, 0.0f, 0x1E3A8Au);
    MobId king_mob = mob_create(w, king_p);
    world_place_in_mob(w, king_mob, 0.30f * S, 608.0f, 272.0f);
    int blue_king = first_agent(w, king_mob);
    mob_set_faction(w, king_mob, 1);
    if (blue_king >= 0) world_set_agent_role(w, (size_t)blue_king, ROLE_KING, 220.0f, 92.0f, 0.30f * S);
    mob_set_goal(w, king_mob, vec2(608.0f, 272.0f));
    mob_set_approach(w, king_mob, 8.0f, 28.0f);
    mob_set_retreat(w, king_mob, vec2(735.0f, 165.0f));

    MobParams guard_p = params_of(2.05f * S, 0.42f, 0.24f * S, 0.26f * S,
                                  2.4f * S, 0.06f * S, 0.0f, 1.0f, 0.0f, 0x3B82F6u);
    MobId guard = mob_create(w, guard_p);
    mob_spawn_disc(w, guard, 16, region_disc(608.0f, 272.0f, 52.0f), seed + 9u);
    mob_assign_masses(w, guard, 88.0f, 102.0f);
    mob_set_faction(w, guard, 1);
    mob_set_formation(w, guard, vec2(608.0f, 272.0f), 3.14159265f, 10, 0.72f);
    mob_set_formation_shape(w, guard, FORM_RING, blue_king, 0.0f);
    mob_set_retreat(w, guard, vec2(760.0f, 200.0f));

    /* Red Army (Attacker) */
    MobParams red_p = params_of(2.35f * S, 0.42f, 0.22f * S, 0.25f * S,
                                2.5f * S, 0.06f * S, 0.0f, 1.0f, 0.0f, 0xD1495Bu);
    if (!wedge) {
        MobId red = mob_create(w, red_p);
        mob_spawn_rect(w, red, 105, region_rect(145.0f, 160.0f, 125.0f, 220.0f), seed + 17u);
        mob_assign_masses(w, red, 72.0f, 88.0f);
        mob_set_faction(w, red, 2);
        mob_set_goal(w, red, vec2(455.0f, 268.0f));
        mob_set_approach(w, red, 26.0f, 55.0f);
        mob_set_retreat(w, red, vec2(35.0f, 268.0f));
    } else {
        /* Pinning force on the ridge front */
        MobId red_main = mob_create(w, red_p);
        mob_spawn_rect(w, red_main, 60, region_rect(175.0f, 165.0f, 105.0f, 200.0f), seed + 17u);
        mob_assign_masses(w, red_main, 74.0f, 88.0f);
        mob_set_faction(w, red_main, 2);
        mob_set_goal(w, red_main, vec2(445.0f, 265.0f));
        mob_set_approach(w, red_main, 26.0f, 55.0f);
        mob_set_retreat(w, red_main, vec2(35.0f, 265.0f));

        /* Red Spearhead General (ROLE_LEADER) paced at 2.45 m/s so his 3.25 m/s wedge stays tightly around him */
        MobParams gen_p = red_p;
        gen_p.v0 = 2.45f * S;
        gen_p.colour = 0xEA580Cu;
        MobId red_gen_mob = mob_create(w, gen_p);
        world_place_in_mob(w, red_gen_mob, 0.30f * S, 265.0f, 455.0f);
        int red_gen = first_agent(w, red_gen_mob);
        mob_set_faction(w, red_gen_mob, 2);
        if (red_gen >= 0) world_set_agent_role(w, (size_t)red_gen, ROLE_LEADER, 450.0f, 125.0f, 0.30f * S);
        Vec2 gen_wps[3] = { vec2(420.0f, 525.0f), vec2(615.0f, 480.0f), vec2(608.0f, 272.0f) };
        mob_set_waypoints(w, red_gen_mob, gen_wps, 3, 0);
        mob_set_target_king(w, red_gen_mob, 1);
        mob_set_approach(w, red_gen_mob, 10.0f, 24.0f);
        mob_set_retreat(w, red_gen_mob, vec2(35.0f, 470.0f));

        MobParams wedge_p = red_p;
        wedge_p.v0 = 3.25f * S;
        wedge_p.colour = 0xE76F51u;
        MobId red_wedge = mob_create(w, wedge_p);
        mob_spawn_rect(w, red_wedge, 58, region_rect(155.0f, 405.0f, 115.0f, 110.0f), seed + 31u);
        mob_assign_masses(w, red_wedge, 78.0f, 94.0f);
        mob_set_faction(w, red_wedge, 2);
        mob_set_formation(w, red_wedge, vec2(265.0f, 455.0f), 0.0f, 10, 0.68f);
        mob_set_formation_shape(w, red_wedge, FORM_WEDGE, red_gen, 1.3f);
        mob_set_target_king(w, red_wedge, 1);
        mob_set_approach(w, red_wedge, 12.0f, 28.0f);
        mob_set_retreat(w, red_wedge, vec2(35.0f, 470.0f));
    }

    Swarm *sw = world_swarm(w);
    for (size_t i = 0; i < sw->count; ++i) {
        float zg = 0.0f;
        world_sample_terrain(w, sw->x[i], sw->y[i], &zg, NULL, NULL);
        sw->z[i] = zg;
        sw->theta[i] = (sw->faction[i] == 1) ? 3.14159265f : 0.0f;
    }
    sc->crowd0 = (int)sw->count;
}

static void build_war_cannae(World *w, Scenario *sc, uint32_t seed) {
    world_set_gravity(w, 0.0f);
    int total_n = env_int("SWARM_N", 2000);
    if (total_n < 200) total_n = 200;
    float S = (total_n > 3000) ? 8.5f : 11.5f; /* 800x600 = 70x52 m (2k) or 94x70 m (5k) */

    char title[80];
    snprintf(title, sizeof(title), "War W2: Battle of Cannae (%d Soldiers)", total_n);
    set_copy(sc, title,
             "Hannibal's Blue wings envelop Rome's dense Red center and close the rear pincer.");

    world_set_evac_physics(w, 1, 3, S);
    world_set_contact(w, 1.1e5f, 2400.0f, 0.55f, 2.0e5f);
    world_set_wall_social(w, 300.0f, 0.07f);
    world_set_ttc(w, 1, 1.4f, 2.5f, 2.2f);
    world_set_fov(w, 100.0f, 1);
    world_set_panic_contagion(w, 1);
    world_enable_combat(w, 1);
    world_enable_terrain(w, 1, 0.72f, 0.90f);

    /* Shallow valley plain with gentle 1.3 m rises on North & South flanks */
    int fw = world_flow_width();
    int fh = world_flow_height();
    for (int cy = 0; cy < fh; ++cy) {
        for (int cx = 0; cx < fw; ++cx) {
            float dy = ((float)cy - 37.5f) / 37.5f;
            float z = 1.35f * dy * dy;
            world_set_height(w, cx, cy, z);
        }
    }

    int half = total_n / 2;
    int rome_n = half - 25;
    int carth_center = (int)(half * 0.42f);
    int carth_wing = (half - carth_center - 2) / 2;

    /* Red (Rome): dense deep center legion advancing East + Consul (ROLE_KING) with Praetorian ring */
    MobParams rome_p = params_of(2.35f * S, 0.45f, 0.22f * S, 0.24f * S,
                                 2.2f * S, 0.06f * S, 0.0f, 1.0f, 0.0f, 0xD1495Bu);
    MobId rome = mob_create(w, rome_p);
    mob_spawn_rect(w, rome, (size_t)rome_n, region_rect(125.0f, 185.0f, 205.0f, 230.0f), seed + 11u);
    mob_assign_masses(w, rome, 76.0f, 90.0f);
    mob_set_faction(w, rome, 2);
    mob_set_goal(w, rome, vec2(495.0f, 300.0f));
    mob_set_approach(w, rome, 32.0f, 80.0f);
    mob_set_retreat(w, rome, vec2(35.0f, 300.0f));

    MobParams consul_p = rome_p;
    consul_p.v0 = 1.8f * S;
    consul_p.colour = 0x991B1Bu;
    MobId consul_mob = mob_create(w, consul_p);
    world_place_in_mob(w, consul_mob, 0.30f * S, 118.0f, 300.0f);
    int consul = first_agent(w, consul_mob);
    mob_set_faction(w, consul_mob, 2);
    if (consul >= 0) world_set_agent_role(w, (size_t)consul, ROLE_KING, 260.0f, 95.0f, 0.30f * S);
    mob_set_goal(w, consul_mob, vec2(250.0f, 300.0f));
    mob_set_approach(w, consul_mob, 12.0f, 32.0f);
    mob_set_retreat(w, consul_mob, vec2(40.0f, 300.0f));

    MobParams praet_p = rome_p;
    praet_p.colour = 0xEF4444u;
    MobId praet = mob_create(w, praet_p);
    mob_spawn_disc(w, praet, 24, region_disc(118.0f, 300.0f, 34.0f), seed + 19u);
    mob_assign_masses(w, praet, 86.0f, 98.0f);
    mob_set_faction(w, praet, 2);
    mob_set_formation(w, praet, vec2(118.0f, 300.0f), 0.0f, 12, 0.68f);
    mob_set_formation_shape(w, praet, FORM_RING, consul, 0.0f);
    mob_set_retreat(w, praet, vec2(35.0f, 300.0f));

    /* Blue (Carthage): yielding center line + North & South African heavy pincer wings */
    MobParams blue_p = params_of(2.1f * S, 0.45f, 0.22f * S, 0.24f * S,
                                 2.2f * S, 0.06f * S, 0.0f, 1.0f, 0.0f, 0x2B59C3u);
    MobId c_mid = mob_create(w, blue_p);
    mob_spawn_rect(w, c_mid, (size_t)carth_center, region_rect(445.0f, 200.0f, 120.0f, 200.0f), seed + 31u);
    mob_assign_masses(w, c_mid, 76.0f, 90.0f);
    mob_set_faction(w, c_mid, 1);
    mob_set_formation(w, c_mid, vec2(455.0f, 300.0f), 3.14159265f, 32, 0.64f);
    mob_set_formation_flex(w, c_mid, 4.2f);
    mob_set_tactical_ai(w, c_mid, AI_HOLD_COUNTER);
    mob_set_retreat(w, c_mid, vec2(760.0f, 300.0f));

    /* North Pincer Wing + General */
    MobParams wing_p = blue_p;
    wing_p.v0 = 2.95f * S;
    wing_p.colour = 0x1D4ED8u;
    MobId n_gen_mob = mob_create(w, wing_p);
    world_place_in_mob(w, n_gen_mob, 0.30f * S, 465.0f, 125.0f);
    int n_gen = first_agent(w, n_gen_mob);
    mob_set_faction(w, n_gen_mob, 1);
    if (n_gen >= 0) world_set_agent_role(w, (size_t)n_gen, ROLE_LEADER, 420.0f, 120.0f, 0.30f * S);
    Vec2 n_wps[3] = { vec2(320.0f, 110.0f), vec2(215.0f, 185.0f), vec2(290.0f, 295.0f) };
    mob_set_waypoints(w, n_gen_mob, n_wps, 3, 0);
    mob_set_target_king(w, n_gen_mob, 2);
    mob_set_approach(w, n_gen_mob, 14.0f, 35.0f);
    mob_set_retreat(w, n_gen_mob, vec2(760.0f, 120.0f));

    MobId n_wing = mob_create(w, wing_p);
    mob_spawn_rect(w, n_wing, (size_t)carth_wing, region_rect(470.0f, 70.0f, 165.0f, 115.0f), seed + 41u);
    mob_assign_masses(w, n_wing, 82.0f, 96.0f);
    mob_set_faction(w, n_wing, 1);
    mob_set_waypoints(w, n_wing, n_wps, 3, 0);
    mob_set_target_king(w, n_wing, 2);
    mob_set_approach(w, n_wing, 26.0f, 65.0f);
    mob_set_retreat(w, n_wing, vec2(760.0f, 120.0f));

    /* South Pincer Wing + General */
    MobId s_gen_mob = mob_create(w, wing_p);
    world_place_in_mob(w, s_gen_mob, 0.30f * S, 465.0f, 475.0f);
    int s_gen = first_agent(w, s_gen_mob);
    mob_set_faction(w, s_gen_mob, 1);
    if (s_gen >= 0) world_set_agent_role(w, (size_t)s_gen, ROLE_LEADER, 420.0f, 120.0f, 0.30f * S);
    Vec2 s_wps[3] = { vec2(320.0f, 490.0f), vec2(215.0f, 415.0f), vec2(290.0f, 305.0f) };
    mob_set_waypoints(w, s_gen_mob, s_wps, 3, 0);
    mob_set_target_king(w, s_gen_mob, 2);
    mob_set_approach(w, s_gen_mob, 14.0f, 35.0f);
    mob_set_retreat(w, s_gen_mob, vec2(760.0f, 480.0f));

    MobId s_wing = mob_create(w, wing_p);
    mob_spawn_rect(w, s_wing, (size_t)carth_wing, region_rect(470.0f, 415.0f, 165.0f, 115.0f), seed + 53u);
    mob_assign_masses(w, s_wing, 82.0f, 96.0f);
    mob_set_faction(w, s_wing, 1);
    mob_set_waypoints(w, s_wing, s_wps, 3, 0);
    mob_set_target_king(w, s_wing, 2);
    mob_set_approach(w, s_wing, 26.0f, 65.0f);
    mob_set_retreat(w, s_wing, vec2(760.0f, 480.0f));

    Swarm *sw = world_swarm(w);
    for (size_t i = 0; i < sw->count; ++i) {
        float zg = 0.0f;
        world_sample_terrain(w, sw->x[i], sw->y[i], &zg, NULL, NULL);
        sw->z[i] = zg;
        sw->theta[i] = (sw->faction[i] == 1) ? 3.14159265f : 0.0f;
    }
    sc->crowd0 = (int)sw->count;
}

static void build_war_shukai(World *w, Scenario *sc, uint32_t seed) {
    world_set_gravity(w, 0.0f);
    int total_n = env_int("SWARM_N", 2200);
    if (total_n < 400) total_n = 400;
    float S = (total_n > 3200) ? 8.5f : 11.0f; /* 800x600 = 73x55 m battlefield */

    char title[96];
    snprintf(title, sizeof(title), "War W3: Shukai Plains Combined Arms (%d Soldiers)", total_n);
    set_copy(sc, title,
             "Elastic shield wall, 2.5D hilltop archers, heavy cavalry wedges & reactive reserve.");

    world_set_evac_physics(w, 1, 3, S);
    world_set_contact(w, 1.1e5f, 2400.0f, 0.55f, 2.0e5f);
    world_set_wall_social(w, 300.0f, 0.07f);
    world_set_ttc(w, 1, 1.4f, 2.5f, 2.2f);
    world_set_fov(w, 100.0f, 1);
    world_set_panic_contagion(w, 1);
    world_enable_combat(w, 1);
    world_enable_terrain(w, 1, 0.72f, 0.90f);

    /* Undulating 2.5D Shukai Plains: North Archer Ridge (2.5 m) + South Cavalry Rise (1.9 m) */
    int fw = world_flow_width();
    int fh = world_flow_height();
    for (int cy = 0; cy < fh; ++cy) {
        for (int cx = 0; cx < fw; ++cx) {
            float x = ((float)cx + 0.5f) * 8.0f;
            float y = ((float)cy + 0.5f) * 8.0f;
            /* North-West ridge for Blue archers */
            float dx1 = (x - 270.0f) / 130.0f;
            float dy1 = (y - 115.0f) / 72.0f;
            float h1 = 2.55f * expf(-(dx1 * dx1 + dy1 * dy1));
            /* North-East ridge for Red archers */
            float dx2 = (x - 535.0f) / 130.0f;
            float dy2 = (y - 120.0f) / 72.0f;
            float h2 = 2.35f * expf(-(dx2 * dx2 + dy2 * dy2));
            /* Southern gentle rise for heavy cavalry clash */
            float dx3 = (x - 400.0f) / 190.0f;
            float dy3 = (y - 490.0f) / 85.0f;
            float h3 = 1.85f * expf(-(dx3 * dx3 + dy3 * dy3));
            world_set_height(w, cx, cy, h1 + h2 + h3);
        }
    }

    int half = total_n / 2;
    int inf_center = (int)(half * 0.44f);
    int arch_n     = (int)(half * 0.13f);
    int cav_n      = (int)(half * 0.11f);
    int flank_n    = (int)(half * 0.16f);
    int guard_n    = 24;

    /* ==================== BLUE ARMY (WEST — DEFENSIVE COMBINED ARMS) ==================== */
    MobParams b_inf_p = params_of(2.15f * S, 0.45f, 0.22f * S, 0.24f * S,
                                  2.2f * S, 0.06f * S, 0.0f, 1.0f, 0.0f, 0x2B59C3u);
    /* 1. Elastic Center Shield Wall (bends under Red push + AI_HOLD_COUNTER wheels vs flankers) */
    MobId b_center = mob_create(w, b_inf_p);
    mob_spawn_rect(w, b_center, (size_t)inf_center, region_rect(225.0f, 210.0f, 120.0f, 180.0f), seed + 1u);
    mob_assign_masses(w, b_center, 80.0f, 94.0f);
    mob_set_faction(w, b_center, 1);
    mob_set_formation(w, b_center, vec2(345.0f, 300.0f), 0.0f, 30, 0.66f);
    mob_set_formation_flex(w, b_center, 4.6f);
    mob_set_tactical_ai(w, b_center, AI_HOLD_COUNTER);
    mob_set_retreat(w, b_center, vec2(35.0f, 300.0f));

    /* 2. Blue Northern Hilltop Archers (2.5D high-ground plunging fire!) */
    MobParams b_arch_p = b_inf_p;
    b_arch_p.colour = 0x38BDF8u;
    MobId b_arch = mob_create(w, b_arch_p);
    mob_spawn_rect(w, b_arch, (size_t)arch_n, region_rect(210.0f, 80.0f, 110.0f, 75.0f), seed + 7u);
    mob_assign_masses(w, b_arch, 66.0f, 78.0f);
    mob_set_faction(w, b_arch, 1);
    mob_set_unit_type(w, b_arch, UNIT_ARCHER);
    mob_set_formation(w, b_arch, vec2(290.0f, 118.0f), 0.35f, 20, 0.78f);
    mob_set_retreat(w, b_arch, vec2(35.0f, 110.0f));

    /* 3. Blue Southern Heavy Cavalry Wing (counter-charging Red's southern flank!) */
    MobParams b_cav_p = b_inf_p;
    b_cav_p.v0 = 5.6f * S;
    b_cav_p.colour = 0x1D4ED8u;
    MobId b_cav = mob_create(w, b_cav_p);
    mob_spawn_rect(w, b_cav, (size_t)cav_n, region_rect(145.0f, 435.0f, 130.0f, 95.0f), seed + 13u);
    mob_set_faction(w, b_cav, 1);
    mob_set_unit_type(w, b_cav, UNIT_CAVALRY);
    Vec2 bc_wps[3] = { vec2(385.0f, 485.0f), vec2(560.0f, 440.0f), vec2(665.0f, 300.0f) };
    mob_set_waypoints(w, b_cav, bc_wps, 3, 0);
    mob_set_target_king(w, b_cav, 2);
    mob_set_approach(w, b_cav, 24.0f, 60.0f);
    mob_set_retreat(w, b_cav, vec2(35.0f, 485.0f));

    /* 4. Blue Reactive Reserve Corps (AI_RESERVE: plugs breaches or rescues the Blue King!) */
    MobParams b_res_p = b_inf_p;
    b_res_p.v0 = 2.65f * S;
    b_res_p.colour = 0x60A5FAu;
    MobId b_res = mob_create(w, b_res_p);
    mob_spawn_rect(w, b_res, (size_t)flank_n, region_rect(135.0f, 240.0f, 75.0f, 120.0f), seed + 19u);
    mob_assign_masses(w, b_res, 82.0f, 96.0f);
    mob_set_faction(w, b_res, 1);
    mob_set_formation(w, b_res, vec2(195.0f, 300.0f), 0.0f, 16, 0.72f);
    mob_set_tactical_ai(w, b_res, AI_RESERVE);
    mob_set_approach(w, b_res, 22.0f, 55.0f);
    mob_set_retreat(w, b_res, vec2(35.0f, 300.0f));

    /* 5. Blue King + Royal Guard Ring */
    MobParams bk_p = b_inf_p;
    bk_p.v0 = 1.75f * S;
    bk_p.colour = 0x1E3A8Au;
    MobId bk_mob = mob_create(w, bk_p);
    world_place_in_mob(w, bk_mob, 0.30f * S, 95.0f, 300.0f);
    int b_king = first_agent(w, bk_mob);
    mob_set_faction(w, bk_mob, 1);
    if (b_king >= 0) world_set_agent_role(w, (size_t)b_king, ROLE_KING, 260.0f, 95.0f, 0.30f * S);
    mob_set_goal(w, bk_mob, vec2(95.0f, 300.0f));
    mob_set_approach(w, bk_mob, 10.0f, 28.0f);
    mob_set_retreat(w, bk_mob, vec2(35.0f, 300.0f));

    MobId b_guard = mob_create(w, b_inf_p);
    mob_spawn_disc(w, b_guard, (size_t)guard_n, region_disc(95.0f, 300.0f, 34.0f), seed + 23u);
    mob_assign_masses(w, b_guard, 88.0f, 102.0f);
    mob_set_faction(w, b_guard, 1);
    mob_set_formation(w, b_guard, vec2(95.0f, 300.0f), 0.0f, 12, 0.68f);
    mob_set_formation_shape(w, b_guard, FORM_RING, b_king, 0.0f);
    mob_set_retreat(w, b_guard, vec2(35.0f, 300.0f));

    /* ==================== RED ARMY (EAST — HAMMER & ANVIL COMBINED ARMS) ==================== */
    MobParams r_inf_p = params_of(2.40f * S, 0.45f, 0.22f * S, 0.24f * S,
                                  2.2f * S, 0.06f * S, 0.0f, 1.0f, 0.0f, 0xD1495Bu);
    /* 1. Red Heavy Center Infantry Assault (drives into Blue's elastic shield wall) */
    MobId r_center = mob_create(w, r_inf_p);
    mob_spawn_rect(w, r_center, (size_t)inf_center, region_rect(445.0f, 200.0f, 130.0f, 200.0f), seed + 31u);
    mob_assign_masses(w, r_center, 78.0f, 92.0f);
    mob_set_faction(w, r_center, 2);
    mob_set_goal(w, r_center, vec2(305.0f, 300.0f));
    mob_set_approach(w, r_center, 28.0f, 70.0f);
    mob_set_retreat(w, r_center, vec2(765.0f, 300.0f));

    /* 2. Red Northern Ridge Stormers (assault Blue's hilltop archers!) */
    MobParams r_flank_p = r_inf_p;
    r_flank_p.v0 = 2.75f * S;
    r_flank_p.colour = 0xE76F51u;
    MobId r_north = mob_create(w, r_flank_p);
    mob_spawn_rect(w, r_north, (size_t)flank_n, region_rect(455.0f, 75.0f, 115.0f, 95.0f), seed + 37u);
    mob_assign_masses(w, r_north, 74.0f, 88.0f);
    mob_set_faction(w, r_north, 2);
    Vec2 rn_wps[2] = { vec2(285.0f, 115.0f), vec2(150.0f, 250.0f) };
    mob_set_waypoints(w, r_north, rn_wps, 2, 0);
    mob_set_target_king(w, r_north, 1);
    mob_set_approach(w, r_north, 22.0f, 55.0f);
    mob_set_retreat(w, r_north, vec2(765.0f, 110.0f));

    /* 3. Red Hilltop Archers (covering fire from East ridge) */
    MobParams r_arch_p = r_inf_p;
    r_arch_p.colour = 0xF59E0Bu;
    MobId r_arch = mob_create(w, r_arch_p);
    mob_spawn_rect(w, r_arch, (size_t)arch_n, region_rect(575.0f, 95.0f, 90.0f, 80.0f), seed + 43u);
    mob_assign_masses(w, r_arch, 66.0f, 78.0f);
    mob_set_faction(w, r_arch, 2);
    mob_set_unit_type(w, r_arch, UNIT_ARCHER);
    mob_set_formation(w, r_arch, vec2(575.0f, 130.0f), 2.78f, 18, 0.78f);
    mob_set_retreat(w, r_arch, vec2(765.0f, 120.0f));

    /* 4. Red Southern Heavy Cavalry Wedge + General (hunting Blue's flank & King!) */
    MobParams r_cav_p = r_inf_p;
    r_cav_p.v0 = 5.8f * S;
    r_cav_p.colour = 0xB91C1Cu;
    MobId r_gen_mob = mob_create(w, r_cav_p);
    world_place_in_mob(w, r_gen_mob, 0.34f * S, 515.0f, 480.0f);
    int r_gen = first_agent(w, r_gen_mob);
    mob_set_faction(w, r_gen_mob, 2);
    mob_set_unit_type(w, r_gen_mob, UNIT_CAVALRY);
    if (r_gen >= 0) world_set_agent_role(w, (size_t)r_gen, ROLE_LEADER, 480.0f, 460.0f, 0.36f * S);
    Vec2 rc_wps[3] = { vec2(405.0f, 485.0f), vec2(235.0f, 445.0f), vec2(115.0f, 300.0f) };
    mob_set_waypoints(w, r_gen_mob, rc_wps, 3, 0);
    mob_set_target_king(w, r_gen_mob, 1);
    mob_set_approach(w, r_gen_mob, 14.0f, 35.0f);
    mob_set_retreat(w, r_gen_mob, vec2(765.0f, 480.0f));

    MobId r_cav = mob_create(w, r_cav_p);
    mob_spawn_rect(w, r_cav, (size_t)cav_n, region_rect(525.0f, 430.0f, 135.0f, 100.0f), seed + 53u);
    mob_set_faction(w, r_cav, 2);
    mob_set_unit_type(w, r_cav, UNIT_CAVALRY);
    mob_set_waypoints(w, r_cav, rc_wps, 3, 0);
    mob_set_target_king(w, r_cav, 1);
    mob_set_approach(w, r_cav, 24.0f, 60.0f);
    mob_set_retreat(w, r_cav, vec2(765.0f, 480.0f));

    /* 5. Red King + Royal Guard Ring */
    MobParams rk_p = r_inf_p;
    rk_p.v0 = 1.75f * S;
    rk_p.colour = 0x991B1Bu;
    MobId rk_mob = mob_create(w, rk_p);
    world_place_in_mob(w, rk_mob, 0.30f * S, 695.0f, 300.0f);
    int r_king = first_agent(w, rk_mob);
    mob_set_faction(w, rk_mob, 2);
    if (r_king >= 0) world_set_agent_role(w, (size_t)r_king, ROLE_KING, 260.0f, 95.0f, 0.30f * S);
    mob_set_goal(w, rk_mob, vec2(695.0f, 300.0f));
    mob_set_approach(w, rk_mob, 10.0f, 28.0f);
    mob_set_retreat(w, rk_mob, vec2(765.0f, 300.0f));

    MobId r_guard = mob_create(w, r_inf_p);
    mob_spawn_disc(w, r_guard, (size_t)guard_n, region_disc(695.0f, 300.0f, 34.0f), seed + 61u);
    mob_assign_masses(w, r_guard, 88.0f, 102.0f);
    mob_set_faction(w, r_guard, 2);
    mob_set_formation(w, r_guard, vec2(695.0f, 300.0f), 3.14159265f, 12, 0.68f);
    mob_set_formation_shape(w, r_guard, FORM_RING, r_king, 0.0f);
    mob_set_retreat(w, r_guard, vec2(765.0f, 300.0f));

    Swarm *sw = world_swarm(w);
    for (size_t i = 0; i < sw->count; ++i) {
        float zg = 0.0f;
        world_sample_terrain(w, sw->x[i], sw->y[i], &zg, NULL, NULL);
        sw->z[i] = zg;
        sw->theta[i] = (sw->faction[i] == 1) ? 0.0f : 3.14159265f;
    }
    sc->crowd0 = (int)sw->count;
}

static void step_metrics(Scenario *sc, World *w, int step) {
    Swarm *s = world_swarm(w);
    if (!s) return;
    if (name_is(sc->name, "evac_fis") || name_is(sc->name, "evac_react")) {
        if (!sc->exit_step && s->count > 0) {
            sc->exit_cap = (int)s->count;
            sc->exit_step = malloc(sizeof(int) * (size_t)sc->exit_cap);
            if (sc->exit_step) {
                for (int k = 0; k < sc->exit_cap; ++k) sc->exit_step[k] = -1;
            }
        }
        int before = sc->exited;
        int inside = 0;
        for (size_t i = 0; i < s->count; ++i) {
            int already = sc->exit_step && (int)i < sc->exit_cap && sc->exit_step[i] >= 0;
            if (!already) {
                if (s->x[i] > 602.0f) {
                    if (sc->exit_step && (int)i < sc->exit_cap) sc->exit_step[i] = step;
                    sc->exited++;
                    sc->last_exit = step;
                } else if (s->state[i] == AGENT_ACTIVE) {
                    inside++;
                }
            } else if (s->x[i] > 665.0f && s->x[i] < 760.0f) {
                /* Park exited agents neatly out of the doorway apron so they don't back up */
                int idx = (int)i;
                s->x[i] = 768.0f + (float)(idx % 3) * 10.0f;
                s->y[i] = 40.0f + (float)((idx * 17) % 520);
                s->vx[i] = 0.0f;
                s->vy[i] = 0.0f;
            }
        }
        if (sc->exited > before) sc->clog_arm = 1;
        if (inside > 4 && sc->clog_arm && step - sc->last_exit > 80) {
            sc->clog_events++;
            sc->clog_arm = 0;
        }
        sc->ahead = world_pressure_peak(w);
        sc->behind = name_is(sc->name, "evac_react") ? (float)world_pre_evac_count(w)
                                                     : (float)world_fallen_count(w);
        if ((step % 20) == 0 && sc->spark_n < 96) {
            float pct = sc->crowd0 > 0 ? 100.0f * (float)sc->exited / (float)sc->crowd0 : 0.0f;
            sc->spark[sc->spark_n++] = pct;
        }
    } else if (name_is(sc->name, "evac_lanes")) {
        float S = world_px_per_meter(w);
        if (S < 0.1f) S = 1.0f;
        for (size_t i = 0; i < s->count; ++i) {
            MobId m = world_agent_mob(w, i);
            if (m == sc->lane_a) {
                sc->speed_sum += (double)(s->vx[i] / S);
                sc->speed_n++;
                if (s->x[i] > 735.0f) s->x[i] = 65.0f;
            } else if (m == sc->lane_b) {
                sc->speed_sum += (double)(-s->vx[i] / S);
                sc->speed_n++;
                if (s->x[i] < 65.0f) s->x[i] = 735.0f;
            }
        }
        if ((step % 20) == 0 && sc->spark_n < 96) {
            sc->spark[sc->spark_n++] = sc->cur_order;
        }
    } else if (name_is(sc->name, "evac_smoke")) {
        if (!sc->exit_step && s->count > 0) {
            sc->exit_cap = (int)s->count;
            sc->exit_step = malloc(sizeof(int) * (size_t)sc->exit_cap);
            if (sc->exit_step) {
                for (int k = 0; k < sc->exit_cap; ++k) sc->exit_step[k] = -1;
            }
        }
        for (size_t i = 0; i < s->count; ++i) {
            int already = sc->exit_step && (int)i < sc->exit_cap && sc->exit_step[i] >= 0;
            if (!already) {
                int via = 0;
                if (s->x[i] > 678.0f) via = 1;       /* East exit */
                else if (s->y[i] > 518.0f) via = 2;  /* South exit */
                if (via) {
                    if (sc->exit_step && (int)i < sc->exit_cap) sc->exit_step[i] = step;
                    sc->exited++;
                    sc->last_exit = step;
                    if (via == 1) sc->door_a++;
                    else sc->door_b++;
                }
            } else {
                /* Keep exited agents parked neatly along outer border so neither exit backs up */
                int idx = (int)i;
                if (s->x[i] > 690.0f || s->y[i] > 530.0f) {
                    s->x[i] = 772.0f + (float)(idx % 2) * 10.0f;
                    s->y[i] = 35.0f + (float)((idx * 13) % 520);
                    s->vx[i] = 0.0f;
                    s->vy[i] = 0.0f;
                    s->group_id[i] = -1;
                }
            }
        }
        if ((step % 20) == 0 && sc->spark_n < 96) {
            float pct = sc->crowd0 > 0 ? 100.0f * (float)sc->exited / (float)sc->crowd0 : 0.0f;
            sc->spark[sc->spark_n++] = pct;
        }
    } else if (name_is(sc->name, "evac_terrain")) {
        if (!sc->exit_step && s->count > 0) {
            sc->exit_cap = (int)s->count;
            sc->exit_step = malloc(sizeof(int) * (size_t)sc->exit_cap);
            if (sc->exit_step) {
                for (int k = 0; k < sc->exit_cap; ++k) sc->exit_step[k] = -1;
            }
        }
        for (size_t i = 0; i < s->count; ++i) {
            int already = sc->exit_step && (int)i < sc->exit_cap && sc->exit_step[i] >= 0;
            if (!already) {
                float dx = s->x[i] - 720.0f;
                float dy = s->y[i] - 300.0f;
                if (dx * dx + dy * dy < 45.0f * 45.0f) {
                    if (sc->exit_step && (int)i < sc->exit_cap) sc->exit_step[i] = step;
                    sc->exited++;
                    sc->last_exit = step;
                }
            } else {
                int idx = (int)i;
                s->x[i] = 768.0f + (float)(idx % 3) * 8.0f;
                s->y[i] = 40.0f + (float)((idx * 17) % 520);
                s->vx[i] = 0.0f;
                s->vy[i] = 0.0f;
            }
        }
        sc->ahead = (float)world_cliff_falls(w);
        sc->behind = (float)world_fallen_count(w);
        if ((step % 20) == 0 && sc->spark_n < 96) {
            float pct = sc->crowd0 > 0 ? 100.0f * (float)sc->exited / (float)sc->crowd0 : 0.0f;
            sc->spark[sc->spark_n++] = pct;
        }
    } else if (name_is(sc->name, "war_ridge") || name_is(sc->name, "war_king") ||
               name_is(sc->name, "war_cannae") || name_is(sc->name, "war_shukai")) {
        int b_act = 0, b_rt = 0, b_dead = 0;
        int r_act = 0, r_rt = 0, r_dead = 0;
        world_faction_stats(w, 1, &b_act, &b_rt, &b_dead);
        world_faction_stats(w, 2, &r_act, &r_rt, &r_dead);
        sc->ahead = (float)b_act;
        sc->behind = (float)r_act;
        if ((step % 20) == 0 && sc->spark_n < 96) {
            int tot = b_act + r_act;
            sc->spark[sc->spark_n++] = tot > 0 ? 100.0f * (float)b_act / (float)tot : 50.0f;
        }
    }
}

void scenario_hud(const Scenario *sc, SceneHud *hud) {
    if (!hud) return;
    memset(hud, 0, sizeof(*hud));
    if (!sc) return;
    snprintf(hud->title, sizeof(hud->title), "%s", sc->title[0] ? sc->title : sc->name);
    snprintf(hud->caption, sizeof(hud->caption), "%s", sc->caption[0] ? sc->caption : sc->name);
    hud->spark_n = sc->spark_n;
    if (hud->spark_n > 96) hud->spark_n = 96;
    memcpy(hud->spark, sc->spark, sizeof(float) * (size_t)hud->spark_n);
    if (name_is(sc->name, "evac_smoke")) {
        snprintf(hud->a_label, sizeof(hud->a_label), "East");
        snprintf(hud->b_label, sizeof(hud->b_label), "South");
        hud->a = (float)sc->door_a;
        hud->b = (float)sc->door_b;
    } else if (name_is(sc->name, "evac_terrain")) {
        snprintf(hud->a_label, sizeof(hud->a_label), "reached");
        snprintf(hud->b_label, sizeof(hud->b_label), "cliff falls");
        hud->a = (float)sc->exited;
        hud->b = sc->ahead;
    } else if (name_is(sc->name, "war_ridge") || name_is(sc->name, "war_king") ||
               name_is(sc->name, "war_cannae") || name_is(sc->name, "war_shukai")) {
        snprintf(hud->a_label, sizeof(hud->a_label), "Blue");
        snprintf(hud->b_label, sizeof(hud->b_label), "Red");
        hud->a = sc->ahead;
        hud->b = sc->behind;
    } else if (name_is(sc->name, "evac_fis")) {
        snprintf(hud->a_label, sizeof(hud->a_label), "exited");
        snprintf(hud->b_label, sizeof(hud->b_label), "peak N");
        hud->a = (float)sc->exited;
        hud->b = sc->ahead;
    } else if (name_is(sc->name, "evac_react")) {
        snprintf(hud->a_label, sizeof(hud->a_label), "exited");
        snprintf(hud->b_label, sizeof(hud->b_label), "waiting");
        hud->a = (float)sc->exited;
        hud->b = sc->behind;
    } else if (name_is(sc->name, "evac_lanes")) {
        snprintf(hud->a_label, sizeof(hud->a_label), "order");
        snprintf(hud->b_label, sizeof(hud->b_label), "flow m/s");
        hud->a = sc->cur_order;
        hud->b = sc->speed_n ? (float)(sc->speed_sum / sc->speed_n) : 0.0f;
    } else {
        snprintf(hud->a_label, sizeof(hud->a_label), "metric");
        snprintf(hud->b_label, sizeof(hud->b_label), " ");
        hud->a = sc->spark_n ? sc->spark[sc->spark_n - 1] : 0.0f;
        hud->b = 0.0f;
    }
}
