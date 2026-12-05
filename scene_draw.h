#pragma once

#include <stdint.h>
#include "scenario.h"

/* Backend-agnostic drawing primitives shared by both interactive SDL2 (render.c)
   and headless software PPM rendering (frames.c). */
typedef struct {
    void *ctx;
    void (*fill_bg)(void *ctx, uint8_t r, uint8_t g, uint8_t b);
    void (*blit_rgb)(void *ctx, const uint8_t *rgb, int w, int h);
    void (*disk)(void *ctx, float x, float y, float r, uint8_t R, uint8_t G, uint8_t B);
    void (*thick_line)(void *ctx, float x0, float y0, float x1, float y1, float thick,
                       uint8_t R, uint8_t G, uint8_t B);
    void (*ring_arc)(void *ctx, float x, float y, float rad, float frac, float thick,
                     uint8_t R, uint8_t G, uint8_t B);
} DrawOps;

/* Shared software alpha-blend pixel helper used by scene_draw.c and frames.c. */
static inline void scene_rgb_blend(uint8_t *rgb, int w, int h, int x, int y,
                                   uint8_t r, uint8_t g, uint8_t b, float a) {
    if (x < 0 || y < 0 || x >= w || y >= h || a <= 0.0f) return;
    if (a > 1.0f) a = 1.0f;
    size_t i = ((size_t)y * (size_t)w + (size_t)x) * 3u;
    rgb[i]     = (uint8_t)((float)rgb[i]     * (1.0f - a) + (float)r * a);
    rgb[i + 1] = (uint8_t)((float)rgb[i + 1] * (1.0f - a) + (float)g * a);
    rgb[i + 2] = (uint8_t)((float)rgb[i + 2] * (1.0f - a) + (float)b * a);
}

/* Canonical single-source-of-truth world renderer.
   colour_mode: 0 = canonical mob/evac/combat styling, 1 = speed heatmap, 2 = pressure heatmap. */
void scene_draw_world(const DrawOps *ops, World *world, const Scenario *scenario, int colour_mode);
