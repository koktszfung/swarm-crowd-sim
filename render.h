#pragma once

#include <stdio.h>
#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>
#include "common.h"
#include "swarm.h"
#include "scene_draw.h"
#include "portrait_draw.h"

typedef struct {
    float x, y;
    float speed;
    float scale;
    int view_w, view_h;
} Camera;

Camera* camera_create(float x, float y, float speed, float scale);
void    camera_destroy(Camera* camera);
void    camera_set_viewport(Camera* camera, int view_w, int view_h);
void    camera_fit_world(Camera* camera, int view_w, int view_h, int top_pad, int bot_pad);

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

SDL_Texture *disc_texture_create(SDL_Renderer *renderer);

/* Full-parity SDL2 world renderer backed by scene_draw_world() + Camera pan/zoom. */
void render_world_sdl(SDL_Renderer *renderer, const Camera *camera, SDL_Texture *disc,
                      SDL_Texture **bg_tex, World *world, const Scenario *scenario,
                      int colour_mode);
void render_world_sdl_ex(SDL_Renderer *renderer, const Camera *camera, SDL_Texture *disc,
                         SDL_Texture **bg_tex, World *world, const Scenario *scenario,
                         int colour_mode, const SceneUiState *ui);

/* Lightweight vector ring & segment helpers for interactive UI overlays. */
void render_ring_sdl(SDL_Renderer *renderer, const Camera *camera, float x, float y,
                     float rad, float thick, uint8_t r, uint8_t g, uint8_t b);
void render_dashed_ring_sdl(SDL_Renderer *renderer, const Camera *camera, float x, float y,
                            float rad, float thick, uint8_t r, uint8_t g, uint8_t b, uint8_t a);
void render_segment(SDL_Renderer* renderer, Camera* camera, float x1, float y1, float x2, float y2);

/* Phase V4: Ancient-era geometric general portrait in screen space. */
void render_portrait_sdl(SDL_Renderer *renderer, SDL_Texture *disc,
                         float x, float y, float w, float h,
                         uint8_t faction, PortraitArchetype archetype,
                         PortraitMood mood, float pulse_t);