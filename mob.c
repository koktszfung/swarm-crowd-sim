#include "mob.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _OPENMP
#include <omp.h>
#endif

#define MOB_MAX 64
#define FLOW_CELL 8.0f
#define FLOW_W (WIN_WIDTH / 8)
#define FLOW_H (WIN_HEIGHT / 8)
#define FLOW_N (FLOW_W * FLOW_H)
#define FLOW_CACHE 128
#define HEAP_MAX (FLOW_N * 8)
#define CSR_MAX_W 160
#define CSR_MAX_H 100
#define CSR_MAX_N (CSR_MAX_W * CSR_MAX_H)
#define WATER_DEEP_M 0.85f
#define TREE_GRID_W 40
#define TREE_GRID_H 25
#define TREE_GRID_N (TREE_GRID_W * TREE_GRID_H)

#define MODE_NONE 0
#define MODE_GOAL 1
#define MODE_WAYPOINTS 2
#define MODE_HOLD 3
#define MODE_STOP 4
#define MODE_HEADING 5
#define MODE_FORMATION 6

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
    /* War-sim prototype: faction, formation, leaders & retreat */
    uint8_t faction;
    float form_x, form_y, form_theta, form_spacing_m;
    float form_frontage_m;
    int form_target_ranks;
    int form_cols;
    int form_active_cols;
    int form_shape;
    int form_dirty;
    int form_anchor_agent;
    float form_offset_m;
    float form_flex_m;
    float form_col_yield[64];
    int ai_mode;
    int doctrine;
    float rot_timer;
    float rot_window;
    uint32_t rot_count;
    uint8_t unit_type;
    int initial_n;
    uint8_t target_king_faction;
    MobId target_mob;
    int has_retreat;
    float retreat_x, retreat_y;
    float leader_shock_timer;
    int reorganize_cd_turn;
    float reorganize_cd_s;
    int ai_last_play;
    MobId ai_last_target;
    int ai_last_turn;
} Mob;

typedef struct {
    float d;
    int i;
} HeapNode;

#define EXIT_MAX 8
#define FIRE_MAX 8
#define GROUP_MAX 128
#define ARROW_MAX 160
#define CMD_MAX   128

typedef struct {
    float x0, y0, x1, y1;
    float ttl;
    float duration;
    uint8_t faction;
} ArrowTrace;

typedef struct {
    int alive;
    int parent_id;
    int tier;
    uint8_t faction;
    MobId mob_id;
    int leader_agent;
    int squad_size;
    float relay_delay_s;
    float succession_timer;
    int has_pending;
    float pending_timer;
    Vec2 pending_anchor;
    float pending_facing;
    int pending_shape;
    float pending_frontage_m;
    int pending_ranks;
    float pending_spacing_m;
    int pending_doctrine;
    uint32_t orders_executed;
    uint32_t leader_losses;
} CommandNode;

typedef struct {
    float x, y;
    float width_m;
    int open;
    int queue;
    float smoke_level;
} ExitZone;

typedef struct {
    float x, y;
    float rate;
    float radius_m;
    float start_s;
} FireSource;

struct World {
    Swarm *swarm;
    Walls *walls;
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
    int fast_open_flow;
    float contact_k;
    float contact_c;
    float contact_mu;
    float contact_kappa;
    double last_step_ms;
    float *pressure;
    /* Phase 1: metric evacuation physics */
    int evac_physics;
    int substeps;
    float px_per_meter;
    float wall_A;
    float wall_B;
    float crush_threshold_n;
    float crush_duration_s;
    float pressure_peak;
    int wall_grid_epoch;
    /* Phase 2: TTC predictive avoidance, FOV occlusion, social proof */
    int ttc_enabled;
    float ttc_k;
    float ttc_tau0;
    float ttc_horizon;
    float fov_cos;
    int fov_occlusion;
    int social_proof;
    float sp_radius_m;
    float sp_thresh;
    float sp_accel;
    float *ttc_ax;
    float *ttc_ay;
    /* Phase 3: dynamic panic, social groups, multi-exit routing, smoke/fire */
    float sim_time;
    int step_count;
    int panic_contagion;
    int dynamic_routing;
    ExitZone exits[EXIT_MAX];
    int exit_count;
    int smoke_enabled;
    float *smoke;
    float *smoke_tmp;
    FireSource fires[FIRE_MAX];
    int fire_count;
    float group_cx[GROUP_MAX];
    float group_cy[GROUP_MAX];
    float group_min_v[GROUP_MAX];
    int group_n[GROUP_MAX];
    int group_exit[GROUP_MAX];
    /* 2.5D terrain: heightfield (meters), slopes & cliffs */
    int terrain_enabled;
    float *height;
    float cliff_slope_max;
    float cliff_dz_max;
    uint32_t cliff_falls;
    /* War-sim prototype */
    int combat_enabled;
    float *slot_x;
    float *slot_y;
    uint8_t *has_slot;
    uint8_t *arrived;
    int king_captured_faction;
    float king_capture_time;
    int faction_init_combat[3];
    uint8_t king_isolated[3];
    uint8_t king_collapsed[3];
    uint8_t king_pinned[3];     /* 0=open, 1=border pinned (<4m), 2=corner pinned (<4m from 2 edges) */
    uint8_t king_abandoned[3];  /* 1=King >22m from active combat army while engaged */
    ArrowTrace arrows[ARROW_MAX];
    int arrow_count;
    /* Optimization (W2): flat CSR counting-sort spatial grid & 2-tier slow-force cache */
    float csr_cell;
    int csr_w, csr_h;
    int csr_count[CSR_MAX_N];
    int csr_start[CSR_MAX_N + 1];
    int csr_write[CSR_MAX_N];
    uint32_t *csr_agents;
    float *csr_x, *csr_y, *csr_vx, *csr_vy, *csr_r, *csr_mass, *csr_agg;
    uint8_t *csr_faction;
    uint8_t *in_contact;
    float *slow_ax;
    float *slow_ay;
    /* Stage 3: Player-designed hierarchical command tree */
    CommandNode cmd_nodes[CMD_MAX];
    int cmd_count;
    /* Stage 4: Simultaneous Turn-Based (WEGO) state & queued orders */
    int wego_phase;
    int wego_turn;
    int wego_steps_left;
    WegoOrder wego_orders[64];
    int wego_order_count;
    /* Corpse-density slowdown grid (FLOW_W * FLOW_H) & precomputed on-map rally anchors */
    float *corpse_density;
    float rally_x[32];
    float rally_y[32];
    uint8_t rally_fac[32];
    uint8_t rally_is_king[32];
    int rally_n;
    float rear_x[3];
    float rear_y[3];
    int has_rear[3];
    /* Phase 3A: scenario deployment rectangles, faction roles & asymmetric timeout winner */
    int has_deploy_zone[3];
    Region deploy_zone[3];
    int faction_role[3];
    int timeout_winner;
    /* Grand Landscape Features: lakes, forests, bushes, roads & castles */
    uint8_t *terrain_type;
    float *water_depth;
    int has_water;
    WorldTree trees[WORLD_MAX_TREES];
    int tree_count;
    int tree_grid_head[TREE_GRID_N];
    int tree_grid_next[WORLD_MAX_TREES];
    WorldBush bushes[WORLD_MAX_BUSHES];
    int bush_count;
    WorldCastleWall castle_walls[WORLD_MAX_CASTLE_WALLS];
    int castle_wall_count;
    WorldCastleTower castle_towers[WORLD_MAX_CASTLE_TOWERS];
    int castle_tower_count;
    uint64_t landscape_epoch;
#ifdef _OPENMP
    omp_lock_t flow_lock;
#endif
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

typedef struct {
    int x0, x1, y0, y1;
} CsrBox;

static inline CsrBox csr_bounds(const World *w, float x, float y, int rings) {
    int cw = w->csr_w > 0 ? w->csr_w : 1;
    int ch = w->csr_h > 0 ? w->csr_h : 1;
    float inv = 1.0f / (w->csr_cell > 1.0f ? w->csr_cell : 20.0f);
    int cx = (int)(x * inv);
    int cy = (int)(y * inv);
    if (cx < 0) cx = 0; else if (cx >= cw) cx = cw - 1;
    if (cy < 0) cy = 0; else if (cy >= ch) cy = ch - 1;
    CsrBox b;
    b.x0 = cx - rings; if (b.x0 < 0) b.x0 = 0;
    b.x1 = cx + rings; if (b.x1 >= cw) b.x1 = cw - 1;
    b.y0 = cy - rings; if (b.y0 < 0) b.y0 = 0;
    b.y1 = cy + rings; if (b.y1 >= ch) b.y1 = ch - 1;
    return b;
}

static inline uint32_t rng_u32(uint32_t *s) { return xorshift32_u32(s); }
static inline float    rng_unit(uint32_t *s) { return xorshift32_unit(s); }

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
    float *tax = realloc(w->ttc_ax, sizeof(float) * cap);
    if (!tax) return 0;
    w->ttc_ax = tax;
    float *tay = realloc(w->ttc_ay, sizeof(float) * cap);
    if (!tay) return 0;
    w->ttc_ay = tay;
    float *sx = realloc(w->slot_x, sizeof(float) * cap);
    if (!sx) return 0;
    w->slot_x = sx;
    float *sy = realloc(w->slot_y, sizeof(float) * cap);
    if (!sy) return 0;
    w->slot_y = sy;
    uint8_t *hs = realloc(w->has_slot, sizeof(uint8_t) * cap);
    if (!hs) return 0;
    w->has_slot = hs;
    uint8_t *ar = realloc(w->arrived, sizeof(uint8_t) * cap);
    if (!ar) return 0;
    w->arrived = ar;
    uint32_t *ca = realloc(w->csr_agents, sizeof(uint32_t) * cap);
    if (!ca) return 0;
    w->csr_agents = ca;
    float *cx = realloc(w->csr_x, sizeof(float) * cap);
    float *cy = realloc(w->csr_y, sizeof(float) * cap);
    float *cvx = realloc(w->csr_vx, sizeof(float) * cap);
    float *cvy = realloc(w->csr_vy, sizeof(float) * cap);
    float *cr = realloc(w->csr_r, sizeof(float) * cap);
    float *cm = realloc(w->csr_mass, sizeof(float) * cap);
    float *cag = realloc(w->csr_agg, sizeof(float) * cap);
    uint8_t *cf = realloc(w->csr_faction, sizeof(uint8_t) * cap);
    uint8_t *ic = realloc(w->in_contact, sizeof(uint8_t) * cap);
    if (!cx || !cy || !cvx || !cvy || !cr || !cm || !cag || !cf || !ic) return 0;
    w->csr_x = cx; w->csr_y = cy; w->csr_vx = cvx; w->csr_vy = cvy;
    w->csr_r = cr; w->csr_mass = cm; w->csr_agg = cag; w->csr_faction = cf;
    w->in_contact = ic;
    float *sax = realloc(w->slow_ax, sizeof(float) * cap);
    if (!sax) return 0;
    w->slow_ax = sax;
    float *say = realloc(w->slow_ay, sizeof(float) * cap);
    if (!say) return 0;
    w->slow_ay = say;
    for (size_t i = w->map_cap; i < cap; ++i) {
        w->agent_mob[i] = MOB_NONE;
        w->desx[i] = 0.0f;
        w->pressure[i] = 0.0f;
        w->desy[i] = 0.0f;
        w->spd[i] = 0.0f;
        w->ttc_ax[i] = 0.0f;
        w->ttc_ay[i] = 0.0f;
        w->slot_x[i] = 0.0f;
        w->slot_y[i] = 0.0f;
        w->has_slot[i] = 0;
        w->arrived[i] = 0;
        w->csr_agents[i] = 0;
        w->in_contact[i] = 0;
        w->slow_ax[i] = 0.0f;
        w->slow_ay[i] = 0.0f;
    }
    w->map_cap = cap;
    return 1;
}

static int alloc_flow(World *w) {
    w->blocked = calloc(FLOW_N, 1);
    w->blocked_tmp = calloc(FLOW_N, 1);
    w->heap = malloc(sizeof(HeapNode) * HEAP_MAX);
    w->ground = malloc(sizeof(float) * FLOW_N);
    w->smoke = calloc(FLOW_N, sizeof(float));
    w->smoke_tmp = calloc(FLOW_N, sizeof(float));
    w->height = calloc(FLOW_N, sizeof(float));
    w->corpse_density = calloc(FLOW_N, sizeof(float));
    w->terrain_type = calloc(FLOW_N, 1);
    w->water_depth = calloc(FLOW_N, sizeof(float));
    if (!w->blocked || !w->blocked_tmp || !w->heap || !w->ground ||
        !w->smoke || !w->smoke_tmp || !w->height || !w->corpse_density ||
        !w->terrain_type || !w->water_depth) return 0;
    for (int i = 0; i < FLOW_N; ++i) w->ground[i] = 1.0f;
    for (int i = 0; i < TREE_GRID_N; ++i) w->tree_grid_head[i] = -1;
    w->landscape_epoch = 1;
    for (int i = 0; i < FLOW_CACHE; ++i) {
        w->flow[i].dist = NULL;
        w->flow[i].dx = NULL;
        w->flow[i].dy = NULL;
        w->flow[i].valid = 0;
    }
    return 1;
}

World *world_create(size_t agent_capacity, size_t wall_capacity) {
    if (agent_capacity < 1) agent_capacity = 1;
    if (wall_capacity < 1) wall_capacity = 1;
    World *w = calloc(1, sizeof(*w));
    if (!w) return NULL;
#ifdef _OPENMP
    omp_init_lock(&w->flow_lock);
#endif
    w->swarm = swarm_create(agent_capacity);
    w->walls = walls_create(wall_capacity);
    w->blocked_epoch = -1;
    w->rng = 0x9E3779B9u;
    for (int i = 0; i < MOB_MAX; ++i) {
        w->mobs[i].leader = -1;
        w->mobs[i].mover = -1;
    }
    if (!w->swarm || !w->walls || !alloc_flow(w) || !ensure_maps(w)) {
        world_destroy(w);
        return NULL;
    }
    const char *clamp_env = getenv("SWARM_CLAMP_CONTACTS");
    if (clamp_env && clamp_env[0] == '1') w->clamp_contacts = 1;
    w->contact_k = 1.1e5f;
    w->contact_c = 2400.0f;
    w->contact_mu = 0.50f;
    w->contact_kappa = 2.0e5f;
    w->evac_physics = 1;
    w->substeps = 3;
    w->px_per_meter = 25.0f;
    w->wall_A = 300.0f;
    w->wall_B = 0.07f;
    w->crush_threshold_n = 0.0f;
    w->crush_duration_s = 1.5f;
    w->pressure_peak = 0.0f;
    w->wall_grid_epoch = -1;
    w->ttc_enabled = 0;
    w->ttc_k = 1.5f;
    w->ttc_tau0 = 3.0f;
    w->ttc_horizon = 3.5f;
    w->fov_cos = -1.0f;
    w->fov_occlusion = 0;
    w->social_proof = 0;
    w->sp_radius_m = 4.0f;
    w->sp_thresh = 0.25f;
    w->sp_accel = 3.0f;
    w->terrain_enabled = 0;
    w->cliff_slope_max = 0.70f;
    w->cliff_dz_max = 0.85f;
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
    free(world->smoke);
    free(world->smoke_tmp);
    free(world->height);
    free(world->corpse_density);
    free(world->terrain_type);
    free(world->water_depth);
    free(world->agent_mob);
    free(world->desx);
    free(world->desy);
    free(world->spd);
    free(world->pressure);
    free(world->ttc_ax);
    free(world->ttc_ay);
    free(world->slot_x);
    free(world->slot_y);
    free(world->has_slot);
    free(world->arrived);
    free(world->csr_agents);
    free(world->csr_x);
    free(world->csr_y);
    free(world->csr_vx);
    free(world->csr_vy);
    free(world->csr_r);
    free(world->csr_mass);
    free(world->csr_agg);
    free(world->csr_faction);
    free(world->in_contact);
    free(world->slow_ax);
    free(world->slow_ay);
    swarm_destroy(world->swarm);
    walls_destroy(world->walls);
#ifdef _OPENMP
    omp_destroy_lock(&world->flow_lock);
#endif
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

uint32_t world_wall_crossings(const World *world) { return world ? world->crossings : 0; }
uint32_t world_nan_events(const World *world) { return world ? world->nan_events : 0; }
float world_overlap_peak(const World *world) { return world ? world->overlap_peak : 0.0f; }
float world_overlap_now(const World *world) { return world ? world->overlap_now : 0.0f; }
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
        m->form_anchor_agent = -1;
        m->target_mob = MOB_NONE;
        m->ai_last_play = 0;
        m->ai_last_target = MOB_NONE;
        m->ai_last_turn = -1;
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

static float point_seg_dist_sq(float px, float py, float x1, float y1, float x2, float y2,
                               float *out_cx, float *out_cy) {
    float dx = x2 - x1;
    float dy = y2 - y1;
    float len2 = dx * dx + dy * dy;
    float t = 0.0f;
    if (len2 > 1.0e-8f) {
        t = ((px - x1) * dx + (py - y1) * dy) / len2;
        if (t < 0.0f) t = 0.0f;
        else if (t > 1.0f) t = 1.0f;
    }
    float cx = x1 + t * dx;
    float cy = y1 + t * dy;
    if (out_cx) *out_cx = cx;
    if (out_cy) *out_cy = cy;
    float ex = px - cx;
    float ey = py - cy;
    return ex * ex + ey * ey;
}

static int point_near_any_wall(const Walls *walls, float x, float y, float clearance_px) {
    if (!walls || walls->count == 0) return 0;
    float c2 = clearance_px * clearance_px;
    for (size_t i = 0; i < walls->count; ++i) {
        if (point_seg_dist_sq(x, y, walls->x1[i], walls->y1[i], walls->x2[i], walls->y2[i],
                              NULL, NULL) < c2) {
            return 1;
        }
    }
    return 0;
}

static void push_point_from_walls(const Walls *walls, float *x, float *y, float clearance_px) {
    if (!walls || walls->count == 0 || !x || !y) return;
    float c2 = clearance_px * clearance_px;
    for (int iter = 0; iter < 4; ++iter) {
        int pushed = 0;
        for (size_t i = 0; i < walls->count; ++i) {
            float cx = 0.0f, cy = 0.0f;
            float d2 = point_seg_dist_sq(*x, *y, walls->x1[i], walls->y1[i],
                                         walls->x2[i], walls->y2[i], &cx, &cy);
            if (d2 < c2) {
                float d = sqrtf(d2);
                float nx, ny;
                if (d > 1.0e-4f) {
                    nx = (*x - cx) / d;
                    ny = (*y - cy) / d;
                } else {
                    float wx = walls->x2[i] - walls->x1[i];
                    float wy = walls->y2[i] - walls->y1[i];
                    float wl = sqrtf(wx * wx + wy * wy);
                    nx = (wl > 1.0e-4f) ? (-wy / wl) : 1.0f;
                    ny = (wl > 1.0e-4f) ? ( wx / wl) : 0.0f;
                }
                *x = cx + nx * (clearance_px + 0.5f);
                *y = cy + ny * (clearance_px + 0.5f);
                pushed = 1;
            }
        }
        if (!pushed) break;
    }
}

int world_point_near_wall(const World *w, float x, float y, float clearance_px) {
    if (!w || !w->walls || w->walls->count == 0) return 0;
    return point_near_any_wall(w->walls, x, y, clearance_px);
}

static size_t spawn_agents(World *w, MobId id, size_t n, Region region, int disc, uint32_t seed) {
    Mob *m = mob_ptr(w, id);
    if (!m || n == 0) return 0;
    uint32_t rng = seed ? seed : 0xA341316Cu;
    size_t placed = 0;
    int attempts = 0;
    int limit = (int)n * 80;
    if (limit < 200) limit = 200;
    int has_walls = (w->walls && w->walls->count > 0);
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
        if (has_walls && point_near_any_wall(w->walls, x, y, radius + 3.0f)) continue;
        if (overlaps_any(w->swarm, x, y, radius)) continue;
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

static int mob_active_stats(const World *w, MobId id, float *out_cx, float *out_cy, int *out_has_king) {
    if (out_cx) *out_cx = 0.0f;
    if (out_cy) *out_cy = 0.0f;
    if (out_has_king) *out_has_king = 0;
    if (!mob_ok(w, id) || !w->swarm) return 0;
    const Swarm *s = w->swarm;
    float sx = 0.0f, sy = 0.0f;
    int n = 0, has_king = 0;
    for (size_t a = 0; a < s->count && a < w->map_cap; ++a) {
        if (w->agent_mob[a] != id) continue;
        if (s->role[a] == ROLE_KING) has_king = 1;
        if (s->state[a] == AGENT_ACTIVE) {
            sx += s->x[a];
            sy += s->y[a];
            n++;
        }
    }
    if (out_has_king) *out_has_king = has_king;
    if (n > 0) {
        if (out_cx) *out_cx = sx / (float)n;
        if (out_cy) *out_cy = sy / (float)n;
    }
    return n;
}

static int mob_is_king_or_royal_guard(const World *w, MobId id) {
    const Mob *m = mob_ptr_c(w, id);
    if (!m) return 1;
    int has_king = 0;
    mob_active_stats(w, id, NULL, NULL, &has_king);
    if (has_king) return 1;
    if (m->form_shape == FORM_RING && m->form_anchor_agent >= 0) return 1;
    return 0;
}

static int mob_pick_leader_agent(const World *w, MobId id) {
    if (!mob_ok(w, id) || !w->swarm) return -1;
    const Swarm *s = w->swarm;
    int fallback = -1;
    for (size_t a = 0; a < s->count && a < w->map_cap; ++a) {
        if (w->agent_mob[a] != id || s->state[a] != AGENT_ACTIVE) continue;
        if (s->role[a] == ROLE_LEADER) return (int)a;
        if (fallback < 0) fallback = (int)a;
    }
    return fallback;
}

static int has_free_mob_slot(const World *w) {
    if (!w) return 0;
    for (int i = 0; i < MOB_MAX; ++i) {
        if (!w->mobs[i].alive) return 1;
    }
    return 0;
}

static void set_mob_reorg_cooldown(World *w, MobId id) {
    Mob *m = mob_ptr(w, id);
    if (!m) return;
    if (w->wego_phase == WEGO_DEPLOY) {
        m->reorganize_cd_turn = 0;
        m->reorganize_cd_s = 0.0f;
        return;
    }
    if (w->wego_turn > 0) {
        m->reorganize_cd_turn = w->wego_turn + MOB_REORG_COOLDOWN_TURNS;
    }
    m->reorganize_cd_s = MOB_REORG_COOLDOWN_S;
}

int mob_initial_count(const World *w, MobId id) {
    const Mob *m = mob_ptr_c(w, id);
    if (!m) return 0;
    if (m->initial_n > 0) return m->initial_n;
    return mob_active_stats(w, id, NULL, NULL, NULL);
}

int mob_reorg_cooldown_turns(const World *w, MobId id) {
    const Mob *m = mob_ptr_c(w, id);
    if (!m) return 0;
    if (w->wego_phase == WEGO_DEPLOY) return 0;
    if (w->wego_turn > 0) {
        int rem = m->reorganize_cd_turn - w->wego_turn;
        return rem > 0 ? rem : 0;
    }
    if (m->reorganize_cd_s > 0.05f) {
        return (int)ceilf(m->reorganize_cd_s / 4.0f);
    }
    return 0;
}

MobId mob_merge(World *w, MobId dst, MobId src) {
    Mob *dm = mob_ptr(w, dst);
    Mob *sm = mob_ptr(w, src);
    if (!dm || !sm || dst == src) return MOB_NONE;

    /* Reassign all agents from src into dst */
    for (size_t i = 0; i < w->swarm->count && i < w->map_cap; ++i) {
        if (w->agent_mob[i] == src) w->agent_mob[i] = dst;
    }

    /* Reconstitute combined active mass so merged block resists lone routs */
    int combined_active = mob_active_stats(w, dst, NULL, NULL, NULL);
    dm->initial_n = (combined_active > 0) ? combined_active : (dm->initial_n + sm->initial_n);
    if (dm->ai_mode == AI_RESERVE && sm->ai_mode == AI_HOLD_COUNTER) {
        dm->ai_mode = AI_HOLD_COUNTER;
    }
    if (dm->target_mob == src || dm->target_mob == dst) dm->target_mob = MOB_NONE;
    dm->form_dirty = 1;

    /* Sync CommandNode links: retire src leaf, preserve living leader if dst lost its own */
    int cn_src = world_cmd_find_mob(w, src);
    int cn_dst = world_cmd_find_mob(w, dst);
    if (cn_src != CMD_NONE) {
        CommandNode *ns = &w->cmd_nodes[cn_src];
        if (cn_dst != CMD_NONE) {
            CommandNode *nd = &w->cmd_nodes[cn_dst];
            if (nd->leader_agent < 0 && ns->leader_agent >= 0) {
                nd->leader_agent = ns->leader_agent;
                nd->succession_timer = 0.0f;
            }
        }
        ns->alive = 0;
        ns->mob_id = MOB_NONE;
        ns->leader_agent = -1;
        ns->has_pending = 0;
    }
    if (cn_dst != CMD_NONE) {
        w->cmd_nodes[cn_dst].has_pending = 0;
    }

    /* Sync queued WegoOrders: remove orders for absorbed src, remap any target_mob == src -> dst */
    int out_oc = 0;
    for (int i = 0; i < w->wego_order_count; ++i) {
        WegoOrder o = w->wego_orders[i];
        if (o.mob_id == src || (cn_src != CMD_NONE && o.cmd_node == cn_src)) continue;
        if (o.has_target_mob && o.target_mob == src) {
            if (o.mob_id == dst) {
                o.has_target_mob = 0;
                o.target_mob = MOB_NONE;
            } else {
                o.target_mob = dst;
            }
        }
        if (o.mob_id == dst) o.cmd_node = cn_dst;
        w->wego_orders[out_oc++] = o;
    }
    w->wego_order_count = out_oc;

    /* Remap any enemy/friendly mob's explicit target_mob pointing at absorbed src -> dst */
    for (int k = 0; k < MOB_MAX; ++k) {
        if (!w->mobs[k].alive) continue;
        if (w->mobs[k].target_mob == src) {
            w->mobs[k].target_mob = (k == dst) ? MOB_NONE : dst;
        }
        if (w->mobs[k].ai_last_target == src) {
            w->mobs[k].ai_last_target = (k == dst) ? MOB_NONE : dst;
        }
    }

    mob_destroy(w, src);
    return dst;
}

MobId mob_split(World *w, MobId id, const AgentSet *set) {
    Mob *src = mob_ptr(w, id);
    if (!src || !set || set->count == 0) return MOB_NONE;
    int act_before = mob_active_stats(w, id, NULL, NULL, NULL);
    int init_before = src->initial_n > 0 ? src->initial_n : act_before;

    MobId nid = mob_create(w, src->params);
    if (nid == MOB_NONE) return MOB_NONE;
    src = &w->mobs[id];
    Mob *dst = &w->mobs[nid];

    /* Preserve combat, formation, doctrine & retreat attributes on the split wing */
    dst->faction = src->faction;
    dst->unit_type = src->unit_type;
    dst->doctrine = src->doctrine;
    dst->form_flex_m = src->form_flex_m;
    dst->ai_mode = src->ai_mode;
    dst->has_retreat = src->has_retreat;
    dst->retreat_x = src->retreat_x;
    dst->retreat_y = src->retreat_y;
    dst->target_king_faction = src->target_king_faction;
    dst->target_mob = src->target_mob;
    dst->form_theta = src->form_theta;
    dst->form_spacing_m = src->form_spacing_m;
    dst->form_target_ranks = src->form_target_ranks;
    dst->form_shape = src->form_shape;

    size_t moved = 0;
    for (size_t i = 0; i < set->count; ++i) {
        size_t a = set->agents[i];
        if (a >= w->swarm->count || a >= w->map_cap) continue;
        if (w->agent_mob[a] != id) continue;
        w->agent_mob[a] = nid;
        moved++;
    }
    if (moved == 0) {
        mob_destroy(w, nid);
        return MOB_NONE;
    }

    int act_src = mob_active_stats(w, id, NULL, NULL, NULL);
    int act_dst = mob_active_stats(w, nid, NULL, NULL, NULL);
    if (act_before > 0 && init_before > 0) {
        int dst_init = (int)lroundf((float)init_before * ((float)act_dst / (float)act_before));
        int src_init = init_before - dst_init;
        if (dst_init < act_dst) dst_init = act_dst;
        if (src_init < act_src) src_init = act_src;
        src->initial_n = src_init;
        dst->initial_n = dst_init;
    } else {
        src->initial_n = act_src;
        dst->initial_n = act_dst;
    }
    src->form_dirty = 1;
    dst->form_dirty = 1;

    /* Sync CommandNode hierarchy: attach sibling leaf under same parent & prevent fake leader loss */
    int cn_old = world_cmd_find_mob(w, id);
    if (cn_old != CMD_NONE) {
        CommandNode *no = &w->cmd_nodes[cn_old];
        no->has_pending = 0;
        int old_la = no->leader_agent;
        int la_new = mob_pick_leader_agent(w, nid);
        if (old_la >= 0 && (size_t)old_la < w->map_cap && w->agent_mob[old_la] == nid) {
            la_new = old_la;
            no->leader_agent = mob_pick_leader_agent(w, id);
        }
        int parent_id = no->parent_id;
        int sq_sz = no->squad_size;
        float hop_s = no->relay_delay_s;
        int cn_new = world_cmd_create(w, parent_id, TIER_COMPANY, dst->faction, nid, la_new, hop_s);
        if (cn_new != CMD_NONE) {
            w->cmd_nodes[cn_new].squad_size = sq_sz;
        }
    }

    /* Cancel stale pending WegoOrders for the split mob so both halves receive fresh orders */
    world_wego_cancel_mob(w, id);

    /* If id has no live agents remaining, remap enemy target_mob pointers to nid */
    if (act_src == 0) {
        int live_src = 0;
        for (size_t a = 0; a < w->swarm->count && a < w->map_cap; ++a) {
            if (w->agent_mob[a] == id && w->swarm->state[a] != AGENT_DEAD) { live_src = 1; break; }
        }
        if (!live_src) {
            for (int k = 0; k < MOB_MAX; ++k) {
                if (w->mobs[k].alive && w->mobs[k].target_mob == id) w->mobs[k].target_mob = nid;
            }
            for (int i = 0; i < w->wego_order_count; ++i) {
                if (w->wego_orders[i].has_target_mob && w->wego_orders[i].target_mob == id) {
                    w->wego_orders[i].target_mob = nid;
                }
            }
        }
    }

    return nid;
}

typedef struct {
    size_t agent;
    float key;
} SplitEntry;

static int cmp_split_entry(const void *pa, const void *pb) {
    const SplitEntry *a = (const SplitEntry *)pa;
    const SplitEntry *b = (const SplitEntry *)pb;
    if (a->key < b->key) return -1;
    if (a->key > b->key) return  1;
    return (a->agent > b->agent) - (a->agent < b->agent);
}

int mob_can_split(const World *w, MobId id) {
    const Mob *m = mob_ptr_c(w, id);
    if (!m || m->faction == 0) return 0;
    if (!has_free_mob_slot(w)) return 0;
    if (mob_is_king_or_royal_guard(w, id)) return 0;
    if (mob_reorg_cooldown_turns(w, id) > 0) return 0;
    int act = mob_active_stats(w, id, NULL, NULL, NULL);
    return act >= MOB_SPLIT_MIN_ACTIVE;
}

int mob_can_merge(const World *w, MobId dst, MobId src, float max_dist_m) {
    const Mob *dm = mob_ptr_c(w, dst);
    const Mob *sm = mob_ptr_c(w, src);
    if (!dm || !sm || dst == src) return 0;
    if (dm->faction == 0 || dm->faction != sm->faction) return 0;
    if (dm->unit_type != sm->unit_type) return 0;
    if (mob_is_king_or_royal_guard(w, dst) || mob_is_king_or_royal_guard(w, src)) return 0;
    if (mob_reorg_cooldown_turns(w, dst) > 0 || mob_reorg_cooldown_turns(w, src) > 0) return 0;
    float x1 = 0.0f, y1 = 0.0f, x2 = 0.0f, y2 = 0.0f;
    int n1 = mob_active_stats(w, dst, &x1, &y1, NULL);
    int n2 = mob_active_stats(w, src, &x2, &y2, NULL);
    if (n1 <= 0 || n2 <= 0) return 0;
    if (max_dist_m > 0.0f) {
        float S = w->px_per_meter > 0.1f ? w->px_per_meter : 18.0f;
        float d_m = hypotf(x2 - x1, y2 - y1) / S;
        if (d_m > max_dist_m) return 0;
    }
    return 1;
}

MobId mob_split_half(World *w, MobId id, int mode) {
    if (!mob_can_split(w, id)) return MOB_NONE;
    Mob *m = mob_ptr(w, id);
    Swarm *s = w->swarm;
    float cx = 0.0f, cy = 0.0f;
    int n = mob_active_stats(w, id, &cx, &cy, NULL);
    if (n < MOB_SPLIT_MIN_ACTIVE) return MOB_NONE;

    uint8_t fac = m->faction;
    uint8_t ut = m->unit_type;
    int orig_shape = m->form_shape;
    int orig_doc = m->doctrine;
    float orig_flex = m->form_flex_m;
    float orig_front = m->form_frontage_m;
    int orig_ranks = m->form_target_ranks > 0 ? m->form_target_ranks : 4;
    float orig_sp = m->form_spacing_m > 0.35f ? m->form_spacing_m : 0.78f;
    float facing = m->form_theta;
    if (m->mode != MODE_FORMATION) {
        facing = (fac == 1) ? 0.0f : 3.14159265f;
    }
    float fx = cosf(facing);
    float fy = sinf(facing);
    float rx = -fy;
    float ry = fx;

    SplitEntry stack_buf[1024];
    SplitEntry *buf = stack_buf;
    SplitEntry *heap_buf = NULL;
    if (n > 1024) {
        heap_buf = malloc(sizeof(SplitEntry) * (size_t)n);
        if (!heap_buf) return MOB_NONE;
        buf = heap_buf;
    }
    int idx = 0;
    for (size_t a = 0; a < s->count && a < w->map_cap; ++a) {
        if (w->agent_mob[a] != id || s->state[a] != AGENT_ACTIVE) continue;
        float dx = s->x[a] - cx;
        float dy = s->y[a] - cy;
        buf[idx].agent = a;
        buf[idx].key = (mode == MOB_SPLIT_MODE_ECHELON)
                       ? -(dx * fx + dy * fy) /* rear half has larger key */
                       :  (dx * rx + dy * ry); /* right wing has larger key */
        idx++;
    }
    qsort(buf, (size_t)idx, sizeof(SplitEntry), cmp_split_entry);

    int split_start = idx / 2;
    size_t move_n = (size_t)(idx - split_start);
    size_t stack_ids[1024];
    size_t *move_ids = stack_ids;
    size_t *heap_ids = NULL;
    if (move_n > 1024) {
        heap_ids = malloc(sizeof(size_t) * move_n);
        if (!heap_ids) { free(heap_buf); return MOB_NONE; }
        move_ids = heap_ids;
    }
    for (size_t k = 0; k < move_n; ++k) {
        move_ids[k] = buf[split_start + (int)k].agent;
    }
    AgentSet set;
    set.agents = move_ids;
    set.count = move_n;
    MobId nid = mob_split(w, id, &set);
    free(heap_ids);
    free(heap_buf);
    if (nid == MOB_NONE) return MOB_NONE;

    /* Assign clean formation slots for both halves (FORM_LINE default; preserve SKIRMISH/WEDGE for specialists) */
    int shape = FORM_LINE;
    if (ut == UNIT_ARCHER && orig_shape == FORM_SKIRMISH) shape = FORM_SKIRMISH;
    else if (ut == UNIT_CAVALRY && orig_shape == FORM_WEDGE) shape = FORM_WEDGE;
    float sp = (shape == FORM_WEDGE) ? fmaxf(orig_sp, 1.00f) : orig_sp;
    float half_front = (orig_front > 1.0f) ? fmaxf(4.5f, orig_front * 0.52f) : 0.0f;

    float c1x = cx, c1y = cy, c2x = cx, c2y = cy;
    mob_active_stats(w, id, &c1x, &c1y, NULL);
    mob_active_stats(w, nid, &c2x, &c2y, NULL);

    mob_set_doctrine(w, id, orig_doc);
    mob_set_doctrine(w, nid, orig_doc);
    mob_set_formation_flex(w, id, orig_flex);
    mob_set_formation_flex(w, nid, orig_flex);

    if (w->wego_phase == WEGO_DEPLOY) {
        float S = w->px_per_meter > 0.1f ? w->px_per_meter : 18.0f;
        float sep = hypotf(c2x - c1x, c2y - c1y);
        if (sep < 3.5f * S) {
            float push = 2.2f * S;
            float dx = (mode == MOB_SPLIT_MODE_ECHELON) ? (-fx * push) : (rx * push);
            float dy = (mode == MOB_SPLIT_MODE_ECHELON) ? (-fy * push) : (ry * push);
            c1x -= dx; c1y -= dy;
            c2x += dx; c2y += dy;
        }
        Vec2 a1 = world_clamp_formation_in_zone(w, fac, id, vec2(c1x, c1y), facing,
                                                shape, half_front, orig_ranks, sp, 2.5f, 1.5f);
        Vec2 a2 = world_clamp_formation_in_zone(w, fac, nid, vec2(c2x, c2y), facing,
                                                shape, half_front, orig_ranks, sp, 2.5f, 1.5f);
        mob_deploy_formation(w, id, a1, facing, shape, half_front, orig_ranks, sp);
        mob_deploy_formation(w, nid, a2, facing, shape, half_front, orig_ranks, sp);
    } else {
        Vec2 a1 = world_clamp_formation_anchor(w, id, vec2(c1x, c1y), facing,
                                               shape, half_front, orig_ranks, sp, 4.5f);
        Vec2 a2 = world_clamp_formation_anchor(w, nid, vec2(c2x, c2y), facing,
                                               shape, half_front, orig_ranks, sp, 4.5f);
        mob_set_formation_auto(w, id, a1, facing, shape, half_front, orig_ranks, sp);
        mob_set_formation_auto(w, nid, a2, facing, shape, half_front, orig_ranks, sp);
    }

    set_mob_reorg_cooldown(w, id);
    set_mob_reorg_cooldown(w, nid);
    return nid;
}

MobId mob_merge_tactical(World *w, MobId dst, MobId src, float max_dist_m) {
    if (!mob_can_merge(w, dst, src, max_dist_m)) return MOB_NONE;
    Mob *dm = mob_ptr(w, dst);
    float x1 = 0.0f, y1 = 0.0f, x2 = 0.0f, y2 = 0.0f;
    int n1 = mob_active_stats(w, dst, &x1, &y1, NULL);
    int n2 = mob_active_stats(w, src, &x2, &y2, NULL);
    if (n1 <= 0 || n2 <= 0) return MOB_NONE;

    uint8_t fac = dm->faction;
    uint8_t ut = dm->unit_type;
    int doc = dm->doctrine;
    float flex = dm->form_flex_m;
    int shape = (dm->form_shape == FORM_SKIRMISH && ut == UNIT_ARCHER) ? FORM_SKIRMISH :
                ((dm->form_shape == FORM_WEDGE && ut == UNIT_CAVALRY) ? FORM_WEDGE : FORM_LINE);
    int ranks = dm->form_target_ranks > 0 ? dm->form_target_ranks : 4;
    float sp = (shape == FORM_WEDGE) ? fmaxf(dm->form_spacing_m, 1.00f)
                                     : (dm->form_spacing_m > 0.35f ? dm->form_spacing_m : 0.78f);
    float facing = (dm->mode == MODE_FORMATION) ? dm->form_theta : (fac == 1 ? 0.0f : 3.14159265f);
    float mx = (x1 * (float)n1 + x2 * (float)n2) / (float)(n1 + n2);
    float my = (y1 * (float)n1 + y2 * (float)n2) / (float)(n1 + n2);

    if (mob_merge(w, dst, src) == MOB_NONE) return MOB_NONE;

    mob_set_doctrine(w, dst, doc);
    mob_set_formation_flex(w, dst, flex);
    if (w->wego_phase == WEGO_DEPLOY) {
        Vec2 anc = world_clamp_formation_in_zone(w, fac, dst, vec2(mx, my), facing,
                                                 shape, 0.0f, ranks, sp, 2.5f, 1.5f);
        mob_deploy_formation(w, dst, anc, facing, shape, 0.0f, ranks, sp);
    } else {
        Vec2 anc = world_clamp_formation_anchor(w, dst, vec2(mx, my), facing,
                                                shape, 0.0f, ranks, sp, 4.5f);
        mob_set_formation_auto(w, dst, anc, facing, shape, 0.0f, ranks, sp);
    }

    set_mob_reorg_cooldown(w, dst);
    return dst;
}

void mob_set_goal(World *w, MobId id, Vec2 pt) {
    Mob *m = mob_ptr(w, id);
    if (!m) return;
    m->mode = MODE_GOAL;
    m->goal_x = pt.x;
    m->goal_y = pt.y;
}

void mob_set_heading(World *w, MobId id, Vec2 dir) {
    Mob *m = mob_ptr(w, id);
    if (!m) return;
    float len = sqrtf(dir.x * dir.x + dir.y * dir.y);
    if (len < 1e-5f) return;
    m->mode = MODE_HEADING;
    m->goal_x = dir.x / len;
    m->goal_y = dir.y / len;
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

void world_set_fast_open_flow(World *w, int enabled) {
    if (w) w->fast_open_flow = enabled ? 1 : 0;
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
    /* Deep lake water cells are strictly impassable for routing */
    if (w->has_water && w->water_depth) {
        for (int i = 0; i < FLOW_N; ++i) {
            if (w->water_depth[i] >= WATER_DEEP_M) w->blocked[i] = 1;
        }
    }
    /* Solid castle towers block Dijkstra flow cells inside their masonry footprint */
    for (int ti = 0; ti < w->castle_tower_count; ++ti) {
        const WorldCastleTower *tw = &w->castle_towers[ti];
        int cx0 = (int)floorf((tw->x - tw->radius) / FLOW_CELL);
        int cx1 = (int)ceilf((tw->x + tw->radius) / FLOW_CELL);
        int cy0 = (int)floorf((tw->y - tw->radius) / FLOW_CELL);
        int cy1 = (int)ceilf((tw->y + tw->radius) / FLOW_CELL);
        if (cx0 < 0) cx0 = 0;
        if (cy0 < 0) cy0 = 0;
        if (cx1 >= FLOW_W) cx1 = FLOW_W - 1;
        if (cy1 >= FLOW_H) cy1 = FLOW_H - 1;
        for (int cy = cy0; cy <= cy1; ++cy) {
            float py = ((float)cy + 0.5f) * FLOW_CELL;
            for (int cx = cx0; cx <= cx1; ++cx) {
                float px = ((float)cx + 0.5f) * FLOW_CELL;
                float dx = px - tw->x;
                float dy = py - tw->y;
                if (tw->shape == 1) {
                    if (fabsf(dx) <= tw->radius && fabsf(dy) <= tw->radius) {
                        w->blocked[(size_t)cy * FLOW_W + (size_t)cx] = 1;
                    }
                } else {
                    if (dx * dx + dy * dy <= tw->radius * tw->radius) {
                        w->blocked[(size_t)cy * FLOW_W + (size_t)cx] = 1;
                    }
                }
            }
        }
    }
    /* No extra dilation: a door or narrow gate must stay open in the flow field. */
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
    FlowField *f = NULL;
#ifdef _OPENMP
    omp_set_lock(&w->flow_lock);
#endif
    {
        for (int i = 0; i < FLOW_CACHE; ++i) {
            FlowField *cand = &w->flow[i];
            if (cand->valid && cand->epoch == w->wall_epoch && cand->cost_epoch == w->cost_epoch &&
                cand->gx == goal_x && cand->gy == goal_y) {
                f = cand;
                break;
            }
        }
        if (!f) {
            f = &w->flow[w->flow_clock % FLOW_CACHE];
            w->flow_clock++;
            if (!f->dist) f->dist = malloc(sizeof(float) * FLOW_N);
            if (!f->dx)   f->dx   = malloc(sizeof(float) * FLOW_N);
            if (!f->dy)   f->dy   = malloc(sizeof(float) * FLOW_N);
            if (!f->dist || !f->dx || !f->dy) {
                f->valid = 0;
                f = NULL;
            } else {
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
        float cell_m = FLOW_CELL / (w->px_per_meter > 0.1f ? w->px_per_meter : 25.0f);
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
                if (w->terrain_enabled && w->height) {
                    if (fabsf(w->height[node.i] - w->height[side_a]) > w->cliff_dz_max ||
                        fabsf(w->height[node.i] - w->height[side_b]) > w->cliff_dz_max ||
                        fabsf(w->height[ni] - w->height[side_a]) > w->cliff_dz_max ||
                        fabsf(w->height[ni] - w->height[side_b]) > w->cliff_dz_max) continue;
                }
            }
            float cell_cost = w->ground ? w->ground[ni] : 1.0f;
            if (w->smoke_enabled && w->dynamic_routing && w->smoke) {
                cell_cost += 18.0f * w->smoke[ni];
            }
            if (w->terrain_enabled && w->height) {
                /* Walking direction is ni -> node.i */
                float dz = w->height[node.i] - w->height[ni];
                float dist_m = STEP_COST[k] * cell_m;
                float slope = dz / dist_m;
                if (fabsf(dz) > w->cliff_dz_max || fabsf(slope) > w->cliff_slope_max) continue;
                cell_cost *= expf(3.2f * fabsf(slope + 0.05f));
            }
            float nd = node.d + STEP_COST[k] * cell_cost;
            if (nd + 1.0e-6f < f->dist[ni]) {
                f->dist[ni] = nd;
                HeapNode nxt;
                nxt.d = nd;
                nxt.i = ni;
                heap_push(w->heap, &hn, nxt);
            }
        }
    }
    float cell_m_g = FLOW_CELL / (w->px_per_meter > 0.1f ? w->px_per_meter : 25.0f);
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
            if (w->blocked[ni]) continue;
            if (w->terrain_enabled && w->height) {
                float dz = w->height[ni] - w->height[i];
                float slope = dz / (STEP_COST[k] * cell_m_g);
                if (fabsf(dz) > w->cliff_dz_max || fabsf(slope) > w->cliff_slope_max) continue;
            }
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
    f->epoch = w->wall_epoch;
    f->cost_epoch = w->cost_epoch;
    f->gx = goal_x;
    f->gy = goal_y;
    f->valid = 1;
            }
        }
    }
#ifdef _OPENMP
    omp_unset_lock(&w->flow_lock);
#endif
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
    if (!f || !f->dist || !f->dx || !f->dy) {
        *dx = 0.0f;
        *dy = 0.0f;
        *dist_px = 1.0e20f;
        return;
    }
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
        if (w->combat_enabled && s->state[a] != AGENT_ACTIVE) continue;
        w->mobs[id].centroid_x += s->x[a];
        w->mobs[id].centroid_y += s->y[a];
        w->mobs[id].centroid_n++;
    }
    for (int i = 0; i < MOB_MAX; ++i) {
        if (w->mobs[i].centroid_n <= 0) continue;
        if (w->mobs[i].initial_n == 0) w->mobs[i].initial_n = w->mobs[i].centroid_n;
        float n = (float)w->mobs[i].centroid_n;
        w->mobs[i].centroid_x /= n;
        w->mobs[i].centroid_y /= n;
    }
}

static void tick_mob_timers(World *w) {
    for (int i = 0; i < MOB_MAX; ++i) {
        Mob *m = &w->mobs[i];
        if (!m->alive) continue;
        if (m->leader_shock_timer > 0.0f) {
            m->leader_shock_timer -= PHYSICS_DT;
            if (m->leader_shock_timer < 0.0f) m->leader_shock_timer = 0.0f;
        }
        if (m->reorganize_cd_s > 0.0f) {
            m->reorganize_cd_s -= PHYSICS_DT;
            if (m->reorganize_cd_s < 0.0f) m->reorganize_cd_s = 0.0f;
        }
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
        float wp_r = w->combat_enabled ? 42.0f : 22.0f;
        if (dx * dx + dy * dy > wp_r * wp_r) continue;
        if (m->wp_i + 1 < m->wp_n) m->wp_i++;
        else if (m->wp_loop) m->wp_i = 0;
        else if (!w->combat_enabled) m->mode = MODE_HOLD;
    }
}

static inline float clamp_on_map_x(float x) {
    if (x < 55.0f) return 55.0f;
    if (x > 745.0f) return 745.0f;
    return x;
}

static inline float clamp_on_map_y(float y) {
    if (y < 55.0f) return 55.0f;
    if (y > 545.0f) return 545.0f;
    return y;
}

static void prefer_direction(World *w, size_t a, Mob *m, Steer *st, float *goal_dist) {
    *goal_dist = -1.0f;
    Swarm *s = w->swarm;
    float x = s->x[a];
    float y = s->y[a];
    if (s->state[a] == AGENT_ROUTING) {
        if (w->combat_enabled) {
            /* Combat routing stays on the battlefield: retreat toward nearest living friendly
               ROLE_LEADER / ROLE_KING (preferring one out of immediate melee) or steady rear anchor. */
            uint8_t fac = s->faction[a];
            float S = w->px_per_meter > 0.1f ? w->px_per_meter : 25.0f;
            float min_pull2 = (3.5f * S) * (3.5f * S);
            float max_king_rally2 = (22.0f * S) * (22.0f * S);
            float tx = 0.0f, ty = 0.0f;
            int found = 0;
            float best_d2 = 1e30f;
            int king_idx = -1;
            int near_idx = -1;
            float near_d2 = 1e30f;
            for (int i = 0; i < w->rally_n; ++i) {
                if (w->rally_fac[i] != fac) continue;
                float rdx = w->rally_x[i] - x;
                float rdy = w->rally_y[i] - y;
                float d2 = rdx * rdx + rdy * rdy;
                /* King's rally support only applies within tactical command range (<= 22m) */
                if (w->rally_is_king[i] && d2 > max_king_rally2) continue;
                if (w->rally_is_king[i]) king_idx = i;
                if (d2 < near_d2) { near_d2 = d2; near_idx = i; }
                if (d2 >= min_pull2 && d2 < best_d2) {
                    best_d2 = d2;
                    tx = w->rally_x[i];
                    ty = w->rally_y[i];
                    found = 1;
                }
            }
            if (!found && king_idx >= 0) {
                tx = w->rally_x[king_idx];
                ty = w->rally_y[king_idx];
                found = 1;
            } else if (!found && near_idx >= 0) {
                tx = w->rally_x[near_idx];
                ty = w->rally_y[near_idx];
                found = 1;
            }
            if (!found && (fac == 1 || fac == 2) && w->has_rear[fac]) {
                tx = w->rear_x[fac];
                ty = w->rear_y[fac];
                found = 1;
            }
            if (!found) {
                if (m->has_retreat) {
                    tx = clamp_on_map_x(m->retreat_x);
                    ty = clamp_on_map_y(y);
                } else {
                    tx = (fac == 2) ? 720.0f : 80.0f;
                    ty = clamp_on_map_y(y);
                }
            }
            tx = clamp_on_map_x(tx);
            ty = clamp_on_map_y(ty);
            float dx = tx - x;
            float dy = ty - y;
            *goal_dist = sqrtf(dx * dx + dy * dy);
            if (w->walls->count == 0 || walls_los_clear(w->walls, x, y, tx, ty)) {
                if (*goal_dist > 6.0f) steer_add(st, dx, dy, 1.0f);
                return;
            }
            if (m->has_retreat) {
                FlowField *f = flow_for_goal(w, m->retreat_x, m->retreat_y);
                float fdx = 0.0f, fdy = 0.0f, fd = 0.0f;
                flow_sample(w, f, x, y, &fdx, &fdy, &fd);
                (void)fd;
                if (fdx * fdx + fdy * fdy > 1.0e-6f) {
                    steer_add(st, fdx, fdy, 1.0f);
                    return;
                }
            }
            steer_add(st, dx, dy, 1.0f);
            return;
        }
        if (m->has_retreat) {
            float ex = m->retreat_x;
            float ey = y < 70.0f ? 70.0f : (y > 530.0f ? 530.0f : y);
            float dx = ex - x;
            float dy = ey - y;
            *goal_dist = fabsf(dx);
            if (w->walls->count == 0 || walls_los_clear(w->walls, x, y, ex, ey)) {
                if (fabsf(dx) > 12.0f || fabsf(dy) > 4.0f) {
                    steer_add(st, dx, dy * 0.35f, 1.0f);
                }
                return;
            }
            FlowField *f = flow_for_goal(w, ex, m->retreat_y);
            float fdx = 0.0f, fdy = 0.0f, fd = 0.0f;
            flow_sample(w, f, x, y, &fdx, &fdy, &fd);
            (void)fd;
            if (fdx * fdx + fdy * fdy > 1.0e-6f) steer_add(st, fdx, fdy, 1.0f);
            else steer_add(st, dx, dy, 1.0f);
            return;
        }
    }
    if (m->mode == MODE_HOLD || m->mode == MODE_STOP) return;
    if (m->mode == MODE_HEADING) {
        steer_add(st, m->goal_x, m->goal_y, 1.0f);
        if (m->keep_right > 0.0f) steer_add(st, -m->goal_y, m->goal_x, m->keep_right);
    }
    float gx, gy;
    int has_goal = 0;
    if (w->combat_enabled && s->role[a] == ROLE_KING && s->state[a] == AGENT_ACTIVE && m->has_retreat) {
        float S = w->px_per_meter > 0.1f ? w->px_per_meter : 25.0f;
        float threat_r2 = (7.5f * S) * (7.5f * S);
        int threatened = 0;
        for (size_t b = 0; b < s->count; ++b) {
            if (b == a || s->state[b] != AGENT_ACTIVE || s->faction[b] == 0 || s->faction[b] == s->faction[a]) continue;
            float dx = s->x[b] - x;
            float dy = s->y[b] - y;
            if (dx * dx + dy * dy <= threat_r2) { threatened = 1; break; }
        }
        if (threatened) {
            /* Evade threat while staying >= 8m away from borders/corners so King never pins himself */
            float safe_pad = fmaxf(8.0f * S, 76.0f);
            if (safe_pad > 0.30f * (float)WIN_HEIGHT) safe_pad = 0.30f * (float)WIN_HEIGHT;
            gx = fmaxf(safe_pad, fminf((float)WIN_WIDTH  - safe_pad, m->retreat_x));
            gy = fmaxf(safe_pad, fminf((float)WIN_HEIGHT - safe_pad, m->retreat_y));
            has_goal = 1;
        } else if (active_goal(m, &gx, &gy)) {
            has_goal = 1;
        }
    } else if (m->mode == MODE_FORMATION && w->has_slot && a < w->map_cap && w->has_slot[a]) {
        float sx = w->slot_x[a];
        float sy = w->slot_y[a];
        float pdx = sx - x;
        float pdy = sy - y;
        float pd = sqrtf(pdx * pdx + pdy * pdy);
        float S = w->px_per_meter > 0.1f ? w->px_per_meter : 25.0f;
        *goal_dist = pd;
        if (pd > 5.0f * S) {
            gx = m->form_x;
            gy = m->form_y;
            has_goal = 1;
        } else if (pd > 0.25f * S) {
            steer_add(st, pdx, pdy, 1.0f);
        }
    } else if (w->exit_count > 0 && s->exit_choice[a] >= 0 && s->exit_choice[a] < w->exit_count) {
        gx = w->exits[s->exit_choice[a]].x;
        gy = w->exits[s->exit_choice[a]].y;
        has_goal = 1;
    } else if (active_goal(m, &gx, &gy)) {
        has_goal = 1;
    }
    if (has_goal) {
        if (w->combat_enabled && m->mode == MODE_GOAL && s->role[a] == ROLE_SOLDIER) {
            if (w->arrived && a < w->map_cap && w->arrived[a]) {
                *goal_dist = 0.0f;
                return;
            }
            float S = w->px_per_meter > 0.1f ? w->px_per_meter : 25.0f;
            float pdx = gx - x;
            float pdy = gy - y;
            float pd = sqrtf(pdx * pdx + pdy * pdy);
            *goal_dist = pd;

            /* 1. Shared macro heading from mob centroid (parallel general direction, not 1-pixel convergence) */
            float mdx = gx - m->centroid_x;
            float mdy = gy - m->centroid_y;
            float md = sqrtf(mdx * mdx + mdy * mdy);
            if (m->centroid_n > 4 && md > 24.0f) {
                float fdx = 0.0f, fdy = 0.0f, fd = 0.0f;
                if (!(w->fast_open_flow && (!w->walls || w->walls->count == 0) && !w->smoke_enabled)) {
                    FlowField *f = flow_for_goal(w, gx, gy);
                    flow_sample(w, f, m->centroid_x, m->centroid_y, &fdx, &fdy, &fd);
                    (void)fd;
                }
                if (fdx * fdx + fdy * fdy > 1.0e-6f) steer_add(st, fdx, fdy, 0.80f);
                else steer_add(st, mdx, mdy, 0.80f);
                /* Very mild inward cohesion only if straggling far from the group */
                float cdx = m->centroid_x - x;
                float cdy = m->centroid_y - y;
                float cd = sqrtf(cdx * cdx + cdy * cdy);
                if (cd > 4.2f * S) steer_add(st, cdx, cdy, 0.25f);
            } else if (pd > 20.0f) {
                steer_add(st, pdx, pdy, 0.65f);
            }

            /* 2. Local flocking: align with nearby moving teammates + engage nearby enemies */
            float alx = 0.0f, aly = 0.0f;
            int al_n = 0;
            float best_ed2 = (4.8f * S) * (4.8f * S);
            float enx = 0.0f, eny = 0.0f;
            int has_enemy = 0;
            float r_al2 = (2.8f * S) * (2.8f * S);
            int cw = w->csr_w;
            int ch = w->csr_h;
            float inv_cell = 1.0f / (w->csr_cell > 1.0f ? w->csr_cell : 20.0f);
            int rings = (int)ceilf(4.8f * S * inv_cell);
            if (rings < 1) rings = 1;
            if (rings > 4) rings = 4;
            int cx = (int)(x * inv_cell);
            int cy = (int)(y * inv_cell);
            if (cx < 0) cx = 0; else if (cx >= cw) cx = cw - 1;
            if (cy < 0) cy = 0; else if (cy >= ch) cy = ch - 1;
            int y0 = cy - rings; if (y0 < 0) y0 = 0;
            int y1 = cy + rings; if (y1 >= ch) y1 = ch - 1;
            int x0 = cx - rings; if (x0 < 0) x0 = 0;
            int x1 = cx + rings; if (x1 >= cw) x1 = cw - 1;
            for (int gy_c = y0; gy_c <= y1; ++gy_c) {
                int row = gy_c * cw;
                for (int gx_c = x0; gx_c <= x1; ++gx_c) {
                    int end = w->csr_start[row + gx_c + 1];
                    for (int k = w->csr_start[row + gx_c]; k < end; ++k) {
                        size_t b = (size_t)w->csr_agents[k];
                        if (b == a || s->state[b] != AGENT_ACTIVE) continue;
                        float dx = s->x[b] - x;
                        float dy = s->y[b] - y;
                        float d2 = dx * dx + dy * dy;
                        if (s->faction[b] == s->faction[a]) {
                            if (d2 <= r_al2) {
                                float sp2 = s->vx[b] * s->vx[b] + s->vy[b] * s->vy[b];
                                if (sp2 > (0.25f * S) * (0.25f * S)) {
                                    float sp = sqrtf(sp2);
                                    alx += s->vx[b] / sp;
                                    aly += s->vy[b] / sp;
                                    al_n++;
                                }
                            }
                        } else if (s->faction[b] != 0 && d2 < best_ed2) {
                            best_ed2 = d2;
                            enx = dx;
                            eny = dy;
                            has_enemy = 1;
                        }
                    }
                }
            }
            if (al_n > 0) steer_add(st, alx, aly, 0.55f);
            if (has_enemy) steer_add(st, enx, eny, 0.90f);
        } else {
            float fdx = 0.0f, fdy = 0.0f, fd = 0.0f;
            if (!(w->fast_open_flow && (!w->walls || w->walls->count == 0) && !w->smoke_enabled)) {
                FlowField *f = flow_for_goal(w, gx, gy);
                flow_sample(w, f, x, y, &fdx, &fdy, &fd);
                (void)fd;
            }
            float pdx = gx - x;
            float pdy = gy - y;
            float pd = sqrtf(pdx * pdx + pdy * pdy);
            *goal_dist = pd;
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
    }
    if (s->group_id[a] >= 0 && s->group_id[a] < GROUP_MAX && w->group_n[s->group_id[a]] > 1) {
        int gid = s->group_id[a];
        float gdx = w->group_cx[gid] - x;
        float gdy = w->group_cy[gid] - y;
        float gd = sqrtf(gdx * gdx + gdy * gdy);
        float S = w->px_per_meter > 0.1f ? w->px_per_meter : 1.0f;
        if (gd > 1.1f * S) {
            float cw = 0.45f * fminf(1.5f, (gd / S - 1.1f) * 0.8f);
            steer_add(st, gdx, gdy, cw);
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
    if (!m || m->params.panic <= 0.001f || !w->csr_agents) return;
    Swarm *s = w->swarm;
    float sx = 0.0f;
    float sy = 0.0f;
    int n = 0;
    float x = s->x[a];
    float y = s->y[a];
    int rings = (int)ceilf(45.0f / (w->csr_cell > 1.0f ? w->csr_cell : 20.0f));
    if (rings < 1) rings = 1;
    CsrBox box = csr_bounds(w, x, y, rings);
    for (int cy = box.y0; cy <= box.y1; ++cy) {
        for (int cx = box.x0; cx <= box.x1; ++cx) {
            int c = cy * w->csr_w + cx;
            for (int k = w->csr_start[c]; k < w->csr_start[c + 1]; ++k) {
                size_t b = w->csr_agents[k];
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

static float agent_aggression(const World *w, size_t a) {
    if (a >= w->map_cap) return 1.0f;
    const Mob *m = mob_ptr_c(w, w->agent_mob[a]);
    if (!m) return 1.0f;
    return m->params.aggression;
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

void world_set_evac_physics(World *w, int enabled, int substeps, float px_per_meter) {
    if (!w) return;
    w->evac_physics = enabled ? 1 : 0;
    if (substeps < 1) substeps = 1;
    if (substeps > 20) substeps = 20;
    w->substeps = substeps;
    if (px_per_meter < 0.1f) px_per_meter = 1.0f;
    w->px_per_meter = px_per_meter;
}

int world_evac_physics(const World *w) {
    return w ? w->evac_physics : 0;
}

float world_px_per_meter(const World *w) {
    return w ? w->px_per_meter : 1.0f;
}

void world_set_wall_social(World *w, float A_w, float B_w) {
    if (!w) return;
    w->wall_A = A_w > 0.0f ? A_w : 0.0f;
    w->wall_B = B_w > 0.0f ? B_w : 0.0f;
}

void world_set_crush_limits(World *w, float force_threshold_n, float duration_s) {
    if (!w) return;
    w->crush_threshold_n = force_threshold_n > 0.0f ? force_threshold_n : 0.0f;
    w->crush_duration_s = duration_s > 0.05f ? duration_s : 0.05f;
}

void mob_assign_masses(World *w, MobId id, float mass_min, float mass_max) {
    const Mob *m = mob_ptr_c(w, id);
    if (!m) return;
    if (mass_min < 1.0f) mass_min = 1.0f;
    if (mass_max < mass_min) mass_max = mass_min;
    float r_span = m->params.r_max - m->params.r_min;
    Swarm *s = w->swarm;
    for (size_t a = 0; a < s->count && a < w->map_cap; ++a) {
        if (w->agent_mob[a] != id) continue;
        float t = (r_span > 1e-4f) ? (s->r[a] - m->params.r_min) / r_span : 0.5f;
        if (t < 0.0f) t = 0.0f;
        if (t > 1.0f) t = 1.0f;
        s->mass[a] = mass_min + t * (mass_max - mass_min);
    }
}

uint32_t world_fallen_count(const World *w) {
    if (!w || !w->swarm) return 0;
    uint32_t n = 0;
    for (size_t a = 0; a < w->swarm->count; ++a) {
        if (w->swarm->state[a] == AGENT_FALLEN) n++;
    }
    return n;
}

float world_pressure_peak(const World *w) {
    return w ? w->pressure_peak : 0.0f;
}

static float wrap_angle(float a) {
    while (a > 3.14159265f) a -= 6.28318530f;
    while (a < -3.14159265f) a += 6.28318530f;
    return a;
}

void world_enable_terrain(World *w, int enabled, float cliff_slope_max, float cliff_dz_max) {
    if (!w) return;
    w->terrain_enabled = enabled ? 1 : 0;
    if (cliff_slope_max > 0.1f) w->cliff_slope_max = cliff_slope_max;
    if (cliff_dz_max > 0.1f) w->cliff_dz_max = cliff_dz_max;
    w->cost_epoch++;
}

int world_terrain_enabled(const World *w) {
    return w ? w->terrain_enabled : 0;
}

void world_set_height(World *w, int cx, int cy, float z_meters) {
    if (!w || !w->height || cx < 0 || cy < 0 || cx >= FLOW_W || cy >= FLOW_H) return;
    w->height[(size_t)cy * FLOW_W + (size_t)cx] = z_meters;
    w->cost_epoch++;
    w->landscape_epoch++;
}

void world_sample_terrain(const World *w, float x, float y, float *z_m, float *gx, float *gy) {
    if (!w || !w->terrain_enabled || !w->height) {
        if (z_m) *z_m = 0.0f;
        if (gx) *gx = 0.0f;
        if (gy) *gy = 0.0f;
        return;
    }
    float fx = x / FLOW_CELL - 0.5f;
    float fy = y / FLOW_CELL - 0.5f;
    int x0 = (int)floorf(fx);
    int y0 = (int)floorf(fy);
    float tx = fx - (float)x0;
    float ty = fy - (float)y0;
    if (x0 < 0) { x0 = 0; tx = 0.0f; }
    if (y0 < 0) { y0 = 0; ty = 0.0f; }
    int x1 = x0 + 1 < FLOW_W ? x0 + 1 : FLOW_W - 1;
    int y1 = y0 + 1 < FLOW_H ? y0 + 1 : FLOW_H - 1;
    if (x0 >= FLOW_W) { x0 = x1 = FLOW_W - 1; tx = 0.0f; }
    if (y0 >= FLOW_H) { y0 = y1 = FLOW_H - 1; ty = 0.0f; }

    float h00 = w->height[(size_t)y0 * FLOW_W + (size_t)x0];
    float h10 = w->height[(size_t)y0 * FLOW_W + (size_t)x1];
    float h01 = w->height[(size_t)y1 * FLOW_W + (size_t)x0];
    float h11 = w->height[(size_t)y1 * FLOW_W + (size_t)x1];

    if (z_m) {
        *z_m = (h00 * (1.0f - tx) + h10 * tx) * (1.0f - ty) +
               (h01 * (1.0f - tx) + h11 * tx) * ty;
    }
    if (gx || gy) {
        float cell_m = FLOW_CELL / (w->px_per_meter > 0.1f ? w->px_per_meter : 25.0f);
        float inv_cm = 1.0f / cell_m;
        if (gx) *gx = ((h10 - h00) * (1.0f - ty) + (h11 - h01) * ty) * inv_cm;
        if (gy) *gy = ((h01 - h00) * (1.0f - tx) + (h11 - h10) * tx) * inv_cm;
    }
}

int world_terrain_los_clear(const World *w, float x0, float y0, float eye0_m,
                            float x1, float y1, float eye1_m) {
    if (!w || !w->terrain_enabled || !w->height) return 1;
    float dx = x1 - x0;
    float dy = y1 - y0;
    float dist = sqrtf(dx * dx + dy * dy);
    if (dist < FLOW_CELL) return 1;
    float z0 = 0.0f, z1 = 0.0f;
    world_sample_terrain(w, x0, y0, &z0, NULL, NULL);
    world_sample_terrain(w, x1, y1, &z1, NULL, NULL);
    z0 += eye0_m;
    z1 += eye1_m;
    int steps = (int)(dist / (FLOW_CELL * 0.6f));
    if (steps < 2) steps = 2;
    if (steps > 200) steps = 200;
    for (int i = 1; i < steps; ++i) {
        float t = (float)i / (float)steps;
        float px = x0 + dx * t;
        float py = y0 + dy * t;
        float zg = 0.0f;
        world_sample_terrain(w, px, py, &zg, NULL, NULL);
        float zray = z0 + (z1 - z0) * t;
        if (zg > zray) return 0;
    }
    return 1;
}

uint32_t world_cliff_falls(const World *w) {
    return w ? w->cliff_falls : 0;
}

/* ==================== Grand Landscape Features (Lakes, Trees, Bushes, Castles) ==================== */

void world_set_terrain_type(World *w, int cx, int cy, uint8_t ttype) {
    if (!w || !w->terrain_type || cx < 0 || cy < 0 || cx >= FLOW_W || cy >= FLOW_H) return;
    w->terrain_type[(size_t)cy * FLOW_W + (size_t)cx] = ttype;
    w->cost_epoch++;
    w->landscape_epoch++;
}

uint8_t world_terrain_type_cell(const World *w, int cx, int cy) {
    if (!w || !w->terrain_type || cx < 0 || cy < 0 || cx >= FLOW_W || cy >= FLOW_H) return TERRAIN_OPEN;
    return w->terrain_type[(size_t)cy * FLOW_W + (size_t)cx];
}

uint8_t world_terrain_type_at(const World *w, float x, float y) {
    if (!w || !w->terrain_type) return TERRAIN_OPEN;
    int cx = (int)floorf(x / FLOW_CELL);
    int cy = (int)floorf(y / FLOW_CELL);
    if (cx < 0) cx = 0; else if (cx >= FLOW_W) cx = FLOW_W - 1;
    if (cy < 0) cy = 0; else if (cy >= FLOW_H) cy = FLOW_H - 1;
    return w->terrain_type[(size_t)cy * FLOW_W + (size_t)cx];
}

void world_set_water_depth(World *w, int cx, int cy, float depth_m) {
    if (!w || !w->water_depth || cx < 0 || cy < 0 || cx >= FLOW_W || cy >= FLOW_H) return;
    if (depth_m < 0.0f) depth_m = 0.0f;
    size_t idx = (size_t)cy * FLOW_W + (size_t)cx;
    w->water_depth[idx] = depth_m;
    if (depth_m > 0.04f) {
        w->has_water = 1;
        if (w->terrain_type) {
            w->terrain_type[idx] = (depth_m >= WATER_DEEP_M) ? TERRAIN_WATER_DEEP : TERRAIN_WATER_SHALLOW;
        }
    } else if (w->terrain_type &&
               (w->terrain_type[idx] == TERRAIN_WATER_DEEP || w->terrain_type[idx] == TERRAIN_WATER_SHALLOW)) {
        w->terrain_type[idx] = TERRAIN_OPEN;
    }
    w->wall_epoch++;
    w->cost_epoch++;
    w->landscape_epoch++;
}

float world_water_depth_cell(const World *w, int cx, int cy) {
    if (!w || !w->water_depth || cx < 0 || cy < 0 || cx >= FLOW_W || cy >= FLOW_H) return 0.0f;
    return w->water_depth[(size_t)cy * FLOW_W + (size_t)cx];
}

static void sample_water_grad(const World *w, float x, float y, float *out_depth, float *out_gx, float *out_gy) {
    if (!w || !w->has_water || !w->water_depth) {
        if (out_depth) *out_depth = 0.0f;
        if (out_gx) *out_gx = 0.0f;
        if (out_gy) *out_gy = 0.0f;
        return;
    }
    float fx = x / FLOW_CELL - 0.5f;
    float fy = y / FLOW_CELL - 0.5f;
    int x0 = (int)floorf(fx);
    int y0 = (int)floorf(fy);
    float tx = fx - (float)x0;
    float ty = fy - (float)y0;
    if (x0 < 0) { x0 = 0; tx = 0.0f; }
    if (y0 < 0) { y0 = 0; ty = 0.0f; }
    int x1 = x0 + 1 < FLOW_W ? x0 + 1 : FLOW_W - 1;
    int y1 = y0 + 1 < FLOW_H ? y0 + 1 : FLOW_H - 1;
    if (x0 >= FLOW_W) { x0 = x1 = FLOW_W - 1; tx = 0.0f; }
    if (y0 >= FLOW_H) { y0 = y1 = FLOW_H - 1; ty = 0.0f; }
    float d00 = w->water_depth[(size_t)y0 * FLOW_W + (size_t)x0];
    float d10 = w->water_depth[(size_t)y0 * FLOW_W + (size_t)x1];
    float d01 = w->water_depth[(size_t)y1 * FLOW_W + (size_t)x0];
    float d11 = w->water_depth[(size_t)y1 * FLOW_W + (size_t)x1];
    if (out_depth) {
        *out_depth = (d00 * (1.0f - tx) + d10 * tx) * (1.0f - ty) +
                     (d01 * (1.0f - tx) + d11 * tx) * ty;
    }
    if (out_gx || out_gy) {
        float inv_c = 1.0f / FLOW_CELL;
        if (out_gx) *out_gx = ((d10 - d00) * (1.0f - ty) + (d11 - d01) * ty) * inv_c;
        if (out_gy) *out_gy = ((d01 - d00) * (1.0f - tx) + (d11 - d10) * tx) * inv_c;
    }
}

float world_water_depth_at(const World *w, float x, float y) {
    float d = 0.0f;
    sample_water_grad(w, x, y, &d, NULL, NULL);
    return d;
}

static void rebuild_tree_grid(World *w) {
    for (int i = 0; i < TREE_GRID_N; ++i) w->tree_grid_head[i] = -1;
    float cw = (float)WIN_WIDTH  / (float)TREE_GRID_W;
    float ch = (float)WIN_HEIGHT / (float)TREE_GRID_H;
    for (int i = 0; i < w->tree_count; ++i) {
        int gx = (int)floorf(w->trees[i].x / cw);
        int gy = (int)floorf(w->trees[i].y / ch);
        if (gx < 0) gx = 0; else if (gx >= TREE_GRID_W) gx = TREE_GRID_W - 1;
        if (gy < 0) gy = 0; else if (gy >= TREE_GRID_H) gy = TREE_GRID_H - 1;
        int cell = gy * TREE_GRID_W + gx;
        w->tree_grid_next[i] = w->tree_grid_head[cell];
        w->tree_grid_head[cell] = i;
    }
}

void world_rebuild_landscape(World *w) {
    if (!w || !w->ground || !w->terrain_type) return;
    int any_water = 0;
    for (int i = 0; i < FLOW_N; ++i) {
        float wd = w->water_depth ? w->water_depth[i] : 0.0f;
        if (wd > 0.04f) {
            any_water = 1;
            w->terrain_type[i] = (wd >= WATER_DEEP_M) ? TERRAIN_WATER_DEEP : TERRAIN_WATER_SHALLOW;
        }
        uint8_t tt = w->terrain_type[i];
        float c = 1.0f;
        if (tt == TERRAIN_ROAD || tt == TERRAIN_CASTLE_FLOOR) {
            c = 0.85f;
        } else if (tt == TERRAIN_BUSH) {
            c = 1.65f;
        } else if (tt == TERRAIN_FOREST) {
            c = 2.05f;
        } else if (tt == TERRAIN_WATER_SHALLOW) {
            float wf = fminf(1.0f, wd / WATER_DEEP_M);
            c = 2.25f + 2.85f * wf;
        } else if (tt == TERRAIN_WATER_DEEP) {
            c = 50.0f;
        }
        w->ground[i] = c;
    }
    w->has_water = any_water;
    rebuild_tree_grid(w);
    w->wall_epoch++;
    w->cost_epoch++;
    w->landscape_epoch++;
}

int world_has_landscape_features(const World *w) {
    if (!w) return 0;
    return w->has_water || w->tree_count > 0 || w->bush_count > 0 ||
           w->castle_wall_count > 0 || w->castle_tower_count > 0;
}

uint64_t world_landscape_epoch(const World *w) {
    return w ? w->landscape_epoch : 0;
}

int world_add_tree(World *w, float x, float y, float trunk_r, float canopy_r, uint8_t kind, uint8_t shade) {
    if (!w || w->tree_count >= WORLD_MAX_TREES) return -1;
    if (trunk_r < 2.2f) trunk_r = 2.2f;
    if (canopy_r < trunk_r * 2.4f) canopy_r = trunk_r * 2.4f;
    int idx = w->tree_count++;
    w->trees[idx] = (WorldTree){ x, y, trunk_r, canopy_r, kind, shade };
    /* Paint TERRAIN_FOREST canopy cells (never overwriting water or roads/castle floor) */
    if (w->terrain_type) {
        float cr = canopy_r * 0.92f;
        int cx0 = (int)floorf((x - cr) / FLOW_CELL);
        int cx1 = (int)ceilf((x + cr) / FLOW_CELL);
        int cy0 = (int)floorf((y - cr) / FLOW_CELL);
        int cy1 = (int)ceilf((y + cr) / FLOW_CELL);
        if (cx0 < 0) cx0 = 0;
        if (cy0 < 0) cy0 = 0;
        if (cx1 >= FLOW_W) cx1 = FLOW_W - 1;
        if (cy1 >= FLOW_H) cy1 = FLOW_H - 1;
        for (int cy = cy0; cy <= cy1; ++cy) {
            float py = ((float)cy + 0.5f) * FLOW_CELL;
            for (int cx = cx0; cx <= cx1; ++cx) {
                float px = ((float)cx + 0.5f) * FLOW_CELL;
                float dx = px - x, dy = py - y;
                if (dx * dx + dy * dy <= cr * cr) {
                    size_t ci = (size_t)cy * FLOW_W + (size_t)cx;
                    if (w->terrain_type[ci] == TERRAIN_OPEN || w->terrain_type[ci] == TERRAIN_BUSH) {
                        w->terrain_type[ci] = TERRAIN_FOREST;
                    }
                }
            }
        }
    }
    /* Insert into coarse tree grid immediately */
    float cw = (float)WIN_WIDTH  / (float)TREE_GRID_W;
    float ch = (float)WIN_HEIGHT / (float)TREE_GRID_H;
    int gx = (int)floorf(x / cw);
    int gy = (int)floorf(y / ch);
    if (gx < 0) gx = 0; else if (gx >= TREE_GRID_W) gx = TREE_GRID_W - 1;
    if (gy < 0) gy = 0; else if (gy >= TREE_GRID_H) gy = TREE_GRID_H - 1;
    int cell = gy * TREE_GRID_W + gx;
    w->tree_grid_next[idx] = w->tree_grid_head[cell];
    w->tree_grid_head[cell] = idx;
    w->landscape_epoch++;
    return idx;
}

int world_tree_count(const World *w) { return w ? w->tree_count : 0; }
int world_tree_info(const World *w, int idx, WorldTree *out) {
    if (!w || !out || idx < 0 || idx >= w->tree_count) return 0;
    *out = w->trees[idx];
    return 1;
}

int world_add_bush(World *w, float x, float y, float radius, float density, uint8_t shade) {
    if (!w || w->bush_count >= WORLD_MAX_BUSHES) return -1;
    if (radius < 4.5f) radius = 4.5f;
    if (density < 0.4f) density = 0.4f;
    if (density > 1.0f) density = 1.0f;
    int idx = w->bush_count++;
    w->bushes[idx] = (WorldBush){ x, y, radius, density, shade };
    if (w->terrain_type) {
        int cx0 = (int)floorf((x - radius) / FLOW_CELL);
        int cx1 = (int)ceilf((x + radius) / FLOW_CELL);
        int cy0 = (int)floorf((y - radius) / FLOW_CELL);
        int cy1 = (int)ceilf((y + radius) / FLOW_CELL);
        if (cx0 < 0) cx0 = 0;
        if (cy0 < 0) cy0 = 0;
        if (cx1 >= FLOW_W) cx1 = FLOW_W - 1;
        if (cy1 >= FLOW_H) cy1 = FLOW_H - 1;
        for (int cy = cy0; cy <= cy1; ++cy) {
            float py = ((float)cy + 0.5f) * FLOW_CELL;
            for (int cx = cx0; cx <= cx1; ++cx) {
                float px = ((float)cx + 0.5f) * FLOW_CELL;
                float dx = px - x, dy = py - y;
                if (dx * dx + dy * dy <= radius * radius) {
                    size_t ci = (size_t)cy * FLOW_W + (size_t)cx;
                    if (w->terrain_type[ci] == TERRAIN_OPEN) {
                        w->terrain_type[ci] = TERRAIN_BUSH;
                    }
                }
            }
        }
    }
    w->landscape_epoch++;
    return idx;
}

int world_bush_count(const World *w) { return w ? w->bush_count : 0; }
int world_bush_info(const World *w, int idx, WorldBush *out) {
    if (!w || !out || idx < 0 || idx >= w->bush_count) return 0;
    *out = w->bushes[idx];
    return 1;
}

int world_add_castle_wall(World *w, float x0, float y0, float x1, float y1, uint8_t is_keep) {
    if (!w || w->castle_wall_count >= WORLD_MAX_CASTLE_WALLS) return -1;
    if (x0 > x1) { float t = x0; x0 = x1; x1 = t; }
    if (y0 > y1) { float t = y0; y0 = y1; y1 = t; }
    world_add_wall(w, x0, y0, x1, y0);
    world_add_wall(w, x1, y0, x1, y1);
    world_add_wall(w, x1, y1, x0, y1);
    world_add_wall(w, x0, y1, x0, y0);
    int idx = w->castle_wall_count++;
    w->castle_walls[idx] = (WorldCastleWall){ x0, y0, x1, y1, is_keep };
    w->landscape_epoch++;
    return idx;
}

int world_castle_wall_count(const World *w) { return w ? w->castle_wall_count : 0; }
int world_castle_wall_info(const World *w, int idx, WorldCastleWall *out) {
    if (!w || !out || idx < 0 || idx >= w->castle_wall_count) return 0;
    *out = w->castle_walls[idx];
    return 1;
}

int world_add_castle_tower(World *w, float x, float y, float radius, float height_m,
                           uint8_t shape, uint8_t faction) {
    if (!w || w->castle_tower_count >= WORLD_MAX_CASTLE_TOWERS) return -1;
    if (radius < 10.0f) radius = 10.0f;
    int idx = w->castle_tower_count++;
    w->castle_towers[idx] = (WorldCastleTower){ x, y, radius, height_m, shape, faction };
    w->wall_epoch++;
    w->landscape_epoch++;
    return idx;
}

int world_castle_tower_count(const World *w) { return w ? w->castle_tower_count : 0; }
int world_castle_tower_info(const World *w, int idx, WorldCastleTower *out) {
    if (!w || !out || idx < 0 || idx >= w->castle_tower_count) return 0;
    *out = w->castle_towers[idx];
    return 1;
}

static int point_in_castle_tower(const World *w, float x, float y, float pad_px) {
    if (!w || w->castle_tower_count <= 0) return 0;
    for (int i = 0; i < w->castle_tower_count; ++i) {
        const WorldCastleTower *tw = &w->castle_towers[i];
        float dx = x - tw->x;
        float dy = y - tw->y;
        float r = tw->radius + pad_px;
        if (tw->shape == 1) {
            if (fabsf(dx) <= r && fabsf(dy) <= r) return 1;
        } else {
            if (dx * dx + dy * dy <= r * r) return 1;
        }
    }
    return 0;
}

static int castle_towers_los_clear(const World *w, float x0, float y0, float x1, float y1) {
    if (!w || w->castle_tower_count <= 0) return 1;
    float vx = x1 - x0;
    float vy = y1 - y0;
    float l2 = vx * vx + vy * vy;
    if (l2 < 1e-4f) return 1;
    for (int i = 0; i < w->castle_tower_count; ++i) {
        const WorldCastleTower *tw = &w->castle_towers[i];
        float t = ((tw->x - x0) * vx + (tw->y - y0) * vy) / l2;
        if (t < 0.0f) t = 0.0f; else if (t > 1.0f) t = 1.0f;
        float px = x0 + t * vx - tw->x;
        float py = y0 + t * vy - tw->y;
        float r = tw->radius * 0.92f;
        if (px * px + py * py < r * r) return 0;
    }
    return 1;
}

static int count_forest_cells_on_ray(const World *w, float x0, float y0, float x1, float y1) {
    if (!w || !w->terrain_type || w->tree_count <= 0) return 0;
    float dx = x1 - x0;
    float dy = y1 - y0;
    float dist = sqrtf(dx * dx + dy * dy);
    if (dist < FLOW_CELL * 2.0f) return 0;
    int steps = (int)(dist / FLOW_CELL);
    if (steps > 80) steps = 80;
    int fcells = 0;
    /* Skip first ~1.5 cells near archer so archers standing on forest edge can shoot out cleanly */
    for (int i = 2; i < steps; ++i) {
        float t = (float)i / (float)steps;
        int cx = (int)floorf((x0 + dx * t) / FLOW_CELL);
        int cy = (int)floorf((y0 + dy * t) / FLOW_CELL);
        if (cx < 0 || cy < 0 || cx >= FLOW_W || cy >= FLOW_H) continue;
        if (w->terrain_type[(size_t)cy * FLOW_W + (size_t)cx] == TERRAIN_FOREST) fcells++;
    }
    return fcells;
}

int world_point_impassable(const World *w, float x, float y, float clearance_px) {
    if (!w) return 0;
    if (world_point_near_wall(w, x, y, clearance_px)) return 1;
    if (point_in_castle_tower(w, x, y, clearance_px)) return 1;
    if (w->has_water) {
        if (world_water_depth_at(w, x, y) >= WATER_DEEP_M * 0.88f) return 1;
        if (clearance_px > 4.0f) {
            static const float ox[4] = {1.0f, -1.0f, 0.0f, 0.0f};
            static const float oy[4] = {0.0f, 0.0f, 1.0f, -1.0f};
            for (int k = 0; k < 4; ++k) {
                if (world_water_depth_at(w, x + ox[k] * clearance_px, y + oy[k] * clearance_px) >= WATER_DEEP_M * 0.92f) {
                    return 1;
                }
            }
        }
    }
    return 0;
}

int world_is_connected(World *w, float x0, float y0, float x1, float y1) {
    if (!w) return 0;
    FlowField *f = flow_for_goal(w, x1, y1);
    if (!f || !f->dist) return 0;
    float dx = 0.0f, dy = 0.0f, dist = 1.0e30f;
    flow_sample(w, f, x0, y0, &dx, &dy, &dist);
    return dist < 1.0e18f ? 1 : 0;
}

static void integrate_agent_evac(World *w, size_t a, float dt) {
    Swarm *s = w->swarm;
    float x0 = s->x[a];
    float y0 = s->y[a];
    float S = w->px_per_meter > 0.1f ? w->px_per_meter : 1.0f;

    /* Safety runaway clamp only; never clip physical arching forces */
    float amax = 2500.0f * S;
    float am = sqrtf(s->ax[a] * s->ax[a] + s->ay[a] * s->ay[a]);
    if (am > amax) {
        float sc = amax / am;
        s->ax[a] *= sc;
        s->ay[a] *= sc;
    }

    s->ay[a] += w->gravity;
    s->vx[a] += s->ax[a] * dt;
    s->vy[a] += s->ay[a] * dt;

    float vmax = 10.0f * S;
    float sm = sqrtf(s->vx[a] * s->vx[a] + s->vy[a] * s->vy[a]);
    if (sm > vmax) {
        float sc = vmax / sm;
        s->vx[a] *= sc;
        s->vy[a] *= sc;
    }

    s->x[a] += s->vx[a] * dt;
    s->y[a] += s->vy[a] * dt;
    wall_block_tunnel(s, a, w->walls, x0, y0);

    /* Deep lake shoreline hard stop: prevent agents from ever stepping or being knocked into deep water */
    if (w->has_water && w->water_depth) {
        float d1 = 0.0f, wgx = 0.0f, wgy = 0.0f;
        sample_water_grad(w, s->x[a], s->y[a], &d1, &wgx, &wgy);
        if (d1 >= WATER_DEEP_M) {
            float d0 = world_water_depth_at(w, x0, y0);
            float gmag = sqrtf(wgx * wgx + wgy * wgy);
            if (d0 < WATER_DEEP_M) {
                s->x[a] = x0;
                s->y[a] = y0;
            } else if (gmag > 1e-4f) {
                /* Gently push back toward shallower shore if spawned near edge */
                s->x[a] -= (wgx / gmag) * 1.5f;
                s->y[a] -= (wgy / gmag) * 1.5f;
            }
            if (gmag > 1e-4f) {
                float nx = wgx / gmag;
                float ny = wgy / gmag;
                float vn = s->vx[a] * nx + s->vy[a] * ny;
                if (vn > 0.0f) {
                    s->vx[a] -= vn * nx;
                    s->vy[a] -= vn * ny;
                }
            }
        }
    }

    /* Solid castle tower exterior pushout (prevents tunneling into circular/square keeps) */
    if (w->castle_tower_count > 0) {
        float ar = s->r[a];
        for (int ti = 0; ti < w->castle_tower_count; ++ti) {
            const WorldCastleTower *tw = &w->castle_towers[ti];
            float dx = s->x[a] - tw->x;
            float dy = s->y[a] - tw->y;
            if (tw->shape == 1) {
                float hr = tw->radius + ar;
                if (fabsf(dx) < hr && fabsf(dy) < hr) {
                    float px = hr - fabsf(dx);
                    float py = hr - fabsf(dy);
                    if (px < py) {
                        float sg = dx >= 0.0f ? 1.0f : -1.0f;
                        s->x[a] = tw->x + sg * hr;
                        if (s->vx[a] * sg < 0.0f) s->vx[a] = 0.0f;
                    } else {
                        float sg = dy >= 0.0f ? 1.0f : -1.0f;
                        s->y[a] = tw->y + sg * hr;
                        if (s->vy[a] * sg < 0.0f) s->vy[a] = 0.0f;
                    }
                }
            } else {
                float min_d = tw->radius + ar;
                float d2 = dx * dx + dy * dy;
                if (d2 < min_d * min_d) {
                    float d = sqrtf(d2);
                    float nx = (d > 1e-4f) ? (dx / d) : 1.0f;
                    float ny = (d > 1e-4f) ? (dy / d) : 0.0f;
                    s->x[a] = tw->x + nx * min_d;
                    s->y[a] = tw->y + ny * min_d;
                    float vn = s->vx[a] * nx + s->vy[a] * ny;
                    if (vn < 0.0f) {
                        s->vx[a] -= vn * nx;
                        s->vy[a] -= vn * ny;
                    }
                }
            }
        }
    }

    /* 2.5D terrain: asymmetric cliff edges + ballistic falling */
    if (w->terrain_enabled && w->height) {
        float z0 = 0.0f, z1 = 0.0f, gx1 = 0.0f, gy1 = 0.0f;
        world_sample_terrain(w, x0, y0, &z0, NULL, NULL);
        world_sample_terrain(w, s->x[a], s->y[a], &z1, &gx1, &gy1);
        float gmag1 = sqrtf(gx1 * gx1 + gy1 * gy1);
        float dz = z1 - z0;

        if (s->state[a] == AGENT_FALLING) {
            /* Airborne ballistic drop */
            s->vz[a] -= 9.81f * dt;
            s->z[a] += s->vz[a] * dt;
            if (s->z[a] <= z1) {
                s->z[a] = z1;
                if (fabsf(s->vz[a]) > 4.2f) {
                    s->state[a] = AGENT_FALLEN;
                    s->vx[a] *= 0.25f;
                    s->vy[a] *= 0.25f;
                } else {
                    s->state[a] = AGENT_ACTIVE;
                }
                s->vz[a] = 0.0f;
            }
        } else {
            int uphill_cliff = (dz > 0.10f && (dz > w->cliff_dz_max * 0.45f || gmag1 > w->cliff_slope_max * 1.15f));
            int drop_cliff   = (dz < -0.10f && (-dz > w->cliff_dz_max * 0.45f || gmag1 > w->cliff_slope_max * 1.15f));
            if (uphill_cliff) {
                /* Cannot step up a vertical cliff wall */
                s->x[a] = x0;
                s->y[a] = y0;
                float ginv = gmag1 > 1e-4f ? 1.0f / gmag1 : 0.0f;
                float nx = gx1 * ginv;
                float ny = gy1 * ginv;
                float vn = s->vx[a] * nx + s->vy[a] * ny;
                if (vn > 0.0f) {
                    s->vx[a] -= vn * nx;
                    s->vy[a] -= vn * ny;
                }
                s->z[a] = z0;
            } else if (drop_cliff) {
                float press = (w->pressure && a < w->map_cap) ? w->pressure[a] : 0.0f;
                if (press < 320.0f && s->state[a] != AGENT_FALLEN) {
                    /* Calm self-preservation stops agent safely at cliff lip */
                    s->x[a] = x0;
                    s->y[a] = y0;
                    float ginv = gmag1 > 1e-4f ? 1.0f / gmag1 : 0.0f;
                    float nx = -gx1 * ginv;
                    float ny = -gy1 * ginv;
                    float vn = s->vx[a] * nx + s->vy[a] * ny;
                    if (vn > 0.0f) {
                        s->vx[a] -= vn * nx;
                        s->vy[a] -= vn * ny;
                    }
                    s->z[a] = z0;
                } else {
                    /* Heavy crush/pushback forces agent over the cliff edge! */
                    s->state[a] = AGENT_FALLING;
                    s->z[a] = z0;
                    s->vz[a] = 0.0f;
#ifdef _OPENMP
                    #pragma omp atomic
#endif
                    w->cliff_falls++;
                }
            } else {
                s->z[a] = z1;
                s->vz[a] = 0.0f;
            }
        }
    }

    /* Torso orientation dynamics: formation soldiers hold form_theta; routing face retreat cleanly */
    if (s->state[a] == AGENT_ACTIVE || s->state[a] == AGENT_ROUTING) {
        Mob *m = (a < w->map_cap) ? mob_ptr(w, w->agent_mob[a]) : NULL;
        if (s->state[a] == AGENT_ROUTING) {
            float hx = w->desx[a];
            float hy = w->desy[a];
            if (hx * hx + hy * hy < 1e-4f && m && m->has_retreat) {
                hx = (m->retreat_x < 0.5f * (float)WIN_WIDTH) ? -1.0f : 1.0f;
                hy = 0.0f;
            }
            if (hx * hx + hy * hy > 1e-4f) {
                float target = atan2f(hy, hx);
                float err = wrap_angle(target - s->theta[a]);
                s->torque[a] = 24.0f * err - 12.0f * s->omega[a];
            } else {
                s->torque[a] = -12.0f * s->omega[a];
            }
        } else if (m && m->mode == MODE_FORMATION) {
            float target = m->form_theta;
            if (m->form_shape == FORM_RING || m->form_shape == FORM_SQUARE) {
                float rdx = s->x[a] - m->form_x;
                float rdy = s->y[a] - m->form_y;
                if (rdx * rdx + rdy * rdy > 1e-2f) target = atan2f(rdy, rdx);
            }
            float err = wrap_angle(target - s->theta[a]);
            s->torque[a] += 28.0f * err - 8.0f * s->omega[a];
        } else if (w->combat_enabled) {
            int is_arr = (w->arrived && a < w->map_cap && w->arrived[a]);
            float des2 = w->desx[a] * w->desx[a] + w->desy[a] * w->desy[a];
            if (is_arr || des2 < (0.25f * S) * (0.25f * S)) {
                /* Arrived / low-speed heading lock: zero rotation jitter */
                s->torque[a] = -14.0f * s->omega[a];
            } else {
                float target = atan2f(w->desy[a], w->desx[a]);
                float err = wrap_angle(target - s->theta[a]);
                s->torque[a] = 20.0f * err - 10.0f * s->omega[a];
            }
        } else {
            float hx = s->vx[a];
            float hy = s->vy[a];
            if (hx * hx + hy * hy < (0.15f * S) * (0.15f * S)) {
                hx = w->desx[a];
                hy = w->desy[a];
            }
            if (hx * hx + hy * hy > 1e-4f) {
                float target = atan2f(hy, hx);
                float err = wrap_angle(target - s->theta[a]);
                s->torque[a] += 18.0f * err - 6.0f * s->omega[a];
            } else {
                s->torque[a] -= 6.0f * s->omega[a];
            }
        }
    } else {
        s->torque[a] -= 10.0f * s->omega[a];
    }
    s->omega[a] += s->torque[a] * dt;
    if (s->omega[a] > 12.0f) s->omega[a] = 12.0f;
    if (s->omega[a] < -12.0f) s->omega[a] = -12.0f;
    s->theta[a] = wrap_angle(s->theta[a] + s->omega[a] * dt);
    s->torque[a] = 0.0f;

    for (size_t k = 0; k < w->walls->count; ++k) {
        if (segments_cross(x0, y0, s->x[a], s->y[a],
                           w->walls->x1[k], w->walls->y1[k], w->walls->x2[k], w->walls->y2[k])) {
#ifdef _OPENMP
            #pragma omp atomic
#endif
            w->crossings++;
        }
    }

    s->ax[a] = 0.0f;
    s->ay[a] = 0.0f;
    if (s->x[a] < 0.0f || s->x[a] > (float)WIN_WIDTH || s->y[a] < 0.0f || s->y[a] > (float)WIN_HEIGHT) {
#ifdef _OPENMP
        #pragma omp atomic
#endif
        w->escapes++;
    }
    if (s->x[a] - s->r[a] < 0.0f) { s->x[a] = s->r[a]; if (s->vx[a] < 0.0f) s->vx[a] = 0.0f; }
    if (s->x[a] + s->r[a] > (float)WIN_WIDTH) { s->x[a] = (float)WIN_WIDTH - s->r[a]; if (s->vx[a] > 0.0f) s->vx[a] = 0.0f; }
    if (s->y[a] - s->r[a] < 0.0f) { s->y[a] = s->r[a]; if (s->vy[a] < 0.0f) s->vy[a] = 0.0f; }
    if (s->y[a] + s->r[a] > (float)WIN_HEIGHT) { s->y[a] = (float)WIN_HEIGHT - s->r[a]; if (s->vy[a] > 0.0f) s->vy[a] = 0.0f; }
}

void world_set_ttc(World *w, int enabled, float k_ttc, float tau0, float horizon_s) {
    if (!w) return;
    w->ttc_enabled = enabled ? 1 : 0;
    if (k_ttc > 0.0f) w->ttc_k = k_ttc;
    if (tau0 > 0.05f) w->ttc_tau0 = tau0;
    if (horizon_s > 0.1f) w->ttc_horizon = horizon_s;
}

void world_set_fov(World *w, float half_angle_deg, int wall_occlusion) {
    if (!w) return;
    if (half_angle_deg >= 180.0f) {
        w->fov_cos = -1.0f;
    } else {
        if (half_angle_deg < 10.0f) half_angle_deg = 10.0f;
        w->fov_cos = cosf(half_angle_deg * (3.14159265f / 180.0f));
    }
    w->fov_occlusion = wall_occlusion ? 1 : 0;
}

void world_set_social_proof(World *w, int enabled, float radius_m, float threshold_frac, float accel_mult) {
    if (!w) return;
    w->social_proof = enabled ? 1 : 0;
    if (radius_m > 0.2f) w->sp_radius_m = radius_m;
    if (threshold_frac >= 0.0f && threshold_frac <= 1.0f) w->sp_thresh = threshold_frac;
    if (accel_mult >= 1.0f) w->sp_accel = accel_mult;
}

void mob_assign_heterogeneous(World *w, MobId id, float v0_min_px, float v0_max_px,
                              float pre_evac_min_s, float pre_evac_max_s, uint32_t seed) {
    const Mob *m = mob_ptr_c(w, id);
    if (!m) return;
    uint32_t rng = seed ? seed : 0x517CC1B7u;
    float S = w->px_per_meter > 0.1f ? w->px_per_meter : 1.0f;
    Swarm *s = w->swarm;
    for (size_t a = 0; a < s->count && a < w->map_cap; ++a) {
        if (w->agent_mob[a] != id) continue;
        float u_mob = rng_unit(&rng);
        float u_spd = rng_unit(&rng);
        float base_v = v0_min_px + u_spd * (v0_max_px - v0_min_px);
        if (u_mob < 0.72f) {
            s->mobility[a] = MOBILITY_ADULT;
            s->v0[a] = base_v;
            s->mass[a] = 65.0f + rng_unit(&rng) * 25.0f;
        } else if (u_mob < 0.86f) {
            s->mobility[a] = MOBILITY_CHILD;
            s->r[a] = fmaxf(0.16f * S, s->r[a] * 0.78f);
            s->v0[a] = base_v * 0.85f;
            s->mass[a] = 28.0f + rng_unit(&rng) * 16.0f;
        } else {
            s->mobility[a] = MOBILITY_ELDERLY;
            s->v0[a] = base_v * 0.62f;
            s->mass[a] = 58.0f + rng_unit(&rng) * 18.0f;
        }
        if (pre_evac_max_s > 0.0f) {
            float delay = pre_evac_min_s + rng_unit(&rng) * (pre_evac_max_s - pre_evac_min_s);
            if (delay > 0.01f) {
                s->pre_evac[a] = delay;
                s->state[a] = AGENT_PRE_EVAC;
            }
        }
    }
}

uint32_t world_pre_evac_count(const World *w) {
    if (!w || !w->swarm) return 0;
    uint32_t n = 0;
    for (size_t a = 0; a < w->swarm->count; ++a) {
        if (w->swarm->state[a] == AGENT_PRE_EVAC) n++;
    }
    return n;
}



static void tick_pre_evac(World *w) {
    Swarm *s = w->swarm;
    float S = w->px_per_meter > 0.1f ? w->px_per_meter : 1.0f;
    float sp_r = w->sp_radius_m * S;
    float sp_r2 = sp_r * sp_r;
    int cw = w->csr_w;
    int ch = w->csr_h;
    float inv_cell = 1.0f / (w->csr_cell > 1.0f ? w->csr_cell : 20.0f);
    int rings = (int)ceilf(sp_r * inv_cell);
    if (rings < 1) rings = 1;
    if (rings > 6) rings = 6;
    float active_spd2 = (0.25f * S) * (0.25f * S);
    int has_walls = (w->walls && w->walls->count > 0);

    for (size_t a = 0; a < s->count; ++a) {
        if (s->state[a] != AGENT_PRE_EVAC) continue;
        float rate = 1.0f;
        if (w->social_proof) {
            int vis_total = 0;
            int vis_evac = 0;
            float axp = s->x[a];
            float ayp = s->y[a];
            int cx = (int)(axp * inv_cell);
            int cy = (int)(ayp * inv_cell);
            if (cx < 0) cx = 0; else if (cx >= cw) cx = cw - 1;
            if (cy < 0) cy = 0; else if (cy >= ch) cy = ch - 1;
            int y0 = cy - rings; if (y0 < 0) y0 = 0;
            int y1 = cy + rings; if (y1 >= ch) y1 = ch - 1;
            int x0 = cx - rings; if (x0 < 0) x0 = 0;
            int x1 = cx + rings; if (x1 >= cw) x1 = cw - 1;
            for (int gy = y0; gy <= y1; ++gy) {
                int row = gy * cw;
                for (int gx = x0; gx <= x1; ++gx) {
                    int end = w->csr_start[row + gx + 1];
                    for (int k = w->csr_start[row + gx]; k < end; ++k) {
                        size_t b = (size_t)w->csr_agents[k];
                        if (b == a) continue;
                        float dx = w->csr_x[k] - axp;
                        float dy = w->csr_y[k] - ayp;
                        if (dx * dx + dy * dy > sp_r2) continue;
                        if (w->fov_occlusion && has_walls &&
                            !walls_los_clear(w->walls, axp, ayp, w->csr_x[k], w->csr_y[k])) {
                            continue;
                        }
                        vis_total++;
                        if (s->state[b] == AGENT_ACTIVE) {
                            float v2 = w->csr_vx[k] * w->csr_vx[k] + w->csr_vy[k] * w->csr_vy[k];
                            if (v2 >= active_spd2) vis_evac++;
                        }
                    }
                }
            }
            if (vis_total > 0 && (float)vis_evac >= w->sp_thresh * (float)vis_total) {
                rate = w->sp_accel;
            }
        }
        s->pre_evac[a] -= PHYSICS_DT * rate;
        if (s->pre_evac[a] <= 0.0f) {
            s->pre_evac[a] = 0.0f;
            s->state[a] = AGENT_ACTIVE;
        }
    }
}

static void rebuild_csr(World *w) {
    Swarm *s = w->swarm;
    float S = w->px_per_meter > 0.1f ? w->px_per_meter : 25.0f;
    float cell = fmaxf(10.0f, 0.85f * S);
    int cw = (int)ceilf((float)WIN_WIDTH / cell);
    int ch = (int)ceilf((float)WIN_HEIGHT / cell);
    if (cw < 1) cw = 1;
    if (ch < 1) ch = 1;
    if (cw > CSR_MAX_W) { cw = CSR_MAX_W; cell = (float)WIN_WIDTH / (float)cw; }
    if (ch > CSR_MAX_H) { ch = CSR_MAX_H; }
    w->csr_cell = cell;
    w->csr_w = cw;
    w->csr_h = ch;
    int cn = cw * ch;
    memset(w->csr_count, 0, sizeof(int) * (size_t)cn);

    float inv_cell = 1.0f / cell;
    size_t n = s->count < w->map_cap ? s->count : w->map_cap;
    for (size_t a = 0; a < n; ++a) {
        if (s->state[a] == AGENT_DEAD || s->state[a] == AGENT_CAPTURED) continue;
        int cx = (int)(s->x[a] * inv_cell);
        int cy = (int)(s->y[a] * inv_cell);
        if (cx < 0) cx = 0; else if (cx >= cw) cx = cw - 1;
        if (cy < 0) cy = 0; else if (cy >= ch) cy = ch - 1;
        w->csr_count[cy * cw + cx]++;
    }
    int sum = 0;
    for (int i = 0; i < cn; ++i) {
        w->csr_start[i] = sum;
        w->csr_write[i] = sum;
        sum += w->csr_count[i];
    }
    w->csr_start[cn] = sum;
    for (size_t a = 0; a < n; ++a) {
        if (s->state[a] == AGENT_DEAD || s->state[a] == AGENT_CAPTURED) continue;
        int cx = (int)(s->x[a] * inv_cell);
        int cy = (int)(s->y[a] * inv_cell);
        if (cx < 0) cx = 0; else if (cx >= cw) cx = cw - 1;
        if (cy < 0) cy = 0; else if (cy >= ch) cy = ch - 1;
        int idx = cy * cw + cx;
        int slot = w->csr_write[idx]++;
        w->csr_agents[slot] = (uint32_t)a;
        w->csr_x[slot] = s->x[a];
        w->csr_y[slot] = s->y[a];
        w->csr_vx[slot] = s->vx[a];
        w->csr_vy[slot] = s->vy[a];
        w->csr_r[slot] = s->r[a];
        w->csr_mass[slot] = s->mass[a] > 1e-3f ? s->mass[a] : 1.0f;
        w->csr_agg[slot] = agent_aggression(w, a);
        w->csr_faction[slot] = s->faction[a];
    }
}

/* Lock-free gather-only Helbing contact force on agent a due to packed CSR neighbor k.
   Reads neighbor kinematics sequentially from csr_* for L1 cache locality. */
static float repel_helbing_packed(float ax, float ay, float avx, float avy, float ar, float m1,
                                  float bx, float by, float bvx, float bvy, float br, float m2,
                                  float k, float c, float mu, float kappa, float dt,
                                  float *ax_out, float *ay_out, float *tq_out) {
    float dx = bx - ax;
    float dy = by - ay;
    float r0 = ar + br;
    float d2 = dx * dx + dy * dy;
    if (d2 >= r0 * r0 || d2 < 1e-8f) return 0.0f;

    float d = sqrtf(d2);
    float delta = r0 - d;
    float nx = dx / d;
    float ny = dy / d;

    float dvx = avx - bvx;
    float dvy = avy - bvy;
    float v_n = dvx * nx + dvy * ny;

    float inv_m1 = 1.0f / m1;
    float m_eff = 1.0f / (inv_m1 + 1.0f / m2);

    /* Overdamped inelastic contact scaled to pair effective mass:
       eliminates marble-like bouncing for both 90 kg infantry and 520 kg cavalry */
    float c_crit = 2.2f * sqrtf(fmaxf(0.0f, k * m_eff));
    float c_eff = (c > c_crit) ? c : c_crit;

    float f_normal = k * delta + c_eff * v_n;
    if (f_normal < 0.0f) f_normal = 0.0f;

    float v_tx = dvx - v_n * nx;
    float v_ty = dvy - v_n * ny;
    float v_t_mag = sqrtf(v_tx * v_tx + v_ty * v_ty);

    float f_tx = 0.0f;
    float f_ty = 0.0f;
    if (v_t_mag > 1e-5f) {
        float f_t_mag = mu * f_normal + kappa * delta * v_t_mag;
        if (dt > 1e-6f) {
            float max_stop = 0.9f * m_eff * v_t_mag / dt;
            if (f_t_mag > max_stop) f_t_mag = max_stop;
        }
        f_tx = f_t_mag * (v_tx / v_t_mag);
        f_ty = f_t_mag * (v_ty / v_t_mag);

        float tx = -ny;
        float ty = nx;
        float ft_signed = f_tx * tx + f_ty * ty;
        float I1 = 0.5f * m1 * ar * ar;
        if (I1 > 1e-5f) *tq_out -= (ft_signed * ar) / I1;
    }

    float fx = f_normal * nx + f_tx;
    float fy = f_normal * ny + f_ty;
    *ax_out -= fx * inv_m1;
    *ay_out -= fy * inv_m1;
    return f_normal;
}

static void compute_ttc_forces(World *w) {
    Swarm *s = w->swarm;
    if (!w->ttc_ax || !w->ttc_ay) return;
    if (!w->ttc_enabled) {
        size_t n = s->count < w->map_cap ? s->count : w->map_cap;
        for (size_t a = 0; a < n; ++a) {
            w->ttc_ax[a] = 0.0f;
            w->ttc_ay[a] = 0.0f;
        }
        return;
    }
    /* In combat mode, decimate TTC to 20 Hz (predictive avoidance over a 2.5 s horizon) */
    if (w->combat_enabled && (w->step_count % 5) != 1) return;

    float S = w->px_per_meter > 0.1f ? w->px_per_meter : 1.0f;
    float max_dist = (w->combat_enabled ? 3.2f : 4.5f) * S;
    float max_dist2 = max_dist * max_dist;
    float inv_cell = 1.0f / (w->csr_cell > 1.0f ? w->csr_cell : 20.0f);
    int rings = (int)ceilf(max_dist * inv_cell);
    if (rings < 1) rings = 1;
    if (rings > 4) rings = 4;

    float k_ttc = w->ttc_k;
    float tau0 = w->ttc_tau0;
    float horizon = w->ttc_horizon;
    float pair_cap = 12.0f * S;
    float total_cap = 18.0f * S;
    int has_walls = (w->walls && w->walls->count > 0);
    int cw = w->csr_w;
    int ch = w->csr_h;
    size_t n = s->count < w->map_cap ? s->count : w->map_cap;

#ifdef _OPENMP
    #pragma omp parallel for schedule(static) if(n >= 128)
#endif
    for (size_t a = 0; a < n; ++a) {
        w->ttc_ax[a] = 0.0f;
        w->ttc_ay[a] = 0.0f;
        if (s->state[a] != AGENT_ACTIVE && s->state[a] != AGENT_ROUTING) continue;
        if (w->combat_enabled) {
            if (w->arrived && w->arrived[a]) continue;
            Mob *ma = mob_ptr(w, w->agent_mob[a]);
            if (ma && ma->mode == MODE_FORMATION && s->state[a] == AGENT_ACTIVE) continue;
        }
        float ax_pos = s->x[a];
        float ay_pos = s->y[a];
        float ct = cosf(s->theta[a]);
        float st = sinf(s->theta[a]);
        float fax = 0.0f;
        float fay = 0.0f;
        int cx = (int)(ax_pos * inv_cell);
        int cy = (int)(ay_pos * inv_cell);
        if (cx < 0) cx = 0; else if (cx >= cw) cx = cw - 1;
        if (cy < 0) cy = 0; else if (cy >= ch) cy = ch - 1;
        int y0 = cy - rings; if (y0 < 0) y0 = 0;
        int y1 = cy + rings; if (y1 >= ch) y1 = ch - 1;
        int x0 = cx - rings; if (x0 < 0) x0 = 0;
        int x1 = cx + rings; if (x1 >= cw) x1 = cw - 1;

        for (int gy = y0; gy <= y1; ++gy) {
            int row = gy * cw;
            for (int gx = x0; gx <= x1; ++gx) {
                int end = w->csr_start[row + gx + 1];
                for (int k = w->csr_start[row + gx]; k < end; ++k) {
                    size_t b = (size_t)w->csr_agents[k];
                    if (b == a) continue;
                    if (w->combat_enabled && s->state[a] == AGENT_ACTIVE &&
                        s->faction[a] != 0 && s->faction[b] != 0 && s->faction[a] != s->faction[b]) {
                        continue;
                    }
                    float rx = ax_pos - s->x[b];
                    float ry = ay_pos - s->y[b];
                    float d2 = rx * rx + ry * ry;
                    if (d2 > max_dist2 || d2 < 1e-6f) continue;

                    float R = s->r[a] + s->r[b] + 0.05f * S;
                    float qc = d2 - R * R;
                    if (qc <= 0.0f) continue; /* already in physical contact */

                    /* Cheap trajectory cull BEFORE FOV/LOS checks (eliminates ~90% of pairs) */
                    float vx = s->vx[a] - s->vx[b];
                    float vy = s->vy[a] - s->vy[b];
                    float qb = rx * vx + ry * vy;
                    if (qb >= 0.0f) continue; /* moving apart */
                    float qa = vx * vx + vy * vy;
                    if (qa < 1e-4f) continue;

                    float disc = qb * qb - qa * qc;
                    if (disc <= 0.0f) continue; /* no collision on current trajectories */
                    float sqrt_d = sqrtf(disc);
                    float tau = (-qb - sqrt_d) / qa;
                    if (tau <= 0.0f || tau > horizon) continue;

                    /* Fast inline FOV check (skip 2.5D terrain raymarch at < 4.5 m TTC range) */
                    if (w->fov_cos > -0.99f) {
                        float inv_d = 1.0f / sqrtf(d2);
                        float dot = ((-rx) * ct + (-ry) * st) * inv_d;
                        if (dot < w->fov_cos) continue;
                    }
                    if (w->fov_occlusion && has_walls &&
                        !walls_los_clear(w->walls, ax_pos, ay_pos, s->x[b], s->y[b])) {
                        continue;
                    }

                    float tau_c = tau < 0.14f ? 0.14f : tau;
                    float px = rx + vx * tau;
                    float py = ry + vy * tau;

                    float cross = rx * vy - ry * vx;
                    float vmag = sqrtf(qa);
                    if (fabsf(cross) < 0.08f * R * vmag) {
                        float side = ((a ^ b) & 1u) ? 1.0f : -1.0f;
                        px += (-vy / vmag) * (0.25f * R * side);
                        py += (vx / vmag) * (0.25f * R * side);
                    }

                    float denom = sqrt_d < 0.05f * S * S ? 0.05f * S * S : sqrt_d;
                    float coeff = (k_ttc * S * S) * expf(-tau_c / tau0) *
                                  (2.0f / tau_c + 1.0f / tau0) / (tau_c * tau_c * denom);
                    float fx = coeff * px;
                    float fy = coeff * py;
                    float fm = sqrtf(fx * fx + fy * fy);
                    if (fm > pair_cap) {
                        float sc = pair_cap / fm;
                        fx *= sc;
                        fy *= sc;
                    }
                    fax += fx;
                    fay += fy;
                }
            }
        }
        float tm = sqrtf(fax * fax + fay * fay);
        if (tm > total_cap) {
            float sc = total_cap / tm;
            fax *= sc;
            fay *= sc;
        }
        w->ttc_ax[a] = fax;
        w->ttc_ay[a] = fay;
    }
}

static void step_evac_physics(World *w) {
    Swarm *s = w->swarm;
    if (w->wall_grid_epoch != w->wall_epoch) {
        walls_build_grid(w->walls, CELL_DIM * 2.0f);
        w->wall_grid_epoch = w->wall_epoch;
    }
    int substeps = w->substeps > 0 ? w->substeps : 1;
    if (w->combat_enabled && substeps > 3) substeps = 3;
    float dt_sub = PHYSICS_DT / (float)substeps;
    float S = w->px_per_meter > 0.1f ? w->px_per_meter : 1.0f;
    float kappa_px = w->contact_kappa / S;
    float wall_A_px = w->wall_A * S;
    float wall_B_px = w->wall_B * S;
    int has_walls = (w->walls && w->walls->count > 0);
    int cw = w->csr_w;
    int ch = w->csr_h;
    float inv_cell = 1.0f / (w->csr_cell > 1.0f ? w->csr_cell : 20.0f);
    size_t n = s->count < w->map_cap ? s->count : w->map_cap;

    /* 2-Tier Force Splitting (Pass 0, 100 Hz): compute slow social + 2.5D terrain forces once per step */
    const float lam = aniso_lambda();
    const float cell_dim2 = CELL_DIM * CELL_DIM;
#ifdef _OPENMP
    #pragma omp parallel for schedule(static) if(n >= 128)
#endif
    for (size_t a = 0; a < n; ++a) {
        w->slow_ax[a] = 0.0f;
        w->slow_ay[a] = 0.0f;
        if (s->state[a] == AGENT_DEAD || s->state[a] == AGENT_CAPTURED) continue;

        float sax = 0.0f;
        float say = 0.0f;
        /* 2.5D slope gravity & static boot traction */
        if (w->terrain_enabled && w->height && s->state[a] != AGENT_FALLING) {
            float gx = 0.0f, gy = 0.0f;
            world_sample_terrain(w, s->x[a], s->y[a], NULL, &gx, &gy);
            float gmag = sqrtf(gx * gx + gy * gy);
            if (gmag > 0.02f && gmag <= w->cliff_slope_max * 1.15f) {
                float inv_g = 1.0f / gmag;
                float inv_sec2 = 1.0f / (1.0f + gmag * gmag);
                float ag = 9.81f * gmag * inv_sec2;
                float mu_boot = (s->state[a] == AGENT_FALLEN) ? 0.15f : 0.45f;
                float tract = mu_boot * 9.81f * sqrtf(inv_sec2);
                float slide = fmaxf(0.0f, ag - tract) + 0.18f * ag;
                sax -= (gx * inv_g) * slide * S;
                say -= (gy * inv_g) * slide * S;
            }
        }
        /* Exponential social repulsion over 3x3 CSR cells (hoisted per-agent invariants + CSR-packed reads) */
        if (s->state[a] == AGENT_ACTIVE || s->state[a] == AGENT_ROUTING) {
            const Mob *ma = mob_ptr_c(w, w->agent_mob[a]);
            float soc_ax = 0.0f;
            float soc_ay = 0.0f;
            if (ma) {
                float A_base = ma->params.A * ma->params.aggression;
                float B = ma->params.B;
                if (A_base > 0.0f && B >= 0.05f) {
                    float inv_B = 1.0f / B;
                    float six_B = 6.0f * B;
                    float axp = s->x[a];
                    float ayp = s->y[a];
                    float ar = s->r[a];
                    uint8_t fac_a = s->faction[a];
                    int active_a = (s->state[a] == AGENT_ACTIVE);
                    int32_t gid_a = s->group_id[a];
                    MobId mob_a = w->agent_mob[a];
                    int in_rot = (ma->rot_window > 0.0f);

                    float hx = w->desx[a];
                    float hy = w->desy[a];
                    float hlen = sqrtf(hx * hx + hy * hy);
                    if (hlen < 1.0e-3f) {
                        hx = s->vx[a];
                        hy = s->vy[a];
                        hlen = sqrtf(hx * hx + hy * hy);
                    }
                    int has_h = (hlen > 1.0e-3f);
                    if (has_h) {
                        hx /= hlen;
                        hy /= hlen;
                    }

                    int cx = (int)(axp * inv_cell);
                    int cy = (int)(ayp * inv_cell);
                    if (cx < 0) cx = 0; else if (cx >= cw) cx = cw - 1;
                    if (cy < 0) cy = 0; else if (cy >= ch) cy = ch - 1;
                    int y0 = cy > 0 ? cy - 1 : 0;
                    int y1 = cy + 1 < ch ? cy + 1 : ch - 1;
                    int x0 = cx > 0 ? cx - 1 : 0;
                    int x1 = cx + 1 < cw ? cx + 1 : cw - 1;
                    for (int gy = y0; gy <= y1; ++gy) {
                        int row = gy * cw;
                        for (int gx = x0; gx <= x1; ++gx) {
                            int end = w->csr_start[row + gx + 1];
                            for (int k = w->csr_start[row + gx]; k < end; ++k) {
                                size_t b = (size_t)w->csr_agents[k];
                                if (b == a) continue;
                                uint8_t fb = w->csr_faction[k];
                                if (w->combat_enabled && active_a && fac_a != 0 && fb != 0 && fac_a != fb) continue;
                                float bx = w->csr_x[k];
                                float by = w->csr_y[k];
                                float dx = bx - axp;
                                float dy = by - ayp;
                                float d2 = dx * dx + dy * dy;
                                if (d2 < 1.0e-8f || d2 > cell_dim2) continue;
                                float br = w->csr_r[k];
                                float reach = ar + br + six_B;
                                if (d2 > reach * reach) continue;
                                if (w->fov_occlusion && has_walls &&
                                    !walls_los_clear(w->walls, axp, ayp, bx, by)) {
                                    continue;
                                }
                                float A = A_base;
                                if (gid_a >= 0 && gid_a == s->group_id[b]) A *= 0.35f;
                                if (in_rot && b < w->map_cap && mob_a == w->agent_mob[b]) A *= 0.35f;
                                float d = sqrtf(d2);
                                float inv_d = 1.0f / d;
                                float nx = dx * inv_d;
                                float ny = dy * inv_d;
                                float aniso = 1.0f;
                                if (has_h) {
                                    float cosphi = nx * hx + ny * hy;
                                    if (cosphi > 1.0f) cosphi = 1.0f;
                                    else if (cosphi < -1.0f) cosphi = -1.0f;
                                    aniso = lam + (1.0f - lam) * (0.5f * (1.0f + cosphi));
                                }
                                float arg = (ar + br - d) * inv_B;
                                if (arg > 3.0f) arg = 3.0f;
                                float push = A * expf(arg) * aniso;
                                soc_ax -= push * nx;
                                soc_ay -= push * ny;
                            }
                        }
                    }
                }
            }
            s->ax[a] = soc_ax;
            s->ay[a] = soc_ay;
            sax += soc_ax;
            say += soc_ay;
            if (w->ttc_enabled && w->ttc_ax) {
                sax += w->ttc_ax[a];
                say += w->ttc_ay[a];
            }
        }
        w->slow_ax[a] = sax;
        w->slow_ay[a] = say;
    }

    /* Inner substeps: lock-free gather-only elastic Helbing contacts (CSR-packed + Clash-Zone LOD) */
    int csr_n = w->csr_start[cw * ch];
    float near_margin = 0.15f * S;
    for (int sub = 0; sub < substeps; ++sub) {
#ifdef _OPENMP
        #pragma omp parallel for schedule(static) if(n >= 128)
#endif
        for (size_t a = 0; a < n; ++a) {
            if (s->state[a] == AGENT_DEAD || s->state[a] == AGENT_CAPTURED) {
                s->vx[a] = 0.0f;
                s->vy[a] = 0.0f;
                s->ax[a] = 0.0f;
                s->ay[a] = 0.0f;
                s->torque[a] = 0.0f;
                continue;
            }
            float ax_acc = w->slow_ax[a];
            float ay_acc = w->slow_ay[a];
            float tq_acc = 0.0f;
            Mob *m = mob_ptr(w, w->agent_mob[a]);
            if (s->state[a] == AGENT_FALLING) {
                ax_acc -= 0.4f * s->vx[a];
                ay_acc -= 0.4f * s->vy[a];
            } else if (s->state[a] == AGENT_FALLEN) {
                ax_acc -= 12.0f * s->vx[a];
                ay_acc -= 12.0f * s->vy[a];
            } else if (s->state[a] == AGENT_PRE_EVAC) {
                ax_acc -= 4.0f * s->vx[a];
                ay_acc -= 4.0f * s->vy[a];
            } else if (m && m->params.tau > 1.0e-3f) {
                float tau_eff = m->params.tau;
                if (w->combat_enabled) {
                    if (s->unit_type[a] == UNIT_CAVALRY) {
                        /* Heavy warhorse momentum: slower acceleration & wider turning radius */
                        tau_eff = fmaxf(tau_eff, 0.85f);
                    } else {
                        tau_eff = fmaxf(tau_eff, 0.55f);
                    }
                }
                ax_acc += (w->desx[a] - s->vx[a]) / tau_eff;
                ay_acc += (w->desy[a] - s->vy[a]) / tau_eff;
                if (w->combat_enabled && m->mode == MODE_FORMATION && w->in_contact[a]) {
                    /* Grounded boot/hoof traction: braced, square, or ring troops plant their feet under contact */
                    int planted = (m->doctrine == DRILL_BRACE ||
                                   m->form_shape == FORM_SQUARE ||
                                   m->form_shape == FORM_RING);
                    if (planted) {
                        ax_acc -= 2.8f * s->vx[a];
                        ay_acc -= 2.8f * s->vy[a];
                    } else if (s->unit_type[a] != UNIT_CAVALRY) {
                        ax_acc -= 1.2f * s->vx[a];
                        ay_acc -= 1.2f * s->vy[a];
                    }
                }
            }

            float fn_sum = 0.0f;
            if (sub == 0) w->in_contact[a] = 0;
            if (sub == 0 || !w->combat_enabled || w->in_contact[a]) {
                float axp = s->x[a];
                float ayp = s->y[a];
                float avx = s->vx[a];
                float avy = s->vy[a];
                float ar = s->r[a];
                float am1 = s->mass[a] > 1e-3f ? s->mass[a] : 1.0f;
                float agg_a = agent_aggression(w, a);
                uint8_t fac_a = s->faction[a];
                MobId mob_a = w->agent_mob[a];
                int in_rot = (m && m->rot_window > 0.0f);
                int cx = (int)(axp * inv_cell);
                int cy = (int)(ayp * inv_cell);
                if (cx < 0) cx = 0; else if (cx >= cw) cx = cw - 1;
                if (cy < 0) cy = 0; else if (cy >= ch) cy = ch - 1;
                int y0 = cy > 0 ? cy - 1 : 0;
                int y1 = cy + 1 < ch ? cy + 1 : ch - 1;
                int x0 = cx > 0 ? cx - 1 : 0;
                int x1 = cx + 1 < cw ? cx + 1 : cw - 1;
                uint8_t hit = 0;
                for (int gy = y0; gy <= y1; ++gy) {
                    int row = gy * cw;
                    for (int gx = x0; gx <= x1; ++gx) {
                        int end = w->csr_start[row + gx + 1];
                        for (int k = w->csr_start[row + gx]; k < end; ++k) {
                            size_t nb = (size_t)w->csr_agents[k];
                            if (nb == a) continue;
                            float bx = w->csr_x[k];
                            float by = w->csr_y[k];
                            float br = w->csr_r[k];
                            float r0 = ar + br;
                            float dx = bx - axp;
                            float dy = by - ayp;
                            float d2 = dx * dx + dy * dy;
                            float r_near = r0 + near_margin;
                            if (d2 >= r_near * r_near) continue;
                            hit = 1;
                            if (d2 >= r0 * r0) continue;
                            float agg = 0.5f * (agg_a + w->csr_agg[k]);
                            float k_pair = w->contact_k * agg;
                            float mu_pair = w->contact_mu;
                            if (w->combat_enabled && fac_a != 0 && fac_a == w->csr_faction[k]) {
                                mu_pair *= 0.50f;
                                if (in_rot && nb < w->map_cap && w->agent_mob[nb] == mob_a) {
                                    /* Allow relieving ranks to slip smoothly past teammates during mutatio */
                                    k_pair *= 0.35f;
                                    mu_pair *= 0.20f;
                                }
                            }
                            float fn = repel_helbing_packed(axp, ayp, avx, avy, ar, am1,
                                                            bx, by, w->csr_vx[k], w->csr_vy[k], br, w->csr_mass[k],
                                                            k_pair, w->contact_c,
                                                            mu_pair, kappa_px, dt_sub, &ax_acc, &ay_acc, &tq_acc);
                            if (fn > 0.0f) fn_sum += fn;
                        }
                    }
                }
                if (sub == 0 && hit) w->in_contact[a] = 1;
            }
            s->ax[a] = ax_acc;
            s->ay[a] = ay_acc;
            s->torque[a] = tq_acc;
            if (has_walls) {
                float fn_w = repel_walls_helbing(s, a, w->walls, w->contact_k, w->contact_c,
                                                 w->contact_mu, kappa_px, wall_A_px, wall_B_px, dt_sub);
                if (fn_w > 0.0f) fn_sum += fn_w;
            }
            /* Solid tree trunk, castle tower & lake shoreline physical barriers (gather-only, OpenMP-safe) */
            if (w->tree_count > 0 || w->castle_tower_count > 0 || (w->has_water && w->water_depth)) {
                float axp = s->x[a], ayp = s->y[a];
                float avx = s->vx[a], avy = s->vy[a];
                float ar = s->r[a];
                float am1 = s->mass[a] > 1.0f ? s->mass[a] : 80.0f;
                /* Solid tree trunk physical repulsion (O(1) via 40x25 coarse grid, gather-only) */
                if (w->tree_count > 0) {
                float tcw = (float)WIN_WIDTH  / (float)TREE_GRID_W;
                float tch = (float)WIN_HEIGHT / (float)TREE_GRID_H;
                int tgx = (int)floorf(axp / tcw);
                int tgy = (int)floorf(ayp / tch);
                if (tgx < 0) tgx = 0; else if (tgx >= TREE_GRID_W) tgx = TREE_GRID_W - 1;
                if (tgy < 0) tgy = 0; else if (tgy >= TREE_GRID_H) tgy = TREE_GRID_H - 1;
                int tx0 = tgx > 0 ? tgx - 1 : 0;
                int tx1 = tgx + 1 < TREE_GRID_W ? tgx + 1 : TREE_GRID_W - 1;
                int ty0 = tgy > 0 ? tgy - 1 : 0;
                int ty1 = tgy + 1 < TREE_GRID_H ? tgy + 1 : TREE_GRID_H - 1;
                float inv_m = (am1 > 1.0f) ? (1.0f / am1) : (1.0f / 80.0f);
                for (int gy = ty0; gy <= ty1; ++gy) {
                    int row = gy * TREE_GRID_W;
                    for (int gx = tx0; gx <= tx1; ++gx) {
                        for (int ti = w->tree_grid_head[row + gx]; ti >= 0; ti = w->tree_grid_next[ti]) {
                            const WorldTree *tr = &w->trees[ti];
                            float dx = axp - tr->x;
                            float dy = ayp - tr->y;
                            float rsum = ar + tr->trunk_r;
                            float rsoft = rsum + 0.35f * S;
                            float d2 = dx * dx + dy * dy;
                            if (d2 >= rsoft * rsoft) continue;
                            float d = sqrtf(d2);
                            float nx = (d > 1e-4f) ? (dx / d) : 1.0f;
                            float ny = (d > 1e-4f) ? (dy / d) : 0.0f;
                            /* Soft avoidance buffer + stiff elastic trunk contact */
                            float f_soc = 220.0f * S * expf((rsum - d) / fmaxf(0.5f, 0.14f * S));
                            float fn_t = f_soc;
                            if (d < rsum) {
                                float pen = rsum - d;
                                float vn = avx * nx + avy * ny;
                                float f_el = w->contact_k * pen - w->contact_c * vn;
                                if (f_el > 0.0f) fn_t += f_el;
                                /* Tangential sliding deflection so cavalry/infantry flow around trunks */
                                float tx_v = -ny, ty_v = nx;
                                float vt = avx * tx_v + avy * ty_v;
                                float ft = -fminf(fabsf(vt) * 240.0f, w->contact_mu * 0.65f * fmaxf(0.0f, f_el)) *
                                           (vt >= 0.0f ? 1.0f : -1.0f);
                                s->ax[a] += tx_v * ft * inv_m;
                                s->ay[a] += ty_v * ft * inv_m;
                            }
                            s->ax[a] += nx * fn_t * inv_m;
                            s->ay[a] += ny * fn_t * inv_m;
                            if (d < rsum) fn_sum += fn_t;
                        }
                    }
                }
            }
            /* Solid castle tower repulsion (round or square stone towers) */
            if (w->castle_tower_count > 0) {
                float inv_m = (am1 > 1.0f) ? (1.0f / am1) : (1.0f / 80.0f);
                for (int ti = 0; ti < w->castle_tower_count; ++ti) {
                    const WorldCastleTower *tw = &w->castle_towers[ti];
                    float dx = axp - tw->x;
                    float dy = ayp - tw->y;
                    float nx = 0.0f, ny = 0.0f, pen = -1e6f;
                    if (tw->shape == 1) {
                        float cx_cl = fmaxf(-tw->radius, fminf(tw->radius, dx));
                        float cy_cl = fmaxf(-tw->radius, fminf(tw->radius, dy));
                        float ex = dx - cx_cl, ey = dy - cy_cl;
                        float d = sqrtf(ex * ex + ey * ey);
                        if (d > 1e-4f) {
                            nx = ex / d; ny = ey / d;
                            pen = ar - d;
                        } else {
                            float px = tw->radius - fabsf(dx);
                            float py = tw->radius - fabsf(dy);
                            if (px < py) { nx = dx >= 0.0f ? 1.0f : -1.0f; pen = ar + px; }
                            else         { ny = dy >= 0.0f ? 1.0f : -1.0f; pen = ar + py; }
                        }
                    } else {
                        float d = sqrtf(dx * dx + dy * dy);
                        nx = (d > 1e-4f) ? (dx / d) : 1.0f;
                        ny = (d > 1e-4f) ? (dy / d) : 0.0f;
                        pen = (tw->radius + ar) - d;
                    }
                    if (pen > -0.45f * S) {
                        float fn_tw = 300.0f * S * expf(pen / fmaxf(0.5f, 0.14f * S));
                        if (pen > 0.0f) {
                            float vn = avx * nx + avy * ny;
                            float f_el = w->contact_k * pen - w->contact_c * vn;
                            if (f_el > 0.0f) fn_tw += f_el;
                        }
                        s->ax[a] += nx * fn_tw * inv_m;
                        s->ay[a] += ny * fn_tw * inv_m;
                        if (pen > 0.0f) fn_sum += fn_tw;
                    }
                }
            }
            /* Deep lake shoreline hydrostatic barrier (smoothly turns troops along lake shores) */
            if (w->has_water && w->water_depth) {
                float wd = 0.0f, wgx = 0.0f, wgy = 0.0f;
                sample_water_grad(w, axp, ayp, &wd, &wgx, &wgy);
                if (wd > WATER_DEEP_M * 0.65f) {
                    float gmag = sqrtf(wgx * wgx + wgy * wgy);
                    if (gmag > 1e-4f) {
                        float nx = -wgx / gmag; /* toward shallower bank */
                        float ny = -wgy / gmag;
                        float pen = (wd - WATER_DEEP_M * 0.65f) / (WATER_DEEP_M * 0.35f);
                        float push = (14.0f + 45.0f * pen * pen) * S;
                        s->ax[a] += nx * push;
                        s->ay[a] += ny * push;
                    }
                }
            }
            }
            if (fn_sum > 0.0f && w->pressure) {
                w->pressure[a] += (fn_sum / S) / (float)substeps;
            }
        }
#ifdef _OPENMP
        #pragma omp parallel for schedule(static) if(n >= 128)
#endif
        for (size_t a = 0; a < n; ++a) {
            if (s->state[a] == AGENT_DEAD || s->state[a] == AGENT_CAPTURED) continue;
            integrate_agent_evac(w, a, dt_sub);
        }
        if (sub + 1 < substeps) {
#ifdef _OPENMP
            #pragma omp parallel for schedule(static) if(csr_n >= 128)
#endif
            for (int k = 0; k < csr_n; ++k) {
                size_t id = (size_t)w->csr_agents[k];
                w->csr_x[k] = s->x[id];
                w->csr_y[k] = s->y[id];
                w->csr_vx[k] = s->vx[id];
                w->csr_vy[k] = s->vy[id];
            }
        }
    }

    /* Track peak physical crush force (N) and fallen/incapacitated transitions */
    if (w->pressure) {
        for (size_t a = 0; a < n; ++a) {
            float p = w->pressure[a];
            if (p > w->pressure_peak) w->pressure_peak = p;
            if (w->crush_threshold_n > 0.0f && s->state[a] == AGENT_ACTIVE) {
                if (p >= w->crush_threshold_n) {
                    s->crush_time[a] += PHYSICS_DT;
                    if (s->crush_time[a] >= w->crush_duration_s) {
                        s->state[a] = AGENT_FALLEN;
                    }
                } else {
                    s->crush_time[a] = fmaxf(0.0f, s->crush_time[a] - PHYSICS_DT * 0.5f);
                }
            }
        }
    }
}

void world_set_panic_contagion(World *w, int enabled) {
    if (w) w->panic_contagion = enabled ? 1 : 0;
}

float world_mean_panic(const World *w) {
    if (!w || !w->swarm || w->swarm->count == 0) return 0.0f;
    double sum = 0.0;
    for (size_t a = 0; a < w->swarm->count; ++a) sum += w->swarm->panic[a];
    return (float)(sum / (double)w->swarm->count);
}

void mob_assign_groups(World *w, MobId id, float group_fraction, int min_size, int max_size, uint32_t seed) {
    if (!w || !mob_ok(w, id)) return;
    if (min_size < 2) min_size = 2;
    if (max_size < min_size) max_size = min_size;
    if (group_fraction < 0.0f) group_fraction = 0.0f;
    if (group_fraction > 1.0f) group_fraction = 1.0f;

    Swarm *s = w->swarm;
    size_t n = s->count;
    if (n == 0) return;

    uint32_t rng = seed ? seed : 0x7F4A7C15u;
    int next_gid = 0;
    for (size_t a = 0; a < n && a < w->map_cap; ++a) {
        if (s->group_id[a] >= next_gid) next_gid = s->group_id[a] + 1;
    }

    size_t target = (size_t)((float)n * group_fraction);
    size_t assigned = 0;
    float S = w->px_per_meter > 0.1f ? w->px_per_meter : 1.0f;
    float max_link_r2 = (3.5f * S) * (3.5f * S);

    for (size_t a = 0; a < n && a < w->map_cap && assigned < target && next_gid < GROUP_MAX; ++a) {
        if (w->agent_mob[a] != id || s->group_id[a] >= 0) continue;
        int want = min_size + (int)(rng_u32(&rng) % (uint32_t)(max_size - min_size + 1));
        int gid = next_gid;
        size_t members[8];
        int mcount = 0;
        members[mcount++] = a;

        /* Pick nearest unassigned neighbors within 3.5 m so families start together */
        for (int k = 1; k < want && mcount < 8; ++k) {
            size_t best_b = n;
            float best_d2 = max_link_r2;
            for (size_t b = 0; b < n && b < w->map_cap; ++b) {
                if (b == a || w->agent_mob[b] != id || s->group_id[b] >= 0) continue;
                int already = 0;
                for (int j = 0; j < mcount; ++j) if (members[j] == b) { already = 1; break; }
                if (already) continue;
                float dx = s->x[b] - s->x[a];
                float dy = s->y[b] - s->y[a];
                float d2 = dx * dx + dy * dy;
                if (d2 < best_d2) {
                    best_d2 = d2;
                    best_b = b;
                }
            }
            if (best_b < n) members[mcount++] = best_b;
            else break;
        }
        if (mcount >= 2) {
            for (int j = 0; j < mcount; ++j) s->group_id[members[j]] = gid;
            assigned += (size_t)mcount;
            next_gid++;
        }
    }
}

float world_group_mean_spread_m(const World *w) {
    if (!w || !w->swarm) return 0.0f;
    float S = w->px_per_meter > 0.1f ? w->px_per_meter : 1.0f;
    const Swarm *s = w->swarm;
    double sum = 0.0;
    int cnt = 0;
    for (size_t a = 0; a < s->count; ++a) {
        int gid = s->group_id[a];
        if (gid < 0 || gid >= GROUP_MAX || w->group_n[gid] < 2) continue;
        if (s->state[a] != AGENT_ACTIVE) continue;
        float dx = s->x[a] - w->group_cx[gid];
        float dy = s->y[a] - w->group_cy[gid];
        sum += sqrtf(dx * dx + dy * dy) / S;
        cnt++;
    }
    return cnt > 0 ? (float)(sum / (double)cnt) : 0.0f;
}

void world_clear_exits(World *w) {
    if (!w) return;
    w->exit_count = 0;
    for (size_t a = 0; a < w->swarm->count; ++a) w->swarm->exit_choice[a] = -1;
}

int world_add_exit(World *w, float x, float y, float width_m) {
    if (!w || w->exit_count >= EXIT_MAX) return -1;
    int idx = w->exit_count++;
    w->exits[idx].x = x;
    w->exits[idx].y = y;
    w->exits[idx].width_m = width_m > 0.4f ? width_m : 1.0f;
    w->exits[idx].open = 1;
    w->exits[idx].queue = 0;
    w->exits[idx].smoke_level = 0.0f;
    return idx;
}

void world_set_dynamic_routing(World *w, int enabled) {
    if (w) w->dynamic_routing = enabled ? 1 : 0;
}

int world_exit_count(const World *w) {
    return w ? w->exit_count : 0;
}

int world_exit_info(const World *w, int idx, float *x, float *y, int *open, int *queue) {
    if (!w || idx < 0 || idx >= w->exit_count) return 0;
    if (x) *x = w->exits[idx].x;
    if (y) *y = w->exits[idx].y;
    if (open) *open = w->exits[idx].open;
    if (queue) *queue = w->exits[idx].queue;
    return 1;
}

void world_enable_smoke(World *w, int enabled) {
    if (!w) return;
    w->smoke_enabled = enabled ? 1 : 0;
    if (!w->smoke_enabled && w->smoke) memset(w->smoke, 0, sizeof(float) * FLOW_N);
}

int world_smoke_enabled(const World *w) {
    return w ? w->smoke_enabled : 0;
}

void world_add_fire(World *w, float x, float y, float rate, float radius_m, float start_s) {
    if (!w || w->fire_count >= FIRE_MAX) return;
    int idx = w->fire_count++;
    w->fires[idx].x = x;
    w->fires[idx].y = y;
    w->fires[idx].rate = rate > 0.0f ? rate : 1.0f;
    w->fires[idx].radius_m = radius_m > 0.3f ? radius_m : 1.0f;
    w->fires[idx].start_s = start_s > 0.0f ? start_s : 0.0f;
}

int world_fire_count(const World *w) {
    return w ? w->fire_count : 0;
}

int world_fire_info(const World *w, int idx, float *x, float *y, float *radius_px, int *active) {
    if (!w || idx < 0 || idx >= w->fire_count) return 0;
    float S = w->px_per_meter > 0.1f ? w->px_per_meter : 1.0f;
    if (x) *x = w->fires[idx].x;
    if (y) *y = w->fires[idx].y;
    if (radius_px) *radius_px = w->fires[idx].radius_m * S;
    if (active) *active = (w->sim_time >= w->fires[idx].start_s) ? 1 : 0;
    return 1;
}

float world_smoke_at(const World *w, int cx, int cy) {
    if (!w || !w->smoke || cx < 0 || cy < 0 || cx >= FLOW_W || cy >= FLOW_H) return 0.0f;
    return w->smoke[(size_t)cy * FLOW_W + (size_t)cx];
}

float world_smoke_at_pos(const World *w, float x, float y) {
    if (!w || !w->smoke_enabled || !w->smoke) return 0.0f;
    int cx = (int)floorf(x / FLOW_CELL);
    int cy = (int)floorf(y / FLOW_CELL);
    return world_smoke_at(w, cx, cy);
}

static void tick_smoke(World *w) {
    if (!w->smoke_enabled || !w->smoke || !w->smoke_tmp) return;
    if ((w->step_count % 5) != 0) return; /* 20 Hz diffusion */
    rebuild_blocked(w);
    float S = w->px_per_meter > 0.1f ? w->px_per_meter : 1.0f;
    int any_active = 0;

    /* Inject smoke from active fire sources */
    for (int f = 0; f < w->fire_count; ++f) {
        if (w->sim_time < w->fires[f].start_s) continue;
        any_active = 1;
        float fx = w->fires[f].x;
        float fy = w->fires[f].y;
        float rpx = w->fires[f].radius_m * S;
        int cx0 = (int)floorf((fx - rpx) / FLOW_CELL);
        int cx1 = (int)ceilf((fx + rpx) / FLOW_CELL);
        int cy0 = (int)floorf((fy - rpx) / FLOW_CELL);
        int cy1 = (int)ceilf((fy + rpx) / FLOW_CELL);
        if (cx0 < 0) cx0 = 0;
        if (cy0 < 0) cy0 = 0;
        if (cx1 >= FLOW_W) cx1 = FLOW_W - 1;
        if (cy1 >= FLOW_H) cy1 = FLOW_H - 1;
        for (int cy = cy0; cy <= cy1; ++cy) {
            for (int cx = cx0; cx <= cx1; ++cx) {
                size_t idx = (size_t)cy * FLOW_W + (size_t)cx;
                if (w->blocked[idx]) continue;
                float px = ((float)cx + 0.5f) * FLOW_CELL;
                float py = ((float)cy + 0.5f) * FLOW_CELL;
                float dx = px - fx;
                float dy = py - fy;
                float d = sqrtf(dx * dx + dy * dy);
                if (d > rpx) continue;
                float add = w->fires[f].rate * (1.0f - d / rpx) * 0.22f;
                w->smoke[idx] = fminf(1.0f, w->smoke[idx] + add);
            }
        }
    }
    if (!any_active) return;

    /* Wall-respecting 2D diffusion with slight dissipation */
    const float diff = 0.21f;
    const float decay = 0.996f;
    for (int y = 0; y < FLOW_H; ++y) {
        for (int x = 0; x < FLOW_W; ++x) {
            size_t idx = (size_t)y * FLOW_W + (size_t)x;
            if (w->blocked[idx]) {
                w->smoke_tmp[idx] = 0.0f;
                continue;
            }
            float cur = w->smoke[idx];
            float acc = 0.0f;
            int cnt = 0;
            if (x > 0 && !w->blocked[idx - 1]) { acc += w->smoke[idx - 1]; cnt++; }
            if (x + 1 < FLOW_W && !w->blocked[idx + 1]) { acc += w->smoke[idx + 1]; cnt++; }
            if (y > 0 && !w->blocked[idx - FLOW_W]) { acc += w->smoke[idx - FLOW_W]; cnt++; }
            if (y + 1 < FLOW_H && !w->blocked[idx + FLOW_W]) { acc += w->smoke[idx + FLOW_W]; cnt++; }
            float nxt = cur + diff * (acc - (float)cnt * cur);
            nxt *= decay;
            if (nxt < 0.0f) nxt = 0.0f;
            if (nxt > 1.0f) nxt = 1.0f;
            w->smoke_tmp[idx] = nxt;
        }
    }
    memcpy(w->smoke, w->smoke_tmp, sizeof(float) * FLOW_N);

    if (w->dynamic_routing && (w->step_count % 40) == 0) {
        w->cost_epoch++;
    }
}

static void refresh_groups(World *w) {
    for (int g = 0; g < GROUP_MAX; ++g) {
        w->group_cx[g] = 0.0f;
        w->group_cy[g] = 0.0f;
        w->group_min_v[g] = 1e9f;
        w->group_n[g] = 0;
        w->group_exit[g] = -1;
    }
    Swarm *s = w->swarm;
    for (size_t a = 0; a < s->count; ++a) {
        int g = s->group_id[a];
        if (g < 0 || g >= GROUP_MAX) continue;
        if (s->state[a] != AGENT_ACTIVE) continue;
        w->group_cx[g] += s->x[a];
        w->group_cy[g] += s->y[a];
        float v = s->v0[a] > 0.0f ? s->v0[a] : 40.0f;
        if (v < w->group_min_v[g]) w->group_min_v[g] = v;
        w->group_n[g]++;
    }
    for (int g = 0; g < GROUP_MAX; ++g) {
        if (w->group_n[g] > 0) {
            w->group_cx[g] /= (float)w->group_n[g];
            w->group_cy[g] /= (float)w->group_n[g];
        }
    }
}

static void tick_exits_and_routing(World *w) {
    if (w->exit_count <= 0) return;
    if ((w->step_count % 25) != 0) return;
    Swarm *s = w->swarm;
    float S = w->px_per_meter > 0.1f ? w->px_per_meter : 1.0f;
    float q_rad2 = (3.5f * S) * (3.5f * S);

    /* Measure queue and smoke around each exit */
    FlowField *efields[EXIT_MAX];
    for (int e = 0; e < w->exit_count; ++e) {
        w->exits[e].queue = 0;
        w->exits[e].smoke_level = world_smoke_at_pos(w, w->exits[e].x, w->exits[e].y);
        /* Also sample slightly inward from exit */
        float ex = w->exits[e].x;
        float ey = w->exits[e].y;
        float sm = w->exits[e].smoke_level;
        float offs[4][2] = {{-24.0f, 0.0f}, {24.0f, 0.0f}, {0.0f, -24.0f}, {0.0f, 24.0f}};
        for (int k = 0; k < 4; ++k) {
            float v = world_smoke_at_pos(w, ex + offs[k][0], ey + offs[k][1]);
            if (v > sm) sm = v;
        }
        w->exits[e].smoke_level = sm;
        efields[e] = flow_for_goal(w, ex, ey);
    }
    for (size_t a = 0; a < s->count; ++a) {
        if (s->state[a] != AGENT_ACTIVE) continue;
        for (int e = 0; e < w->exit_count; ++e) {
            float dx = s->x[a] - w->exits[e].x;
            float dy = s->y[a] - w->exits[e].y;
            if (dx * dx + dy * dy <= q_rad2) w->exits[e].queue++;
        }
    }

    if (!w->dynamic_routing) {
        /* Static mode: everyone sticks to exit 0 (or initial exit) */
        for (size_t a = 0; a < s->count; ++a) {
            if (s->exit_choice[a] < 0) s->exit_choice[a] = 0;
        }
        return;
    }

    for (size_t a = 0; a < s->count; ++a) {
        if (s->state[a] != AGENT_ACTIVE) continue;
        int cur = s->exit_choice[a];
        float cur_cost = 1e18f;
        int best_e = cur >= 0 && cur < w->exit_count ? cur : 0;
        float best_cost = 1e18f;

        for (int e = 0; e < w->exit_count; ++e) {
            if (!w->exits[e].open) continue;
            float fdx, fdy, fd_px;
            flow_sample(w, efields[e], s->x[a], s->y[a], &fdx, &fdy, &fd_px);
            float dist_m = fd_px / S;
            /* Unfamiliar agents initially prefer primary exit 0 unless smoke/queue is obvious */
            float fam_pen = (e > 0) ? (1.0f - s->familiarity[a]) * 5.0f : 0.0f;
            float cost = dist_m + 0.40f * (float)w->exits[e].queue + 35.0f * w->exits[e].smoke_level + fam_pen;
            if (e == cur) cur_cost = cost;
            if (cost < best_cost) {
                best_cost = cost;
                best_e = e;
            }
        }
        /* Hysteresis: switch only if current exit is invalid/smoky or new exit is >15% better */
        if (cur < 0 || cur >= w->exit_count || !w->exits[cur].open ||
            w->exits[cur].smoke_level > 0.25f || best_cost < cur_cost * 0.85f) {
            s->exit_choice[a] = (int8_t)best_e;
        }
    }

    /* Social groups align on a shared exit choice so families don't split */
    for (int g = 0; g < GROUP_MAX; ++g) {
        if (w->group_n[g] < 2) continue;
        int votes[EXIT_MAX];
        memset(votes, 0, sizeof(votes));
        for (size_t a = 0; a < s->count; ++a) {
            if (s->group_id[a] != g || s->state[a] != AGENT_ACTIVE) continue;
            int e = s->exit_choice[a];
            if (e >= 0 && e < w->exit_count) votes[e]++;
        }
        int win = 0;
        for (int e = 1; e < w->exit_count; ++e) {
            if (votes[e] > votes[win]) win = e;
        }
        w->group_exit[g] = win;
    }
    for (size_t a = 0; a < s->count; ++a) {
        int g = s->group_id[a];
        if (g >= 0 && g < GROUP_MAX && w->group_exit[g] >= 0) {
            s->exit_choice[a] = (int8_t)w->group_exit[g];
        }
    }
}

static inline void corpse_density_add(World *w, float x, float y) {
    if (!w || !w->corpse_density) return;
    int cx = (int)(x / FLOW_CELL);
    int cy = (int)(y / FLOW_CELL);
    if (cx < 0) cx = 0; else if (cx >= FLOW_W) cx = FLOW_W - 1;
    if (cy < 0) cy = 0; else if (cy >= FLOW_H) cy = FLOW_H - 1;
    w->corpse_density[(size_t)cy * FLOW_W + (size_t)cx] += 1.0f;
}

float world_corpse_density_at(const World *w, float x, float y) {
    if (!w || !w->corpse_density) return 0.0f;
    int cx = (int)(x / FLOW_CELL);
    int cy = (int)(y / FLOW_CELL);
    if (cx < 0) cx = 0; else if (cx >= FLOW_W) cx = FLOW_W - 1;
    if (cy < 0) cy = 0; else if (cy >= FLOW_H) cy = FLOW_H - 1;
    return w->corpse_density[(size_t)cy * FLOW_W + (size_t)cx];
}

/* Reassign a freshly rallied combat agent back to its parent mob (if alive with active troops)
   or the closest living friendly combat mob if its original mob was destroyed. */
static void rally_agent_to_mob(World *w, size_t a) {
    if (!w || !w->combat_enabled || a >= w->map_cap) return;
    Swarm *s = w->swarm;
    s->state[a] = AGENT_ACTIVE;
    if (w->arrived) w->arrived[a] = 0;
    if (w->has_slot) w->has_slot[a] = 0;
    MobId cur = w->agent_mob[a];
    Mob *pm = mob_ptr(w, cur);
    if (pm && pm->faction == s->faction[a] && pm->centroid_n > 0) {
        pm->form_dirty = 1;
        return;
    }
    /* Original mob is destroyed or has no active soldiers: find closest living friendly mob */
    MobId best_same = MOB_NONE;
    float best_same_d2 = 1e30f;
    MobId best_any = MOB_NONE;
    float best_any_d2 = 1e30f;
    float ax = s->x[a], ay = s->y[a];
    uint8_t fac = s->faction[a];
    uint8_t ut = s->unit_type[a];
    for (int id = 0; id < MOB_MAX; ++id) {
        Mob *m = &w->mobs[id];
        if (!m->alive || m->faction != fac || m->centroid_n <= 0) continue;
        /* Avoid merging combat soldiers into a solo King mob */
        if (m->initial_n <= 2 && m->centroid_n <= 2) continue;
        float dx = m->centroid_x - ax;
        float dy = m->centroid_y - ay;
        float d2 = dx * dx + dy * dy;
        if (m->unit_type == ut && d2 < best_same_d2) {
            best_same_d2 = d2;
            best_same = id;
        }
        if (d2 < best_any_d2) {
            best_any_d2 = d2;
            best_any = id;
        }
    }
    MobId dst = (best_same != MOB_NONE) ? best_same : best_any;
    if (dst != MOB_NONE) {
        w->agent_mob[a] = dst;
        w->mobs[dst].form_dirty = 1;
    } else if (pm) {
        pm->form_dirty = 1;
    }
}

static void tick_panic_contagion(World *w) {
    if (!w->panic_contagion) return;
    float dt_m = PHYSICS_DT;
    if (w->combat_enabled) {
        if ((w->step_count % 10) != 0) return; /* 10 Hz combat morale */
        dt_m = 10.0f * PHYSICS_DT;
    }
    Swarm *s = w->swarm;
    float S = w->px_per_meter > 0.1f ? w->px_per_meter : 1.0f;
    float r_cont = 4.0f * S;
    float r_cont2 = r_cont * r_cont;
    float inv_cell = 1.0f / (w->csr_cell > 1.0f ? w->csr_cell : 20.0f);
    int rings = (int)ceilf(r_cont * inv_cell);
    if (rings < 1) rings = 1;
    if (rings > 4) rings = 4;
    int cw = w->csr_w;
    int ch = w->csr_h;
    int has_walls = (w->walls && w->walls->count > 0);

    /* Collect living Leaders & Kings for morale/rally aura in combat mode, and check King command presence */
    size_t aura_idx[32];
    int aura_n = 0;
    float fac_cm_x[3] = {0.0f, 0.0f, 0.0f};
    float fac_cm_y[3] = {0.0f, 0.0f, 0.0f};
    int fac_cm_n[3] = {0, 0, 0};
    if (w->combat_enabled) {
        w->king_abandoned[0] = w->king_abandoned[1] = w->king_abandoned[2] = 0;
        for (int mid = 0; mid < MOB_MAX; ++mid) {
            const Mob *cm = &w->mobs[mid];
            if (!cm->alive || cm->centroid_n <= 0) continue;
            if (cm->faction != 1 && cm->faction != 2) continue;
            /* Exclude solo King & Royal Guard ring from battle-line center of mass */
            if (cm->centroid_n <= 2) continue;
            if (cm->form_shape == FORM_RING && cm->form_anchor_agent >= 0) continue;
            fac_cm_x[cm->faction] += cm->centroid_x * (float)cm->centroid_n;
            fac_cm_y[cm->faction] += cm->centroid_y * (float)cm->centroid_n;
            fac_cm_n[cm->faction] += cm->centroid_n;
        }
        for (int f = 1; f <= 2; ++f) {
            if (fac_cm_n[f] > 0) {
                fac_cm_x[f] /= (float)fac_cm_n[f];
                fac_cm_y[f] /= (float)fac_cm_n[f];
            }
        }
        for (size_t i = 0; i < s->count && aura_n < 32; ++i) {
            if (s->state[i] == AGENT_ACTIVE && (s->role[i] == ROLE_LEADER || s->role[i] == ROLE_KING)) {
                aura_idx[aura_n++] = i;
                if (s->role[i] == ROLE_KING && (s->faction[i] == 1 || s->faction[i] == 2) &&
                    fac_cm_n[s->faction[i]] > 0) {
                    uint8_t kf = s->faction[i];
                    float kdist_m = hypotf(s->x[i] - fac_cm_x[kf], s->y[i] - fac_cm_y[kf]) / S;
                    if (kdist_m > 22.0f) w->king_abandoned[kf] = 1;
                }
            }
        }
    }
    float r_aura2 = (7.5f * S) * (7.5f * S);
    float r_king_aura2 = (22.0f * S) * (22.0f * S);
    size_t n = s->count < w->map_cap ? s->count : w->map_cap;

    for (size_t a = 0; a < n; ++a) {
        if (s->state[a] == AGENT_FALLEN || s->state[a] == AGENT_DEAD || s->state[a] == AGENT_CAPTURED) continue;
        float p = s->panic[a];
        float sm = w->smoke_enabled ? world_smoke_at_pos(w, s->x[a], s->y[a]) : 0.0f;
        float pr = w->pressure ? w->pressure[a] : 0.0f;

        float dp = 0.0f;
        /* Hazard & crush stress drive panic up (combat units break from combat/flank/casualty shocks, not friendly crowding) */
        if (sm > 0.05f) dp += 0.90f * sm;
        float pr_thresh = w->combat_enabled ? 1.0e9f : 300.0f;
        if (pr > pr_thresh) {
            float pr_n = fminf(1.0f, (pr - pr_thresh) / 1400.0f);
            dp += 0.50f * pr_n;
        }

        /* Contagion from visible panicked or routing neighbors over flat CSR grid */
        int cx = (int)(s->x[a] * inv_cell);
        int cy = (int)(s->y[a] * inv_cell);
        if (cx < 0) cx = 0; else if (cx >= cw) cx = cw - 1;
        if (cy < 0) cy = 0; else if (cy >= ch) cy = ch - 1;
        int y0 = cy - rings; if (y0 < 0) y0 = 0;
        int y1 = cy + rings; if (y1 >= ch) y1 = ch - 1;
        int x0 = cx - rings; if (x0 < 0) x0 = 0;
        int x1 = cx + rings; if (x1 >= cw) x1 = cw - 1;

        float nb_max = 0.0f;
        int nb_high = 0;
        int nb_routing = 0;
        int nb_steady = 0;
        int nb_ally = 0;
        int nb_enemy = 0;
        for (int gy = y0; gy <= y1; ++gy) {
            int row = gy * cw;
            for (int gx = x0; gx <= x1; ++gx) {
                int end = w->csr_start[row + gx + 1];
                for (int k = w->csr_start[row + gx]; k < end; ++k) {
                    size_t b = (size_t)w->csr_agents[k];
                    if (b == a) continue;
                    float dx = s->x[b] - s->x[a];
                    float dy = s->y[b] - s->y[a];
                    if (dx * dx + dy * dy > r_cont2) continue;
                    if (w->fov_occlusion && has_walls &&
                        !walls_los_clear(w->walls, s->x[a], s->y[a], s->x[b], s->y[b])) {
                        continue;
                    }
                    if (w->combat_enabled && s->faction[a] != 0 && s->faction[b] != s->faction[a]) {
                        if (s->faction[b] != 0 && s->state[b] == AGENT_ACTIVE) nb_enemy++;
                        continue;
                    }
                    if (s->state[b] == AGENT_ROUTING) nb_routing++;
                    else if (s->state[b] == AGENT_ACTIVE) {
                        nb_ally++;
                        if (s->panic[b] < 0.35f) nb_steady++;
                    }
                    if (s->panic[b] > p + 0.05f) {
                        if (s->panic[b] > nb_max) nb_max = s->panic[b];
                        nb_high++;
                    }
                }
            }
        }
        int near_leader = 0;
        int near_king_cmd = 0;
        if (w->combat_enabled && aura_n > 0 && s->faction[a] != 0) {
            for (int i = 0; i < aura_n; ++i) {
                size_t ldr = aura_idx[i];
                if (ldr == a || s->faction[ldr] != s->faction[a]) continue;
                float ldx = s->x[ldr] - s->x[a];
                float ldy = s->y[ldr] - s->y[a];
                float ld2 = ldx * ldx + ldy * ldy;
                if (ld2 <= r_aura2) {
                    if (!w->terrain_enabled || world_terrain_los_clear(w, s->x[a], s->y[a], 1.65f,
                                                                       s->x[ldr], s->y[ldr], 2.0f)) {
                        near_leader = 1;
                        break;
                    }
                } else if (s->role[ldr] == ROLE_KING && ld2 <= r_king_aura2) {
                    near_king_cmd = 1;
                }
            }
        }
        if (w->combat_enabled) {
            /* Combat bravery: winning or unengaged troops steady/recover; overwhelmed or collapsing lines break */
            const Mob *ma_mor = (a < w->map_cap) ? mob_ptr_c(w, w->agent_mob[a]) : NULL;
            if (nb_enemy == 0) {
                dp -= 0.24f;
                if (nb_routing >= 4 && nb_routing > nb_ally) {
                    dp += 0.28f * (1.0f - p);
                }
            } else {
                if (nb_enemy > nb_ally + 3) {
                    float ov = fminf(1.0f, (float)(nb_enemy - nb_ally - 3) / 6.0f);
                    dp += 0.10f * ov;
                } else if (nb_ally >= nb_enemy + 1) {
                    dp -= 0.06f;
                }
                if (nb_routing >= 2 || (nb_routing >= 1 && nb_enemy > nb_ally + 1)) {
                    float r_frac = fminf(1.0f, (float)nb_routing / (float)(nb_ally + nb_routing + 2));
                    dp += 0.55f * r_frac * (1.0f - p);
                }
                if (nb_high > 0 && nb_enemy > nb_ally) {
                    dp += 0.16f * (nb_max - p);
                }
            }
            if (ma_mor && ma_mor->initial_n >= 10 && nb_enemy > 0) {
                float alive_frac = (float)ma_mor->centroid_n / (float)ma_mor->initial_n;
                if (alive_frac < 0.55f) {
                    dp += 0.22f * ((0.55f - alive_frac) / 0.55f);
                }
            }
            if (nb_steady >= 3 && nb_routing == 0) dp -= 0.04f;
            if (near_leader) dp -= 0.12f;
            else if (near_king_cmd) dp -= 0.03f;
            /* Mild army-wide morale recovery penalty when King abandons the battle line (>22m away) */
            if (s->role[a] != ROLE_KING && (s->faction[a] == 1 || s->faction[a] == 2) &&
                w->king_abandoned[s->faction[a]]) {
                if (dp < 0.0f) dp *= 0.65f;
                if (nb_enemy > 0) dp += 0.030f;
            }
            if (dp > 0.0f && ma_mor && ma_mor->mode == MODE_FORMATION) {
                if (ma_mor->form_shape == FORM_RING) dp *= 0.65f; /* last-stand shield circle steadiness */
                if (ma_mor->doctrine == DRILL_BRACE) dp *= 0.65f; /* locked shield-wall steadiness vs shock */
                if (ma_mor->doctrine == DRILL_YIELD) dp *= 0.75f; /* disciplined elastic yield */
            }
            if (s->role[a] == ROLE_LEADER) dp = (dp > 0.0f) ? dp * 0.25f : dp - 0.16f;
            if (s->role[a] == ROLE_KING) dp = -0.30f;
        } else {
            if (nb_routing > 0) dp += 0.95f * fminf(1.0f, (float)nb_routing * 0.28f) * (1.0f - p);
            if (nb_high > 0) dp += 0.55f * (nb_max - p);
            else if (sm < 0.05f && pr < pr_thresh) dp -= 0.08f;
        }

        p += dp * dt_m;
        if (p < 0.0f) p = 0.0f;
        if (p > 1.0f) p = 1.0f;
        s->panic[a] = p;

        /* Morale break & rally transitions in combat mode */
        if (w->combat_enabled && s->role[a] != ROLE_KING) {
            int king_lost = (w->king_captured_faction != 0 && s->faction[a] == (uint8_t)w->king_captured_faction);
            float break_p = (s->role[a] == ROLE_LEADER) ? 0.96f : 0.86f;
            int can_break = king_lost || (nb_enemy > 0) || (nb_routing >= 4 && nb_routing > nb_ally);
            const Mob *ma_gate = (a < w->map_cap) ? mob_ptr_c(w, w->agent_mob[a]) : NULL;
            int unit_depleted = (ma_gate && ma_gate->initial_n >= 10 &&
                                 (float)ma_gate->centroid_n < 0.55f * (float)ma_gate->initial_n);
            int decap_shock = (ma_gate && ma_gate->leader_shock_timer > 0.0f);
            /* Cohesion gate: prevent lone routs inside dense steady friendly blocks unless
               unit is heavily depleted, under active leader-decapitation shock, or chain-routing */
            int cohesion_hold = (!king_lost && !unit_depleted && !decap_shock &&
                                 nb_steady >= 5 && nb_steady >= nb_enemy * 2 && nb_routing < 3);
            if (s->state[a] == AGENT_ACTIVE && ((p >= break_p && can_break && !cohesion_hold) || king_lost)) {
                s->state[a] = AGENT_ROUTING;
            } else if (s->state[a] == AGENT_ROUTING && !king_lost && nb_enemy == 0 &&
                       (p < 0.45f || (near_leader && p < 0.62f))) {
                rally_agent_to_mob(w, a);
            }
        }
    }
}

void world_enable_combat(World *w, int enabled) {
    if (w) w->combat_enabled = enabled ? 1 : 0;
}

int world_combat_enabled(const World *w) {
    return w ? w->combat_enabled : 0;
}

void mob_set_faction(World *w, MobId id, uint8_t faction) {
    Mob *m = mob_ptr(w, id);
    if (!m) return;
    m->faction = faction;
    Swarm *s = w->swarm;
    for (size_t a = 0; a < s->count && a < w->map_cap; ++a) {
        if (w->agent_mob[a] == id) s->faction[a] = faction;
    }
}

void mob_set_retreat(World *w, MobId id, Vec2 pt) {
    Mob *m = mob_ptr(w, id);
    if (!m) return;
    m->has_retreat = 1;
    m->retreat_x = pt.x;
    m->retreat_y = pt.y;
}

void mob_set_formation(World *w, MobId id, Vec2 anchor, float facing_rad, int cols, float spacing_m) {
    Mob *m = mob_ptr(w, id);
    if (!m) return;
    int new_cols = cols > 0 ? cols : 0;
    if (m->mode != MODE_FORMATION || m->form_cols != new_cols ||
        m->form_frontage_m > 0.0f || m->form_target_ranks > 0) {
        m->form_dirty = 1;
    }
    m->mode = MODE_FORMATION;
    m->form_x = anchor.x;
    m->form_y = anchor.y;
    m->form_theta = facing_rad;
    m->form_cols = new_cols;
    m->form_frontage_m = 0.0f;
    m->form_target_ranks = 0;
    m->form_spacing_m = spacing_m > 0.35f ? spacing_m : 0.75f;
}

void mob_set_formation_auto(World *w, MobId id, Vec2 anchor, float facing_rad,
                            int shape, float frontage_m, int target_ranks, float spacing_m) {
    Mob *m = mob_ptr(w, id);
    if (!m) return;
    if (m->mode != MODE_FORMATION || m->form_shape != shape ||
        fabsf(m->form_frontage_m - frontage_m) > 0.05f ||
        m->form_target_ranks != target_ranks) {
        m->form_dirty = 1;
    }
    m->mode = MODE_FORMATION;
    m->form_x = anchor.x;
    m->form_y = anchor.y;
    m->form_theta = facing_rad;
    m->form_shape = shape;
    m->form_cols = 0;
    m->form_frontage_m = frontage_m > 0.0f ? frontage_m : 0.0f;
    m->form_target_ranks = target_ranks > 0 ? target_ranks : 0;
    m->form_spacing_m = spacing_m > 0.35f ? spacing_m : 0.75f;
}

int mob_formation_info(const World *w, MobId id, Vec2 *anchor, float *facing_rad,
                       int *shape, float *frontage_m, int *target_ranks, float *spacing_m) {
    const Mob *m = mob_ptr_c(w, id);
    if (!m) return 0;
    if (anchor) *anchor = vec2(m->form_x, m->form_y);
    if (facing_rad) *facing_rad = m->form_theta;
    if (shape) *shape = m->form_shape;
    if (frontage_m) *frontage_m = m->form_frontage_m;
    if (target_ranks) *target_ranks = m->form_target_ranks;
    if (spacing_m) *spacing_m = m->form_spacing_m;
    return (m->mode == MODE_FORMATION) ? 1 : 0;
}

void mob_set_formation_shape(World *w, MobId id, int shape, int anchor_agent, float offset_m) {
    Mob *m = mob_ptr(w, id);
    if (!m) return;
    if (m->form_shape != shape) m->form_dirty = 1;
    m->form_shape = shape;
    m->form_anchor_agent = anchor_agent;
    m->form_offset_m = offset_m;
}

int mob_formation_shape(const World *w, MobId id) {
    const Mob *m = mob_ptr_c(w, id);
    return m ? m->form_shape : FORM_LINE;
}

void mob_set_formation_flex(World *w, MobId id, float max_yield_m) {
    Mob *m = mob_ptr(w, id);
    if (!m) return;
    m->form_flex_m = max_yield_m > 0.0f ? max_yield_m : 0.0f;
    memset(m->form_col_yield, 0, sizeof(m->form_col_yield));
}

void mob_set_tactical_ai(World *w, MobId id, int ai_mode) {
    Mob *m = mob_ptr(w, id);
    if (!m) return;
    m->ai_mode = ai_mode;
}

int mob_tactical_ai(const World *w, MobId id) {
    const Mob *m = mob_ptr_c(w, id);
    return m ? m->ai_mode : AI_NONE;
}

void mob_set_doctrine(World *w, MobId id, int doctrine) {
    Mob *m = mob_ptr(w, id);
    if (!m) return;
    if (m->doctrine != doctrine) {
        m->doctrine = doctrine;
        m->rot_timer = 0.0f;
        m->rot_window = 0.0f;
    }
}

int mob_doctrine(const World *w, MobId id) {
    const Mob *m = mob_ptr_c(w, id);
    return m ? m->doctrine : DRILL_NONE;
}

uint32_t mob_rotation_count(const World *w, MobId id) {
    const Mob *m = mob_ptr_c(w, id);
    return m ? m->rot_count : 0u;
}

void mob_set_unit_type(World *w, MobId id, uint8_t unit_type) {
    Mob *m = mob_ptr(w, id);
    if (!m) return;
    m->unit_type = unit_type;
    Swarm *s = w->swarm;
    float S = w->px_per_meter > 0.1f ? w->px_per_meter : 25.0f;
    for (size_t a = 0; a < s->count && a < w->map_cap; ++a) {
        if (w->agent_mob[a] != id) continue;
        s->unit_type[a] = unit_type;
        if (unit_type == UNIT_CAVALRY) {
            if (s->mass[a] < 350.0f) s->mass[a] = 480.0f + world_randf(w) * 60.0f;
            if (s->r[a] < 0.35f * S) s->r[a] = 0.35f * S;
            if (s->v0[a] <= 0.0f || s->v0[a] > 4.0f * S) s->v0[a] = (3.30f + world_randf(w) * 0.35f) * S;
            if (s->role[a] == ROLE_SOLDIER && s->hp[a] < 190.0f) s->hp[a] = 190.0f;
            s->ammo[a] = 0;
        } else if (unit_type == UNIT_ARCHER) {
            if (s->mass[a] < 50.0f) s->mass[a] = 70.0f + world_randf(w) * 10.0f;
            if (s->v0[a] <= 0.0f) s->v0[a] = (1.50f + world_randf(w) * 0.12f) * S;
            if (s->role[a] == ROLE_SOLDIER) s->hp[a] = 105.0f;
            s->ammo[a] = 36;
        } else if (unit_type == UNIT_INFANTRY) {
            if (s->mass[a] < 50.0f) s->mass[a] = 85.0f + world_randf(w) * 10.0f;
            if (s->role[a] == ROLE_SOLDIER && s->hp[a] < 165.0f) s->hp[a] = 165.0f;
            s->ammo[a] = 0;
        }
    }
}

int mob_ammo_remaining(const World *w, MobId id) {
    const Mob *m = mob_ptr_c(w, id);
    if (!m || !w || !w->swarm) return 0;
    const Swarm *s = w->swarm;
    int total = 0;
    for (size_t a = 0; a < s->count && a < w->map_cap; ++a) {
        if (w->agent_mob[a] == id && s->state[a] == AGENT_ACTIVE && s->ammo[a] > 0) {
            total += (int)s->ammo[a];
        }
    }
    return total;
}

void mob_set_target_king(World *w, MobId id, uint8_t enemy_faction) {
    Mob *m = mob_ptr(w, id);
    if (!m) return;
    m->target_king_faction = enemy_faction;
}

void mob_set_target_mob(World *w, MobId id, MobId target_mob) {
    Mob *m = mob_ptr(w, id);
    if (!m) return;
    if (target_mob == id) target_mob = MOB_NONE;
    m->target_mob = target_mob;
}

MobId mob_target_mob(const World *w, MobId id) {
    const Mob *m = mob_ptr_c(w, id);
    return m ? m->target_mob : MOB_NONE;
}

void mob_set_ai_last_plan(World *w, MobId id, int play_type, MobId target_mob, int turn) {
    Mob *m = mob_ptr(w, id);
    if (!m) return;
    if (target_mob == id) target_mob = MOB_NONE;
    m->ai_last_play = play_type;
    m->ai_last_target = target_mob;
    m->ai_last_turn = turn;
}

void mob_get_ai_last_plan(const World *w, MobId id, int *out_play_type, MobId *out_target_mob, int *out_turn) {
    const Mob *m = mob_ptr_c(w, id);
    if (out_play_type)  *out_play_type  = m ? m->ai_last_play : 0;
    if (out_target_mob) *out_target_mob = m ? m->ai_last_target : MOB_NONE;
    if (out_turn)       *out_turn       = m ? m->ai_last_turn : -1;
}

int world_set_agent_role(World *w, size_t agent, uint8_t role, float hp, float mass, float radius) {
    if (!w || !w->swarm || agent >= w->swarm->count) return 0;
    Swarm *s = w->swarm;
    s->role[agent] = role;
    if (hp > 0.0f) s->hp[agent] = hp;
    if (mass > 0.0f) s->mass[agent] = mass;
    if (radius > 0.0f) s->r[agent] = radius;
    return 1;
}

int world_king_agent(const World *w, uint8_t faction) {
    if (!w || !w->swarm) return -1;
    const Swarm *s = w->swarm;
    for (size_t a = 0; a < s->count; ++a) {
        if (s->faction[a] == faction && s->role[a] == ROLE_KING) return (int)a;
    }
    return -1;
}

float world_king_capture(const World *w, uint8_t faction) {
    int k = world_king_agent(w, faction);
    if (k < 0) return 0.0f;
    return w->swarm->capture[(size_t)k];
}

int world_king_captured(const World *w, uint8_t faction) {
    int k = world_king_agent(w, faction);
    if (k < 0) return 0;
    return w->swarm->state[(size_t)k] == AGENT_CAPTURED;
}

int world_king_isolated(const World *w, uint8_t faction) {
    if (!w || faction < 1 || faction > 2) return 0;
    return w->king_isolated[faction] ? 1 : 0;
}

int world_king_pinned(const World *w, uint8_t faction) {
    if (!w || faction < 1 || faction > 2) return 0;
    return (int)w->king_pinned[faction];
}

int world_king_abandoned(const World *w, uint8_t faction) {
    if (!w || faction < 1 || faction > 2) return 0;
    return w->king_abandoned[faction] ? 1 : 0;
}

int world_leaders_alive(const World *w, uint8_t faction) {
    if (!w || !w->swarm) return 0;
    const Swarm *s = w->swarm;
    int n = 0;
    for (size_t a = 0; a < s->count; ++a) {
        if (s->faction[a] == faction && s->role[a] == ROLE_LEADER && s->state[a] == AGENT_ACTIVE) n++;
    }
    return n;
}

void world_faction_stats(const World *w, uint8_t faction, int *active, int *routing, int *dead) {
    int ac = 0, rt = 0, dd = 0;
    if (w && w->swarm) {
        const Swarm *s = w->swarm;
        for (size_t a = 0; a < s->count; ++a) {
            if (s->faction[a] != faction) continue;
            if (s->state[a] == AGENT_DEAD) dd++;
            else if (s->state[a] == AGENT_ROUTING || s->state[a] == AGENT_CAPTURED) rt++;
            else ac++;
        }
    }
    if (active) *active = ac;
    if (routing) *routing = rt;
    if (dead) *dead = dd;
}

int world_arrow_count(const World *w) {
    return w ? w->arrow_count : 0;
}

int world_arrow_info(const World *w, int idx, float *x0, float *y0, float *x1, float *y1,
                     float *progress, uint8_t *faction) {
    if (!w || idx < 0 || idx >= w->arrow_count) return 0;
    const ArrowTrace *at = &w->arrows[idx];
    if (x0) *x0 = at->x0;
    if (y0) *y0 = at->y0;
    if (x1) *x1 = at->x1;
    if (y1) *y1 = at->y1;
    if (progress) {
        float dur = at->duration > 1e-4f ? at->duration : 0.35f;
        float p = 1.0f - (at->ttl / dur);
        if (p < 0.0f) p = 0.0f;
        if (p > 1.0f) p = 1.0f;
        *progress = p;
    }
    if (faction) *faction = at->faction;
    return 1;
}

int world_mob_banner_count(const World *w) {
    if (!w || !w->combat_enabled) return 0;
    int cnt = 0;
    for (int i = 0; i < MOB_MAX; ++i) {
        if (w->mobs[i].alive && w->mobs[i].faction != 0 && w->mobs[i].centroid_n >= 12) cnt++;
    }
    return cnt;
}

int world_mob_banner_info(const World *w, int idx, float *cx, float *cy, uint8_t *faction,
                          uint8_t *unit_type, int *alive_n, int *initial_n) {
    if (!w || !w->combat_enabled || idx < 0) return 0;
    int cur = 0;
    for (int i = 0; i < MOB_MAX; ++i) {
        const Mob *m = &w->mobs[i];
        if (!m->alive || m->faction == 0 || m->centroid_n < 12) continue;
        if (cur == idx) {
            if (cx) *cx = m->centroid_x;
            if (cy) *cy = m->centroid_y;
            if (faction) *faction = m->faction;
            if (unit_type) *unit_type = m->unit_type;
            if (alive_n) *alive_n = m->centroid_n;
            if (initial_n) *initial_n = m->initial_n > 0 ? m->initial_n : m->centroid_n;
            return 1;
        }
        cur++;
    }
    return 0;
}

MobId world_mob_banner_id(const World *w, int idx) {
    if (!w || !w->combat_enabled || idx < 0) return MOB_NONE;
    int cur = 0;
    for (int i = 0; i < MOB_MAX; ++i) {
        const Mob *m = &w->mobs[i];
        if (!m->alive || m->faction == 0 || m->centroid_n < 12) continue;
        if (cur == idx) return i;
        cur++;
    }
    return MOB_NONE;
}

typedef struct {
    uint32_t agent;
    float k1;
    float k2;
} FormEntry;

static int cmp_form_k1(const void *pa, const void *pb) {
    const FormEntry *a = (const FormEntry *)pa;
    const FormEntry *b = (const FormEntry *)pb;
    if (a->k1 < b->k1) return -1;
    if (a->k1 > b->k1) return 1;
    if (a->k2 < b->k2) return -1;
    if (a->k2 > b->k2) return 1;
    return (a->agent < b->agent) ? -1 : (a->agent > b->agent ? 1 : 0);
}

static int resolve_line_cols(const Mob *m, int n, float eff_sp_m) {
    int cols;
    if (m->form_frontage_m > 0.1f) {
        cols = (int)lroundf(m->form_frontage_m / (eff_sp_m > 0.1f ? eff_sp_m : 0.75f));
    } else if (m->form_target_ranks > 0) {
        cols = (n + m->form_target_ranks - 1) / m->form_target_ranks;
    } else if (m->form_cols > 0) {
        cols = m->form_cols;
    } else {
        cols = (n + 3) / 4;
    }
    if (cols < 1) cols = 1;
    if (cols > n) cols = n;
    return cols;
}

static int square_shell_cap(int side) {
    if (side <= 1) return 1;
    return 4 * (side - 1);
}

/* Map slot index [0..count-1] evenly around a square shell of `side` slots per edge. */
static void square_shell_xy(int side, int idx, int count, float sp, float *out_lat, float *out_dep) {
    if (side <= 1 || count <= 1) {
        *out_lat = 0.0f;
        *out_dep = 0.0f;
        return;
    }
    float half = 0.5f * (float)(side - 1) * sp;
    float perim = 4.0f * (float)(side - 1);
    float u = ((float)idx / (float)count) * perim;
    float edge = (float)(side - 1);
    if (u < edge) {
        /* Front face: left -> right */
        *out_lat = -half + u * sp;
        *out_dep = half;
    } else if (u < 2.0f * edge) {
        /* Right face: front -> rear */
        *out_lat = half;
        *out_dep = half - (u - edge) * sp;
    } else if (u < 3.0f * edge) {
        /* Rear face: right -> left */
        *out_lat = half - (u - 2.0f * edge) * sp;
        *out_dep = -half;
    } else {
        /* Left face: rear -> front */
        *out_lat = -half;
        *out_dep = -half + (u - 3.0f * edge) * sp;
    }
}

static void refresh_formations(World *w) {
    if (!w->has_slot || !w->slot_x || !w->slot_y) return;
    Swarm *s = w->swarm;
    for (size_t a = 0; a < s->count && a < w->map_cap; ++a) w->has_slot[a] = 0;
    float S = w->px_per_meter > 0.1f ? w->px_per_meter : 25.0f;

    FormEntry stack_buf[2048];
    FormEntry *heap_buf = NULL;
    size_t heap_cap = 0;

    for (int id = 0; id < MOB_MAX; ++id) {
        Mob *m = &w->mobs[id];
        if (!m->alive || m->mode != MODE_FORMATION) continue;

        /* Optional live anchor agent (Leader or King) dynamically moves & wheels the formation */
        if (m->form_anchor_agent >= 0 && (size_t)m->form_anchor_agent < s->count) {
            size_t anc = (size_t)m->form_anchor_agent;
            if (s->state[anc] != AGENT_ACTIVE) {
                /* Anchor fell: if wedge was hunting an enemy King, vanguard carries on the assault */
                if (m->form_shape == FORM_WEDGE && m->target_king_faction > 0) {
                    int k = world_king_agent(w, m->target_king_faction);
                    if (k >= 0 && s->state[(size_t)k] == AGENT_ACTIVE) {
                        m->mode = MODE_GOAL;
                        m->goal_x = s->x[(size_t)k];
                        m->goal_y = s->y[(size_t)k];
                    }
                }
                continue;
            }
            if (m->form_shape == FORM_WEDGE || (m->form_shape == FORM_LINE && w->spd[anc] > 0.35f * S)) {
                float spd2 = s->vx[anc] * s->vx[anc] + s->vy[anc] * s->vy[anc];
                if (spd2 > (0.25f * S) * (0.25f * S)) {
                    float target_th = atan2f(s->vy[anc], s->vx[anc]);
                    float err = wrap_angle(target_th - m->form_theta);
                    m->form_theta = wrap_angle(m->form_theta + 0.08f * err);
                }
            }
            float fx_a = cosf(m->form_theta);
            float fy_a = sinf(m->form_theta);
            m->form_x = s->x[anc] + fx_a * (m->form_offset_m * S);
            m->form_y = s->y[anc] + fy_a * (m->form_offset_m * S);
        }

        /* Gather active members of this mob */
        int n = 0;
        for (size_t a = 0; a < s->count && a < w->map_cap; ++a) {
            if (w->agent_mob[a] == id && s->state[a] == AGENT_ACTIVE) n++;
        }
        if (n == 0) continue;

        FormEntry *buf = stack_buf;
        if ((size_t)n > 2048) {
            if ((size_t)n > heap_cap) {
                FormEntry *nb = realloc(heap_buf, sizeof(FormEntry) * (size_t)n);
                if (!nb) continue;
                heap_buf = nb;
                heap_cap = (size_t)n;
            }
            buf = heap_buf;
        }

        /* Stage 2: DRILL_SKIRMISH automatic kiting away from approaching enemy melee (with stamina & map-edge limits) */
        if (m->doctrine == DRILL_SKIRMISH && m->faction != 0 && (w->step_count % 5) == 0) {
            float tx = 0.0f, ty = 0.0f;
            int tn = 0;
            float kite_dist_m = (m->unit_type == UNIT_ARCHER) ? 12.0f : 7.5f;
            float kite_r2 = (kite_dist_m * S) * (kite_dist_m * S);
            for (size_t b = 0; b < s->count; ++b) {
                if (s->state[b] != AGENT_ACTIVE || s->faction[b] == 0 || s->faction[b] == m->faction) continue;
                /* Don't flee to opposite walls from enemy archers/skirmishers unless actually closing in melee */
                if (b < w->map_cap) {
                    const Mob *em = mob_ptr_c(w, w->agent_mob[b]);
                    if (em && (em->doctrine == DRILL_SKIRMISH || em->unit_type == UNIT_ARCHER)) {
                        float dx0 = s->x[b] - m->form_x;
                        float dy0 = s->y[b] - m->form_y;
                        if (dx0 * dx0 + dy0 * dy0 > (4.5f * S) * (4.5f * S)) continue;
                    }
                }
                float dx = s->x[b] - m->form_x;
                float dy = s->y[b] - m->form_y;
                if (dx * dx + dy * dy <= kite_r2) {
                    tx += s->x[b];
                    ty += s->y[b];
                    tn++;
                }
            }
            if (tn > 0) {
                float avg_stam = 0.0f;
                int sn = 0;
                for (size_t a = 0; a < s->count && a < w->map_cap; ++a) {
                    if (w->agent_mob[a] == id && s->state[a] == AGENT_ACTIVE) {
                        avg_stam += s->stamina[a];
                        sn++;
                    }
                }
                avg_stam = sn > 0 ? avg_stam / (float)sn : 1.0f;

                tx /= (float)tn;
                ty /= (float)tn;
                float ax = m->form_x - tx;
                float ay = m->form_y - ty;
                float alen = sqrtf(ax * ax + ay * ay);
                if (alen > 1.0e-3f) {
                    float dir_x = ax / alen;
                    float dir_y = ay / alen;
                    float edge_pad = fmaxf(44.0f, 3.8f * S);
                    int cornered = 0;
                    if (m->form_x <= edge_pad && dir_x < 0.0f) { dir_x = 0.0f; cornered = 1; }
                    if (m->form_x >= (float)WIN_WIDTH - edge_pad && dir_x > 0.0f) { dir_x = 0.0f; cornered = 1; }
                    if (m->form_y <= edge_pad && dir_y < 0.0f) { dir_y = 0.0f; cornered = 1; }
                    if (m->form_y >= (float)WIN_HEIGHT - edge_pad && dir_y > 0.0f) { dir_y = 0.0f; cornered = 1; }

                    float dt_k = 5.0f * PHYSICS_DT;
                    /* Exhausted (<0.28 stamina) or cornered skirmishers cannot kite away and must stand or break */
                    float fatigue_mult = (avg_stam < 0.28f || cornered)
                                         ? 0.0f
                                         : fmaxf(0.25f, fminf(1.0f, (avg_stam - 0.24f) / 0.56f));
                    float step_px = m->params.v0 * dt_k * 0.98f * fatigue_mult;
                    m->form_x += dir_x * step_px;
                    m->form_y += dir_y * step_px;
                    if (m->form_x < 36.0f) m->form_x = 36.0f;
                    if (m->form_x > (float)WIN_WIDTH - 36.0f) m->form_x = (float)WIN_WIDTH - 36.0f;
                    if (m->form_y < 36.0f) m->form_y = 36.0f;
                    if (m->form_y > (float)WIN_HEIGHT - 36.0f) m->form_y = (float)WIN_HEIGHT - 36.0f;
                    m->form_theta = atan2f(ty - m->form_y, tx - m->form_x);

                    /* Kiting burns stamina; being pinned at the map edge stresses morale */
                    float stam_burn = 0.032f * dt_k;
                    float corner_dp = cornered ? (0.065f * dt_k) : 0.0f;
                    for (size_t a = 0; a < s->count && a < w->map_cap; ++a) {
                        if (w->agent_mob[a] != id || s->state[a] != AGENT_ACTIVE) continue;
                        s->stamina[a] = fmaxf(0.15f, s->stamina[a] - stam_burn);
                        if (corner_dp > 0.0f) {
                            s->panic[a] = fminf(1.0f, s->panic[a] + corner_dp);
                        }
                    }
                }
            } else if (m->unit_type == UNIT_ARCHER && m->target_mob == MOB_NONE &&
                       mob_ammo_remaining(w, id) == 0) {
                /* Dry archer mob falls back behind friendly melee lines when not ordered into melee */
                float fx_sum = 0.0f, fy_sum = 0.0f;
                int fn = 0;
                for (int j = 0; j < MOB_MAX; ++j) {
                    const Mob *fm = &w->mobs[j];
                    if (!fm->alive || fm->faction != m->faction || fm->unit_type == UNIT_ARCHER ||
                        fm->centroid_n <= 0) continue;
                    fx_sum += fm->centroid_x * (float)fm->centroid_n;
                    fy_sum += fm->centroid_y * (float)fm->centroid_n;
                    fn += fm->centroid_n;
                }
                if (fn > 0) {
                    float fcx = fx_sum / (float)fn;
                    float fcy = fy_sum / (float)fn;
                    float rx_dir = m->has_retreat ? (m->retreat_x - fcx) : (m->faction == 1 ? -1.0f : 1.0f);
                    float ry_dir = m->has_retreat ? (m->retreat_y - fcy) : 0.0f;
                    float rlen = hypotf(rx_dir, ry_dir);
                    if (rlen > 1e-3f) { rx_dir /= rlen; ry_dir /= rlen; }
                    else { rx_dir = (m->faction == 1 ? -1.0f : 1.0f); ry_dir = 0.0f; }
                    float safe_x = fcx + rx_dir * (8.5f * S);
                    float safe_y = fcy + ry_dir * (8.5f * S);
                    if (safe_x < 44.0f) safe_x = 44.0f;
                    if (safe_x > (float)WIN_WIDTH - 44.0f) safe_x = (float)WIN_WIDTH - 44.0f;
                    if (safe_y < 44.0f) safe_y = 44.0f;
                    if (safe_y > (float)WIN_HEIGHT - 44.0f) safe_y = (float)WIN_HEIGHT - 44.0f;
                    float dx = safe_x - m->form_x;
                    float dy = safe_y - m->form_y;
                    float dist = hypotf(dx, dy);
                    if (dist > 2.5f * S) {
                        float step_px = fminf(dist, m->params.v0 * (5.0f * PHYSICS_DT) * 0.85f);
                        m->form_x += (dx / dist) * step_px;
                        m->form_y += (dy / dist) * step_px;
                    }
                }
            }
        }

        float fx = cosf(m->form_theta);
        float fy = sinf(m->form_theta);
        float rx = -fy; /* right vector perpendicular to facing */
        float ry = fx;
        float sp_m = m->form_spacing_m > 0.35f ? m->form_spacing_m : 0.78f;
        if (m->form_shape == FORM_SQUARE) sp_m = fminf(sp_m, 0.72f);
        else if (m->form_shape == FORM_RING) sp_m = fminf(sp_m, 0.70f);
        if (m->doctrine == DRILL_BRACE && (m->form_shape == FORM_LINE || m->form_shape == FORM_SQUARE)) {
            sp_m *= 0.82f; /* tight locked shield wall */
        }
        float sp = sp_m * S;

        if (m->form_shape == FORM_LINE || m->form_shape == FORM_SKIRMISH) {
            float eff_sp_m = (m->form_shape == FORM_SKIRMISH) ? (sp_m * 2.0f) : sp_m;
            float eff_sp = eff_sp_m * S;

            /* Check whether a full spatial assignment is needed (first form, shape change, or new agents) */
            int need_assign = m->form_dirty || m->form_active_cols <= 0;
            int idx = 0;
            for (size_t a = 0; a < s->count && a < w->map_cap; ++a) {
                if (w->agent_mob[a] != id || s->state[a] != AGENT_ACTIVE) continue;
                if (s->form_file[a] < 0 || s->form_file[a] >= m->form_active_cols || s->form_rank[a] < 0) {
                    need_assign = 1;
                }
                buf[idx].agent = (uint32_t)a;
                float dx = s->x[a] - m->form_x;
                float dy = s->y[a] - m->form_y;
                buf[idx].k1 = dx * rx + dy * ry;    /* lateral (left -> right) */
                buf[idx].k2 = -(dx * fx + dy * fy); /* depth (front -> rear) */
                idx++;
            }

            int cols;
            if (need_assign) {
                cols = resolve_line_cols(m, n, eff_sp_m);
                qsort(buf, (size_t)n, sizeof(FormEntry), cmp_form_k1);
                int base = n / cols;
                int extra = n % cols;
                int start_extra = (cols - extra) / 2; /* center partial rear rank symmetrically */
                int pos = 0;
                for (int c = 0; c < cols; ++c) {
                    int sz = base + (c >= start_extra && c < start_extra + extra ? 1 : 0);
                    /* Sort this file front-to-back by depth so soldiers walk straight into slots */
                    for (int i = 1; i < sz; ++i) {
                        FormEntry v = buf[pos + i];
                        int j = i;
                        while (j > 0 && (buf[pos + j - 1].k2 > v.k2 ||
                                         (buf[pos + j - 1].k2 == v.k2 && buf[pos + j - 1].agent > v.agent))) {
                            buf[pos + j] = buf[pos + j - 1];
                            j--;
                        }
                        buf[pos + j] = v;
                    }
                    for (int r = 0; r < sz; ++r) {
                        uint32_t a = buf[pos + r].agent;
                        s->form_file[a] = (int16_t)c;
                        s->form_rank[a] = (int16_t)r;
                    }
                    pos += sz;
                }
                m->form_active_cols = cols;
                m->form_dirty = 0;
            } else {
                /* File-preserving update (File-Closing): compact ranks within each file, no lateral shifting */
                cols = m->form_active_cols;
                for (int i = 0; i < n; ++i) {
                    uint32_t a = buf[i].agent;
                    buf[i].k1 = (float)s->form_file[a];
                    buf[i].k2 = (float)s->form_rank[a];
                }
                qsort(buf, (size_t)n, sizeof(FormEntry), cmp_form_k1);
                int new_col = 0;
                int i = 0;
                while (i < n) {
                    int cur_file = (int)s->form_file[buf[i].agent];
                    int r = 0;
                    while (i < n && (int)s->form_file[buf[i].agent] == cur_file) {
                        uint32_t a = buf[i].agent;
                        s->form_file[a] = (int16_t)new_col;
                        s->form_rank[a] = (int16_t)r;
                        r++;
                        i++;
                    }
                    new_col++;
                }
                cols = new_col > 0 ? new_col : 1;
                m->form_active_cols = cols;
            }

            /* Stage 2: Roman Rank Rotation (mutatio) — cyclic file swap when front rank tires */
            if (m->doctrine == DRILL_ROTATE_RANKS && m->form_shape == FORM_LINE) {
                m->rot_timer += PHYSICS_DT;
                if (m->rot_window > 0.0f) {
                    m->rot_window = fmaxf(0.0f, m->rot_window - PHYSICS_DT);
                }
                if ((w->step_count % 20) == 0 && m->rot_timer >= 4.0f) {
                    float eng_stam = 0.0f;
                    int eng_n = 0;
                    int max_rank = 0;
                    for (int i = 0; i < n; ++i) {
                        uint32_t a = buf[i].agent;
                        if (s->form_rank[a] == 0 && s->stamina[a] < 0.98f) {
                            eng_stam += s->stamina[a];
                            eng_n++;
                        }
                        if (s->form_rank[a] > max_rank) max_rank = s->form_rank[a];
                    }
                    float avg_eng = eng_n > 0 ? (eng_stam / (float)eng_n) : 1.0f;
                    if (max_rank >= 1 && eng_n > 0 && (avg_eng < 0.76f || m->rot_timer >= 7.0f)) {
                        /* Cyclic shift per file: rank 0 -> back, rank k -> k - 1 */
                        int i = 0;
                        while (i < n) {
                            int cf = (int)s->form_file[buf[i].agent];
                            int j = i;
                            while (j < n && (int)s->form_file[buf[j].agent] == cf) j++;
                            int flen = j - i;
                            if (flen >= 2) {
                                for (int p = i; p < j; ++p) {
                                    uint32_t a = buf[p].agent;
                                    int r = (int)s->form_rank[a];
                                    s->form_rank[a] = (int16_t)(r == 0 ? (flen - 1) : (r - 1));
                                }
                            }
                            i = j;
                        }
                        m->rot_timer = 0.0f;
                        m->rot_window = 1.30f; /* brief density dip vulnerability during swap */
                        m->rot_count++;
                    }
                }
            }

            int bins = cols < 64 ? cols : 64;
            float eff_flex = (m->doctrine == DRILL_YIELD) ? fmaxf(m->form_flex_m, 5.5f) : m->form_flex_m;
            /* Elastic Push-of-War (Cannae Yield): center bows backward under frontal pressure while flanks stay forward */
            if (m->form_shape == FORM_LINE && eff_flex > 0.05f && (w->step_count % 10) == 0) {
                float push_bin[64];
                int cnt_bin[64];
                memset(push_bin, 0, sizeof(push_bin));
                memset(cnt_bin, 0, sizeof(cnt_bin));
                for (int i = 0; i < n; ++i) {
                    uint32_t a = buf[i].agent;
                    int row = s->form_rank[a];
                    int col = s->form_file[a];
                    if (row > 2) continue;
                    int b = (col * bins) / cols;
                    if (b < 0) b = 0; else if (b >= bins) b = bins - 1;
                    float pr = w->pressure ? w->pressure[a] : 0.0f;
                    float lateral = ((float)col - 0.5f * (float)(cols - 1)) * eff_sp;
                    float nom_x = m->form_x + rx * lateral - fx * ((float)row * eff_sp * 0.92f);
                    float nom_y = m->form_y + ry * lateral - fy * ((float)row * eff_sp * 0.92f);
                    float back_m = -((s->x[a] - nom_x) * fx + (s->y[a] - nom_y) * fy) / S;
                    float signal = 0.0f;
                    if (pr > 140.0f) signal += fminf(1.8f, (pr - 140.0f) / 520.0f);
                    if (back_m > 0.20f) signal += fminf(1.4f, (back_m - 0.20f) * 0.75f);
                    push_bin[b] += signal;
                    cnt_bin[b]++;
                }
                float tmp[64];
                for (int b = 0; b < bins; ++b) {
                    float avg = cnt_bin[b] > 0 ? push_bin[b] / (float)cnt_bin[b] : 0.0f;
                    /* Center files yield more readily than anchored flanks, creating a visible Cannae U-pocket */
                    float edge_frac = bins > 2 ? fabsf(((float)b / (float)(bins - 1)) * 2.0f - 1.0f) : 0.0f;
                    float col_cap = eff_flex * (1.0f - 0.65f * edge_frac * edge_frac);
                    float yv = m->form_col_yield[b];
                    if (avg > 0.10f) yv += 0.55f * avg * 0.10f;
                    else yv -= 0.12f * 0.10f;
                    if (yv < 0.0f) yv = 0.0f;
                    if (yv > col_cap) yv = col_cap;
                    tmp[b] = yv;
                }
                for (int b = 0; b < bins; ++b) {
                    float l = b > 0 ? tmp[b - 1] : tmp[b];
                    float r = b + 1 < bins ? tmp[b + 1] : tmp[b];
                    m->form_col_yield[b] = 0.20f * l + 0.60f * tmp[b] + 0.20f * r;
                }
            }

            for (int i = 0; i < n; ++i) {
                uint32_t a = buf[i].agent;
                int col = s->form_file[a];
                int row = s->form_rank[a];
                int b = (col * bins) / cols;
                if (b < 0) b = 0; else if (b >= bins) b = bins - 1;
                float yield_px = (m->form_shape == FORM_LINE && eff_flex > 0.05f)
                                 ? m->form_col_yield[b] * S : 0.0f;
                float stagger = (m->form_shape == FORM_SKIRMISH && (row & 1)) ? (0.5f * eff_sp) : 0.0f;
                float lateral = ((float)col - 0.5f * (float)(cols - 1)) * eff_sp + stagger;
                float depth = -(float)row * eff_sp * 0.92f - yield_px;
                w->slot_x[a] = m->form_x + rx * lateral + fx * depth;
                w->slot_y[a] = m->form_y + ry * lateral + fy * depth;
                w->has_slot[a] = 1;
            }
        } else if (m->form_shape == FORM_WEDGE) {
            /* Arbitrary-N symmetric triangular spearhead (1, 3, 5, ...), leader at apex */
            int need_assign = m->form_dirty;
            int idx = 0;
            for (size_t a = 0; a < s->count && a < w->map_cap; ++a) {
                if (w->agent_mob[a] != id || s->state[a] != AGENT_ACTIVE) continue;
                if (s->form_rank[a] < 0) need_assign = 1;
                buf[idx].agent = (uint32_t)a;
                if (need_assign) {
                    float dx = s->x[a] - m->form_x;
                    float dy = s->y[a] - m->form_y;
                    float dep = -(dx * fx + dy * fy);
                    if (s->role[a] == ROLE_LEADER || s->role[a] == ROLE_KING) dep -= 1.0e5f;
                    buf[idx].k1 = dep;
                    buf[idx].k2 = dx * rx + dy * ry;
                } else {
                    buf[idx].k1 = (float)s->form_rank[a];
                    buf[idx].k2 = (float)s->form_file[a];
                }
                idx++;
            }
            qsort(buf, (size_t)n, sizeof(FormEntry), cmp_form_k1);
            int max_w = m->form_cols > 0 ? m->form_cols : n;
            int row = 0;
            int placed = 0;
            int dep_off = (m->form_anchor_agent >= 0) ? 1 : 0;
            while (placed < n) {
                int row_cap = (m->form_anchor_agent >= 0) ? (2 + 2 * row) : (1 + 2 * row);
                if (row_cap > max_w) row_cap = max_w;
                int actual = n - placed;
                if (actual > row_cap) actual = row_cap;
                /* Sort this row laterally if freshly assigned */
                if (need_assign && actual > 1) {
                    for (int i = 1; i < actual; ++i) {
                        FormEntry v = buf[placed + i];
                        int j = i;
                        while (j > 0 && buf[placed + j - 1].k2 > v.k2) {
                            buf[placed + j] = buf[placed + j - 1];
                            j--;
                        }
                        buf[placed + j] = v;
                    }
                }
                for (int c = 0; c < actual; ++c) {
                    uint32_t a = buf[placed + c].agent;
                    s->form_rank[a] = (int16_t)row;
                    s->form_file[a] = (int16_t)c;
                    float lateral = ((float)c - 0.5f * (float)(actual - 1)) * sp * 0.95f;
                    float depth = -(float)(row + dep_off) * sp * 0.88f;
                    w->slot_x[a] = m->form_x + rx * lateral + fx * depth;
                    w->slot_y[a] = m->form_y + ry * lateral + fy * depth;
                    w->has_slot[a] = 1;
                }
                placed += actual;
                row++;
            }
            m->form_dirty = 0;
        } else if (m->form_shape == FORM_RING) {
            /* Arbitrary-N concentric multi-ring surrounding anchor */
            int need_assign = m->form_dirty;
            int idx = 0;
            for (size_t a = 0; a < s->count && a < w->map_cap; ++a) {
                if (w->agent_mob[a] != id || s->state[a] != AGENT_ACTIVE) continue;
                if (s->form_rank[a] < 0) need_assign = 1;
                buf[idx].agent = (uint32_t)a;
                if (need_assign) {
                    float dx = s->x[a] - m->form_x;
                    float dy = s->y[a] - m->form_y;
                    buf[idx].k1 = atan2f(dy, dx);
                    buf[idx].k2 = dx * dx + dy * dy;
                } else {
                    buf[idx].k1 = (float)s->form_rank[a];
                    buf[idx].k2 = (float)s->form_file[a];
                }
                idx++;
            }
            qsort(buf, (size_t)n, sizeof(FormEntry), cmp_form_k1);
            m->form_dirty = 0;
            float base_r_m = (m->form_anchor_agent >= 0) ? 1.25f : 0.85f;
            int placed = 0;
            int ring = 0;
            while (placed < n) {
                float rad_m = base_r_m + (float)ring * sp_m;
                int cap = (int)floorf((2.0f * 3.14159265f * rad_m) / sp_m);
                if (cap < 6) cap = 6;
                int cnt = n - placed;
                if (cnt > cap) cnt = cap;
                float phase = (ring & 1) ? 0.5f : 0.0f;
                for (int j = 0; j < cnt; ++j) {
                    uint32_t a = buf[placed + j].agent;
                    float ang = (2.0f * 3.14159265f * ((float)j + phase)) / (float)cnt;
                    s->form_rank[a] = (int16_t)ring;
                    s->form_file[a] = (int16_t)j;
                    w->slot_x[a] = m->form_x + cosf(ang) * rad_m * S;
                    w->slot_y[a] = m->form_y + sinf(ang) * rad_m * S;
                    w->has_slot[a] = 1;
                }
                placed += cnt;
                ring++;
            }
        } else if (m->form_shape == FORM_SQUARE) {
            /* Arbitrary-N perimeter-first hollow anti-cavalry square */
            int need_assign = m->form_dirty;
            int idx = 0;
            for (size_t a = 0; a < s->count && a < w->map_cap; ++a) {
                if (w->agent_mob[a] != id || s->state[a] != AGENT_ACTIVE) continue;
                if (s->form_rank[a] < 0) need_assign = 1;
                buf[idx].agent = (uint32_t)a;
                if (need_assign) {
                    float dx = s->x[a] - m->form_x;
                    float dy = s->y[a] - m->form_y;
                    buf[idx].k1 = atan2f(dy, dx);
                    buf[idx].k2 = -(dx * dx + dy * dy); /* outer soldiers take outer shell first */
                } else {
                    buf[idx].k1 = (float)s->form_rank[a];
                    buf[idx].k2 = (float)s->form_file[a];
                }
                idx++;
            }
            qsort(buf, (size_t)n, sizeof(FormEntry), cmp_form_k1);
            m->form_dirty = 0;
            int depth = m->form_target_ranks > 0 ? m->form_target_ranks : 3;
            if (n < 16 && depth > 1) depth = 1;
            else if (n < 36 && depth > 2) depth = 2;
            int outer_side = (n >= 24) ? (2 * depth + 1) : 2;
            for (;;) {
                int cap = 0;
                for (int k = 0; k < depth; ++k) {
                    int sk = outer_side - 2 * k;
                    if (sk >= 1) cap += square_shell_cap(sk);
                }
                if (cap >= n) break;
                outer_side++;
            }
            int placed = 0;
            for (int k = 0; k < depth && placed < n; ++k) {
                int sk = outer_side - 2 * k;
                if (sk < 1) sk = 1;
                int cap = square_shell_cap(sk);
                int cnt = n - placed;
                if (cnt > cap) cnt = cap;
                for (int j = 0; j < cnt; ++j) {
                    uint32_t a = buf[placed + j].agent;
                    float lat = 0.0f, dep = 0.0f;
                    square_shell_xy(sk, j, cnt, sp, &lat, &dep);
                    s->form_rank[a] = (int16_t)k;
                    s->form_file[a] = (int16_t)j;
                    w->slot_x[a] = m->form_x + rx * lat + fx * dep;
                    w->slot_y[a] = m->form_y + ry * lat + fy * dep;
                    w->has_slot[a] = 1;
                }
                placed += cnt;
            }
        }
    }

    free(heap_buf);
}

static void compute_formation_extents(const World *w, MobId id, int shape,
                                      float frontage_m, int target_ranks, float spacing_m,
                                      int enforce_min_snap_sp,
                                      float *out_lat_min, float *out_lat_max,
                                      float *out_dep_min, float *out_dep_max,
                                      float *out_max_r) {
    float S = (w && w->px_per_meter > 0.1f) ? w->px_per_meter : 18.0f;
    int n = 0;
    int anchor_agent = -1;
    int form_cols = 0;
    int doctrine = DRILL_NONE;
    float max_r = 2.5f;
    if (mob_ok(w, id)) {
        const Mob *m = &w->mobs[id];
        anchor_agent = m->form_anchor_agent;
        form_cols = m->form_cols;
        doctrine = m->doctrine;
        const Swarm *s = w->swarm;
        if (s) {
            for (size_t a = 0; a < s->count && a < w->map_cap; ++a) {
                if (w->agent_mob[a] == id && s->state[a] == AGENT_ACTIVE) {
                    if (s->r[a] > max_r) max_r = s->r[a];
                    n++;
                }
            }
            if (n == 0) {
                for (size_t a = 0; a < s->count && a < w->map_cap; ++a) {
                    if (w->agent_mob[a] == id && s->state[a] != AGENT_DEAD) {
                        if (s->r[a] > max_r) max_r = s->r[a];
                        n++;
                    }
                }
            }
        }
    }
    if (n <= 0) n = 1;

    float sp_m = spacing_m > 0.35f ? spacing_m : 0.78f;
    if (shape == FORM_SQUARE) sp_m = fminf(sp_m, 0.72f);
    else if (shape == FORM_RING) sp_m = fminf(sp_m, 0.70f);
    if (doctrine == DRILL_BRACE && (shape == FORM_LINE || shape == FORM_SQUARE)) {
        sp_m *= 0.82f;
    }
    if (enforce_min_snap_sp) {
        float min_sp_m = (max_r > 0.0f) ? ((2.08f * max_r) / S) : 0.45f;
        if (sp_m < min_sp_m) sp_m = min_sp_m;
    }
    float sp = sp_m * S;

    float lat_min = 0.0f, lat_max = 0.0f, dep_min = 0.0f, dep_max = 0.0f;
    if (shape == FORM_LINE || shape == FORM_SKIRMISH) {
        float eff_sp_m = (shape == FORM_SKIRMISH) ? (sp_m * 2.0f) : sp_m;
        float eff_sp = eff_sp_m * S;
        int cols;
        if (frontage_m > 0.1f) {
            cols = (int)lroundf(frontage_m / (eff_sp_m > 0.1f ? eff_sp_m : 0.75f));
        } else if (target_ranks > 0) {
            cols = (n + target_ranks - 1) / target_ranks;
        } else if (form_cols > 0) {
            cols = form_cols;
        } else {
            cols = (n + 3) / 4;
        }
        if (cols < 1) cols = 1;
        if (cols > n) cols = n;
        int rows = (n + cols - 1) / cols;
        float half_w = 0.5f * (float)(cols - 1) * eff_sp;
        float stag = (shape == FORM_SKIRMISH && rows > 1) ? (0.5f * eff_sp) : 0.0f;
        lat_min = -half_w;
        lat_max = half_w + stag;
        dep_max = 0.0f;
        dep_min = -(float)(rows > 1 ? (rows - 1) : 0) * eff_sp * 0.92f;
    } else if (shape == FORM_WEDGE) {
        int max_w = form_cols > 0 ? form_cols : n;
        int row = 0, placed = 0, widest = 1;
        int dep_off = (anchor_agent >= 0) ? 1 : 0;
        while (placed < n) {
            int row_cap = (anchor_agent >= 0) ? (2 + 2 * row) : (1 + 2 * row);
            if (row_cap > max_w) row_cap = max_w;
            int actual = n - placed;
            if (actual > row_cap) actual = row_cap;
            if (actual > widest) widest = actual;
            placed += actual;
            row++;
        }
        float half_w = 0.5f * (float)(widest - 1) * sp * 0.95f;
        lat_min = -half_w;
        lat_max = half_w;
        dep_max = 0.0f;
        dep_min = -(float)((row > 0 ? (row - 1) : 0) + dep_off) * sp * 0.88f;
    } else if (shape == FORM_RING) {
        float base_r_m = (anchor_agent >= 0) ? 1.25f : 0.85f;
        int placed = 0, ring = 0;
        float max_r_m = base_r_m;
        while (placed < n) {
            float rad_m = base_r_m + (float)ring * sp_m;
            int cap = (int)floorf((2.0f * 3.14159265f * rad_m) / sp_m);
            if (cap < 6) cap = 6;
            max_r_m = rad_m;
            placed += cap;
            ring++;
        }
        float rp = max_r_m * S;
        lat_min = -rp; lat_max = rp;
        dep_min = -rp; dep_max = rp;
    } else if (shape == FORM_SQUARE) {
        int depth = target_ranks > 0 ? target_ranks : 3;
        if (n < 16 && depth > 1) depth = 1;
        else if (n < 36 && depth > 2) depth = 2;
        int outer_side = (n >= 24) ? (2 * depth + 1) : 2;
        for (;;) {
            int cap = 0;
            for (int k = 0; k < depth; ++k) {
                int sk = outer_side - 2 * k;
                if (sk >= 1) cap += square_shell_cap(sk);
            }
            if (cap >= n) break;
            outer_side++;
        }
        float half = 0.5f * (float)(outer_side - 1) * sp;
        lat_min = -half; lat_max = half;
        dep_min = -half; dep_max = half;
    }

    if (out_lat_min) *out_lat_min = lat_min;
    if (out_lat_max) *out_lat_max = lat_max;
    if (out_dep_min) *out_dep_min = dep_min;
    if (out_dep_max) *out_dep_max = dep_max;
    if (out_max_r)   *out_max_r   = max_r;
}

static void rotate_extents_aabb(float facing_rad,
                                float lat_min, float lat_max,
                                float dep_min, float dep_max,
                                float pad_px,
                                float *out_dx_min, float *out_dx_max,
                                float *out_dy_min, float *out_dy_max) {
    float fx = cosf(facing_rad);
    float fy = sinf(facing_rad);
    float rx = -fy;
    float ry = fx;
    const float lats[2] = {lat_min - pad_px, lat_max + pad_px};
    const float deps[2] = {dep_min - pad_px, dep_max + pad_px};
    float dx_min = 1e9f, dx_max = -1e9f, dy_min = 1e9f, dy_max = -1e9f;
    for (int il = 0; il < 2; ++il) {
        for (int idp = 0; idp < 2; ++idp) {
            float dx = rx * lats[il] + fx * deps[idp];
            float dy = ry * lats[il] + fy * deps[idp];
            if (dx < dx_min) dx_min = dx;
            if (dx > dx_max) dx_max = dx;
            if (dy < dy_min) dy_min = dy;
            if (dy > dy_max) dy_max = dy;
        }
    }
    *out_dx_min = dx_min;
    *out_dx_max = dx_max;
    *out_dy_min = dy_min;
    *out_dy_max = dy_max;
}

/* Exact Liang-Barsky segment-vs-AABB intersection test in 2D */
static int seg_hits_aabb(float x0, float y0, float x1, float y1,
                         float minx, float maxx, float miny, float maxy) {
    float dx = x1 - x0;
    float dy = y1 - y0;
    float t0 = 0.0f, t1 = 1.0f;
    const float p[4] = {-dx, dx, -dy, dy};
    const float q[4] = {x0 - minx, maxx - x0, y0 - miny, maxy - y0};
    for (int i = 0; i < 4; ++i) {
        if (fabsf(p[i]) < 1.0e-8f) {
            if (q[i] < 0.0f) return 0;
        } else {
            float r = q[i] / p[i];
            if (p[i] < 0.0f) {
                if (r > t1) return 0;
                if (r > t0) t0 = r;
            } else {
                if (r < t0) return 0;
                if (r < t1) t1 = r;
            }
        }
    }
    return t0 <= t1;
}

static int formation_obb_hits_obstacle(const World *w, Vec2 anchor, float facing_rad,
                                       float lat_min, float lat_max, float dep_min, float dep_max,
                                       float wall_pad_px) {
    if (!w) return 0;
    const Walls *walls = w->walls;
    float fx = cosf(facing_rad);
    float fy = sinf(facing_rad);
    float rx = -fy;
    float ry = fx;
    float umin = lat_min - wall_pad_px;
    float umax = lat_max + wall_pad_px;
    float vmin = dep_min - wall_pad_px;
    float vmax = dep_max + wall_pad_px;
    if (walls && walls->count > 0) {
        for (size_t i = 0; i < walls->count; ++i) {
            float ax1 = walls->x1[i] - anchor.x;
            float ay1 = walls->y1[i] - anchor.y;
            float ax2 = walls->x2[i] - anchor.x;
            float ay2 = walls->y2[i] - anchor.y;
            float u1 = ax1 * rx + ay1 * ry;
            float v1 = ax1 * fx + ay1 * fy;
            float u2 = ax2 * rx + ay2 * ry;
            float v2 = ax2 * fx + ay2 * fy;
            if (seg_hits_aabb(u1, v1, u2, v2, umin, umax, vmin, vmax)) return 1;
        }
    }
    if (w->castle_tower_count > 0) {
        for (int ti = 0; ti < w->castle_tower_count; ++ti) {
            const WorldCastleTower *tw = &w->castle_towers[ti];
            float dx = tw->x - anchor.x;
            float dy = tw->y - anchor.y;
            float u = dx * rx + dy * ry;
            float v = dx * fx + dy * fy;
            float r = tw->radius + wall_pad_px * 0.5f;
            float cu = fmaxf(umin, fminf(umax, u));
            float cv = fmaxf(vmin, fminf(vmax, v));
            float du = u - cu, dv = v - cv;
            if (du * du + dv * dv < r * r) return 1;
        }
    }
    if (w->has_water && w->water_depth) {
        /* Sample a 3x3 grid across the formation OBB for deep water */
        for (int iu = 0; iu <= 2; ++iu) {
            float u = lat_min + (lat_max - lat_min) * (0.5f * (float)iu);
            for (int iv = 0; iv <= 2; ++iv) {
                float v = dep_min + (dep_max - dep_min) * (0.5f * (float)iv);
                float px = anchor.x + rx * u + fx * v;
                float py = anchor.y + ry * u + fy * v;
                if (world_water_depth_at(w, px, py) >= WATER_DEEP_M * 0.85f) return 1;
            }
        }
    }
    return 0;
}

static Vec2 find_wall_clear_anchor(const World *w, Vec2 anchor, float facing_rad,
                                   float lat_min, float lat_max, float dep_min, float dep_max,
                                   float x_lo, float x_hi, float y_lo, float y_hi,
                                   float wall_pad_px, float min_pad_px) {
    if (!w) return anchor;
    int any_obs = (w->walls && w->walls->count > 0) || w->castle_tower_count > 0 || w->has_water;
    if (!any_obs) return anchor;
    if (!formation_obb_hits_obstacle(w, anchor, facing_rad, lat_min, lat_max, dep_min, dep_max, wall_pad_px)) {
        return anchor;
    }
    float pads[2] = {wall_pad_px, min_pad_px};
    const float radii[12] = {8.0f, 16.0f, 24.0f, 36.0f, 48.0f, 64.0f, 84.0f, 110.0f, 140.0f, 180.0f, 230.0f, 290.0f};
    for (int pi = 0; pi < 2; ++pi) {
        float pad = pads[pi];
        int found = 0;
        Vec2 best = anchor;
        float best_d2 = 1.0e30f;
        /* Concentric ring search around clamped anchor */
        for (int ri = 0; ri < 12 && !found; ++ri) {
            float rad = radii[ri];
            for (int ai = 0; ai < 16; ++ai) {
                float ang = (float)ai * (6.2831853f / 16.0f);
                float cx = anchor.x + cosf(ang) * rad;
                float cy = anchor.y + sinf(ang) * rad;
                if (cx < x_lo) cx = x_lo;
                if (cx > x_hi) cx = x_hi;
                if (cy < y_lo) cy = y_lo;
                if (cy > y_hi) cy = y_hi;
                Vec2 cand = vec2(cx, cy);
                if (!formation_obb_hits_obstacle(w, cand, facing_rad, lat_min, lat_max, dep_min, dep_max, pad)) {
                    float d2 = (cx - anchor.x) * (cx - anchor.x) + (cy - anchor.y) * (cy - anchor.y);
                    if (d2 < best_d2) {
                        best_d2 = d2;
                        best = cand;
                        found = 1;
                    }
                }
            }
        }
        /* Coarse fallback grid across valid anchor box */
        if (!found) {
            for (int gy = 0; gy <= 10; ++gy) {
                float ty = (float)gy / 10.0f;
                float cy = y_lo + (y_hi - y_lo) * ty;
                for (int gx = 0; gx <= 10; ++gx) {
                    float tx = (float)gx / 10.0f;
                    float cx = x_lo + (x_hi - x_lo) * tx;
                    Vec2 cand = vec2(cx, cy);
                    if (!formation_obb_hits_obstacle(w, cand, facing_rad, lat_min, lat_max, dep_min, dep_max, pad)) {
                        float d2 = (cx - anchor.x) * (cx - anchor.x) + (cy - anchor.y) * (cy - anchor.y);
                        if (d2 < best_d2) {
                            best_d2 = d2;
                            best = cand;
                            found = 1;
                        }
                    }
                }
            }
        }
        if (found) return best;
    }
    return anchor;
}

Vec2 world_clamp_formation_anchor(const World *w, MobId id, Vec2 anchor, float facing_rad,
                                  int shape, float frontage_m, int target_ranks, float spacing_m,
                                  float edge_margin_m) {
    if (!w) return anchor;
    float S = w->px_per_meter > 0.1f ? w->px_per_meter : 18.0f;
    float margin_px = fmaxf(24.0f, (edge_margin_m > 0.0f ? edge_margin_m : 4.5f) * S);
    float max_m = 0.25f * (float)(WIN_HEIGHT < WIN_WIDTH ? WIN_HEIGHT : WIN_WIDTH);
    if (margin_px > max_m) margin_px = max_m;

    float lat_min = 0.0f, lat_max = 0.0f, dep_min = 0.0f, dep_max = 0.0f, max_r = 2.5f;
    compute_formation_extents(w, id, shape, frontage_m, target_ranks, spacing_m, 0,
                              &lat_min, &lat_max, &dep_min, &dep_max, &max_r);

    float dx_min = 0.0f, dx_max = 0.0f, dy_min = 0.0f, dy_max = 0.0f;
    rotate_extents_aabb(facing_rad, lat_min, lat_max, dep_min, dep_max, 0.0f,
                        &dx_min, &dx_max, &dy_min, &dy_max);

    float x_lo = margin_px - dx_min;
    float x_hi = ((float)WIN_WIDTH - margin_px) - dx_max;
    float y_lo = margin_px - dy_min;
    float y_hi = ((float)WIN_HEIGHT - margin_px) - dy_max;
    float cx = anchor.x;
    float cy = anchor.y;
    if (x_lo > x_hi) {
        cx = 0.5f * (x_lo + x_hi);
        x_lo = x_hi = cx;
    } else {
        if (cx < x_lo) cx = x_lo;
        if (cx > x_hi) cx = x_hi;
    }
    if (y_lo > y_hi) {
        cy = 0.5f * (y_lo + y_hi);
        y_lo = y_hi = cy;
    } else {
        if (cy < y_lo) cy = y_lo;
        if (cy > y_hi) cy = y_hi;
    }
    Vec2 res = vec2(cx, cy);
    if ((w->walls && w->walls->count > 0) || w->castle_tower_count > 0 || w->has_water) {
        float wpad = fmaxf(max_r + 5.0f, 1.0f * S);
        res = find_wall_clear_anchor(w, res, facing_rad, lat_min, lat_max, dep_min, dep_max,
                                     x_lo, x_hi, y_lo, y_hi, wpad, max_r + 3.0f);
    }
    return res;
}

Vec2 world_clamp_formation_anchor_rect(const World *w, MobId id, Vec2 anchor, float facing_rad,
                                       int shape, float frontage_m, int target_ranks, float spacing_m,
                                       Region bounds, float border_margin_m, float wall_margin_m) {
    if (!w) return anchor;
    float S = w->px_per_meter > 0.1f ? w->px_per_meter : 18.0f;
    float bm = fmaxf(20.0f, (border_margin_m > 0.0f ? border_margin_m : 2.5f) * S);
    float max_bm = 0.25f * (float)(WIN_HEIGHT < WIN_WIDTH ? WIN_HEIGHT : WIN_WIDTH);
    if (bm > max_bm) bm = max_bm;

    float rx0 = bounds.x;
    float rx1 = bounds.x + bounds.w;
    float ry0 = bounds.y;
    float ry1 = bounds.y + bounds.h;
    if (rx0 < bm) rx0 = bm;
    if (rx1 > (float)WIN_WIDTH - bm) rx1 = (float)WIN_WIDTH - bm;
    if (ry0 < bm) ry0 = bm;
    if (ry1 > (float)WIN_HEIGHT - bm) ry1 = (float)WIN_HEIGHT - bm;
    if (rx0 > rx1) { rx0 = rx1 = 0.5f * (rx0 + rx1); }
    if (ry0 > ry1) { ry0 = ry1 = 0.5f * (ry0 + ry1); }

    float lat_min = 0.0f, lat_max = 0.0f, dep_min = 0.0f, dep_max = 0.0f, max_r = 2.5f;
    compute_formation_extents(w, id, shape, frontage_m, target_ranks, spacing_m, 1,
                              &lat_min, &lat_max, &dep_min, &dep_max, &max_r);

    float dx_min = 0.0f, dx_max = 0.0f, dy_min = 0.0f, dy_max = 0.0f;
    rotate_extents_aabb(facing_rad, lat_min, lat_max, dep_min, dep_max, max_r + 2.0f,
                        &dx_min, &dx_max, &dy_min, &dy_max);

    float x_lo = rx0 - dx_min;
    float x_hi = rx1 - dx_max;
    float y_lo = ry0 - dy_min;
    float y_hi = ry1 - dy_max;
    float cx = anchor.x;
    float cy = anchor.y;
    if (x_lo > x_hi) {
        cx = 0.5f * (x_lo + x_hi);
        if (cx < rx0) cx = rx0;
        if (cx > rx1) cx = rx1;
        x_lo = x_hi = cx;
    } else {
        if (cx < x_lo) cx = x_lo;
        if (cx > x_hi) cx = x_hi;
    }
    if (y_lo > y_hi) {
        cy = 0.5f * (y_lo + y_hi);
        if (cy < ry0) cy = ry0;
        if (cy > ry1) cy = ry1;
        y_lo = y_hi = cy;
    } else {
        if (cy < y_lo) cy = y_lo;
        if (cy > y_hi) cy = y_hi;
    }

    Vec2 res = vec2(cx, cy);
    if ((w->walls && w->walls->count > 0) || w->castle_tower_count > 0 || w->has_water) {
        float wpad = fmaxf(max_r + 5.0f, (wall_margin_m > 0.0f ? wall_margin_m : 1.2f) * S);
        res = find_wall_clear_anchor(w, res, facing_rad, lat_min, lat_max, dep_min, dep_max,
                                     x_lo, x_hi, y_lo, y_hi, wpad, max_r + 3.0f);
    }
    return res;
}

Vec2 world_clamp_formation_in_zone(const World *w, uint8_t faction, MobId id, Vec2 anchor,
                                   float facing_rad, int shape, float frontage_m,
                                   int target_ranks, float spacing_m,
                                   float border_margin_m, float wall_margin_m) {
    Region z;
    world_deploy_zone(w, faction, &z);
    return world_clamp_formation_anchor_rect(w, id, anchor, facing_rad, shape, frontage_m,
                                             target_ranks, spacing_m, z, border_margin_m, wall_margin_m);
}

void mob_snap_formation(World *w, MobId id) {
    Mob *m = mob_ptr(w, id);
    if (!m || !w->swarm || !w->slot_x || !w->slot_y || !w->has_slot) return;
    Swarm *s = w->swarm;
    float S = w->px_per_meter > 0.1f ? w->px_per_meter : 25.0f;

    if (m->form_anchor_agent >= 0 && (size_t)m->form_anchor_agent < s->count &&
        s->state[(size_t)m->form_anchor_agent] == AGENT_ACTIVE) {
        size_t anc = (size_t)m->form_anchor_agent;
        float fx_a = cosf(m->form_theta);
        float fy_a = sinf(m->form_theta);
        m->form_x = s->x[anc] + fx_a * (m->form_offset_m * S);
        m->form_y = s->y[anc] + fy_a * (m->form_offset_m * S);
    }

    int n = 0;
    float max_r = 0.0f;
    for (size_t a = 0; a < s->count && a < w->map_cap; ++a) {
        if (w->agent_mob[a] == id && s->state[a] == AGENT_ACTIVE) {
            if (s->r[a] > max_r) max_r = s->r[a];
            n++;
        }
    }
    if (n <= 0) return;

    FormEntry stack_buf[2048];
    FormEntry *buf = stack_buf;
    FormEntry *heap_buf = NULL;
    if (n > 2048) {
        heap_buf = malloc(sizeof(FormEntry) * (size_t)n);
        if (!heap_buf) return;
        buf = heap_buf;
    }

    memset(m->form_col_yield, 0, sizeof(m->form_col_yield));
    float fx = cosf(m->form_theta);
    float fy = sinf(m->form_theta);
    float rx = -fy;
    float ry = fx;
    float sp_m = m->form_spacing_m > 0.35f ? m->form_spacing_m : 0.78f;
    if (m->form_shape == FORM_SQUARE) sp_m = fminf(sp_m, 0.72f);
    else if (m->form_shape == FORM_RING) sp_m = fminf(sp_m, 0.70f);
    if (m->doctrine == DRILL_BRACE && (m->form_shape == FORM_LINE || m->form_shape == FORM_SQUARE)) {
        sp_m *= 0.82f;
    }
    /* Guarantee non-overlapping clearance when snapping agents directly into slots */
    float min_sp_m = (max_r > 0.0f) ? ((2.08f * max_r) / S) : 0.45f;
    if (sp_m < min_sp_m) sp_m = min_sp_m;
    float sp = sp_m * S;

    if (m->form_shape == FORM_LINE || m->form_shape == FORM_SKIRMISH) {
        float eff_sp_m = (m->form_shape == FORM_SKIRMISH) ? (sp_m * 2.0f) : sp_m;
        float eff_sp = eff_sp_m * S;
        int idx = 0;
        for (size_t a = 0; a < s->count && a < w->map_cap; ++a) {
            if (w->agent_mob[a] != id || s->state[a] != AGENT_ACTIVE) continue;
            buf[idx].agent = (uint32_t)a;
            float dx = s->x[a] - m->form_x;
            float dy = s->y[a] - m->form_y;
            buf[idx].k1 = dx * rx + dy * ry;
            buf[idx].k2 = -(dx * fx + dy * fy);
            idx++;
        }
        int cols = resolve_line_cols(m, n, eff_sp_m);
        qsort(buf, (size_t)n, sizeof(FormEntry), cmp_form_k1);
        int base = n / cols;
        int extra = n % cols;
        int start_extra = (cols - extra) / 2;
        int pos = 0;
        for (int c = 0; c < cols; ++c) {
            int sz = base + (c >= start_extra && c < start_extra + extra ? 1 : 0);
            for (int i = 1; i < sz; ++i) {
                FormEntry v = buf[pos + i];
                int j = i;
                while (j > 0 && (buf[pos + j - 1].k2 > v.k2 ||
                                 (buf[pos + j - 1].k2 == v.k2 && buf[pos + j - 1].agent > v.agent))) {
                    buf[pos + j] = buf[pos + j - 1];
                    j--;
                }
                buf[pos + j] = v;
            }
            for (int r = 0; r < sz; ++r) {
                uint32_t a = buf[pos + r].agent;
                s->form_file[a] = (int16_t)c;
                s->form_rank[a] = (int16_t)r;
                float stagger = (m->form_shape == FORM_SKIRMISH && (r & 1)) ? (0.5f * eff_sp) : 0.0f;
                float lateral = ((float)c - 0.5f * (float)(cols - 1)) * eff_sp + stagger;
                float depth = -(float)r * eff_sp * 0.92f;
                w->slot_x[a] = m->form_x + rx * lateral + fx * depth;
                w->slot_y[a] = m->form_y + ry * lateral + fy * depth;
                w->has_slot[a] = 1;
            }
            pos += sz;
        }
        m->form_active_cols = cols;
        m->form_dirty = 0;
    } else if (m->form_shape == FORM_WEDGE) {
        int idx = 0;
        for (size_t a = 0; a < s->count && a < w->map_cap; ++a) {
            if (w->agent_mob[a] != id || s->state[a] != AGENT_ACTIVE) continue;
            buf[idx].agent = (uint32_t)a;
            float dx = s->x[a] - m->form_x;
            float dy = s->y[a] - m->form_y;
            float dep = -(dx * fx + dy * fy);
            if (s->role[a] == ROLE_LEADER || s->role[a] == ROLE_KING) dep -= 1.0e5f;
            buf[idx].k1 = dep;
            buf[idx].k2 = dx * rx + dy * ry;
            idx++;
        }
        qsort(buf, (size_t)n, sizeof(FormEntry), cmp_form_k1);
        int max_w = m->form_cols > 0 ? m->form_cols : n;
        int row = 0;
        int placed = 0;
        int dep_off = (m->form_anchor_agent >= 0) ? 1 : 0;
        while (placed < n) {
            int row_cap = (m->form_anchor_agent >= 0) ? (2 + 2 * row) : (1 + 2 * row);
            if (row_cap > max_w) row_cap = max_w;
            int actual = n - placed;
            if (actual > row_cap) actual = row_cap;
            for (int i = 1; i < actual; ++i) {
                FormEntry v = buf[placed + i];
                int j = i;
                while (j > 0 && buf[placed + j - 1].k2 > v.k2) {
                    buf[placed + j] = buf[placed + j - 1];
                    j--;
                }
                buf[placed + j] = v;
            }
            for (int c = 0; c < actual; ++c) {
                uint32_t a = buf[placed + c].agent;
                s->form_rank[a] = (int16_t)row;
                s->form_file[a] = (int16_t)c;
                float lateral = ((float)c - 0.5f * (float)(actual - 1)) * sp * 0.95f;
                float depth = -(float)(row + dep_off) * sp * 0.88f;
                w->slot_x[a] = m->form_x + rx * lateral + fx * depth;
                w->slot_y[a] = m->form_y + ry * lateral + fy * depth;
                w->has_slot[a] = 1;
            }
            placed += actual;
            row++;
        }
        m->form_dirty = 0;
    } else if (m->form_shape == FORM_RING) {
        int idx = 0;
        for (size_t a = 0; a < s->count && a < w->map_cap; ++a) {
            if (w->agent_mob[a] != id || s->state[a] != AGENT_ACTIVE) continue;
            buf[idx].agent = (uint32_t)a;
            float dx = s->x[a] - m->form_x;
            float dy = s->y[a] - m->form_y;
            buf[idx].k1 = atan2f(dy, dx);
            buf[idx].k2 = dx * dx + dy * dy;
            idx++;
        }
        qsort(buf, (size_t)n, sizeof(FormEntry), cmp_form_k1);
        float base_r_m = (m->form_anchor_agent >= 0) ? 1.25f : 0.85f;
        int placed = 0;
        int ring = 0;
        while (placed < n) {
            float rad_m = base_r_m + (float)ring * sp_m;
            int cap = (int)floorf((2.0f * 3.14159265f * rad_m) / sp_m);
            if (cap < 6) cap = 6;
            int cnt = n - placed;
            if (cnt > cap) cnt = cap;
            float phase = (ring & 1) ? 0.5f : 0.0f;
            for (int j = 0; j < cnt; ++j) {
                uint32_t a = buf[placed + j].agent;
                float ang = (2.0f * 3.14159265f * ((float)j + phase)) / (float)cnt;
                s->form_rank[a] = (int16_t)ring;
                s->form_file[a] = (int16_t)j;
                w->slot_x[a] = m->form_x + cosf(ang) * rad_m * S;
                w->slot_y[a] = m->form_y + sinf(ang) * rad_m * S;
                w->has_slot[a] = 1;
            }
            placed += cnt;
            ring++;
        }
        m->form_dirty = 0;
    } else if (m->form_shape == FORM_SQUARE) {
        int idx = 0;
        for (size_t a = 0; a < s->count && a < w->map_cap; ++a) {
            if (w->agent_mob[a] != id || s->state[a] != AGENT_ACTIVE) continue;
            buf[idx].agent = (uint32_t)a;
            float dx = s->x[a] - m->form_x;
            float dy = s->y[a] - m->form_y;
            buf[idx].k1 = atan2f(dy, dx);
            buf[idx].k2 = -(dx * dx + dy * dy);
            idx++;
        }
        qsort(buf, (size_t)n, sizeof(FormEntry), cmp_form_k1);
        int depth = m->form_target_ranks > 0 ? m->form_target_ranks : 3;
        if (n < 16 && depth > 1) depth = 1;
        else if (n < 36 && depth > 2) depth = 2;
        int outer_side = (n >= 24) ? (2 * depth + 1) : 2;
        for (;;) {
            int cap = 0;
            for (int k = 0; k < depth; ++k) {
                int sk = outer_side - 2 * k;
                if (sk >= 1) cap += square_shell_cap(sk);
            }
            if (cap >= n) break;
            outer_side++;
        }
        int placed = 0;
        for (int k = 0; k < depth && placed < n; ++k) {
            int sk = outer_side - 2 * k;
            if (sk < 1) sk = 1;
            int cap = square_shell_cap(sk);
            int cnt = n - placed;
            if (cnt > cap) cnt = cap;
            for (int j = 0; j < cnt; ++j) {
                uint32_t a = buf[placed + j].agent;
                float lat = 0.0f, dep = 0.0f;
                square_shell_xy(sk, j, cnt, sp, &lat, &dep);
                s->form_rank[a] = (int16_t)k;
                s->form_file[a] = (int16_t)j;
                    w->slot_x[a] = m->form_x + rx * lat + fx * dep;
                    w->slot_y[a] = m->form_y + ry * lat + fy * dep;
                    w->has_slot[a] = 1;
            }
            placed += cnt;
        }
        m->form_dirty = 0;
    }

    /* Snap every active agent cleanly onto its computed slot inside map bounds (and clear of walls) */
    int has_walls = (w->walls && w->walls->count > 0);
    for (int i = 0; i < n; ++i) {
        uint32_t a = buf[i].agent;
        float margin = fmaxf(12.0f, s->r[a] + 4.0f);
        float nx = w->slot_x[a];
        float ny = w->slot_y[a];
        if (has_walls) {
            if (!walls_los_clear(w->walls, m->form_x, m->form_y, nx, ny)) {
                float lo = 0.0f, hi = 1.0f;
                for (int it = 0; it < 10; ++it) {
                    float mid = 0.5f * (lo + hi);
                    float px = m->form_x + (nx - m->form_x) * mid;
                    float py = m->form_y + (ny - m->form_y) * mid;
                    if (walls_los_clear(w->walls, m->form_x, m->form_y, px, py) &&
                        !point_near_any_wall(w->walls, px, py, s->r[a] + 3.0f)) {
                        lo = mid;
                    } else {
                        hi = mid;
                    }
                }
                nx = m->form_x + (nx - m->form_x) * lo;
                ny = m->form_y + (ny - m->form_y) * lo;
            }
            push_point_from_walls(w->walls, &nx, &ny, s->r[a] + 3.0f);
        }
        if (nx < margin) nx = margin;
        if (nx > (float)WIN_WIDTH - margin) nx = (float)WIN_WIDTH - margin;
        if (ny < margin) ny = margin;
        if (ny > (float)WIN_HEIGHT - margin) ny = (float)WIN_HEIGHT - margin;
        s->x[a] = nx;
        s->y[a] = ny;
        w->slot_x[a] = nx;
        w->slot_y[a] = ny;
        s->vx[a] = 0.0f;
        s->vy[a] = 0.0f;
        s->theta[a] = m->form_theta;
        s->render_facing[a] = m->form_theta;
        if (w->terrain_enabled) {
            float zg = 0.0f;
            world_sample_terrain(w, nx, ny, &zg, NULL, NULL);
            s->z[a] = zg;
        }
    }

    free(heap_buf);
}

void mob_deploy_formation(World *w, MobId id, Vec2 anchor, float facing_rad,
                          int shape, float frontage_m, int target_ranks, float spacing_m) {
    Mob *m = mob_ptr(w, id);
    if (!m || !w->swarm) return;
    Swarm *s = w->swarm;

    /* Check if this is a solo King mob -> preserve MODE_GOAL and move attached Royal Guard Ring with him */
    int king_agent = -1;
    int cnt = 0;
    for (size_t a = 0; a < s->count && a < w->map_cap; ++a) {
        if (w->agent_mob[a] == id && s->state[a] == AGENT_ACTIVE) {
            if (s->role[a] == ROLE_KING) king_agent = (int)a;
            cnt++;
        }
    }
    if (king_agent >= 0 && cnt == 1) {
        float margin = fmaxf(16.0f, s->r[(size_t)king_agent] + 6.0f);
        float kx = fmaxf(margin, fminf((float)WIN_WIDTH - margin, anchor.x));
        float ky = fmaxf(margin, fminf((float)WIN_HEIGHT - margin, anchor.y));
        if (w->walls && w->walls->count > 0) {
            push_point_from_walls(w->walls, &kx, &ky, s->r[(size_t)king_agent] + 8.0f);
            kx = fmaxf(margin, fminf((float)WIN_WIDTH - margin, kx));
            ky = fmaxf(margin, fminf((float)WIN_HEIGHT - margin, ky));
        }
        s->x[(size_t)king_agent] = kx;
        s->y[(size_t)king_agent] = ky;
        s->vx[(size_t)king_agent] = 0.0f;
        s->vy[(size_t)king_agent] = 0.0f;
        s->theta[(size_t)king_agent] = facing_rad;
        s->render_facing[(size_t)king_agent] = facing_rad;
        if (w->terrain_enabled) {
            float zg = 0.0f;
            world_sample_terrain(w, kx, ky, &zg, NULL, NULL);
            s->z[(size_t)king_agent] = zg;
        }
        mob_set_goal(w, id, vec2(kx, ky));
        for (int gm = 0; gm < MOB_MAX; ++gm) {
            if (w->mobs[gm].alive && w->mobs[gm].form_anchor_agent == king_agent) {
                mob_snap_formation(w, gm);
            }
        }
        return;
    }

    mob_set_formation_auto(w, id, anchor, facing_rad, shape, frontage_m, target_ranks, spacing_m);
    m->form_dirty = 1;
    mob_snap_formation(w, id);
}

static void tick_combat(World *w) {
    if (!w->combat_enabled) return;
    Swarm *s = w->swarm;
    float S = w->px_per_meter > 0.1f ? w->px_per_meter : 25.0f;

    /* Tick attack cooldowns & passive stamina recovery when not actively swinging */
    for (size_t a = 0; a < s->count; ++a) {
        if (s->attack_cd[a] > 0.0f) {
            s->attack_cd[a] = fmaxf(0.0f, s->attack_cd[a] - PHYSICS_DT);
        } else if (s->state[a] == AGENT_ACTIVE && s->stamina[a] < 1.0f) {
            float rec = 0.035f;
            if (a < w->map_cap) {
                const Mob *mr = mob_ptr_c(w, w->agent_mob[a]);
                if (mr && mr->doctrine == DRILL_ROTATE_RANKS && s->form_rank[a] >= 1) rec = 0.085f; /* resting rear ranks */
                else if (mr && mr->doctrine == DRILL_YIELD) rec = 0.075f; /* disciplined elastic yield recovery */
                else if (mr && mr->doctrine == DRILL_BRACE) rec = 0.050f;
            }
            s->stamina[a] = fminf(1.0f, s->stamina[a] + rec * PHYSICS_DT);
        }
    }
    if ((w->step_count % 10) != 0) return; /* 10 Hz melee resolution */

    float reach_extra = 0.68f * S;
    float shock_r2 = (3.5f * S) * (3.5f * S);
    int cw = w->csr_w;
    int ch = w->csr_h;
    float inv_cell = 1.0f / (w->csr_cell > 1.0f ? w->csr_cell : 20.0f);
    int melee_rings = (int)ceilf((1.5f * S) * inv_cell);
    if (melee_rings < 1) melee_rings = 1;
    if (melee_rings > 3) melee_rings = 3;
    int has_walls = (w->walls && w->walls->count > 0);

    for (size_t a = 0; a < s->count && a < w->map_cap; ++a) {
        if (s->state[a] != AGENT_ACTIVE || s->faction[a] == 0 || s->attack_cd[a] > 0.0f) continue;
        Mob *ma = mob_ptr(w, w->agent_mob[a]);
        float afx = cosf(s->theta[a]);
        float afy = sinf(s->theta[a]);
        float axp = s->x[a];
        float ayp = s->y[a];
        int cx = (int)(axp * inv_cell);
        int cy = (int)(ayp * inv_cell);
        if (cx < 0) cx = 0; else if (cx >= cw) cx = cw - 1;
        if (cy < 0) cy = 0; else if (cy >= ch) cy = ch - 1;
        int y0 = cy - melee_rings; if (y0 < 0) y0 = 0;
        int y1 = cy + melee_rings; if (y1 >= ch) y1 = ch - 1;
        int x0 = cx - melee_rings; if (x0 < 0) x0 = 0;
        int x1 = cx + melee_rings; if (x1 >= cw) x1 = cw - 1;
        size_t best_b = s->count;
        float best_d2 = 1e18f;

        for (int gy = y0; gy <= y1; ++gy) {
            int row = gy * cw;
            for (int gx = x0; gx <= x1; ++gx) {
                int end = w->csr_start[row + gx + 1];
                for (int k = w->csr_start[row + gx]; k < end; ++k) {
                    uint8_t fb = w->csr_faction[k];
                    if (fb == 0 || fb == s->faction[a]) continue;
                    size_t b = (size_t)w->csr_agents[k];
                    if (b == a || s->state[b] == AGENT_DEAD || s->state[b] == AGENT_CAPTURED) continue;
                    float dx = w->csr_x[k] - axp;
                    float dy = w->csr_y[k] - ayp;
                    float d2 = dx * dx + dy * dy;
                    float r_ext = (s->unit_type[a] == UNIT_CAVALRY) ? (1.00f * S) : reach_extra;
                    float reach = s->r[a] + w->csr_r[k] + r_ext;
                    if (d2 <= reach * reach && d2 < best_d2) {
                        /* Formation soldiers engage targets in their forward hemisphere (except explicit pursuit of routing enemies) */
                        int chasing_flee = (ma && ma->target_mob != MOB_NONE && s->state[b] == AGENT_ROUTING &&
                                            b < w->map_cap && w->agent_mob[b] == ma->target_mob);
                        if (!chasing_flee && ma && ma->mode == MODE_FORMATION &&
                            (dx * afx + dy * afy) < -0.15f * sqrtf(d2)) {
                            continue;
                        }
                        best_d2 = d2;
                        best_b = b;
                    }
                }
            }
        }
        if (best_b >= s->count) continue;
        size_t b = best_b;
        if (has_walls && !walls_los_clear(w->walls, axp, ayp, s->x[b], s->y[b])) continue;

        float dx = s->x[b] - axp;
        float dy = s->y[b] - ayp;
        float d = sqrtf(best_d2);
        if (d < 1e-4f) continue;
        float nx = dx / d;
        float ny = dy / d;

        /* Face enemy during melee (formation soldiers hold their formation facing) */
        if (!ma || ma->mode != MODE_FORMATION) {
            s->theta[a] = atan2f(ny, nx);
        }

        /* Formation Rock-Paper-Scissors: Flank/Rear arc, Square/Ring 360-deg immunity, Skirmish melee weakness */
        Mob *mb = (b < w->map_cap) ? mob_ptr(w, w->agent_mob[b]) : NULL;
        int def_in_form = (mb && mb->mode == MODE_FORMATION && s->state[b] == AGENT_ACTIVE);
        int def_shape = def_in_form ? mb->form_shape : -1;
        int def_360 = (def_shape == FORM_SQUARE || def_shape == FORM_RING);

        float bfx = cosf(s->theta[b]);
        float bfy = sinf(s->theta[b]);
        float facing_dot = (-nx) * bfx + (-ny) * bfy; /* +1 = hit from b's front, -1 = hit from rear */
        if (def_360 && facing_dot < 0.5f) facing_dot = 0.5f; /* 360-deg all-around defense */

        float arc_mult = 1.0f;
        float morale_shock = 0.014f;
        float charge_def_mult = 1.0f;
        float kb_def_mult = 1.0f;

        if (def_shape == FORM_SKIRMISH) {
            /* Loose staggered screen: no shield wall, vulnerable in melee & trampled by cavalry */
            arc_mult = (facing_dot < 0.0f) ? 1.35f : 1.15f;
            morale_shock = (facing_dot < 0.0f) ? 0.12f : 0.04f;
            charge_def_mult = 1.50f;
            kb_def_mult = 1.25f;
        } else if (facing_dot < -0.25f) {
            arc_mult = (def_shape == FORM_WEDGE) ? 2.70f : 2.65f; /* rear attack */
            morale_shock = 0.18f;
        } else if (facing_dot < 0.35f) {
            arc_mult = (def_shape == FORM_WEDGE) ? 1.90f : 1.85f; /* flank attack */
            morale_shock = 0.10f;
        } else if (def_in_form) {
            if (def_shape == FORM_SQUARE) {
                arc_mult = 0.55f;
                morale_shock = 0.007f;
                charge_def_mult = 0.15f; /* pike/spear square stops cavalry charges cold */
                kb_def_mult = 0.25f;
            } else if (def_shape == FORM_RING) {
                arc_mult = 0.45f; /* tight shield circle */
                morale_shock = 0.006f;
                charge_def_mult = 0.40f;
                kb_def_mult = 0.30f;
            } else if (def_shape == FORM_WEDGE) {
                arc_mult = 0.85f;
                morale_shock = 0.015f;
            } else {
                /* FORM_LINE: directional shield wall */
                arc_mult = 0.55f;
                morale_shock = 0.008f;
                kb_def_mult = 0.65f;
            }
            /* Doctrine defense modifiers */
            if (mb->doctrine == DRILL_BRACE) {
                arc_mult = fmaxf(0.32f, arc_mult * 0.65f);
                morale_shock *= 0.65f;
                charge_def_mult = fminf(charge_def_mult, 0.20f);
                kb_def_mult = fminf(kb_def_mult, 0.20f);
            } else if (mb->doctrine == DRILL_PUSH) {
                arc_mult *= 1.25f; /* reckless forward stance */
                morale_shock *= 1.20f;
            } else if (mb->doctrine == DRILL_ROTATE_RANKS) {
                int is_shock = (s->unit_type[a] == UNIT_CAVALRY) ||
                               (ma && (ma->doctrine == DRILL_PUSH || ma->form_shape == FORM_WEDGE));
                if (mb->rot_window > 0.0f) {
                    /* Brief density dip during rank swap: mild vs static lines, devastating vs shock/PUSH/cavalry */
                    arc_mult *= is_shock ? 2.25f : 1.15f;
                    morale_shock *= is_shock ? 3.80f : 1.35f;
                    charge_def_mult = is_shock ? 1.65f : 1.15f;
                    kb_def_mult = is_shock ? 1.50f : 1.15f;
                } else if (is_shock) {
                    /* Rotating files brace less rigidly than locked lines against relentless shock charges */
                    arc_mult *= 1.25f;
                    morale_shock *= 1.50f;
                }
            } else if (mb->doctrine == DRILL_YIELD) {
                arc_mult *= 0.96f; /* yielding with frontal blows reduces impact damage */
                morale_shock *= 0.75f; /* absorbing impact elastically */
            }
        }

        /* Continuous 2.5D high-ground advantage from elevation delta dz */
        float dz = s->z[a] - s->z[b];
        float elev_mult = 1.0f + fmaxf(-0.30f, fminf(0.45f, dz * 1.8f));

        /* Charge momentum bonus (Heavy Cavalry & Wedge spearhead deliver lance/hoof impact) */
        float v_close = ((s->vx[a] - s->vx[b]) * nx + (s->vy[a] - s->vy[b]) * ny) / S;
        int is_cav = (s->unit_type[a] == UNIT_CAVALRY);
        int atk_in_form = (ma && ma->mode == MODE_FORMATION);
        float charge_bonus = v_close > 1.2f ? fminf(is_cav ? 32.0f : 12.0f, (v_close - 1.2f) * (is_cav ? 11.0f : 6.0f)) : 0.0f;
        if (atk_in_form && ma->form_shape == FORM_WEDGE) charge_bonus *= 1.45f;
        if (ma && ma->doctrine == DRILL_PUSH) charge_bonus *= 1.25f;
        if (is_cav && w->terrain_type) {
            uint8_t atk_surf = world_terrain_type_at(w, s->x[a], s->y[a]);
            uint8_t def_surf = world_terrain_type_at(w, s->x[b], s->y[b]);
            if (atk_surf == TERRAIN_FOREST || def_surf == TERRAIN_FOREST) {
                charge_bonus *= 0.40f; /* dense timber shatters mounted lance charges */
                morale_shock *= 0.72f;
            } else if (atk_surf == TERRAIN_WATER_SHALLOW || def_surf == TERRAIN_WATER_SHALLOW ||
                       atk_surf == TERRAIN_BUSH || def_surf == TERRAIN_BUSH) {
                charge_bonus *= 0.55f; /* wading water and thickets bog down warhorses */
                morale_shock *= 0.82f;
            }
        }
        charge_bonus *= charge_def_mult;
        if (is_cav && v_close > 1.8f) {
            morale_shock += (charge_def_mult <= 0.25f) ? 0.015f : 0.085f;
        }

        /* Unit-type & formation attack multipliers (clear Rock-Paper-Scissors) */
        float role_mult = (s->role[a] == ROLE_LEADER) ? 1.40f : (s->unit_type[a] == UNIT_ARCHER ? 0.45f : 1.0f);
        float drill_atk = 1.0f;
        if (ma && ma->doctrine == DRILL_PUSH)       drill_atk = 1.30f;
        else if (ma && ma->doctrine == DRILL_BRACE) drill_atk = 0.72f; /* locked shields trade melee offense for defense */
        if (atk_in_form && ma->form_shape == FORM_RING) drill_atk *= 0.55f; /* defensive turtle trades off attack */

        /* Anti-cavalry, anti-shock & cavalry counter matchups */
        float matchup_mult = 1.0f;
        if (s->unit_type[a] == UNIT_INFANTRY && s->unit_type[b] == UNIT_CAVALRY) {
            if (atk_in_form && ma->form_shape == FORM_SQUARE) {
                /* Square pike/spear wall shreds charging cavalry */
                matchup_mult = (ma->doctrine == DRILL_BRACE) ? 2.50f : 2.20f;
            } else {
                float cav_spd = hypotf(s->vx[b], s->vy[b]) / S;
                if (cav_spd < 1.8f) matchup_mult = 1.35f; /* infantry dominates stalled cavalry */
            }
        } else if (is_cav && (s->unit_type[b] == UNIT_ARCHER || def_shape == FORM_SKIRMISH)) {
            matchup_mult = 1.40f; /* cavalry hunts down archers & loose skirmishers */
        } else if (ma && ma->doctrine == DRILL_BRACE && mb && mb->doctrine == DRILL_PUSH) {
            matchup_mult = 1.45f; /* braced spear/shield wall punishes reckless frontal push */
        }

        float base_dmg = (20.0f + world_randf(w) * 7.0f) * (0.65f + 0.35f * s->stamina[a]) *
                         role_mult * drill_atk * matchup_mult;
        float dmg = (base_dmg + charge_bonus) * arc_mult * elev_mult;
        if (s->role[b] == ROLE_KING) {
            /* Enemies aim to capture the King, not slay him: melee strikes directly accelerate capture */
            s->hp[b] = fmaxf(50.0f, s->hp[b] - dmg * 0.15f);
            uint8_t kfac = s->faction[b];
            float cap_hit = 0.015f;
            if (kfac == 1 || kfac == 2) {
                if (w->king_collapsed[kfac])     cap_hit = 0.085f;
                else if (w->king_isolated[kfac]) cap_hit = 0.045f;
                if (w->king_pinned[kfac] >= 2)   cap_hit *= 1.80f;
                else if (w->king_pinned[kfac] == 1) cap_hit *= 1.40f;
            }
            s->capture[b] = fminf(1.0f, s->capture[b] + cap_hit);
        } else {
            s->hp[b] -= dmg;
        }
        float stam_cost = (ma && ma->doctrine == DRILL_PUSH) ? 0.055f : 0.022f;
        s->stamina[a] = fmaxf(0.15f, s->stamina[a] - stam_cost);
        float fatigue_cd = (s->stamina[a] < 0.35f) ? 1.35f : 1.0f;
        float cav_spd_a = is_cav ? (hypotf(s->vx[a], s->vy[a]) / S) : 0.0f;
        float base_cd = is_cav ? ((cav_spd_a < 1.8f && v_close < 1.5f) ? 0.98f : 0.72f) : 0.86f;
        s->attack_cd[a] = (base_cd + world_randf(w) * 0.28f) * fatigue_cd;

        /* Visual-only V3 melee swing & frontal shield-block feedback timers */
        s->atk_anim_t[a] = 0.15f;
        s->atk_anim_dir[a] = atan2f(ny, nx);
        if (def_in_form && s->unit_type[b] == UNIT_INFANTRY &&
            def_shape != FORM_SKIRMISH && (facing_dot >= 0.35f || def_360)) {
            s->block_anim_t[b] = 0.12f;
        }

        /* Grounded, capped physical knockback impulse (heavy shield push, not marble billiards) */
        float kb_m_s = is_cav ? (0.45f + 0.75f * fminf(1.0f, charge_bonus / 28.0f))
                              : (0.16f + 0.16f * fminf(1.0f, charge_bonus / 12.0f));
        if (ma && ma->doctrine == DRILL_PUSH) kb_m_s *= 1.35f;
        float mass_ratio = fminf(2.0f, sqrtf(s->mass[a] / fmaxf(40.0f, s->mass[b])));
        float kb = fminf(1.45f, kb_m_s * kb_def_mult * mass_ratio) * S;
        s->vx[b] += nx * kb;
        s->vy[b] += ny * kb;

        /* Morale shock to defender */
        float shock_scale = (s->role[b] == ROLE_LEADER) ? 0.30f : 1.0f;
        s->panic[b] = fminf(1.0f, s->panic[b] + morale_shock * elev_mult * shock_scale);

        if (s->hp[b] <= 0.0f && s->role[b] != ROLE_KING) {
            s->hp[b] = 0.0f;
            s->state[b] = AGENT_DEAD;
            s->vx[b] = 0.0f;
            s->vy[b] = 0.0f;
            /* Visual-only V3 hit-flash + knockback slide/fade into corpse */
            s->death_anim_t[b] = 0.35f;
            float slide_px = (is_cav ? 1.05f : 0.65f) * S;
            s->death_dx[b] = nx * slide_px;
            s->death_dy[b] = ny * slide_px;
            corpse_density_add(w, s->x[b], s->y[b]);
            int was_leader = (s->role[b] == ROLE_LEADER);
            if (was_leader) {
                Mob *mb_ldr = (b < w->map_cap) ? mob_ptr(w, w->agent_mob[b]) : NULL;
                if (mb_ldr && mb_ldr->leader_shock_timer < 5.0f) mb_ldr->leader_shock_timer = 5.0f;
                float lsh_r2 = (10.0f * S) * (10.0f * S);
                for (int mid = 0; mid < MOB_MAX; ++mid) {
                    Mob *lm = &w->mobs[mid];
                    if (!lm->alive || lm->faction != s->faction[b] || lm->centroid_n <= 0) continue;
                    float ldx = lm->centroid_x - s->x[b];
                    float ldy = lm->centroid_y - s->y[b];
                    if (ldx * ldx + ldy * ldy <= lsh_r2 && lm->leader_shock_timer < 5.0f) {
                        lm->leader_shock_timer = 5.0f;
                    }
                }
            }
            float sh_r = was_leader ? (10.0f * S) : (4.0f * S);
            float sh_r2 = was_leader ? sh_r * sh_r : shock_r2;
            float sh_dp = was_leader ? 0.22f : 0.045f;
            int sh_rings = (int)ceilf(sh_r * inv_cell);
            if (sh_rings < 1) sh_rings = 1;
            if (sh_rings > 8) sh_rings = 8;
            /* Witnessing a comrade (or Leader!) fall shocks nearby friendlies of b */
            int bcx = (int)(s->x[b] * inv_cell);
            int bcy = (int)(s->y[b] * inv_cell);
            if (bcx < 0) bcx = 0; else if (bcx >= cw) bcx = cw - 1;
            if (bcy < 0) bcy = 0; else if (bcy >= ch) bcy = ch - 1;
            int sy0 = bcy - sh_rings; if (sy0 < 0) sy0 = 0;
            int sy1 = bcy + sh_rings; if (sy1 >= ch) sy1 = ch - 1;
            int sx0 = bcx - sh_rings; if (sx0 < 0) sx0 = 0;
            int sx1 = bcx + sh_rings; if (sx1 >= cw) sx1 = cw - 1;
            for (int gy = sy0; gy <= sy1; ++gy) {
                int row = gy * cw;
                for (int gx = sx0; gx <= sx1; ++gx) {
                    int end = w->csr_start[row + gx + 1];
                    for (int k = w->csr_start[row + gx]; k < end; ++k) {
                        if (w->csr_faction[k] != s->faction[b]) continue;
                        size_t ally = (size_t)w->csr_agents[k];
                        if (ally == b || s->state[ally] == AGENT_DEAD || s->state[ally] == AGENT_CAPTURED) continue;
                        float adx = w->csr_x[k] - s->x[b];
                        float ady = w->csr_y[k] - s->y[b];
                        if (adx * adx + ady * ady <= sh_r2) {
                            s->panic[ally] = fminf(1.0f, s->panic[ally] + sh_dp);
                        }
                    }
                }
            }
        }
    }
}

static void tick_king_capture(World *w) {
    if (!w->combat_enabled || (w->step_count % 10) != 0) return; /* 10 Hz */
    Swarm *s = w->swarm;
    float S = w->px_per_meter > 0.1f ? w->px_per_meter : 25.0f;
    float r_en2 = (2.8f * S) * (2.8f * S);
    float r_gd2 = (3.8f * S) * (3.8f * S);
    float dt_tick = 10.0f * PHYSICS_DT;
    int cw = w->csr_w;
    int ch = w->csr_h;
    float inv_cell = 1.0f / (w->csr_cell > 1.0f ? w->csr_cell : 20.0f);
    int rings = (int)ceilf((3.8f * S) * inv_cell);
    if (rings < 1) rings = 1;
    if (rings > 5) rings = 5;

    /* Count faction combat strength (excluding ROLE_KING) and lazily record initial strength */
    int fac_active[3] = {0, 0, 0};
    int fac_total[3]  = {0, 0, 0};
    for (size_t a = 0; a < s->count; ++a) {
        uint8_t f = s->faction[a];
        if ((f == 1 || f == 2) && s->role[a] != ROLE_KING) {
            fac_total[f]++;
            if (s->state[a] == AGENT_ACTIVE) fac_active[f]++;
        }
    }
    for (int f = 1; f <= 2; ++f) {
        if (w->faction_init_combat[f] == 0 && fac_total[f] > 0) {
            w->faction_init_combat[f] = fac_total[f];
        }
    }

    /* 1. Evaluate encirclement, isolation, army collapse & surrender for every active King */
    for (size_t k = 0; k < s->count; ++k) {
        if (s->role[k] != ROLE_KING || s->state[k] != AGENT_ACTIVE) continue;
        uint8_t kfac = s->faction[k];
        int n_enemy = 0;
        int n_enemy_wide = 0;
        int n_guard = 0;
        int cx = (int)(s->x[k] * inv_cell);
        int cy = (int)(s->y[k] * inv_cell);
        if (cx < 0) cx = 0; else if (cx >= cw) cx = cw - 1;
        if (cy < 0) cy = 0; else if (cy >= ch) cy = ch - 1;
        int y0 = cy - rings; if (y0 < 0) y0 = 0;
        int y1 = cy + rings; if (y1 >= ch) y1 = ch - 1;
        int x0 = cx - rings; if (x0 < 0) x0 = 0;
        int x1 = cx + rings; if (x1 >= cw) x1 = cw - 1;
        for (int gy = y0; gy <= y1; ++gy) {
            int row = gy * cw;
            for (int gx = x0; gx <= x1; ++gx) {
                int end = w->csr_start[row + gx + 1];
                for (int ci = w->csr_start[row + gx]; ci < end; ++ci) {
                    size_t b = (size_t)w->csr_agents[ci];
                    if (b == k || s->state[b] != AGENT_ACTIVE || w->csr_faction[ci] == 0) continue;
                    float dx = w->csr_x[ci] - s->x[k];
                    float dy = w->csr_y[ci] - s->y[k];
                    float d2 = dx * dx + dy * dy;
                    if (w->csr_faction[ci] != kfac) {
                        if (d2 <= r_en2) n_enemy++;
                        if (d2 <= r_gd2) n_enemy_wide++;
                    } else {
                        if (d2 <= r_gd2) n_guard++;
                    }
                }
            }
        }

        /* Check if Royal Guard ring anchored on this King is still alive */
        int ring_guards_alive = 0;
        for (int mid = 0; mid < MOB_MAX; ++mid) {
            const Mob *gm = &w->mobs[mid];
            if (!gm->alive || gm->faction != kfac) continue;
            if (gm->form_shape == FORM_RING && gm->form_anchor_agent == (int)k) {
                ring_guards_alive += gm->centroid_n;
            }
        }

        int init_c = (kfac == 1 || kfac == 2) ? w->faction_init_combat[kfac] : 0;
        int act_c  = (kfac == 1 || kfac == 2) ? fac_active[kfac] : 0;
        int army_collapsed = (init_c == 0)
                             ? (n_guard == 0)
                             : (act_c * 100 <= init_c * 15 || act_c <= 2);
        int guard_gone = (ring_guards_alive == 0 && n_guard <= 1);
        /* Boundary/corner pinning: map edges act as pinning obstacles (2.0x border, 3.0x corner), not free armor */
        float pin_edge_px = 4.0f * S;
        int near_x = (s->x[k] < pin_edge_px || s->x[k] > (float)WIN_WIDTH - pin_edge_px) ? 1 : 0;
        int near_y = (s->y[k] < pin_edge_px || s->y[k] > (float)WIN_HEIGHT - pin_edge_px) ? 1 : 0;
        int border_edges = near_x + near_y;
        float pin_mult = (border_edges >= 2) ? 3.0f : (border_edges == 1 ? 2.0f : 1.0f);
        if (kfac == 1 || kfac == 2) {
            w->king_isolated[kfac]  = (uint8_t)((guard_gone || army_collapsed) ? 1 : 0);
            w->king_collapsed[kfac] = (uint8_t)(army_collapsed ? 1 : 0);
            w->king_pinned[kfac]    = (uint8_t)border_edges;
        }

        int min_en_contested = (border_edges >= 2) ? 2 : (border_edges == 1 ? 3 : 5);
        if (army_collapsed && n_enemy_wide >= 1 && n_guard <= 1) {
            /* Army collapsed (<15%): near-immediate surrender once any enemy reaches the King */
            float rate = (0.72f + 0.14f * fminf(6.0f, (float)n_enemy_wide)) * pin_mult;
            s->capture[k] = fminf(1.0f, s->capture[k] + rate * dt_tick);
        } else if (guard_gone && (n_enemy >= (border_edges > 0 ? 1 : 2) || n_enemy_wide >= (border_edges > 0 ? 2 : 3))) {
            /* Isolated King (Royal Guard wiped out/routed): 2.5x-3.5x faster capture, boosted by corner pinning */
            float rate = (0.30f + 0.045f * fminf(8.0f, (float)n_enemy_wide)) * pin_mult;
            s->capture[k] = fminf(1.0f, s->capture[k] + rate * dt_tick);
        } else if (n_enemy >= min_en_contested && (n_enemy >= (n_guard * 3) / 2 + 2 || n_guard <= 2 || border_edges >= 2)) {
            /* Contested encirclement: scales with local outnumbering odds and boundary/corner pinning */
            float odds = (float)n_enemy / (float)(n_guard + 1);
            float spd = sqrtf(s->vx[k] * s->vx[k] + s->vy[k] * s->vy[k]) / S;
            float rate = (0.11f + 0.035f * fminf(6.0f, odds) + (spd < 0.25f ? 0.02f : 0.0f)) * pin_mult;
            s->capture[k] = fminf(1.0f, s->capture[k] + rate * dt_tick);
        } else if (s->capture[k] > 0.0f) {
            float decay = (army_collapsed || guard_gone || border_edges > 0) ? 0.05f : 0.16f;
            s->capture[k] = fmaxf(0.0f, s->capture[k] - decay * dt_tick);
        }

        if (s->capture[k] > 0.05f) {
            s->panic[k] = fmaxf(s->panic[k], s->capture[k] * 0.85f);
        }
        if (s->capture[k] >= 1.0f) {
            s->capture[k] = 1.0f;
            s->state[k] = AGENT_CAPTURED;
            s->vx[k] = 0.0f;
            s->vy[k] = 0.0f;
            w->king_captured_faction = (int)kfac;
            w->king_capture_time = w->sim_time;
            /* Army-wide surrender / rout */
            for (size_t a = 0; a < s->count; ++a) {
                if (a == k || s->faction[a] != kfac) continue;
                if (s->state[a] == AGENT_ACTIVE) {
                    s->panic[a] = 1.0f;
                    s->state[a] = AGENT_ROUTING;
                }
            }
        }
    }

    /* 2. Attacker Leaders/mobs hunting an enemy King update their target once King is spotted */
    float r_spot2 = (16.0f * S) * (16.0f * S);
    float r_swarm2 = (8.5f * S) * (8.5f * S);
    for (int id = 0; id < MOB_MAX; ++id) {
        Mob *m = &w->mobs[id];
        if (!m->alive || m->target_king_faction == 0 || m->centroid_n <= 0) continue;
        int k = world_king_agent(w, m->target_king_faction);
        if (k < 0 || s->state[(size_t)k] != AGENT_ACTIVE) continue;
        float kx = s->x[(size_t)k];
        float ky = s->y[(size_t)k];
        float dx = kx - m->centroid_x;
        float dy = ky - m->centroid_y;
        float d2 = dx * dx + dy * dy;
        int spotted = (d2 <= r_spot2) &&
                      (!w->terrain_enabled || world_terrain_los_clear(w, m->centroid_x, m->centroid_y, 1.9f,
                                                                      kx, ky, 2.0f));
        if (m->mode == MODE_WAYPOINTS && m->wp && m->wp_n > 0) {
            /* Keep final waypoint locked on the enemy King; jump straight to it if spotted close */
            m->wp[m->wp_n - 1].x = kx;
            m->wp[m->wp_n - 1].y = ky;
            if (spotted && m->wp_i + 1 >= m->wp_n - 1) {
                m->wp_i = m->wp_n - 1;
            }
        } else if (m->mode == MODE_FORMATION && m->form_shape == FORM_WEDGE && d2 <= r_swarm2) {
            /* Wedge reached the King: collapse into direct encirclement */
            m->mode = MODE_GOAL;
            m->goal_x = kx;
            m->goal_y = ky;
        } else if (m->mode == MODE_GOAL && spotted) {
            m->goal_x = kx;
            m->goal_y = ky;
        }
    }
}

static void tick_group_arrival(World *w) {
    if (!w->combat_enabled || !w->arrived || (w->step_count % 10) != 0) return; /* 10 Hz */
    Swarm *s = w->swarm;
    float S = w->px_per_meter > 0.1f ? w->px_per_meter : 25.0f;
    float r_en2 = (4.5f * S) * (4.5f * S);
    float r_nb2 = (1.75f * S) * (1.75f * S);
    int cw = w->csr_w;
    int ch = w->csr_h;
    float inv_cell = 1.0f / (w->csr_cell > 1.0f ? w->csr_cell : 20.0f);
    int rings = (int)ceilf((4.5f * S) * inv_cell);
    if (rings < 1) rings = 1;
    if (rings > 5) rings = 5;

    for (size_t a = 0; a < s->count && a < w->map_cap; ++a) {
        if (s->state[a] != AGENT_ACTIVE || s->role[a] != ROLE_SOLDIER) {
            w->arrived[a] = 0;
            continue;
        }
        Mob *m = mob_ptr(w, w->agent_mob[a]);
        if (!m || m->mode != MODE_GOAL) {
            w->arrived[a] = 0;
            continue;
        }
        float axp = s->x[a];
        float ayp = s->y[a];
        float dx = m->goal_x - axp;
        float dy = m->goal_y - ayp;
        float d2 = dx * dx + dy * dy;
        float stop_r = m->stop_radius > 0.0f ? m->stop_radius : 24.0f;
        float halo_r = stop_r + 140.0f;

        int has_enemy = 0;
        int nb_arrived = 0;
        int cx = (int)(axp * inv_cell);
        int cy = (int)(ayp * inv_cell);
        if (cx < 0) cx = 0; else if (cx >= cw) cx = cw - 1;
        if (cy < 0) cy = 0; else if (cy >= ch) cy = ch - 1;
        int y0 = cy - rings; if (y0 < 0) y0 = 0;
        int y1 = cy + rings; if (y1 >= ch) y1 = ch - 1;
        int x0 = cx - rings; if (x0 < 0) x0 = 0;
        int x1 = cx + rings; if (x1 >= cw) x1 = cw - 1;
        for (int gy = y0; gy <= y1; ++gy) {
            int row = gy * cw;
            for (int gx = x0; gx <= x1; ++gx) {
                int end = w->csr_start[row + gx + 1];
                for (int k = w->csr_start[row + gx]; k < end; ++k) {
                    size_t b = (size_t)w->csr_agents[k];
                    if (b == a || s->state[b] != AGENT_ACTIVE) continue;
                    float ndx = w->csr_x[k] - axp;
                    float ndy = w->csr_y[k] - ayp;
                    float nd2 = ndx * ndx + ndy * ndy;
                    if (w->csr_faction[k] != 0 && w->csr_faction[k] != s->faction[a]) {
                        if (nd2 <= r_en2) has_enemy = 1;
                    } else if (b < w->map_cap && w->agent_mob[b] == w->agent_mob[a] && w->arrived[b]) {
                        if (nd2 <= r_nb2) nb_arrived++;
                    }
                }
            }
        }
        if (has_enemy) {
            w->arrived[a] = 0;
        } else if (d2 <= stop_r * stop_r) {
            w->arrived[a] = 1;
        } else if (d2 <= halo_r * halo_r && nb_arrived >= 1) {
            /* Contagious stopping-message propagation: teammate ahead has halted, so settle here */
            w->arrived[a] = 1;
        }
    }
}

static void tick_tactical_ai(World *w) {
    if (!w->combat_enabled || w->wego_phase != WEGO_OFF || (w->step_count % 50) != 0) return; /* 2 Hz autonomous General AI (live mode only) */
    Swarm *s = w->swarm;
    float S = w->px_per_meter > 0.1f ? w->px_per_meter : 25.0f;

    for (int id = 0; id < MOB_MAX; ++id) {
        Mob *m = &w->mobs[id];
        if (!m->alive || m->ai_mode == AI_NONE || m->faction == 0 || m->centroid_n <= 0) continue;

        if (m->ai_mode == AI_HOLD_COUNTER && m->mode == MODE_FORMATION && m->form_shape == FORM_LINE) {
            /* Defensive General wheels line facing smoothly toward dominant nearby enemy/flanker */
            float wx = 0.0f, wy = 0.0f, wsum = 0.0f;
            float r_sense = 22.0f * S;
            float r_sense2 = r_sense * r_sense;
            for (int j = 0; j < MOB_MAX; ++j) {
                const Mob *em = &w->mobs[j];
                if (!em->alive || em->faction == 0 || em->faction == m->faction || em->centroid_n < 8) continue;
                float dx = em->centroid_x - m->form_x;
                float dy = em->centroid_y - m->form_y;
                float d2 = dx * dx + dy * dy;
                if (d2 > r_sense2 || d2 < 1.0f) continue;
                float d = sqrtf(d2);
                float prio = (float)em->centroid_n / (d / S + 4.0f);
                if (em->unit_type == UNIT_CAVALRY) prio *= 1.6f;
                wx += (dx / d) * prio;
                wy += (dy / d) * prio;
                wsum += prio;
            }
            if (wsum > 0.1f) {
                float want = atan2f(wy, wx);
                float err = wrap_angle(want - m->form_theta);
                float step_ang = err * 0.25f;
                if (step_ang > 0.14f) step_ang = 0.14f;
                if (step_ang < -0.14f) step_ang = -0.14f;
                m->form_theta = wrap_angle(m->form_theta + step_ang);
            }
        } else if (m->ai_mode == AI_RESERVE) {
            /* Reserve General dynamically commits to protect friendly King or plug a threatened breach */
            int k = world_king_agent(w, m->faction);
            float ref_x = (k >= 0 && s->state[(size_t)k] == AGENT_ACTIVE) ? s->x[(size_t)k] : m->centroid_x;
            float ref_y = (k >= 0 && s->state[(size_t)k] == AGENT_ACTIVE) ? s->y[(size_t)k] : m->centroid_y;

            /* Check if any friendly unit has suffered >22% losses or an enemy is close to King/us */
            int line_stressed = 0;
            for (int j = 0; j < MOB_MAX; ++j) {
                const Mob *fm = &w->mobs[j];
                if (!fm->alive || fm->faction != m->faction || j == id || fm->initial_n < 30) continue;
                if (fm->centroid_n * 100 < fm->initial_n * 78) { line_stressed = 1; break; }
            }

            int best_em = -1;
            float best_score = 0.0f;
            for (int j = 0; j < MOB_MAX; ++j) {
                const Mob *em = &w->mobs[j];
                if (!em->alive || em->faction == 0 || em->faction == m->faction || em->centroid_n < 10) continue;
                float d_king = hypotf(em->centroid_x - ref_x, em->centroid_y - ref_y) / S;
                float d_self = hypotf(em->centroid_x - m->centroid_x, em->centroid_y - m->centroid_y) / S;
                if (d_king > 26.0f && d_self > 22.0f && !line_stressed) continue;
                float score = (float)em->centroid_n / (d_king + 3.0f);
                if (em->unit_type == UNIT_CAVALRY) score *= 1.8f;
                if (d_king < 16.0f) score *= 2.5f;
                if (score > best_score) {
                    best_score = score;
                    best_em = j;
                }
            }
            if (best_em >= 0 && (best_score > 6.5f || line_stressed)) {
                m->mode = MODE_GOAL;
                m->goal_x = w->mobs[best_em].centroid_x;
                m->goal_y = w->mobs[best_em].centroid_y;
            }
        }
    }

    /* Keep live-mode Kings positioned ~12m behind active friendly battle line, >= 9m from borders/corners */
    for (uint8_t fac = 1; fac <= 2; ++fac) {
        int ka = world_king_agent(w, fac);
        if (ka < 0 || (size_t)ka >= s->count || s->state[(size_t)ka] != AGENT_ACTIVE) continue;
        MobId kmob = ((size_t)ka < w->map_cap) ? w->agent_mob[(size_t)ka] : MOB_NONE;
        if (kmob == MOB_NONE) continue;
        float cmx = 0.0f, cmy = 0.0f;
        int cmn = 0;
        for (int mid = 0; mid < MOB_MAX; ++mid) {
            const Mob *cm = &w->mobs[mid];
            if (!cm->alive || cm->faction != fac || cm->centroid_n <= 2) continue;
            if (cm->form_shape == FORM_RING && cm->form_anchor_agent == ka) continue;
            cmx += cm->centroid_x * (float)cm->centroid_n;
            cmy += cm->centroid_y * (float)cm->centroid_n;
            cmn += cm->centroid_n;
        }
        if (cmn <= 0) continue;
        cmx /= (float)cmn;
        cmy /= (float)cmn;
        float fwd = (fac == 1) ? 1.0f : -1.0f;
        float pad = fmaxf(9.0f * S, 85.0f);
        if (pad > 0.32f * (float)WIN_HEIGHT) pad = 0.32f * (float)WIN_HEIGHT;
        float tx = fmaxf(pad, fminf((float)WIN_WIDTH  - pad, cmx - fwd * 12.0f * S));
        float ty = fmaxf(pad, fminf((float)WIN_HEIGHT - pad, cmy));
        mob_set_goal(w, kmob, vec2(tx, ty));
        mob_set_retreat(w, kmob, vec2(tx, ty));
    }
}

static int ranged_nearby_friendlies(const World *w, float tx, float ty, uint8_t my_fac,
                                    float rad_px, size_t *out_closest) {
    const Swarm *s = w->swarm;
    int cw = w->csr_w;
    int ch = w->csr_h;
    float inv_cell = 1.0f / (w->csr_cell > 1.0f ? w->csr_cell : 20.0f);
    int r_cells = (int)ceilf(rad_px * inv_cell);
    if (r_cells < 1) r_cells = 1;
    int cx = (int)(tx * inv_cell);
    int cy = (int)(ty * inv_cell);
    int y0 = cy - r_cells; if (y0 < 0) y0 = 0;
    int y1 = cy + r_cells; if (y1 >= ch) y1 = ch - 1;
    int x0 = cx - r_cells; if (x0 < 0) x0 = 0;
    int x1 = cx + r_cells; if (x1 >= cw) x1 = cw - 1;
    float rad2 = rad_px * rad_px;
    int count = 0;
    float best_d2 = 1e30f;
    size_t best_b = s->count;
    for (int gy = y0; gy <= y1; ++gy) {
        int row = gy * cw;
        for (int gx = x0; gx <= x1; ++gx) {
            int end = w->csr_start[row + gx + 1];
            for (int k = w->csr_start[row + gx]; k < end; ++k) {
                if (w->csr_faction[k] != my_fac) continue;
                size_t b = (size_t)w->csr_agents[k];
                if (s->state[b] != AGENT_ACTIVE) continue;
                float dx = w->csr_x[k] - tx;
                float dy = w->csr_y[k] - ty;
                float d2 = dx * dx + dy * dy;
                if (d2 <= rad2) {
                    count++;
                    if (d2 < best_d2 || (d2 == best_d2 && b < best_b)) {
                        best_d2 = d2;
                        best_b = b;
                    }
                }
            }
        }
    }
    if (out_closest) *out_closest = best_b;
    return count;
}

static void tick_ranged(World *w) {
    if (!w->combat_enabled) return;

    /* Decay visual arrow tracers every step so volleys streak crisply for ~0.26 s */
    int keep = 0;
    for (int i = 0; i < w->arrow_count; ++i) {
        w->arrows[i].ttl -= PHYSICS_DT;
        if (w->arrows[i].ttl > 0.0f) {
            if (keep != i) w->arrows[keep] = w->arrows[i];
            keep++;
        }
    }
    w->arrow_count = keep;

    if ((w->step_count % 50) != 25) return; /* 2 Hz volley fire */

    Swarm *s = w->swarm;
    float S = w->px_per_meter > 0.1f ? w->px_per_meter : 25.0f;
    float min_r = 5.5f * S;
    int has_walls = (w->walls && w->walls->count > 0);
    int cw = w->csr_w;
    int ch = w->csr_h;
    float inv_cell = 1.0f / (w->csr_cell > 1.0f ? w->csr_cell : 20.0f);
    int trace_stride = s->count > 600 ? 3 : 1;
    int shot_seq = 0;
    float ff_rad_px = 1.15f * S;

    for (size_t a = 0; a < s->count && a < w->map_cap; ++a) {
        if (s->state[a] != AGENT_ACTIVE || s->faction[a] == 0) continue;
        if (s->attack_cd[a] > 0.0f) continue;
        const Mob *ma_rng = mob_ptr_c(w, w->agent_mob[a]);
        int is_archer = (s->unit_type[a] == UNIT_ARCHER);
        int is_skirm_jav = (!is_archer && s->unit_type[a] == UNIT_INFANTRY &&
                            ma_rng && ma_rng->doctrine == DRILL_SKIRMISH);
        if (!is_archer && !is_skirm_jav) continue;
        if (is_archer && s->ammo[a] <= 0) continue;

        float axp = s->x[a];
        float ayp = s->y[a];
        /* High ground extends effective range (+3.0 m per meter of elevation, capped at +12 m -> 40 m max) */
        float min_r_cur = is_archer ? min_r : (3.2f * S);
        float min_r2_cur = min_r_cur * min_r_cur;
        float elev_bonus_m = fminf(is_archer ? 12.0f : 4.5f, fmaxf(0.0f, s->z[a] * (is_archer ? 3.0f : 1.5f)));
        float max_r_m = (is_archer ? 28.0f : 14.5f) + elev_bonus_m;
        float max_r = max_r_m * S;
        float max_r2 = max_r * max_r;

        /* Pick an enemy mob in range first (O(MOB_MAX)) for fast O(1) volley targeting.
           If the player explicitly targeted a mob (even a routing one!), prioritize it. */
        int best_mob = -1;
        int explicit_target = 0;
        float tcx = 0.0f, tcy = 0.0f;
        if (ma_rng && ma_rng->target_mob != MOB_NONE && mob_ok(w, ma_rng->target_mob)) {
            const Mob *tm = &w->mobs[ma_rng->target_mob];
            if (tm->faction != 0 && tm->faction != s->faction[a]) {
                float sx = 0.0f, sy = 0.0f;
                int live_n = 0;
                for (size_t b = 0; b < s->count && b < w->map_cap; ++b) {
                    if (w->agent_mob[b] == ma_rng->target_mob &&
                        (s->state[b] == AGENT_ACTIVE || s->state[b] == AGENT_ROUTING)) {
                        sx += s->x[b];
                        sy += s->y[b];
                        live_n++;
                    }
                }
                if (live_n > 0) {
                    float ex = sx / (float)live_n;
                    float ey = sy / (float)live_n;
                    float md2 = (ex - axp) * (ex - axp) + (ey - ayp) * (ey - ayp);
                    if (md2 >= min_r2_cur * 0.35f && md2 < max_r2 * 1.45f) {
                        best_mob = ma_rng->target_mob;
                        explicit_target = 1;
                        tcx = ex;
                        tcy = ey;
                    }
                }
            }
        }
        if (best_mob < 0) {
            float best_score = -1e9f;
            for (int j = 0; j < MOB_MAX; ++j) {
                const Mob *em = &w->mobs[j];
                if (!em->alive || em->faction == 0 || em->faction == s->faction[a] || em->centroid_n <= 0) continue;
                float mdx = em->centroid_x - axp;
                float mdy = em->centroid_y - ayp;
                float md2 = mdx * mdx + mdy * mdy;
                if (md2 >= min_r2_cur * 0.4f && md2 < max_r2 * 1.35f) {
                    /* Prefer unengaged archers/cavalry/reserves; strongly avoid friendly-locked melee */
                    float prio = -sqrtf(md2) / S;
                    if (em->unit_type == UNIT_ARCHER) prio += 6.0f;
                    if (em->unit_type == UNIT_CAVALRY) prio += 7.0f;
                    if (em->mode == MODE_FORMATION && em->form_shape == FORM_SQUARE) prio += 6.0f;
                    if (em->mode == MODE_FORMATION && em->form_shape == FORM_SKIRMISH) prio -= 8.0f;
                    int mob_ff = ranged_nearby_friendlies(w, em->centroid_x, em->centroid_y,
                                                          s->faction[a], 2.8f * S, NULL);
                    if (mob_ff >= 2) prio -= 22.0f;
                    if (prio > best_score) {
                        best_score = prio;
                        best_mob = j;
                    }
                }
            }
            if (best_mob >= 0) {
                tcx = w->mobs[best_mob].centroid_x;
                tcy = w->mobs[best_mob].centroid_y;
            }
        }
        if (best_mob < 0) continue;

        /* Sample CSR neighborhood around the target mob's centroid to pick a real soldier */
        int cx = (int)(tcx * inv_cell);
        int cy = (int)(tcy * inv_cell);
        if (cx < 0) cx = 0; else if (cx >= cw) cx = cw - 1;
        if (cy < 0) cy = 0; else if (cy >= ch) cy = ch - 1;
        int scan_r = explicit_target ? 6 : 4;
        int y0 = cy - scan_r; if (y0 < 0) y0 = 0;
        int y1 = cy + scan_r; if (y1 >= ch) y1 = ch - 1;
        int x0 = cx - scan_r; if (x0 < 0) x0 = 0;
        int x1 = cx + scan_r; if (x1 >= cw) x1 = cw - 1;

        size_t target = s->count;
        int seen = 0;
        for (int gy = y0; gy <= y1; ++gy) {
            int row = gy * cw;
            for (int gx = x0; gx <= x1; ++gx) {
                int end = w->csr_start[row + gx + 1];
                for (int k = w->csr_start[row + gx]; k < end; ++k) {
                    if (w->csr_faction[k] == 0 || w->csr_faction[k] == s->faction[a]) continue;
                    size_t b = (size_t)w->csr_agents[k];
                    if (explicit_target) {
                        if (b >= w->map_cap || w->agent_mob[b] != best_mob) continue;
                        if (s->state[b] != AGENT_ACTIVE && s->state[b] != AGENT_ROUTING) continue;
                    } else {
                        if (s->state[b] != AGENT_ACTIVE) continue;
                    }
                    float dx = w->csr_x[k] - axp;
                    float dy = w->csr_y[k] - ayp;
                    float d2 = dx * dx + dy * dy;
                    if (d2 < min_r2_cur || d2 > max_r2) continue;
                    /* Bush & forest ambush concealment: distant archers cannot spot concealed soldiers
                       unless they are actively fighting/firing or within close spotting range */
                    if (w->terrain_type && s->atk_anim_t[b] <= 0.0f) {
                        uint8_t bsurf = world_terrain_type_at(w, w->csr_x[k], w->csr_y[k]);
                        if (bsurf == TERRAIN_BUSH && d2 > (12.5f * S) * (12.5f * S)) continue;
                        if (bsurf == TERRAIN_FOREST && d2 > (15.5f * S) * (15.5f * S)) continue;
                    }
                    /* Autonomous archer fire avoids shooting directly into dense friendly-occupied melee */
                    if (is_archer && !explicit_target &&
                        ranged_nearby_friendlies(w, w->csr_x[k], w->csr_y[k],
                                                 s->faction[a], ff_rad_px, NULL) >= 2) {
                        continue;
                    }
                    seen++;
                    /* Reservoir sample deterministically across visible enemy ranks */
                    if (target == s->count || world_randf(w) * (float)seen < 1.0f) {
                        target = b;
                    }
                }
            }
        }
        if (target >= s->count) continue;

        /* True 2.5D LOS check: walls, castle towers, ridge crests & dense woods block arrows */
        if (has_walls && !walls_los_clear(w->walls, axp, ayp, s->x[target], s->y[target])) continue;
        if (w->castle_tower_count > 0 && !castle_towers_los_clear(w, axp, ayp, s->x[target], s->y[target])) continue;
        if (w->terrain_enabled && !world_terrain_los_clear(w, axp, ayp, 1.85f,
                                                           s->x[target], s->y[target], 1.65f)) {
            continue;
        }
        int forest_ray = count_forest_cells_on_ray(w, axp, ayp, s->x[target], s->y[target]);
        if (forest_ray >= 6) continue; /* deep woodland completely screens long-range volleys */

        float dx = s->x[target] - axp;
        float dy = s->y[target] - ayp;
        float d = sqrtf(dx * dx + dy * dy);
        if (d < 1e-4f) continue;
        float nx = dx / d;
        float ny = dy / d;

        /* Compute target facing & check melee-clash hold-fire / friendly-fire discipline */
        float bfx = cosf(s->theta[target]);
        float bfy = sinf(s->theta[target]);
        float facing_dot = (-nx) * bfx + (-ny) * bfy;
        size_t ff_agent = s->count;
        int ff_near = is_archer ? ranged_nearby_friendlies(w, s->x[target], s->y[target],
                                                           s->faction[a], ff_rad_px, &ff_agent) : 0;
        if (is_archer && !explicit_target && ff_near > 0) {
            if (ff_near >= 2) continue; /* hold fire into dense friendly melee */
            if (facing_dot > 0.25f && world_randf(w) < 0.75f) continue; /* cautious over-shoulder fire */
        }

        /* Orient toward firing direction, consume quiver ammo & draw stamina, reset cooldown */
        s->theta[a] = atan2f(ny, nx);
        s->atk_anim_t[a] = 0.14f;
        s->atk_anim_dir[a] = s->theta[a];
        if (is_archer) {
            if (s->ammo[a] > 0) s->ammo[a]--;
            float draw_fat = (s->stamina[a] < 0.35f) ? 1.30f :
                             ((s->stamina[a] < 0.60f) ? 1.12f : 1.0f);
            s->attack_cd[a] = (1.60f + world_randf(w) * 0.50f) * draw_fat;
            s->stamina[a] = fmaxf(0.15f, s->stamina[a] - 0.040f);
        } else {
            float jav_fat = (s->stamina[a] < 0.35f) ? 1.35f : 1.0f;
            s->attack_cd[a] = (2.15f + world_randf(w) * 0.60f) * jav_fat;
            s->stamina[a] = fmaxf(0.15f, s->stamina[a] - 0.030f);
        }

        /* Record visual arrow/javelin tracer with distance-scaled ballistic flight time */
        shot_seq++;
        if ((shot_seq % trace_stride) == 0 && w->arrow_count < ARROW_MAX) {
            ArrowTrace *at = &w->arrows[w->arrow_count++];
            float dur = fmaxf(0.24f, fminf(0.80f, (d / S) / 28.0f));
            at->x0 = axp;
            at->y0 = ayp;
            at->x1 = s->x[target];
            at->y1 = s->y[target];
            at->duration = dur;
            at->ttl = dur;
            at->faction = s->faction[a];
        }

        /* Hit chance scales with range, high-ground plunging fire, formation density & foliage cover */
        Mob *mb = (target < w->map_cap) ? mob_ptr(w, w->agent_mob[target]) : NULL;
        int t_in_form = (mb && mb->mode == MODE_FORMATION && s->state[target] == AGENT_ACTIVE);
        int t_shape = t_in_form ? mb->form_shape : -1;

        float dz = s->z[a] - s->z[target];
        float hit_p = (is_archer ? 0.44f : 0.48f) + fmaxf(-0.10f, fminf(0.16f, dz * 0.07f)) - 0.14f * (d / max_r);
        if (t_shape == FORM_SQUARE)        hit_p *= 1.35f; /* dense stationary box */
        else if (t_shape == FORM_LINE || t_shape == FORM_WEDGE) hit_p *= 1.25f; /* packed ranks */
        else if (t_shape == FORM_SKIRMISH) hit_p *= 0.45f; /* loose staggered screen evades volleys */
        if (s->unit_type[target] == UNIT_CAVALRY) hit_p *= 1.25f; /* horse + rider is a large target */
        if (w->terrain_type) {
            uint8_t tsurf = world_terrain_type_at(w, s->x[target], s->y[target]);
            if (tsurf == TERRAIN_FOREST) hit_p *= 0.56f;      /* overhead boughs intercept arrows */
            else if (tsurf == TERRAIN_BUSH) hit_p *= 0.68f;   /* brush thickets deflect/conceal */
            if (forest_ray > 0) {
                for (int fi = 0; fi < forest_ray; ++fi) hit_p *= 0.88f;
            }
        }
        if (hit_p > 0.88f) hit_p = 0.88f;
        if (world_randf(w) > hit_p) continue;

        float elev_mult = 1.0f + fmaxf(-0.15f, fminf(0.30f, dz * 0.18f));
        float base_dmg = 17.0f + world_randf(w) * 8.0f;

        /* Friendly-fire risk when loosing arrows into friendly-occupied melee */
        size_t victim = target;
        float arc_mult = 1.0f;
        float morale_shock = 0.025f;
        int friendly_hit = 0;
        if (is_archer && ff_near > 0 && ff_agent < s->count) {
            float ff_prob = explicit_target
                          ? fminf(0.42f, 0.14f * (float)ff_near)
                          : ((facing_dot > 0.25f) ? 0.22f : 0.12f);
            if (world_randf(w) < ff_prob) {
                victim = ff_agent;
                friendly_hit = 1;
                arc_mult = 0.70f;
                morale_shock = 0.040f;
            }
        }

        if (!friendly_hit) {
            /* Sharp frontal shield-wall mitigation vs. full flank/rear/unshielded/cavalry lethality */
            int t_shielded_inf = (t_in_form && s->unit_type[target] == UNIT_INFANTRY &&
                                  t_shape != FORM_SKIRMISH);
            int t_braced = (mb && mb->doctrine == DRILL_BRACE);
            if (t_shielded_inf && t_shape == FORM_RING) {
                /* 360-deg testudo/shield circle overhead cover (~82% mitigation for arrows) */
                arc_mult = is_archer ? 0.18f : 0.42f;
                morale_shock = is_archer ? 0.012f : 0.016f;
                s->block_anim_t[victim] = 0.12f;
            } else if (t_shielded_inf && t_shape == FORM_SQUARE) {
                /* 4-faced shielded square (~80% mitigation for arrows, light suppression) */
                arc_mult = is_archer ? 0.20f : 0.48f;
                morale_shock = is_archer ? 0.018f : 0.026f;
                s->block_anim_t[victim] = 0.12f;
            } else if (facing_dot < -0.20f) {
                /* Rear arc: unshielded back, devastating lethality & morale shock */
                arc_mult = 1.85f;
                morale_shock = 0.095f;
            } else if (facing_dot < 0.35f) {
                /* Flank arc: shields turned away, strong damage & morale shock */
                arc_mult = 1.55f;
                morale_shock = 0.070f;
            } else if (t_shielded_inf) {
                /* Frontal arc of shielded infantry: sharp arrow block + light suppression;
                   heavy javelins partially pierce/weigh down frontal shields */
                s->block_anim_t[victim] = 0.12f;
                if (!is_archer) {
                    arc_mult = 0.52f;
                    morale_shock = 0.022f;
                } else if (t_braced) {
                    arc_mult = 0.16f;      /* 84% arrow mitigation in DRILL_BRACE */
                    morale_shock = 0.014f;
                } else {
                    arc_mult = 0.26f;      /* 74% arrow mitigation in FORM_LINE */
                    morale_shock = 0.016f;
                }
            } else {
                /* Unshielded frontal targets: enemy archers, skirmishers, cavalry, or broken ranks */
                arc_mult = 1.00f;
                morale_shock = (s->unit_type[target] == UNIT_CAVALRY) ? 0.040f : 0.030f;
            }
        }

        float dmg = base_dmg * arc_mult * elev_mult;
        if (s->role[victim] == ROLE_KING) {
            /* Stray arrows cannot kill or capture the King from afar */
            s->hp[victim] = fmaxf(100.0f, s->hp[victim] - dmg * 0.08f);
        } else {
            s->hp[victim] -= dmg;
        }
        s->panic[victim] = fminf(1.0f, s->panic[victim] + morale_shock * elev_mult);
        if (s->hp[victim] <= 0.0f && s->role[victim] != ROLE_KING) {
            s->hp[victim] = 0.0f;
            s->state[victim] = AGENT_DEAD;
            s->vx[victim] = 0.0f;
            s->vy[victim] = 0.0f;
            s->death_anim_t[victim] = 0.35f;
            s->death_dx[victim] = nx * (0.45f * S);
            s->death_dy[victim] = ny * (0.45f * S);
            corpse_density_add(w, s->x[victim], s->y[victim]);
            if (s->role[victim] == ROLE_LEADER) {
                Mob *mt_ldr = (victim < w->map_cap) ? mob_ptr(w, w->agent_mob[victim]) : NULL;
                if (mt_ldr && mt_ldr->leader_shock_timer < 5.0f) mt_ldr->leader_shock_timer = 5.0f;
            }
        }
    }
}

static int cmd_agent_claimed(const World *w, int agent) {
    for (int i = 0; i < w->cmd_count; ++i) {
        if (w->cmd_nodes[i].alive && w->cmd_nodes[i].leader_agent == agent) return 1;
    }
    return 0;
}

static int cmd_node_owns_mob(const World *w, int anc_id, MobId mob_id) {
    if (mob_id == MOB_NONE) return 0;
    for (int i = 0; i < w->cmd_count; ++i) {
        const CommandNode *n = &w->cmd_nodes[i];
        if (!n->alive || n->mob_id != mob_id) continue;
        int cur = i;
        while (cur != CMD_NONE) {
            if (cur == anc_id) return 1;
            cur = w->cmd_nodes[cur].parent_id;
        }
    }
    return 0;
}

static int cmd_pick_leader(World *w, int node_id) {
    if (node_id < 0 || node_id >= w->cmd_count) return -1;
    CommandNode *cn = &w->cmd_nodes[node_id];
    Swarm *s = w->swarm;
    int best = -1;
    float best_score = -1.0f;
    for (size_t a = 0; a < s->count && a < w->map_cap; ++a) {
        if (s->state[a] != AGENT_ACTIVE) continue;
        MobId mid = w->agent_mob[a];
        if (cn->mob_id != MOB_NONE) {
            if (mid != cn->mob_id) continue;
        } else {
            if (!cmd_node_owns_mob(w, node_id, mid)) continue;
        }
        if (s->role[a] == ROLE_KING) continue;
        if (cmd_agent_claimed(w, (int)a)) continue;
        float score = s->hp[a] + (s->role[a] == ROLE_LEADER ? 500.0f : 0.0f);
        if (score > best_score) {
            best_score = score;
            best = (int)a;
        }
    }
    if (best >= 0) {
        s->role[(size_t)best] = ROLE_LEADER;
        if (s->hp[(size_t)best] < 160.0f) s->hp[(size_t)best] = 160.0f;
    }
    return best;
}

int world_cmd_create(World *w, int parent_id, int tier, uint8_t faction,
                     MobId mob_id, int leader_agent, float relay_delay_s) {
    if (!w) return CMD_NONE;
    int id = CMD_NONE;
    for (int i = 0; i < w->cmd_count; ++i) {
        if (!w->cmd_nodes[i].alive) {
            id = i;
            break;
        }
    }
    if (id == CMD_NONE) {
        if (w->cmd_count >= CMD_MAX) return CMD_NONE;
        id = w->cmd_count++;
    }
    CommandNode *cn = &w->cmd_nodes[id];
    memset(cn, 0, sizeof(*cn));
    cn->alive = 1;
    cn->parent_id = (parent_id >= 0 && parent_id < w->cmd_count && parent_id != id &&
                     w->cmd_nodes[parent_id].alive) ? parent_id : CMD_NONE;
    cn->tier = tier;
    cn->faction = faction;
    cn->mob_id = mob_id;
    cn->leader_agent = leader_agent;
    cn->relay_delay_s = relay_delay_s > 0.0f ? relay_delay_s : 0.0f;
    if (cn->leader_agent < 0 && mob_id != MOB_NONE) {
        cn->leader_agent = cmd_pick_leader(w, id);
    }
    return id;
}

int world_cmd_build_hierarchy(World *w, uint8_t faction, const MobId *mobs, int mob_count,
                              int group_by, int squad_size, float hop_delay_s) {
    if (!w || !mobs || mob_count <= 0) return CMD_NONE;
    Swarm *s = w->swarm;
    int next_gid = 0;
    for (size_t a = 0; a < s->count; ++a) {
        if (s->group_id[a] >= next_gid) next_gid = s->group_id[a] + 1;
    }

    int root_id;
    if (mob_count == 1) {
        root_id = world_cmd_create(w, CMD_NONE, TIER_ARMY, faction, mobs[0], -1, 0.0f);
        if (root_id != CMD_NONE) w->cmd_nodes[root_id].squad_size = squad_size;
    } else if (group_by <= 1 || group_by >= mob_count) {
        /* 2-tier flat army: General -> Companies directly */
        root_id = world_cmd_create(w, CMD_NONE, TIER_ARMY, faction, MOB_NONE, -1, 0.0f);
        for (int i = 0; i < mob_count; ++i) {
            int cid = world_cmd_create(w, root_id, TIER_COMPANY, faction, mobs[i], -1, hop_delay_s);
            if (cid != CMD_NONE) w->cmd_nodes[cid].squad_size = squad_size;
        }
        if (root_id != CMD_NONE && w->cmd_nodes[root_id].leader_agent < 0) {
            w->cmd_nodes[root_id].leader_agent = cmd_pick_leader(w, root_id);
        }
    } else {
        /* 3-tier Kingdom hierarchy: General -> Regiments (group_by) -> Companies */
        root_id = world_cmd_create(w, CMD_NONE, TIER_ARMY, faction, MOB_NONE, -1, 0.0f);
        for (int g = 0; g < mob_count; g += group_by) {
            int rid = world_cmd_create(w, root_id, TIER_REGIMENT, faction, MOB_NONE, -1, hop_delay_s);
            int end = g + group_by;
            if (end > mob_count) end = mob_count;
            for (int i = g; i < end; ++i) {
                int cid = world_cmd_create(w, rid, TIER_COMPANY, faction, mobs[i], -1, hop_delay_s);
                if (cid != CMD_NONE) w->cmd_nodes[cid].squad_size = squad_size;
            }
            if (rid != CMD_NONE && w->cmd_nodes[rid].leader_agent < 0) {
                w->cmd_nodes[rid].leader_agent = cmd_pick_leader(w, rid);
            }
        }
        if (root_id != CMD_NONE && w->cmd_nodes[root_id].leader_agent < 0) {
            w->cmd_nodes[root_id].leader_agent = cmd_pick_leader(w, root_id);
        }
    }

    /* Partition leaf company soldiers into micro-squads (e.g. 5-man Go) via Swarm.group_id */
    if (squad_size >= 2) {
        for (int i = 0; i < mob_count; ++i) {
            int in_sq = 0;
            for (size_t a = 0; a < s->count && a < w->map_cap; ++a) {
                if (w->agent_mob[a] != mobs[i] || s->state[a] != AGENT_ACTIVE) continue;
                s->group_id[a] = next_gid % GROUP_MAX;
                in_sq++;
                if (in_sq >= squad_size) {
                    in_sq = 0;
                    next_gid++;
                }
            }
            if (in_sq > 0) next_gid++;
        }
    }
    return root_id;
}

void world_cmd_clear_faction(World *w, uint8_t faction) {
    if (!w) return;
    Swarm *s = w->swarm;
    if (s) {
        for (size_t a = 0; a < s->count; ++a) {
            if (faction == 0 || s->faction[a] == faction) {
                s->group_id[a] = -1;
            }
        }
    }
    if (faction == 0) {
        w->cmd_count = 0;
        for (int i = 0; i < w->wego_order_count; ++i) {
            w->wego_orders[i].cmd_node = CMD_NONE;
        }
        return;
    }
    int remap[CMD_MAX];
    int dst = 0;
    for (int i = 0; i < w->cmd_count; ++i) {
        if (w->cmd_nodes[i].alive && w->cmd_nodes[i].faction != faction) {
            remap[i] = dst;
            if (dst != i) w->cmd_nodes[dst] = w->cmd_nodes[i];
            dst++;
        } else {
            remap[i] = CMD_NONE;
        }
    }
    for (int i = 0; i < dst; ++i) {
        int p = w->cmd_nodes[i].parent_id;
        w->cmd_nodes[i].parent_id = (p >= 0 && p < w->cmd_count) ? remap[p] : CMD_NONE;
    }
    for (int i = 0; i < w->wego_order_count; ++i) {
        int cn = w->wego_orders[i].cmd_node;
        if (cn >= 0 && cn < w->cmd_count) {
            w->wego_orders[i].cmd_node = remap[cn];
        }
    }
    w->cmd_count = dst;
}

int world_cmd_find_mob(const World *w, MobId mob_id) {
    if (!w || mob_id == MOB_NONE) return CMD_NONE;
    for (int i = 0; i < w->cmd_count; ++i) {
        if (w->cmd_nodes[i].alive && w->cmd_nodes[i].mob_id == mob_id) return i;
    }
    return CMD_NONE;
}

float world_cmd_node_relay_delay(const World *w, int node_id) {
    if (!w || node_id < 0 || node_id >= w->cmd_count || !w->cmd_nodes[node_id].alive) return 0.0f;
    float delay = 0.0f;
    int cur = node_id;
    int guard = 0;
    while (cur != CMD_NONE && guard < CMD_MAX) {
        const CommandNode *hop = &w->cmd_nodes[cur];
        if (!hop->alive) break;
        float mult = (hop->leader_agent < 0 || hop->succession_timer > 0.0f) ? 2.5f : 1.0f;
        delay += hop->relay_delay_s * mult;
        cur = hop->parent_id;
        guard++;
    }
    return delay;
}

int world_cmd_faction_count(const World *w, uint8_t faction) {
    if (!w) return 0;
    int n = 0;
    for (int i = 0; i < w->cmd_count; ++i) {
        if (w->cmd_nodes[i].alive && (faction == 0 || w->cmd_nodes[i].faction == faction)) n++;
    }
    return n;
}

void world_cmd_issue_order(World *w, int node_id, Vec2 anchor, float facing_rad,
                           int shape, float frontage_m, int target_ranks,
                           float spacing_m, int doctrine) {
    if (!w || node_id < 0 || node_id >= w->cmd_count || !w->cmd_nodes[node_id].alive) return;
    int leaves[CMD_MAX];
    float delays[CMD_MAX];
    int leaf_n = 0;

    for (int i = 0; i < w->cmd_count; ++i) {
        CommandNode *cn = &w->cmd_nodes[i];
        if (!cn->alive || cn->mob_id == MOB_NONE) continue;
        /* Walk up to see if node_id is an ancestor (or self), accumulating relay hops */
        int cur = i;
        float delay = 0.0f;
        int match = 0;
        while (cur != CMD_NONE) {
            if (cur == node_id) {
                match = 1;
                break;
            }
            CommandNode *hop = &w->cmd_nodes[cur];
            float mult = (hop->leader_agent < 0 || hop->succession_timer > 0.0f) ? 2.5f : 1.0f;
            delay += hop->relay_delay_s * mult;
            cur = hop->parent_id;
        }
        if (match && leaf_n < CMD_MAX) {
            leaves[leaf_n] = i;
            delays[leaf_n] = delay;
            leaf_n++;
        }
    }
    if (leaf_n == 0) return;

    float S = w->px_per_meter > 0.1f ? w->px_per_meter : 25.0f;
    float fx = cosf(facing_rad);
    float fy = sinf(facing_rad);
    float rx = -fy;
    float ry = fx;
    float per_front = (frontage_m > 0.1f) ? (frontage_m / (float)leaf_n) : 0.0f;
    float lat_step_m = (per_front > 0.1f) ? (per_front + 1.2f) : fmaxf(4.5f, spacing_m * 6.0f);

    for (int k = 0; k < leaf_n; ++k) {
        CommandNode *cn = &w->cmd_nodes[leaves[k]];
        float lat_px = ((float)k - 0.5f * (float)(leaf_n - 1)) * lat_step_m * S;
        cn->has_pending = 1;
        cn->pending_timer = delays[k];
        cn->pending_anchor = vec2(anchor.x + rx * lat_px, anchor.y + ry * lat_px);
        cn->pending_facing = facing_rad;
        cn->pending_shape = shape;
        cn->pending_frontage_m = per_front;
        cn->pending_ranks = target_ranks;
        cn->pending_spacing_m = spacing_m;
        cn->pending_doctrine = doctrine;
    }
}

int world_cmd_count(const World *w) {
    return w ? w->cmd_count : 0;
}

int world_cmd_leader(const World *w, int node_id) {
    if (!w || node_id < 0 || node_id >= w->cmd_count || !w->cmd_nodes[node_id].alive) return -1;
    return w->cmd_nodes[node_id].leader_agent;
}

int world_cmd_pending(const World *w, int node_id) {
    if (!w || node_id < 0 || node_id >= w->cmd_count || !w->cmd_nodes[node_id].alive) return 0;
    return w->cmd_nodes[node_id].has_pending;
}

uint32_t world_cmd_orders_executed(const World *w, int node_id) {
    if (!w || node_id < 0 || node_id >= w->cmd_count || !w->cmd_nodes[node_id].alive) return 0u;
    return w->cmd_nodes[node_id].orders_executed;
}

uint32_t world_cmd_leader_losses(const World *w, int node_id) {
    if (!w || node_id < 0 || node_id >= w->cmd_count || !w->cmd_nodes[node_id].alive) return 0u;
    return w->cmd_nodes[node_id].leader_losses;
}

static void tick_command_hierarchy(World *w) {
    if (!w || w->cmd_count <= 0) return;
    Swarm *s = w->swarm;
    float S = w->px_per_meter > 0.1f ? w->px_per_meter : 25.0f;

    /* 1. Detect leader deaths -> decapitation shock (attenuated by living intermediate officers & Go squads) */
    for (int i = 0; i < w->cmd_count; ++i) {
        CommandNode *cn = &w->cmd_nodes[i];
        if (!cn->alive) continue;
        if (cn->leader_agent >= 0) {
            size_t la = (size_t)cn->leader_agent;
            if (la >= s->count || s->state[la] != AGENT_ACTIVE) {
                cn->leader_agent = -1;
                cn->leader_losses++;
                cn->succession_timer = 3.5f;
                /* Apply decapitation shock to all subordinate leaf companies in subtree */
                float base_shock = (cn->tier >= TIER_ARMY) ? 0.48f : (cn->tier == TIER_REGIMENT ? 0.30f : 0.20f);
                for (int j = 0; j < w->cmd_count; ++j) {
                    CommandNode *leaf = &w->cmd_nodes[j];
                    if (!leaf->alive || leaf->mob_id == MOB_NONE) continue;
                    int cur = j;
                    int living_buffers = 0;
                    int under = 0;
                    while (cur != CMD_NONE) {
                        if (cur == i) { under = 1; break; }
                        if (w->cmd_nodes[cur].leader_agent >= 0) living_buffers++;
                        cur = w->cmd_nodes[cur].parent_id;
                    }
                    if (!under) continue;
                    float shock = base_shock;
                    for (int b = 0; b < living_buffers; ++b) shock *= 0.38f;
                    if (leaf->squad_size >= 2) shock *= 0.72f; /* 5-man Go squad local cohesion buffer */
                    Mob *lm = mob_ptr(w, leaf->mob_id);
                    if (lm && shock >= 0.12f && lm->leader_shock_timer < 5.0f) {
                        lm->leader_shock_timer = 5.0f;
                    }
                    for (size_t a = 0; a < s->count && a < w->map_cap; ++a) {
                        if (w->agent_mob[a] != leaf->mob_id || s->state[a] != AGENT_ACTIVE) continue;
                        s->panic[a] = fminf(1.0f, s->panic[a] + shock);
                    }
                }
            }
        } else if (cn->succession_timer > 0.0f) {
            cn->succession_timer -= PHYSICS_DT;
            if (cn->succession_timer <= 0.0f) {
                cn->succession_timer = 0.0f;
                cn->leader_agent = cmd_pick_leader(w, i);
            }
        }
    }

    /* 2. Tick & execute delayed cascading orders */
    for (int i = 0; i < w->cmd_count; ++i) {
        CommandNode *cn = &w->cmd_nodes[i];
        if (!cn->alive || !cn->has_pending || cn->mob_id == MOB_NONE) continue;
        cn->pending_timer -= PHYSICS_DT;
        if (cn->pending_timer <= 0.0f) {
            cn->has_pending = 0;
            cn->pending_timer = 0.0f;
            mob_set_formation_auto(w, cn->mob_id, cn->pending_anchor, cn->pending_facing,
                                   cn->pending_shape, cn->pending_frontage_m,
                                   cn->pending_ranks, cn->pending_spacing_m);
            mob_set_doctrine(w, cn->mob_id, cn->pending_doctrine);
            cn->orders_executed++;
        }
    }

    /* 3. Commander morale aura & rallying (5 Hz) */
    if ((w->step_count % 20) == 0) {
        float aura_r2 = (6.0f * S) * (6.0f * S);
        for (int i = 0; i < w->cmd_count; ++i) {
            CommandNode *cn = &w->cmd_nodes[i];
            if (!cn->alive || cn->leader_agent < 0) continue;
            size_t la = (size_t)cn->leader_agent;
            if (la >= s->count || s->state[la] != AGENT_ACTIVE) continue;
            float lx = s->x[la];
            float ly = s->y[la];
            float calm = (cn->tier >= TIER_REGIMENT) ? 0.020f : 0.012f;
            for (size_t a = 0; a < s->count && a < w->map_cap; ++a) {
                if (s->faction[a] != cn->faction) continue;
                if (s->state[a] != AGENT_ACTIVE && s->state[a] != AGENT_ROUTING) continue;
                float dx = s->x[a] - lx;
                float dy = s->y[a] - ly;
                if (dx * dx + dy * dy <= aura_r2) {
                    s->panic[a] = fmaxf(0.0f, s->panic[a] - calm);
                    if (cn->tier >= TIER_REGIMENT && s->state[a] == AGENT_ROUTING && s->panic[a] < 0.40f) {
                        rally_agent_to_mob(w, a); /* rallied by living senior commander */
                    }
                }
            }
        }
    }
}

void world_set_deploy_zone(World *w, uint8_t faction, Region zone) {
    if (!w || (faction != 1 && faction != 2)) return;
    if (zone.w < 1.0f || zone.h < 1.0f) return;
    w->deploy_zone[faction] = zone;
    w->has_deploy_zone[faction] = 1;
}

void world_deploy_zone(const World *w, uint8_t faction, Region *out) {
    if (!out) return;
    if (w && (faction == 1 || faction == 2) && w->has_deploy_zone[faction]) {
        *out = w->deploy_zone[faction];
        return;
    }
    float margin_x = 48.0f;
    float margin_y = 56.0f;
    float h = (float)WIN_HEIGHT - 2.0f * margin_y;
    float west_hi = 0.31f * (float)WIN_WIDTH;
    float east_lo = 0.69f * (float)WIN_WIDTH;
    if (faction == 1) {
        *out = region_rect(margin_x, margin_y, west_hi - margin_x, h);
    } else if (faction == 2) {
        *out = region_rect(east_lo, margin_y, ((float)WIN_WIDTH - margin_x) - east_lo, h);
    } else {
        *out = region_rect(margin_x, margin_y, (float)WIN_WIDTH - 2.0f * margin_x, h);
    }
}

void world_set_faction_role(World *w, uint8_t faction, int role) {
    if (!w || (faction != 1 && faction != 2)) return;
    if (role != FACTION_ROLE_SYMMETRIC && role != FACTION_ROLE_ATTACKER && role != FACTION_ROLE_DEFENDER) {
        role = FACTION_ROLE_SYMMETRIC;
    }
    w->faction_role[faction] = role;
}

int world_faction_role(const World *w, uint8_t faction) {
    if (!w || (faction != 1 && faction != 2)) return FACTION_ROLE_SYMMETRIC;
    return w->faction_role[faction];
}

void world_set_timeout_winner(World *w, int faction) {
    if (!w) return;
    if (faction != 0 && faction != 1 && faction != 2) faction = 0;
    w->timeout_winner = faction;
}

int world_timeout_winner(const World *w) {
    return w ? w->timeout_winner : 0;
}

int world_battle_winner(const World *w, int timed_out, int *out_outcome) {
    if (out_outcome) *out_outcome = OUTCOME_ONGOING;
    if (!w) return 0;

    if (world_king_captured(w, 2)) {
        if (out_outcome) *out_outcome = OUTCOME_KING_CAPTURE;
        return 1;
    }
    if (world_king_captured(w, 1)) {
        if (out_outcome) *out_outcome = OUTCOME_KING_CAPTURE;
        return 2;
    }

    int b_combat = 0, r_combat = 0, b_total = 0, r_total = 0;
    if (w->swarm) {
        const Swarm *s = w->swarm;
        for (size_t a = 0; a < s->count; ++a) {
            if (s->faction[a] == 1) {
                if (s->role[a] != ROLE_KING) {
                    b_total++;
                    if (s->state[a] == AGENT_ACTIVE) b_combat++;
                }
            } else if (s->faction[a] == 2) {
                if (s->role[a] != ROLE_KING) {
                    r_total++;
                    if (s->state[a] == AGENT_ACTIVE) r_combat++;
                }
            }
        }
    }
    if (r_total > 0 && r_combat == 0 && b_combat > 0) {
        if (out_outcome) *out_outcome = OUTCOME_ARMY_WIPE;
        return 1;
    }
    if (b_total > 0 && b_combat == 0 && r_combat > 0) {
        if (out_outcome) *out_outcome = OUTCOME_ARMY_WIPE;
        return 2;
    }

    if (timed_out) {
        if (w->timeout_winner == 1 || w->timeout_winner == 2) {
            if (out_outcome) *out_outcome = OUTCOME_TIMEOUT_DEFENDER;
            return w->timeout_winner;
        }
        if (out_outcome) *out_outcome = OUTCOME_TIMEOUT_DRAW;
        return 0;
    }
    return 0;
}

void world_wego_set_phase(World *w, int phase, int turn_number, int steps_left) {
    if (!w) return;
    w->wego_phase = phase;
    w->wego_turn = turn_number;
    w->wego_steps_left = steps_left;
}

int world_wego_phase(const World *w) {
    return w ? w->wego_phase : WEGO_OFF;
}

int world_wego_turn(const World *w) {
    return w ? w->wego_turn : 0;
}

int world_wego_steps_left(const World *w) {
    return w ? w->wego_steps_left : 0;
}

void world_wego_clear_orders(World *w, uint8_t faction) {
    if (!w) return;
    if (faction == 0) {
        w->wego_order_count = 0;
        return;
    }
    int dst = 0;
    for (int i = 0; i < w->wego_order_count; ++i) {
        if (w->wego_orders[i].faction != faction) {
            w->wego_orders[dst++] = w->wego_orders[i];
        }
    }
    w->wego_order_count = dst;
}

void world_wego_cancel_mob(World *w, MobId mob_id) {
    if (!w || mob_id == MOB_NONE) return;
    int dst = 0;
    for (int i = 0; i < w->wego_order_count; ++i) {
        if (w->wego_orders[i].mob_id != mob_id) {
            w->wego_orders[dst++] = w->wego_orders[i];
        }
    }
    w->wego_order_count = dst;
}

int world_wego_queue_order(World *w, const WegoOrder *order) {
    if (!w || !order) return -1;
    /* Replace existing queued order for the same unit/node */
    for (int i = 0; i < w->wego_order_count; ++i) {
        WegoOrder *e = &w->wego_orders[i];
        if (e->faction == order->faction &&
            ((order->cmd_node != CMD_NONE && e->cmd_node == order->cmd_node) ||
             (order->cmd_node == CMD_NONE && e->cmd_node == CMD_NONE && e->mob_id == order->mob_id))) {
            *e = *order;
            e->active = 1;
            return i;
        }
    }
    if (w->wego_order_count >= 64) return -1;
    int idx = w->wego_order_count++;
    w->wego_orders[idx] = *order;
    w->wego_orders[idx].active = 1;
    return idx;
}

void world_wego_commit(World *w) {
    if (!w) return;
    for (int i = 0; i < w->wego_order_count; ++i) {
        const WegoOrder *o = &w->wego_orders[i];
        if (!o->active) continue;
        float sp = o->spacing_m > 0.35f ? o->spacing_m : 0.85f;
        int node = o->cmd_node;
        if (o->mob_id != MOB_NONE) {
            mob_set_target_mob(w, o->mob_id, o->has_target_mob ? o->target_mob : MOB_NONE);
        }
        if (node == CMD_NONE && o->mob_id != MOB_NONE) {
            if (o->delay_s <= 1.0e-4f) {
                mob_set_formation_auto(w, o->mob_id, o->anchor, o->facing_rad,
                                       o->shape, o->frontage_m, o->target_ranks, sp);
                mob_set_doctrine(w, o->mob_id, o->doctrine);
                continue;
            }
            /* Reuse or attach a 0-hop CommandNode for delayed direct-mob WEGO orders */
            for (int c = 0; c < w->cmd_count; ++c) {
                if (w->cmd_nodes[c].alive && w->cmd_nodes[c].mob_id == o->mob_id) {
                    node = c;
                    break;
                }
            }
            if (node == CMD_NONE) {
                node = world_cmd_create(w, CMD_NONE, TIER_COMPANY, o->faction, o->mob_id, -1, 0.0f);
            }
        }
        if (node != CMD_NONE) {
            world_cmd_issue_order(w, node, o->anchor, o->facing_rad,
                                  o->shape, o->frontage_m, o->target_ranks, sp, o->doctrine);
            /* Add player-specified timing delay on top of hierarchy relay delay */
            if (o->delay_s > 1.0e-4f) {
                for (int c = 0; c < w->cmd_count; ++c) {
                    CommandNode *cn = &w->cmd_nodes[c];
                    if (!cn->alive || !cn->has_pending || cn->mob_id == MOB_NONE) continue;
                    int cur = c;
                    while (cur != CMD_NONE) {
                        if (cur == node) {
                            cn->pending_timer += o->delay_s;
                            break;
                        }
                        cur = w->cmd_nodes[cur].parent_id;
                    }
                }
            }
        }
    }
}

int world_wego_order_count(const World *w) {
    return w ? w->wego_order_count : 0;
}

int world_wego_order_info(const World *w, int idx, WegoOrder *out) {
    if (!w || !out || idx < 0 || idx >= w->wego_order_count) return 0;
    *out = w->wego_orders[idx];
    return 1;
}

void world_wego_retain_unfulfilled(World *w, float min_dist_m) {
    if (!w) return;
    Swarm *s = w->swarm;
    float S = w->px_per_meter > 0.1f ? w->px_per_meter : 18.0f;
    float thresh_px = (min_dist_m > 0.0f ? min_dist_m : 2.0f) * S;
    float thresh2 = thresh_px * thresh_px;
    int dst = 0;
    for (int i = 0; i < w->wego_order_count; ++i) {
        WegoOrder o = w->wego_orders[i];
        if (!o.active) continue;
        float cx = 0.0f, cy = 0.0f;
        int ok = 0;
        if (o.mob_id != MOB_NONE) {
            const Mob *m = mob_ptr_c(w, o.mob_id);
            if (!m) continue;
            int cnt = 0;
            for (size_t a = 0; a < s->count && a < w->map_cap; ++a) {
                if (w->agent_mob[a] == o.mob_id && s->state[a] == AGENT_ACTIVE) {
                    cx += s->x[a];
                    cy += s->y[a];
                    cnt++;
                }
            }
            if (cnt > 0) {
                cx /= (float)cnt;
                cy /= (float)cnt;
                ok = 1;
            }
        } else if (o.cmd_node != CMD_NONE) {
            int la = world_cmd_leader(w, o.cmd_node);
            if (la >= 0 && (size_t)la < s->count && s->state[(size_t)la] == AGENT_ACTIVE) {
                cx = s->x[(size_t)la];
                cy = s->y[(size_t)la];
                ok = 1;
            }
        }
        if (!ok) continue;
        float dx = o.anchor.x - cx;
        float dy = o.anchor.y - cy;
        if (dx * dx + dy * dy > thresh2) {
            o.persisted = 1;
            o.delay_s = 0.0f;
            w->wego_orders[dst++] = o;
        }
    }
    w->wego_order_count = dst;
}

float mob_estimate_turn_reach_px(const World *w, MobId mob_id, int cmd_node,
                                 int shape, int doctrine, float delay_s,
                                 float *out_v_eff_px) {
    if (out_v_eff_px) *out_v_eff_px = 0.0f;
    if (!w) return 0.0f;
    const Swarm *s = w->swarm;
    float v_base = 0.0f;
    float avg_stam = 1.0f;
    if (mob_id != MOB_NONE) {
        const Mob *m = mob_ptr_c(w, mob_id);
        if (m) {
            float v_sum = 0.0f, st_sum = 0.0f;
            int cnt = 0;
            for (size_t a = 0; a < s->count && a < w->map_cap; ++a) {
                if (w->agent_mob[a] == mob_id && s->state[a] == AGENT_ACTIVE) {
                    v_sum += (s->v0[a] > 0.0f) ? s->v0[a] : m->params.v0;
                    st_sum += s->stamina[a];
                    cnt++;
                }
            }
            if (cnt > 0) {
                v_base = v_sum / (float)cnt;
                avg_stam = st_sum / (float)cnt;
            } else {
                v_base = m->params.v0;
            }
        }
    } else if (cmd_node >= 0 && cmd_node < w->cmd_count && w->cmd_nodes[cmd_node].alive) {
        /* Average base speed across leaf mobs owned by cmd_node */
        float v_sum = 0.0f, st_sum = 0.0f;
        int cnt = 0;
        for (int c = 0; c < w->cmd_count; ++c) {
            const CommandNode *cn = &w->cmd_nodes[c];
            if (!cn->alive || cn->mob_id == MOB_NONE) continue;
            int cur = c;
            int under = 0;
            while (cur != CMD_NONE) {
                if (cur == cmd_node) { under = 1; break; }
                cur = w->cmd_nodes[cur].parent_id;
            }
            if (!under) continue;
            const Mob *m = mob_ptr_c(w, cn->mob_id);
            if (!m) continue;
            v_sum += m->params.v0;
            cnt++;
        }
        if (cnt > 0) v_base = v_sum / (float)cnt;
        (void)st_sum;
    }
    if (v_base <= 1.0e-3f) {
        float S = w->px_per_meter > 0.1f ? w->px_per_meter : 18.0f;
        v_base = 2.0f * S;
    }
    float mult = 1.0f;
    if (shape == FORM_WEDGE)         mult *= 1.12f;
    else if (shape == FORM_SQUARE)   mult *= 0.50f;
    else if (shape == FORM_SKIRMISH) mult *= 1.10f;
    else if (shape == FORM_RING)     mult *= 0.45f;

    if (doctrine == DRILL_BRACE)         mult *= 0.55f;
    else if (doctrine == DRILL_PUSH)     mult *= 1.22f;
    else if (doctrine == DRILL_SKIRMISH) mult *= 1.05f;

    if (avg_stam < 0.0f) avg_stam = 0.0f;
    if (avg_stam > 1.0f) avg_stam = 1.0f;
    mult *= (0.75f + 0.25f * avg_stam);

    float v_eff = v_base * mult;
    if (out_v_eff_px) *out_v_eff_px = v_eff;

    float relay_delay_s = 0.0f;
    if (cmd_node >= 0 && cmd_node < w->cmd_count && w->cmd_nodes[cmd_node].alive) {
        float d_sum = 0.0f;
        int d_cnt = 0;
        for (int i = 0; i < w->cmd_count; ++i) {
            const CommandNode *cn = &w->cmd_nodes[i];
            if (!cn->alive || cn->mob_id == MOB_NONE) continue;
            int cur = i;
            float d_hop = 0.0f;
            int match = 0;
            while (cur != CMD_NONE) {
                if (cur == cmd_node) { match = 1; break; }
                const CommandNode *hop = &w->cmd_nodes[cur];
                float hm = (hop->leader_agent < 0 || hop->succession_timer > 0.0f) ? 2.5f : 1.0f;
                d_hop += hop->relay_delay_s * hm;
                cur = hop->parent_id;
            }
            if (match) { d_sum += d_hop; d_cnt++; }
        }
        if (d_cnt > 0) relay_delay_s = d_sum / (float)d_cnt;
    }

    float move_t = 4.0f - (delay_s > 0.0f ? delay_s : 0.0f) - relay_delay_s;
    if (move_t < 0.0f) move_t = 0.0f;
    return v_eff * move_t;
}

static void tick_target_pursuit(World *w) {
    if (!w->combat_enabled || (w->step_count % 20) != 0) return; /* 5 Hz explicit target tracking */
    Swarm *s = w->swarm;
    float S = w->px_per_meter > 0.1f ? w->px_per_meter : 25.0f;
    for (int id = 0; id < MOB_MAX; ++id) {
        Mob *m = &w->mobs[id];
        if (!m->alive || m->target_mob == MOB_NONE) continue;
        if (!mob_ok(w, m->target_mob)) {
            m->target_mob = MOB_NONE;
            continue;
        }
        float sx = 0.0f, sy = 0.0f;
        int live_n = 0;
        float near_x = 0.0f, near_y = 0.0f;
        float near_d2 = 1e18f;
        for (size_t b = 0; b < s->count && b < w->map_cap; ++b) {
            if (w->agent_mob[b] != m->target_mob) continue;
            if (s->state[b] != AGENT_ACTIVE && s->state[b] != AGENT_ROUTING) continue;
            sx += s->x[b];
            sy += s->y[b];
            live_n++;
            if (m->centroid_n > 0) {
                float dx = s->x[b] - m->centroid_x;
                float dy = s->y[b] - m->centroid_y;
                float d2 = dx * dx + dy * dy;
                if (d2 < near_d2) {
                    near_d2 = d2;
                    near_x = s->x[b];
                    near_y = s->y[b];
                }
            }
        }
        if (live_n == 0) {
            m->target_mob = MOB_NONE;
            continue;
        }
        float tx = sx / (float)live_n;
        float ty = sy / (float)live_n;
        /* When chasing scattered fleeing soldiers, bias toward the nearest fleeing target */
        if (near_d2 < 1e17f) {
            tx = 0.45f * tx + 0.55f * near_x;
            ty = 0.45f * ty + 0.55f * near_y;
        }
        tx = clamp_on_map_x(tx);
        ty = clamp_on_map_y(ty);
        if (m->unit_type == UNIT_ARCHER && mob_ammo_remaining(w, id) > 0) {
            if (m->mode == MODE_FORMATION && m->centroid_n > 0) {
                float dx = tx - m->centroid_x;
                float dy = ty - m->centroid_y;
                float dist = hypotf(dx, dy);
                if (dist > 1.0f) {
                    m->form_theta = atan2f(dy, dx);
                    if (dist > 22.0f * S) {
                        float adv = fminf(6.0f * S, dist - 19.0f * S);
                        m->form_x = clamp_on_map_x(m->centroid_x + (dx / dist) * adv);
                        m->form_y = clamp_on_map_y(m->centroid_y + (dy / dist) * adv);
                    }
                }
            }
        } else {
            if (m->mode == MODE_FORMATION) {
                float adx = tx - m->form_x;
                float ady = ty - m->form_y;
                if ((w->step_count % 25u) == 0u || adx * adx + ady * ady > (2.5f * S) * (2.5f * S)) {
                    m->form_x = tx;
                    m->form_y = ty;
                }
                if (m->centroid_n > 0) {
                    float dx = tx - m->centroid_x;
                    float dy = ty - m->centroid_y;
                    if (dx * dx + dy * dy > 4.0f) m->form_theta = atan2f(dy, dx);
                }
            } else if (m->mode == MODE_GOAL) {
                m->goal_x = tx;
                m->goal_y = ty;
            }
        }
    }
}

/* Visual-only Phase V2/V3 animation update: turn-rate limited render_facing with low-speed
   jitter deadzone, stride phase accumulation, and combat/death animation timer decay.
   Strictly read-only on physics/combat state and never touches RNG or world_state_hash. */
static void tick_visual_anims(World *w) {
    if (!w || !w->combat_enabled || !w->swarm) return;
    Swarm *s = w->swarm;
    float S = w->px_per_meter > 0.1f ? w->px_per_meter : 25.0f;
    float inv_S = 1.0f / S;

#ifdef _OPENMP
    #pragma omp parallel for schedule(static) if(s->count >= 128)
#endif
    for (size_t a = 0; a < s->count; ++a) {
        if (s->state[a] == AGENT_DEAD || s->state[a] == AGENT_CAPTURED) {
            if (s->death_anim_t[a] > 0.0f) {
                s->death_anim_t[a] = fmaxf(0.0f, s->death_anim_t[a] - PHYSICS_DT);
            }
            if (s->atk_anim_t[a] > 0.0f) {
                s->atk_anim_t[a] = fmaxf(0.0f, s->atk_anim_t[a] - PHYSICS_DT);
            }
            if (s->block_anim_t[a] > 0.0f) {
                s->block_anim_t[a] = fmaxf(0.0f, s->block_anim_t[a] - PHYSICS_DT);
            }
            continue;
        }

        float vx = s->vx[a];
        float vy = s->vy[a];
        float speed_ms = sqrtf(vx * vx + vy * vy) * inv_S;
        const Mob *m = (a < w->map_cap) ? mob_ptr_c(w, w->agent_mob[a]) : NULL;

        float form_facing = s->render_facing[a];
        int has_form = (m && m->mode == MODE_FORMATION);
        if (has_form) {
            form_facing = m->form_theta;
            if (m->form_shape == FORM_RING || m->form_shape == FORM_SQUARE) {
                float rdx = s->x[a] - m->form_x;
                float rdy = s->y[a] - m->form_y;
                if (rdx * rdx + rdy * rdy > 1.0f) form_facing = atan2f(rdy, rdx);
            }
        }

        float desired = s->render_facing[a];
        if (s->atk_anim_t[a] > 0.0f) {
            /* Smoothly turn toward attack target during swing/volley */
            desired = s->atk_anim_dir[a];
        } else if (s->state[a] == AGENT_ROUTING) {
            if (speed_ms >= 0.20f) desired = atan2f(vy, vx);
            else desired = s->theta[a];
        } else if (speed_ms < 0.20f) {
            /* Low-speed jitter deadzone: hold facing or align smoothly to formation facing */
            desired = has_form ? form_facing : s->render_facing[a];
        } else if (has_form) {
            /* Marching formation faces velocity when far from slot; otherwise holds formation facing */
            int far_from_slot = 0;
            if (w->has_slot && a < w->map_cap && w->has_slot[a]) {
                float sdx = w->slot_x[a] - s->x[a];
                float sdy = w->slot_y[a] - s->y[a];
                far_from_slot = (sdx * sdx + sdy * sdy > (1.8f * S) * (1.8f * S));
            }
            if (speed_ms >= 0.75f && far_from_slot) desired = atan2f(vy, vx);
            else desired = form_facing;
        } else {
            desired = atan2f(vy, vx);
        }

        float max_rate = (s->unit_type[a] == UNIT_CAVALRY) ? 3.0f : 5.2f;
        float max_step = max_rate * PHYSICS_DT;
        float delta = wrap_angle(desired - s->render_facing[a]);
        if (delta > max_step) delta = max_step;
        else if (delta < -max_step) delta = -max_step;
        s->render_facing[a] = wrap_angle(s->render_facing[a] + delta);

        /* Stride phase accumulation for walking shoulder sway (speed > 0.25 m/s) */
        if (speed_ms > 0.25f) {
            float freq = (s->unit_type[a] == UNIT_CAVALRY) ? 7.5f : 9.5f;
            float pace = fminf(2.2f, speed_ms / 1.35f);
            float ph = s->stride_phase[a] + freq * pace * PHYSICS_DT;
            if (ph > 6.2831853f) ph -= 6.2831853f;
            s->stride_phase[a] = ph;
        }

        if (s->atk_anim_t[a] > 0.0f) {
            s->atk_anim_t[a] = fmaxf(0.0f, s->atk_anim_t[a] - PHYSICS_DT);
        }
        if (s->block_anim_t[a] > 0.0f) {
            s->block_anim_t[a] = fmaxf(0.0f, s->block_anim_t[a] - PHYSICS_DT);
        }
    }
}

void world_step(World *w) {
    if (!w || !ensure_maps(w)) return;
    clock_t t0 = w->skip_metrics ? (clock_t)0 : clock();
    w->sim_time += PHYSICS_DT;
    w->step_count++;
    refresh_centroids(w);
    tick_mob_timers(w);
    rebuild_csr(w);
    tick_smoke(w);
    refresh_groups(w);
    tick_tactical_ai(w);
    tick_target_pursuit(w);
    tick_command_hierarchy(w);
    refresh_formations(w);
    tick_exits_and_routing(w);
    Swarm *s = w->swarm;
    if (w->combat_enabled) {
        /* Pre-warm flow cache & on-map rally anchors sequentially so parallel prefer_direction is 100% read-only */
        rebuild_blocked(w);
        w->rally_n = 0;
        w->has_rear[0] = w->has_rear[1] = w->has_rear[2] = 0;
        uint8_t mob_need_form_flow[MOB_MAX];
        uint8_t mob_has_routing[MOB_MAX];
        uint8_t mob_has_king[MOB_MAX];
        memset(mob_need_form_flow, 0, sizeof(mob_need_form_flow));
        memset(mob_has_routing, 0, sizeof(mob_has_routing));
        memset(mob_has_king, 0, sizeof(mob_has_king));
        float S_pw = w->px_per_meter > 0.1f ? w->px_per_meter : 25.0f;
        float form_far_r2 = (5.0f * S_pw) * (5.0f * S_pw);
        for (size_t a = 0; a < s->count; ++a) {
            if (s->state[a] == AGENT_DEAD) continue;
            MobId mid = (a < w->map_cap) ? w->agent_mob[a] : MOB_NONE;
            if (s->state[a] == AGENT_ROUTING) {
                if (mid >= 0 && mid < MOB_MAX) mob_has_routing[mid] = 1;
                continue;
            }
            if ((s->role[a] == ROLE_LEADER || s->role[a] == ROLE_KING) && w->rally_n < 32) {
                int idx = w->rally_n++;
                w->rally_x[idx] = clamp_on_map_x(s->x[a]);
                w->rally_y[idx] = clamp_on_map_y(s->y[a]);
                w->rally_fac[idx] = s->faction[a];
                w->rally_is_king[idx] = (s->role[a] == ROLE_KING) ? 1 : 0;
            }
            if (mid >= 0 && mid < MOB_MAX) {
                if (s->role[a] == ROLE_KING) mob_has_king[mid] = 1;
                if (!mob_need_form_flow[mid] && w->mobs[mid].mode == MODE_FORMATION &&
                    w->has_slot && a < w->map_cap && w->has_slot[a]) {
                    float pdx = w->slot_x[a] - s->x[a];
                    float pdy = w->slot_y[a] - s->y[a];
                    if (pdx * pdx + pdy * pdy > form_far_r2) mob_need_form_flow[mid] = 1;
                }
            }
        }
        for (int e = 0; e < w->exit_count; ++e) {
            (void)flow_for_goal(w, w->exits[e].x, w->exits[e].y);
        }
        float king_pad = fmaxf(8.0f * S_pw, 76.0f);
        if (king_pad > 0.30f * (float)WIN_HEIGHT) king_pad = 0.30f * (float)WIN_HEIGHT;
        int has_walls = (w->walls && w->walls->count > 0);
        int skip_open_flow = (w->fast_open_flow && !has_walls && !w->smoke_enabled);
        for (int i = 0; i < MOB_MAX; ++i) {
            Mob *m = &w->mobs[i];
            if (!m->alive) continue;
            if (!skip_open_flow) {
                float gx, gy;
                if (active_goal(m, &gx, &gy)) (void)flow_for_goal(w, gx, gy);
                if (mob_need_form_flow[i]) (void)flow_for_goal(w, m->form_x, m->form_y);
                if (m->has_retreat) {
                    if (has_walls && mob_has_routing[i]) {
                        (void)flow_for_goal(w, m->retreat_x, m->retreat_y);
                    }
                    if (mob_has_king[i]) {
                        float krx = fmaxf(king_pad, fminf((float)WIN_WIDTH  - king_pad, m->retreat_x));
                        float kry = fmaxf(king_pad, fminf((float)WIN_HEIGHT - king_pad, m->retreat_y));
                        (void)flow_for_goal(w, krx, kry);
                    }
                }
            }
            if (m->centroid_n >= 4 && (m->faction == 1 || m->faction == 2)) {
                int f = m->faction;
                float cx = clamp_on_map_x(m->centroid_x);
                float cy = clamp_on_map_y(m->centroid_y);
                /* Prefer rearmost steady friendly mob centroid as fallback rally anchor */
                if (!w->has_rear[f] || (f == 1 && cx < w->rear_x[f]) || (f == 2 && cx > w->rear_x[f])) {
                    w->rear_x[f] = cx;
                    w->rear_y[f] = cy;
                    w->has_rear[f] = 1;
                }
            }
        }
    }
#ifdef _OPENMP
    #pragma omp parallel for schedule(static) if(s->count >= 128 && w->combat_enabled)
#endif
    for (size_t a = 0; a < s->count; ++a) {
        w->desx[a] = 0.0f;
        w->desy[a] = 0.0f;
        w->spd[a] = 0.0f;
        if (a >= w->map_cap) continue;
        if (s->state[a] != AGENT_ACTIVE && s->state[a] != AGENT_ROUTING) continue;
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
        float speed = (s->v0[a] > 0.0f) ? s->v0[a] : m->params.v0;
        if (s->state[a] == AGENT_ROUTING) {
            speed *= 1.28f; /* routing sprint */
        } else {
            if (m->mode == MODE_FORMATION) {
                if (m->form_shape == FORM_WEDGE)         speed *= 1.12f;
                else if (m->form_shape == FORM_SQUARE)   speed *= 0.50f;
                else if (m->form_shape == FORM_SKIRMISH) speed *= 1.10f;
                else if (m->form_shape == FORM_RING)     speed *= 0.45f;
            }
            if (m->doctrine == DRILL_BRACE)         speed *= 0.55f;
            else if (m->doctrine == DRILL_PUSH)     speed *= 1.22f;
            else if (m->doctrine == DRILL_SKIRMISH) speed *= 1.05f;
            if (w->panic_contagion && !w->combat_enabled) {
                speed *= 1.0f + 0.45f * s->panic[a];
            }
        }
        if (w->smoke_enabled) {
            /* Jin's smoke visibility-speed reduction */
            float sm = world_smoke_at_pos(w, s->x[a], s->y[a]);
            speed *= (1.0f - 0.55f * fminf(1.0f, sm));
        }
        if (w->terrain_enabled && w->height) {
            /* Tobler's hiking speed + horizontal slope projection cos(theta) */
            float gx = 0.0f, gy = 0.0f;
            world_sample_terrain(w, s->x[a], s->y[a], NULL, &gx, &gy);
            float g2 = gx * gx + gy * gy;
            float s_par = w->desx[a] * gx + w->desy[a] * gy;
            float tobler = expf(-3.2f * fabsf(s_par + 0.05f));
            if (tobler < 0.25f) tobler = 0.25f;
            if (tobler > 1.15f) tobler = 1.15f;
            float cos_t = 1.0f / sqrtf(1.0f + g2);
            speed *= tobler * cos_t;
        }
        if (w->terrain_type) {
            uint8_t surf = world_terrain_type_at(w, s->x[a], s->y[a]);
            int is_cav = (s->unit_type[a] == UNIT_CAVALRY);
            if (surf == TERRAIN_WATER_SHALLOW || surf == TERRAIN_WATER_DEEP) {
                float wd = world_water_depth_at(w, s->x[a], s->y[a]);
                float wf = fminf(1.0f, wd / WATER_DEEP_M);
                speed *= is_cav ? (0.68f - 0.34f * wf) : (0.82f - 0.40f * wf);
                if (w->combat_enabled && speed > 1.0f) {
                    s->stamina[a] = fmaxf(0.15f, s->stamina[a] - 0.015f * wf * PHYSICS_DT);
                }
            } else if (surf == TERRAIN_FOREST) {
                speed *= is_cav ? 0.50f : 0.78f;
            } else if (surf == TERRAIN_BUSH) {
                speed *= is_cav ? 0.60f : 0.68f;
            } else if (surf == TERRAIN_ROAD || surf == TERRAIN_CASTLE_FLOOR) {
                speed *= 1.06f;
            }
        }
        if (w->combat_enabled && w->corpse_density) {
            /* O(1) corpse-density movement slowdown (never re-inserts dead into CSR grid) */
            int ccx = (int)(s->x[a] / FLOW_CELL);
            int ccy = (int)(s->y[a] / FLOW_CELL);
            if (ccx < 0) ccx = 0; else if (ccx >= FLOW_W) ccx = FLOW_W - 1;
            if (ccy < 0) ccy = 0; else if (ccy >= FLOW_H) ccy = FLOW_H - 1;
            float cd = w->corpse_density[(size_t)ccy * FLOW_W + (size_t)ccx];
            if (cd > 0.0f) {
                int is_cav = (s->unit_type[a] == UNIT_CAVALRY);
                float floor_m = is_cav ? 0.40f : 0.50f;
                float k_corpse = is_cav ? 0.10f : 0.06f;
                speed *= floor_m + (1.0f - floor_m) / (1.0f + k_corpse * cd);
            }
        }
        /* Group speed matching: stay near slowest member when ahead of group */
        int gid = s->group_id[a];
        if (gid >= 0 && gid < GROUP_MAX && w->group_n[gid] > 1) {
            float cap_v = w->group_min_v[gid] * 1.18f;
            if (w->panic_contagion && !w->combat_enabled) cap_v *= 1.0f + 0.45f * s->panic[a];
            if (speed > cap_v) speed = cap_v;
        }
        if ((m->mode == MODE_HOLD || m->mode == MODE_STOP) && s->state[a] != AGENT_ROUTING) speed = 0.0f;
        if (w->combat_enabled && w->arrived && a < w->map_cap && w->arrived[a] && s->state[a] == AGENT_ACTIVE) {
            speed = 0.0f;
        }
        if (goal_dist >= 0.0f) {
            if (s->state[a] == AGENT_ROUTING) {
                if (goal_dist <= 16.0f) speed = 0.0f;
                else if (goal_dist < 42.0f) speed *= (goal_dist - 16.0f) / 26.0f;
            } else {
                float stop_r = m->stop_radius < 0.0f ? STOP_RADIUS : m->stop_radius;
                float slow_r = m->slow_radius < 0.0f ? SLOW_RADIUS : m->slow_radius;
                if (m->mode == MODE_FORMATION) {
                    float S = w->px_per_meter > 0.1f ? w->px_per_meter : 25.0f;
                    stop_r = 0.25f * S;
                    slow_r = 1.5f * S;
                }
                if (stop_r > 0.0f && goal_dist <= stop_r) speed = 0.0f;
                else if (slow_r > 0.0f && goal_dist < slow_r) speed *= goal_dist / slow_r;
            }
        }
        w->spd[a] = speed;
    }
    tick_pre_evac(w);
    tick_combat(w);
    tick_ranged(w);
    tick_king_capture(w);
    tick_group_arrival(w);
    tick_panic_contagion(w);
    compute_ttc_forces(w);
    if (w->pressure) {
        for (size_t a = 0; a < s->count && a < w->map_cap; ++a) w->pressure[a] = 0.0f;
    }
    for (size_t a = 0; a < s->count; ++a) panic_blend(w, a);
    for (size_t a = 0; a < s->count; ++a) {
        w->desx[a] *= w->spd[a];
        w->desy[a] *= w->spd[a];
    }
    step_evac_physics(w);
    tick_visual_anims(w);
    if (!w->skip_metrics) {
        measure_overlap(w);
        w->last_step_ms = 1000.0 * (double)(clock() - t0) / (double)CLOCKS_PER_SEC;
    }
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
