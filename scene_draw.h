#pragma once

#include <stdint.h>
#include "scenario.h"
#include "portrait_draw.h"

/* Backend-agnostic alpha-aware drawing primitives shared by headless software PPM
   rendering (frames.c) and tactical overlay helpers. */
typedef struct {
    void *ctx;
    void (*fill_bg)(void *ctx, uint8_t r, uint8_t g, uint8_t b);
    void (*blit_rgb)(void *ctx, const uint8_t *rgb, int w, int h);
    void (*disk_a)(void *ctx, float x, float y, float r,
                   uint8_t R, uint8_t G, uint8_t B, uint8_t A);
    void (*thick_line_a)(void *ctx, float x0, float y0, float x1, float y1, float thick,
                         uint8_t R, uint8_t G, uint8_t B, uint8_t A);
    void (*ring_arc_a)(void *ctx, float x, float y, float rad, float frac, float thick,
                       uint8_t R, uint8_t G, uint8_t B, uint8_t A);
    void (*poly_a)(void *ctx, const float *xs, const float *ys, int n,
                   uint8_t R, uint8_t G, uint8_t B, uint8_t A);
} DrawOps;

/* Shared software 2D canvas supporting RGB24 (bpp=3, frames.c) and RGBA32 (bpp=4, render.c). */
typedef struct {
    uint8_t *buf;
    int w;
    int h;
    int bpp; /* 3 = RGB24, 4 = RGBA32 (premultiplied-compatible source-over) */
} SoftCanvas;

void soft_canvas_blend(const SoftCanvas *c, int x, int y,
                       uint8_t r, uint8_t g, uint8_t b, float a);
int  soft_point_in_poly(const float *xs, const float *ys, int n, float px, float py);
void soft_canvas_fill_poly(const SoftCanvas *c, const float *xs, const float *ys, int n,
                           uint8_t r, uint8_t g, uint8_t b, uint8_t a);
void soft_canvas_fill_rect(const SoftCanvas *c, float x, float y, float rw, float rh,
                           uint8_t r, uint8_t g, uint8_t b, uint8_t a);
void soft_canvas_stroke_rect(const SoftCanvas *c, float x, float y, float rw, float rh,
                             float thick, uint8_t r, uint8_t g, uint8_t b, uint8_t a);
void soft_canvas_fill_circle(const SoftCanvas *c, float cx, float cy, float rad,
                             uint8_t r, uint8_t g, uint8_t b, uint8_t a);
PortraitDrawOps soft_canvas_portrait_ops(SoftCanvas *c);

/* Optional interactive UI visibility context (Phase V1 indicator hierarchy & badge layout).
   Pass NULL in headless/non-interactive contexts. */
typedef struct {
    uint64_t selected_mask; /* bit (1ULL << mob_id) for selected mobs */
    MobId hovered_mob;      /* MOB_NONE if no unit is hovered */
    int peek_orders;        /* non-zero while Alt/Tab hold-to-peek is active during WEGO_RESOLVE */
    float view_scale;       /* camera zoom scale (1.0f for headless PPM) */
} SceneUiState;

#define SCENE_MAX_BANNERS 64

typedef struct {
    MobId mob_id;
    float cx, cy;       /* unit centroid in world coordinates */
    float wx, wy;       /* un-repelled banner anchor (cx, cy - 16.0f) */
    float bx, by;       /* screen-space repelled banner position in world coordinates */
    uint8_t faction;
    uint8_t unit_type;
    int alive_n;
    int initial_n;
} BannerLayout;

/* Compute non-overlapping NATO unit banner positions via 3 relaxation passes.
   Shared between scene_draw.c (NATO plates), render.c, and main.c (count tags & picking). */
int scene_compute_banner_layout(const World *world, float view_scale,
                                BannerLayout *out, int max_out);

/* Shared formation footprint & 1-turn reach arrow overlay helper used by scene_draw.c,
   render.c, and main.c. Only ops->thick_line_a and ops->ring_arc_a are required. */
void scene_draw_formation_footprint(const DrawOps *ops, float ax, float ay, float facing,
                                    int shape, float frontage_px, float depth_px,
                                    float line_w, uint8_t r, uint8_t g, uint8_t b, uint8_t a);
void scene_draw_reach_arrow(const DrawOps *ops, float sx, float sy, float ex, float ey,
                            float reach_px, float line_w, uint8_t r, uint8_t g, uint8_t b,
                            uint8_t a_solid, uint8_t a_dash, int draw_arrowhead);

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

/* Cached painted 2.5D terrain + 3D rock bastion wall RGB baker.
   Returns an RGB24 buffer of size w*h*3 (mapped onto [0..WIN_WIDTH, 0..WIN_HEIGHT]).
   *out_version increments only when terrain/walls/size change so SDL2 uploads once per map. */
const uint8_t *scene_get_baked_terrain(World *world, int w, int h, uint64_t *out_version);

/* Canonical single-source-of-truth world renderer (used by headless PPM frames.c).
   colour_mode: 0 = canonical mob/evac/combat styling, 1 = speed heatmap, 2 = pressure heatmap. */
void scene_draw_world(const DrawOps *ops, World *world, const Scenario *scenario, int colour_mode);
void scene_draw_world_ex(const DrawOps *ops, World *world, const Scenario *scenario,
                         int colour_mode, const SceneUiState *ui);
