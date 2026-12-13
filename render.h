#pragma once

#include <stdio.h>
#include <stdint.h>
#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>
#include "common.h"
#include "swarm.h"
#include "scene_draw.h"
#include "portrait_draw.h"
#include "vfx.h"

typedef struct {
    float x, y;
    float target_x, target_y;
    float speed;
    float scale;
    float target_scale;
    int view_w, view_h;
} Camera;

Camera* camera_create(float x, float y, float speed, float scale);
void    camera_destroy(Camera* camera);
void    camera_set_viewport(Camera* camera, int view_w, int view_h);
void    camera_fit_world(Camera* camera, int view_w, int view_h, int top_pad, int bot_pad);
void    camera_update(Camera* camera, float dt);
void    camera_clamp(Camera* camera);
void    camera_zoom_at(Camera* camera, float factor, float screen_x, float screen_y);

static inline float camera_screen_to_world_x(const Camera *c, float sx) {
    return (sx - (float)c->view_w * 0.5f) / c->scale + c->x;
}
static inline float camera_screen_to_world_y(const Camera *c, float sy) {
    return (sy - (float)c->view_h * 0.5f) / c->scale + c->y;
}
static inline float camera_world_to_screen_x(const Camera *c, float wx) {
    return (wx - c->x) * c->scale + (float)c->view_w * 0.5f;
}
static inline float camera_world_to_screen_y(const Camera *c, float wy) {
    return (wy - c->y) * c->scale + (float)c->view_h * 0.5f;
}

typedef struct {
    SDL_Texture *texture;
    SDL_Rect *rects;
    int first, last;
    int glyph_height, glyph_width;
    int total_height, total_width;
} GlyphAtlas;

GlyphAtlas* glyphatlas_create(SDL_Renderer* renderer, TTF_Font* font, uint16_t first, uint16_t last);
void        glyphatlas_destroy(GlyphAtlas* glyphatlas);
int         glyphatlas_measure_text(const GlyphAtlas* glyphatlas, const char* text);

void render_text_ui(SDL_Renderer* renderer, GlyphAtlas* glyphatlas,
                    const char* text, int x, int y, uint8_t r, uint8_t g, uint8_t b);
void render_text_ui_shadow(SDL_Renderer* renderer, GlyphAtlas* glyphatlas,
                           const char* text, int x, int y, uint8_t r, uint8_t g, uint8_t b);

/* Studio GPU-batched sprite-atlas renderer (2-3 draw calls per frame for 2,200+ soldiers & VFX) */
typedef struct StudioRenderer StudioRenderer;

StudioRenderer *studio_renderer_create(SDL_Renderer *renderer);
void            studio_renderer_destroy(StudioRenderer *sr);

/* Render the full battlefield diorama, soldiers, VFX, arrows, banners, and orders in ~3 batched draw calls. */
void studio_render_world(StudioRenderer *sr, SDL_Renderer *renderer, const Camera *camera,
                         World *world, const Scenario *scenario, const SceneUiState *ui,
                         const VfxSystem *vfx);

/* Render a cached studio-grade general portrait (zero CPU redraw unless archetype/mood changes). */
void studio_render_portrait(StudioRenderer *sr, SDL_Renderer *renderer,
                            int slot, float x, float y, float w, float h,
                            uint8_t faction, PortraitArchetype archetype,
                            PortraitMood mood, float pulse_t);

/* Draw a crisp heraldic unit-type icon (infantry/cavalry/archer/king) from the GPU atlas. */
void studio_draw_unit_icon(StudioRenderer *sr, SDL_Renderer *renderer,
                           float cx, float cy, float size,
                           uint8_t unit_type, int is_king, uint8_t faction);

/* Studio UI surface primitives (obsidian gradients, brushed gold bevels, drop shadows). */
void ui_fill_vgrad(SDL_Renderer *r, SDL_Rect rc, SDL_Color top, SDL_Color bot);
void ui_draw_panel(SDL_Renderer *r, SDL_Rect rc, SDL_Color top, SDL_Color bot,
                   SDL_Color border, int shadow_px, int gold_corners);
void ui_draw_bar_grad(SDL_Renderer *r, SDL_Rect rc, float frac,
                      SDL_Color c_lo, SDL_Color c_hi);

/* Overlay ring / segment helpers */
void render_ring_sdl(SDL_Renderer *renderer, const Camera *camera, float x, float y,
                     float rad, float thick, uint8_t r, uint8_t g, uint8_t b);
void render_dashed_ring_sdl(SDL_Renderer *renderer, const Camera *camera, float x, float y,
                            float rad, float thick, uint8_t r, uint8_t g, uint8_t b, uint8_t a);
void render_segment(SDL_Renderer* renderer, Camera* camera, float x1, float y1, float x2, float y2);
void render_thick_line_sdl(SDL_Renderer *renderer, const Camera *camera,
                           float x0, float y0, float x1, float y1, float thick,
                           uint8_t r, uint8_t g, uint8_t b, uint8_t a);