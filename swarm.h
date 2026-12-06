#pragma once

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <math.h>

#define AGENT_ACTIVE   0
#define AGENT_FALLEN   1
#define AGENT_PRE_EVAC 2
#define AGENT_FALLING  3
#define AGENT_ROUTING  4
#define AGENT_DEAD     5
#define AGENT_CAPTURED 6

#define ROLE_SOLDIER   0
#define ROLE_LEADER    1
#define ROLE_KING      2

#define UNIT_INFANTRY  0
#define UNIT_CAVALRY   1
#define UNIT_ARCHER    2

#define MOBILITY_ADULT    0
#define MOBILITY_CHILD    1
#define MOBILITY_ELDERLY  2
#define MOBILITY_ASSISTED 3

typedef struct {
    size_t count;
    size_t capacity;
    float *r;
    float *mass;
    float *x, *y;
    float *vx, *vy;
    float *ax, *ay;
    float *theta, *omega, *torque;
    uint8_t *state;
    float *crush_time;
    /* Phase 2: per-agent heterogeneity & pre-evacuation reaction */
    float *v0;        /* <= 0 uses mob->params.v0 */
    float *pre_evac;  /* remaining pre-movement delay (s) */
    uint8_t *mobility;
    /* Phase 3: dynamic panic, social groups, multi-exit cognition */
    float *panic;
    int32_t *group_id;
    int8_t *exit_choice;
    float *familiarity;
    /* 2.5D terrain: vertical position & velocity (meters, m/s) for cliff falls */
    float *z;
    float *vz;
    /* War-sim prototype: allegiance, health, stamina, melee cooldown, role, king capture, unit type, ammo */
    uint8_t *faction;
    float *hp;
    float *stamina;
    float *attack_cd;
    uint8_t *role;
    float *capture;
    uint8_t *unit_type;
    int16_t *ammo;
    /* Stage 1 formations: persistent (file, rank) for file-closing & rank rotation */
    int16_t *form_file;
    int16_t *form_rank;
    /* Visual-only animation state (never read by physics/combat or world_state_hash) */
    float *render_facing;
    float *stride_phase;
    float *atk_anim_t;
    float *atk_anim_dir;
    float *block_anim_t;
    float *death_anim_t;
    float *death_dx;
    float *death_dy;
} Swarm;

Swarm* swarm_create(size_t initial_capacity);
bool   swarm_reserve(Swarm* swarm, size_t extra_capacity);
void   swarm_add(Swarm* swarm, float r, float x, float y, float vx, float vy, float ax, float ay);
void   swarm_remove(Swarm* swarm, size_t i);
void   swarm_destroy(Swarm* swarm);