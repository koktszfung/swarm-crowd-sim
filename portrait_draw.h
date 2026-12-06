#pragma once

#include <stdint.h>
#include "mob.h"
#include "ai_general.h"

typedef enum {
    PORTRAIT_MOOD_NEUTRAL = 0,
    PORTRAIT_MOOD_TRIUMPH = 1,
    PORTRAIT_MOOD_ALARMED = 2
} PortraitMood;

typedef enum {
    PORTRAIT_ARCH_STRATEGIST = 0, /* GEN_TACTICIAN: Guan cap, bronze brow-band, lamellar ear-guards */
    PORTRAIT_ARCH_WARLORD    = 1, /* GEN_AGGRESSIVE / Champion: Crested helm, V-brim, nasal guard, spikes */
    PORTRAIT_ARCH_BASTION    = 2  /* GEN_DEFENSIVE: Broad flat-brimmed bastion helm + heavy gorget */
} PortraitArchetype;

typedef struct {
    void *ctx;
    void (*fill_poly)(void *ctx, const float *xs, const float *ys, int n,
                      uint8_t r, uint8_t g, uint8_t b, uint8_t a);
    void (*fill_rect)(void *ctx, float x, float y, float w, float h,
                      uint8_t r, uint8_t g, uint8_t b, uint8_t a);
    void (*stroke_rect)(void *ctx, float x, float y, float w, float h, float thick,
                        uint8_t r, uint8_t g, uint8_t b, uint8_t a);
    void (*fill_circle)(void *ctx, float cx, float cy, float rad,
                        uint8_t r, uint8_t g, uint8_t b, uint8_t a);
} PortraitDrawOps;

typedef struct {
    int initialized;
    int prev_my_dead;
    int prev_enemy_dead;
    int prev_enemy_routing;
    int prev_my_routing;
    float triumph_timer;
    float alarmed_timer;
    float pulse_phase;
} PortraitMoodTracker;

/* Map a GeneralStyle + faction to its ancient portrait archetype. */
PortraitArchetype portrait_archetype_for_style(GeneralStyle style, uint8_t faction);

/* Evaluate live battlefield mood for `faction` (1=Blue, 2=Red).
   `tracker` is optional (pass NULL for stateless single-frame evaluation in headless PPM). */
PortraitMood portrait_eval_mood(const World *world, uint8_t faction,
                                PortraitMoodTracker *tracker, float dt);

/* Render an ancient-era geometric general portrait inside [frame_x, frame_y, frame_w, frame_h].
   Maps normalized y-up [0, 1] vertices from plot_generals.py to screen y-down coordinates.
   `pulse_t` optionally modulates the crimson ALARMED border pulse (0.0f for static captures). */
void portrait_draw_general(const PortraitDrawOps *ops,
                           float frame_x, float frame_y, float frame_w, float frame_h,
                           uint8_t faction, PortraitArchetype archetype,
                           PortraitMood mood, float pulse_t);
