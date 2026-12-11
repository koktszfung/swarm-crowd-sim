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
void    camera_snap(Camera* camera);
void    camera_update(Camera* camera, float dt);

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

void render_text(SDL_Renderer* renderer, Camera* camera, GlyphAtlas* glyphatlas,
                 const char* text, int x, int y);
void render_text_colored(SDL_Renderer* renderer, Camera* camera, GlyphAtlas* glyphatlas,
                         const char* text, int x, int y, uint8_t r, uint8_t g, uint8_t b);
void render_text_ui(SDL_Renderer* renderer, GlyphAtlas* glyphatlas,
                    const char* text, int x, int y, uint8_t r, uint8_t g, uint8_t b);
void render_text_ui_shadow(SDL_Renderer* renderer, GlyphAtlas* glyphatlas,
                           const char* text, int x, int y, uint8_t r, uint8_t g, uint8_t b);

SDL_Texture *disc_texture_create(SDL_Renderer *renderer);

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

/* Legacy / compatibility helpers retained for bench & overlay rings */
void render_world_sdl(SDL_Renderer *renderer, const Camera *camera, SDL_Texture *disc,
                      SDL_Texture **bg_tex, World *world, const Scenario *scenario,
                      int colour_mode);
void render_world_sdl_ex(SDL_Renderer *renderer, const Camera *camera, SDL_Texture *disc,
                         SDL_Texture **bg_tex, World *world, const Scenario *scenario,
                         int colour_mode, const SceneUiState *ui);
void render_ring_sdl(SDL_Renderer *renderer, const Camera *camera, float x, float y,
                     float rad, float thick, uint8_t r, uint8_t g, uint8_t b);
void render_dashed_ring_sdl(SDL_Renderer *renderer, const Camera *camera, float x, float y,
                            float rad, float thick, uint8_t r, uint8_t g, uint8_t b, uint8_t a);
void render_segment(SDL_Renderer* renderer, Camera* camera, float x1, float y1, float x2, float y2);
void render_portrait_sdl(SDL_Renderer *renderer, SDL_Texture *disc,
                         float x, float y, float w, float h,
                         uint8_t faction, PortraitArchetype archetype,
                         PortraitMood mood, float pulse_t);