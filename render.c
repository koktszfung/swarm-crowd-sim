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

    return camera;
}

void camera_destroy(Camera* camera) {
    if (!camera) return;
    
    free(camera);
}

GlyphAtlas* glyphatlas_create(SDL_Renderer* renderer, TTF_Font* font, uint16_t first, uint16_t last) {
    GlyphAtlas* glyphatlas = calloc(1, sizeof(*glyphatlas));
    if (!glyphatlas) {
        fprintf(stderr, "Failed to allocate memory for GlyphAtlas\n");
        return NULL;
    }

    glyphatlas->rects = malloc(sizeof(*glyphatlas->rects) * (last - first + 1));
    if (!glyphatlas->rects) {
        fprintf(stderr, "Failed to allocate memory for GlyphAtlas->rects\n");
        glyphatlas_destroy(glyphatlas);
        return NULL;
    }

    glyphatlas->first = first;
    glyphatlas->last = last;
    glyphatlas->glyph_height = TTF_FontHeight(font);          // max glyph height
    glyphatlas->glyph_width  = glyphatlas->glyph_height / 3;  // monospace
    
    // Simple packing: one row, glyphs side-by-side
    int total_width = 0;
    for (uint16_t c = first; c <= last; ++c) {
        if (!TTF_GlyphIsProvided(font, c)) continue;
        int xmin, xmax, ymin, ymax, advance;
        TTF_GlyphMetrics(font, c, &xmin, &xmax, &ymin, &ymax, &advance);
        total_width += advance;
    }
    glyphatlas->total_height = glyphatlas->glyph_height;
    glyphatlas->total_width = total_width;

    // Create target surface for the whole texture
    SDL_Surface* surf = SDL_CreateRGBSurfaceWithFormat(
        0, total_width, glyphatlas->glyph_height,
        32, SDL_PIXELFORMAT_RGBA32
    );
    if (!surf) {
        fprintf(stderr, "Failed to create GlyphAtlas surface: %s\n", SDL_GetError());
        glyphatlas_destroy(glyphatlas);
        return NULL;
    }
    SDL_SetSurfaceBlendMode(surf, SDL_BLENDMODE_NONE);
    SDL_FillRect(surf, NULL, 0x00000000);  // transparent black

    int x = 0;
    SDL_Color white = {255,255,255,255};
    for (uint16_t c = first; c <= last; ++c) {
        if (!TTF_GlyphIsProvided(font, c)) {
            glyphatlas->rects[c - first].w = glyphatlas->glyph_width;  // space for missing chars
            glyphatlas->rects[c - first].h = 0;
            continue;
        }

        SDL_Surface* glyph_surf = TTF_RenderGlyph_Solid(font, c, white);
        if (glyph_surf) {
            SDL_Rect dst = {x, 0, glyph_surf->w, glyph_surf->h};
            SDL_BlitSurface(glyph_surf, NULL, surf, &dst);

            glyphatlas->rects[c - first] = (SDL_Rect){x, 0, glyph_surf->w, glyph_surf->h};
            x += glyph_surf->w;

            SDL_FreeSurface(glyph_surf);
        }
    }

    // Upload to GPU once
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

void render_text(SDL_Renderer* renderer, Camera* camera, GlyphAtlas* glyphatlas, const char* text, int x, int y) {
    int pen_x = x;

    while (*text) {
        unsigned char c = *text++;

        if (c == ' ') {
            pen_x += glyphatlas->glyph_width;
            continue;
        }

        SDL_Rect src = glyphatlas->rects[c - glyphatlas->first];
        if (src.h == 0) continue;

        SDL_Rect dst = {pen_x - camera->x, y - camera->y, src.w, src.h};
        dst.x = (dst.x - WIN_WIDTH/2) *camera->scale + WIN_WIDTH/2;
        dst.y = (dst.y - WIN_HEIGHT/2)*camera->scale + WIN_HEIGHT/2;
        dst.w *= camera->scale;
        dst.h *= camera->scale;
        SDL_RenderCopy(renderer, glyphatlas->texture, &src, &dst);

        pen_x += src.w;  // monospace
    }
}

void render_text_colored(SDL_Renderer* renderer, Camera* camera, GlyphAtlas* glyphatlas, const char* text, int x, int y,
                         uint8_t r, uint8_t g, uint8_t b) {
    SDL_SetTextureColorMod(glyphatlas->texture, r, g, b);
    render_text(renderer, camera, glyphatlas, text, x, y);
    SDL_SetTextureColorMod(glyphatlas->texture, 255, 255, 255);
}

void set_pixel(SDL_Surface *surface, int x, int y, uint32_t color) {
    *(uint32_t *)((uint8_t *)surface->pixels + y * surface->pitch + x * surface->format->BytesPerPixel) = color;
}

void set_circle(SDL_Surface *surface, int diameter, int i, int j, uint32_t color) {
    if (SDL_MUSTLOCK(surface)) SDL_LockSurface(surface);
    
    float radius = ((float)diameter - 1)/2;
    float x = (diameter % 2 == 0)? 0.5 : 0;
    float y = radius;
    float cx = j + radius;
    float cy = i + radius;
    float p = (diameter % 2 == 0)? 1.5 - radius : 1.25 - radius;

    while (x <= y) {
        set_pixel(surface, cx + x, cy + y, color);
        set_pixel(surface, cx + x, cy - y, color);
        set_pixel(surface, cx - x, cy + y, color);
        set_pixel(surface, cx - x, cy - y, color);
        set_pixel(surface, cx + y, cy + x, color);
        set_pixel(surface, cx + y, cy - x, color);
        set_pixel(surface, cx - y, cy + x, color);
        set_pixel(surface, cx - y, cy - x, color);
        if (p < 0) {
            p += 2*x + 3;
        } else {
            p += 2*(x - y) + 5;
            y--;
        }
        x++;
    }

    if (SDL_MUSTLOCK(surface)) SDL_UnlockSurface(surface);
}

static size_t circle_index(const CircleAtlas *atlas, float radius, float scale) {
    int idx = (int)roundf(radius * 2.0f * scale) - 1;
    if (idx < (int)atlas->idx_min) idx = (int)atlas->idx_min;
    if (idx > (int)atlas->idx_max) idx = (int)atlas->idx_max;
    return (size_t)idx;
}

CircleAtlas* circleatlas_create(SDL_Renderer* renderer, size_t idxmax) {
    CircleAtlas* circleatlas = calloc(1, sizeof(*circleatlas));
    if (!circleatlas) {
        fprintf(stderr, "Failed to allocate memory for CircleAtlas\n");
        return NULL;
    }
    circleatlas->rects = malloc(sizeof(*circleatlas->rects) * idxmax);
    if (!circleatlas->rects) {
        fprintf(stderr, "Failed to allocate memory for CircleAtlas->rects\n");
        circleatlas_destroy(circleatlas);
        return NULL;
    }

    // Two-row packing: first row small to big, second row big to small
    size_t idxmin = 3;
    size_t idxswitch = ceil((-1 + sqrt((1+idxmin)*(1+idxmin)/4 + 2*idxmax*(idxmax + 1)))/2);  // when top width = bottom width
    circleatlas->total_height = 2*idxswitch + 1;
    circleatlas->total_width = (idxmin + idxswitch)*(idxswitch - idxmin + 1)/2;

    SDL_RendererInfo info;
    SDL_GetRendererInfo(renderer, &info);
    if (circleatlas->total_width > info.max_texture_width || circleatlas->total_height > info.max_texture_height) {
        fprintf(stderr, "CircleAtlas texture size (%d x %d) exceeds maximum allowed (%d x %d)\n",
            circleatlas->total_width, circleatlas->total_height,
            info.max_texture_width, info.max_texture_height);
        circleatlas_destroy(circleatlas);
        return NULL;
    }
    circleatlas->idx_min = idxmin - 1;
    circleatlas->idx_max = idxmax - 1;

    // Create target surface for the whole texture
    SDL_Surface* surf = SDL_CreateRGBSurfaceWithFormat(
        0, circleatlas->total_width, circleatlas->total_height,
        32, SDL_PIXELFORMAT_RGBA32
    );
    if (!surf) {
        fprintf(stderr, "Failed to create CircleAtlas surface: %s\n", SDL_GetError());
        circleatlas_destroy(circleatlas);
        return NULL;
    }
    SDL_SetSurfaceBlendMode(surf, SDL_BLENDMODE_NONE);
    SDL_FillRect(surf, NULL, SDL_MapRGBA(surf->format, 0, 0, 0, 0));  // transparent black

    // Render circles
    uint32_t white = SDL_MapRGBA(surf->format, 255, 255, 255, 255);
    //   First row
    for (size_t idx = idxmin - 1; idx < idxswitch; idx++) {
        size_t imin = 0;
        size_t jmin = (idxmin + idx)*(idx - idxmin + 1)/2;
        circleatlas->rects[idx] = (SDL_Rect){jmin, imin, idx+1, idx+1};
        set_circle(surf, idx-1, imin+1, jmin+1, white);
    }
    //   Second row
    for (size_t idx = idxswitch; idx < idxmax; idx++) {
        size_t imin = 2*idxswitch - idx;
        size_t jmin = circleatlas->total_width-1 - (idxswitch+1 + idx)*(idx - idxswitch)/2 - idx;
        circleatlas->rects[idx] = (SDL_Rect){jmin, imin, idx+1, idx+1};
        set_circle(surf, idx-1, imin+1, jmin+1, white);
    }

    // Upload to GPU once
    circleatlas->texture = SDL_CreateTextureFromSurface(renderer, surf);
    SDL_FreeSurface(surf);
    if (!circleatlas->texture) {
        fprintf(stderr, "Failed to create CircleAtlas texture: %s\n", SDL_GetError());
        circleatlas_destroy(circleatlas);
        return NULL;
    }
    SDL_SetTextureBlendMode(circleatlas->texture, SDL_BLENDMODE_BLEND);

    return circleatlas;
}

void circleatlas_destroy(CircleAtlas* circleatlas) {
    if (!circleatlas) return;

    SDL_DestroyTexture(circleatlas->texture);
    free(circleatlas->rects);
    
    free(circleatlas);
}

void render_circle(SDL_Renderer* renderer, Camera* camera, CircleAtlas* circleatlas, float radius, int x, int y) {
    size_t circle_idx = circle_index(circleatlas, radius, camera->scale);
    SDL_Rect src = circleatlas->rects[circle_idx];
    SDL_Rect dst = {
        (x - camera->x - WIN_WIDTH/2)  * camera->scale + WIN_WIDTH/2  - src.w/2,
        (y - camera->y - WIN_HEIGHT/2) * camera->scale + WIN_HEIGHT/2 - src.h/2,
        src.w,
        src.h
    };
    SDL_RenderCopy(renderer, circleatlas->texture, &src, &dst);
}

void render_circle_float(SDL_Renderer* renderer, Camera* camera, CircleAtlas* circleatlas, float radius, float x, float y) {
    size_t circle_idx = circle_index(circleatlas, radius, camera->scale);
    SDL_Rect src = circleatlas->rects[circle_idx];
    SDL_FRect dst = {
        (x - camera->x - (float)(WIN_WIDTH)/2.0f)  * camera->scale + (float)(WIN_WIDTH)/2.0f  - (float)(src.w)/2.0f,
        (y - camera->y - (float)(WIN_HEIGHT)/2.0f) * camera->scale + (float)(WIN_HEIGHT)/2.0f - (float)(src.h)/2.0f,
        src.w,
        src.h
    };
    SDL_RenderCopyF(renderer, circleatlas->texture, &src, &dst);
}

void render_circle_float_colored(SDL_Renderer* renderer, Camera* camera, CircleAtlas* circleatlas, float radius, float x, float y,
                           uint8_t r, uint8_t g, uint8_t b) {
    SDL_SetTextureColorMod(circleatlas->texture, r, g, b);
    render_circle_float(renderer, camera, circleatlas, radius, x, y);
    SDL_SetTextureColorMod(circleatlas->texture, 255, 255, 255);
}

SDL_Texture *disc_texture_create(SDL_Renderer *renderer) {
    const int n = 32;
    SDL_Surface *surf = SDL_CreateRGBSurfaceWithFormat(0, n, n, 32, SDL_PIXELFORMAT_RGBA32);
    if (!surf) return NULL;
    SDL_FillRect(surf, NULL, SDL_MapRGBA(surf->format, 0, 0, 0, 0));
    SDL_LockSurface(surf);
    uint8_t *px = surf->pixels;
    float c = (n - 1) * 0.5f;
    float rad = c - 0.25f;
    for (int y = 0; y < n; ++y) {
        for (int x = 0; x < n; ++x) {
            float dx = (float)x - c;
            float dy = (float)y - c;
            float d = sqrtf(dx * dx + dy * dy);
            float a = rad + 0.8f - d;
            if (a < 0.0f) a = 0.0f;
            if (a > 1.0f) a = 1.0f;
            uint8_t *p = px + ((size_t)y * (size_t)surf->pitch) + (size_t)x * 4u;
            p[0] = 255;
            p[1] = 255;
            p[2] = 255;
            p[3] = (uint8_t)(a * 255.0f);
        }
    }
    SDL_UnlockSurface(surf);
    SDL_Texture *tex = SDL_CreateTextureFromSurface(renderer, surf);
    SDL_FreeSurface(surf);
    if (tex) SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    return tex;
}

void render_discs_batch(SDL_Renderer *renderer, const Camera *camera, SDL_Texture *disc,
                        const Swarm *swarm, const uint8_t *rgb, int headings) {
    if (!renderer || !camera || !disc || !swarm || swarm->count == 0) return;
    size_t n = swarm->count;
    static SDL_Vertex *verts;
    static int *idxs;
    static size_t cap;
    if (cap < n) {
        SDL_Vertex *nv = realloc(verts, sizeof(SDL_Vertex) * n * 8u);
        int *ni = realloc(idxs, sizeof(int) * n * 12u);
        if (!nv || !ni) {
            free(nv);
            free(ni);
            return;
        }
        verts = nv;
        idxs = ni;
        cap = n;
    }
    float ox = camera->x + (float)WIN_WIDTH * 0.5f;
    float oy = camera->y + (float)WIN_HEIGHT * 0.5f;
    float sc = camera->scale;
    float hx = (float)WIN_WIDTH * 0.5f;
    float hy = (float)WIN_HEIGHT * 0.5f;
    size_t vcount = 0;
    size_t icount = 0;
    for (size_t i = 0; i < n; ++i) {
        float r = swarm->r[i] * sc;
        float sx = (swarm->x[i] - ox) * sc + hx;
        float sy = (swarm->y[i] - oy) * sc + hy;
        uint8_t cr = 43, cg = 58, cb = 103, ca = 255;
        if (rgb) {
            cr = rgb[i * 3u];
            cg = rgb[i * 3u + 1u];
            cb = rgb[i * 3u + 2u];
        }
        SDL_Color col = {cr, cg, cb, ca};
        int base = (int)vcount;
        verts[vcount++] = (SDL_Vertex){{sx - r, sy - r}, col, {0.0f, 0.0f}};
        verts[vcount++] = (SDL_Vertex){{sx + r, sy - r}, col, {1.0f, 0.0f}};
        verts[vcount++] = (SDL_Vertex){{sx + r, sy + r}, col, {1.0f, 1.0f}};
        verts[vcount++] = (SDL_Vertex){{sx - r, sy + r}, col, {0.0f, 1.0f}};
        idxs[icount++] = base;
        idxs[icount++] = base + 1;
        idxs[icount++] = base + 2;
        idxs[icount++] = base;
        idxs[icount++] = base + 2;
        idxs[icount++] = base + 3;
    }
    SDL_RenderGeometry(renderer, disc, verts, (int)vcount, idxs, (int)icount);
    if (!headings) return;
    vcount = 0;
    icount = 0;
    for (size_t i = 0; i < n; ++i) {
        float vx = swarm->vx[i];
        float vy = swarm->vy[i];
        float sp = sqrtf(vx * vx + vy * vy);
        if (sp < 2.0f) continue;
        float nx = vx / sp;
        float ny = vy / sp;
        float sx = (swarm->x[i] - ox) * sc + hx;
        float sy = (swarm->y[i] - oy) * sc + hy;
        float len = (swarm->r[i] + 4.0f) * sc;
        float px = -ny * 1.1f * sc;
        float py = nx * 1.1f * sc;
        float x0 = sx + nx * swarm->r[i] * 0.3f * sc;
        float y0 = sy + ny * swarm->r[i] * 0.3f * sc;
        float x1 = sx + nx * len;
        float y1 = sy + ny * len;
        uint8_t cr = 43, cg = 58, cb = 103;
        if (rgb) {
            cr = rgb[i * 3u];
            cg = rgb[i * 3u + 1u];
            cb = rgb[i * 3u + 2u];
        }
        SDL_Color col = {cr, cg, cb, 255};
        int base = (int)vcount;
        verts[vcount++] = (SDL_Vertex){{x0 - px, y0 - py}, col, {0, 0}};
        verts[vcount++] = (SDL_Vertex){{x0 + px, y0 + py}, col, {0, 0}};
        verts[vcount++] = (SDL_Vertex){{x1 + px, y1 + py}, col, {0, 0}};
        verts[vcount++] = (SDL_Vertex){{x1 - px, y1 - py}, col, {0, 0}};
        idxs[icount++] = base;
        idxs[icount++] = base + 1;
        idxs[icount++] = base + 2;
        idxs[icount++] = base;
        idxs[icount++] = base + 2;
        idxs[icount++] = base + 3;
    }
    if (vcount > 0) SDL_RenderGeometry(renderer, NULL, verts, (int)vcount, idxs, (int)icount);
}

void render_hashcell(SDL_Renderer* renderer, Camera* camera, float cell_dim, int32_t cx, int32_t cy) {
    SDL_Rect r = {
        (cx * cell_dim - camera->x - WIN_WIDTH/2)  * camera->scale + WIN_WIDTH/2  - cell_dim/2 * camera->scale,
        (cy * cell_dim - camera->y - WIN_HEIGHT/2) * camera->scale + WIN_HEIGHT/2 - cell_dim/2 * camera->scale,
        cell_dim * camera->scale,
        cell_dim * camera->scale
    };
    SDL_RenderDrawRect(renderer, &r);
}

void render_segment(SDL_Renderer* renderer, Camera* camera, float x1, float y1, float x2, float y2) {
    float sx1 = (x1 - camera->x - (float)WIN_WIDTH / 2.0f) * camera->scale + (float)WIN_WIDTH / 2.0f;
    float sy1 = (y1 - camera->y - (float)WIN_HEIGHT / 2.0f) * camera->scale + (float)WIN_HEIGHT / 2.0f;
    float sx2 = (x2 - camera->x - (float)WIN_WIDTH / 2.0f) * camera->scale + (float)WIN_WIDTH / 2.0f;
    float sy2 = (y2 - camera->y - (float)WIN_HEIGHT / 2.0f) * camera->scale + (float)WIN_HEIGHT / 2.0f;
    SDL_RenderDrawLineF(renderer, sx1, sy1, sx2, sy2);
}

typedef struct {
    SDL_Renderer *renderer;
    const Camera *camera;
    SDL_Texture *disc;
    SDL_Texture **bg_tex;
} SdlDrawCtx;

static inline float sdl_sx(const Camera *cam, float wx) {
    return (wx - cam->x - (float)WIN_WIDTH * 0.5f) * cam->scale + (float)WIN_WIDTH * 0.5f;
}

static inline float sdl_sy(const Camera *cam, float wy) {
    return (wy - cam->y - (float)WIN_HEIGHT * 0.5f) * cam->scale + (float)WIN_HEIGHT * 0.5f;
}

static void sdl_fill_bg(void *v, uint8_t r, uint8_t g, uint8_t b) {
    SdlDrawCtx *c = (SdlDrawCtx *)v;
    SDL_SetRenderDrawColor(c->renderer, r, g, b, 255);
    SDL_RenderClear(c->renderer);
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
}

static void sdl_disk(void *v, float x, float y, float r, uint8_t R, uint8_t G, uint8_t B) {
    SdlDrawCtx *c = (SdlDrawCtx *)v;
    if (!c->disc || r <= 0.05f) return;
    float sx = sdl_sx(c->camera, x);
    float sy = sdl_sy(c->camera, y);
    float sr = r * c->camera->scale;
    if (sx + sr < 0.0f || sx - sr > (float)WIN_WIDTH || sy + sr < 0.0f || sy - sr > (float)WIN_HEIGHT) return;
    SDL_SetTextureColorMod(c->disc, R, G, B);
    SDL_FRect dst = { sx - sr, sy - sr, sr * 2.0f, sr * 2.0f };
    SDL_RenderCopyF(c->renderer, c->disc, NULL, &dst);
}

static void sdl_thick_line(void *v, float x0, float y0, float x1, float y1, float thick,
                           uint8_t R, uint8_t G, uint8_t B) {
    SdlDrawCtx *c = (SdlDrawCtx *)v;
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
    SDL_Color col = { R, G, B, 255 };
    SDL_Vertex verts[4] = {
        { { sx0 - px, sy0 - py }, col, { 0, 0 } },
        { { sx0 + px, sy0 + py }, col, { 0, 0 } },
        { { sx1 + px, sy1 + py }, col, { 0, 0 } },
        { { sx1 - px, sy1 - py }, col, { 0, 0 } }
    };
    static const int idxs[6] = { 0, 1, 2, 0, 2, 3 };
    SDL_RenderGeometry(c->renderer, NULL, verts, 4, idxs, 6);
}

static void sdl_ring_arc(void *v, float x, float y, float rad, float frac, float thick,
                         uint8_t R, uint8_t G, uint8_t B) {
    if (frac <= 0.0f) return;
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
        sdl_thick_line(v, px, py, nx, ny, thick, R, G, B);
        px = nx;
        py = ny;
    }
}

void render_world_sdl(SDL_Renderer *renderer, const Camera *camera, SDL_Texture *disc,
                      SDL_Texture **bg_tex, World *world, const Scenario *scenario,
                      int colour_mode, int crowd_scene) {
    SdlDrawCtx ctx = { renderer, camera, disc, bg_tex };
    DrawOps ops = { &ctx, sdl_fill_bg, sdl_blit_rgb, sdl_disk, sdl_thick_line, sdl_ring_arc };
    scene_draw_world(&ops, world, scenario, colour_mode, crowd_scene);
    if (disc) SDL_SetTextureColorMod(disc, 255, 255, 255);
}
