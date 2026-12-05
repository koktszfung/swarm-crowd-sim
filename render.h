#pragma once

#include <stdio.h>
#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>
#include "common.h"
#include "swarm.h"
#include "scene_draw.h"

typedef struct {
    float x, y;
    float speed;
    float scale;
} Camera;

Camera* camera_create(float x, float y, float speed, float scale);
void camera_destroy(Camera* camera);

typedef struct {
    SDL_Texture *texture;
    SDL_Rect *rects;
    int first, last;
    int glyph_height, glyph_width;
    int total_height, total_width;
} GlyphAtlas;

GlyphAtlas* glyphatlas_create(SDL_Renderer* renderer, TTF_Font* font, uint16_t first, uint16_t last);
void glyphatlas_destroy(GlyphAtlas* glyphatlas);

void render_text(SDL_Renderer* renderer, Camera* camera, GlyphAtlas* glyphatlas, const char* text, int x, int y);
void render_text_colored(SDL_Renderer* renderer, Camera* camera, GlyphAtlas* glyphatlas, const char* text, int x, int y, uint8_t r, uint8_t g, uint8_t b);

typedef struct {
    SDL_Texture* texture;
    SDL_Rect* rects;
    size_t idx_min, idx_max; // inclusive range actually packed into rects
    int total_height, total_width;
} CircleAtlas;

CircleAtlas* circleatlas_create(SDL_Renderer* renderer, size_t idxmax);
void circleatlas_destroy(CircleAtlas* circleatlas);

void render_circle(SDL_Renderer* renderer, Camera* camera, CircleAtlas* circleatlas, float radius, int x, int y);
void render_circle_float(SDL_Renderer* renderer, Camera* camera, CircleAtlas* circleatlas, float radius, float x, float y);
void render_circle_float_colored(SDL_Renderer* renderer, Camera* camera, CircleAtlas* circleatlas, float radius, float x, float y, uint8_t r, uint8_t g, uint8_t b);

SDL_Texture *disc_texture_create(SDL_Renderer *renderer);
void render_discs_batch(SDL_Renderer *renderer, const Camera *camera, SDL_Texture *disc,
                        const Swarm *swarm, const uint8_t *rgb, int headings);

/* Full-parity SDL2 world renderer backed by scene_draw_world() + Camera pan/zoom. */
void render_world_sdl(SDL_Renderer *renderer, const Camera *camera, SDL_Texture *disc,
                      SDL_Texture **bg_tex, World *world, const Scenario *scenario,
                      int colour_mode, int crowd_scene);

void render_hashcell(SDL_Renderer* renderer, Camera* camera, float cell_dim, int32_t cx, int32_t cy);
void render_segment(SDL_Renderer* renderer, Camera* camera, float x1, float y1, float x2, float y2);