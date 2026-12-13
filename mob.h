#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "swarm.h"
#include "walls.h"

typedef struct World World;

typedef int MobId;
#define MOB_NONE (-1)

typedef struct {
    float x, y;
} Vec2;

/* Rect: x,y is the minimum corner and w,h is the size.
   Disc: x,y is the centre and w is the radius (h is unused). */
typedef struct {
    float x, y, w, h;
} Region;

typedef struct {
    float v0;
    float tau;
    float r_min;
    float r_max;
    float A;
    float B;
    float panic;
    float aggression;
    float cohesion;
    uint32_t colour;
} MobParams;

typedef struct {
    size_t *agents;
    size_t count;
} AgentSet;

static inline Region region_rect(float x, float y, float w, float h) {
    Region r;
    r.x = x;
    r.y = y;
    r.w = w;
    r.h = h;
    return r;
}

static inline Region region_disc(float x, float y, float radius) {
    Region r;
    r.x = x;
    r.y = y;
    r.w = radius;
    r.h = 0.0f;
    return r;
}

static inline Vec2 vec2(float x, float y) {
    Vec2 v;
    v.x = x;
    v.y = y;
    return v;
}

World *world_create(size_t agent_capacity, size_t wall_capacity);
void   world_destroy(World *world);
void   world_seed(World *world, uint32_t seed);
float  world_randf(World *world);
float  world_randf_range(World *world, float a, float b);
void   world_set_gravity(World *world, float gravity);
void   world_add_wall(World *world, float x1, float y1, float x2, float y2);
void   world_add_wall_box(World *world, float x0, float y0, float x1, float y1);
void   world_bump_walls(World *world);
void   world_add_agent(World *world, float r, float x, float y, float vx, float vy);
/* Place one agent of a mob at an exact point. Returns 1 if it was added. */
size_t world_place_in_mob(World *world, MobId id, float r, float x, float y);
void   world_step(World *world);
uint64_t world_state_hash(const World *world);

Swarm *world_swarm(World *world);
Walls *world_walls(World *world);

uint32_t world_wall_crossings(const World *world);
uint32_t world_nan_events(const World *world);
float    world_overlap_peak(const World *world);
float    world_overlap_now(const World *world);
float    world_overlap_p99(const World *world);
uint32_t world_touching_peak(const World *world);
uint32_t world_escapes(const World *world);
uint32_t world_inside_walls(const World *world);
double   world_last_step_ms(const World *world);
float    world_touching_agent_fraction(const World *world);
float    world_agent_pressure(const World *world, size_t agent);
float    world_agent_speed(const World *world, size_t agent);
void     world_set_skip_metrics(World *world, int skip);
void     world_set_fast_open_flow(World *world, int enabled);
void     world_set_contact(World *world, float k, float damping, float mu, float kappa);
uint32_t world_clamp_hits(const World *world);
float    world_clamp_peak_ratio(const World *world);

MobId  world_agent_mob(const World *world, size_t agent);
int    world_mob_slots(void);
bool   mob_alive(const World *world, MobId id);
MobParams mob_params(const World *world, MobId id);
MobParams mob_params_unit(uint8_t unit_type, float S, uint32_t colour);
bool   mob_goal_point(const World *world, MobId id, Vec2 *out);
void   mob_rgb(const World *world, MobId id, uint8_t *r, uint8_t *g, uint8_t *b);
int    mob_first_agent(const World *world, MobId id);
int    mob_centroid(const World *world, MobId id, float *cx, float *cy);

void   agentset_free(AgentSet *set);

MobId  mob_create(World *world, MobParams params);
size_t mob_spawn_rect(World *world, MobId id, size_t n, Region region, uint32_t seed);
size_t mob_spawn_disc(World *world, MobId id, size_t n, Region region, uint32_t seed);
size_t mob_despawn_at_sink(World *world, MobId id, Region region);
void   mob_destroy(World *world, MobId id);

AgentSet select_rect(World *world, Region region);
AgentSet select_radius(World *world, float x, float y, float radius);
MobId  mob_from_selection(World *world, const AgentSet *set, MobParams params);
MobId  mob_merge(World *world, MobId dst, MobId src);
MobId  mob_split(World *world, MobId id, const AgentSet *set);

/* Phase 3B: Dynamic tactical split/merge with guardrails, cooldown hysteresis & tree/WEGO/target_mob sync */
#define MOB_SPLIT_MIN_ACTIVE     20    /* minimum active soldiers required to split a mob */
#define MOB_SPLIT_MODE_WINGS     0     /* split laterally into left & right wings */
#define MOB_SPLIT_MODE_ECHELON   1     /* split longitudinally into front & rear echelons */
#define MOB_REORG_COOLDOWN_TURNS 3     /* WEGO turns before a split/merged mob can reorganize again */
#define MOB_REORG_COOLDOWN_S     12.0f /* Live-mode cooldown seconds (3 x 4.0s WEGO turns) */

int    mob_initial_count(const World *world, MobId id);
int    mob_reorg_cooldown_turns(const World *world, MobId id);
int    mob_can_split(const World *world, MobId id);
int    mob_can_merge(const World *world, MobId dst, MobId src, float max_dist_m);
MobId  mob_split_half(World *world, MobId id, int mode);
MobId  mob_merge_tactical(World *world, MobId dst, MobId src, float max_dist_m);

void   mob_set_goal(World *world, MobId id, Vec2 pt);
void   mob_set_heading(World *world, MobId id, Vec2 dir);
void   mob_set_waypoints(World *world, MobId id, const Vec2 *pts, size_t n, int loop);
void   mob_hold(World *world, MobId id);
void   mob_stop(World *world, MobId id);
void   mob_set_speed(World *world, MobId id, float v0);
void   mob_set_tau(World *world, MobId id, float tau);

void   mob_follow(World *world, MobId id, int leader);
void   mob_orbit(World *world, MobId id, Vec2 centre, float radius, float dir);
void   mob_attract(World *world, MobId id, Vec2 pt);
void   mob_flee(World *world, MobId id, Vec2 pt, float radius);
void   mob_disperse(World *world, MobId id, Vec2 centre, float strength, float duration);
void   mob_make_way(World *world, MobId id, int mover, float cone);
void   mob_set_panic(World *world, MobId id, float panic);
void   mob_set_aggression(World *world, MobId id, float aggression);
void   mob_set_keep_right(World *world, MobId id, float bias);
float  mob_keep_right(const World *world, MobId id);
void   mob_set_approach(World *world, MobId id, float stop_radius, float slow_radius);

void   world_set_ground_cost(World *world, float x, float y, float cost);
void   world_enable_trails(World *world, int on);
int    world_flow_width(void);
int    world_flow_height(void);
float  world_ground_cost(const World *world, int cx, int cy);
float  world_flow_length(World *world, float x0, float y0, float x1, float y1);

/* Phase 1: Metric evacuation physics, stiff substepped contacts, wall social repulsion, mass & crush */
void     world_set_evac_physics(World *world, int enabled, int substeps, float px_per_meter);
int      world_evac_physics(const World *world);
float    world_px_per_meter(const World *world);
void     world_set_wall_social(World *world, float A_w, float B_w);
void     world_set_crush_limits(World *world, float force_threshold_n, float duration_s);
void     mob_assign_masses(World *world, MobId id, float mass_min, float mass_max);
uint32_t world_fallen_count(const World *world);
float    world_pressure_peak(const World *world);

/* Phase 2: Time-to-Collision predictive avoidance, FOV occlusion, per-agent heterogeneity & pre-evac */
void     world_set_ttc(World *world, int enabled, float k_ttc, float tau0, float horizon_s);
void     world_set_fov(World *world, float half_angle_deg, int wall_occlusion);
void     world_set_social_proof(World *world, int enabled, float radius_m, float threshold_frac, float accel_mult);
void     mob_assign_heterogeneous(World *world, MobId id, float v0_min_px, float v0_max_px,
                                  float pre_evac_min_s, float pre_evac_max_s, uint32_t seed);
uint32_t world_pre_evac_count(const World *world);

/* Phase 3: Dynamic panic contagion, social groups, multi-exit routing, smoke/fire hazards */
void     world_set_panic_contagion(World *world, int enabled);
float    world_mean_panic(const World *world);
void     mob_assign_groups(World *world, MobId id, float group_fraction, int min_size, int max_size, uint32_t seed);
float    world_group_mean_spread_m(const World *world);

void     world_clear_exits(World *world);
int      world_add_exit(World *world, float x, float y, float width_m);
void     world_set_dynamic_routing(World *world, int enabled);
int      world_exit_count(const World *world);
int      world_exit_info(const World *world, int idx, float *x, float *y, int *open, int *queue);

void     world_enable_smoke(World *world, int enabled);
int      world_smoke_enabled(const World *world);
void     world_add_fire(World *world, float x, float y, float rate, float radius_m, float start_s);
int      world_fire_count(const World *world);
int      world_fire_info(const World *world, int idx, float *x, float *y, float *radius_px, int *active);
float    world_smoke_at(const World *world, int cx, int cy);
float    world_smoke_at_pos(const World *world, float x, float y);

/* 2.5D Terrain: heightfield, slopes (Tobler + gravity/traction), cliffs & 2.5D LOS */
void     world_enable_terrain(World *world, int enabled, float cliff_slope_max, float cliff_dz_max);
int      world_terrain_enabled(const World *world);
void     world_set_height(World *world, int cx, int cy, float z_meters);
void     world_sample_terrain(const World *world, float x, float y, float *z_m, float *gx, float *gy);
int      world_terrain_los_clear(const World *world, float x0, float y0, float eye0_m,
                                 float x1, float y1, float eye1_m);
uint32_t world_cliff_falls(const World *world);

/* Grand Landscape Features: lakes (deep/shallow water), trees, bushes, roads & castles */
#define TERRAIN_OPEN          0
#define TERRAIN_WATER_SHALLOW 1
#define TERRAIN_WATER_DEEP    2
#define TERRAIN_BUSH          3
#define TERRAIN_FOREST        4
#define TERRAIN_ROAD          5
#define TERRAIN_CASTLE_FLOOR  6

#define WORLD_MAX_TREES         512
#define WORLD_MAX_BUSHES        384
#define WORLD_MAX_CASTLE_WALLS  64
#define WORLD_MAX_CASTLE_TOWERS 32

typedef struct {
    float x, y;
    float trunk_r;   /* solid physical trunk radius (px) */
    float canopy_r;  /* foliage canopy radius (px) */
    uint8_t kind;    /* 0 = oak, 1 = pine, 2 = autumn beech */
    uint8_t shade;
} WorldTree;

typedef struct {
    float x, y;
    float radius;    /* brush entanglement & concealment radius (px) */
    float density;   /* [0.5 .. 1.0] */
    uint8_t shade;
} WorldBush;

typedef struct {
    float x0, y0, x1, y1; /* axis-aligned stone curtain wall box */
    uint8_t is_keep;      /* 1 = elevated inner keep masonry, 0 = outer curtain wall */
} WorldCastleWall;

typedef struct {
    float x, y;
    float radius;    /* solid stone tower radius (px) */
    float height_m;  /* visual/parapet elevation (m) */
    uint8_t shape;   /* 0 = round tower, 1 = square keep tower */
    uint8_t faction; /* 0 = neutral, 1 = Blue, 2 = Red banner tint */
} WorldCastleTower;

void     world_set_terrain_type(World *world, int cx, int cy, uint8_t ttype);
uint8_t  world_terrain_type_cell(const World *world, int cx, int cy);
uint8_t  world_terrain_type_at(const World *world, float x, float y);
void     world_set_water_depth(World *world, int cx, int cy, float depth_m);
float    world_water_depth_cell(const World *world, int cx, int cy);
float    world_water_depth_at(const World *world, float x, float y);
void     world_rebuild_landscape(World *world);
int      world_has_landscape_features(const World *world);
uint64_t world_landscape_epoch(const World *world);

int      world_add_tree(World *world, float x, float y, float trunk_r, float canopy_r, uint8_t kind, uint8_t shade);
int      world_tree_count(const World *world);
int      world_tree_info(const World *world, int idx, WorldTree *out);

int      world_add_bush(World *world, float x, float y, float radius, float density, uint8_t shade);
int      world_bush_count(const World *world);
int      world_bush_info(const World *world, int idx, WorldBush *out);

int      world_add_castle_wall(World *world, float x0, float y0, float x1, float y1, uint8_t is_keep);
int      world_castle_wall_count(const World *world);
int      world_castle_wall_info(const World *world, int idx, WorldCastleWall *out);

int      world_add_castle_tower(World *world, float x, float y, float radius, float height_m,
                                uint8_t shape, uint8_t faction);
int      world_castle_tower_count(const World *world);
int      world_castle_tower_info(const World *world, int idx, WorldCastleTower *out);

int      world_point_impassable(const World *world, float x, float y, float clearance_px);
int      world_is_connected(World *world, float x0, float y0, float x1, float y1);

/* War-sim prototype: factions, formations, leaders, king capture, melee & routs */
#define FORM_LINE     0
#define FORM_WEDGE    1
#define FORM_RING     2
#define FORM_SQUARE   3
#define FORM_SKIRMISH 4

#define AI_NONE         0
#define AI_HOLD_COUNTER 1
#define AI_RESERVE      2

#define DRILL_NONE         0
#define DRILL_ROTATE_RANKS 1
#define DRILL_BRACE        2
#define DRILL_PUSH         3
#define DRILL_SKIRMISH     4
#define DRILL_ELASTIC_HOLD 5
#define DRILL_YIELD        DRILL_ELASTIC_HOLD

void     world_enable_combat(World *world, int enabled);
int      world_combat_enabled(const World *world);
void     mob_set_faction(World *world, MobId id, uint8_t faction);
void     mob_set_retreat(World *world, MobId id, Vec2 pt);
void     mob_set_formation(World *world, MobId id, Vec2 anchor, float facing_rad, int cols, float spacing_m);
void     mob_set_formation_auto(World *world, MobId id, Vec2 anchor, float facing_rad,
                                int shape, float frontage_m, int target_ranks, float spacing_m);
void     mob_snap_formation(World *world, MobId id);
void     mob_deploy_formation(World *world, MobId id, Vec2 anchor, float facing_rad,
                              int shape, float frontage_m, int target_ranks, float spacing_m);
Vec2     world_clamp_formation_anchor(const World *world, MobId id, Vec2 anchor, float facing_rad,
                                      int shape, float frontage_m, int target_ranks, float spacing_m,
                                      float edge_margin_m);
Vec2     world_clamp_formation_anchor_rect(const World *world, MobId id, Vec2 anchor, float facing_rad,
                                           int shape, float frontage_m, int target_ranks, float spacing_m,
                                           Region bounds, float border_margin_m, float wall_margin_m);
Vec2     world_clamp_formation_in_zone(const World *world, uint8_t faction, MobId id, Vec2 anchor,
                                       float facing_rad, int shape, float frontage_m,
                                       int target_ranks, float spacing_m,
                                       float border_margin_m, float wall_margin_m);
int      mob_formation_info(const World *world, MobId id, Vec2 *anchor, float *facing_rad,
                            int *shape, float *frontage_m, int *target_ranks, float *spacing_m);
void     mob_set_formation_shape(World *world, MobId id, int shape, int anchor_agent, float offset_m);
int      mob_formation_shape(const World *world, MobId id);
void     mob_set_formation_flex(World *world, MobId id, float max_yield_m);
void     mob_set_tactical_ai(World *world, MobId id, int ai_mode);
int      mob_tactical_ai(const World *world, MobId id);
void     mob_set_doctrine(World *world, MobId id, int doctrine);
int      mob_doctrine(const World *world, MobId id);
uint32_t mob_rotation_count(const World *world, MobId id);
void     mob_set_unit_type(World *world, MobId id, uint8_t unit_type);
int      mob_ammo_remaining(const World *world, MobId id);
void     mob_set_target_king(World *world, MobId id, uint8_t enemy_faction);
void     mob_set_target_mob(World *world, MobId id, MobId target_mob);
MobId    mob_target_mob(const World *world, MobId id);
void     mob_set_ai_last_plan(World *world, MobId id, int play_type, MobId target_mob, int turn);
void     mob_get_ai_last_plan(const World *world, MobId id, int *out_play_type, MobId *out_target_mob, int *out_turn);
int      world_set_agent_role(World *world, size_t agent, uint8_t role, float hp, float mass, float radius);
int      world_king_agent(const World *world, uint8_t faction);
float    world_king_capture(const World *world, uint8_t faction);
int      world_king_captured(const World *world, uint8_t faction);
int      world_king_isolated(const World *world, uint8_t faction);
int      world_king_pinned(const World *world, uint8_t faction);
int      world_king_abandoned(const World *world, uint8_t faction);
int      world_leaders_alive(const World *world, uint8_t faction);
void     world_faction_stats(const World *world, uint8_t faction, int *active, int *routing, int *dead);
void     world_faction_combat_count(const World *world, uint8_t faction, int *out_active, int *out_total);
const char *mob_shape_name(int shape);
const char *mob_doctrine_name(int doctrine);
int      world_arrow_count(const World *world);
int      world_arrow_info(const World *world, int idx, float *x0, float *y0, float *x1, float *y1,
                          float *progress, uint8_t *faction);
int      world_mob_banner_count(const World *world);
int      world_mob_banner_info(const World *world, int idx, float *cx, float *cy, uint8_t *faction,
                               uint8_t *unit_type, int *alive_n, int *initial_n);
MobId    world_mob_banner_id(const World *world, int idx);

/* Stage 3: Player-designed Kingdom-style command hierarchies (e.g. 5 -> 100 -> 1000 -> General) */
#define CMD_NONE      (-1)
#define TIER_SQUAD    0
#define TIER_COMPANY  1
#define TIER_REGIMENT 2
#define TIER_ARMY     3

int      world_cmd_create(World *world, int parent_id, int tier, uint8_t faction,
                          MobId mob_id, int leader_agent, float relay_delay_s);
int      world_cmd_build_hierarchy(World *world, uint8_t faction, const MobId *mobs, int mob_count,
                                   int group_by, int squad_size, float hop_delay_s);
void     world_cmd_clear_faction(World *world, uint8_t faction);
int      world_cmd_find_mob(const World *world, MobId mob_id);
float    world_cmd_node_relay_delay(const World *world, int node_id);
int      world_cmd_faction_count(const World *world, uint8_t faction);
void     world_cmd_issue_order(World *world, int node_id, Vec2 anchor, float facing_rad,
                               int shape, float frontage_m, int target_ranks,
                               float spacing_m, int doctrine);
int      world_cmd_count(const World *world);
int      world_cmd_leader(const World *world, int node_id);
int      world_cmd_pending(const World *world, int node_id);
uint32_t world_cmd_orders_executed(const World *world, int node_id);
uint32_t world_cmd_leader_losses(const World *world, int node_id);

/* Stage 4: Simultaneous Turn-Based (WEGO) order queue & phase state */
#define WEGO_OFF       0
#define WEGO_PLAN_BLUE 1
#define WEGO_PLAN_RED  2
#define WEGO_RESOLVE   3
#define WEGO_DEPLOY    4

#define FACTION_ROLE_SYMMETRIC 0
#define FACTION_ROLE_ATTACKER  1
#define FACTION_ROLE_DEFENDER  2

#define OUTCOME_ONGOING          0
#define OUTCOME_KING_CAPTURE     1
#define OUTCOME_ARMY_WIPE        2
#define OUTCOME_TIMEOUT_DRAW     3
#define OUTCOME_TIMEOUT_DEFENDER 4

void  world_set_deploy_zone(World *world, uint8_t faction, Region zone);
void  world_deploy_zone(const World *world, uint8_t faction, Region *out);
void  world_set_faction_role(World *world, uint8_t faction, int role);
int   world_faction_role(const World *world, uint8_t faction);
void  world_set_timeout_winner(World *world, int faction);
int   world_timeout_winner(const World *world);
int   world_battle_winner(const World *world, int timed_out, int *out_outcome);
int   world_point_near_wall(const World *world, float x, float y, float clearance_px);

typedef struct {
    int active;
    uint8_t faction;
    int cmd_node;       /* CMD_NONE -> direct mob_id */
    MobId mob_id;
    Vec2 anchor;
    float facing_rad;
    int shape;          /* FORM_LINE .. FORM_SKIRMISH */
    float frontage_m;
    int target_ranks;
    float spacing_m;
    int doctrine;       /* DRILL_NONE .. DRILL_SKIRMISH */
    float delay_s;      /* optional timing delay (s) */
    int persisted;      /* 1 = continuing unfulfilled order from previous turn */
    int has_target_mob; /* 1 = explicit pursuit/focus-fire target (including routing units) */
    MobId target_mob;
} WegoOrder;

static inline WegoOrder wego_order_make(uint8_t faction, int cmd_node, MobId mob_id,
                                        Vec2 anchor, float facing_rad,
                                        int shape, float frontage_m, int target_ranks,
                                        float spacing_m, int doctrine, float delay_s) {
    WegoOrder o;
    o.active = 1;
    o.faction = faction;
    o.cmd_node = cmd_node;
    o.mob_id = mob_id;
    o.anchor = anchor;
    o.facing_rad = facing_rad;
    o.shape = shape;
    o.frontage_m = frontage_m;
    o.target_ranks = target_ranks;
    o.spacing_m = spacing_m;
    o.doctrine = doctrine;
    o.delay_s = delay_s;
    o.persisted = 0;
    o.has_target_mob = 0;
    o.target_mob = MOB_NONE;
    return o;
}

void  world_wego_set_phase(World *world, int phase, int turn_number, int steps_left);
int   world_wego_phase(const World *world);
int   world_wego_turn(const World *world);
int   world_wego_steps_left(const World *world);
void  world_wego_clear_orders(World *world, uint8_t faction);
void  world_wego_retain_unfulfilled(World *world, float min_dist_m);
void  world_wego_cancel_mob(World *world, MobId mob_id);
int   world_wego_queue_order(World *world, const WegoOrder *order);
void  world_wego_commit(World *world);
int   world_wego_order_count(const World *world);
int   world_wego_order_info(const World *world, int idx, WegoOrder *out);
float mob_estimate_turn_reach_px(const World *world, MobId mob_id, int cmd_node,
                                 int shape, int doctrine, float delay_s,
                                 float *out_v_eff_px);
float world_corpse_density_at(const World *world, float x, float y);
