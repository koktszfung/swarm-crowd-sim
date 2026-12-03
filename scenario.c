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

static int name_is(const char *name, const char *want) {
    return name && strcmp(name, want) == 0;
}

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
    MobParams p = params_of(130.0f, 0.45f, 7.0f, 7.0f, 40.0f, 2.0f, 0.0f, 1.0f, 0.0f, 0xFFD23A);
    MobId id = mob_create(w, p);
    mob_spawn_rect(w, id, 1, region_rect(96.0f, 468.0f, 28.0f, 28.0f), seed);
    mob_set_goal(w, id, vec2(680.0f, 480.0f));
    mob_set_speed(w, id, 130.0f);
    mob_set_panic(w, id, 0.0f);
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
    Region box = region_rect(70.0f, 248.0f, 660.0f, 124.0f);
    size_t na = mob_spawn_rect(w, a, 40, box, seed);
    size_t nb = mob_spawn_rect(w, b, 40, box, seed + 17u);
    if (na < 40 || nb < 40) fprintf(stderr, "lanes spawned %zu and %zu\n", na, nb);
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
    } else {
        fprintf(stderr, "Unknown scenario '%s'\n", name);
        free(sc);
        return NULL;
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

void scenario_free(Scenario *scenario) { free(scenario); }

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
    if (sc->lane_a == MOB_NONE) return;
    float order = 0.0f;
    float baseline = 0.0f;
    sc->cur_valid = measure_lanes(sc, w, &order, &baseline);
    if (!sc->cur_valid) {
        sc->cur_order = 0.0f;
        sc->cur_base = 0.0f;
        sc->cur_gap = 0.0f;
        return;
    }
    sc->cur_order = order;
    sc->cur_base = baseline;
    sc->cur_gap = order - baseline;
    if (sc->cur_gap > sc->best_gap) {
        sc->best_gap = sc->cur_gap;
        sc->best_order = order;
        sc->best_base = baseline;
        sc->best_step = step;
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
                "RESULT door min_dist=%.3f reached=%d crossings=%u nan=%u overlap_peak=%.5f hash=%llu\n",
                sc->min_goal_dist, reached, world_wall_crossings(w), world_nan_events(w),
                world_overlap_peak(w), (unsigned long long)hash);
    } else if (strcmp(sc->name, "settle") == 0) {
        int pass = world_overlap_peak(w) < 0.2f && world_nan_events(w) == 0;
        fprintf(fp, "RESULT settle overlap_peak=%.5f nan=%u pass=%d agents=%zu hash=%llu\n",
                world_overlap_peak(w), world_nan_events(w), pass, world_swarm((World *)w)->count,
                (unsigned long long)hash);
    } else if (strcmp(sc->name, "lanes") == 0) {
        int pass = sc->best_order >= 0.70f && sc->best_gap >= 0.18f && world_nan_events(w) == 0;
        fprintf(fp, "RESULT lanes order=%.4f baseline=%.4f gap=%.4f step=%d nan=%u pass=%d hash=%llu\n",
                sc->best_order, sc->best_base, sc->best_gap, sc->best_step, world_nan_events(w), pass,
                (unsigned long long)hash);
    } else if (strcmp(sc->name, "funnel") == 0) {
        Census c = scenario_funnel_census(w);
        size_t n = world_swarm((World *)w)->count;
        int pass = n > 0 && c.below_floor == 0 && c.in_beaker * 4 >= n * 3;
        fprintf(fp,
                "RESULT funnel agents=%zu in_beaker=%zu below_floor=%zu above_mouth=%zu elsewhere=%zu crossings=%u pass=%d hash=%llu\n",
                n, c.in_beaker, c.below_floor, c.above_mouth, c.elsewhere,
                world_wall_crossings(w), pass, (unsigned long long)hash);
    } else {
        fprintf(fp, "RESULT %s agents=%zu nan=%u crossings=%u overlap_peak=%.5f hash=%llu\n",
                sc->name, world_swarm((World *)w)->count, world_nan_events(w),
                world_wall_crossings(w), world_overlap_peak(w), (unsigned long long)hash);
    }
}
