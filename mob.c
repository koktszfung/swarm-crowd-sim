#include "mob.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define MOB_MAX 64
#define FLOW_CELL 8.0f
#define FLOW_W 100
#define FLOW_H 75
#define FLOW_N (FLOW_W * FLOW_H)
#define FLOW_CACHE 6
#define HEAP_MAX (FLOW_N * 8)

#define MODE_NONE 0
#define MODE_GOAL 1
#define MODE_WAYPOINTS 2
#define MODE_HOLD 3
#define MODE_STOP 4

#define CONTACT_K 5.0f
#define CONTACT_C 7.5f
#define CONTACT_MU 0.1f
#define ANISO_LAMBDA 0.25f

static float aniso_lambda(void) {
    static int ready;
    static float value;
    if (!ready) {
        const char *env = getenv("SWARM_ANISO");
        value = (env && env[0]) ? strtof(env, NULL) : ANISO_LAMBDA;
        if (value < 0.0f) value = 0.0f;
        if (value > 1.0f) value = 1.0f;
        ready = 1;
    }
    return value;
}

static float velocity_noise(void) {
    static int ready;
    static float value;
    if (!ready) {
        const char *env = getenv("SWARM_VNOISE");
        value = (env && env[0]) ? strtof(env, NULL) : 0.0f;
        if (value < 0.0f) value = 0.0f;
        ready = 1;
    }
    return value;
}
#define STOP_RADIUS 14.0f
#define SLOW_RADIUS 200.0f
#define MOB_ACCEL_MAX 4000.0f
#define MOB_SPEED_MAX 220.0f

typedef struct {
    int valid;
    int epoch;
    int cost_epoch;
    int gx, gy;
    float *dist;
    float *dx;
    float *dy;
} FlowField;

typedef struct {
    int alive;
    MobParams params;
    int mode;
    float goal_x, goal_y;
    Vec2 *wp;
    size_t wp_n;
    size_t wp_i;
    int wp_loop;
    int leader;
    int orbit;
    float orbit_x, orbit_y, orbit_r, orbit_dir;
    int attract;
    float attract_x, attract_y;
    int flee;
    float flee_x, flee_y, flee_r;
    int disperse;
    float disperse_x, disperse_y, disperse_s, disperse_t;
    int mover;
    float cone;
    float keep_right;
    float stop_radius; /* < 0 uses STOP_RADIUS; 0 disables */
    float slow_radius; /* < 0 uses SLOW_RADIUS; 0 disables */
    float centroid_x, centroid_y;
    int centroid_n;
} Mob;

typedef struct {
    float d;
    int i;
} HeapNode;

#define NEAR_CELL 8.0f
#define NEAR_W 104
#define NEAR_H 80
#define NEAR_N (NEAR_W * NEAR_H)

struct World {
    Swarm *swarm;
    Walls *walls;
    HashGrid *hashgrid;
    int *agent_mob;
    float *desx;
    float *desy;
    float *spd;
    size_t map_cap;
    uint32_t rng;
    float gravity;
    int wall_epoch;
    int blocked_epoch;
    uint8_t *blocked;
    uint8_t *blocked_tmp;
    FlowField flow[FLOW_CACHE];
    int flow_clock;
    HeapNode *heap;
    Mob mobs[MOB_MAX];
    uint32_t crossings;
    uint32_t nan_events;
    uint32_t escapes;
    uint32_t inside_wall;
    uint32_t touching_peak;
    uint32_t clamp_hits;
    float clamp_peak_ratio;
    int clamp_contacts; /* 1 = old order, clamp after contacts too */
    float overlap_peak;
    float overlap_now;
    uint32_t overlap_hist[128];
    uint64_t overlap_samples;
    float *ground; /* per-cell traversal cost, 1 = default */
    int trails;
    int cost_epoch;
    int skip_metrics;
    float contact_k;
    float contact_c;
    float contact_mu;
    float contact_kappa;
    double last_step_ms;
    float *pressure;
    size_t *near_idx;
    int *near_cell;
    int near_off[NEAR_N + 1];
    size_t near_cap;
    int near_on;
    float near_rmax;
    float near_bmax;
};

static int mob_ok(const World *w, MobId id) {
    return w && id >= 0 && id < MOB_MAX && w->mobs[id].alive;
}

static Mob *mob_ptr(World *w, MobId id) {
    if (!mob_ok(w, id)) return NULL;
    return &w->mobs[id];
}

static const Mob *mob_ptr_c(const World *w, MobId id) {
    if (!mob_ok(w, id)) return NULL;
    return &w->mobs[id];
}

static uint32_t rng_u32(uint32_t *s) {
    uint32_t x = *s;
    if (x == 0) x = 0x6D2B79F5u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return x;
}

static float rng_unit(uint32_t *s) {
    return (float)(rng_u32(s) >> 8) * (1.0f / 16777216.0f);
}

float world_randf(World *world) {
    if (!world) return 0.0f;
    return rng_unit(&world->rng);
}

float world_randf_range(World *world, float a, float b) {
    return a + (b - a) * world_randf(world);
}

static int ensure_maps(World *w) {
    size_t cap = w->swarm->capacity;
    if (w->map_cap >= cap) return 1;
    int *mob = realloc(w->agent_mob, sizeof(int) * cap);
    if (!mob) return 0;
    w->agent_mob = mob;
    float *dx = realloc(w->desx, sizeof(float) * cap);
    if (!dx) return 0;
    w->desx = dx;
    float *dy = realloc(w->desy, sizeof(float) * cap);
    if (!dy) return 0;
    w->desy = dy;
    float *sp = realloc(w->spd, sizeof(float) * cap);
    if (!sp) return 0;
    w->spd = sp;
    float *pr = realloc(w->pressure, sizeof(float) * cap);
    if (!pr) return 0;
    w->pressure = pr;
    for (size_t i = w->map_cap; i < cap; ++i) {
        w->agent_mob[i] = MOB_NONE;
        w->desx[i] = 0.0f;
        w->pressure[i] = 0.0f;
        w->desy[i] = 0.0f;
        w->spd[i] = 0.0f;
    }
    w->map_cap = cap;
    return 1;
}

static int alloc_flow(World *w) {
    w->blocked = calloc(FLOW_N, 1);
    w->blocked_tmp = calloc(FLOW_N, 1);
    w->heap = malloc(sizeof(HeapNode) * HEAP_MAX);
    w->ground = malloc(sizeof(float) * FLOW_N);
    if (!w->blocked || !w->blocked_tmp || !w->heap || !w->ground) return 0;
    for (int i = 0; i < FLOW_N; ++i) w->ground[i] = 1.0f;
    for (int i = 0; i < FLOW_CACHE; ++i) {
        w->flow[i].dist = malloc(sizeof(float) * FLOW_N);
        w->flow[i].dx = malloc(sizeof(float) * FLOW_N);
        w->flow[i].dy = malloc(sizeof(float) * FLOW_N);
        if (!w->flow[i].dist || !w->flow[i].dx || !w->flow[i].dy) return 0;
        w->flow[i].valid = 0;
    }
    return 1;
}

World *world_create(size_t agent_capacity, size_t wall_capacity) {
    if (agent_capacity < 1) agent_capacity = 1;
    if (wall_capacity < 1) wall_capacity = 1;
    World *w = calloc(1, sizeof(*w));
    if (!w) return NULL;
    w->swarm = swarm_create(agent_capacity);
    w->walls = walls_create(wall_capacity);
    w->hashgrid = hashgrid_create(16384, 256, CELL_DIM);
    w->blocked_epoch = -1;
    w->rng = 0x9E3779B9u;
    for (int i = 0; i < MOB_MAX; ++i) {
        w->mobs[i].leader = -1;
        w->mobs[i].mover = -1;
    }
    if (!w->swarm || !w->walls || !w->hashgrid || !alloc_flow(w) || !ensure_maps(w)) {
        world_destroy(w);
        return NULL;
    }
    const char *clamp_env = getenv("SWARM_CLAMP_CONTACTS");
    if (clamp_env && clamp_env[0] == '1') w->clamp_contacts = 1;
    w->contact_k = CONTACT_K;
    w->contact_c = CONTACT_C;
    w->contact_mu = CONTACT_MU;
    w->contact_kappa = 0.0f;
    return w;
}

void world_destroy(World *world) {
    if (!world) return;
    for (int i = 0; i < MOB_MAX; ++i) free(world->mobs[i].wp);
    for (int i = 0; i < FLOW_CACHE; ++i) {
        free(world->flow[i].dist);
        free(world->flow[i].dx);
        free(world->flow[i].dy);
    }
    free(world->heap);
    free(world->blocked);
    free(world->blocked_tmp);
    free(world->ground);
    free(world->agent_mob);
    free(world->desx);
    free(world->desy);
    free(world->spd);
    free(world->pressure);
    free(world->near_idx);
    free(world->near_cell);
    hashgrid_destroy(world->hashgrid);
    swarm_destroy(world->swarm);
    walls_destroy(world->walls);
    free(world);
}

void world_seed(World *world, uint32_t seed) {
    if (!world) return;
    world->rng = seed ? seed : 0x9E3779B9u;
}

void world_set_gravity(World *world, float gravity) {
    if (world) world->gravity = gravity;
}

void world_add_wall(World *world, float x1, float y1, float x2, float y2) {
    if (!world) return;
    walls_add(world->walls, x1, y1, x2, y2);
    world->wall_epoch++;
}

void world_bump_walls(World *world) {
    if (world) world->wall_epoch++;
}

void world_add_agent(World *world, float r, float x, float y, float vx, float vy) {
    if (!world) return;
    size_t before = world->swarm->count;
    swarm_add(world->swarm, r, x, y, vx, vy, 0.0f, 0.0f);
    if (!ensure_maps(world)) return;
    if (world->swarm->count > before) world->agent_mob[before] = MOB_NONE;
}

size_t world_place_in_mob(World *world, MobId id, float r, float x, float y) {
    if (!world || !mob_ptr(world, id)) return 0;
    size_t before = world->swarm->count;
    swarm_add(world->swarm, r, x, y, 0.0f, 0.0f, 0.0f, 0.0f);
    if (!ensure_maps(world)) return 0;
    if (world->swarm->count == before) return 0;
    world->agent_mob[before] = id;
    return 1;
}

Swarm *world_swarm(World *world) { return world ? world->swarm : NULL; }
Walls *world_walls(World *world) { return world ? world->walls : NULL; }
HashGrid *world_hashgrid(World *world) { return world ? world->hashgrid : NULL; }

uint32_t world_wall_crossings(const World *world) { return world ? world->crossings : 0; }
uint32_t world_nan_events(const World *world) { return world ? world->nan_events : 0; }
float world_overlap_peak(const World *world) { return world ? world->overlap_peak : 0.0f; }
float world_overlap_now(const World *world) { return world ? world->overlap_now : 0.0f; }
void world_reset_overlap_peak(World *world) {
    if (world) world->overlap_peak = 0.0f;
}
uint32_t world_touching_peak(const World *world) { return world ? world->touching_peak : 0; }
uint32_t world_escapes(const World *world) { return world ? world->escapes : 0; }
uint32_t world_inside_walls(const World *world) { return world ? world->inside_wall : 0; }
double world_last_step_ms(const World *world) { return world ? world->last_step_ms : 0.0; }
uint32_t world_clamp_hits(const World *world) { return world ? world->clamp_hits : 0; }
float world_clamp_peak_ratio(const World *world) { return world ? world->clamp_peak_ratio : 0.0f; }

float world_overlap_p99(const World *world) {
    if (!world || world->overlap_samples == 0) return 0.0f;
    uint64_t target = (world->overlap_samples * 99ull) / 100ull;
    if (target < 1) target = 1;
    uint64_t acc = 0;
    for (int i = 0; i < 128; ++i) {
        acc += world->overlap_hist[i];
        if (acc >= target) return ((float)i + 0.5f) / 128.0f;
    }
    return 1.0f;
}

MobId world_agent_mob(const World *world, size_t agent) {
    if (!world || agent >= world->swarm->count || agent >= world->map_cap) return MOB_NONE;
    return world->agent_mob[agent];
}

int world_mob_slots(void) { return MOB_MAX; }

bool mob_alive(const World *world, MobId id) { return mob_ok(world, id); }

MobParams mob_params(const World *world, MobId id) {
    MobParams z;
    memset(&z, 0, sizeof(z));
    const Mob *m = mob_ptr_c(world, id);
    if (!m) return z;
    return m->params;
}

bool mob_goal_point(const World *world, MobId id, Vec2 *out) {
    const Mob *m = mob_ptr_c(world, id);
    if (!m || !out) return false;
    if (m->mode == MODE_GOAL) {
        out->x = m->goal_x;
        out->y = m->goal_y;
        return true;
    }
    if (m->mode == MODE_WAYPOINTS && m->wp && m->wp_i < m->wp_n) {
        *out = m->wp[m->wp_i];
        return true;
    }
    return false;
}

void mob_rgb(const World *world, MobId id, uint8_t *r, uint8_t *g, uint8_t *b) {
    const Mob *m = mob_ptr_c(world, id);
    uint32_t c = m ? m->params.colour : 0xFFFFFFu;
    if (c == 0) c = 0xFFFFFFu;
    if (r) *r = (uint8_t)((c >> 16) & 255u);
    if (g) *g = (uint8_t)((c >> 8) & 255u);
    if (b) *b = (uint8_t)(c & 255u);
}

void agentset_free(AgentSet *set) {
    if (!set) return;
    free(set->agents);
    set->agents = NULL;
    set->count = 0;
}

static void unassign_mob(World *w, MobId id) {
    for (size_t i = 0; i < w->swarm->count && i < w->map_cap; ++i) {
        if (w->agent_mob[i] == id) w->agent_mob[i] = MOB_NONE;
    }
}

static void retarget_index(World *w, int removed, int moved) {
    for (int i = 0; i < MOB_MAX; ++i) {
        if (!w->mobs[i].alive) continue;
        if (w->mobs[i].leader == removed) w->mobs[i].leader = -1;
        else if (moved >= 0 && w->mobs[i].leader == moved) w->mobs[i].leader = removed;
        if (w->mobs[i].mover == removed) w->mobs[i].mover = -1;
        else if (moved >= 0 && w->mobs[i].mover == moved) w->mobs[i].mover = removed;
    }
}

static void remove_agent_at(World *w, size_t i) {
    Swarm *s = w->swarm;
    if (i >= s->count) return;
    size_t last = s->count - 1;
    int removed = (int)i;
    int moved = (i != last) ? (int)last : -1;
    retarget_index(w, removed, moved);
    if (i != last && i < w->map_cap && last < w->map_cap) w->agent_mob[i] = w->agent_mob[last];
    if (last < w->map_cap) w->agent_mob[last] = MOB_NONE;
    swarm_remove(s, i);
}

MobId mob_create(World *world, MobParams params) {
    if (!world) return MOB_NONE;
    if (params.tau < 0.05f) params.tau = 0.05f;
    if (params.B < 0.05f) params.B = 0.05f;
    if (params.r_min < 1.0f) params.r_min = 1.0f;
    if (params.r_max < params.r_min) params.r_max = params.r_min;
    if (params.r_max * 2.0f > CELL_DIM) params.r_max = CELL_DIM * 0.5f;
    if (params.r_min > params.r_max) params.r_min = params.r_max;
    if (params.panic < 0.0f) params.panic = 0.0f;
    if (params.panic > 1.0f) params.panic = 1.0f;
    if (params.aggression < 0.0f) params.aggression = 0.0f;
    if (params.cohesion < 0.0f) params.cohesion = 0.0f;
    for (int i = 0; i < MOB_MAX; ++i) {
        if (world->mobs[i].alive) continue;
        Mob *m = &world->mobs[i];
        free(m->wp);
        memset(m, 0, sizeof(*m));
        m->alive = 1;
        m->params = params;
        m->leader = -1;
        m->mover = -1;
        m->mode = MODE_NONE;
        m->keep_right = 0.0f;
        m->stop_radius = -1.0f;
        m->slow_radius = -1.0f;
        return i;
    }
    fprintf(stderr, "mob_create: mob limit reached\n");
    return MOB_NONE;
}

static int point_in_region(Region region, int disc, float x, float y, float r) {
    if (disc) {
        float dx = x - region.x;
        float dy = y - region.y;
        float lim = region.w - r;
        if (lim < 0.0f) return 0;
        return dx * dx + dy * dy <= lim * lim;
    }
    return x >= region.x + r && y >= region.y + r &&
           x <= region.x + region.w - r && y <= region.y + region.h - r;
}

static int overlaps_any(const Swarm *s, float x, float y, float r) {
    for (size_t i = 0; i < s->count; ++i) {
        float dx = s->x[i] - x;
        float dy = s->y[i] - y;
        float gap = (s->r[i] + r) * 1.02f;
        if (dx * dx + dy * dy < gap * gap) return 1;
    }
    return 0;
}

static int overlaps_wall(const Walls *walls, float x, float y, float r) {
    if (!walls) return 0;
    float r2 = r * r;
    for (size_t i = 0; i < walls->count; ++i) {
        float sx = walls->x2[i] - walls->x1[i];
        float sy = walls->y2[i] - walls->y1[i];
        float len2 = sx * sx + sy * sy;
        float t = 0.0f;
        if (len2 > 1e-12f) {
            t = ((x - walls->x1[i]) * sx + (y - walls->y1[i]) * sy) / len2;
            if (t < 0.0f) t = 0.0f;
            else if (t > 1.0f) t = 1.0f;
        }
        float cx = walls->x1[i] + t * sx;
        float cy = walls->y1[i] + t * sy;
        float dx = x - cx;
        float dy = y - cy;
        if (dx * dx + dy * dy < r2) return 1;
    }
    return 0;
}

static size_t spawn_agents(World *w, MobId id, size_t n, Region region, int disc, uint32_t seed) {
    Mob *m = mob_ptr(w, id);
    if (!m || n == 0) return 0;
    uint32_t rng = seed ? seed : 0xA341316Cu;
    size_t placed = 0;
    int attempts = 0;
    int limit = (int)n * 80;
    if (limit < 200) limit = 200;
    while (placed < n && attempts < limit) {
        attempts++;
        float u = rng_unit(&rng);
        float radius = m->params.r_min + (m->params.r_max - m->params.r_min) * u;
        float x, y;
        if (disc) {
            float ang = rng_unit(&rng) * 6.2831853f;
            float rad = sqrtf(rng_unit(&rng)) * region.w;
            x = region.x + cosf(ang) * rad;
            y = region.y + sinf(ang) * rad;
        } else {
            x = region.x + rng_unit(&rng) * region.w;
            y = region.y + rng_unit(&rng) * region.h;
        }
        if (!point_in_region(region, disc, x, y, radius)) continue;
        if (x - radius < 0.0f || y - radius < 0.0f ||
            x + radius > (float)WIN_WIDTH || y + radius > (float)WIN_HEIGHT) continue;
        if (overlaps_any(w->swarm, x, y, radius)) continue;
        if (overlaps_wall(w->walls, x, y, radius)) continue;
        size_t before = w->swarm->count;
        swarm_add(w->swarm, radius, x, y, 0.0f, 0.0f, 0.0f, 0.0f);
        if (!ensure_maps(w)) break;
        if (w->swarm->count == before) break;
        w->agent_mob[before] = id;
        placed++;
    }
    return placed;
}

size_t mob_spawn_rect(World *w, MobId id, size_t n, Region region, uint32_t seed) {
    return spawn_agents(w, id, n, region, 0, seed);
}

size_t mob_spawn_disc(World *w, MobId id, size_t n, Region region, uint32_t seed) {
    return spawn_agents(w, id, n, region, 1, seed);
}

static int in_rect(Region region, float x, float y) {
    return x >= region.x && y >= region.y && x <= region.x + region.w && y <= region.y + region.h;
}

size_t mob_despawn_at_sink(World *w, MobId id, Region region) {
    if (!mob_ptr(w, id)) return 0;
    size_t removed = 0;
    for (size_t i = w->swarm->count; i-- > 0;) {
        if (i >= w->map_cap || w->agent_mob[i] != id) continue;
        if (!in_rect(region, w->swarm->x[i], w->swarm->y[i])) continue;
        remove_agent_at(w, i);
        removed++;
    }
    return removed;
}

void mob_destroy(World *w, MobId id) {
    Mob *m = mob_ptr(w, id);
    if (!m) return;
    unassign_mob(w, id);
    free(m->wp);
    m->wp = NULL;
    m->alive = 0;
    m->leader = -1;
    m->mover = -1;
}

static AgentSet select_into(World *w, int (*pred)(const Swarm *, size_t, const void *), const void *ctx) {
    AgentSet set;
    set.agents = NULL;
    set.count = 0;
    if (!w) return set;
    size_t n = 0;
    for (size_t i = 0; i < w->swarm->count; ++i) {
        if (pred(w->swarm, i, ctx)) n++;
    }
    if (n == 0) return set;
    set.agents = malloc(sizeof(size_t) * n);
    if (!set.agents) return set;
    for (size_t i = 0; i < w->swarm->count; ++i) {
        if (!pred(w->swarm, i, ctx)) continue;
        set.agents[set.count++] = i;
    }
    return set;
}

typedef struct { float x0, y0, x1, y1; } RectCtx;
typedef struct { float x, y, r2; } RadCtx;

static int pred_rect(const Swarm *s, size_t i, const void *ctx) {
    const RectCtx *r = ctx;
    return s->x[i] >= r->x0 && s->x[i] <= r->x1 && s->y[i] >= r->y0 && s->y[i] <= r->y1;
}

static int pred_rad(const Swarm *s, size_t i, const void *ctx) {
    const RadCtx *r = ctx;
    float dx = s->x[i] - r->x;
    float dy = s->y[i] - r->y;
    return dx * dx + dy * dy <= r->r2;
}

AgentSet select_rect(World *w, Region region) {
    RectCtx ctx;
    ctx.x0 = region.x;
    ctx.y0 = region.y;
    ctx.x1 = region.x + region.w;
    ctx.y1 = region.y + region.h;
    if (ctx.x1 < ctx.x0) { float t = ctx.x0; ctx.x0 = ctx.x1; ctx.x1 = t; }
    if (ctx.y1 < ctx.y0) { float t = ctx.y0; ctx.y0 = ctx.y1; ctx.y1 = t; }
    return select_into(w, pred_rect, &ctx);
}

AgentSet select_radius(World *w, float x, float y, float radius) {
    RadCtx ctx;
    ctx.x = x;
    ctx.y = y;
    ctx.r2 = radius * radius;
    return select_into(w, pred_rad, &ctx);
}

MobId mob_from_selection(World *w, const AgentSet *set, MobParams params) {
    if (!w || !set || set->count == 0) return MOB_NONE;
    MobId id = mob_create(w, params);
    if (id == MOB_NONE) return MOB_NONE;
    for (size_t i = 0; i < set->count; ++i) {
        size_t a = set->agents[i];
        if (a >= w->swarm->count || a >= w->map_cap) continue;
        w->agent_mob[a] = id;
    }
    return id;
}

MobId mob_merge(World *w, MobId dst, MobId src) {
    if (!mob_ptr(w, dst) || !mob_ptr(w, src) || dst == src) return MOB_NONE;
    for (size_t i = 0; i < w->swarm->count && i < w->map_cap; ++i) {
        if (w->agent_mob[i] == src) w->agent_mob[i] = dst;
    }
    mob_destroy(w, src);
    return dst;
}

MobId mob_split(World *w, MobId id, const AgentSet *set) {
    Mob *src = mob_ptr(w, id);
    if (!src || !set || set->count == 0) return MOB_NONE;
    MobId nid = mob_create(w, src->params);
    if (nid == MOB_NONE) return MOB_NONE;
    for (size_t i = 0; i < set->count; ++i) {
        size_t a = set->agents[i];
        if (a >= w->swarm->count || a >= w->map_cap) continue;
        if (w->agent_mob[a] != id) continue;
        w->agent_mob[a] = nid;
    }
    return nid;
}

void mob_set_goal(World *w, MobId id, Vec2 pt) {
    Mob *m = mob_ptr(w, id);
    if (!m) return;
    m->mode = MODE_GOAL;
    m->goal_x = pt.x;
    m->goal_y = pt.y;
}

void mob_set_waypoints(World *w, MobId id, const Vec2 *pts, size_t n, int loop) {
    Mob *m = mob_ptr(w, id);
    if (!m || !pts || n == 0) return;
    if (n > 64) n = 64;
    Vec2 *copy = malloc(sizeof(Vec2) * n);
    if (!copy) return;
    memcpy(copy, pts, sizeof(Vec2) * n);
    free(m->wp);
    m->wp = copy;
    m->wp_n = n;
    m->wp_i = 0;
    m->wp_loop = loop ? 1 : 0;
    m->mode = MODE_WAYPOINTS;
}

void mob_hold(World *w, MobId id) {
    Mob *m = mob_ptr(w, id);
    if (!m) return;
    m->mode = MODE_HOLD;
}

void mob_stop(World *w, MobId id) {
    Mob *m = mob_ptr(w, id);
    if (!m) return;
    m->mode = MODE_STOP;
    for (size_t i = 0; i < w->swarm->count && i < w->map_cap; ++i) {
        if (w->agent_mob[i] != id) continue;
        w->swarm->vx[i] = 0.0f;
        w->swarm->vy[i] = 0.0f;
    }
}

void mob_set_speed(World *w, MobId id, float v0) {
    Mob *m = mob_ptr(w, id);
    if (!m) return;
    if (v0 < 0.0f) v0 = 0.0f;
    m->params.v0 = v0;
}

void mob_set_tau(World *w, MobId id, float tau) {
    Mob *m = mob_ptr(w, id);
    if (!m) return;
    if (tau < 0.05f) tau = 0.05f;
    m->params.tau = tau;
}

void world_set_skip_metrics(World *w, int skip) {
    if (w) w->skip_metrics = skip ? 1 : 0;
}

void world_set_contact(World *w, float k, float damping, float mu, float kappa) {
    if (!w) return;
    if (k < 0.0f) k = 0.0f;
    if (damping < 0.0f) damping = 0.0f;
    if (mu < 0.0f) mu = 0.0f;
    if (kappa < 0.0f) kappa = 0.0f;
    w->contact_k = k;
    w->contact_c = damping;
    w->contact_mu = mu;
    w->contact_kappa = kappa;
}

float world_agent_pressure(const World *w, size_t agent) {
    if (!w || !w->pressure || agent >= w->swarm->count) return 0.0f;
    return w->pressure[agent];
}

float world_agent_speed(const World *w, size_t agent) {
    if (!w || agent >= w->swarm->count) return 0.0f;
    float vx = w->swarm->vx[agent];
    float vy = w->swarm->vy[agent];
    return sqrtf(vx * vx + vy * vy);
}

void mob_follow(World *w, MobId id, int leader) {
    Mob *m = mob_ptr(w, id);
    if (!m) return;
    m->leader = leader;
}

void mob_orbit(World *w, MobId id, Vec2 centre, float radius, float dir) {
    Mob *m = mob_ptr(w, id);
    if (!m) return;
    m->orbit = 1;
    m->orbit_x = centre.x;
    m->orbit_y = centre.y;
    m->orbit_r = radius;
    m->orbit_dir = (dir >= 0.0f) ? 1.0f : -1.0f;
}

void mob_attract(World *w, MobId id, Vec2 pt) {
    Mob *m = mob_ptr(w, id);
    if (!m) return;
    m->attract = 1;
    m->attract_x = pt.x;
    m->attract_y = pt.y;
}

void mob_flee(World *w, MobId id, Vec2 pt, float radius) {
    Mob *m = mob_ptr(w, id);
    if (!m) return;
    m->flee = radius > 0.0f;
    m->flee_x = pt.x;
    m->flee_y = pt.y;
    m->flee_r = radius;
}

void mob_disperse(World *w, MobId id, Vec2 centre, float strength, float duration) {
    Mob *m = mob_ptr(w, id);
    if (!m) return;
    m->disperse = duration > 0.0f;
    m->disperse_x = centre.x;
    m->disperse_y = centre.y;
    m->disperse_s = strength;
    m->disperse_t = duration;
}

void mob_make_way(World *w, MobId id, int mover, float cone) {
    Mob *m = mob_ptr(w, id);
    if (!m) return;
    m->mover = mover;
    m->cone = cone;
}

void mob_set_panic(World *w, MobId id, float panic) {
    Mob *m = mob_ptr(w, id);
    if (!m) return;
    if (panic < 0.0f) panic = 0.0f;
    if (panic > 1.0f) panic = 1.0f;
    m->params.panic = panic;
}

void mob_set_aggression(World *w, MobId id, float aggression) {
    Mob *m = mob_ptr(w, id);
    if (!m) return;
    if (aggression < 0.0f) aggression = 0.0f;
    m->params.aggression = aggression;
}

void mob_set_keep_right(World *w, MobId id, float bias) {
    Mob *m = mob_ptr(w, id);
    if (!m) return;
    m->keep_right = bias;
}

float mob_keep_right(const World *w, MobId id) {
    const Mob *m = mob_ptr((World *)w, id);
    return m ? m->keep_right : 0.0f;
}

void mob_set_approach(World *w, MobId id, float stop_radius, float slow_radius) {
    Mob *m = mob_ptr(w, id);
    if (!m) return;
    m->stop_radius = stop_radius;
    m->slow_radius = slow_radius;
}

void world_set_ground_cost(World *w, float x, float y, float cost) {
    if (!w || !w->ground) return;
    int cx = (int)floorf(x / FLOW_CELL);
    int cy = (int)floorf(y / FLOW_CELL);
    if (cx < 0 || cy < 0 || cx >= FLOW_W || cy >= FLOW_H) return;
    if (cost < 0.12f) cost = 0.12f;
    w->ground[(size_t)cy * FLOW_W + (size_t)cx] = cost;
    w->cost_epoch++;
}

void world_enable_trails(World *w, int on) {
    if (w) w->trails = on ? 1 : 0;
}

int world_flow_width(void) { return FLOW_W; }
int world_flow_height(void) { return FLOW_H; }

float world_ground_cost(const World *w, int cx, int cy) {
    if (!w || !w->ground || cx < 0 || cy < 0 || cx >= FLOW_W || cy >= FLOW_H) return 1.0f;
    return w->ground[(size_t)cy * FLOW_W + (size_t)cx];
}

static void heap_push(HeapNode *h, int *n, HeapNode v) {
    if (*n >= HEAP_MAX) return;
    int i = (*n)++;
    h[i] = v;
    while (i > 0) {
        int p = (i - 1) / 2;
        int worse = h[p].d > h[i].d || (h[p].d == h[i].d && h[p].i > h[i].i);
        if (!worse) break;
        HeapNode tmp = h[p];
        h[p] = h[i];
        h[i] = tmp;
        i = p;
    }
}

static HeapNode heap_pop(HeapNode *h, int *n) {
    HeapNode out = h[0];
    *n -= 1;
    if (*n <= 0) return out;
    h[0] = h[*n];
    int i = 0;
    for (;;) {
        int l = i * 2 + 1;
        int r = l + 1;
        int s = i;
        if (l < *n && (h[l].d < h[s].d || (h[l].d == h[s].d && h[l].i < h[s].i))) s = l;
        if (r < *n && (h[r].d < h[s].d || (h[r].d == h[s].d && h[r].i < h[s].i))) s = r;
        if (s == i) break;
        HeapNode tmp = h[i];
        h[i] = h[s];
        h[s] = tmp;
        i = s;
    }
    return out;
}

static const int OFFX[8] = {1, -1, 0, 0, 1, 1, -1, -1};
static const int OFFY[8] = {0, 0, 1, -1, 1, -1, 1, -1};
static const float STEP_COST[8] = {
    1.0f, 1.0f, 1.0f, 1.0f,
    1.41421356f, 1.41421356f, 1.41421356f, 1.41421356f
};

static void rebuild_blocked(World *w) {
    if (w->blocked_epoch == w->wall_epoch) return;
    memset(w->blocked, 0, FLOW_N);
    for (size_t i = 0; i < w->walls->count; ++i) {
        float x1 = w->walls->x1[i];
        float y1 = w->walls->y1[i];
        float x2 = w->walls->x2[i];
        float y2 = w->walls->y2[i];
        float dx = x2 - x1;
        float dy = y2 - y1;
        float len = sqrtf(dx * dx + dy * dy);
        int steps = (int)(len / 2.0f) + 1;
        if (steps < 1) steps = 1;
        for (int s = 0; s <= steps; ++s) {
            float t = (float)s / (float)steps;
            int cx = (int)floorf((x1 + dx * t) / FLOW_CELL);
            int cy = (int)floorf((y1 + dy * t) / FLOW_CELL);
            if (cx < 0 || cy < 0 || cx >= FLOW_W || cy >= FLOW_H) continue;
            w->blocked[(size_t)cy * FLOW_W + (size_t)cx] = 1;
        }
    }
    /* No extra dilation: a door of about one body width must stay open in the flow field. */
    (void)0;
    w->blocked_epoch = w->wall_epoch;
    for (int i = 0; i < FLOW_CACHE; ++i) w->flow[i].valid = 0;
}

static int nearest_free_cell(const World *w, int *cx, int *cy) {
    if (!w->blocked[(size_t)(*cy) * FLOW_W + (size_t)(*cx)]) return 1;
    for (int rad = 1; rad <= 14; ++rad) {
        for (int oy = -rad; oy <= rad; ++oy) {
            for (int ox = -rad; ox <= rad; ++ox) {
                int nx = *cx + ox;
                int ny = *cy + oy;
                if (nx < 0 || ny < 0 || nx >= FLOW_W || ny >= FLOW_H) continue;
                if (w->blocked[(size_t)ny * FLOW_W + (size_t)nx]) continue;
                *cx = nx;
                *cy = ny;
                return 1;
            }
        }
    }
    return 0;
}

static FlowField *flow_for_goal(World *w, float gx, float gy) {
    rebuild_blocked(w);
    int goal_x = (int)floorf(gx / FLOW_CELL);
    int goal_y = (int)floorf(gy / FLOW_CELL);
    if (goal_x < 0) goal_x = 0;
    if (goal_y < 0) goal_y = 0;
    if (goal_x >= FLOW_W) goal_x = FLOW_W - 1;
    if (goal_y >= FLOW_H) goal_y = FLOW_H - 1;
    nearest_free_cell(w, &goal_x, &goal_y);
    for (int i = 0; i < FLOW_CACHE; ++i) {
        FlowField *f = &w->flow[i];
        if (f->valid && f->epoch == w->wall_epoch && f->cost_epoch == w->cost_epoch &&
            f->gx == goal_x && f->gy == goal_y) return f;
    }
    FlowField *f = &w->flow[w->flow_clock % FLOW_CACHE];
    w->flow_clock++;
    for (int i = 0; i < FLOW_N; ++i) {
        f->dist[i] = 1.0e30f;
        f->dx[i] = 0.0f;
        f->dy[i] = 0.0f;
    }
    int start = goal_y * FLOW_W + goal_x;
    f->dist[start] = 0.0f;
    int hn = 0;
    HeapNode seed;
    seed.d = 0.0f;
    seed.i = start;
    heap_push(w->heap, &hn, seed);
    while (hn > 0) {
        HeapNode node = heap_pop(w->heap, &hn);
        if (node.d > f->dist[node.i]) continue;
        int x = node.i % FLOW_W;
        int y = node.i / FLOW_W;
        for (int k = 0; k < 8; ++k) {
            int nx = x + OFFX[k];
            int ny = y + OFFY[k];
            if (nx < 0 || ny < 0 || nx >= FLOW_W || ny >= FLOW_H) continue;
            int ni = ny * FLOW_W + nx;
            if (w->blocked[ni]) continue;
            if (OFFX[k] != 0 && OFFY[k] != 0) {
                int side_a = y * FLOW_W + nx;
                int side_b = ny * FLOW_W + x;
                if (w->blocked[side_a] || w->blocked[side_b]) continue;
            }
            float nd = node.d + STEP_COST[k] * (w->ground ? w->ground[ni] : 1.0f);
            if (nd + 1.0e-6f < f->dist[ni]) {
                f->dist[ni] = nd;
                HeapNode nxt;
                nxt.d = nd;
                nxt.i = ni;
                heap_push(w->heap, &hn, nxt);
            }
        }
    }
    for (int i = 0; i < FLOW_N; ++i) {
        if (f->dist[i] > 1.0e20f) continue;
        int x = i % FLOW_W;
        int y = i / FLOW_W;
        float sx = 0.0f;
        float sy = 0.0f;
        for (int k = 0; k < 8; ++k) {
            int nx = x + OFFX[k];
            int ny = y + OFFY[k];
            if (nx < 0 || ny < 0 || nx >= FLOW_W || ny >= FLOW_H) continue;
            int ni = ny * FLOW_W + nx;
            if (f->dist[ni] + 1.0e-4f >= f->dist[i]) continue;
            float wgt = f->dist[i] - f->dist[ni];
            sx += (float)OFFX[k] * wgt;
            sy += (float)OFFY[k] * wgt;
        }
        float len = sqrtf(sx * sx + sy * sy);
        if (len > 1.0e-6f) {
            f->dx[i] = sx / len;
            f->dy[i] = sy / len;
        }
    }
    f->valid = 1;
    f->epoch = w->wall_epoch;
    f->cost_epoch = w->cost_epoch;
    f->gx = goal_x;
    f->gy = goal_y;
    return f;
}

static void flow_sample(const World *w, const FlowField *f, float x, float y, float *dx, float *dy, float *dist_px);

float world_flow_length(World *w, float x0, float y0, float x1, float y1) {
    if (!w) return 0.0f;
    FlowField *f = flow_for_goal(w, x1, y1);
    float x = x0;
    float y = y0;
    float len = 0.0f;
    for (int i = 0; i < 500; ++i) {
        float dx, dy, dist;
        flow_sample(w, f, x, y, &dx, &dy, &dist);
        float pdx = x1 - x;
        float pdy = y1 - y;
        if (pdx * pdx + pdy * pdy < 18.0f * 18.0f) break;
        if (dx * dx + dy * dy < 1.0e-6f) {
            float plen = sqrtf(pdx * pdx + pdy * pdy);
            if (plen < 1.0f) break;
            dx = pdx / plen;
            dy = pdy / plen;
        }
        float step = FLOW_CELL * 0.5f;
        x += dx * step;
        y += dy * step;
        len += step;
        if (x < 0.0f || y < 0.0f || x >= (float)WIN_WIDTH || y >= (float)WIN_HEIGHT) break;
    }
    return len;
}

static void flow_sample(const World *w, const FlowField *f, float x, float y, float *dx, float *dy, float *dist_px) {
    int cx = (int)floorf(x / FLOW_CELL);
    int cy = (int)floorf(y / FLOW_CELL);
    if (cx < 0) cx = 0;
    if (cy < 0) cy = 0;
    if (cx >= FLOW_W) cx = FLOW_W - 1;
    if (cy >= FLOW_H) cy = FLOW_H - 1;
    if (w->blocked[(size_t)cy * FLOW_W + (size_t)cx]) {
        int ox = cx;
        int oy = cy;
        if (nearest_free_cell(w, &ox, &oy)) {
            cx = ox;
            cy = oy;
        }
    }
    int idx = cy * FLOW_W + cx;
    *dx = f->dx[idx];
    *dy = f->dy[idx];
    if (f->dist[idx] > 1.0e20f) *dist_px = 1.0e20f;
    else *dist_px = f->dist[idx] * FLOW_CELL;
}

static int active_goal(const Mob *m, float *gx, float *gy) {
    if (m->mode == MODE_GOAL) {
        *gx = m->goal_x;
        *gy = m->goal_y;
        return 1;
    }
    if (m->mode == MODE_WAYPOINTS && m->wp && m->wp_i < m->wp_n) {
        *gx = m->wp[m->wp_i].x;
        *gy = m->wp[m->wp_i].y;
        return 1;
    }
    return 0;
}

typedef struct {
    float x, y, w;
} Steer;

static void steer_add(Steer *s, float dx, float dy, float weight) {
    if (weight <= 0.0f) return;
    float len = sqrtf(dx * dx + dy * dy);
    if (len < 1.0e-4f) return;
    s->x += dx / len * weight;
    s->y += dy / len * weight;
    s->w += weight;
}

static void refresh_centroids(World *w) {
    for (int i = 0; i < MOB_MAX; ++i) {
        w->mobs[i].centroid_x = 0.0f;
        w->mobs[i].centroid_y = 0.0f;
        w->mobs[i].centroid_n = 0;
    }
    Swarm *s = w->swarm;
    for (size_t a = 0; a < s->count && a < w->map_cap; ++a) {
        int id = w->agent_mob[a];
        if (!mob_ok(w, id)) continue;
        w->mobs[id].centroid_x += s->x[a];
        w->mobs[id].centroid_y += s->y[a];
        w->mobs[id].centroid_n++;
    }
    for (int i = 0; i < MOB_MAX; ++i) {
        if (w->mobs[i].centroid_n <= 0) continue;
        float n = (float)w->mobs[i].centroid_n;
        w->mobs[i].centroid_x /= n;
        w->mobs[i].centroid_y /= n;
    }
}

static void tick_mob_timers(World *w) {
    for (int i = 0; i < MOB_MAX; ++i) {
        Mob *m = &w->mobs[i];
        if (!m->alive) continue;
        if (m->disperse && m->disperse_t > 0.0f) {
            m->disperse_t -= PHYSICS_DT;
            if (m->disperse_t <= 0.0f) {
                m->disperse_t = 0.0f;
                m->disperse = 0;
            }
        }
        if (m->mode != MODE_WAYPOINTS || !m->wp || m->centroid_n <= 0) continue;
        float gx = m->wp[m->wp_i].x;
        float gy = m->wp[m->wp_i].y;
        float dx = m->centroid_x - gx;
        float dy = m->centroid_y - gy;
        if (dx * dx + dy * dy > 22.0f * 22.0f) continue;
        if (m->wp_i + 1 < m->wp_n) m->wp_i++;
        else if (m->wp_loop) m->wp_i = 0;
        else m->mode = MODE_HOLD;
    }
}

static void prefer_direction(World *w, size_t a, Mob *m, Steer *st, float *goal_dist) {
    *goal_dist = -1.0f;
    Swarm *s = w->swarm;
    float x = s->x[a];
    float y = s->y[a];
    if (m->mode == MODE_HOLD || m->mode == MODE_STOP) return;
    float gx, gy;
    if (active_goal(m, &gx, &gy)) {
        FlowField *f = flow_for_goal(w, gx, gy);
        float fdx = 0.0f, fdy = 0.0f, fd = 0.0f;
        flow_sample(w, f, x, y, &fdx, &fdy, &fd);
        float pdx = gx - x;
        float pdy = gy - y;
        float pd = sqrtf(pdx * pdx + pdy * pdy);
        *goal_dist = pd;
        (void)fd;
        float stop_here = m->stop_radius < 0.0f ? STOP_RADIUS : m->stop_radius;
        if (pd > 20.0f) {
            if (fdx * fdx + fdy * fdy > 1.0e-6f) {
                steer_add(st, fdx, fdy, 1.0f);
                /* Optional keep-right. Default weight is 0, so goals do not impose lanes. */
                if (m->keep_right > 0.0f) steer_add(st, -fdy, fdx, m->keep_right);
            } else steer_add(st, pdx, pdy, 1.0f);
        } else if (pd > stop_here) {
            steer_add(st, pdx, pdy, 1.0f);
        }
    }
    if (m->leader >= 0 && (size_t)m->leader < s->count) {
        size_t L = (size_t)m->leader;
        float dx = s->x[L] - x;
        float dy = s->y[L] - y;
        float dist = sqrtf(dx * dx + dy * dy);
        float keep = (s->r[a] + s->r[L]) * 2.5f;
        if (dist > keep) steer_add(st, dx, dy, 1.0f);
    }
    if (m->orbit) {
        float dx = x - m->orbit_x;
        float dy = y - m->orbit_y;
        float dist = sqrtf(dx * dx + dy * dy);
        if (dist < 1.0e-3f) {
            steer_add(st, 1.0f, 0.0f, 1.0f);
        } else {
            float tx = -dy / dist * m->orbit_dir;
            float ty = dx / dist * m->orbit_dir;
            float radial = (dist - m->orbit_r) / fmaxf(m->orbit_r, 1.0f);
            if (radial > 1.0f) radial = 1.0f;
            if (radial < -1.0f) radial = -1.0f;
            steer_add(st, tx - dx / dist * radial, ty - dy / dist * radial, 1.0f);
        }
    }
    if (m->attract) steer_add(st, m->attract_x - x, m->attract_y - y, 0.65f);
    if (m->flee && m->flee_r > 0.0f) {
        float dx = x - m->flee_x;
        float dy = y - m->flee_y;
        float dist = sqrtf(dx * dx + dy * dy);
        if (dist < m->flee_r && dist > 1.0e-3f) {
            float weight = 1.2f * (1.0f - dist / m->flee_r);
            steer_add(st, dx, dy, weight);
        }
    }
    if (m->disperse && m->disperse_t > 0.0f) {
        steer_add(st, x - m->disperse_x, y - m->disperse_y, m->disperse_s);
    }
    if (m->mover >= 0 && (size_t)m->mover < s->count && m->cone > 0.0f) {
        size_t mv = (size_t)m->mover;
        float hvx = s->vx[mv];
        float hvy = s->vy[mv];
        float sp = sqrtf(hvx * hvx + hvy * hvy);
        if (sp > 8.0f) {
            float hx = hvx / sp;
            float hy = hvy / sp;
            float rx = x - s->x[mv];
            float ry = y - s->y[mv];
            float along = rx * hx + ry * hy;
            float side = rx * hy - ry * hx;
            float dist = sqrtf(rx * rx + ry * ry);
            if (along > 0.0f && dist < 90.0f && dist > 1.0e-3f) {
                float ang = atan2f(fabsf(side), along);
                if (ang < m->cone) {
                    float px = -hy;
                    float py = hx;
                    if (side < 0.0f) {
                        px = -px;
                        py = -py;
                    } else if (fabsf(side) < 0.5f) {
                        if ((a & 1u) == 0u) {
                            px = -px;
                            py = -py;
                        }
                    }
                    steer_add(st, px, py, 1.3f);
                }
            }
        }
    }
    if (m->params.cohesion > 0.0f && m->centroid_n > 1) {
        steer_add(st, m->centroid_x - x, m->centroid_y - y, m->params.cohesion);
    }
}

static void panic_blend(World *w, size_t a) {
    Mob *m = mob_ptr(w, w->agent_mob[a]);
    if (!m || m->params.panic <= 0.001f) return;
    Swarm *s = w->swarm;
    float sx = 0.0f;
    float sy = 0.0f;
    int n = 0;
    float x = s->x[a];
    float y = s->y[a];
    /* 45 px is 1.5 cells, so a radius-2 stencil covers it. The all-pairs walk was the bench hotspot. */
    int32_t ccx = cell_coord(w->hashgrid->cell_dim, x);
    int32_t ccy = cell_coord(w->hashgrid->cell_dim, y);
    for (int oy = -2; oy <= 2; ++oy) {
        for (int ox = -2; ox <= 2; ++ox) {
            HashCell *cell = hashgrid_find(w->hashgrid, ccx + ox, ccy + oy);
            if (!cell) continue;
            for (size_t bi = 0; bi < cell->count; ++bi) {
                size_t b = cell->indices[bi];
                if (b == a) continue;
                float dx = s->x[b] - x;
                float dy = s->y[b] - y;
                if (dx * dx + dy * dy > 45.0f * 45.0f) continue;
                float vx = s->vx[b];
                float vy = s->vy[b];
                float sp = sqrtf(vx * vx + vy * vy);
                if (sp < 4.0f) {
                    vx = w->desx[b];
                    vy = w->desy[b];
                    sp = sqrtf(vx * vx + vy * vy);
                }
                if (sp < 1.0e-3f) continue;
                sx += vx / sp;
                sy += vy / sp;
                n++;
            }
        }
    }
    if (n == 0) return;
    float p = m->params.panic;
    float bx = (1.0f - p) * w->desx[a] + p * (sx / (float)n);
    float by = (1.0f - p) * w->desy[a] + p * (sy / (float)n);
    float len = sqrtf(bx * bx + by * by);
    if (len > 1.0e-4f) {
        w->desx[a] = bx / len;
        w->desy[a] = by / len;
    }
}

static float exp_lut[97];
static int exp_ready;

static void exp_init(void) {
    if (exp_ready) return;
    for (int i = 0; i < 97; ++i) {
        float x = -6.0f + 9.0f * (float)i / 96.0f;
        exp_lut[i] = expf(x);
    }
    exp_ready = 1;
}

/* arg is clamped to [-6, 3]. Linear lookup; the small-n path still calls expf. */
static inline float exp_fast(float x) {
    if (x <= -6.0f) return exp_lut[0];
    if (x >= 3.0f) return exp_lut[96];
    float t = (x + 6.0f) * (96.0f / 9.0f);
    int i = (int)t;
    float f = t - (float)i;
    return exp_lut[i] * (1.0f - f) + exp_lut[i + 1] * f;
}

static int near_cell_at(float x, float y) {
    int ix = (int)floorf(x / NEAR_CELL);
    int iy = (int)floorf(y / NEAR_CELL);
    if (ix < 0) ix = 0;
    if (iy < 0) iy = 0;
    if (ix >= NEAR_W) ix = NEAR_W - 1;
    if (iy >= NEAR_H) iy = NEAR_H - 1;
    return iy * NEAR_W + ix;
}

static void build_near(World *w) {
    Swarm *s = w->swarm;
    size_t n = s->count;
    w->near_on = 0;
    if (n < 1500) return;
    if (w->near_cap < n) {
        size_t *idx = malloc(sizeof(size_t) * n);
        int *cells = malloc(sizeof(int) * n);
        if (!idx || !cells) {
            free(idx);
            free(cells);
            return;
        }
        free(w->near_idx);
        free(w->near_cell);
        w->near_idx = idx;
        w->near_cell = cells;
        w->near_cap = n;
    }
    int counts[NEAR_N];
    memset(counts, 0, sizeof(counts));
    w->near_rmax = 1.0f;
    w->near_bmax = 0.05f;
    for (int i = 0; i < MOB_MAX; ++i) {
        if (w->mobs[i].alive && w->mobs[i].params.B > w->near_bmax) {
            w->near_bmax = w->mobs[i].params.B;
        }
    }
    for (size_t a = 0; a < n; ++a) {
        if (s->r[a] > w->near_rmax) w->near_rmax = s->r[a];
        w->near_cell[a] = near_cell_at(s->x[a], s->y[a]);
        counts[w->near_cell[a]]++;
    }
    w->near_off[0] = 0;
    for (int c = 0; c < NEAR_N; ++c) w->near_off[c + 1] = w->near_off[c] + counts[c];
    for (size_t a = 0; a < n; ++a) {
        int slot = w->near_off[w->near_cell[a] + 1] - counts[w->near_cell[a]];
        counts[w->near_cell[a]]--;
        w->near_idx[slot] = a;
    }
    w->near_on = 1;
}

static float agent_aggression(const World *w, size_t a) {
    if (a >= w->map_cap) return 1.0f;
    const Mob *m = mob_ptr_c(w, w->agent_mob[a]);
    if (!m) return 1.0f;
    return m->params.aggression;
}

static void social_on(World *w, size_t a, size_t b) {
    const Mob *m = mob_ptr_c(w, w->agent_mob[a]);
    if (!m) return;
    float A = m->params.A * m->params.aggression;
    float B = m->params.B;
    if (A <= 0.0f || B < 0.05f) return;
    Swarm *s = w->swarm;
    float dx = s->x[b] - s->x[a];
    float dy = s->y[b] - s->y[a];
    float d2 = dx * dx + dy * dy;
    float reach = s->r[a] + s->r[b] + 6.0f * B;
    if (d2 < 1.0e-8f || d2 > reach * reach || d2 > CELL_DIM * CELL_DIM) return;
    float d = sqrtf(d2);
    float nx = dx / d;
    float ny = dy / d;
    float hx = w->desx[a];
    float hy = w->desy[a];
    float hlen = sqrtf(hx * hx + hy * hy);
    if (hlen < 1.0e-3f) {
        hx = s->vx[a];
        hy = s->vy[a];
        hlen = sqrtf(hx * hx + hy * hy);
    }
    float aniso = 1.0f;
    if (hlen > 1.0e-3f) {
        hx /= hlen;
        hy /= hlen;
        float cosphi = nx * hx + ny * hy;
        if (cosphi > 1.0f) cosphi = 1.0f;
        if (cosphi < -1.0f) cosphi = -1.0f;
        aniso = aniso_lambda() + (1.0f - aniso_lambda()) * (0.5f * (1.0f + cosphi));
    }
    float arg = (s->r[a] + s->r[b] - d) / B;
    if (arg > 3.0f) arg = 3.0f;
    float push = A * expf(arg) * aniso;
    s->ax[a] -= push * nx;
    s->ay[a] -= push * ny;
}

static int segments_cross(float ax, float ay, float bx, float by, float cx, float cy, float dx, float dy) {
    float rx = bx - ax;
    float ry = by - ay;
    float sx = dx - cx;
    float sy = dy - cy;
    float den = rx * sy - ry * sx;
    if (fabsf(den) < 1.0e-8f) return 0;
    float t = ((cx - ax) * sy - (cy - ay) * sx) / den;
    float u = ((cx - ax) * ry - (cy - ay) * rx) / den;
    return t > 1.0e-4f && t < 1.0f - 1.0e-4f && u > 1.0e-4f && u < 1.0f - 1.0e-4f;
}

static void rebuild_hash(World *w) {
    hashgrid_clear(w->hashgrid);
    Swarm *s = w->swarm;
    for (size_t i = 0; i < s->count; ++i) hashgrid_add(w->hashgrid, s->x[i], s->y[i], i);
}

static void note_pair(World *w, float ratio, uint32_t *touching) {
    if (ratio < 0.0f) ratio = 0.0f;
    int bin = (int)(ratio * 128.0f);
    if (bin < 0) bin = 0;
    if (bin > 127) bin = 127;
    w->overlap_hist[bin]++;
    w->overlap_samples++;
    if (ratio > 1.0e-4f) (*touching)++;
    if (ratio > w->overlap_now) w->overlap_now = ratio;
    if (ratio > w->overlap_peak) w->overlap_peak = ratio;
}

static void measure_overlap(World *w) {
    Swarm *s = w->swarm;
    int nans = 0;
    uint32_t touching = 0;
    w->overlap_now = 0.0f;
    for (size_t a = 0; a < s->count; ++a) {
        if (!isfinite(s->x[a]) || !isfinite(s->y[a]) || !isfinite(s->vx[a]) || !isfinite(s->vy[a])) nans++;
    }
    /* Near pairs only: d < ri+rj+8. Far pairs are a zero overlap and would
       bury the percentile. Brute force so a crush cannot hide between hash cells. */
    if (s->count <= 400) {
        for (size_t a = 0; a < s->count; ++a) {
            for (size_t b = a + 1; b < s->count; ++b) {
                float dx = s->x[b] - s->x[a];
                float dy = s->y[b] - s->y[a];
                float d = sqrtf(dx * dx + dy * dy);
                float reach = s->r[a] + s->r[b] + 8.0f;
                if (d > reach) continue;
                float basis = s->r[a] < s->r[b] ? s->r[a] : s->r[b];
                if (basis < 1.0e-3f) continue;
                float ratio = (s->r[a] + s->r[b] - d) / basis;
                if (ratio < 0.0f) ratio = 0.0f;
                note_pair(w, ratio, &touching);
            }
        }
    }
    if (touching > w->touching_peak) w->touching_peak = touching;
    if (nans > 0) w->nan_events += (uint32_t)nans;
}

static void integrate_agent(World *w, size_t a) {
    Swarm *s = w->swarm;
    float x0 = s->x[a];
    float y0 = s->y[a];
    int is_mob = a < w->map_cap && mob_ok(w, w->agent_mob[a]);
    if (is_mob && w->clamp_contacts) {
        float am = sqrtf(s->ax[a] * s->ax[a] + s->ay[a] * s->ay[a]);
        if (am > MOB_ACCEL_MAX) {
            float scale = MOB_ACCEL_MAX / am;
            float ratio = am / MOB_ACCEL_MAX;
            w->clamp_hits++;
            if (ratio > w->clamp_peak_ratio) w->clamp_peak_ratio = ratio;
            s->ax[a] *= scale;
            s->ay[a] *= scale;
        }
    }
    s->ay[a] += w->gravity;
    s->vx[a] += s->ax[a] * PHYSICS_DT;
    s->vy[a] += s->ay[a] * PHYSICS_DT;
    if (is_mob && velocity_noise() > 0.0f) {
        float n = velocity_noise();
        s->vx[a] += (rng_unit(&w->rng) - 0.5f) * n;
        s->vy[a] += (rng_unit(&w->rng) - 0.5f) * n;
    }
    if (is_mob) {
        float sm = sqrtf(s->vx[a] * s->vx[a] + s->vy[a] * s->vy[a]);
        if (sm > MOB_SPEED_MAX) {
            float scale = MOB_SPEED_MAX / sm;
            s->vx[a] *= scale;
            s->vy[a] *= scale;
        }
    }
    s->x[a] += s->vx[a] * PHYSICS_DT;
    s->y[a] += s->vy[a] * PHYSICS_DT;
    wall_block_tunnel(s, a, w->walls, x0, y0);
    for (size_t k = 0; k < w->walls->count; ++k) {
        float sx = w->walls->x2[k] - w->walls->x1[k];
        float sy = w->walls->y2[k] - w->walls->y1[k];
        float len2 = sx * sx + sy * sy;
        float t = 0.0f;
        if (len2 > 1.0e-8f) {
            t = ((s->x[a] - w->walls->x1[k]) * sx + (s->y[a] - w->walls->y1[k]) * sy) / len2;
        }
        if (t < 0.0f || t > 1.0f) continue;
        float cx = w->walls->x1[k] + t * sx;
        float cy = w->walls->y1[k] + t * sy;
        float ddx = s->x[a] - cx;
        float ddy = s->y[a] - cy;
        float d2 = ddx * ddx + ddy * ddy;
        if (!w->skip_metrics && d2 < 0.35f * 0.35f) {
            w->inside_wall++;
        }
        if (d2 < 0.60f * 0.60f) {
            /* The swept test can leave a centre sitting near the segment. Step it back
               to the incoming side so a graze does not become a tunnel on the next tick. */
            float px = x0 - cx;
            float py = y0 - cy;
            float pd = sqrtf(px * px + py * py);
            float nx, ny;
            if (pd > 1.0e-4f && len2 > 1.0e-8f) {
                float len = sqrtf(len2);
                float snx = -sy / len;
                float sny = sx / len;
                if (px * snx + py * sny < 0.0f) {
                    snx = -snx;
                    sny = -sny;
                }
                nx = snx;
                ny = sny;
            } else {
                float d = sqrtf(d2);
                nx = d > 1.0e-4f ? ddx / d : 0.0f;
                ny = d > 1.0e-4f ? ddy / d : 1.0f;
            }
            s->x[a] = cx + nx * 0.85f;
            s->y[a] = cy + ny * 0.85f;
        }
    }
    for (size_t k = 0; k < w->walls->count; ++k) {
        if (segments_cross(x0, y0, s->x[a], s->y[a],
                           w->walls->x1[k], w->walls->y1[k], w->walls->x2[k], w->walls->y2[k])) {
            w->crossings++;
        }
    }
    s->ax[a] = 0.0f;
    s->ay[a] = 0.0f;
    if (s->x[a] < 0.0f || s->x[a] > (float)WIN_WIDTH || s->y[a] < 0.0f || s->y[a] > (float)WIN_HEIGHT) {
        w->escapes++;
    }
    if (s->x[a] - s->r[a] < 0.0f) {
        s->x[a] = s->r[a];
        if (s->vx[a] < 0.0f) s->vx[a] = -s->vx[a];
    } else if (s->x[a] + s->r[a] > (float)WIN_WIDTH) {
        s->x[a] = (float)WIN_WIDTH - s->r[a];
        if (s->vx[a] > 0.0f) s->vx[a] = -s->vx[a];
    }
    if (s->y[a] - s->r[a] < 0.0f) {
        s->y[a] = s->r[a];
        if (s->vy[a] < 0.0f) s->vy[a] = -s->vy[a];
    } else if (s->y[a] + s->r[a] > (float)WIN_HEIGHT) {
        s->y[a] = (float)WIN_HEIGHT - s->r[a];
        if (s->vy[a] > 0.0f) s->vy[a] = -s->vy[a];
    }
}

float world_touching_agent_fraction(const World *w) {
    if (!w || !w->swarm || w->swarm->count == 0) return 0.0f;
    const Swarm *s = w->swarm;
    size_t n = s->count;
    size_t touching = 0;
    if (n > 800) return 0.0f;
    for (size_t a = 0; a < n; ++a) {
        int hit = 0;
        for (size_t b = 0; b < n && !hit; ++b) {
            if (a == b) continue;
            float dx = s->x[a] - s->x[b];
            float dy = s->y[a] - s->y[b];
            float reach = s->r[a] + s->r[b];
            if (dx * dx + dy * dy < reach * reach) hit = 1;
        }
        touching += (size_t)hit;
    }
    return (float)touching / (float)n;
}

void world_step(World *w) {
    if (!w || !ensure_maps(w)) return;
    clock_t t0 = clock();
    refresh_centroids(w);
    tick_mob_timers(w);
    Swarm *s = w->swarm;
    for (size_t a = 0; a < s->count; ++a) {
        w->desx[a] = 0.0f;
        w->desy[a] = 0.0f;
        w->spd[a] = 0.0f;
        if (a >= w->map_cap) continue;
        Mob *m = mob_ptr(w, w->agent_mob[a]);
        if (!m) continue;
        Steer st;
        st.x = 0.0f;
        st.y = 0.0f;
        st.w = 0.0f;
        float goal_dist = -1.0f;
        prefer_direction(w, a, m, &st, &goal_dist);
        float len = sqrtf(st.x * st.x + st.y * st.y);
        if (len > 1.0e-4f) {
            w->desx[a] = st.x / len;
            w->desy[a] = st.y / len;
        }
        float speed = m->params.v0;
        float p = m->params.panic;
        speed *= (1.0f - p) + p * 1.8f;
        if (m->mode == MODE_HOLD || m->mode == MODE_STOP) speed = 0.0f;
        if (goal_dist >= 0.0f) {
            float stop_r = m->stop_radius < 0.0f ? STOP_RADIUS : m->stop_radius;
            float slow_r = m->slow_radius < 0.0f ? SLOW_RADIUS : m->slow_radius;
            if (stop_r > 0.0f && goal_dist <= stop_r) speed = 0.0f;
            else if (slow_r > 0.0f && goal_dist < slow_r) speed *= goal_dist / slow_r;
        }
        w->spd[a] = speed;
    }
    rebuild_hash(w);
    if (w->pressure) {
        for (size_t a = 0; a < s->count && a < w->map_cap; ++a) w->pressure[a] = 0.0f;
    }
    for (size_t a = 0; a < s->count; ++a) panic_blend(w, a);
    for (size_t a = 0; a < s->count; ++a) {
        w->desx[a] *= w->spd[a];
        w->desy[a] *= w->spd[a];
    }

    const float cutoff = CELL_DIM;
    build_near(w);
    for (size_t a = 0; a < s->count; ++a) {
        s->ax[a] = 0.0f;
        s->ay[a] = 0.0f;
        Mob *m = (a < w->map_cap) ? mob_ptr(w, w->agent_mob[a]) : NULL;
        if (m && m->params.tau > 1.0e-3f) {
            s->ax[a] += (w->desx[a] - s->vx[a]) / m->params.tau;
            s->ay[a] += (w->desy[a] - s->vy[a]) / m->params.tau;
        }
        int32_t cx = cell_coord(w->hashgrid->cell_dim, s->x[a]);
        int32_t cy = cell_coord(w->hashgrid->cell_dim, s->y[a]);
        if (w->near_on) {
            exp_init();
            int base = w->near_cell[a];
            int ix = base % NEAR_W;
            int iy = base / NEAR_W;
            const Mob *ma = m;
            float Aa = 0.0f, Ba = 0.05f, ha_x = 0.0f, ha_y = 0.0f, ha_len = 0.0f;
            if (ma) {
                Aa = ma->params.A * ma->params.aggression;
                Ba = ma->params.B;
                ha_x = w->desx[a];
                ha_y = w->desy[a];
                ha_len = sqrtf(ha_x * ha_x + ha_y * ha_y);
                if (ha_len < 1.0e-3f) {
                    ha_x = s->vx[a];
                    ha_y = s->vy[a];
                    ha_len = sqrtf(ha_x * ha_x + ha_y * ha_y);
                }
                if (ha_len > 1.0e-3f) { ha_x /= ha_len; ha_y /= ha_len; }
            }
            float ra = s->r[a];
            float bmax = Ba > w->near_bmax ? Ba : w->near_bmax;
            float lim = ra + w->near_rmax + 6.0f * (bmax > 0.05f ? bmax : 0.05f);
            if (lim > CELL_DIM) lim = CELL_DIM;
            if (lim < ra + w->near_rmax) lim = ra + w->near_rmax;
            int rings = (int)(lim / NEAR_CELL) + 1;
            if (rings < 1) rings = 1;
            if (rings > 5) rings = 5;
            for (int oy = -rings; oy <= rings; ++oy) {
                int yy = iy + oy;
                if (yy < 0 || yy >= NEAR_H) continue;
                for (int ox = -rings; ox <= rings; ++ox) {
                    int xx = ix + ox;
                    if (xx < 0 || xx >= NEAR_W) continue;
                    int c = yy * NEAR_W + xx;
                    for (int k = w->near_off[c]; k < w->near_off[c + 1]; ++k) {
                        size_t b = w->near_idx[k];
                        if (b <= a) continue;
                        float dx = s->x[b] - s->x[a];
                        float dy = s->y[b] - s->y[a];
                        float d2 = dx * dx + dy * dy;
                        float rb = s->r[b];
                        float rad = ra + rb;
                        if (d2 < 1.0e-8f || d2 > lim * lim) continue;
                        float d = sqrtf(d2);
                        float nx = dx / d;
                        float ny = dy / d;
                        if (Aa > 0.0f && Ba >= 0.05f) {
                            float reach = rad + 6.0f * Ba;
                            if (reach > CELL_DIM) reach = CELL_DIM;
                            if (d <= reach) {
                                float aniso = 1.0f;
                                if (ha_len > 1.0e-3f) {
                                    float cosphi = nx * ha_x + ny * ha_y;
                                    if (cosphi > 1.0f) cosphi = 1.0f;
                                    if (cosphi < -1.0f) cosphi = -1.0f;
                                    aniso = aniso_lambda() + (1.0f - aniso_lambda()) * (0.5f * (1.0f + cosphi));
                                }
                                float arg = (rad - d) / Ba;
                                if (arg > 3.0f) arg = 3.0f;
                                float push = Aa * exp_fast(arg) * aniso;
                                s->ax[a] -= push * nx;
                                s->ay[a] -= push * ny;
                            }
                        }
                        const Mob *mb = (b < w->map_cap) ? mob_ptr(w, w->agent_mob[b]) : NULL;
                        if (mb && mb->params.A > 0.0f && mb->params.B >= 0.05f) {
                            float Bb = mb->params.B;
                            float Ab = mb->params.A * mb->params.aggression;
                            float reach = rad + 6.0f * Bb;
                            if (reach > CELL_DIM) reach = CELL_DIM;
                            if (d <= reach) {
                                float hx = w->desx[b];
                                float hy = w->desy[b];
                                float hlen = sqrtf(hx * hx + hy * hy);
                                if (hlen < 1.0e-3f) {
                                    hx = s->vx[b];
                                    hy = s->vy[b];
                                    hlen = sqrtf(hx * hx + hy * hy);
                                }
                                float aniso = 1.0f;
                                if (hlen > 1.0e-3f) {
                                    hx /= hlen;
                                    hy /= hlen;
                                    float cosphi = -nx * hx - ny * hy;
                                    if (cosphi > 1.0f) cosphi = 1.0f;
                                    if (cosphi < -1.0f) cosphi = -1.0f;
                                    aniso = aniso_lambda() + (1.0f - aniso_lambda()) * (0.5f * (1.0f + cosphi));
                                }
                                float arg = (rad - d) / Bb;
                                if (arg > 3.0f) arg = 3.0f;
                                float push = Ab * exp_fast(arg) * aniso;
                                s->ax[b] += push * nx;
                                s->ay[b] += push * ny;
                            }
                        }
                        if (d < rad) {
                            float overlap = rad - d;
                            if (w->pressure && a < w->map_cap) w->pressure[a] += overlap;
                            if (w->pressure && b < w->map_cap) w->pressure[b] += overlap;
                            float agg = 0.5f * (agent_aggression(w, a) + agent_aggression(w, b));
                            float dvx = s->vx[a] - s->vx[b];
                            float dvy = s->vy[a] - s->vy[b];
                            float v_n = dvx * nx + dvy * ny;
                            float f_normal = w->contact_k * agg * overlap + w->contact_c * v_n;
                            float v_tx = dvx - v_n * nx;
                            float v_ty = dvy - v_n * ny;
                            float v_t_mag = sqrtf(v_tx * v_tx + v_ty * v_ty);
                            float fx = f_normal * nx;
                            float fy = f_normal * ny;
                            if (v_t_mag > 1.0e-6f) {
                                float mag = -w->contact_mu * fabsf(f_normal) / v_t_mag;
                                fx += mag * v_tx;
                                fy += mag * v_ty;
                            }
                            s->ax[a] -= fx;
                            s->ay[a] -= fy;
                            s->ax[b] += fx;
                            s->ay[b] += fy;
                            if (w->contact_kappa > 0.0f) {
                                float tx = -ny;
                                float ty = nx;
                                float vt = (s->vx[b] - s->vx[a]) * tx + (s->vy[b] - s->vy[a]) * ty;
                                float ft = w->contact_kappa * overlap * vt;
                                s->ax[a] += ft * tx;
                                s->ay[a] += ft * ty;
                                s->ax[b] -= ft * tx;
                                s->ay[b] -= ft * ty;
                            }
                        }
                    }
                }
            }
        } else {
            for (int oy = -1; oy <= 1; ++oy) {
                for (int ox = -1; ox <= 1; ++ox) {
                    HashCell *cell = hashgrid_find(w->hashgrid, cx + ox, cy + oy);
                    if (!cell) continue;
                    for (size_t n = 0; n < cell->count; ++n) {
                        size_t b = cell->indices[n];
                        if (b != a) social_on(w, a, b);
                    }
                }
            }
        }
        if (m && !w->clamp_contacts) {
            float am = sqrtf(s->ax[a] * s->ax[a] + s->ay[a] * s->ay[a]);
            if (am > MOB_ACCEL_MAX) {
                float ratio = am / MOB_ACCEL_MAX;
                w->clamp_hits++;
                if (ratio > w->clamp_peak_ratio) w->clamp_peak_ratio = ratio;
                float scale = MOB_ACCEL_MAX / am;
                s->ax[a] *= scale;
                s->ay[a] *= scale;
            }
        }
        for (int oy = -1; oy <= 1 && !w->near_on; ++oy) {
            for (int ox = -1; ox <= 1; ++ox) {
                HashCell *cell = hashgrid_find(w->hashgrid, cx + ox, cy + oy);
                if (!cell) continue;
                for (size_t n = 0; n < cell->count; ++n) {
                    size_t b = cell->indices[n];
                    float agg = 0.5f * (agent_aggression(w, a) + agent_aggression(w, b));
                    repel(s, a, b, w->contact_k * agg, w->contact_c, w->contact_mu, cutoff);
                    if (a > b) {
                        float dx = s->x[b] - s->x[a];
                        float dy = s->y[b] - s->y[a];
                        float d2 = dx * dx + dy * dy;
                        float rad = s->r[a] + s->r[b];
                        if (d2 > 1.0e-8f && d2 < rad * rad) {
                            float d = sqrtf(d2);
                            float overlap = rad - d;
                            if (w->pressure && a < w->map_cap) w->pressure[a] += overlap;
                            if (w->pressure && b < w->map_cap) w->pressure[b] += overlap;
                            if (w->contact_kappa > 0.0f) {
                                float tx = -dy / d;
                                float ty = dx / d;
                                float dvx = s->vx[b] - s->vx[a];
                                float dvy = s->vy[b] - s->vy[a];
                                float vt = dvx * tx + dvy * ty;
                                float ft = w->contact_kappa * overlap * vt;
                                s->ax[a] += ft * tx;
                                s->ay[a] += ft * ty;
                                s->ax[b] -= ft * tx;
                                s->ay[b] -= ft * ty;
                            }
                        }
                    }
                }
            }
        }
        for (size_t k = 0; k < w->walls->count; ++k) {
            repel_wall(s, a, w->walls->x1[k], w->walls->y1[k], w->walls->x2[k], w->walls->y2[k],
                       w->contact_k, w->contact_c, w->contact_mu);
        }
    }
    if (w->trails && w->ground) {
        for (size_t a = 0; a < s->count; ++a) {
            int cx = (int)floorf(s->x[a] / FLOW_CELL);
            int cy = (int)floorf(s->y[a] / FLOW_CELL);
            if (cx < 0 || cy < 0 || cx >= FLOW_W || cy >= FLOW_H) continue;
            float *g = &w->ground[(size_t)cy * FLOW_W + (size_t)cx];
            *g = fmaxf(0.16f, *g * 0.985f);
        }
        w->cost_epoch++;
    }
    for (size_t a = 0; a < s->count; ++a) integrate_agent(w, a);
    rebuild_hash(w);
    if (!w->skip_metrics) measure_overlap(w);
    w->last_step_ms = 1000.0 * (double)(clock() - t0) / (double)CLOCKS_PER_SEC;
}

uint64_t world_state_hash(const World *w) {
    uint64_t h = 14695981039346656037ull;
    if (!w) return h;
    uint64_t count = (uint64_t)w->swarm->count;
    const uint8_t *p = (const uint8_t *)&count;
    for (size_t i = 0; i < sizeof(count); ++i) {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    for (size_t a = 0; a < w->swarm->count; ++a) {
        float v[5];
        v[0] = w->swarm->r[a];
        v[1] = w->swarm->x[a];
        v[2] = w->swarm->y[a];
        v[3] = w->swarm->vx[a];
        v[4] = w->swarm->vy[a];
        const uint8_t *b = (const uint8_t *)v;
        for (size_t i = 0; i < sizeof(v); ++i) {
            h ^= b[i];
            h *= 1099511628211ull;
        }
        int mob = (a < w->map_cap) ? w->agent_mob[a] : MOB_NONE;
        const uint8_t *mb = (const uint8_t *)&mob;
        for (size_t i = 0; i < sizeof(mob); ++i) {
            h ^= mb[i];
            h *= 1099511628211ull;
        }
    }
    return h;
}
