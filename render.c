#include "render.h"

#include <stdlib.h>
#include <string.h>
#include <math.h>

/* ==================== Smooth Damped Camera ==================== */

Camera* camera_create(float x, float y, float speed, float scale) {
    Camera* camera = calloc(1, sizeof(*camera));
    if (!camera) {
        fprintf(stderr, "Failed to allocate memory for Camera\n");
        return NULL;
    }
    camera->x = camera->target_x = x;
    camera->y = camera->target_y = y;
    camera->speed = speed;
    camera->scale = camera->target_scale = scale;
    camera->view_w = WORLD_WIDTH;
    camera->view_h = WORLD_HEIGHT;
    return camera;
}

void camera_destroy(Camera* camera) {
    free(camera);
}

void camera_set_viewport(Camera* camera, int view_w, int view_h) {
    if (!camera) return;
    camera->view_w = view_w > 0 ? view_w : 1;
    camera->view_h = view_h > 0 ? view_h : 1;
}

void camera_fit_world(Camera* camera, int view_w, int view_h, int top_pad, int bot_pad) {
    if (!camera) return;
    camera_set_viewport(camera, view_w, view_h);
    const float margin = 16.0f;
    float play_w = (float)view_w - margin * 2.0f;
    float play_h = (float)(view_h - top_pad - bot_pad) - margin * 2.0f;
    if (play_w < 64.0f) play_w = 64.0f;
    if (play_h < 64.0f) play_h = 64.0f;
    float sx = play_w / (float)WORLD_WIDTH;
    float sy = play_h / (float)WORLD_HEIGHT;
    float scale = sx < sy ? sx : sy;
    if (scale < MIN_SCALE) scale = MIN_SCALE;
    if (scale > MAX_SCALE) scale = MAX_SCALE;
    float play_cy = (float)top_pad + (float)(view_h - top_pad - bot_pad) * 0.5f;
    camera->target_scale = scale;
    camera->target_x = (float)WORLD_WIDTH * 0.5f;
    camera->target_y = (float)WORLD_HEIGHT * 0.5f - (play_cy - (float)view_h * 0.5f) / scale;
    camera->scale = camera->target_scale;
    camera->x = camera->target_x;
    camera->y = camera->target_y;
}

void camera_snap(Camera* camera) {
    if (!camera) return;
    camera->x = camera->target_x;
    camera->y = camera->target_y;
    camera->scale = camera->target_scale;
}

void camera_update(Camera* camera, float dt) {
    if (!camera) return;
    if (dt < 0.0f) dt = 0.0f;
    if (dt > 0.05f) dt = 0.05f;
    float k = 1.0f - expf(-16.0f * dt);
    camera->x += (camera->target_x - camera->x) * k;
    camera->y += (camera->target_y - camera->y) * k;
    camera->scale += (camera->target_scale - camera->scale) * k;
    if (fabsf(camera->target_x - camera->x) < 0.05f) camera->x = camera->target_x;
    if (fabsf(camera->target_y - camera->y) < 0.05f) camera->y = camera->target_y;
    if (fabsf(camera->target_scale - camera->scale) < 1e-4f) camera->scale = camera->target_scale;
}

/* ==================== Glyph Atlas & Typography ==================== */

GlyphAtlas* glyphatlas_create(SDL_Renderer* renderer, TTF_Font* font, uint16_t first, uint16_t last) {
    GlyphAtlas* glyphatlas = calloc(1, sizeof(*glyphatlas));
    if (!glyphatlas) return NULL;

    size_t count = (size_t)(last - first + 1);
    glyphatlas->rects = calloc(count, sizeof(*glyphatlas->rects));
    if (!glyphatlas->rects) {
        glyphatlas_destroy(glyphatlas);
        return NULL;
    }

    glyphatlas->first = first;
    glyphatlas->last = last;
    glyphatlas->glyph_height = TTF_FontHeight(font);
    int sp_adv = 0;
    if (TTF_GlyphIsProvided(font, ' ') &&
        TTF_GlyphMetrics(font, ' ', NULL, NULL, NULL, NULL, &sp_adv) == 0 &&
        sp_adv > 0) {
        glyphatlas->glyph_width = sp_adv;
    } else {
        glyphatlas->glyph_width = glyphatlas->glyph_height / 3;
    }

    SDL_Surface **glyphs = calloc(count, sizeof(*glyphs));
    if (!glyphs) {
        glyphatlas_destroy(glyphatlas);
        return NULL;
    }

    SDL_Color white = {255, 255, 255, 255};
    int total_width = 1;
    int max_height = glyphatlas->glyph_height;
    for (uint16_t c = first; c <= last; ++c) {
        size_t idx = (size_t)(c - first);
        if (!TTF_GlyphIsProvided(font, c)) {
            glyphatlas->rects[idx].w = glyphatlas->glyph_width;
            glyphatlas->rects[idx].h = 0;
            continue;
        }
        SDL_Surface *gs = TTF_RenderGlyph_Blended(font, c, white);
        if (gs) {
            glyphs[idx] = gs;
            total_width += gs->w + 1;
            if (gs->h > max_height) max_height = gs->h;
        }
    }
    glyphatlas->total_height = max_height;
    glyphatlas->total_width = total_width;

    SDL_Surface* surf = SDL_CreateRGBSurfaceWithFormat(
        0, total_width, max_height, 32, SDL_PIXELFORMAT_RGBA32
    );
    if (!surf) {
        for (size_t i = 0; i < count; ++i) if (glyphs[i]) SDL_FreeSurface(glyphs[i]);
        free(glyphs);
        glyphatlas_destroy(glyphatlas);
        return NULL;
    }
    SDL_SetSurfaceBlendMode(surf, SDL_BLENDMODE_NONE);
    SDL_FillRect(surf, NULL, 0x00000000);

    int x = 0;
    for (size_t idx = 0; idx < count; ++idx) {
        SDL_Surface *gs = glyphs[idx];
        if (!gs) continue;
        SDL_SetSurfaceBlendMode(gs, SDL_BLENDMODE_NONE);
        SDL_Rect dst = {x, 0, gs->w, gs->h};
        SDL_BlitSurface(gs, NULL, surf, &dst);
        glyphatlas->rects[idx] = (SDL_Rect){x, 0, gs->w, gs->h};
        x += gs->w + 1;
        SDL_FreeSurface(gs);
    }
    free(glyphs);

    glyphatlas->texture = SDL_CreateTextureFromSurface(renderer, surf);
    SDL_FreeSurface(surf);
    if (!glyphatlas->texture) {
        glyphatlas_destroy(glyphatlas);
        return NULL;
    }
    SDL_SetTextureBlendMode(glyphatlas->texture, SDL_BLENDMODE_BLEND);
    return glyphatlas;
}

void glyphatlas_destroy(GlyphAtlas* glyphatlas) {
    if (!glyphatlas) return;
    if (glyphatlas->texture) SDL_DestroyTexture(glyphatlas->texture);
    free(glyphatlas->rects);
    free(glyphatlas);
}

/* Decode next ASCII glyph or translate common UTF-8 punctuation (em-dash, en-dash, bullet) */
static inline unsigned char next_ui_glyph(const char **pp) {
    const unsigned char *s = (const unsigned char *)(*pp);
    unsigned char c = *s++;
    if (c == 0xE2 && s[0] == 0x80 && (s[1] == 0x94 || s[1] == 0x93)) {
        /* UTF-8 em-dash / en-dash -> crisp ASCII hyphen */
        *pp = (const char *)(s + 2);
        return (unsigned char)'-';
    }
    if (c == 0xC2 && s[0] == 0xB7) {
        *pp = (const char *)(s + 1);
        return (unsigned char)'|';
    }
    *pp = (const char *)s;
    return c;
}

int glyphatlas_measure_text(const GlyphAtlas* glyphatlas, const char* text) {
    if (!glyphatlas || !text) return 0;
    int w = 0;
    while (*text) {
        unsigned char c = next_ui_glyph(&text);
        if (c == ' ') {
            w += glyphatlas->glyph_width;
            continue;
        }
        if (c < glyphatlas->first || c > glyphatlas->last) continue;
        SDL_Rect src = glyphatlas->rects[c - glyphatlas->first];
        if (src.h == 0) continue;
        w += src.w;
    }
    return w;
}

void render_text(SDL_Renderer* renderer, Camera* camera, GlyphAtlas* glyphatlas,
                 const char* text, int x, int y) {
    if (!glyphatlas || !text) return;
    int pen_x = x;
    float half_w = (float)camera->view_w * 0.5f;
    float half_h = (float)camera->view_h * 0.5f;
    while (*text) {
        unsigned char c = next_ui_glyph(&text);
        if (c == ' ') {
            pen_x += glyphatlas->glyph_width;
            continue;
        }
        if (c < glyphatlas->first || c > glyphatlas->last) continue;
        SDL_Rect src = glyphatlas->rects[c - glyphatlas->first];
        if (src.h == 0) continue;
        SDL_Rect dst;
        dst.x = (int)(((float)pen_x - camera->x) * camera->scale + half_w);
        dst.y = (int)(((float)y - camera->y) * camera->scale + half_h);
        dst.w = (int)((float)src.w * camera->scale);
        dst.h = (int)((float)src.h * camera->scale);
        SDL_RenderCopy(renderer, glyphatlas->texture, &src, &dst);
        pen_x += src.w;
    }
}

void render_text_colored(SDL_Renderer* renderer, Camera* camera, GlyphAtlas* glyphatlas,
                         const char* text, int x, int y, uint8_t r, uint8_t g, uint8_t b) {
    if (!glyphatlas || !text) return;
    SDL_SetTextureColorMod(glyphatlas->texture, r, g, b);
    render_text(renderer, camera, glyphatlas, text, x, y);
    SDL_SetTextureColorMod(glyphatlas->texture, 255, 255, 255);
}

void render_text_ui(SDL_Renderer* renderer, GlyphAtlas* glyphatlas,
                    const char* text, int x, int y, uint8_t r, uint8_t g, uint8_t b) {
    if (!glyphatlas || !text) return;
    SDL_SetTextureColorMod(glyphatlas->texture, r, g, b);
    SDL_SetTextureAlphaMod(glyphatlas->texture, 255);
    int pen_x = x;
    while (*text) {
        unsigned char c = next_ui_glyph(&text);
        if (c == ' ') {
            pen_x += glyphatlas->glyph_width;
            continue;
        }
        if (c < glyphatlas->first || c > glyphatlas->last) continue;
        SDL_Rect src = glyphatlas->rects[c - glyphatlas->first];
        if (src.h == 0) continue;
        SDL_Rect dst = {pen_x, y, src.w, src.h};
        SDL_RenderCopy(renderer, glyphatlas->texture, &src, &dst);
        pen_x += src.w;
    }
    SDL_SetTextureColorMod(glyphatlas->texture, 255, 255, 255);
}

void render_text_ui_shadow(SDL_Renderer* renderer, GlyphAtlas* glyphatlas,
                           const char* text, int x, int y, uint8_t r, uint8_t g, uint8_t b) {
    if (!glyphatlas || !text) return;
    SDL_SetTextureColorMod(glyphatlas->texture, 6, 8, 12);
    SDL_SetTextureAlphaMod(glyphatlas->texture, 185);
    int pen_x = x + 1;
    const char *p = text;
    while (*p) {
        unsigned char c = next_ui_glyph(&p);
        if (c == ' ') { pen_x += glyphatlas->glyph_width; continue; }
        if (c < glyphatlas->first || c > glyphatlas->last) continue;
        SDL_Rect src = glyphatlas->rects[c - glyphatlas->first];
        if (src.h == 0) continue;
        SDL_Rect dst = {pen_x, y + 1, src.w, src.h};
        SDL_RenderCopy(renderer, glyphatlas->texture, &src, &dst);
        pen_x += src.w;
    }
    render_text_ui(renderer, glyphatlas, text, x, y, r, g, b);
}

/* ==================== Studio UI Primitives ==================== */

static int renderer_is_software(SDL_Renderer *r) {
    static SDL_Renderer *cached_r = NULL;
    static int cached_sw = 0;
    if (r != cached_r) {
        SDL_RendererInfo info;
        cached_r = r;
        cached_sw = (r && SDL_GetRendererInfo(r, &info) == 0 &&
                     (info.flags & SDL_RENDERER_SOFTWARE) != 0) ? 1 : 0;
    }
    return cached_sw;
}

void ui_fill_vgrad(SDL_Renderer *r, SDL_Rect rc, SDL_Color top, SDL_Color bot) {
    if (!r || rc.w <= 0 || rc.h <= 0) return;
    if (renderer_is_software(r)) {
        /* Fast SIMD-filled horizontal bands on CPU software SDL2 (10x faster than SW_RenderGeometry) */
        int step = (rc.h >= 24) ? 4 : 2;
        float inv_h = 1.0f / (float)(rc.h > 1 ? rc.h - 1 : 1);
        for (int dy = 0; dy < rc.h; dy += step) {
            int bh = (dy + step <= rc.h) ? step : (rc.h - dy);
            float t = ((float)dy + 0.5f * (float)bh) * inv_h;
            uint8_t cr = (uint8_t)((float)top.r + ((float)bot.r - (float)top.r) * t);
            uint8_t cg = (uint8_t)((float)top.g + ((float)bot.g - (float)top.g) * t);
            uint8_t cb = (uint8_t)((float)top.b + ((float)bot.b - (float)top.b) * t);
            uint8_t ca = (uint8_t)((float)top.a + ((float)bot.a - (float)top.a) * t);
            SDL_SetRenderDrawColor(r, cr, cg, cb, ca);
            SDL_Rect band = {rc.x, rc.y + dy, rc.w, bh};
            SDL_RenderFillRect(r, &band);
        }
        return;
    }
    float x0 = (float)rc.x, y0 = (float)rc.y;
    float x1 = (float)(rc.x + rc.w), y1 = (float)(rc.y + rc.h);
    SDL_Vertex v[4] = {
        { {x0, y0}, top, {0, 0} },
        { {x1, y0}, top, {0, 0} },
        { {x1, y1}, bot, {0, 0} },
        { {x0, y1}, bot, {0, 0} }
    };
    static const int idx[6] = {0, 1, 2, 0, 2, 3};
    SDL_RenderGeometry(r, NULL, v, 4, idx, 6);
}

void ui_draw_panel(SDL_Renderer *r, SDL_Rect rc, SDL_Color top, SDL_Color bot,
                   SDL_Color border, int shadow_px, int gold_corners) {
    if (!r || rc.w <= 0 || rc.h <= 0) return;
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    /* Soft multi-layer drop shadow */
    for (int s = shadow_px; s >= 1; --s) {
        SDL_Rect sh = {rc.x + s, rc.y + s + 1, rc.w, rc.h};
        uint8_t a = (uint8_t)(42 / (s + 1) + 12);
        SDL_SetRenderDrawColor(r, 4, 6, 10, a);
        SDL_RenderFillRect(r, &sh);
    }
    ui_fill_vgrad(r, rc, top, bot);
    /* Subtle inner top metallic sheen hairline */
    SDL_SetRenderDrawColor(r, 255, 244, 220, 22);
    SDL_RenderDrawLine(r, rc.x + 1, rc.y + 1, rc.x + rc.w - 2, rc.y + 1);
    /* Outer beveled border */
    SDL_SetRenderDrawColor(r, border.r, border.g, border.b, border.a);
    SDL_RenderDrawRect(r, &rc);
    if (gold_corners && rc.w >= 24 && rc.h >= 20) {
        int t = 6;
        SDL_SetRenderDrawColor(r, 212, 178, 106, 215);
        /* Top-left */
        SDL_RenderDrawLine(r, rc.x, rc.y, rc.x + t, rc.y);
        SDL_RenderDrawLine(r, rc.x, rc.y, rc.x, rc.y + t);
        /* Top-right */
        SDL_RenderDrawLine(r, rc.x + rc.w - 1 - t, rc.y, rc.x + rc.w - 1, rc.y);
        SDL_RenderDrawLine(r, rc.x + rc.w - 1, rc.y, rc.x + rc.w - 1, rc.y + t);
        /* Bottom-left */
        SDL_RenderDrawLine(r, rc.x, rc.y + rc.h - 1, rc.x + t, rc.y + rc.h - 1);
        SDL_RenderDrawLine(r, rc.x, rc.y + rc.h - 1 - t, rc.x, rc.y + rc.h - 1);
        /* Bottom-right */
        SDL_RenderDrawLine(r, rc.x + rc.w - 1 - t, rc.y + rc.h - 1, rc.x + rc.w - 1, rc.y + rc.h - 1);
        SDL_RenderDrawLine(r, rc.x + rc.w - 1, rc.y + rc.h - 1 - t, rc.x + rc.w - 1, rc.y + rc.h - 1);
    }
}

void ui_draw_bar_grad(SDL_Renderer *r, SDL_Rect rc, float frac,
                      SDL_Color c_lo, SDL_Color c_hi) {
    if (!r || rc.w <= 0 || rc.h <= 0) return;
    if (frac < 0.0f) frac = 0.0f;
    if (frac > 1.0f) frac = 1.0f;
    SDL_SetRenderDrawColor(r, 8, 10, 15, 235);
    SDL_RenderFillRect(r, &rc);
    int fw = (int)((float)rc.w * frac + 0.5f);
    if (fw > 0) {
        if (renderer_is_software(r)) {
            int segs = 4;
            for (int s = 0; s < segs; ++s) {
                int x0 = rc.x + (fw * s) / segs;
                int x1 = rc.x + (fw * (s + 1)) / segs;
                if (x1 <= x0) continue;
                float t = ((float)s + 0.5f) / (float)segs;
                SDL_SetRenderDrawColor(r,
                    (uint8_t)((float)c_lo.r + ((float)c_hi.r - (float)c_lo.r) * t),
                    (uint8_t)((float)c_lo.g + ((float)c_hi.g - (float)c_lo.g) * t),
                    (uint8_t)((float)c_lo.b + ((float)c_hi.b - (float)c_lo.b) * t),
                    255);
                SDL_Rect seg = {x0, rc.y, x1 - x0, rc.h};
                SDL_RenderFillRect(r, &seg);
            }
        } else {
            float x0 = (float)rc.x, y0 = (float)rc.y;
            float x1 = (float)(rc.x + fw), y1 = (float)(rc.y + rc.h);
            SDL_Vertex v[4] = {
                { {x0, y0}, c_lo, {0, 0} },
                { {x1, y0}, c_hi, {0, 0} },
                { {x1, y1}, c_hi, {0, 0} },
                { {x0, y1}, c_lo, {0, 0} }
            };
            static const int idx[6] = {0, 1, 2, 0, 2, 3};
            SDL_RenderGeometry(r, NULL, v, 4, idx, 6);
        }
        if (rc.h >= 3) {
            SDL_SetRenderDrawColor(r, 255, 255, 255, 52);
            SDL_RenderDrawLine(r, rc.x, rc.y, rc.x + fw - 1, rc.y);
        }
    }
}

/* ==================== Procedural 1024x512 Miniature Sprite Atlas ==================== */

#define ATLAS_COLS 8
#define ATLAS_ROWS 5
#define TILE_SZ    128
#define ATLAS_W    (ATLAS_COLS * TILE_SZ)
#define ATLAS_H    (ATLAS_ROWS * TILE_SZ)

/* Tile indices */
enum {
    /* Row 0: Blue Imperial */
    T_BLUE_INF = 0, T_BLUE_BRACE = 1, T_BLUE_CAV = 2, T_BLUE_ARC = 3,
    T_BLUE_OFF = 4, T_BLUE_KING  = 5, T_BLUE_DEAD = 6, T_BLUE_ROUT = 7,
    /* Row 1: Red Crimson */
    T_RED_INF  = 8, T_RED_BRACE  = 9, T_RED_CAV  = 10, T_RED_ARC  = 11,
    T_RED_OFF  = 12, T_RED_KING  = 13, T_RED_DEAD = 14, T_RED_ROUT = 15,
    /* Row 2: VFX & Projectiles */
    T_SHADOW = 16, T_DUST = 17, T_SPARK = 18, T_BLOCK = 19,
    T_SLASH  = 20, T_SCAR = 21, T_ARROW = 22, T_GLOW  = 23,
    /* Row 3: Heraldry & UI */
    T_KING_RING = 24, T_SEL_RING = 25, T_BANNER_PLATE = 26, T_ICO_INF = 27,
    T_ICO_CAV   = 28, T_ICO_ARC  = 29, T_ICO_KING     = 30, T_WHITE   = 31,
    /* Row 4: Grand Landscape 2.5D Canopy & Castle Tower Sprites */
    T_TREE_OAK = 32, T_TREE_PINE = 33, T_TREE_AUTUMN = 34,
    T_CASTLE_TOWER = 35, T_CASTLE_KEEP = 36
};

static inline float clampf01(float v) {
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

static inline float smoothstepf(float e0, float e1, float x) {
    float t = clampf01((x - e0) / (e1 - e0));
    return t * t * (3.0f - 2.0f * t);
}

/* Alpha-over blend onto 128x128 RGBA tile buffer */
static inline void tile_blend(uint8_t *tile, int x, int y,
                              float r, float g, float b, float a) {
    if (x < 0 || y < 0 || x >= TILE_SZ || y >= TILE_SZ || a <= 0.001f) return;
    if (a > 1.0f) a = 1.0f;
    uint8_t *p = tile + ((size_t)y * TILE_SZ + (size_t)x) * 4u;
    float da = (float)p[3] * (1.0f / 255.0f);
    float out_a = a + da * (1.0f - a);
    if (out_a <= 1e-4f) return;
    float inv = 1.0f / out_a;
    float dr = (float)p[0], dg = (float)p[1], db = (float)p[2];
    float rr = (r * a + dr * da * (1.0f - a)) * inv;
    float rg = (g * a + dg * da * (1.0f - a)) * inv;
    float rb = (b * a + db * da * (1.0f - a)) * inv;
    p[0] = (uint8_t)fminf(255.0f, fmaxf(0.0f, rr));
    p[1] = (uint8_t)fminf(255.0f, fmaxf(0.0f, rg));
    p[2] = (uint8_t)fminf(255.0f, fmaxf(0.0f, rb));
    p[3] = (uint8_t)fminf(255.0f, fmaxf(0.0f, out_a * 255.0f));
}

/* Shaded 3D dome circle with NW golden-hour key light + rim + dark ink outline */
static void paint_dome(uint8_t *tile, float cx, float cy, float rad,
                       float r, float g, float b, float spec_amt, float outline_px) {
    int x0 = (int)floorf(cx - rad - outline_px - 2.0f);
    int x1 = (int)ceilf(cx + rad + outline_px + 2.0f);
    int y0 = (int)floorf(cy - rad - outline_px - 2.0f);
    int y1 = (int)ceilf(cy + rad + outline_px + 2.0f);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= TILE_SZ) x1 = TILE_SZ - 1;
    if (y1 >= TILE_SZ) y1 = TILE_SZ - 1;
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            float dx = (float)x + 0.5f - cx;
            float dy = (float)y + 0.5f - cy;
            float d = sqrtf(dx * dx + dy * dy);
            if (outline_px > 0.0f) {
                float oa = clampf01((rad + outline_px + 0.6f) - d);
                if (oa > 0.0f) tile_blend(tile, x, y, 16.0f, 18.0f, 24.0f, oa * 0.90f);
            }
            float cov = clampf01((rad + 0.55f) - d);
            if (cov <= 0.0f) continue;
            float nx = dx / fmaxf(1.0f, rad);
            float ny = dy / fmaxf(1.0f, rad);
            float nz = sqrtf(fmaxf(0.05f, 1.0f - clampf01(nx * nx + ny * ny)));
            float ndotl = clampf01(-nx * 0.58f - ny * 0.58f + nz * 0.57f);
            float shade = 0.48f + 0.68f * ndotl;
            /* Metallic / specular highlight */
            float hx = -0.35f, hy = -0.35f, hz = 0.87f;
            float sp = powf(clampf01(nx * hx + ny * hy + nz * hz), 14.0f) * spec_amt;
            float rr = r * shade + 255.0f * sp;
            float rg = g * shade + 246.0f * sp;
            float rb = b * shade + 225.0f * sp;
            tile_blend(tile, x, y, rr, rg, rb, cov);
        }
    }
}

/* Shaded 3D capsule segment (for shoulders, cloaks, spears, horse body, bows) */
static void paint_capsule(uint8_t *tile, float x0, float y0, float x1, float y1,
                          float rad, float r, float g, float b, float spec_amt, float outline_px) {
    float minx = fminf(x0, x1) - rad - outline_px - 2.0f;
    float maxx = fmaxf(x0, x1) + rad + outline_px + 2.0f;
    float miny = fminf(y0, y1) - rad - outline_px - 2.0f;
    float maxy = fmaxf(y0, y1) + rad + outline_px + 2.0f;
    int ix0 = (int)floorf(minx), ix1 = (int)ceilf(maxx);
    int iy0 = (int)floorf(miny), iy1 = (int)ceilf(maxy);
    if (ix0 < 0) ix0 = 0;
    if (iy0 < 0) iy0 = 0;
    if (ix1 >= TILE_SZ) ix1 = TILE_SZ - 1;
    if (iy1 >= TILE_SZ) iy1 = TILE_SZ - 1;
    float vx = x1 - x0, vy = y1 - y0;
    float l2 = vx * vx + vy * vy;
    for (int y = iy0; y <= iy1; ++y) {
        for (int x = ix0; x <= ix1; ++x) {
            float px = (float)x + 0.5f, py = (float)y + 0.5f;
            float t = (l2 > 1e-5f) ? clampf01(((px - x0) * vx + (py - y0) * vy) / l2) : 0.0f;
            float cx = x0 + vx * t, cy = y0 + vy * t;
            float dx = px - cx, dy = py - cy;
            float d = sqrtf(dx * dx + dy * dy);
            if (outline_px > 0.0f) {
                float oa = clampf01((rad + outline_px + 0.6f) - d);
                if (oa > 0.0f) tile_blend(tile, x, y, 16.0f, 18.0f, 24.0f, oa * 0.88f);
            }
            float cov = clampf01((rad + 0.55f) - d);
            if (cov <= 0.0f) continue;
            float nx = dx / fmaxf(1.0f, rad);
            float ny = dy / fmaxf(1.0f, rad);
            float nz = sqrtf(fmaxf(0.08f, 1.0f - clampf01(nx * nx + ny * ny)));
            float ndotl = clampf01(-nx * 0.58f - ny * 0.58f + nz * 0.57f);
            float shade = 0.52f + 0.64f * ndotl;
            float sp = powf(clampf01(-nx * 0.35f - ny * 0.35f + nz * 0.87f), 12.0f) * spec_amt;
            tile_blend(tile, x, y, r * shade + 255.0f * sp, g * shade + 245.0f * sp, b * shade + 225.0f * sp, cov);
        }
    }
}

/* Shaded curved shield arc facing +X (centered at cx, cy) */
static void paint_shield_arc(uint8_t *tile, float cx, float cy, float rad, float half_ang,
                             float thick, float r, float g, float b, float trim_r, float trim_g, float trim_b) {
    int segs = 14;
    float a0 = -half_ang, a1 = half_ang;
    /* Outer dark outline */
    for (int i = 0; i < segs; ++i) {
        float t0 = a0 + (a1 - a0) * (float)i / (float)segs;
        float t1 = a0 + (a1 - a0) * (float)(i + 1) / (float)segs;
        paint_capsule(tile, cx + cosf(t0) * rad, cy + sinf(t0) * rad,
                      cx + cosf(t1) * rad, cy + sinf(t1) * rad,
                      thick * 0.5f + 2.2f, 20.0f, 22.0f, 28.0f, 0.0f, 0.0f);
    }
    /* Gold/steel metallic shield rim */
    for (int i = 0; i < segs; ++i) {
        float t0 = a0 + (a1 - a0) * (float)i / (float)segs;
        float t1 = a0 + (a1 - a0) * (float)(i + 1) / (float)segs;
        paint_capsule(tile, cx + cosf(t0) * rad, cy + sinf(t0) * rad,
                      cx + cosf(t1) * rad, cy + sinf(t1) * rad,
                      thick * 0.5f + 0.8f, trim_r, trim_g, trim_b, 0.42f, 0.0f);
    }
    /* Painted faction shield face */
    for (int i = 0; i < segs; ++i) {
        float t0 = a0 + (a1 - a0) * (float)i / (float)segs;
        float t1 = a0 + (a1 - a0) * (float)(i + 1) / (float)segs;
        paint_capsule(tile, cx + cosf(t0) * rad, cy + sinf(t0) * rad,
                      cx + cosf(t1) * rad, cy + sinf(t1) * rad,
                      thick * 0.34f, r, g, b, 0.25f, 0.0f);
    }
    /* Metallic center shield boss */
    paint_dome(tile, cx + rad + 0.8f, cy, thick * 0.52f, trim_r, trim_g, trim_b, 0.65f, 1.2f);
}

static void paint_contact_ao(uint8_t *tile, float cx, float cy, float rx, float ry, float strength) {
    int x0 = (int)floorf(cx - rx - 2.0f);
    int x1 = (int)ceilf(cx + rx + 2.0f);
    int y0 = (int)floorf(cy - ry - 2.0f);
    int y1 = (int)ceilf(cy + ry + 2.0f);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= TILE_SZ) x1 = TILE_SZ - 1;
    if (y1 >= TILE_SZ) y1 = TILE_SZ - 1;
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            float dx = ((float)x + 0.5f - cx) / rx;
            float dy = ((float)y + 0.5f - cy) / ry;
            float r2 = dx * dx + dy * dy;
            if (r2 < 1.0f) {
                float a = expf(-r2 * 2.4f) * (1.0f - r2) * strength;
                tile_blend(tile, x, y, 14.0f, 18.0f, 12.0f, a);
            }
        }
    }
}

typedef struct {
    float pri_r, pri_g, pri_b;     /* Vibrant faction surcoat / barding */
    float arm_r, arm_g, arm_b;     /* Tinted faction steel armor */
    float sh_r,  sh_g,  sh_b;      /* Bold heraldic lacquer shield */
    float trim_r, trim_g, trim_b;  /* Burnished gold / ivory trim */
    float helm_r, helm_g, helm_b;  /* Sunlit helmet steel */
    float cloak_r, cloak_g, cloak_b;
    float horse_r, horse_g, horse_b;
} FactionLook;

static const FactionLook LOOK_BLUE = {
    .pri_r = 44,  .pri_g = 136, .pri_b = 248,
    .arm_r = 96,  .arm_g = 152, .arm_b = 224,
    .sh_r  = 34,  .sh_g  = 124, .sh_b  = 244,
    .trim_r = 244, .trim_g = 216, .trim_b = 134,
    .helm_r = 186, .helm_g = 210, .helm_b = 236,
    .cloak_r = 28, .cloak_g = 94, .cloak_b = 204,
    .horse_r = 134, .horse_g = 96, .horse_b = 64
};

static const FactionLook LOOK_RED = {
    .pri_r = 234, .pri_g = 52,  .pri_b = 46,
    .arm_r = 166, .arm_g = 68,  .arm_b = 62,
    .sh_r  = 216, .sh_g  = 40,  .sh_b  = 38,
    .trim_r = 246, .trim_g = 200, .trim_b = 104,
    .helm_r = 162, .helm_g = 144, .helm_b = 136,
    .cloak_r = 166, .cloak_g = 28, .cloak_b = 30,
    .horse_r = 92,  .horse_g = 56, .horse_b = 40
};

static void paint_infantry_tile(uint8_t *tile, const FactionLook *L, int braced, int is_officer, int is_king, int routing) {
    float cx = 64.0f, cy = 64.0f;
    /* Baked soft ground AO shadow directly under soldier (eliminates 2,200 extra shadow quads/frame) */
    paint_contact_ao(tile, cx + 1.0f, cy + 2.0f, 38.0f, 38.0f, 0.62f);

    /* Vibrant trailing faction cloak / mantle (-X) */
    if (is_king || is_officer) {
        paint_capsule(tile, cx - 28.0f, cy - 13.0f, cx - 6.0f, cy, 14.0f,
                      L->pri_r, L->pri_g, L->pri_b, 0.14f, 2.2f);
        paint_capsule(tile, cx - 28.0f, cy + 13.0f, cx - 6.0f, cy, 14.0f,
                      L->pri_r, L->pri_g, L->pri_b, 0.14f, 2.2f);
        paint_capsule(tile, cx - 30.0f, cy, cx - 2.0f, cy, 16.0f,
                      L->pri_r, L->pri_g, L->pri_b, 0.18f, 2.0f);
    } else {
        paint_capsule(tile, cx - 15.0f, cy - 11.0f, cx - 15.0f, cy + 11.0f, 12.5f,
                      L->cloak_r, L->cloak_g, L->cloak_b, 0.10f, 2.0f);
    }

    /* Right-hand gleaming steel spear / gladius projecting +X */
    if (!routing) {
        float wy = cy + 19.0f;
        float wlen = braced ? 50.0f : 40.0f;
        paint_capsule(tile, cx - 10.0f, wy, cx + wlen - 16.0f, wy, 3.0f, 136, 102, 64, 0.12f, 1.5f);
        paint_capsule(tile, cx + wlen - 18.0f, wy, cx + wlen, wy, 3.8f, 242, 248, 255, 0.80f, 1.4f);
    }

    /* Bold enameled faction surcoat torso & faction-lacquered pauldrons */
    float sh_span = is_king ? 21.5f : 19.5f;
    float sh_rad  = is_king ? 15.5f : 14.2f;
    paint_capsule(tile, cx - 2.0f, cy - sh_span * 0.78f, cx - 2.0f, cy + sh_span * 0.78f,
                  sh_rad, L->pri_r, L->pri_g, L->pri_b, 0.20f, 2.4f);
    float pr = is_king ? L->trim_r : L->arm_r;
    float pg = is_king ? L->trim_g : L->arm_g;
    float pb = is_king ? L->trim_b : L->arm_b;
    paint_dome(tile, cx - 1.5f, cy - sh_span * 0.86f, sh_rad * 0.80f, pr, pg, pb, 0.48f, 1.9f);
    paint_dome(tile, cx - 1.5f, cy + sh_span * 0.86f, sh_rad * 0.80f, pr, pg, pb, 0.48f, 1.9f);
    if (is_officer || is_king) {
        paint_dome(tile, cx - 1.5f, cy - sh_span * 0.86f, sh_rad * 0.38f, L->trim_r, L->trim_g, L->trim_b, 0.75f, 0.8f);
        paint_dome(tile, cx - 1.5f, cy + sh_span * 0.86f, sh_rad * 0.38f, L->trim_r, L->trim_g, L->trim_b, 0.75f, 0.8f);
    }

    /* Bold front curved faction tower shield (wide gold-rimmed shield wall if braced) */
    if (!routing) {
        float sh_r = braced ? 27.5f : 25.0f;
        float sh_a = braced ? 1.24f : 0.94f;
        float sh_t = braced ? 13.0f : 10.6f;
        float sh_cy = braced ? cy : (cy - 3.5f);
        paint_shield_arc(tile, cx + 2.0f, sh_cy, sh_r, sh_a, sh_t,
                         L->sh_r, L->sh_g, L->sh_b,
                         braced ? 255.0f : L->trim_r,
                         braced ? 230.0f : L->trim_g,
                         braced ? 142.0f : L->trim_b);
    }

    /* Crested sunlit helmet / royal golden crown */
    if (routing) {
        paint_dome(tile, cx + 2.0f, cy, 13.5f, 244, 240, 232, 0.30f, 2.0f);
    } else if (is_king) {
        paint_dome(tile, cx + 2.0f, cy, 16.0f, 250, 212, 88, 0.80f, 2.2f);
        paint_dome(tile, cx + 2.0f, cy, 8.6f, L->pri_r, L->pri_g, L->pri_b, 0.45f, 1.4f);
        paint_dome(tile, cx + 2.0f, cy, 4.0f, 255, 246, 194, 0.88f, 0.8f);
    } else {
        paint_dome(tile, cx + 2.0f, cy, 12.8f, L->helm_r, L->helm_g, L->helm_b, 0.62f, 2.0f);
        /* Bold faction crest plume along facing axis */
        paint_capsule(tile, cx - 9.0f, cy, cx + 11.0f, cy, 4.2f,
                      is_officer ? L->trim_r : L->pri_r,
                      is_officer ? L->trim_g : L->pri_g,
                      is_officer ? L->trim_b : L->pri_b, 0.50f, 1.1f);
    }
}

static void paint_cavalry_tile(uint8_t *tile, const FactionLook *L) {
    float cx = 64.0f, cy = 64.0f;
    paint_contact_ao(tile, cx, cy + 2.0f, 48.0f, 28.0f, 0.62f);

    /* Flowing tail */
    paint_capsule(tile, cx - 44.0f, cy, cx - 28.0f, cy, 5.0f, 44, 34, 26, 0.1f, 1.6f);
    /* Muscular warhorse torso */
    paint_capsule(tile, cx - 26.0f, cy, cx + 22.0f, cy, 16.0f, L->horse_r, L->horse_g, L->horse_b, 0.22f, 2.4f);
    /* Neck & sculpted horse head extending +X */
    paint_capsule(tile, cx + 18.0f, cy, cx + 38.0f, cy, 9.4f, L->horse_r * 0.90f, L->horse_g * 0.90f, L->horse_b * 0.90f, 0.25f, 2.0f);
    paint_dome(tile, cx + 40.0f, cy, 7.4f, L->horse_r * 0.82f, L->horse_g * 0.82f, L->horse_b * 0.82f, 0.22f, 1.8f);
    paint_capsule(tile, cx + 33.0f, cy, cx + 43.0f, cy, 3.0f, L->helm_r, L->helm_g, L->helm_b, 0.65f, 1.0f);
    paint_capsule(tile, cx + 14.0f, cy, cx + 30.0f, cy, 3.4f, 38, 26, 20, 0.08f, 0.8f);

    /* Vibrant silk faction caparison / barding draped over horse flanks with gold trim */
    paint_capsule(tile, cx - 19.0f, cy, cx + 15.0f, cy, 17.2f, L->trim_r, L->trim_g, L->trim_b, 0.35f, 1.6f);
    paint_capsule(tile, cx - 17.0f, cy, cx + 13.0f, cy, 14.8f, L->pri_r, L->pri_g, L->pri_b, 0.20f, 0.0f);

    /* Long couched heavy lance on right flank (+Y) with faction pennon */
    float ly = cy + 16.5f;
    paint_capsule(tile, cx - 18.0f, ly, cx + 44.0f, ly, 2.7f, 152, 118, 74, 0.15f, 1.3f);
    paint_capsule(tile, cx + 40.0f, ly, cx + 60.0f, ly, 3.4f, 246, 250, 255, 0.85f, 1.3f);
    paint_capsule(tile, cx + 28.0f, ly + 4.8f, cx + 42.0f, ly + 1.5f, 4.0f, L->pri_r, L->pri_g, L->pri_b, 0.25f, 1.0f);

    /* Armored cavalry rider seated in saddle */
    float rx = cx - 4.0f;
    paint_capsule(tile, rx - 3.0f, cy - 11.5f, rx - 3.0f, cy + 11.5f, 9.8f, L->arm_r, L->arm_g, L->arm_b, 0.45f, 2.0f);
    paint_dome(tile, rx - 2.0f, cy - 12.0f, 8.2f, L->arm_r, L->arm_g, L->arm_b, 0.50f, 1.6f);
    paint_dome(tile, rx - 2.0f, cy + 12.0f, 8.2f, L->arm_r, L->arm_g, L->arm_b, 0.50f, 1.6f);
    paint_dome(tile, rx + 2.0f, cy, 10.8f, L->helm_r, L->helm_g, L->helm_b, 0.65f, 2.0f);
    paint_capsule(tile, rx - 10.0f, cy, rx + 6.0f, cy, 3.4f, L->trim_r, L->trim_g, L->trim_b, 0.55f, 1.0f);
}

static void paint_archer_tile(uint8_t *tile, const FactionLook *L) {
    float cx = 64.0f, cy = 64.0f;
    paint_contact_ao(tile, cx + 1.0f, cy + 2.0f, 34.0f, 34.0f, 0.58f);

    /* Leather quiver with bright arrow fletchings on back-right */
    paint_capsule(tile, cx - 22.0f, cy + 10.0f, cx - 8.0f, cy + 15.0f, 5.6f, 114, 76, 46, 0.14f, 1.6f);
    paint_dome(tile, cx - 21.0f, cy + 9.0f, 3.8f, 242, 236, 218, 0.15f, 0.8f);

    /* Curved composite recurve bow held forward */
    float br = 29.0f;
    int segs = 12;
    for (int i = 0; i < segs; ++i) {
        float t0 = -1.04f + 2.08f * (float)i / (float)segs;
        float t1 = -1.04f + 2.08f * (float)(i + 1) / (float)segs;
        paint_capsule(tile, cx + cosf(t0) * br, cy + sinf(t0) * br,
                      cx + cosf(t1) * br, cy + sinf(t1) * br,
                      3.6f, 198, 146, 82, 0.28f, 1.6f);
    }
    float bx0 = cx + cosf(-1.04f) * br, by0 = cy + sinf(-1.04f) * br;
    float bx1 = cx + cosf( 1.04f) * br, by1 = cy + sinf( 1.04f) * br;
    paint_capsule(tile, bx0, by0, cx + 6.0f, cy, 1.3f, 236, 228, 206, 0.1f, 0.5f);
    paint_capsule(tile, cx + 6.0f, cy, bx1, by1, 1.3f, 236, 228, 206, 0.1f, 0.5f);
    paint_capsule(tile, cx + 6.0f, cy, cx + 38.0f, cy, 2.0f, 242, 232, 204, 0.40f, 1.0f);

    /* Vibrant faction hooded cloak & shoulders */
    paint_capsule(tile, cx - 3.0f, cy - 15.5f, cx - 3.0f, cy + 15.5f, 11.8f, L->pri_r, L->pri_g, L->pri_b, 0.18f, 2.2f);
    paint_dome(tile, cx - 3.0f, cy - 15.5f, 10.2f, L->pri_r, L->pri_g, L->pri_b, 0.22f, 1.8f);
    paint_dome(tile, cx - 3.0f, cy + 15.5f, 10.2f, L->pri_r, L->pri_g, L->pri_b, 0.22f, 1.8f);
    paint_dome(tile, cx + 1.0f, cy, 12.6f, L->cloak_r * 1.15f, L->cloak_g * 1.15f, L->cloak_b * 1.15f, 0.24f, 1.9f);
    paint_dome(tile, cx + 2.5f, cy, 7.6f, L->trim_r, L->trim_g, L->trim_b, 0.52f, 1.0f);
}

static void paint_fallen_tile(uint8_t *tile, const FactionLook *L) {
    float cx = 64.0f, cy = 64.0f;
    float mr = L->pri_r * 0.48f + 52.0f;
    float mg = L->pri_g * 0.48f + 50.0f;
    float mb = L->pri_b * 0.48f + 46.0f;
    paint_capsule(tile, cx - 22.0f, cy - 4.0f, cx + 18.0f, cy + 4.0f, 11.5f, mr, mg, mb, 0.06f, 2.0f);
    paint_dome(tile, cx + 19.0f, cy + 4.0f, 9.5f, L->helm_r * 0.62f, L->helm_g * 0.62f, L->helm_b * 0.62f, 0.22f, 1.8f);
    paint_capsule(tile, cx - 4.0f, cy - 22.0f, cx + 12.0f, cy - 18.0f, 6.5f,
                  L->sh_r * 0.55f + 42.0f, L->sh_g * 0.55f + 40.0f, L->sh_b * 0.55f + 38.0f, 0.12f, 1.6f);
}

static void paint_vfx_and_icons(uint8_t *atlas_rgba) {
    uint8_t *tile = calloc(TILE_SZ * TILE_SZ * 4u, 1);
    if (!tile) return;

    #define COMMIT_TILE(col, row) do { \
        for (int _y = 0; _y < TILE_SZ; ++_y) { \
            memcpy(atlas_rgba + (((size_t)(row) * TILE_SZ + (size_t)_y) * ATLAS_W + (size_t)(col) * TILE_SZ) * 4u, \
                   tile + (size_t)_y * TILE_SZ * 4u, TILE_SZ * 4u); \
        } \
        memset(tile, 0, TILE_SZ * TILE_SZ * 4u); \
    } while (0)

    /* Row 0: Blue Imperial */
    paint_infantry_tile(tile, &LOOK_BLUE, 0, 0, 0, 0); COMMIT_TILE(0, 0);
    paint_infantry_tile(tile, &LOOK_BLUE, 1, 0, 0, 0); COMMIT_TILE(1, 0);
    paint_cavalry_tile(tile,  &LOOK_BLUE);             COMMIT_TILE(2, 0);
    paint_archer_tile(tile,   &LOOK_BLUE);             COMMIT_TILE(3, 0);
    paint_infantry_tile(tile, &LOOK_BLUE, 0, 1, 0, 0); COMMIT_TILE(4, 0);
    paint_infantry_tile(tile, &LOOK_BLUE, 0, 0, 1, 0); COMMIT_TILE(5, 0);
    paint_fallen_tile(tile,   &LOOK_BLUE);             COMMIT_TILE(6, 0);
    paint_infantry_tile(tile, &LOOK_BLUE, 0, 0, 0, 1); COMMIT_TILE(7, 0);

    /* Row 1: Red Crimson */
    paint_infantry_tile(tile, &LOOK_RED, 0, 0, 0, 0);  COMMIT_TILE(0, 1);
    paint_infantry_tile(tile, &LOOK_RED, 1, 0, 0, 0);  COMMIT_TILE(1, 1);
    paint_cavalry_tile(tile,  &LOOK_RED);              COMMIT_TILE(2, 1);
    paint_archer_tile(tile,   &LOOK_RED);              COMMIT_TILE(3, 1);
    paint_infantry_tile(tile, &LOOK_RED, 0, 1, 0, 0);  COMMIT_TILE(4, 1);
    paint_infantry_tile(tile, &LOOK_RED, 0, 0, 1, 0);  COMMIT_TILE(5, 1);
    paint_fallen_tile(tile,   &LOOK_RED);              COMMIT_TILE(6, 1);
    paint_infantry_tile(tile, &LOOK_RED, 0, 0, 0, 1);  COMMIT_TILE(7, 1);

    /* (0,2): Soft Contact Shadow */
    for (int y = 0; y < TILE_SZ; ++y) {
        for (int x = 0; x < TILE_SZ; ++x) {
            float dx = ((float)x + 0.5f - 64.0f) / 52.0f;
            float dy = ((float)y + 0.5f - 64.0f) / 48.0f;
            float r2 = dx * dx + dy * dy;
            float a = expf(-r2 * 2.8f) * clampf01(1.0f - r2 * 0.95f);
            tile_blend(tile, x, y, 18.0f, 22.0f, 16.0f, a * 0.85f);
        }
    }
    COMMIT_TILE(0, 2);

    /* (1,2): Billowing Soft Dust Plume */
    {
        const float lobes[5][3] = {
            {64, 64, 34}, {48, 56, 26}, {80, 58, 24}, {56, 78, 25}, {76, 74, 22}
        };
        for (int y = 0; y < TILE_SZ; ++y) {
            for (int x = 0; x < TILE_SZ; ++x) {
                float acc = 0.0f;
                for (int l = 0; l < 5; ++l) {
                    float dx = ((float)x + 0.5f - lobes[l][0]) / lobes[l][2];
                    float dy = ((float)y + 0.5f - lobes[l][1]) / lobes[l][2];
                    float d2 = dx * dx + dy * dy;
                    if (d2 < 1.0f) {
                        float k = (1.0f - d2);
                        acc += k * k * 0.42f;
                    }
                }
                if (acc > 0.005f) {
                    tile_blend(tile, x, y, 255.0f, 250.0f, 240.0f, clampf01(acc));
                }
            }
        }
    }
    COMMIT_TILE(1, 2);

    /* (2,2): Sharp Steel Clash Spark (4-point flare + hot core) */
    for (int y = 0; y < TILE_SZ; ++y) {
        for (int x = 0; x < TILE_SZ; ++x) {
            float dx = fabsf((float)x + 0.5f - 64.0f) / 56.0f;
            float dy = fabsf((float)y + 0.5f - 64.0f) / 56.0f;
            float d = sqrtf(dx * dx + dy * dy);
            float core = expf(-d * d * 18.0f);
            float ray_x = expf(-dy * 14.0f) * clampf01(1.0f - dx);
            float ray_y = expf(-dx * 14.0f) * clampf01(1.0f - dy);
            float a = clampf01(core + (ray_x + ray_y) * 0.72f);
            if (a > 0.005f) tile_blend(tile, x, y, 255.0f, 252.0f, 236.0f, a);
        }
    }
    COMMIT_TILE(2, 2);

    /* (3,2): Shield Block Golden Arc Flare */
    for (int y = 0; y < TILE_SZ; ++y) {
        for (int x = 0; x < TILE_SZ; ++x) {
            float dx = (float)x + 0.5f - 48.0f;
            float dy = (float)y + 0.5f - 64.0f;
            float d = sqrtf(dx * dx + dy * dy);
            float ang = atan2f(dy, dx);
            float ring = expf(-powf((d - 36.0f) / 7.5f, 2.0f));
            float ang_m = clampf01(1.0f - fabsf(ang) / 1.15f);
            float a = ring * ang_m * ang_m;
            if (a > 0.005f) tile_blend(tile, x, y, 255.0f, 240.0f, 195.0f, clampf01(a * 1.15f));
        }
    }
    COMMIT_TILE(3, 2);

    /* (4,2): Sweeping Sword / Lance Slash Crescent */
    for (int y = 0; y < TILE_SZ; ++y) {
        for (int x = 0; x < TILE_SZ; ++x) {
            float dx = (float)x + 0.5f - 38.0f;
            float dy = (float)y + 0.5f - 64.0f;
            float d = sqrtf(dx * dx + dy * dy);
            float ang = atan2f(dy, dx);
            float ring = expf(-powf((d - 44.0f) / 9.5f, 2.0f));
            float ang_m = clampf01(1.0f - fabsf(ang) / 1.05f);
            float a = ring * ang_m * 0.92f;
            if (a > 0.005f) tile_blend(tile, x, y, 255.0f, 250.0f, 230.0f, a);
        }
    }
    COMMIT_TILE(4, 2);

    /* (5,2): Painterly Blood / Earth Battle Scar Decal */
    {
        const float blobs[6][3] = {
            {64, 64, 22}, {48, 54, 15}, {82, 68, 16}, {58, 82, 13}, {74, 48, 11}, {44, 74, 9}
        };
        for (int y = 0; y < TILE_SZ; ++y) {
            for (int x = 0; x < TILE_SZ; ++x) {
                float acc = 0.0f;
                for (int b = 0; b < 6; ++b) {
                    float dx = ((float)x + 0.5f - blobs[b][0]) / blobs[b][2];
                    float dy = ((float)y + 0.5f - blobs[b][1]) / blobs[b][2];
                    float d2 = dx * dx + dy * dy;
                    if (d2 < 1.0f) acc += (1.0f - d2) * 0.65f;
                }
                if (acc > 0.02f) {
                    float c = clampf01(acc);
                    tile_blend(tile, x, y, 92.0f, 24.0f, 20.0f, c * 0.85f);
                }
            }
        }
    }
    COMMIT_TILE(5, 2);

    /* (6,2): Sleek Ballistic Arrow Sprite (facing +X) */
    paint_capsule(tile, 12.0f, 64.0f, 102.0f, 64.0f, 3.4f, 226, 208, 174, 0.25f, 1.4f);
    paint_capsule(tile, 98.0f, 64.0f, 118.0f, 64.0f, 4.6f, 255, 252, 242, 0.85f, 1.4f);
    paint_capsule(tile, 10.0f, 55.0f, 34.0f, 63.0f, 3.2f, 250, 250, 250, 0.1f, 0.8f);
    paint_capsule(tile, 10.0f, 73.0f, 34.0f, 65.0f, 3.2f, 250, 250, 250, 0.1f, 0.8f);
    COMMIT_TILE(6, 2);

    /* (7,2): Soft Radial Light Bloom / Sun Mote */
    for (int y = 0; y < TILE_SZ; ++y) {
        for (int x = 0; x < TILE_SZ; ++x) {
            float dx = ((float)x + 0.5f - 64.0f) / 58.0f;
            float dy = ((float)y + 0.5f - 64.0f) / 58.0f;
            float r2 = dx * dx + dy * dy;
            if (r2 < 1.0f) {
                float a = expf(-r2 * 4.2f) * (1.0f - r2);
                tile_blend(tile, x, y, 255.0f, 248.0f, 224.0f, a);
            }
        }
    }
    COMMIT_TILE(7, 2);

    /* (0,3): Ornate Engraved King Brass Medallion Ring */
    for (int y = 0; y < TILE_SZ; ++y) {
        for (int x = 0; x < TILE_SZ; ++x) {
            float dx = (float)x + 0.5f - 64.0f;
            float dy = (float)y + 0.5f - 64.0f;
            float d = sqrtf(dx * dx + dy * dy);
            float ang = atan2f(dy, dx);
            float r_outer = smoothstepf(54.0f, 51.0f, d) * smoothstepf(44.5f, 47.5f, d);
            float r_inner = smoothstepf(38.0f, 36.2f, d) * smoothstepf(33.2f, 35.0f, d);
            float tick = (fabsf(sinf(ang * 4.0f)) < 0.14f && d >= 44.0f && d <= 58.0f) ? 0.9f : 0.0f;
            float glow = expf(-powf((d - 48.0f) / 9.0f, 2.0f)) * 0.28f;
            float a = clampf01(fmaxf(fmaxf(r_outer, r_inner * 0.72f), fmaxf(tick, glow)));
            if (a > 0.01f) tile_blend(tile, x, y, 246.0f, 208.0f, 108.0f, a);
        }
    }
    COMMIT_TILE(0, 3);

    /* (1,3): Clean Anti-Aliased Tactical Selection Ring */
    for (int y = 0; y < TILE_SZ; ++y) {
        for (int x = 0; x < TILE_SZ; ++x) {
            float dx = (float)x + 0.5f - 64.0f;
            float dy = (float)y + 0.5f - 64.0f;
            float d = sqrtf(dx * dx + dy * dy);
            float ang = atan2f(dy, dx);
            float dash = sinf(ang * 12.0f) > -0.25f ? 1.0f : 0.18f;
            float ring = smoothstepf(56.0f, 53.0f, d) * smoothstepf(47.0f, 50.0f, d);
            float halo = expf(-powf((d - 51.5f) / 7.0f, 2.0f)) * 0.24f;
            float a = clampf01(ring * dash + halo);
            if (a > 0.01f) tile_blend(tile, x, y, 255.0f, 255.0f, 255.0f, a);
        }
    }
    COMMIT_TILE(1, 3);

    /* (2,3): Heraldic Shield Banner Plate (obsidian glass + antique gold frame) */
    for (int y = 0; y < TILE_SZ; ++y) {
        for (int x = 0; x < TILE_SZ; ++x) {
            float nx = ((float)x + 0.5f - 64.0f) / 54.0f;
            float ny = ((float)y + 0.5f - 62.0f) / 48.0f;
            float width_at_y = (ny > 0.25f) ? fmaxf(0.0f, 1.0f - (ny - 0.25f) * 1.15f) : 1.0f;
            float adx = fabsf(nx) - width_at_y;
            float ady = fabsf(ny) - 0.96f;
            float sd = fmaxf(adx, ady);
            if (sd < 0.08f) {
                float fill_a = smoothstepf(0.03f, -0.02f, sd);
                float edge_b = smoothstepf(0.05f, -0.01f, sd) * smoothstepf(-0.14f, -0.06f, sd);
                float g = 1.0f - clampf01((ny + 1.0f) * 0.5f);
                float r = 20.0f + g * 18.0f;
                float gr = 24.0f + g * 20.0f;
                float b = 34.0f + g * 26.0f;
                tile_blend(tile, x, y, r, gr, b, fill_a * 0.92f);
                if (edge_b > 0.01f) {
                    tile_blend(tile, x, y, 224.0f, 192.0f, 120.0f, edge_b * 0.95f);
                }
            }
        }
    }
    COMMIT_TILE(2, 3);

    /* (3,3): Infantry Emblem (Crisp Crossed Gladius Swords) */
    paint_capsule(tile, 30.0f, 98.0f, 98.0f, 30.0f, 6.2f, 246, 248, 252, 0.5f, 2.0f);
    paint_capsule(tile, 98.0f, 98.0f, 30.0f, 30.0f, 6.2f, 246, 248, 252, 0.5f, 2.0f);
    paint_capsule(tile, 26.0f, 76.0f, 52.0f, 102.0f, 5.0f, 240, 204, 118, 0.45f, 1.5f);
    paint_capsule(tile, 102.0f, 76.0f, 76.0f, 102.0f, 5.0f, 240, 204, 118, 0.45f, 1.5f);
    COMMIT_TILE(3, 3);

    /* (4,3): Cavalry Emblem (Diagonal War Lance + Fluttering Triangular Pennon) */
    paint_capsule(tile, 24.0f, 104.0f, 104.0f, 24.0f, 6.2f, 248, 246, 236, 0.55f, 2.0f);
    /* Spearhead */
    paint_capsule(tile, 82.0f, 24.0f, 104.0f, 24.0f, 5.2f, 252, 224, 134, 0.6f, 1.5f);
    paint_capsule(tile, 104.0f, 24.0f, 104.0f, 46.0f, 5.2f, 252, 224, 134, 0.6f, 1.5f);
    /* Triangular swallowtail cavalry pennon under tip */
    paint_capsule(tile, 78.0f, 50.0f, 102.0f, 62.0f, 5.8f, 246, 212, 118, 0.45f, 1.5f);
    paint_capsule(tile, 60.0f, 68.0f, 102.0f, 62.0f, 5.4f, 246, 212, 118, 0.45f, 1.5f);
    COMMIT_TILE(4, 3);

    /* (5,3): Archer Emblem (Bold Curved Recurve D-Bow + Taut String + Diagonal Arrow) */
    for (int i = 0; i < 12; ++i) {
        float t0 = -1.25f + 2.50f * (float)i / 12.0f;
        float t1 = -1.25f + 2.50f * (float)(i + 1) / 12.0f;
        paint_capsule(tile, 36.0f + cosf(t0) * 44.0f, 64.0f + sinf(t0) * 48.0f,
                      36.0f + cosf(t1) * 44.0f, 64.0f + sinf(t1) * 48.0f,
                      6.8f, 248, 224, 148, 0.45f, 2.0f);
    }
    /* Taut vertical bowstring */
    paint_capsule(tile, 49.0f, 19.0f, 49.0f, 109.0f, 3.2f, 220, 228, 238, 0.2f, 1.0f);
    /* Drawn arrow bisecting bow */
    paint_capsule(tile, 22.0f, 64.0f, 106.0f, 64.0f, 5.2f, 248, 250, 255, 0.55f, 1.8f);
    paint_capsule(tile, 88.0f, 48.0f, 108.0f, 64.0f, 5.2f, 248, 250, 255, 0.55f, 1.5f);
    paint_capsule(tile, 88.0f, 80.0f, 108.0f, 64.0f, 5.2f, 248, 250, 255, 0.55f, 1.5f);
    COMMIT_TILE(5, 3);

    /* (6,3): Royal King Crown Emblem */
    paint_capsule(tile, 26.0f, 88.0f, 102.0f, 88.0f, 8.5f, 250, 212, 92, 0.65f, 2.0f);
    paint_capsule(tile, 26.0f, 84.0f, 34.0f, 42.0f, 6.5f, 250, 212, 92, 0.65f, 2.0f);
    paint_capsule(tile, 102.0f, 84.0f, 94.0f, 42.0f, 6.5f, 250, 212, 92, 0.65f, 2.0f);
    paint_capsule(tile, 34.0f, 44.0f, 50.0f, 68.0f, 6.0f, 250, 212, 92, 0.65f, 1.8f);
    paint_capsule(tile, 94.0f, 44.0f, 78.0f, 68.0f, 6.0f, 250, 212, 92, 0.65f, 1.8f);
    paint_capsule(tile, 50.0f, 68.0f, 64.0f, 34.0f, 6.5f, 255, 226, 120, 0.75f, 2.0f);
    paint_capsule(tile, 78.0f, 68.0f, 64.0f, 34.0f, 6.5f, 255, 226, 120, 0.75f, 2.0f);
    paint_dome(tile, 64.0f, 32.0f, 6.0f, 255, 248, 200, 0.9f, 1.2f);
    COMMIT_TILE(6, 3);

    /* (7,3): Solid Pure White Tile */
    for (int i = 0; i < TILE_SZ * TILE_SZ * 4; ++i) tile[i] = 255;
    COMMIT_TILE(7, 3);

    /* ---- Row 4: Grand Landscape 2.5D Tree Crowns & Medieval Castle Towers ---- */

    /* (0,4): Lush Sunlit Oak Canopy Crown */
    {
        for (int y = 0; y < TILE_SZ; ++y) {
            for (int x = 0; x < TILE_SZ; ++x) {
                float dx = ((float)x + 0.5f - 64.0f) / 54.0f;
                float dy = ((float)y + 0.5f - 64.0f) / 54.0f;
                float ang = atan2f(dy, dx);
                float lobe = 0.84f + 0.14f * sinf(ang * 5.0f + 0.8f) + 0.06f * cosf(ang * 9.0f - 0.5f);
                float d = sqrtf(dx * dx + dy * dy) / lobe;
                if (d > 1.02f) continue;
                float cov = smoothstepf(1.02f, 0.84f, d);
                float clump = 0.5f + 0.5f * sinf(dx * 9.0f + sinf(dy * 7.0f) * 1.4f) * cosf(dy * 9.0f);
                float lit = clampf01(0.56f - dx * 0.44f - dy * 0.42f + (1.0f - d) * 0.25f + clump * 0.22f);
                float rr = 34.0f + lit * 82.0f;
                float rg = 64.0f + lit * 98.0f;
                float rb = 28.0f + lit * 44.0f;
                if (d > 0.88f) { rr *= 0.62f; rg *= 0.66f; rb *= 0.62f; }
                tile_blend(tile, x, y, rr, rg, rb, cov * 0.94f);
            }
        }
    }
    COMMIT_TILE(0, 4);

    /* (1,4): Star-Tiered Alpine Pine / Cypress Crown */
    {
        for (int y = 0; y < TILE_SZ; ++y) {
            for (int x = 0; x < TILE_SZ; ++x) {
                float dx = ((float)x + 0.5f - 64.0f) / 54.0f;
                float dy = ((float)y + 0.5f - 64.0f) / 54.0f;
                float ang = atan2f(dy, dx);
                float star = 0.78f + 0.22f * fabsf(cosf(ang * 3.5f + 0.4f));
                float d = sqrtf(dx * dx + dy * dy) / star;
                if (d > 1.0f) continue;
                float cov = smoothstepf(1.0f, 0.82f, d);
                float tier = 0.5f + 0.5f * sinf(d * 18.0f);
                float lit = clampf01(0.46f - dx * 0.42f - dy * 0.40f + (1.0f - d) * 0.34f + tier * 0.14f);
                float rr = 22.0f + lit * 56.0f;
                float rg = 50.0f + lit * 78.0f;
                float rb = 30.0f + lit * 42.0f;
                tile_blend(tile, x, y, rr, rg, rb, cov * 0.95f);
            }
        }
    }
    COMMIT_TILE(1, 4);

    /* (2,4): Warm Russet-Amber Autumn Beech Crown */
    {
        for (int y = 0; y < TILE_SZ; ++y) {
            for (int x = 0; x < TILE_SZ; ++x) {
                float dx = ((float)x + 0.5f - 64.0f) / 54.0f;
                float dy = ((float)y + 0.5f - 64.0f) / 54.0f;
                float ang = atan2f(dy, dx);
                float lobe = 0.84f + 0.14f * cosf(ang * 6.0f + 1.1f) + 0.06f * sinf(ang * 11.0f);
                float d = sqrtf(dx * dx + dy * dy) / lobe;
                if (d > 1.02f) continue;
                float cov = smoothstepf(1.02f, 0.84f, d);
                float clump = 0.5f + 0.5f * sinf(dx * 8.5f + dy * 6.5f);
                float lit = clampf01(0.54f - dx * 0.44f - dy * 0.42f + (1.0f - d) * 0.28f + clump * 0.20f);
                float rr = 96.0f + lit * 124.0f;
                float rg = 52.0f + lit * 102.0f;
                float rb = 22.0f + lit * 42.0f;
                if (d > 0.88f) { rr *= 0.65f; rg *= 0.62f; rb *= 0.60f; }
                tile_blend(tile, x, y, rr, rg, rb, cov * 0.94f);
            }
        }
    }
    COMMIT_TILE(2, 4);

    /* (3,4): 3D Top-Down Round Medieval Stone Castle Tower (Machicolations + Conical Roof) */
    {
        /* Outer dark outline & stone machicolated drum */
        paint_dome(tile, 64.0f, 64.0f, 56.0f, 152.0f, 146.0f, 136.0f, 0.08f, 3.0f);
        /* 10 crenellated stone merlons around rim */
        for (int m = 0; m < 10; ++m) {
            float ang = (float)m * (6.2831853f / 10.0f);
            float mx = 64.0f + cosf(ang) * 47.0f;
            float my = 64.0f + sinf(ang) * 47.0f;
            paint_dome(tile, mx, my, 7.2f, 178.0f, 172.0f, 160.0f, 0.12f, 1.4f);
        }
        /* Recessed stone parapet shadow ring */
        paint_dome(tile, 64.0f, 64.0f, 39.0f, 92.0f, 88.0f, 82.0f, 0.04f, 1.5f);
        /* Conical slate roof (tinted by faction color mod at draw time) */
        paint_dome(tile, 64.0f, 64.0f, 35.0f, 198.0f, 196.0f, 194.0f, 0.24f, 1.8f);
        /* Gilded bronze spire finial */
        paint_dome(tile, 64.0f, 64.0f, 7.5f, 246.0f, 214.0f, 112.0f, 0.72f, 1.4f);
    }
    COMMIT_TILE(3, 4);

    /* (4,4): 3D Top-Down Square Fortified Keep Tower (Battlements + Hipped Roof) */
    {
        for (int y = 8; y < 120; ++y) {
            for (int x = 8; x < 120; ++x) {
                float dx = (float)x - 64.0f;
                float dy = (float)y - 64.0f;
                float adx = fabsf(dx), ady = fabsf(dy);
                float mx = fmaxf(adx, ady);
                if (mx > 55.0f) continue;
                if (mx > 52.0f) {
                    tile_blend(tile, x, y, 24.0f, 24.0f, 28.0f, 0.94f);
                } else if (mx > 37.0f) {
                    /* Ashlar stone battlement rim with merlons */
                    float edge_lit = (dx + dy < 0.0f) ? 1.15f : 0.76f;
                    int merlon = (((int)adx / 14) + ((int)ady / 14)) & 1;
                    float m_k = merlon ? 1.12f : 0.74f;
                    tile_blend(tile, x, y, 148.0f * edge_lit * m_k, 142.0f * edge_lit * m_k,
                               132.0f * edge_lit * m_k, 1.0f);
                } else {
                    /* Hipped pyramid keep roof (4 directional facets) */
                    float f_lit = (adx > ady) ? (dx < 0.0f ? 1.14f : 0.72f)
                                              : (dy < 0.0f ? 1.24f : 0.66f);
                    tile_blend(tile, x, y, 186.0f * f_lit, 184.0f * f_lit, 182.0f * f_lit, 1.0f);
                }
            }
        }
        /* Corner turret merlons + gold keep crown finial */
        paint_dome(tile, 19.0f, 19.0f, 8.0f, 186.0f, 180.0f, 168.0f, 0.14f, 1.5f);
        paint_dome(tile, 109.0f, 19.0f, 8.0f, 168.0f, 162.0f, 152.0f, 0.14f, 1.5f);
        paint_dome(tile, 19.0f, 109.0f, 8.0f, 162.0f, 156.0f, 146.0f, 0.14f, 1.5f);
        paint_dome(tile, 109.0f, 109.0f, 8.0f, 128.0f, 122.0f, 114.0f, 0.14f, 1.5f);
        paint_dome(tile, 64.0f, 64.0f, 8.5f, 248.0f, 214.0f, 112.0f, 0.76f, 1.6f);
    }
    COMMIT_TILE(4, 4);

    #undef COMMIT_TILE
    free(tile);
}

/* ==================== Growable GPU Geometry Batcher ==================== */

typedef struct {
    SDL_Vertex *verts;
    int        *idxs;
    int         v_count;
    int         v_cap;
    int         i_count;
    int         i_cap;
} GeomBatch;

static void batch_clear(GeomBatch *b) {
    b->v_count = 0;
    b->i_count = 0;
}

static void batch_destroy(GeomBatch *b) {
    free(b->verts);
    free(b->idxs);
    memset(b, 0, sizeof(*b));
}

static int batch_reserve(GeomBatch *b, int add_v, int add_i) {
    if (b->v_count + add_v > b->v_cap) {
        int nc = b->v_cap ? b->v_cap * 2 : 16384;
        while (nc < b->v_count + add_v) nc *= 2;
        SDL_Vertex *nv = realloc(b->verts, (size_t)nc * sizeof(*nv));
        if (!nv) return 0;
        b->verts = nv;
        b->v_cap = nc;
    }
    if (b->i_count + add_i > b->i_cap) {
        int nc = b->i_cap ? b->i_cap * 2 : 24576;
        while (nc < b->i_count + add_i) nc *= 2;
        int *ni = realloc(b->idxs, (size_t)nc * sizeof(*ni));
        if (!ni) return 0;
        b->idxs = ni;
        b->i_cap = nc;
    }
    return 1;
}

static inline void tile_uv(int tile_id, float *u0, float *v0, float *u1, float *v1) {
    int col = tile_id % ATLAS_COLS;
    int row = tile_id / ATLAS_COLS;
    const float eps_u = 0.75f / (float)ATLAS_W;
    const float eps_v = 0.75f / (float)ATLAS_H;
    *u0 = (float)(col * TILE_SZ) / (float)ATLAS_W + eps_u;
    *v0 = (float)(row * TILE_SZ) / (float)ATLAS_H + eps_v;
    *u1 = (float)((col + 1) * TILE_SZ) / (float)ATLAS_W - eps_u;
    *v1 = (float)((row + 1) * TILE_SZ) / (float)ATLAS_H - eps_v;
}

/* White solid pixel UV center inside tile (7,3) */
static const float WHITE_U = ((7.0f + 0.5f) * TILE_SZ) / (float)ATLAS_W;
static const float WHITE_V = ((3.0f + 0.5f) * TILE_SZ) / (float)ATLAS_H;

/* Push a rotated & scaled textured sprite quad in screen space */
static inline void batch_sprite(GeomBatch *b, int tile_id,
                                float sx, float sy, float hw, float hh,
                                float ca, float sa,
                                uint8_t R, uint8_t G, uint8_t B, uint8_t A,
                                int view_w, int view_h) {
    if (A == 0) return;
    float bound = hw > hh ? hw : hh;
    bound *= 1.45f;
    if (sx + bound < 0.0f || sx - bound > (float)view_w ||
        sy + bound < 0.0f || sy - bound > (float)view_h) return;
    if (!batch_reserve(b, 4, 6)) return;

    float u0, v0, u1, v1;
    tile_uv(tile_id, &u0, &v0, &u1, &v1);

    float fx = ca * hw, fy = sa * hw;
    float rx = -sa * hh, ry = ca * hh;
    SDL_Color col = {R, G, B, A};
    int base = b->v_count;
    SDL_Vertex *v = &b->verts[base];
    v[0] = (SDL_Vertex){ {sx - fx - rx, sy - fy - ry}, col, {u0, v0} };
    v[1] = (SDL_Vertex){ {sx + fx - rx, sy + fy - ry}, col, {u1, v0} };
    v[2] = (SDL_Vertex){ {sx + fx + rx, sy + fy + ry}, col, {u1, v1} };
    v[3] = (SDL_Vertex){ {sx - fx + rx, sy - fy + ry}, col, {u0, v1} };
    b->v_count += 4;

    int *id = &b->idxs[b->i_count];
    id[0] = base; id[1] = base + 1; id[2] = base + 2;
    id[3] = base; id[4] = base + 2; id[5] = base + 3;
    b->i_count += 6;
}

/* Push a solid colored screen-space line quad using the white atlas pixel */
static inline void batch_line(GeomBatch *b, float sx0, float sy0, float sx1, float sy1,
                              float thick, uint8_t R, uint8_t G, uint8_t B, uint8_t A) {
    if (A == 0) return;
    float dx = sx1 - sx0, dy = sy1 - sy0;
    float len = sqrtf(dx * dx + dy * dy);
    if (len < 0.25f) return;
    if (!batch_reserve(b, 4, 6)) return;
    float half = fmaxf(0.5f, 0.5f * thick);
    float px = -dy / len * half;
    float py =  dx / len * half;
    SDL_Color col = {R, G, B, A};
    int base = b->v_count;
    SDL_Vertex *v = &b->verts[base];
    v[0] = (SDL_Vertex){ {sx0 - px, sy0 - py}, col, {WHITE_U, WHITE_V} };
    v[1] = (SDL_Vertex){ {sx0 + px, sy0 + py}, col, {WHITE_U, WHITE_V} };
    v[2] = (SDL_Vertex){ {sx1 + px, sy1 + py}, col, {WHITE_U, WHITE_V} };
    v[3] = (SDL_Vertex){ {sx1 - px, sy1 - py}, col, {WHITE_U, WHITE_V} };
    b->v_count += 4;
    int *id = &b->idxs[b->i_count];
    id[0] = base; id[1] = base + 1; id[2] = base + 2;
    id[3] = base; id[4] = base + 2; id[5] = base + 3;
    b->i_count += 6;
}

/* Push an axis-aligned colored screen-space rect using white atlas pixel */
static inline void batch_rect(GeomBatch *b, float x, float y, float w, float h,
                              uint8_t R, uint8_t G, uint8_t B, uint8_t A) {
    if (A == 0 || w <= 0.1f || h <= 0.1f) return;
    if (!batch_reserve(b, 4, 6)) return;
    SDL_Color col = {R, G, B, A};
    int base = b->v_count;
    SDL_Vertex *v = &b->verts[base];
    v[0] = (SDL_Vertex){ {x,     y    }, col, {WHITE_U, WHITE_V} };
    v[1] = (SDL_Vertex){ {x + w, y    }, col, {WHITE_U, WHITE_V} };
    v[2] = (SDL_Vertex){ {x + w, y + h}, col, {WHITE_U, WHITE_V} };
    v[3] = (SDL_Vertex){ {x,     y + h}, col, {WHITE_U, WHITE_V} };
    b->v_count += 4;
    int *id = &b->idxs[b->i_count];
    id[0] = base; id[1] = base + 1; id[2] = base + 2;
    id[3] = base; id[4] = base + 2; id[5] = base + 3;
    b->i_count += 6;
}

static inline void batch_ring_arc(GeomBatch *b, float sx, float sy, float srad, float frac,
                                  float thick, uint8_t R, uint8_t G, uint8_t B, uint8_t A) {
    if (frac <= 0.0f || A == 0 || srad <= 0.5f) return;
    if (frac > 1.0f) frac = 1.0f;
    int segs = (int)(frac * 24.0f);
    if (segs < 4) segs = 4;
    float a0 = -1.5707963f;
    float da = (6.2831853f * frac) / (float)segs;
    float px = sx + cosf(a0) * srad;
    float py = sy + sinf(a0) * srad;
    for (int i = 1; i <= segs; ++i) {
        float ang = a0 + da * (float)i;
        float nx = sx + cosf(ang) * srad;
        float ny = sy + sinf(ang) * srad;
        batch_line(b, px, py, nx, ny, thick, R, G, B, A);
        px = nx; py = ny;
    }
}

/* ==================== StudioRenderer Lifecycle ==================== */

struct StudioRenderer {
    SDL_Texture *atlas_blend;
    SDL_Texture *atlas_add;
    SDL_Texture *terrain_tex;
    uint64_t     terrain_version;
    int          terrain_w, terrain_h;

    SDL_Texture *portrait_tex[2];
    int          portrait_arch[2];
    int          portrait_mood[2];
    int          portrait_fac[2];

    GeomBatch    alpha_batch;
    GeomBatch    add_batch;
    uint8_t      mob_braced[64];
};

StudioRenderer *studio_renderer_create(SDL_Renderer *renderer) {
    if (!renderer) return NULL;
    int sw = renderer_is_software(renderer);
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, sw ? "0" : "1");

    StudioRenderer *sr = calloc(1, sizeof(*sr));
    if (!sr) return NULL;
    sr->portrait_arch[0] = sr->portrait_arch[1] = -1;
    sr->portrait_mood[0] = sr->portrait_mood[1] = -1;
    sr->portrait_fac[0]  = sr->portrait_fac[1]  = -1;

    uint8_t *rgba = calloc((size_t)ATLAS_W * (size_t)ATLAS_H * 4u, 1);
    if (!rgba) {
        free(sr);
        return NULL;
    }
    paint_vfx_and_icons(rgba);

    SDL_Surface *surf = SDL_CreateRGBSurfaceWithFormatFrom(
        rgba, ATLAS_W, ATLAS_H, 32, ATLAS_W * 4, SDL_PIXELFORMAT_RGBA32
    );
    if (surf) {
        sr->atlas_blend = SDL_CreateTextureFromSurface(renderer, surf);
        sr->atlas_add   = SDL_CreateTextureFromSurface(renderer, surf);
        SDL_FreeSurface(surf);
    }
    free(rgba);

    if (!sr->atlas_blend || !sr->atlas_add) {
        studio_renderer_destroy(sr);
        return NULL;
    }
    SDL_SetTextureBlendMode(sr->atlas_blend, SDL_BLENDMODE_BLEND);
    SDL_SetTextureBlendMode(sr->atlas_add,   SDL_BLENDMODE_ADD);
    SDL_SetTextureScaleMode(sr->atlas_blend, sw ? SDL_ScaleModeNearest : SDL_ScaleModeLinear);
    SDL_SetTextureScaleMode(sr->atlas_add,   sw ? SDL_ScaleModeNearest : SDL_ScaleModeLinear);
    return sr;
}

void studio_renderer_destroy(StudioRenderer *sr) {
    if (!sr) return;
    if (sr->atlas_blend) SDL_DestroyTexture(sr->atlas_blend);
    if (sr->atlas_add)   SDL_DestroyTexture(sr->atlas_add);
    if (sr->terrain_tex) SDL_DestroyTexture(sr->terrain_tex);
    for (int i = 0; i < 2; ++i) {
        if (sr->portrait_tex[i]) SDL_DestroyTexture(sr->portrait_tex[i]);
    }
    batch_destroy(&sr->alpha_batch);
    batch_destroy(&sr->add_batch);
    free(sr);
}

/* ==================== Studio World Renderer (~3 GPU Draw Calls) ==================== */

static inline float w2s_x(const Camera *cam, float wx, float shake_x) {
    return (wx - (cam->x + shake_x)) * cam->scale + (float)cam->view_w * 0.5f;
}

static inline float w2s_y(const Camera *cam, float wy, float shake_y) {
    return (wy - (cam->y + shake_y)) * cam->scale + (float)cam->view_h * 0.5f;
}

void studio_render_world(StudioRenderer *sr, SDL_Renderer *renderer, const Camera *camera,
                         World *world, const Scenario *scenario, const SceneUiState *ui,
                         const VfxSystem *vfx) {
    if (!sr || !renderer || !camera || !world) return;
    UNUSED(scenario);

    float shx = vfx ? vfx->shake_x : 0.0f;
    float shy = vfx ? vfx->shake_y : 0.0f;
    float sc = camera->scale;
    int vw = camera->view_w;
    int vh = camera->view_h;
    float time_s = vfx ? vfx->time_s : 0.0f;

    /* 0. Rich dark war-table surface with subtle vertical atmosphere & architectural grid */
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer, 12, 15, 22, 255);
    SDL_RenderClear(renderer);
    /* Subtle carved slate tabletop vertical lines on side margins */
    SDL_SetRenderDrawColor(renderer, 30, 36, 48, 42);
    for (int gx = 48; gx < vw; gx += 64) {
        SDL_RenderDrawLine(renderer, gx, 0, gx, vh);
    }
    for (int gy = 64; gy < vh; gy += 64) {
        SDL_RenderDrawLine(renderer, 0, gy, vw, gy);
    }

    SDL_FRect world_rc = {
        w2s_x(camera, 0.0f, shx),
        w2s_y(camera, 0.0f, shy),
        (float)WIN_WIDTH * sc,
        (float)WIN_HEIGHT * sc
    };

    /* 3D Tabletop Diorama Plinth & Soft Cast Shadow */
    for (int s = 14; s >= 2; s -= 3) {
        SDL_FRect sh = { world_rc.x - (float)s * 0.25f + (float)s * 0.40f,
                         world_rc.y + (float)s * 0.70f,
                         world_rc.w + (float)s * 0.50f,
                         world_rc.h + (float)s * 0.45f };
        SDL_SetRenderDrawColor(renderer, 2, 4, 7, (uint8_t)(64 - s * 3));
        SDL_RenderFillRectF(renderer, &sh);
    }
    /* Dark carved mahogany/obsidian diorama bezel frame */
    SDL_FRect plinth = { world_rc.x - 5.0f, world_rc.y - 5.0f, world_rc.w + 10.0f, world_rc.h + 10.0f };
    SDL_SetRenderDrawColor(renderer, 24, 22, 20, 255);
    SDL_RenderFillRectF(renderer, &plinth);
    SDL_SetRenderDrawColor(renderer, 118, 96, 58, 210);
    SDL_RenderDrawRectF(renderer, &plinth);

    /* 1. Cached 1600x1000 painted 2.5D diorama terrain + lakes + medieval castle walls (Draw Call #1!) */
    const int bake_w = WIN_WIDTH;
    const int bake_h = WIN_HEIGHT;
    uint64_t ver = 0;
    const uint8_t *terrain_rgb = scene_get_baked_terrain(world, bake_w, bake_h, &ver);
    if (terrain_rgb) {
        if (!sr->terrain_tex || sr->terrain_w != bake_w || sr->terrain_h != bake_h) {
            if (sr->terrain_tex) SDL_DestroyTexture(sr->terrain_tex);
            sr->terrain_tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGB24,
                                                SDL_TEXTUREACCESS_STATIC, bake_w, bake_h);
            if (sr->terrain_tex) {
                SDL_SetTextureScaleMode(sr->terrain_tex,
                    renderer_is_software(renderer) ? SDL_ScaleModeNearest : SDL_ScaleModeLinear);
            }
            sr->terrain_w = bake_w;
            sr->terrain_h = bake_h;
            sr->terrain_version = 0;
        }
        if (sr->terrain_tex && ver != sr->terrain_version) {
            SDL_UpdateTexture(sr->terrain_tex, NULL, terrain_rgb, bake_w * 3);
            sr->terrain_version = ver;
        }
        if (sr->terrain_tex) {
            SDL_RenderCopyF(renderer, sr->terrain_tex, NULL, &world_rc);
        }
    }

    /* Antique gilded inner border around diorama map */
    SDL_SetRenderDrawColor(renderer, 186, 152, 92, 215);
    SDL_RenderDrawRectF(renderer, &world_rc);

    /* Begin single-pass batched geometry */
    batch_clear(&sr->alpha_batch);
    batch_clear(&sr->add_batch);
    GeomBatch *ab = &sr->alpha_batch;
    GeomBatch *ad = &sr->add_batch;

    /* 2. WEGO Deployment Zone translucent overlays (zero CPU texture upload!) */
    int wego_ph = world_wego_phase(world);
    if (wego_ph == WEGO_DEPLOY) {
        for (uint8_t fac = 1; fac <= 2; ++fac) {
            Region z;
            world_deploy_zone(world, fac, &z);
            float sx0 = w2s_x(camera, z.x, shx);
            float sy0 = w2s_y(camera, z.y, shy);
            float sw_z = z.w * sc;
            float sh_z = z.h * sc;
            uint8_t zr = (fac == 1) ? 62  : 214;
            uint8_t zg = (fac == 1) ? 142 : 70;
            uint8_t zb = (fac == 1) ? 240 : 66;
            batch_rect(ab, sx0, sy0, sw_z, sh_z, zr, zg, zb, fac == 1 ? 30 : 18);
            float front_wx = (fac == 1) ? (z.x + z.w) : z.x;
            float fx = w2s_x(camera, front_wx, shx);
            for (float y = z.y; y < z.y + z.h; y += 16.0f) {
                float y2 = fminf(z.y + z.h, y + 9.0f);
                batch_line(ab, fx, w2s_y(camera, y, shy), fx, w2s_y(camera, y2, shy),
                           fmaxf(1.5f, 2.2f * sc), zr, zg, zb, 215);
            }
            float lw = fmaxf(1.0f, 1.4f * sc);
            batch_line(ab, sx0, sy0, sx0 + sw_z, sy0, lw, zr, zg, zb, 150);
            batch_line(ab, sx0, sy0 + sh_z, sx0 + sw_z, sy0 + sh_z, lw, zr, zg, zb, 150);
            float bx = (fac == 1) ? sx0 : (sx0 + sw_z);
            batch_line(ab, bx, sy0, bx, sy0 + sh_z, lw, zr, zg, zb, 150);
        }
    }

    /* 3. Persistent Battlefield Decals (battle scars & spent ground arrows) */
    if (vfx && vfx->decal_count > 0) {
        for (int i = 0; i < vfx->decal_count; ++i) {
            const VfxDecal *d = &vfx->decals[i];
            float sx = w2s_x(camera, d->x, shx);
            float sy = w2s_y(camera, d->y, shy);
            float ca = cosf(d->angle), sa = sinf(d->angle);
            if (d->kind == 0) {
                float hs = d->size * sc;
                batch_sprite(ab, T_SCAR, sx, sy, hs, hs, ca, sa,
                             255, 255, 255, (uint8_t)(d->alpha * 255.0f), vw, vh);
            } else {
                float hl = d->size * sc;
                batch_sprite(ab, T_ARROW, sx, sy, hl, hl * 0.24f, ca, sa,
                             190, 180, 160, (uint8_t)(d->alpha * 170.0f), vw, vh);
            }
        }
    }

    Swarm *swarm = world_swarm(world);
    int is_combat = world_combat_enabled(world);
    float S_px = world_px_per_meter(world);
    if (S_px < 0.1f) S_px = 10.0f;

    /* Precompute braced status per mob in O(64) instead of per-soldier */
    memset(sr->mob_braced, 0, sizeof(sr->mob_braced));
    for (int m = 0; m < 64; ++m) {
        if (!mob_alive(world, m)) continue;
        int doc = mob_doctrine(world, m);
        int shp = mob_formation_shape(world, m);
        if (doc == DRILL_BRACE || shp == FORM_SQUARE || shp == FORM_RING) {
            sr->mob_braced[m] = 1;
        }
    }

    /* 4. Fallen Soldiers (painted grounded silhouettes + knockback slide) */
    if (is_combat && swarm) {
        for (size_t i = 0; i < swarm->count; ++i) {
            if (swarm->state[i] != AGENT_DEAD) continue;
            float rad = swarm->r[i];
            float rem = swarm->death_anim_t[i];
            float px, py;
            uint8_t alpha = 212;
            if (rem > 0.0f) {
                float elapsed = fmaxf(0.0f, 0.35f - rem);
                float u = fminf(1.0f, elapsed / 0.35f);
                float ease = 1.0f - (1.0f - u) * (1.0f - u);
                px = swarm->x[i] + swarm->death_dx[i] * ease;
                py = swarm->y[i] + swarm->death_dy[i] * ease;
                alpha = 245;
                if (rem > 0.25f) {
                    float fl = (rem - 0.25f) / 0.10f;
                    float sx = w2s_x(camera, px, shx);
                    float sy = w2s_y(camera, py, shy);
                    float gr = rad * (2.6f + 1.2f * (1.0f - fl)) * sc;
                    batch_sprite(ad, T_GLOW, sx, sy, gr, gr, 1.0f, 0.0f,
                                 255, 224, 150, (uint8_t)(210.0f * fl), vw, vh);
                }
            } else {
                px = swarm->x[i] + swarm->death_dx[i];
                py = swarm->y[i] + swarm->death_dy[i];
            }
            float sx = w2s_x(camera, px, shx);
            float sy = w2s_y(camera, py, shy);
            float th = swarm->render_facing[i];
            float ca = cosf(th), sa = sinf(th);
            float hs = rad * 2.05f * sc;
            int tile_id = (swarm->faction[i] == 2) ? T_RED_DEAD : T_BLUE_DEAD;
            batch_sprite(ab, tile_id, sx, sy, hs, hs, ca, sa, 255, 255, 255, alpha, vw, vh);
        }
    }

    /* 5. Ground-level Dust Plumes & Blood Impact Flecks */
    if (vfx && vfx->particle_count > 0) {
        for (int i = 0; i < vfx->particle_count; ++i) {
            const VfxParticle *p = &vfx->particles[i];
            if (p->kind != VFX_DUST && p->kind != VFX_BLOOD) continue;
            float u = p->age / fmaxf(0.01f, p->life);
            float fade = (1.0f - u);
            fade = (p->kind == VFX_DUST) ? (sinf(fminf(1.0f, u * 4.0f) * 1.5707963f) * fade) : fade;
            uint8_t a = (uint8_t)((float)p->a * clampf01(fade));
            float sx = w2s_x(camera, p->x, shx);
            float sy = w2s_y(camera, p->y, shy);
            float hs = p->size * sc;
            float ca = cosf(p->angle), sa = sinf(p->angle);
            int tid = (p->kind == VFX_DUST) ? T_DUST : T_SCAR;
            batch_sprite(ab, tid, sx, sy, hs, hs, ca, sa, p->r, p->g, p->b, a, vw, vh);
        }
    }

    /* 6. All Live Soldiers — High-Res Shaded Enameled Miniature Sprites (with baked AO shadow!) */
    if (swarm) {
        for (size_t i = 0; i < swarm->count; ++i) {
            uint8_t st = swarm->state[i];
            if (is_combat && st == AGENT_DEAD) continue;

            float rad = swarm->r[i];
            float px = swarm->x[i];
            float py = swarm->y[i];
            float th = is_combat ? swarm->render_facing[i] : swarm->theta[i];
            float ca = cosf(th), sa = sinf(th);

            /* Walking stride lateral sway & combat lunge offset */
            if (is_combat && st == AGENT_ACTIVE) {
                float vx = swarm->vx[i], vy = swarm->vy[i];
                float spd2 = vx * vx + vy * vy;
                float min_spd = 0.25f * S_px;
                if (spd2 > min_spd * min_spd) {
                    float sw_v = sinf(swarm->stride_phase[i]) * rad * 0.14f;
                    px += -sa * sw_v;
                    py +=  ca * sw_v;
                }
                float atk_t = swarm->atk_anim_t[i];
                if (atk_t > 0.0f) {
                    float jab = sinf(fminf(1.0f, atk_t / 0.15f) * 3.14159265f);
                    px += ca * rad * 0.42f * jab;
                    py += sa * rad * 0.42f * jab;
                }
            }

            float sx = w2s_x(camera, px, shx);
            float sy = w2s_y(camera, py, shy);

            uint8_t fac = swarm->faction[i];
            uint8_t ut  = swarm->unit_type[i];
            uint8_t role = swarm->role[i];
            int row_off = (fac == 2) ? 8 : 0;

            /* Ornate brass King medallion & warm radiance underneath the King */
            if (is_combat && role == ROLE_KING) {
                float cap = swarm->capture[i];
                int isolated = world_king_isolated(world, fac);
                int pinned = world_king_pinned(world, fac);
                int cornered = (st == AGENT_ACTIVE && (isolated || pinned > 0 || cap > 0.20f));
                float pulse = 0.88f + 0.12f * sinf(time_s * 3.2f);
                float mr = (rad + 10.5f) * sc;
                float rot_a = time_s * 0.35f;
                if (cornered) {
                    batch_sprite(ab, T_KING_RING, sx, sy, mr, mr, cosf(rot_a), sinf(rot_a),
                                 245, 92, 76, 225, vw, vh);
                } else {
                    batch_sprite(ab, T_KING_RING, sx, sy, mr, mr, cosf(rot_a), sinf(rot_a),
                                 255, 222, 128, (uint8_t)(215.0f * pulse), vw, vh);
                    batch_sprite(ad, T_GLOW, sx, sy, mr * 1.45f, mr * 1.45f, 1.0f, 0.0f,
                                 255, 212, 104, (uint8_t)(76.0f * pulse), vw, vh);
                }
                if (cap > 0.01f) {
                    batch_ring_arc(ab, sx, sy, (rad + 13.0f) * sc, 1.0f, fmaxf(2.0f, 2.2f * sc), 24, 16, 20, 210);
                    batch_ring_arc(ab, sx, sy, (rad + 13.0f) * sc, cap,  fmaxf(2.6f, 3.4f * sc), 242, 62, 58, 250);
                }
            }

            /* Choose miniature sprite tile */
            int tile_id;
            float sprite_scale;
            if (st == AGENT_ROUTING) {
                tile_id = row_off + 7;
                sprite_scale = 2.25f;
            } else if (role == ROLE_KING) {
                tile_id = row_off + 5;
                sprite_scale = 2.75f;
            } else if (role == ROLE_LEADER) {
                tile_id = row_off + 4;
                sprite_scale = 2.55f;
            } else if (ut == UNIT_CAVALRY) {
                tile_id = row_off + 2;
                sprite_scale = 3.05f;
            } else if (ut == UNIT_ARCHER) {
                tile_id = row_off + 3;
                sprite_scale = 2.32f;
            } else {
                MobId mid = world_agent_mob(world, i);
                int braced = (mid >= 0 && mid < 64) ? sr->mob_braced[mid] : 0;
                tile_id = row_off + (braced ? 1 : 0);
                sprite_scale = braced ? 2.48f : 2.36f;
            }

            /* Subtle per-soldier natural tint variation so armies look organic, not cloned robots */
            uint32_t h = (uint32_t)i * 2654435761u;
            int jitter = (int)((h >> 24) & 15u) - 7;
            uint8_t tr = (uint8_t)fminf(255.0f, fmaxf(232.0f, 250.0f + (float)jitter));
            uint8_t tg = (uint8_t)fminf(255.0f, fmaxf(232.0f, 250.0f + (float)jitter));
            uint8_t tb = (uint8_t)fminf(255.0f, fmaxf(232.0f, 250.0f + (float)jitter));
            if (st == AGENT_CAPTURED) { tr = 185; tg = 180; tb = 175; }

            float hs = rad * sprite_scale * sc;
            batch_sprite(ab, tile_id, sx, sy, hs, hs, ca, sa, tr, tg, tb, 255, vw, vh);

            /* Wind-rippled animated officer war standard */
            if (is_combat && role == ROLE_LEADER && st == AGENT_ACTIVE) {
                float pole_h = 18.5f * sc;
                float px0 = sx;
                float py0 = sy - rad * 0.4f * sc;
                float py1 = py0 - pole_h;
                /* Subtle shadow for flagpole */
                batch_line(ab, px0 + 1.5f * sc, py0 + 1.0f * sc, px0 + 6.0f * sc, py1 + 4.0f * sc,
                           fmaxf(1.0f, 1.4f * sc), 18, 22, 16, 95);
                /* Dark timber pole + gold finial */
                batch_line(ab, px0, py0, px0, py1, fmaxf(1.2f, 1.8f * sc), 58, 42, 26, 255);
                batch_sprite(ab, T_GLOW, px0, py1, 3.0f * sc, 3.0f * sc, 1.0f, 0.0f, 255, 222, 118, 230, vw, vh);
                /* 3-segment wind-fluttering silk war pennant */
                uint8_t fr = (fac == 2) ? 214 : 58;
                uint8_t fg = (fac == 2) ? 54  : 132;
                uint8_t fb = (fac == 2) ? 50  : 234;
                float fx_prev = px0 + 1.0f * sc;
                float fy_prev = py1 + 2.5f * sc;
                float ph0 = time_s * 6.5f + (float)(i & 31) * 0.7f;
                for (int seg = 1; seg <= 3; ++seg) {
                    float t = (float)seg / 3.0f;
                    float wave = sinf(ph0 - t * 2.4f) * (1.8f * t) * sc;
                    float fx_n = px0 + (1.0f + 12.5f * t) * sc;
                    float fy_n = py1 + (2.5f + 1.8f * t) * sc + wave;
                    float fw = (4.6f - 1.6f * t) * sc;
                    batch_line(ab, fx_prev, fy_prev, fx_n, fy_n, fmaxf(1.5f, fw), fr, fg, fb, 245);
                    batch_line(ab, fx_prev, fy_prev, fx_n, fy_n, fmaxf(0.8f, fw * 0.28f), 246, 214, 118, 220);
                    fx_prev = fx_n; fy_prev = fy_n;
                }
            }
        }
    }

    /* 7b. Elevated 2.5D Medieval Castle Towers & Wind-Swaying Translucent Tree Canopies (batched!) */
    {
        int n_towers = world_castle_tower_count(world);
        for (int ti = 0; ti < n_towers; ++ti) {
            WorldCastleTower tw;
            if (!world_castle_tower_info(world, ti, &tw)) continue;
            float sx = w2s_x(camera, tw.x, shx);
            float sy = w2s_y(camera, tw.y, shy);
            float hs = tw.radius * 1.15f * sc;
            int tid = (tw.shape == 1) ? T_CASTLE_KEEP : T_CASTLE_TOWER;
            uint8_t cr = (tw.faction == 1) ? 196 : (tw.faction == 2 ? 248 : 228);
            uint8_t cg = (tw.faction == 1) ? 216 : (tw.faction == 2 ? 196 : 228);
            uint8_t cb = (tw.faction == 1) ? 255 : (tw.faction == 2 ? 188 : 234);
            batch_sprite(ab, tid, sx, sy, hs, hs, 1.0f, 0.0f, cr, cg, cb, 255, vw, vh);
        }
        int n_trees = world_tree_count(world);
        for (int ti = 0; ti < n_trees; ++ti) {
            WorldTree tr;
            if (!world_tree_info(world, ti, &tr)) continue;
            float ph = (float)tr.shade * 0.045f + (float)ti * 0.37f;
            float sway_x = sinf(time_s * 1.35f + ph) * 0.85f;
            float sway_y = cosf(time_s * 1.05f + ph * 1.3f) * 0.65f;
            float sx = w2s_x(camera, tr.x + sway_x, shx);
            float sy = w2s_y(camera, tr.y + sway_y, shy);
            float hs = tr.canopy_r * 1.18f * sc;
            int tid = (tr.kind == 1) ? T_TREE_PINE : ((tr.kind == 2) ? T_TREE_AUTUMN : T_TREE_OAK);
            float rot = (float)tr.shade * (6.2831853f / 255.0f);
            float sv = 226.0f + ((float)(tr.shade & 31u));
            uint8_t c = (uint8_t)(sv > 255.0f ? 255.0f : sv);
            batch_sprite(ab, tid, sx, sy, hs, hs, cosf(rot), sinf(rot), c, c, c, 204, vw, vh);
        }
    }

    /* 8. Parabolic 3D Ballistic Arrow Volleys (Ground Shadow + Rotated Sleek Arrow Sprite) */
    if (is_combat) {
        float shaft_px = 1.05f * S_px;
        int an = world_arrow_count(world);
        for (int a = 0; a < an; ++a) {
            float x0, y0, x1, y1, prog = 0.5f;
            uint8_t fac = 0;
            if (!world_arrow_info(world, a, &x0, &y0, &x1, &y1, &prog, &fac)) continue;
            float dx = x1 - x0, dy = y1 - y0;
            float dist = sqrtf(dx * dx + dy * dy);
            if (dist < 1e-3f) continue;

            float arc_h = fminf(3.2f * S_px, dist * 0.16f);
            float gx = x0 + dx * prog;
            float gy = y0 + dy * prog;
            float lift = sinf(3.14159265f * prog) * arc_h;
            float dlift = cosf(3.14159265f * prog) * 3.14159265f * arc_h;

            /* Ground shadow */
            float sgx = w2s_x(camera, gx, shx);
            float sgy = w2s_y(camera, gy, shy);
            float ux = dx / dist, uy = dy / dist;
            float sh_l = shaft_px * 0.55f * sc;
            batch_line(ab, sgx - ux * sh_l, sgy - uy * sh_l, sgx + ux * sh_l, sgy + uy * sh_l,
                       fmaxf(0.8f, 0.7f * sc), 24, 28, 22, 105);

            /* Elevated parabolic arrow tangent */
            float tx = dx;
            float ty = dy - dlift;
            float tl = sqrtf(tx * tx + ty * ty);
            if (tl < 1e-3f) continue;
            float ca = tx / tl, sa = ty / tl;
            float ax = w2s_x(camera, gx, shx);
            float ay = w2s_y(camera, gy - lift, shy);
            float hl = fmaxf(3.2f, shaft_px * 0.72f * sc);
            uint8_t ar = (fac == 1) ? 182 : 252;
            uint8_t ag = (fac == 1) ? 222 : 178;
            uint8_t ab_c = (fac == 1) ? 255 : 148;
            batch_sprite(ab, T_ARROW, ax, ay, hl, hl * 0.28f, ca, sa, ar, ag, ab_c, 250, vw, vh);
        }
    }

    /* 9. Additive VFX: Steel Clash Sparks, Slash Gleams, Shield Block Flares & Golden Sun Motes */
    if (vfx) {
        for (int i = 0; i < vfx->particle_count; ++i) {
            const VfxParticle *p = &vfx->particles[i];
            if (p->kind == VFX_DUST || p->kind == VFX_BLOOD) continue;
            float u = p->age / fmaxf(0.01f, p->life);
            float fade = 1.0f - u;
            uint8_t a = (uint8_t)((float)p->a * clampf01(fade));
            float sx = w2s_x(camera, p->x, shx);
            float sy = w2s_y(camera, p->y, shy);
            float hs = p->size * sc;
            float ca = cosf(p->angle), sa = sinf(p->angle);
            int tid = (p->kind == VFX_SPARK) ? T_SPARK :
                      (p->kind == VFX_BLOCK) ? T_BLOCK : T_SLASH;
            batch_sprite(ad, tid, sx, sy, hs, hs, ca, sa, p->r, p->g, p->b, a, vw, vh);
        }
        /* Subtle drifting golden-hour atmosphere dust motes */
        for (int i = 0; i < VFX_MAX_MOTES; ++i) {
            const VfxMote *m = &vfx->motes[i];
            float tw = 0.55f + 0.45f * sinf(time_s * 1.4f + m->phase);
            uint8_t a = (uint8_t)(m->alpha * tw * 165.0f);
            float sx = w2s_x(camera, m->x, shx);
            float sy = w2s_y(camera, m->y, shy);
            float hs = m->size * sc;
            batch_sprite(ad, T_GLOW, sx, sy, hs, hs, 1.0f, 0.0f, 255, 234, 178, a, vw, vh);
        }
    }

    /* 10. WEGO Planning Orders (Clean tapered paths & ghost footprints, hidden during RESOLVE unless peeking) */
    int peek = (ui && ui->peek_orders) ? 1 : 0;
    if (wego_ph != WEGO_OFF && wego_ph != WEGO_DEPLOY && (wego_ph != WEGO_RESOLVE || peek)) {
        int oc = world_wego_order_count(world);
        float S = world_px_per_meter(world);
        if (S < 1.0f) S = 18.0f;
        /* Single O(N) pass to get mob centroids for active orders */
        float mob_cx[64] = {0}, mob_cy[64] = {0};
        int   mob_cn[64] = {0};
        if (swarm) {
            for (size_t a = 0; a < swarm->count; ++a) {
                if (swarm->state[a] != AGENT_ACTIVE) continue;
                MobId m = world_agent_mob(world, a);
                if (m >= 0 && m < 64) {
                    mob_cx[m] += swarm->x[a];
                    mob_cy[m] += swarm->y[a];
                    mob_cn[m]++;
                }
            }
        }
        for (int k = 0; k < oc; ++k) {
            WegoOrder o;
            if (!world_wego_order_info(world, k, &o) || !o.active) continue;
            if (wego_ph == WEGO_PLAN_BLUE && o.faction != 1) continue;
            if (wego_ph == WEGO_PLAN_RED && o.faction != 2) continue;

            int is_focus = (wego_ph == WEGO_RESOLVE) ? peek : 1;
            if (wego_ph != WEGO_RESOLVE && ui) {
                is_focus = (o.mob_id >= 0 && o.mob_id < 64 &&
                            (((ui->selected_mask & (1ULL << o.mob_id)) != 0) || ui->hovered_mob == o.mob_id));
            }
            uint8_t base_a = (wego_ph == WEGO_RESOLVE) ? 195 : (is_focus ? 238 : 66);
            uint8_t fade_a = (wego_ph == WEGO_RESOLVE) ? 125 : (is_focus ? 150 : 42);
            if (o.persisted && !is_focus) { base_a = 50; fade_a = 32; }

            float ox = 0.0f, oy = 0.0f;
            int has_o = 0;
            if (o.mob_id >= 0 && o.mob_id < 64 && mob_cn[o.mob_id] > 0) {
                ox = mob_cx[o.mob_id] / (float)mob_cn[o.mob_id];
                oy = mob_cy[o.mob_id] / (float)mob_cn[o.mob_id];
                has_o = 1;
            }
            uint8_t gr = (o.faction == 1) ? 94  : 238;
            uint8_t gg = (o.faction == 1) ? 176 : 92;
            uint8_t gb = (o.faction == 1) ? 255 : 82;
            float lw = fmaxf(1.4f, (is_focus ? 2.4f : 1.5f) * sc);

            float v_eff = 0.0f;
            float reach = mob_estimate_turn_reach_px(world, o.mob_id, o.cmd_node,
                                                     o.shape, o.doctrine,
                                                     o.persisted ? 0.0f : o.delay_s, &v_eff);
            (void)v_eff;
            if (has_o) {
                float dx = o.anchor.x - ox, dy = o.anchor.y - oy;
                float dist = sqrtf(dx * dx + dy * dy);
                if (dist > 6.0f) {
                    float ux = dx / dist, uy = dy / dist;
                    float px_v = -uy, py_v = ux;
                    float solid_end = fminf(reach, dist);
                    if (solid_end > 2.0f) {
                        batch_line(ab, w2s_x(camera, ox, shx), w2s_y(camera, oy, shy),
                                   w2s_x(camera, ox + ux * solid_end, shx), w2s_y(camera, oy + uy * solid_end, shy),
                                   lw, gr, gg, gb, base_a);
                    }
                    int multi = (dist > reach + 4.0f);
                    if (multi) {
                        if (is_focus) {
                            float mx = w2s_x(camera, ox + ux * reach, shx);
                            float my = w2s_y(camera, oy + uy * reach, shy);
                            batch_line(ab, mx - px_v * 6.5f * sc, my - py_v * 6.5f * sc,
                                       mx + px_v * 6.5f * sc, my + py_v * 6.5f * sc,
                                       lw, 246, 212, 108, base_a);
                        }
                        for (float t = reach + 4.0f; t < dist - 8.0f; t += 16.0f) {
                            float t1 = fminf(dist - 6.0f, t + 8.5f);
                            batch_line(ab, w2s_x(camera, ox + ux * t, shx), w2s_y(camera, oy + uy * t, shy),
                                       w2s_x(camera, ox + ux * t1, shx), w2s_y(camera, oy + uy * t1, shy),
                                       lw * 0.78f, gr, gg, gb, fade_a);
                        }
                    }
                    /* Crisp directional arrowhead */
                    float ax = w2s_x(camera, o.anchor.x, shx);
                    float ay = w2s_y(camera, o.anchor.y, shy);
                    uint8_t aa = multi ? fade_a : base_a;
                    batch_line(ab, ax, ay, ax + (-ux * 9.5f + px_v * 4.8f) * sc, ay + (-uy * 9.5f + py_v * 4.8f) * sc, lw, gr, gg, gb, aa);
                    batch_line(ab, ax, ay, ax + (-ux * 9.5f - px_v * 4.8f) * sc, ay + (-uy * 9.5f - py_v * 4.8f) * sc, lw, gr, gg, gb, aa);
                }
            }
            /* Ghost formation bracket at destination */
            float ffx = cosf(o.facing_rad), ffy = sinf(o.facing_rad);
            float rrx = -ffy, rry = ffx;
            float hw = (o.frontage_m > 1.0f ? 0.5f * o.frontage_m : 3.5f) * S;
            float hd = (o.target_ranks > 0 ? (float)o.target_ranks * 0.65f : 2.2f) * S;
            float acx = w2s_x(camera, o.anchor.x, shx);
            float acy = w2s_y(camera, o.anchor.y, shy);
            if (o.shape == FORM_RING) {
                batch_ring_arc(ab, acx, acy, fmaxf(16.0f, hw * 0.6f) * sc, 1.0f, lw, gr, gg, gb, base_a);
            } else if (o.shape == FORM_WEDGE) {
                float tx = acx + ffx * 6.0f * sc, ty = acy + ffy * 6.0f * sc;
                float lx = acx + (-ffx * hd - rrx * hw * 0.7f) * sc, ly = acy + (-ffy * hd - rry * hw * 0.7f) * sc;
                float rx = acx + (-ffx * hd + rrx * hw * 0.7f) * sc, ry = acy + (-ffy * hd + rry * hw * 0.7f) * sc;
                batch_line(ab, tx, ty, lx, ly, lw, gr, gg, gb, base_a);
                batch_line(ab, tx, ty, rx, ry, lw, gr, gg, gb, base_a);
                batch_line(ab, lx, ly, rx, ry, lw * 0.7f, gr, gg, gb, fade_a);
            } else if (o.shape == FORM_SQUARE) {
                float srad = fmaxf(16.0f, hw * 0.55f) * sc;
                float x0 = acx + (ffx - rrx) * srad, y0 = acy + (ffy - rry) * srad;
                float x1 = acx + (ffx + rrx) * srad, y1 = acy + (ffy + rry) * srad;
                float x2 = acx + (-ffx + rrx) * srad, y2 = acy + (-ffy + rry) * srad;
                float x3 = acx + (-ffx - rrx) * srad, y3 = acy + (-ffy - rry) * srad;
                batch_line(ab, x0, y0, x1, y1, lw, gr, gg, gb, base_a);
                batch_line(ab, x1, y1, x2, y2, lw, gr, gg, gb, base_a);
                batch_line(ab, x2, y2, x3, y3, lw, gr, gg, gb, base_a);
                batch_line(ab, x3, y3, x0, y0, lw, gr, gg, gb, base_a);
            } else {
                float lx = acx - rrx * hw * sc, ly = acy - rry * hw * sc;
                float rx = acx + rrx * hw * sc, ry = acy + rry * hw * sc;
                batch_line(ab, lx, ly, rx, ry, lw * 1.25f, gr, gg, gb, base_a);
                batch_line(ab, lx, ly, lx - ffx * hd * sc, ly - ffy * hd * sc, lw * 0.7f, gr, gg, gb, fade_a);
                batch_line(ab, rx, ry, rx - ffx * hd * sc, ry - ffy * hd * sc, lw * 0.7f, gr, gg, gb, fade_a);
                batch_line(ab, acx, acy, acx + ffx * 11.0f * sc, acy + ffy * 11.0f * sc, lw, 246, 212, 108, base_a);
            }
        }
    }

    /* 11. Sleek Heraldic Tactical Unit Banners (batched right into the SAME draw call!) */
    if (is_combat && swarm && swarm->count >= 250) {
        BannerLayout banners[SCENE_MAX_BANNERS];
        int bn = scene_compute_banner_layout(world, sc, banners, SCENE_MAX_BANNERS);
        float b_sc = fminf(1.35f, fmaxf(0.85f, sc));
        for (int b = 0; b < bn; ++b) {
            const BannerLayout *bl = &banners[b];
            float frac = bl->initial_n > 0 ? clampf01((float)bl->alive_n / (float)bl->initial_n) : 1.0f;
            int is_sel = (ui && bl->mob_id >= 0 && bl->mob_id < 64 &&
                          ((ui->selected_mask & (1ULL << bl->mob_id)) != 0));
            int is_hov = (ui && ui->hovered_mob == bl->mob_id);

            float sx = w2s_x(camera, bl->bx, shx);
            float sy = w2s_y(camera, bl->by, shy);
            if (sx < -40.0f || sx > (float)vw + 40.0f || sy < -40.0f || sy > (float)vh + 40.0f) continue;

            uint8_t br = (bl->faction == 1) ? 72  : 224;
            uint8_t bg = (bl->faction == 1) ? 154 : 74;
            uint8_t bb = (bl->faction == 1) ? 248 : 68;

            /* Subtle brass leader tether if repelled away from dense melee */
            float disp = hypotf(bl->bx - bl->wx, bl->by - bl->wy);
            if (disp > 9.0f) {
                batch_line(ab, sx, sy + 9.0f * b_sc,
                           w2s_x(camera, bl->cx, shx), w2s_y(camera, bl->cy, shy),
                           1.1f, br, bg, bb, 115);
            }

            /* Selection / hover warm golden glow behind banner */
            if (is_sel || is_hov) {
                float gs = 20.0f * b_sc;
                batch_sprite(ad, T_GLOW, sx, sy, gs, gs * 0.85f, 1.0f, 0.0f,
                             255, 218, 108, is_sel ? 165 : 95, vw, vh);
            }

            /* Heraldic obsidian-and-gold shield plate */
            float pw = 13.5f * b_sc;
            float ph = 11.5f * b_sc;
            batch_sprite(ab, T_BANNER_PLATE, sx, sy, pw, ph, 1.0f, 0.0f,
                         is_sel ? 255 : 235, is_sel ? 245 : 235, is_sel ? 225 : 235, 242, vw, vh);

            /* Faction colored crest stripe across top of plate */
            batch_rect(ab, sx - 9.5f * b_sc, sy - 8.2f * b_sc, 19.0f * b_sc, 2.8f * b_sc, br, bg, bb, 245);

            /* Crisp unit-type heraldic icon */
            int ico = (bl->unit_type == UNIT_CAVALRY) ? T_ICO_CAV :
                      (bl->unit_type == UNIT_ARCHER)  ? T_ICO_ARC : T_ICO_INF;
            float isz = 7.6f * b_sc;
            batch_sprite(ab, ico, sx, sy + 0.8f * b_sc, isz, isz, 1.0f, 0.0f, 248, 246, 240, 250, vw, vh);

            /* Sleek integrated strength bar underneath shield */
            float bw = 22.0f * b_sc;
            float bh = 3.2f * b_sc;
            float bar_y = sy + 11.5f * b_sc;
            batch_rect(ab, sx - bw * 0.5f - 1.0f, bar_y - 1.0f, bw + 2.0f, bh + 2.0f, 10, 12, 16, 225);
            if (frac > 0.01f) {
                batch_rect(ab, sx - bw * 0.5f, bar_y, bw * frac, bh, br, bg, bb, 250);
            }
        }
    }

    /* FLUSH Draw Call #2: Entire alpha-blended battlefield in ONE GPU call! */
    if (ab->v_count > 0 && ab->i_count > 0) {
        SDL_RenderGeometry(renderer, sr->atlas_blend, ab->verts, ab->v_count, ab->idxs, ab->i_count);
    }

    /* FLUSH Draw Call #3: Entire additive VFX & golden atmosphere in ONE GPU call! */
    if (ad->v_count > 0 && ad->i_count > 0) {
        SDL_RenderGeometry(renderer, sr->atlas_add, ad->verts, ad->v_count, ad->idxs, ad->i_count);
    }
}

void studio_draw_unit_icon(StudioRenderer *sr, SDL_Renderer *renderer,
                           float cx, float cy, float size,
                           uint8_t unit_type, int is_king, uint8_t faction) {
    if (!sr || !sr->atlas_blend || !renderer) return;
    int tile_id = is_king ? T_ICO_KING :
                  (unit_type == UNIT_CAVALRY ? T_ICO_CAV :
                   unit_type == UNIT_ARCHER  ? T_ICO_ARC : T_ICO_INF);
    int col = tile_id % ATLAS_COLS;
    int row = tile_id / ATLAS_COLS;
    SDL_Rect src = { col * TILE_SZ, row * TILE_SZ, TILE_SZ, TILE_SZ };
    SDL_FRect dst = { cx - size * 0.5f, cy - size * 0.5f, size, size };
    if (is_king) {
        SDL_SetTextureColorMod(sr->atlas_blend, 255, 224, 118);
    } else if (faction == 2) {
        SDL_SetTextureColorMod(sr->atlas_blend, 252, 186, 178);
    } else {
        SDL_SetTextureColorMod(sr->atlas_blend, 190, 222, 255);
    }
    SDL_SetTextureAlphaMod(sr->atlas_blend, 255);
    SDL_RenderCopyF(renderer, sr->atlas_blend, &src, &dst);
    SDL_SetTextureColorMod(sr->atlas_blend, 255, 255, 255);
}

/* ==================== Cached Offscreen Portrait Texture Backend ==================== */

typedef struct {
    uint8_t *rgba;
    int w, h;
} SoftPortraitCtx;

static inline void soft_pt_blend(SoftPortraitCtx *c, int x, int y,
                                 uint8_t r, uint8_t g, uint8_t b, float a) {
    if (x < 0 || y < 0 || x >= c->w || y >= c->h || a <= 0.001f) return;
    if (a > 1.0f) a = 1.0f;
    uint8_t *p = c->rgba + ((size_t)y * (size_t)c->w + (size_t)x) * 4u;
    float da = (float)p[3] * (1.0f / 255.0f);
    float oa = a + da * (1.0f - a);
    if (oa <= 1e-4f) return;
    float inv = 1.0f / oa;
    p[0] = (uint8_t)fminf(255.0f, ((float)r * a + (float)p[0] * da * (1.0f - a)) * inv);
    p[1] = (uint8_t)fminf(255.0f, ((float)g * a + (float)p[1] * da * (1.0f - a)) * inv);
    p[2] = (uint8_t)fminf(255.0f, ((float)b * a + (float)p[2] * da * (1.0f - a)) * inv);
    p[3] = (uint8_t)fminf(255.0f, oa * 255.0f);
}

static int pt_in_poly_f(float sx, float sy, const float *xs, const float *ys, int n) {
    int inside = 0;
    for (int i = 0, j = n - 1; i < n; j = i++) {
        float yi = ys[i], yj = ys[j];
        if (((yi > sy) != (yj > sy)) &&
            (sx < (xs[j] - xs[i]) * (sy - yi) / (yj - yi + 1e-12f) + xs[i])) {
            inside = !inside;
        }
    }
    return inside;
}

static void soft_pt_fill_poly(void *v, const float *xs, const float *ys, int n,
                              uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    SoftPortraitCtx *c = (SoftPortraitCtx *)v;
    if (!xs || !ys || n < 3 || a == 0) return;
    float minx = xs[0], maxx = xs[0], miny = ys[0], maxy = ys[0];
    for (int i = 1; i < n; ++i) {
        if (xs[i] < minx) minx = xs[i];
        if (xs[i] > maxx) maxx = xs[i];
        if (ys[i] < miny) miny = ys[i];
        if (ys[i] > maxy) maxy = ys[i];
    }
    int x0 = (int)floorf(minx) - 1, x1 = (int)ceilf(maxx) + 1;
    int y0 = (int)floorf(miny) - 1, y1 = (int)ceilf(maxy) + 1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= c->w) x1 = c->w - 1;
    if (y1 >= c->h) y1 = c->h - 1;
    float af = (float)a * (1.0f / 255.0f);
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            /* 2x2 supersampled anti-aliasing for silky-smooth portrait vector edges */
            int hits = 0;
            hits += pt_in_poly_f((float)x + 0.25f, (float)y + 0.25f, xs, ys, n);
            hits += pt_in_poly_f((float)x + 0.75f, (float)y + 0.25f, xs, ys, n);
            hits += pt_in_poly_f((float)x + 0.25f, (float)y + 0.75f, xs, ys, n);
            hits += pt_in_poly_f((float)x + 0.75f, (float)y + 0.75f, xs, ys, n);
            if (hits > 0) soft_pt_blend(c, x, y, r, g, b, af * ((float)hits * 0.25f));
        }
    }
}

static void soft_pt_fill_rect(void *v, float x, float y, float w, float h,
                              uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    SoftPortraitCtx *c = (SoftPortraitCtx *)v;
    if (w <= 0.0f || h <= 0.0f || a == 0) return;
    int x0 = (int)floorf(x), x1 = (int)ceilf(x + w);
    int y0 = (int)floorf(y), y1 = (int)ceilf(y + h);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > c->w) x1 = c->w;
    if (y1 > c->h) y1 = c->h;
    float af = (float)a * (1.0f / 255.0f);
    for (int py = y0; py < y1; ++py) {
        for (int px = x0; px < x1; ++px) {
            soft_pt_blend(c, px, py, r, g, b, af);
        }
    }
}

static void soft_pt_stroke_rect(void *v, float x, float y, float w, float h, float thick,
                                uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (w <= 0.0f || h <= 0.0f || thick <= 0.0f || a == 0) return;
    soft_pt_fill_rect(v, x, y, w, thick, r, g, b, a);
    soft_pt_fill_rect(v, x, y + h - thick, w, thick, r, g, b, a);
    soft_pt_fill_rect(v, x, y + thick, thick, fmaxf(0.0f, h - 2.0f * thick), r, g, b, a);
    soft_pt_fill_rect(v, x + w - thick, y + thick, thick, fmaxf(0.0f, h - 2.0f * thick), r, g, b, a);
}

static void soft_pt_fill_circle(void *v, float cx, float cy, float rad,
                                uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    SoftPortraitCtx *c = (SoftPortraitCtx *)v;
    if (rad <= 0.1f || a == 0) return;
    int x0 = (int)floorf(cx - rad - 1.0f), x1 = (int)ceilf(cx + rad + 1.0f);
    int y0 = (int)floorf(cy - rad - 1.0f), y1 = (int)ceilf(cy + rad + 1.0f);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= c->w) x1 = c->w - 1;
    if (y1 >= c->h) y1 = c->h - 1;
    float af = (float)a * (1.0f / 255.0f);
    for (int py = y0; py <= y1; ++py) {
        for (int px = x0; px <= x1; ++px) {
            float dx = (float)px + 0.5f - cx;
            float dy = (float)py + 0.5f - cy;
            float cov = clampf01(rad + 0.55f - sqrtf(dx * dx + dy * dy));
            if (cov > 0.0f) soft_pt_blend(c, px, py, r, g, b, af * cov);
        }
    }
}

void studio_render_portrait(StudioRenderer *sr, SDL_Renderer *renderer,
                            int slot, float x, float y, float w, float h,
                            uint8_t faction, PortraitArchetype archetype,
                            PortraitMood mood, float pulse_t) {
    if (!sr || !renderer || slot < 0 || slot > 1) return;
    const int PSIZE = 160;
    if (!sr->portrait_tex[slot] ||
        sr->portrait_arch[slot] != (int)archetype ||
        sr->portrait_mood[slot] != (int)mood ||
        sr->portrait_fac[slot]  != (int)faction) {
        uint8_t *buf = calloc((size_t)PSIZE * (size_t)PSIZE * 4u, 1);
        if (buf) {
            SoftPortraitCtx pctx = { buf, PSIZE, PSIZE };
            PortraitDrawOps pops = {
                &pctx, soft_pt_fill_poly, soft_pt_fill_rect, soft_pt_stroke_rect, soft_pt_fill_circle
            };
            portrait_draw_general(&pops, 0.0f, 0.0f, (float)PSIZE, (float)PSIZE,
                                  faction, archetype, mood, 0.0f);
            if (!sr->portrait_tex[slot]) {
                sr->portrait_tex[slot] = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32,
                                                           SDL_TEXTUREACCESS_STATIC, PSIZE, PSIZE);
                if (sr->portrait_tex[slot]) {
                    SDL_SetTextureBlendMode(sr->portrait_tex[slot], SDL_BLENDMODE_BLEND);
                }
            }
            if (sr->portrait_tex[slot]) {
                SDL_UpdateTexture(sr->portrait_tex[slot], NULL, buf, PSIZE * 4);
            }
            free(buf);
            sr->portrait_arch[slot] = (int)archetype;
            sr->portrait_mood[slot] = (int)mood;
            sr->portrait_fac[slot]  = (int)faction;
        }
    }

    /* Soft drop shadow behind portrait medallion */
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    SDL_FRect sh = { x + 3.0f, y + 4.0f, w, h };
    SDL_SetRenderDrawColor(renderer, 4, 6, 10, 145);
    SDL_RenderFillRectF(renderer, &sh);

    if (sr->portrait_tex[slot]) {
        SDL_FRect dst = { x, y, w, h };
        SDL_RenderCopyF(renderer, sr->portrait_tex[slot], NULL, &dst);
    }

    /* Live mood animated crimson/gold border pulse */
    if (mood == PORTRAIT_MOOD_ALARMED) {
        float p = 0.5f + 0.5f * sinf(pulse_t * 6.0f);
        SDL_SetRenderDrawColor(renderer, 245, 68, 62, (uint8_t)(120.0f + 135.0f * p));
        SDL_FRect rc1 = { x - 1.0f, y - 1.0f, w + 2.0f, h + 2.0f };
        SDL_FRect rc2 = { x - 2.0f, y - 2.0f, w + 4.0f, h + 4.0f };
        SDL_RenderDrawRectF(renderer, &rc1);
        SDL_RenderDrawRectF(renderer, &rc2);
    } else if (mood == PORTRAIT_MOOD_TRIUMPH) {
        float p = 0.5f + 0.5f * sinf(pulse_t * 3.5f);
        SDL_SetRenderDrawColor(renderer, 250, 212, 102, (uint8_t)(110.0f + 120.0f * p));
        SDL_FRect rc1 = { x - 1.0f, y - 1.0f, w + 2.0f, h + 2.0f };
        SDL_RenderDrawRectF(renderer, &rc1);
    }
}

/* ==================== Legacy Compatibility Helpers (for --bench & rings) ==================== */

SDL_Texture *disc_texture_create(SDL_Renderer *renderer) {
    const int n = 32;
    SDL_Surface *surf = SDL_CreateRGBSurfaceWithFormat(0, n, n, 32, SDL_PIXELFORMAT_RGBA32);
    if (!surf) return NULL;
    SDL_FillRect(surf, NULL, SDL_MapRGBA(surf->format, 0, 0, 0, 0));
    SDL_LockSurface(surf);
    uint8_t *px = surf->pixels;
    float c = (n - 1) * 0.5f;
    float rad = n * 0.5f - 1.5f;
    for (int y = 0; y < n; ++y) {
        for (int x = 0; x < n; ++x) {
            float dx = (float)x - c, dy = (float)y - c;
            float a = clampf01(rad + 0.5f - sqrtf(dx * dx + dy * dy));
            uint8_t *p = px + y * surf->pitch + x * 4;
            p[0] = p[1] = p[2] = 255;
            p[3] = (uint8_t)(a * 255.0f + 0.5f);
        }
    }
    SDL_UnlockSurface(surf);
    SDL_Texture *tex = SDL_CreateTextureFromSurface(renderer, surf);
    SDL_FreeSurface(surf);
    if (tex) SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    return tex;
}

void render_segment(SDL_Renderer* renderer, Camera* camera, float x1, float y1, float x2, float y2) {
    float half_w = (float)camera->view_w * 0.5f;
    float half_h = (float)camera->view_h * 0.5f;
    float sx1 = (x1 - camera->x) * camera->scale + half_w;
    float sy1 = (y1 - camera->y) * camera->scale + half_h;
    float sx2 = (x2 - camera->x) * camera->scale + half_w;
    float sy2 = (y2 - camera->y) * camera->scale + half_h;
    SDL_RenderDrawLineF(renderer, sx1, sy1, sx2, sy2);
}

typedef struct {
    SDL_Renderer *renderer;
    const Camera *camera;
    SDL_Texture *disc;
    SDL_Texture **bg_tex;
} SdlDrawCtx;

static inline float sdl_sx(const Camera *cam, float wx) {
    return (wx - cam->x) * cam->scale + (float)cam->view_w * 0.5f;
}
static inline float sdl_sy(const Camera *cam, float wy) {
    return (wy - cam->y) * cam->scale + (float)cam->view_h * 0.5f;
}

static void sdl_fill_bg(void *v, uint8_t r, uint8_t g, uint8_t b) {
    SdlDrawCtx *c = (SdlDrawCtx *)v;
    SDL_SetRenderDrawColor(c->renderer, 11, 14, 20, 255);
    SDL_RenderClear(c->renderer);
    SDL_FRect world_rc = {
        sdl_sx(c->camera, 0.0f), sdl_sy(c->camera, 0.0f),
        (float)WORLD_WIDTH * c->camera->scale, (float)WORLD_HEIGHT * c->camera->scale
    };
    SDL_SetRenderDrawColor(c->renderer, r, g, b, 255);
    SDL_RenderFillRectF(c->renderer, &world_rc);
}

static void sdl_blit_rgb(void *v, const uint8_t *rgb, int w, int h) {
    SdlDrawCtx *c = (SdlDrawCtx *)v;
    if (!rgb || !c->bg_tex) return;
    if (!*c->bg_tex) {
        *c->bg_tex = SDL_CreateTexture(c->renderer, SDL_PIXELFORMAT_RGB24,
                                       SDL_TEXTUREACCESS_STREAMING, w, h);
    }
    if (!*c->bg_tex) return;
    SDL_UpdateTexture(*c->bg_tex, NULL, rgb, w * 3);
    SDL_FRect dst = {
        sdl_sx(c->camera, 0.0f), sdl_sy(c->camera, 0.0f),
        (float)w * c->camera->scale, (float)h * c->camera->scale
    };
    SDL_RenderCopyF(c->renderer, *c->bg_tex, NULL, &dst);
}

static void sdl_disk_a(void *v, float x, float y, float r,
                       uint8_t R, uint8_t G, uint8_t B, uint8_t A) {
    SdlDrawCtx *c = (SdlDrawCtx *)v;
    if (!c->disc || r <= 0.05f || A == 0) return;
    float sx = sdl_sx(c->camera, x), sy = sdl_sy(c->camera, y);
    float sr = r * c->camera->scale;
    if (sx + sr < 0.0f || sx - sr > (float)c->camera->view_w ||
        sy + sr < 0.0f || sy - sr > (float)c->camera->view_h) return;
    SDL_SetTextureColorMod(c->disc, R, G, B);
    SDL_SetTextureAlphaMod(c->disc, A);
    SDL_FRect dst = { sx - sr, sy - sr, sr * 2.0f, sr * 2.0f };
    SDL_RenderCopyF(c->renderer, c->disc, NULL, &dst);
}

static void sdl_disk(void *v, float x, float y, float r, uint8_t R, uint8_t G, uint8_t B) {
    sdl_disk_a(v, x, y, r, R, G, B, 255);
}

static void sdl_thick_line_a(void *v, float x0, float y0, float x1, float y1, float thick,
                             uint8_t R, uint8_t G, uint8_t B, uint8_t A) {
    SdlDrawCtx *c = (SdlDrawCtx *)v;
    if (A == 0) return;
    float sx0 = sdl_sx(c->camera, x0), sy0 = sdl_sy(c->camera, y0);
    float sx1 = sdl_sx(c->camera, x1), sy1 = sdl_sy(c->camera, y1);
    float dx = sx1 - sx0, dy = sy1 - sy0;
    float len = sqrtf(dx * dx + dy * dy);
    if (len < 1e-3f) return;
    float half = fmaxf(0.5f, 0.5f * thick * c->camera->scale);
    float px = -dy / len * half, py = dx / len * half;
    SDL_Color col = { R, G, B, A };
    SDL_Vertex verts[4] = {
        { { sx0 - px, sy0 - py }, col, { 0, 0 } },
        { { sx0 + px, sy0 + py }, col, { 0, 0 } },
        { { sx1 + px, sy1 + py }, col, { 0, 0 } },
        { { sx1 - px, sy1 - py }, col, { 0, 0 } }
    };
    static const int idxs[6] = { 0, 1, 2, 0, 2, 3 };
    SDL_RenderGeometry(c->renderer, NULL, verts, 4, idxs, 6);
}

static void sdl_thick_line(void *v, float x0, float y0, float x1, float y1, float thick,
                           uint8_t R, uint8_t G, uint8_t B) {
    sdl_thick_line_a(v, x0, y0, x1, y1, thick, R, G, B, 255);
}

static void sdl_ring_arc_a(void *v, float x, float y, float rad, float frac, float thick,
                           uint8_t R, uint8_t G, uint8_t B, uint8_t A) {
    if (frac <= 0.0f || A == 0) return;
    if (frac > 1.0f) frac = 1.0f;
    int segs = (int)(frac * 28.0f);
    if (segs < 4) segs = 4;
    float a0 = -1.5707963f;
    float da = (6.2831853f * frac) / (float)segs;
    float px = x + cosf(a0) * rad, py = y + sinf(a0) * rad;
    for (int i = 1; i <= segs; ++i) {
        float ang = a0 + da * (float)i;
        float nx = x + cosf(ang) * rad, ny = y + sinf(ang) * rad;
        sdl_thick_line_a(v, px, py, nx, ny, thick, R, G, B, A);
        px = nx; py = ny;
    }
}

static void sdl_ring_arc(void *v, float x, float y, float rad, float frac, float thick,
                         uint8_t R, uint8_t G, uint8_t B) {
    sdl_ring_arc_a(v, x, y, rad, frac, thick, R, G, B, 255);
}

static void sdl_poly_a(void *v, const float *xs, const float *ys, int n,
                       uint8_t R, uint8_t G, uint8_t B, uint8_t A) {
    SdlDrawCtx *c = (SdlDrawCtx *)v;
    if (!xs || !ys || n < 3 || n > 16 || A == 0) return;
    SDL_Color col = { R, G, B, A };
    SDL_Vertex verts[16];
    int idxs[48];
    for (int i = 0; i < n; ++i) {
        verts[i].position.x = sdl_sx(c->camera, xs[i]);
        verts[i].position.y = sdl_sy(c->camera, ys[i]);
        verts[i].color = col;
        verts[i].tex_coord.x = 0.0f;
        verts[i].tex_coord.y = 0.0f;
    }
    int ni = 0;
    for (int i = 1; i + 1 < n; ++i) {
        idxs[ni++] = 0; idxs[ni++] = i; idxs[ni++] = i + 1;
    }
    SDL_RenderGeometry(c->renderer, NULL, verts, n, idxs, ni);
}

void render_ring_sdl(SDL_Renderer *renderer, const Camera *camera, float x, float y,
                     float rad, float thick, uint8_t r, uint8_t g, uint8_t b) {
    SdlDrawCtx ctx = { renderer, camera, NULL, NULL };
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    sdl_ring_arc_a(&ctx, x, y, rad, 1.0f, thick, r, g, b, 255);
}

void render_dashed_ring_sdl(SDL_Renderer *renderer, const Camera *camera, float x, float y,
                            float rad, float thick, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (!renderer || !camera || rad <= 0.5f || a == 0) return;
    SdlDrawCtx ctx = { renderer, camera, NULL, NULL };
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    float circ = 6.2831853f * rad;
    int dashes = (int)(circ / 14.0f);
    if (dashes < 14) dashes = 14;
    if (dashes > 48) dashes = 48;
    float step = 6.2831853f / (float)dashes;
    float dash_span = step * 0.56f;
    for (int i = 0; i < dashes; ++i) {
        float a0 = (float)i * step, a1 = a0 + dash_span;
        sdl_thick_line_a(&ctx, x + cosf(a0) * rad, y + sinf(a0) * rad,
                         x + cosf(a1) * rad, y + sinf(a1) * rad, thick, r, g, b, a);
    }
}

void render_world_sdl_ex(SDL_Renderer *renderer, const Camera *camera, SDL_Texture *disc,
                         SDL_Texture **bg_tex, World *world, const Scenario *scenario,
                         int colour_mode, const SceneUiState *ui) {
    SdlDrawCtx ctx = { renderer, camera, disc, bg_tex };
    DrawOps ops = {
        &ctx, sdl_fill_bg, sdl_blit_rgb, sdl_disk, sdl_thick_line, sdl_ring_arc,
        sdl_disk_a, sdl_thick_line_a, sdl_ring_arc_a, sdl_poly_a
    };
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    scene_draw_world_ex(&ops, world, scenario, colour_mode, ui);
    if (disc) {
        SDL_SetTextureColorMod(disc, 255, 255, 255);
        SDL_SetTextureAlphaMod(disc, 255);
    }
}

void render_world_sdl(SDL_Renderer *renderer, const Camera *camera, SDL_Texture *disc,
                      SDL_Texture **bg_tex, World *world, const Scenario *scenario,
                      int colour_mode) {
    render_world_sdl_ex(renderer, camera, disc, bg_tex, world, scenario, colour_mode, NULL);
}

void render_portrait_sdl(SDL_Renderer *renderer, SDL_Texture *disc,
                         float x, float y, float w, float h,
                         uint8_t faction, PortraitArchetype archetype,
                         PortraitMood mood, float pulse_t) {
    UNUSED(disc);
    if (!renderer) return;
    /* Fallback immediate portrait draw if needed */
    StudioRenderer *tmp = studio_renderer_create(renderer);
    if (tmp) {
        studio_render_portrait(tmp, renderer, 0, x, y, w, h, faction, archetype, mood, pulse_t);
        studio_renderer_destroy(tmp);
    }
}
