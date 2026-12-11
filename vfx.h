#pragma once

#include <stdint.h>
#include "mob.h"

/* Purely visual, zero-physics-impact battlefield particle & atmosphere system.
   Never modifies World/Swarm state or PRNG, preserving 100% simulation determinism. */

#define VFX_MAX_PARTICLES 2048
#define VFX_MAX_DECALS    1024
#define VFX_MAX_MOTES     96

typedef enum {
    VFX_DUST   = 0,  /* Billowing warm hoof/march dust cloud (alpha blend) */
    VFX_SPARK  = 1,  /* Sharp steel-on-steel clash spark (additive blend) */
    VFX_BLOOD  = 2,  /* Painterly dark crimson impact fleck (alpha blend) */
    VFX_SLASH  = 3,  /* Sweeping weapon gleam crescent (additive blend) */
    VFX_BLOCK  = 4,  /* Shield-block golden-white arc burst (additive blend) */
    VFX_RING   = 5   /* Expanding soft shock ring on heavy kills/charges (additive) */
} VfxKind;

typedef struct {
    float x, y;
    float vx, vy;
    float angle, spin;
    float size, grow;
    float age, life;
    uint8_t kind;
    uint8_t r, g, b, a;
} VfxParticle;

typedef struct {
    float x, y;
    float angle;
    float size;
    float alpha;
    uint8_t kind; /* 0 = blood/mud battle scar, 1 = spent ground arrow */
    uint8_t faction;
} VfxDecal;

typedef struct {
    float x, y;
    float vx, vy;
    float size;
    float phase;
    float alpha;
} VfxMote;

typedef struct {
    VfxParticle particles[VFX_MAX_PARTICLES];
    int particle_count;

    VfxDecal decals[VFX_MAX_DECALS];
    int decal_head;
    int decal_count;

    VfxMote motes[VFX_MAX_MOTES];
    int motes_init;

    /* Previous per-agent combat animation timers to detect fresh combat hits/blocks/kills */
    float *prev_atk;
    float *prev_blk;
    float *prev_death;
    size_t track_cap;

    /* Camera micro-shake impulse & visual clock */
    float shake_trauma;
    float shake_x, shake_y;
    float time_s;
    uint32_t rng;
} VfxSystem;

void vfx_init(VfxSystem *vfx);
void vfx_reset(VfxSystem *vfx);
void vfx_destroy(VfxSystem *vfx);

/* Observe current World state and advance all particles/motes/shake by dt seconds. */
void vfx_update(VfxSystem *vfx, World *world, float dt, int sim_running);

/* Add trauma [0..1] for subtle tactile camera shake on heavy impacts or victories. */
void vfx_add_trauma(VfxSystem *vfx, float amount);
