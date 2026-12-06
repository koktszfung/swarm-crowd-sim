#include "render.h"

#include <stdlib.h>
#include <math.h>

Camera* camera_create(float x, float y, float speed, float scale) {
    Camera* camera = malloc(sizeof(*camera));
    if (!camera) {
        fprintf(stderr, "Failed to allocate memory for Camera");
        return NULL;
    }
    camera->x = x;
    camera->y = y;
    camera->speed = speed;
    camera->scale = scale;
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
    const float margin = 14.0f;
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
    camera->scale = scale;
    camera->x = (float)WORLD_WIDTH * 0.5f;
    camera->y = (float)WORLD_HEIGHT * 0.5f - (play_cy - (float)view_h * 0.5f) / scale;
}

GlyphAtlas* glyphatlas_create(SDL_Renderer* renderer, TTF_Font* font, uint16_t first, uint16_t last) {
    GlyphAtlas* glyphatlas = calloc(1, sizeof(*glyphatlas));
    if (!glyphatlas) {
        fprintf(stderr, "Failed to allocate memory for GlyphAtlas\n");
        return NULL;
    }

    size_t count = (size_t)(last - first + 1);
    glyphatlas->rects = calloc(count, sizeof(*glyphatlas->rects));
    if (!glyphatlas->rects) {
        fprintf(stderr, "Failed to allocate memory for GlyphAtlas->rects\n");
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
        fprintf(stderr, "Failed to create GlyphAtlas surface: %s\n", SDL_GetError());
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
        fprintf(stderr, "Failed to create GlyphAtlas texture: %s\n", SDL_GetError());
        glyphatlas_destroy(glyphatlas);
        return NULL;
    }
    SDL_SetTextureBlendMode(glyphatlas->texture, SDL_BLENDMODE_BLEND);
    return glyphatlas;
}

void glyphatlas_destroy(GlyphAtlas* glyphatlas) {
    if (!glyphatlas) return;
    SDL_DestroyTexture(glyphatlas->texture);
    free(glyphatlas->rects);
    free(glyphatlas);
}

int glyphatlas_measure_text(const GlyphAtlas* glyphatlas, const char* text) {
    if (!glyphatlas || !text) return 0;
    int w = 0;
    while (*text) {
        unsigned char c = (unsigned char)*text++;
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
        unsigned char c = (unsigned char)*text++;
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
    int pen_x = x;
    while (*text) {
        unsigned char c = (unsigned char)*text++;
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
            float dx = (float)x - c;
            float dy = (float)y - c;
            float d = sqrtf(dx * dx + dy * dy);
            float a = rad + 0.5f - d;
            if (a < 0.0f) a = 0.0f;
            if (a > 1.0f) a = 1.0f;
            uint8_t *p = px + y * surf->pitch + x * 4;
            p[0] = 255;
            p[1] = 255;
            p[2] = 255;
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
    /* Dark slate surround outside the playable world bounds */
    SDL_SetRenderDrawColor(c->renderer, 20, 24, 34, 255);
    SDL_RenderClear(c->renderer);
    /* Framed battlefield canvas */
    SDL_FRect world_rc = {
        sdl_sx(c->camera, 0.0f),
        sdl_sy(c->camera, 0.0f),
        (float)WORLD_WIDTH * c->camera->scale,
        (float)WORLD_HEIGHT * c->camera->scale
    };
    SDL_SetRenderDrawColor(c->renderer, r, g, b, 255);
    SDL_RenderFillRectF(c->renderer, &world_rc);
    SDL_SetRenderDrawColor(c->renderer, 64, 74, 94, 255);
    SDL_RenderDrawRectF(c->renderer, &world_rc);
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
        sdl_sx(c->camera, 0.0f),
        sdl_sy(c->camera, 0.0f),
        (float)w * c->camera->scale,
        (float)h * c->camera->scale
    };
    SDL_RenderCopyF(c->renderer, *c->bg_tex, NULL, &dst);
    SDL_SetRenderDrawColor(c->renderer, 64, 74, 94, 255);
    SDL_RenderDrawRectF(c->renderer, &dst);
}

static void sdl_disk_a(void *v, float x, float y, float r,
                       uint8_t R, uint8_t G, uint8_t B, uint8_t A) {
    SdlDrawCtx *c = (SdlDrawCtx *)v;
    if (!c->disc || r <= 0.05f || A == 0) return;
    float sx = sdl_sx(c->camera, x);
    float sy = sdl_sy(c->camera, y);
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
    float sx0 = sdl_sx(c->camera, x0);
    float sy0 = sdl_sy(c->camera, y0);
    float sx1 = sdl_sx(c->camera, x1);
    float sy1 = sdl_sy(c->camera, y1);
    float dx = sx1 - sx0;
    float dy = sy1 - sy0;
    float len = sqrtf(dx * dx + dy * dy);
    if (len < 1e-3f) return;
    float half = fmaxf(0.5f, 0.5f * thick * c->camera->scale);
    float px = -dy / len * half;
    float py =  dx / len * half;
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
    float px = x + cosf(a0) * rad;
    float py = y + sinf(a0) * rad;
    for (int i = 1; i <= segs; ++i) {
        float ang = a0 + da * (float)i;
        float nx = x + cosf(ang) * rad;
        float ny = y + sinf(ang) * rad;
        sdl_thick_line_a(v, px, py, nx, ny, thick, R, G, B, A);
        px = nx;
        py = ny;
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
        idxs[ni++] = 0;
        idxs[ni++] = i;
        idxs[ni++] = i + 1;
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
        float a0 = (float)i * step;
        float a1 = a0 + dash_span;
        float x0 = x + cosf(a0) * rad;
        float y0 = y + sinf(a0) * rad;
        float x1 = x + cosf(a1) * rad;
        float y1 = y + sinf(a1) * rad;
        sdl_thick_line_a(&ctx, x0, y0, x1, y1, thick, r, g, b, a);
    }
}

void render_world_sdl_ex(SDL_Renderer *renderer, const Camera *camera, SDL_Texture *disc,
                         SDL_Texture **bg_tex, World *world, const Scenario *scenario,
                         int colour_mode, const SceneUiState *ui) {
    SdlDrawCtx ctx = { renderer, camera, disc, bg_tex };
    DrawOps ops = {
        &ctx,
        sdl_fill_bg,
        sdl_blit_rgb,
        sdl_disk,
        sdl_thick_line,
        sdl_ring_arc,
        sdl_disk_a,
        sdl_thick_line_a,
        sdl_ring_arc_a,
        sdl_poly_a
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

/* ==================== Phase V4: SDL2 Geometric General Portrait Backend ==================== */
typedef struct {
    SDL_Renderer *renderer;
    SDL_Texture *disc;
} SdlPortraitCtx;

static void sdl_pt_fill_poly(void *v, const float *xs, const float *ys, int n,
                             uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    SdlPortraitCtx *c = (SdlPortraitCtx *)v;
    if (!xs || !ys || n < 3 || n > 16 || a == 0) return;
    SDL_Color col = { r, g, b, a };
    SDL_Vertex verts[16];
    int idxs[48];
    for (int i = 0; i < n; ++i) {
        verts[i].position.x = xs[i];
        verts[i].position.y = ys[i];
        verts[i].color = col;
        verts[i].tex_coord.x = 0.0f;
        verts[i].tex_coord.y = 0.0f;
    }
    int ni = 0;
    for (int i = 1; i + 1 < n; ++i) {
        idxs[ni++] = 0;
        idxs[ni++] = i;
        idxs[ni++] = i + 1;
    }
    SDL_RenderGeometry(c->renderer, NULL, verts, n, idxs, ni);
}

static void sdl_pt_fill_rect(void *v, float x, float y, float w, float h,
                             uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    SdlPortraitCtx *c = (SdlPortraitCtx *)v;
    if (w <= 0.0f || h <= 0.0f || a == 0) return;
    SDL_SetRenderDrawColor(c->renderer, r, g, b, a);
    SDL_FRect rc = { x, y, w, h };
    SDL_RenderFillRectF(c->renderer, &rc);
}

static void sdl_pt_stroke_rect(void *v, float x, float y, float w, float h, float thick,
                               uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (w <= 0.0f || h <= 0.0f || thick <= 0.0f || a == 0) return;
    float t = thick;
    sdl_pt_fill_rect(v, x, y, w, t, r, g, b, a);
    sdl_pt_fill_rect(v, x, y + h - t, w, t, r, g, b, a);
    sdl_pt_fill_rect(v, x, y + t, t, fmaxf(0.0f, h - 2.0f * t), r, g, b, a);
    sdl_pt_fill_rect(v, x + w - t, y + t, t, fmaxf(0.0f, h - 2.0f * t), r, g, b, a);
}

static void sdl_pt_fill_circle(void *v, float cx, float cy, float rad,
                               uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    SdlPortraitCtx *c = (SdlPortraitCtx *)v;
    if (rad <= 0.1f || a == 0) return;
    if (c->disc) {
        SDL_SetTextureColorMod(c->disc, r, g, b);
        SDL_SetTextureAlphaMod(c->disc, a);
        SDL_FRect dst = { cx - rad, cy - rad, rad * 2.0f, rad * 2.0f };
        SDL_RenderCopyF(c->renderer, c->disc, NULL, &dst);
        SDL_SetTextureColorMod(c->disc, 255, 255, 255);
        SDL_SetTextureAlphaMod(c->disc, 255);
    } else {
        float xs[12], ys[12];
        for (int i = 0; i < 12; ++i) {
            float ang = (float)i * (6.2831853f / 12.0f);
            xs[i] = cx + cosf(ang) * rad;
            ys[i] = cy + sinf(ang) * rad;
        }
        sdl_pt_fill_poly(v, xs, ys, 12, r, g, b, a);
    }
}

void render_portrait_sdl(SDL_Renderer *renderer, SDL_Texture *disc,
                         float x, float y, float w, float h,
                         uint8_t faction, PortraitArchetype archetype,
                         PortraitMood mood, float pulse_t) {
    if (!renderer) return;
    SdlPortraitCtx pctx = { renderer, disc };
    PortraitDrawOps pops = {
        &pctx,
        sdl_pt_fill_poly,
        sdl_pt_fill_rect,
        sdl_pt_stroke_rect,
        sdl_pt_fill_circle
    };
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    portrait_draw_general(&pops, x, y, w, h, faction, archetype, mood, pulse_t);
}
