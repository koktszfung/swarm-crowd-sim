#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "swarm.h"
#include "walls.h"
#include "hashgrid.h"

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
void   world_bump_walls(World *world);
void   world_add_agent(World *world, float r, float x, float y, float vx, float vy);
/* Place one agent of a mob at an exact point. Returns 1 if it was added. */
size_t world_place_in_mob(World *world, MobId id, float r, float x, float y);
void   world_step(World *world);
uint64_t world_state_hash(const World *world);

Swarm *world_swarm(World *world);
Walls *world_walls(World *world);
HashGrid *world_hashgrid(World *world);

uint32_t world_wall_crossings(const World *world);
uint32_t world_nan_events(const World *world);
float    world_overlap_peak(const World *world);
float    world_overlap_now(const World *world);
void     world_reset_overlap_peak(World *world);
float    world_overlap_p99(const World *world);
uint32_t world_touching_peak(const World *world);
uint32_t world_escapes(const World *world);
uint32_t world_inside_walls(const World *world);
double   world_last_step_ms(const World *world);
float    world_touching_agent_fraction(const World *world);
float    world_agent_pressure(const World *world, size_t agent);
float    world_agent_speed(const World *world, size_t agent);
void     world_set_skip_metrics(World *world, int skip);
void     world_set_contact(World *world, float k, float damping, float mu, float kappa);
uint32_t world_clamp_hits(const World *world);
float    world_clamp_peak_ratio(const World *world);

MobId  world_agent_mob(const World *world, size_t agent);
int    world_mob_slots(void);
bool   mob_alive(const World *world, MobId id);
MobParams mob_params(const World *world, MobId id);
bool   mob_goal_point(const World *world, MobId id, Vec2 *out);
void   mob_rgb(const World *world, MobId id, uint8_t *r, uint8_t *g, uint8_t *b);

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

void   mob_set_goal(World *world, MobId id, Vec2 pt);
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
