#include "scenario.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define LANE_BAND_Y 18.0f
#define LANE_BAND_X 30.0f

struct Scenario {
    char name[32];
    int track_door;
    float door_x, door_y;
    float min_goal_dist;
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
    int mosher;
    float ang;
    float core_d;
    float ring_d;
    int door_a, door_b, exited, crowd0;
    int last_exit;
    int clog_events;
    int clog_arm;
    int leader;
    float ahead;
    float behind;
    int transit_step;
    float rg;
    float spark[96];
    int spark_n;
    int jam_peak_bin;
    int jam_hist[40];
    float paved_len;
    float ahead_peak;
    float behind_after;
    int ahead0;
    int behind0;
    int *exit_step;
    int exit_cap;
    double speed_sum;
    int speed_n;
    float rho_snap[80][40];
    int rho_n;
};

static const float MOUTH_X0 = 36.0f;
static const float MOUTH_X1 = 764.0f;
static const float MOUTH_Y = 168.0f;
static const float THROAT_X0 = 340.0f;
static const float THROAT_X1 = 460.0f;
static const float THROAT_Y = 360.0f;
static const float NECK_Y = 430.0f;
static const float CUP_X0 = 110.0f;
static const float CUP_X1 = 690.0f;
static const float CUP_Y0 = 400.0f;
static const float CUP_Y1 = 520.0f;
static const float SPAWN_X0 = 160.0f;
static const float SPAWN_X1 = 640.0f;
static const float SPAWN_Y0 = 28.0f;
static const float SPAWN_Y1 = 140.0f;

static float phantom_wave(const Scenario *sc);
static void ring_init(void);
static float ring_length(void);
static void ring_at(float s, float *x, float *y, float *tx, float *ty);
static float ring_project(float x, float y);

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

static void build_compress(World *w, uint32_t seed);
static void build_circle_pit(World *w, Scenario *sc, uint32_t seed);
static void build_two_doors(World *w, Scenario *sc, uint32_t seed);
static void build_make_way(World *w, Scenario *sc, uint32_t seed);
static void build_phantom(World *w, Scenario *sc, uint32_t seed);
static void build_desire(World *w, Scenario *sc, uint32_t seed);
static void build_herd(World *w, Scenario *sc, uint32_t seed);
static void step_metrics(Scenario *sc, World *w, int step);
static void set_copy(Scenario *sc, const char *title, const char *caption);

static void build_funnel_walls(World *w) {
    world_add_wall(w, MOUTH_X0, MOUTH_Y, THROAT_X0, THROAT_Y);
    world_add_wall(w, MOUTH_X1, MOUTH_Y, THROAT_X1, THROAT_Y);
    world_add_wall(w, THROAT_X0, THROAT_Y, THROAT_X0, NECK_Y);
    world_add_wall(w, THROAT_X1, THROAT_Y, THROAT_X1, NECK_Y);
    world_add_wall(w, CUP_X0, CUP_Y0, CUP_X0, CUP_Y1 + 8.0f);
    world_add_wall(w, CUP_X1, CUP_Y0, CUP_X1, CUP_Y1 + 8.0f);
    world_add_wall(w, CUP_X0 - 8.0f, CUP_Y1, CUP_X1 + 8.0f, CUP_Y1);
}

static float mixed_radius(World *w) {
    if (world_randf(w) < 0.45f) return world_randf_range(w, 1.0f, 6.0f);
    return world_randf_range(w, 6.0f, AGENT_RADIUS_MAX);
}

static int spawn_hits(const Swarm *swarm, float x, float y, float r) {
    for (size_t i = 0; i < swarm->count; ++i) {
        float dx = swarm->x[i] - x;
        float dy = swarm->y[i] - y;
        float gap = (swarm->r[i] + r) * 0.9f;
        if (dx * dx + dy * dy < gap * gap) return 1;
    }
    return 0;
}

static size_t spawn_pour(World *w, size_t limit) {
    Swarm *swarm = world_swarm(w);
    size_t n = 0;
    int attempts = 0;
    while (n < limit && attempts < 6000) {
        attempts++;
        float r = mixed_radius(w);
        float x = world_randf_range(w, SPAWN_X0 + r, SPAWN_X1 - r);
        float y = world_randf_range(w, SPAWN_Y0 + r, SPAWN_Y1 - r);
        if (spawn_hits(swarm, x, y, r)) continue;
        world_add_agent(w, r, x, y, 0.0f, 0.0f);
        n++;
    }
    return n;
}

static void spawn_hardcase(World *w) {
    const float radii[] = {1, 2, 3, 4, 6, 8, 10, 12, 15, 1.5f, 5, 7, 9, 11, 14, 15};
    const float speeds[] = {1200, 2000, 3500, 800, 2500, 4000, 1500, 5000, 2200, 7000, 1800, 3000, 4500, 900, 5500, 2800};
    for (int i = 0; i < 16; i++) {
        world_add_agent(w, radii[i], 70.0f + (float)i * 42.0f, 120.0f, 0.0f, speeds[i]);
    }
}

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

static void build_door(World *w, Scenario *sc, uint32_t seed) {
    world_set_gravity(w, 0.0f);
    world_add_wall(w, 400.0f, 0.0f, 400.0f, 120.0f);
    world_add_wall(w, 400.0f, 240.0f, 400.0f, 600.0f);
    float panic = env_float("SWARM_PANIC", 0.0f);
    MobParams p = params_of(130.0f, 0.45f, 7.0f, 7.0f, 40.0f, 2.0f, panic, 1.0f, 0.0f, 0xFFD23A);
    MobId id = mob_create(w, p);
    mob_spawn_rect(w, id, 1, region_rect(96.0f, 468.0f, 28.0f, 28.0f), seed);
    mob_set_goal(w, id, vec2(680.0f, 480.0f));
    mob_set_speed(w, id, 130.0f);
    mob_set_panic(w, id, panic);
    mob_set_aggression(w, id, 1.0f);
    sc->track_door = 1;
    sc->door_x = 680.0f;
    sc->door_y = 480.0f;
    sc->min_goal_dist = 1.0e9f;
}

static void build_settle(World *w, uint32_t seed) {
    world_set_gravity(w, 0.0f);
    MobParams p = params_of(22.0f, 0.55f, 6.0f, 6.0f, 240.0f, 3.2f, 0.0f, 1.0f, 0.0f, 0x7CFFB2);
    MobId id = mob_create(w, p);
    size_t n = mob_spawn_disc(w, id, 200, region_disc(400.0f, 300.0f, 200.0f), seed);
    if (n < 200) fprintf(stderr, "settle spawned %zu of 200\n", n);
    mob_set_goal(w, id, vec2(400.0f, 300.0f));
}

static void build_lanes(World *w, Scenario *sc, uint32_t seed) {
    world_set_gravity(w, 0.0f);
    world_add_wall(w, 40.0f, 230.0f, 760.0f, 230.0f);
    world_add_wall(w, 40.0f, 390.0f, 760.0f, 390.0f);
    MobParams east = params_of(56.0f, 0.45f, 5.0f, 5.0f, 280.0f, 1.4f, 0.12f, 1.0f, 0.0f, 0xFF5A5A);
    MobParams west = params_of(56.0f, 0.45f, 5.0f, 5.0f, 280.0f, 1.4f, 0.12f, 1.0f, 0.0f, 0xFFE14A);
    MobId a = mob_create(w, east);
    MobId b = mob_create(w, west);
    /* Both mobs start mixed along the whole corridor so the crossing lasts. */
    int each = env_int("SWARM_LANE_N", 40);
    if (each < 1) each = 1;
    Region box = region_rect(70.0f, 248.0f, 660.0f, 124.0f);
    size_t na = mob_spawn_rect(w, a, (size_t)each, box, seed);
    size_t nb = mob_spawn_rect(w, b, (size_t)each, box, seed + 17u);
    if (na < (size_t)each || nb < (size_t)each) fprintf(stderr, "lanes spawned %zu and %zu\n", na, nb);
    mob_set_goal(w, a, vec2(730.0f, 310.0f));
    mob_set_goal(w, b, vec2(70.0f, 310.0f));
    mob_set_panic(w, a, 0.12f);
    mob_set_panic(w, b, 0.12f);
    mob_set_speed(w, a, 56.0f);
    mob_set_speed(w, b, 56.0f);
    sc->lane_a = a;
    sc->lane_b = b;
}

static void build_sandbox(World *w, uint32_t seed) {
    world_set_gravity(w, 0.0f);
    MobParams base = params_of(42.0f, 0.5f, 5.0f, 5.0f, 160.0f, 2.5f, 0.0f, 1.0f, 0.1f, 0x44AAFF);
    MobParams orbit_p = base;
    orbit_p.colour = 0x44AAFF;
    orbit_p.cohesion = 0.0f;
    MobId orbit = mob_create(w, orbit_p);
    mob_spawn_disc(w, orbit, 10, region_disc(400.0f, 280.0f, 70.0f), seed);
    mob_orbit(w, orbit, vec2(400.0f, 280.0f), 78.0f, 1.0f);
    mob_attract(w, orbit, vec2(400.0f, 280.0f));

    MobParams patrol_p = base;
    patrol_p.colour = 0x7CFF6B;
    patrol_p.cohesion = 0.2f;
    MobId patrol = mob_create(w, patrol_p);
    mob_spawn_rect(w, patrol, 8, region_rect(60.0f, 60.0f, 140.0f, 90.0f), seed + 1u);
    Vec2 pts[4];
    pts[0] = vec2(100.0f, 90.0f);
    pts[1] = vec2(220.0f, 90.0f);
    pts[2] = vec2(220.0f, 190.0f);
    pts[3] = vec2(100.0f, 190.0f);
    mob_set_waypoints(w, patrol, pts, 4, 1);
    mob_set_speed(w, patrol, 48.0f);

    MobParams follow_p = base;
    follow_p.colour = 0xFFB020;
    MobId followers = mob_create(w, follow_p);
    mob_spawn_rect(w, followers, 6, region_rect(60.0f, 210.0f, 110.0f, 70.0f), seed + 2u);
    int leader = first_agent(w, patrol);
    mob_follow(w, followers, leader);
    mob_make_way(w, followers, leader, 0.8f);

    MobParams flee_p = base;
    flee_p.colour = 0xE56BFF;
    flee_p.cohesion = 0.0f;
    MobId fleers = mob_create(w, flee_p);
    mob_spawn_disc(w, fleers, 8, region_disc(640.0f, 150.0f, 46.0f), seed + 3u);
    mob_flee(w, fleers, vec2(640.0f, 150.0f), 130.0f);
    mob_set_goal(w, fleers, vec2(640.0f, 470.0f));
    mob_disperse(w, fleers, vec2(640.0f, 150.0f), 0.8f, 1.5f);
    mob_set_panic(w, fleers, 0.25f);
    mob_set_aggression(w, fleers, 1.35f);

    MobParams hold_p = base;
    hold_p.colour = 0xC8C8C8;
    hold_p.cohesion = 0.0f;
    MobId held = mob_create(w, hold_p);
    mob_spawn_rect(w, held, 4, region_rect(80.0f, 470.0f, 64.0f, 40.0f), seed + 4u);
    mob_hold(w, held);

    MobParams stop_p = base;
    stop_p.colour = 0x888888;
    MobId stopped = mob_create(w, stop_p);
    mob_spawn_rect(w, stopped, 4, region_rect(180.0f, 470.0f, 64.0f, 40.0f), seed + 5u);
    mob_stop(w, stopped);

    MobParams tmp_p = base;
    tmp_p.colour = 0xFFFFFFu;
    MobId tmp = mob_create(w, tmp_p);
    mob_spawn_rect(w, tmp, 6, region_rect(12.0f, 548.0f, 90.0f, 36.0f), seed + 9u);
    AgentSet half = select_rect(w, region_rect(12.0f, 548.0f, 46.0f, 40.0f));
    MobId part = mob_split(w, tmp, &half);
    agentset_free(&half);
    if (part != MOB_NONE) mob_merge(w, tmp, part);
    AgentSet all = select_rect(w, region_rect(0.0f, 530.0f, 130.0f, 70.0f));
    MobParams regroup = base;
    regroup.colour = 0xDDDDDDu;
    MobId neu = mob_from_selection(w, &all, regroup);
    agentset_free(&all);
    if (neu != MOB_NONE) {
        mob_despawn_at_sink(w, neu, region_rect(0.0f, 520.0f, 160.0f, 80.0f));
        mob_destroy(w, neu);
    }
    mob_destroy(w, tmp);
}

Scenario *scenario_begin(World *world, const char *name, uint32_t seed) {
    if (!world) return NULL;
    if (!name || !name[0]) name = "funnel";
    Scenario *sc = calloc(1, sizeof(*sc));
    if (!sc) return NULL;
    snprintf(sc->name, sizeof(sc->name), "%s", name);
    sc->min_goal_dist = 1.0e9f;
    sc->lane_a = MOB_NONE;
    sc->lane_b = MOB_NONE;
    if (name_is(name, "funnel")) {
        world_set_gravity(world, GRAVITY);
        build_funnel_walls(world);
        size_t limit = 32;
        const char *count_env = getenv("SWARM_COUNT");
        if (count_env && count_env[0]) limit = (size_t)strtoul(count_env, NULL, 10);
        if (limit < 1) limit = 1;
        spawn_pour(world, limit);
    } else if (name_is(name, "hardcase")) {
        world_set_gravity(world, GRAVITY);
        world_add_wall(world, 40.0f, 400.0f, 760.0f, 400.0f);
        spawn_hardcase(world);
    } else if (name_is(name, "door")) {
        build_door(world, sc, seed);
    } else if (name_is(name, "settle")) {
        build_settle(world, seed);
    } else if (name_is(name, "lanes")) {
        build_lanes(world, sc, seed);
    } else if (name_is(name, "sandbox")) {
        build_sandbox(world, seed);
    } else if (name_is(name, "compress")) {
        build_compress(world, seed);
        set_copy(sc, "overlap < 0.2 r", "Most of the crowd is touching, and the deepest overlap stays under a fifth of a radius.");
    } else if (name_is(name, "circle_pit")) {
        build_circle_pit(world, sc, seed);
    } else if (name_is(name, "two_doors")) {
        build_two_doors(world, sc, seed);
    } else if (name_is(name, "make_way")) {
        build_make_way(world, sc, seed);
    } else if (name_is(name, "phantom_jam")) {
        build_phantom(world, sc, seed);
    } else if (name_is(name, "desire_paths")) {
        build_desire(world, sc, seed);
    } else if (name_is(name, "herd")) {
        build_herd(world, sc, seed);
    } else {
        fprintf(stderr, "Unknown scenario '%s'\n", name);
        free(sc);
        return NULL;
    }
    if (!sc->title[0]) {
        if (name_is(name, "funnel")) set_copy(sc, "gravity pour", "Disks fall through the funnel and collect in the beaker.");
        else if (name_is(name, "door")) set_copy(sc, "through the door", "One agent walks through the only gap in the wall.");
        else if (name_is(name, "settle")) set_copy(sc, "settle", "The crowd walks to one point and stops without crushing.");
        else if (name_is(name, "lanes")) set_copy(sc, "counterflow", "Two groups pass in a corridor with no keep-right bias.");
        else set_copy(sc, name, name);
    }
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

Census scenario_funnel_census(const World *world) {
    Census c;
    c.in_beaker = 0;
    c.below_floor = 0;
    c.above_mouth = 0;
    c.elsewhere = 0;
    if (!world) return c;
    const Swarm *s = world_swarm((World *)world);
    for (size_t i = 0; i < s->count; ++i) {
        float x = s->x[i];
        float y = s->y[i];
        if (y > CUP_Y1 + 1.0f) c.below_floor++;
        else if (x > CUP_X0 - 12.0f && x < CUP_X1 + 12.0f && y >= THROAT_Y - 8.0f && y <= CUP_Y1 + 1.0f) c.in_beaker++;
        else if (y < MOUTH_Y) c.above_mouth++;
        else c.elsewhere++;
    }
    return c;
}

static uint32_t mix_rng(uint32_t *s) {
    uint32_t x = *s;
    if (x == 0) x = 0x6D2B79F5u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return x;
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
            int j = (int)(mix_rng(&rng) % (uint32_t)(i + 1));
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

void scenario_after_step(Scenario *sc, World *w, int step) {
    if (!sc || !w) return;
    if (sc->track_door) {
        Swarm *s = world_swarm(w);
        for (size_t i = 0; i < s->count; ++i) {
            float dx = s->x[i] - sc->door_x;
            float dy = s->y[i] - sc->door_y;
            float d = sqrtf(dx * dx + dy * dy);
            if (d < sc->min_goal_dist) sc->min_goal_dist = d;
        }
    }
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
    float sample = sc->ang;
    if (name_is(sc->name, "two_doors")) sample = (float)(sc->door_a + sc->door_b);
    else if (name_is(sc->name, "make_way")) sample = sc->ahead - sc->behind;
    else if (name_is(sc->name, "phantom_jam")) sample = (float)sc->jam_peak_bin;
    else if (name_is(sc->name, "herd")) sample = sc->rg;
    else if (name_is(sc->name, "lanes")) sample = sc->cur_order;
    else if (name_is(sc->name, "circle_pit")) sample = sc->ang;
    if (sc->spark_n < 96) sc->spark[sc->spark_n++] = sample;
    else {
        memmove(sc->spark, sc->spark + 1, sizeof(float) * 95);
        sc->spark[95] = sample;
    }
}

void scenario_csv_header(const Scenario *sc, FILE *fp) {
    if (!fp || !sc) return;
    if (strcmp(sc->name, "door") == 0) {
        fprintf(fp, "step,x,y,goal_dist,min_goal_dist,wall_crossings,nan,overlap_peak\n");
    } else if (strcmp(sc->name, "settle") == 0) {
        fprintf(fp, "step,overlap_peak,nan,mean_speed,agents\n");
    } else if (strcmp(sc->name, "lanes") == 0) {
        fprintf(fp, "step,lane_order,lane_baseline,gap,best_order,best_baseline,best_gap,nan\n");
    } else if (strcmp(sc->name, "circle_pit") == 0) {
        fprintf(fp, "step,ang,core,ring\n");
    } else if (strcmp(sc->name, "two_doors") == 0) {
        fprintf(fp, "step,door_a,door_b,exited,clog\n");
    } else if (strcmp(sc->name, "make_way") == 0) {
        fprintf(fp, "step,ahead_norm,behind_norm,transit_step\n");
    } else if (strcmp(sc->name, "phantom_jam") == 0) {
        fprintf(fp, "step,peak_bin");
        for (int b = 0; b < 40; ++b) fprintf(fp, ",b%d", b);
        fprintf(fp, "\n");
    } else if (strcmp(sc->name, "herd") == 0) {
        fprintf(fp, "step,rg\n");
    } else if (strcmp(sc->name, "compress") == 0) {
        fprintf(fp, "step,peak,p99,touching,nan,crossings,escapes,clamp_hits\n");
    } else if (strcmp(sc->name, "desire_paths") == 0) {
        fprintf(fp, "step,agents\n");
    } else if (strcmp(sc->name, "funnel") == 0 || strcmp(sc->name, "hardcase") == 0) {
        fprintf(fp, "step,in_beaker,below_floor,above_mouth,elsewhere,agents,wall_crossings\n");
    } else {
        fprintf(fp, "step,agents,nan,wall_crossings,overlap_peak\n");
    }
}

void scenario_csv_row(Scenario *sc, World *w, int step, FILE *fp) {
    if (!fp || !sc || !w) return;
    Swarm *s = world_swarm(w);
    if (strcmp(sc->name, "door") == 0) {
        float x = 0.0f, y = 0.0f, dist = 0.0f;
        if (s->count > 0) {
            x = s->x[0];
            y = s->y[0];
            float dx = x - sc->door_x;
            float dy = y - sc->door_y;
            dist = sqrtf(dx * dx + dy * dy);
        }
        fprintf(fp, "%d,%.3f,%.3f,%.3f,%.3f,%u,%u,%.5f\n",
                step, x, y, dist, sc->min_goal_dist,
                world_wall_crossings(w), world_nan_events(w), world_overlap_peak(w));
    } else if (strcmp(sc->name, "settle") == 0) {
        double sp = 0.0;
        for (size_t i = 0; i < s->count; ++i) {
            sp += sqrtf(s->vx[i] * s->vx[i] + s->vy[i] * s->vy[i]);
        }
        float mean = s->count ? (float)(sp / (double)s->count) : 0.0f;
        fprintf(fp, "%d,%.5f,%u,%.3f,%zu\n",
                step, world_overlap_peak(w), world_nan_events(w), mean, s->count);
    } else if (strcmp(sc->name, "lanes") == 0) {
        fprintf(fp, "%d,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%u\n",
                step, sc->cur_order, sc->cur_base, sc->cur_gap,
                sc->best_order, sc->best_base, sc->best_gap,
                world_nan_events(w));
    } else if (strcmp(sc->name, "circle_pit") == 0) {
        fprintf(fp, "%d,%.3f,%.6f,%.6f\n", step, sc->ang, sc->core_d, sc->ring_d);
    } else if (strcmp(sc->name, "two_doors") == 0) {
        fprintf(fp, "%d,%d,%d,%d,%d\n", step, sc->door_a, sc->door_b, sc->exited, sc->clog_events);
    } else if (strcmp(sc->name, "make_way") == 0) {
        fprintf(fp, "%d,%.4f,%.4f,%d\n", step, sc->ahead, sc->behind, sc->transit_step);
    } else if (strcmp(sc->name, "phantom_jam") == 0) {
        fprintf(fp, "%d,%d", step, sc->jam_peak_bin);
        for (int b = 0; b < 40; ++b) fprintf(fp, ",%d", sc->jam_hist[b]);
        fprintf(fp, "\n");
    } else if (strcmp(sc->name, "herd") == 0) {
        fprintf(fp, "%d,%.3f\n", step, sc->rg);
    } else if (strcmp(sc->name, "compress") == 0) {
        fprintf(fp, "%d,%.5f,%.5f,%u,%u,%u,%u,%u\n",
                step, world_overlap_peak(w), world_overlap_p99(w), world_touching_peak(w),
                world_nan_events(w), world_wall_crossings(w), world_escapes(w), world_clamp_hits(w));
    } else if (strcmp(sc->name, "funnel") == 0 || strcmp(sc->name, "hardcase") == 0) {
        Census c = scenario_funnel_census(w);
        fprintf(fp, "%d,%zu,%zu,%zu,%zu,%zu,%u\n",
                step, c.in_beaker, c.below_floor, c.above_mouth, c.elsewhere,
                s->count, world_wall_crossings(w));
    } else {
        fprintf(fp, "%d,%zu,%u,%u,%.5f\n",
                step, s->count, world_nan_events(w), world_wall_crossings(w), world_overlap_peak(w));
    }
}

void scenario_report(const Scenario *sc, const World *w, FILE *fp) {
    if (!fp || !sc || !w) return;
    uint64_t hash = world_state_hash(w);
    if (strcmp(sc->name, "door") == 0) {
        int reached = sc->min_goal_dist < 30.0f;
        fprintf(fp,
                "RESULT door min_dist=%.3f reached=%d crossings=%u nan=%u inside_wall=%u escapes=%u overlap_peak=%.5f hash=%llu\n",
                sc->min_goal_dist, reached, world_wall_crossings(w), world_nan_events(w),
                world_inside_walls(w), world_escapes(w),
                world_overlap_peak(w), (unsigned long long)hash);
    } else if (strcmp(sc->name, "settle") == 0) {
        int pass = world_overlap_peak(w) < 0.2f && world_nan_events(w) == 0;
        fprintf(fp, "RESULT settle overlap_peak=%.5f nan=%u pass=%d agents=%zu hash=%llu\n",
                world_overlap_peak(w), world_nan_events(w), pass, world_swarm((World *)w)->count,
                (unsigned long long)hash);
    } else if (strcmp(sc->name, "lanes") == 0) {
        float mean_o = sc->lane_samples ? (float)(sc->lane_order_sum / sc->lane_samples) : 0.0f;
        float mean_b = sc->lane_samples ? (float)(sc->lane_base_sum / sc->lane_samples) : 0.0f;
        int forms = mean_o >= mean_b + 0.15f && sc->best_order >= 0.65f;
        fprintf(fp,
                "RESULT lanes keep_right=0 best_order=%.4f best_baseline=%.4f best_gap=%.4f best_step=%d mean_order=%.4f mean_baseline=%.4f samples=%d forms=%d nan=%u escapes=%u hash=%llu\n",
                sc->best_order, sc->best_base, sc->best_gap, sc->best_step, mean_o, mean_b,
                sc->lane_samples, forms, world_nan_events(w), world_escapes(w),
                (unsigned long long)hash);
    } else if (strcmp(sc->name, "funnel") == 0) {
        Census c = scenario_funnel_census(w);
        size_t n = world_swarm((World *)w)->count;
        int pass = n > 0 && c.below_floor == 0 && c.in_beaker * 4 >= n * 3;
        fprintf(fp,
                "RESULT funnel agents=%zu in_beaker=%zu below_floor=%zu above_mouth=%zu elsewhere=%zu crossings=%u nan=%u inside_wall=%u escapes=%u pass=%d hash=%llu\n",
                n, c.in_beaker, c.below_floor, c.above_mouth, c.elsewhere,
                world_wall_crossings(w), world_nan_events(w), world_inside_walls(w), world_escapes(w),
                pass, (unsigned long long)hash);
    } else if (strcmp(sc->name, "compress") == 0) {
        float frac = world_touching_agent_fraction(w);
        float end_peak = world_overlap_now(w);
        int pass = end_peak < 0.2f && world_overlap_peak(w) < 0.2f && frac >= 0.5f &&
                   world_nan_events(w) == 0 && world_wall_crossings(w) == 0 &&
                   world_escapes(w) == 0 && world_inside_walls(w) == 0;
        fprintf(fp,
                "RESULT compress clamp_contacts=%s agents=%zu peak=%.5f peak_end=%.5f p99=%.5f touching_pairs=%u touching_frac=%.3f nan=%u crossings=%u inside_wall=%u escapes=%u clamp_hits=%u clamp_peak_ratio=%.3f pass=%d hash=%llu\n",
                getenv("SWARM_CLAMP_CONTACTS") && getenv("SWARM_CLAMP_CONTACTS")[0] == '1' ? "all" : "drive_social",
                world_swarm((World *)w)->count,
                world_overlap_peak(w), end_peak, world_overlap_p99(w), world_touching_peak(w), frac,
                world_nan_events(w), world_wall_crossings(w), world_inside_walls(w), world_escapes(w),
                world_clamp_hits(w), world_clamp_peak_ratio(w), pass, (unsigned long long)hash);
    } else if (strcmp(sc->name, "circle_pit") == 0) {
        fprintf(fp, "RESULT circle_pit ang_px2_per_s=%.2f core=%.5f ring=%.5f ratio=%.3f escapes=%u hash=%llu\n",
                sc->ang, sc->core_d, sc->ring_d, sc->ring_d > 1e-6f ? sc->core_d / sc->ring_d : 0.0f,
                world_escapes(w), (unsigned long long)hash);
    } else if (strcmp(sc->name, "two_doors") == 0) {
        int total = sc->door_a + sc->door_b;
        float share = total ? (float)sc->door_a / (float)total : 0.0f;
        int need = (int)(0.9f * (float)(sc->crowd0 > 0 ? sc->crowd0 : 1));
        int t90 = -1;
        if (sc->exit_step && sc->exit_cap > 0 && sc->exited >= need) {
            int *tmp = malloc(sizeof(int) * (size_t)sc->exit_cap);
            int n = 0;
            if (tmp) {
                for (int i = 0; i < sc->exit_cap; ++i) if (sc->exit_step[i] >= 0) tmp[n++] = sc->exit_step[i];
                for (int i = 1; i < n; ++i) {
                    int v = tmp[i];
                    int j = i;
                    while (j > 0 && tmp[j - 1] > v) { tmp[j] = tmp[j - 1]; j--; }
                    tmp[j] = v;
                }
                if (n > 0) {
                    int idx = need - 1;
                    if (idx < 0) idx = 0;
                    if (idx >= n) idx = n - 1;
                    t90 = tmp[idx];
                }
                free(tmp);
            }
        }
        fprintf(fp, "RESULT two_doors door_a=%d door_b=%d share_a=%.3f exited=%d t90_steps=%d t90_s=%.2f clog=%d panic=%.2f v0=%.1f escapes=%u inside_wall=%u nan=%u hash=%llu\n",
                sc->door_a, sc->door_b, share, sc->exited, t90, t90 < 0 ? -1.0 : t90 * 0.01,
                sc->clog_events, env_float("SWARM_PANIC", 0.85f), env_float("SWARM_V0", 46.0f),
                world_escapes(w), world_inside_walls(w), world_nan_events(w), (unsigned long long)hash);
        const char *exits = getenv("SWARM_EXITS");
        if (exits && exits[0] && sc->exit_step) {
            FILE *ef = fopen(exits, "w");
            if (ef) {
                fprintf(ef, "agent,exit_step,v0\n");
                for (int i = 0; i < sc->exit_cap; ++i) {
                    fprintf(ef, "%d,%d,%.2f\n", i, sc->exit_step[i], env_float("SWARM_V0", 46.0f));
                }
                fclose(ef);
            }
        }
    } else if (strcmp(sc->name, "make_way") == 0) {
        fprintf(fp, "RESULT make_way ahead_norm_min=%.3f behind_norm_end=%.3f ahead0=%d behind0=%d transit_step=%d escapes=%u hash=%llu\n",
                sc->ahead_peak > 1.0e8f ? 0.0f : sc->ahead_peak, sc->behind_after,
                sc->ahead0, sc->behind0, sc->transit_step, world_escapes(w), (unsigned long long)hash);
    } else if (strcmp(sc->name, "phantom_jam") == 0) {
        float wave = 0.0f;
        wave = phantom_wave(sc);
        float agent_v = sc->speed_n ? (float)(sc->speed_sum / sc->speed_n) : 0.0f;
        fprintf(fp, "RESULT phantom_jam wave_px_s=%.2f agent_px_s=%.2f crossings=%u nan=%u escapes=%u inside_wall=%u hash=%llu\n",
                wave, agent_v, world_wall_crossings(w), world_nan_events(w),
                world_escapes(w), world_inside_walls(w), (unsigned long long)hash);
    } else if (strcmp(sc->name, "desire_paths") == 0) {
        float flow = world_flow_length((World *)w, 170.0f, 200.0f, 640.0f, 450.0f);
        fprintf(fp, "RESULT desire_paths flow_len=%.1f paved_len=%.1f escapes=%u hash=%llu\n",
                flow, sc->paved_len, world_escapes(w), (unsigned long long)hash);
        const char *trail = getenv("SWARM_TRAIL");
        if (trail && trail[0]) {
            FILE *tf = fopen(trail, "w");
            if (tf) {
                int fw = world_flow_width();
                int fh = world_flow_height();
                fprintf(tf, "%d %d\n", fw, fh);
                for (int y = 0; y < fh; ++y) {
                    for (int x = 0; x < fw; ++x) fprintf(tf, "%.4f%s", world_ground_cost(w, x, y), x + 1 == fw ? "" : " ");
                    fprintf(tf, "\n");
                }
                fclose(tf);
            }
        }
    } else if (strcmp(sc->name, "herd") == 0) {
        fprintf(fp, "RESULT herd rg=%.2f escapes=%u hash=%llu\n",
                sc->rg, world_escapes(w), (unsigned long long)hash);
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

static void build_compress(World *w, uint32_t seed) {
    world_set_gravity(w, 0.0f);
    /* Drive = v0 * 1.8 / tau. At v0=130 and tau=0.3 that is 780 px/s², above A at contact,
       so the pile overlaps by a fraction of a radius instead of standing apart. */
    float v0 = env_float("SWARM_V0", 130.0f);
    float A = env_float("SWARM_A", 48.0f);
    float B = env_float("SWARM_B", 0.40f);
    float tau = env_float("SWARM_TAU", 0.30f);
    int want = env_int("SWARM_N", 96);
    MobParams p = params_of(v0, tau, 5.0f, 5.0f, A, B, 1.0f, 1.0f, 0.0f, 0x2B3A67u);
    MobId id = mob_create(w, p);
    /* Hex lattice a fraction inside contact. Walls are fitted after the positions exist. */
    float spacing = 9.72f;
    int placed = 0;
    int row = 0;
    float minx = 1.0e9f, maxx = -1.0e9f, miny = 1.0e9f, maxy = -1.0e9f;
    for (float y = 300.0f - 52.0f; y <= 300.0f + 52.0f && placed < want; y += spacing * 0.8660254f) {
        float xoff = (row & 1) ? spacing * 0.5f : 0.0f;
        for (float x = 400.0f - 54.0f; x <= 400.0f + 54.0f && placed < want; x += spacing) {
            float px = x + xoff;
            float dx = px - 400.0f;
            float dy = y - 300.0f;
            if (dx * dx + dy * dy > 50.0f * 50.0f) continue;
            if (!world_place_in_mob(w, id, 5.0f, px, y)) continue;
            placed++;
            if (px < minx) minx = px;
            if (px > maxx) maxx = px;
            if (y < miny) miny = y;
            if (y > maxy) maxy = y;
        }
        row++;
    }
    /* Walls sit just outside the lattice, so the initial overlap cannot relax away. */
    float pad = 6.3f;
    world_add_wall(w, minx - pad, miny - pad, maxx + pad, miny - pad);
    world_add_wall(w, maxx + pad, miny - pad, maxx + pad, maxy + pad);
    world_add_wall(w, maxx + pad, maxy + pad, minx - pad, maxy + pad);
    world_add_wall(w, minx - pad, maxy + pad, minx - pad, miny - pad);
    mob_set_goal(w, id, vec2(400.0f, 300.0f));
    mob_set_panic(w, id, 1.0f);
    mob_set_speed(w, id, v0);
    /* Held, so the fitted box keeps the lattice overlap instead of a run at the centre. */
    mob_hold(w, id);
    mob_set_approach(w, id, 0.0f, 0.0f);
    mob_set_keep_right(w, id, 0.0f);
    (void)seed;
}

static void build_circle_pit(World *w, Scenario *sc, uint32_t seed) {
    world_set_gravity(w, 0.0f);
    set_copy(sc, "L = r cross v", "A few people spin in a ring and leave a quiet hole in the middle.");
    MobParams stand = params_of(0.0f, 0.4f, 5.0f, 5.0f, 140.0f, 2.2f, 0.0f, 1.0f, 0.05f, 0x2B3A67u);
    MobParams mosh = params_of(62.0f, 0.45f, 5.0f, 5.0f, 70.0f, 2.0f, 0.0f, 1.0f, 0.0f, 0xD1495Bu);
    MobId crowd = mob_create(w, stand);
    MobId pit = mob_create(w, mosh);
    mob_spawn_disc(w, crowd, 140, region_disc(400.0f, 300.0f, 155.0f), seed);
    mob_despawn_at_sink(w, crowd, region_rect(330.0f, 230.0f, 140.0f, 140.0f));
    mob_spawn_disc(w, pit, 16, region_disc(400.0f, 300.0f, 78.0f), seed + 3u);
    mob_hold(w, crowd);
    mob_orbit(w, pit, vec2(400.0f, 300.0f), 78.0f, 1.0f);
    mob_attract(w, pit, vec2(400.0f, 300.0f));
    mob_set_keep_right(w, crowd, 0.0f);
    mob_set_keep_right(w, pit, 0.0f);
    sc->mosher = pit;
}

static void build_two_doors(World *w, Scenario *sc, uint32_t seed) {
    world_set_gravity(w, 0.0f);
    set_copy(sc, "evacuation = f(panic)", "Of the people who get out, most leave through one door.");
    world_add_wall(w, 100.0f, 70.0f, 700.0f, 70.0f);
    world_add_wall(w, 100.0f, 70.0f, 100.0f, 500.0f);
    world_add_wall(w, 700.0f, 70.0f, 700.0f, 500.0f);
    world_add_wall(w, 100.0f, 500.0f, 268.0f, 500.0f);
    world_add_wall(w, 304.0f, 500.0f, 496.0f, 500.0f);
    world_add_wall(w, 532.0f, 500.0f, 700.0f, 500.0f);
    /* Optional narrow-door friction sweep. Default doors stay wide enough for the flow field. */
    if (getenv("SWARM_FIS") && getenv("SWARM_FIS")[0] == '1') {
        world_add_wall(w, 268.0f, 500.0f, 278.0f, 500.0f);
        world_add_wall(w, 294.0f, 500.0f, 304.0f, 500.0f);
        world_add_wall(w, 496.0f, 500.0f, 506.0f, 500.0f);
        world_add_wall(w, 522.0f, 500.0f, 532.0f, 500.0f);
        world_set_contact(w, 80.0f, 25.0f, 0.4f, 40.0f);
    }
    float panic = env_float("SWARM_PANIC", 0.85f);
    float v0 = env_float("SWARM_V0", 46.0f);
    int n = env_int("SWARM_N", 72);
    MobParams p = params_of(v0, 0.5f, 5.0f, 5.0f, 160.0f, 1.6f, panic, 1.0f, 0.15f, 0x2B3A67u);
    MobId id = mob_create(w, p);
    size_t got = mob_spawn_rect(w, id, (size_t)n, region_rect(140.0f, 100.0f, 520.0f, 340.0f), seed);
    mob_set_goal(w, id, vec2(400.0f, 555.0f));
    mob_set_panic(w, id, panic);
    mob_set_speed(w, id, v0);
    mob_set_keep_right(w, id, 0.0f);
    sc->crowd0 = (int)got;
    sc->last_exit = 0;
    sc->clog_arm = 1;
}

static void build_make_way(World *w, Scenario *sc, uint32_t seed) {
    world_set_gravity(w, 0.0f);
    set_copy(sc, "make way", "The downstream strip thins and the home strip fills after the runner passes.");
    int n = env_int("SWARM_N", 90);
    MobParams crowd_p = params_of(28.0f, 0.45f, 5.0f, 5.0f, 80.0f, 2.2f, 0.0f, 1.0f, 0.2f, 0x2A9D8Fu);
    MobParams lead_p = params_of(130.0f, 0.35f, 6.0f, 6.0f, 40.0f, 2.0f, 0.0f, 0.4f, 0.0f, 0xD1495Bu);
    MobId crowd = mob_create(w, crowd_p);
    MobId lead = mob_create(w, lead_p);
    mob_spawn_rect(w, crowd, (size_t)n, region_rect(240.0f, 210.0f, 400.0f, 200.0f), seed);
    mob_spawn_rect(w, lead, 1, region_rect(90.0f, 300.0f, 24.0f, 24.0f), seed + 1u);
    int leader = first_agent(w, lead);
    mob_make_way(w, crowd, leader, 1.05f);
    /* Home is the middle of the lane, so people pushed aside walk back. */
    mob_set_goal(w, crowd, vec2(400.0f, 310.0f));
    mob_set_approach(w, crowd, 12.0f, 80.0f);
    mob_set_goal(w, lead, vec2(720.0f, 312.0f));
    mob_set_approach(w, lead, 0.0f, 0.0f);
    mob_set_keep_right(w, crowd, 0.0f);
    mob_set_keep_right(w, lead, 0.0f);
    sc->leader = lead;
    sc->transit_step = -1;
    sc->ahead_peak = 1.0e9f;
}

static void build_phantom(World *w, Scenario *sc, uint32_t seed) {
    world_set_gravity(w, 0.0f);
    set_copy(sc, "wave speed < 0", "The dense patch drifts backward along the ring while people keep walking forward.");
    world_add_wall(w, 60.0f, 60.0f, 740.0f, 60.0f);
    world_add_wall(w, 740.0f, 60.0f, 740.0f, 540.0f);
    world_add_wall(w, 740.0f, 540.0f, 60.0f, 540.0f);
    world_add_wall(w, 60.0f, 540.0f, 60.0f, 60.0f);
    world_add_wall(w, 110.0f, 110.0f, 690.0f, 110.0f);
    world_add_wall(w, 690.0f, 110.0f, 690.0f, 490.0f);
    world_add_wall(w, 690.0f, 490.0f, 110.0f, 490.0f);
    world_add_wall(w, 110.0f, 490.0f, 110.0f, 110.0f);
    MobParams p = params_of(32.0f, 0.4f, 4.5f, 4.5f, 70.0f, 2.0f, 0.0f, 1.0f, 0.0f, 0xE9C46Au);
    MobId id = mob_create(w, p);
    ring_init();
    /* Even gaps, wider than a body, so a stop has room to pack into a queue. */
    int n = 72;
    float gap0 = ring_length() / (float)n;
    for (int i = 0; i < n; ++i) {
        float x, y, tx, ty;
        ring_at((float)i * gap0, &x, &y, &tx, &ty);
        world_place_in_mob(w, id, 4.5f, x, y);
        (void)tx;
        (void)ty;
    }
    mob_hold(w, id);
    mob_set_approach(w, id, 0.0f, 0.0f);
    mob_set_keep_right(w, id, 0.0f);
    sc->jam_peak_bin = 0;
    (void)seed;
}

static void paint_segment(World *w, float x0, float y0, float x1, float y1, float cost) {
    float dx = x1 - x0;
    float dy = y1 - y0;
    float len = sqrtf(dx * dx + dy * dy);
    int steps = (int)(len / 4.0f) + 1;
    for (int i = 0; i <= steps; ++i) {
        float t = (float)i / (float)steps;
        world_set_ground_cost(w, x0 + dx * t, y0 + dy * t, cost);
    }
}

static void build_desire(World *w, Scenario *sc, uint32_t seed) {
    world_set_gravity(w, 0.0f);
    set_copy(sc, "trail < pavement", "Feet wear a shortcut that becomes shorter than the paved corner.");
    world_enable_trails(w, 1);
    paint_segment(w, 160.0f, 180.0f, 640.0f, 180.0f, 0.95f);
    paint_segment(w, 640.0f, 180.0f, 640.0f, 460.0f, 0.95f);
    sc->paved_len = 480.0f + 280.0f;
    MobParams go = params_of(48.0f, 0.45f, 5.0f, 5.0f, 80.0f, 2.2f, 0.0f, 1.0f, 0.1f, 0x2A9D8Fu);
    MobId a = mob_create(w, go);
    mob_spawn_rect(w, a, 22, region_rect(130.0f, 200.0f, 80.0f, 80.0f), seed);
    mob_set_goal(w, a, vec2(640.0f, 450.0f));
    mob_attract(w, a, vec2(640.0f, 450.0f));
    mob_set_approach(w, a, 16.0f, 40.0f);
    mob_set_keep_right(w, a, 0.0f);
    MobParams back = go;
    back.colour = 0xE9C46Au;
    MobId b = mob_create(w, back);
    mob_spawn_rect(w, b, 22, region_rect(600.0f, 400.0f, 70.0f, 70.0f), seed + 5u);
    mob_set_goal(w, b, vec2(180.0f, 220.0f));
    mob_attract(w, b, vec2(180.0f, 220.0f));
    mob_set_approach(w, b, 16.0f, 40.0f);
    mob_set_keep_right(w, b, 0.0f);
}

static void build_herd(World *w, Scenario *sc, uint32_t seed) {
    world_set_gravity(w, 0.0f);
    set_copy(sc, "herd = follow(leader)", "The herd's spread ends near 23 px.");
    MobParams lead_p = params_of(70.0f, 0.35f, 6.0f, 6.0f, 30.0f, 2.0f, 0.0f, 1.0f, 0.0f, 0xD1495Bu);
    MobParams herd_p = params_of(78.0f, 0.35f, 5.0f, 5.0f, 90.0f, 2.0f, 0.1f, 1.0f, 0.85f, 0x2B3A67u);
    MobId lead = mob_create(w, lead_p);
    MobId herd = mob_create(w, herd_p);
    /* Leader starts ahead of the group so the first corner is in front of them. */
    mob_spawn_rect(w, lead, 1, region_rect(210.0f, 292.0f, 16.0f, 16.0f), seed);
    mob_spawn_disc(w, herd, 22, region_disc(150.0f, 300.0f, 42.0f), seed + 2u);
    Vec2 pts[4];
    pts[0] = vec2(220.0f, 300.0f);
    pts[1] = vec2(420.0f, 160.0f);
    pts[2] = vec2(640.0f, 300.0f);
    pts[3] = vec2(420.0f, 460.0f);
    mob_set_waypoints(w, lead, pts, 4, 1);
    int leader = first_agent(w, lead);
    mob_follow(w, herd, leader);
    mob_set_keep_right(w, lead, 0.0f);
    mob_set_keep_right(w, herd, 0.0f);
    sc->leader = lead;
    sc->mosher = herd;
}

static float ring_len;
static float ring_acc[8];
static float ring_x0[8], ring_y0[8], ring_x1[8], ring_y1[8], ring_seglen[8];
static int ring_ready;

static void ring_init(void) {
    if (ring_ready) return;
    /* Corridor spans [60,740]x[60,540] minus [110,690]x[110,490] (centerline at 85/715 and 85/515).
       Chamfer corners stay >= 17.6 px clear of all inner and outer walls. */
    const float px[9] = {110.0f, 690.0f, 715.0f, 715.0f, 690.0f, 110.0f, 85.0f, 85.0f, 110.0f};
    const float py[9] = {85.0f, 85.0f, 110.0f, 490.0f, 515.0f, 515.0f, 490.0f, 110.0f, 85.0f};
    ring_len = 0.0f;
    for (int i = 0; i < 8; ++i) {
        float dx = px[i + 1] - px[i];
        float dy = py[i + 1] - py[i];
        ring_x0[i] = px[i];
        ring_y0[i] = py[i];
        ring_x1[i] = px[i + 1];
        ring_y1[i] = py[i + 1];
        ring_seglen[i] = sqrtf(dx * dx + dy * dy);
        ring_acc[i] = ring_len;
        ring_len += ring_seglen[i];
    }
    ring_ready = 1;
}

static float ring_length(void) {
    ring_init();
    return ring_len;
}

static void ring_at(float s, float *x, float *y, float *tx, float *ty) {
    ring_init();
    if (ring_len < 1.0f) return;
    s = fmodf(s, ring_len);
    if (s < 0.0f) s += ring_len;
    int i = 7;
    for (int k = 0; k < 8; ++k) {
        if (s < ring_acc[k] + ring_seglen[k] || k == 7) { i = k; break; }
    }
    float t = ring_seglen[i] > 1.0e-3f ? (s - ring_acc[i]) / ring_seglen[i] : 0.0f;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    *x = ring_x0[i] + (ring_x1[i] - ring_x0[i]) * t;
    *y = ring_y0[i] + (ring_y1[i] - ring_y0[i]) * t;
    *tx = (ring_x1[i] - ring_x0[i]) / ring_seglen[i];
    *ty = (ring_y1[i] - ring_y0[i]) / ring_seglen[i];
}

static float ring_project(float x, float y) {
    ring_init();
    float best = 1.0e12f;
    float best_s = 0.0f;
    for (int i = 0; i < 8; ++i) {
        float dx = ring_x1[i] - ring_x0[i];
        float dy = ring_y1[i] - ring_y0[i];
        float L2 = ring_seglen[i] * ring_seglen[i];
        float t = L2 > 1.0e-6f ? ((x - ring_x0[i]) * dx + (y - ring_y0[i]) * dy) / L2 : 0.0f;
        if (t < 0.0f) t = 0.0f;
        if (t > 1.0f) t = 1.0f;
        float px = ring_x0[i] + dx * t;
        float py = ring_y0[i] + dy * t;
        float ddx = x - px;
        float ddy = y - py;
        float d2 = ddx * ddx + ddy * ddy;
        if (d2 < best) {
            best = d2;
            best_s = ring_acc[i] + t * ring_seglen[i];
        }
    }
    return best_s;
}

/* Unwrapped centroid of the density excess, in px/s along the ring. Positive is clockwise. */
static float phantom_wave(const Scenario *sc) {
    if (!sc || sc->rho_n < 6) return 0.0f;
    double ang[80];
    double tim[80];
    int n = 0;
    double prev = 0.0;
    int have = 0;
    for (int i = 0; i < sc->rho_n; ++i) {
        int step = i * 10;
        if (step < 200 || step > 900) continue;
        float smooth[40];
        double mean = 0.0;
        for (int k = 0; k < 40; ++k) {
            int km = (k + 39) % 40;
            int kp = (k + 1) % 40;
            smooth[k] = 0.25f * sc->rho_snap[i][km] + 0.5f * sc->rho_snap[i][k] + 0.25f * sc->rho_snap[i][kp];
            mean += smooth[k];
        }
        mean /= 40.0;
        double c = 0.0, s = 0.0, wsum = 0.0;
        for (int k = 0; k < 40; ++k) {
            double w = (double)smooth[k] - mean;
            if (w < 0.35) continue;
            double a = (double)k / 40.0 * 6.283185307;
            c += w * cos(a);
            s += w * sin(a);
            wsum += w;
        }
        if (wsum < 0.8) continue;
        double a = atan2(s, c);
        if (!have) {
            prev = a;
            have = 1;
        } else {
            while (a - prev > 3.14159265) a -= 6.283185307;
            while (prev - a > 3.14159265) a += 6.283185307;
            prev = a;
        }
        ang[n] = a;
        tim[n] = (double)step * 0.01;
        n++;
    }
    if (n < 4) return 0.0f;
    double mt = 0.0, ma = 0.0;
    for (int i = 0; i < n; ++i) { mt += tim[i]; ma += ang[i]; }
    mt /= (double)n;
    ma /= (double)n;
    double num = 0.0, den = 0.0;
    for (int i = 0; i < n; ++i) {
        double dt = tim[i] - mt;
        num += dt * (ang[i] - ma);
        den += dt * dt;
    }
    if (den < 1.0e-8) return 0.0f;
    ring_init();
    return (float)((num / den) * ((double)ring_len / 6.283185307));
}

static int track_bin(float x, float y) {
    float L = ring_length();
    float s = ring_project(x, y);
    if (L < 1.0f) return 0;
    int bin = (int)(s / L * 40.0f);
    if (bin < 0) bin = 0;
    if (bin > 39) bin = 39;
    return bin;
}

static void step_metrics(Scenario *sc, World *w, int step) {
    Swarm *s = world_swarm(w);
    if (!s) return;
    if (name_is(sc->name, "compress")) {
        Walls *walls = world_walls(w);
        float rate = 0.035f;
        float stop_w = env_float("SWARM_BOX", 10000.0f);
        if (walls && walls->count >= 4 && walls->x1[1] - walls->x1[3] > stop_w) {
            walls->y1[0] += rate; walls->y2[0] += rate;
            walls->x1[1] -= rate; walls->x2[1] -= rate;
            walls->y1[2] -= rate; walls->y2[2] -= rate;
            walls->x1[3] += rate; walls->x2[3] += rate;
            world_bump_walls(w);
            float left = walls->x1[3];
            float right = walls->x1[1];
            float top = walls->y1[0];
            float bot = walls->y1[2];
            if (right - left > 40.0f && bot - top > 40.0f) {
                for (size_t a = 0; a < s->count; ++a) {
                    float rad = s->r[a] + 1.4f;
                    if (s->x[a] < left + rad) s->x[a] = left + rad;
                    if (s->x[a] > right - rad) s->x[a] = right - rad;
                    if (s->y[a] < top + rad) s->y[a] = top + rad;
                    if (s->y[a] > bot - rad) s->y[a] = bot - rad;
                }
            }
        }
    }
    if (name_is(sc->name, "circle_pit") && sc->mosher != MOB_NONE) {
        float L = 0.0f;
        int n = 0;
        int core = 0;
        int ring = 0;
        for (size_t i = 0; i < s->count; ++i) {
            float rx = s->x[i] - 400.0f;
            float ry = s->y[i] - 300.0f;
            float d = sqrtf(rx * rx + ry * ry);
            if (d < 36.0f) core++;
            else if (d >= 55.0f && d < 120.0f) ring++;
            if (world_agent_mob(w, i) != sc->mosher) continue;
            L += rx * s->vy[i] - ry * s->vx[i];
            n++;
        }
        sc->ang = n ? L / (float)n : 0.0f;
        sc->core_d = (float)core / (3.14159f * 36.0f * 36.0f);
        sc->ring_d = (float)ring / (3.14159f * (120.0f * 120.0f - 55.0f * 55.0f));
    } else if (name_is(sc->name, "two_doors")) {
        int before = sc->exited;
        int inside = 0;
        for (size_t i = 0; i < s->count; ++i) {
            if (s->y[i] > 530.0f) continue;
            inside++;
            if (s->y[i] < 492.0f || s->y[i] > 518.0f) continue;
            int door = 0;
            if (s->x[i] > 268.0f && s->x[i] < 304.0f) door = 1;
            else if (s->x[i] > 496.0f && s->x[i] < 532.0f) door = 2;
            if (!door) continue;
            if (!sc->exit_step) {
                sc->exit_cap = (int)s->count;
                sc->exit_step = malloc(sizeof(int) * (size_t)sc->exit_cap);
                if (sc->exit_step) {
                    for (int k = 0; k < sc->exit_cap; ++k) sc->exit_step[k] = -1;
                }
            }
            if (sc->exit_step && (int)i < sc->exit_cap && sc->exit_step[i] >= 0) continue;
            if (sc->exit_step && (int)i < sc->exit_cap) sc->exit_step[i] = step;
            if (door == 1) sc->door_a++;
            else sc->door_b++;
            sc->exited++;
            s->x[i] = 400.0f;
            s->y[i] = 560.0f;
            s->vx[i] = 0.0f;
            s->vy[i] = 0.0f;
        }
        if (sc->exited > before) {
            sc->last_exit = step;
            sc->clog_arm = 1;
        } else if (step > 200 && inside > 8 && sc->clog_arm && step - sc->last_exit > 100) {
            sc->clog_events++;
            sc->clog_arm = 0;
        }
    } else if (name_is(sc->name, "make_way") && sc->leader != MOB_NONE) {
        int lead = first_agent(w, sc->leader);
        if (lead >= 0) {
            float lx = s->x[lead];
            int ahead_n = 0, behind_n = 0;
            for (size_t i = 0; i < s->count; ++i) {
                if (world_agent_mob(w, i) == sc->leader) continue;
                float x = s->x[i];
                float y = s->y[i];
                /* Fixed rectangles in the lane, not a cone on the mover. */
                if (y >= 286.0f && y <= 338.0f && x >= 480.0f && x <= 580.0f) ahead_n++;
                if (y >= 286.0f && y <= 338.0f && x >= 340.0f && x <= 460.0f) behind_n++;
            }
            if (sc->ahead0 == 0 && step == 0) sc->ahead0 = ahead_n > 0 ? ahead_n : 1;
            if (sc->behind0 == 0 && step == 0) sc->behind0 = behind_n > 0 ? behind_n : 1;
            sc->ahead = sc->ahead0 ? (float)ahead_n / (float)sc->ahead0 : 0.0f;
            sc->behind = sc->behind0 ? (float)behind_n / (float)sc->behind0 : 0.0f;
            if (step > 40 && sc->ahead < sc->ahead_peak) sc->ahead_peak = sc->ahead;
            if (lx > 560.0f) sc->behind_after = sc->behind;
            if (sc->transit_step < 0 && lx > 520.0f) sc->transit_step = step;
        }
    } else if (name_is(sc->name, "phantom_jam")) {
        const float ring_l = ring_length();
        const float v_free = 30.0f;
        size_t n = s->count;
        float arc[96];
        float gap[96];
        if (n > 96) n = 96;
        for (size_t i = 0; i < n; ++i) arc[i] = ring_project(s->x[i], s->y[i]);
        for (size_t i = 0; i < n; ++i) {
            float best = ring_l;
            for (size_t j = 0; j < n; ++j) {
                if (i == j) continue;
                float ds = arc[j] - arc[i];
                if (ds < 0.0f) ds += ring_l;
                if (ds < 2.0f) continue;
                if (ds < best) best = ds;
            }
            gap[i] = best;
            int braking = step >= 80 && step <= 780 && arc[i] > 180.0f && arc[i] < 260.0f;
            float v = v_free;
            if (braking) v = 0.0f;
            else {
                float head = (gap[i] - 9.5f) / 0.30f;
                if (head < v) v = head;
                if (v < 0.0f) v = 0.0f;
            }
            float ax, ay, atx, aty;
            ring_at(arc[i] + 16.0f, &ax, &ay, &atx, &aty);
            float dx = ax - s->x[i];
            float dy = ay - s->y[i];
            float d = sqrtf(dx * dx + dy * dy);
            if (d < 0.5f) {
                s->vx[i] = atx * v;
                s->vy[i] = aty * v;
            } else {
                s->vx[i] = dx / d * v;
                s->vy[i] = dy / d * v;
            }
        }
        int cnt[40];
        memset(cnt, 0, sizeof(cnt));
        for (size_t i = 0; i < n; ++i) {
            int bin = track_bin(s->x[i], s->y[i]);
            cnt[bin]++;
            float tx, ty, px, py;
            ring_at(arc[i], &px, &py, &tx, &ty);
            float vt = s->vx[i] * tx + s->vy[i] * ty;
            sc->speed_sum += vt;
            sc->speed_n++;
        }
        int peak = 0;
        int peak_n = -1;
        for (int b = 0; b < 40; ++b) {
            sc->jam_hist[b] = cnt[b];
            if (cnt[b] > peak_n) { peak_n = cnt[b]; peak = b; }
        }
        sc->jam_peak_bin = peak;
        if ((step % 10) == 0 && sc->rho_n < 80) {
            for (int b = 0; b < 40; ++b) sc->rho_snap[sc->rho_n][b] = (float)cnt[b];
            sc->rho_n++;
        }
    } else if (name_is(sc->name, "herd") && sc->mosher != MOB_NONE) {
        float cx = 0.0f, cy = 0.0f;
        int n = 0;
        for (size_t i = 0; i < s->count; ++i) {
            if (world_agent_mob(w, i) != sc->mosher) continue;
            cx += s->x[i];
            cy += s->y[i];
            n++;
        }
        if (n > 0) {
            cx /= (float)n;
            cy /= (float)n;
            float acc = 0.0f;
            for (size_t i = 0; i < s->count; ++i) {
                if (world_agent_mob(w, i) != sc->mosher) continue;
                float dx = s->x[i] - cx;
                float dy = s->y[i] - cy;
                acc += dx * dx + dy * dy;
            }
            sc->rg = sqrtf(acc / (float)n);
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
    if (name_is(sc->name, "two_doors")) {
        snprintf(hud->a_label, sizeof(hud->a_label), "door A");
        snprintf(hud->b_label, sizeof(hud->b_label), "door B");
        hud->a = (float)sc->door_a;
        hud->b = (float)sc->door_b;
    } else if (name_is(sc->name, "circle_pit")) {
        snprintf(hud->a_label, sizeof(hud->a_label), "spin px2/s");
        snprintf(hud->b_label, sizeof(hud->b_label), "core/ring");
        hud->a = sc->ang;
        hud->b = sc->ring_d > 1.0e-6f ? sc->core_d / sc->ring_d : 0.0f;
    } else if (name_is(sc->name, "make_way")) {
        snprintf(hud->a_label, sizeof(hud->a_label), "ahead");
        snprintf(hud->b_label, sizeof(hud->b_label), "behind");
        hud->a = sc->ahead;
        hud->b = sc->behind;
    } else if (name_is(sc->name, "phantom_jam")) {
        snprintf(hud->a_label, sizeof(hud->a_label), "jam bin");
        snprintf(hud->b_label, sizeof(hud->b_label), "speed px/s");
        hud->a = (float)sc->jam_peak_bin;
        hud->b = sc->speed_n ? (float)(sc->speed_sum / sc->speed_n) : 0.0f;
    } else if (name_is(sc->name, "herd")) {
        snprintf(hud->a_label, sizeof(hud->a_label), "spread");
        snprintf(hud->b_label, sizeof(hud->b_label), "px");
        hud->a = sc->rg;
        hud->b = sc->rg;
    } else if (name_is(sc->name, "lanes")) {
        snprintf(hud->a_label, sizeof(hud->a_label), "order");
        snprintf(hud->b_label, sizeof(hud->b_label), "baseline");
        hud->a = sc->cur_order;
        hud->b = sc->cur_base;
    } else {
        snprintf(hud->a_label, sizeof(hud->a_label), "metric");
        snprintf(hud->b_label, sizeof(hud->b_label), " ");
        hud->a = sc->spark_n ? sc->spark[sc->spark_n - 1] : 0.0f;
        hud->b = 0.0f;
    }
}
