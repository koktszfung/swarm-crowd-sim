#include "scenario.h"
#include "scene_draw.h"
#include "portrait_draw.h"

#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static TTF_Font *serif_font;
static TTF_Font *sans_font;
static TTF_Font *tiny_font;
static int style_ready;

static void style_init(void) {
    if (style_ready) return;
    style_ready = 1;
    if (SDL_WasInit(SDL_INIT_VIDEO) == 0) {
        SDL_SetHint(SDL_HINT_VIDEODRIVER, "dummy");
        SDL_Init(SDL_INIT_VIDEO);
    }
    if (TTF_WasInit() == 0) TTF_Init();
    const char *serif[] = {
        "/usr/share/fonts/truetype/liberation/LiberationSerif-Regular.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSerif.ttf",
        "C:\\Windows\\Fonts\\times.ttf",
        "C:\\Windows\\Fonts\\times.ttf",
    };
    const char *sans[] = {
        "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "C:\\Windows\\Fonts\\arial.ttf",
    };
    for (size_t i = 0; i < sizeof(serif) / sizeof(serif[0]) && !serif_font; ++i)
        serif_font = TTF_OpenFont(serif[i], 22);
    for (size_t i = 0; i < sizeof(sans) / sizeof(sans[0]) && !sans_font; ++i)
        sans_font = TTF_OpenFont(sans[i], 15);
    for (size_t i = 0; i < sizeof(sans) / sizeof(sans[0]) && !tiny_font; ++i)
        tiny_font = TTF_OpenFont(sans[i], 11);
}

static inline void blend(uint8_t *rgb, int w, int h, int x, int y,
                         uint8_t r, uint8_t g, uint8_t b, float a) {
    scene_rgb_blend(rgb, w, h, x, y, r, g, b, a);
}

static void fill(uint8_t *rgb, int w, int h, uint8_t r, uint8_t g, uint8_t b) {
    for (int i = 0; i < w * h; ++i) {
        rgb[(size_t)i * 3u] = r;
        rgb[(size_t)i * 3u + 1u] = g;
        rgb[(size_t)i * 3u + 2u] = b;
    }
}

static void disk_a(uint8_t *rgb, int w, int h, float cx, float cy, float radius,
                   uint8_t r, uint8_t g, uint8_t b, float alpha) {
    if (alpha <= 0.0f || radius <= 0.05f) return;
    int x0 = (int)floorf(cx - radius - 1.0f);
    int x1 = (int)ceilf(cx + radius + 1.0f);
    int y0 = (int)floorf(cy - radius - 1.0f);
    int y1 = (int)ceilf(cy + radius + 1.0f);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= w) x1 = w - 1;
    if (y1 >= h) y1 = h - 1;
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            float dx = (float)x + 0.5f - cx;
            float dy = (float)y + 0.5f - cy;
            float d = sqrtf(dx * dx + dy * dy);
            float a = radius + 0.6f - d;
            if (a > 1.0f) a = 1.0f;
            if (a > 0.0f) blend(rgb, w, h, x, y, r, g, b, a * alpha);
        }
    }
}

static void disk(uint8_t *rgb, int w, int h, float cx, float cy, float radius,
                 uint8_t r, uint8_t g, uint8_t b) {
    disk_a(rgb, w, h, cx, cy, radius, r, g, b, 1.0f);
}

static void thick_line_a(uint8_t *rgb, int w, int h, float x0, float y0, float x1, float y1,
                         float width, uint8_t r, uint8_t g, uint8_t b, float alpha) {
    if (alpha <= 0.0f) return;
    float dx = x1 - x0;
    float dy = y1 - y0;
    float len = sqrtf(dx * dx + dy * dy);
    if (alpha >= 0.99f) {
        int steps = (int)(len) + 1;
        if (steps < 1) steps = 1;
        float rad = width * 0.5f;
        for (int i = 0; i <= steps; ++i) {
            float t = (float)i / (float)steps;
            disk_a(rgb, w, h, x0 + dx * t, y0 + dy * t, rad, r, g, b, 1.0f);
        }
        return;
    }
    /* Exact capsule SDF for translucent lines so overlapping stamps do not double-alpha */
    float rad = fmaxf(0.5f, width * 0.5f);
    int bx0 = (int)floorf((x0 < x1 ? x0 : x1) - rad - 1.0f);
    int bx1 = (int)ceilf((x0 > x1 ? x0 : x1) + rad + 1.0f);
    int by0 = (int)floorf((y0 < y1 ? y0 : y1) - rad - 1.0f);
    int by1 = (int)ceilf((y0 > y1 ? y0 : y1) + rad + 1.0f);
    if (bx0 < 0) bx0 = 0;
    if (by0 < 0) by0 = 0;
    if (bx1 >= w) bx1 = w - 1;
    if (by1 >= h) by1 = h - 1;
    float len2 = dx * dx + dy * dy;
    for (int y = by0; y <= by1; ++y) {
        float py = (float)y + 0.5f;
        for (int x = bx0; x <= bx1; ++x) {
            float px = (float)x + 0.5f;
            float t = (len2 > 1e-6f) ? (((px - x0) * dx + (py - y0) * dy) / len2) : 0.0f;
            if (t < 0.0f) t = 0.0f;
            else if (t > 1.0f) t = 1.0f;
            float cx = x0 + dx * t;
            float cy = y0 + dy * t;
            float d = sqrtf((px - cx) * (px - cx) + (py - cy) * (py - cy));
            float cov = rad + 0.55f - d;
            if (cov > 1.0f) cov = 1.0f;
            if (cov > 0.0f) blend(rgb, w, h, x, y, r, g, b, cov * alpha);
        }
    }
}

static void thick_line(uint8_t *rgb, int w, int h, float x0, float y0, float x1, float y1,
                       float width, uint8_t r, uint8_t g, uint8_t b) {
    thick_line_a(rgb, w, h, x0, y0, x1, y1, width, r, g, b, 1.0f);
}

static void ring_arc_a(uint8_t *rgb, int w, int h, float cx, float cy, float radius, float frac,
                       float thick, uint8_t r, uint8_t g, uint8_t b, float alpha) {
    if (frac <= 0.0f || alpha <= 0.0f) return;
    if (frac > 1.0f) frac = 1.0f;
    int segs = (int)(36.0f * frac);
    if (segs < 4) segs = 4;
    float a0 = -1.5707963f; /* 12 o'clock */
    float span = 6.2831853f * frac;
    for (int s = 0; s < segs; ++s) {
        float t0 = a0 + span * ((float)s / (float)segs);
        float t1 = a0 + span * ((float)(s + 1) / (float)segs);
        thick_line_a(rgb, w, h,
                     cx + cosf(t0) * radius, cy + sinf(t0) * radius,
                     cx + cosf(t1) * radius, cy + sinf(t1) * radius,
                     thick, r, g, b, alpha);
    }
}

static void ring_arc(uint8_t *rgb, int w, int h, float cx, float cy, float radius, float frac,
                     float thick, uint8_t r, uint8_t g, uint8_t b) {
    ring_arc_a(rgb, w, h, cx, cy, radius, frac, thick, r, g, b, 1.0f);
}

static int point_in_poly(float sx, float sy, const float *xs, const float *ys, int n) {
    int inside = 0;
    for (int i = 0, j = n - 1; i < n; j = i++) {
        float yi = ys[i], yj = ys[j];
        if ((yi > sy) != (yj > sy)) {
            float xint = xs[i] + (sy - yi) * (xs[j] - xs[i]) / (yj - yi);
            if (sx < xint) inside = !inside;
        }
    }
    return inside;
}

static void poly_a(uint8_t *rgb, int w, int h, const float *xs, const float *ys, int n,
                   uint8_t r, uint8_t g, uint8_t b, float alpha) {
    if (!xs || !ys || n < 3 || alpha <= 0.0f) return;
    float min_x = xs[0], max_x = xs[0], min_y = ys[0], max_y = ys[0];
    for (int i = 1; i < n; ++i) {
        if (xs[i] < min_x) min_x = xs[i];
        if (xs[i] > max_x) max_x = xs[i];
        if (ys[i] < min_y) min_y = ys[i];
        if (ys[i] > max_y) max_y = ys[i];
    }
    int x0 = (int)floorf(min_x);
    int x1 = (int)ceilf(max_x);
    int y0 = (int)floorf(min_y);
    int y1 = (int)ceilf(max_y);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= w) x1 = w - 1;
    if (y1 >= h) y1 = h - 1;
    static const float off[2] = { 0.25f, 0.75f };
    for (int py = y0; py <= y1; ++py) {
        for (int px = x0; px <= x1; ++px) {
            int hits = 0;
            for (int sy = 0; sy < 2; ++sy) {
                for (int sx = 0; sx < 2; ++sx) {
                    if (point_in_poly((float)px + off[sx], (float)py + off[sy], xs, ys, n)) hits++;
                }
            }
            if (hits > 0) {
                blend(rgb, w, h, px, py, r, g, b, (float)hits * 0.25f * alpha);
            }
        }
    }
}

static void fill_rect_a(uint8_t *rgb, int w, int h, float rx, float ry, float rw, float rh,
                        uint8_t r, uint8_t g, uint8_t b, float alpha) {
    if (rw <= 0.0f || rh <= 0.0f || alpha <= 0.0f) return;
    float xs[4] = { rx, rx + rw, rx + rw, rx };
    float ys[4] = { ry, ry, ry + rh, ry + rh };
    poly_a(rgb, w, h, xs, ys, 4, r, g, b, alpha);
}

static void rounded_fill(uint8_t *rgb, int w, int h, int x, int y, int bw, int bh, int rad,
                         uint8_t r, uint8_t g, uint8_t b) {
    for (int iy = 0; iy < bh; ++iy) {
        for (int ix = 0; ix < bw; ++ix) {
            float cx = 0.0f, cy = 0.0f;
            int corner = 0;
            if (ix < rad && iy < rad) { cx = (float)rad; cy = (float)rad; corner = 1; }
            else if (ix >= bw - rad && iy < rad) { cx = (float)(bw - rad); cy = (float)rad; corner = 1; }
            else if (ix < rad && iy >= bh - rad) { cx = (float)rad; cy = (float)(bh - rad); corner = 1; }
            else if (ix >= bw - rad && iy >= bh - rad) { cx = (float)(bw - rad); cy = (float)(bh - rad); corner = 1; }
            if (corner) {
                float dx = (float)ix + 0.5f - cx;
                float dy = (float)iy + 0.5f - cy;
                float d = sqrtf(dx * dx + dy * dy);
                float a = (float)rad + 0.4f - d;
                if (a > 1.0f) a = 1.0f;
                if (a > 0.0f) blend(rgb, w, h, x + ix, y + iy, r, g, b, a);
            } else {
                blend(rgb, w, h, x + ix, y + iy, r, g, b, 1.0f);
            }
        }
    }
}

static void blit_text(uint8_t *rgb, int w, int h, TTF_Font *font, const char *text,
                      int x, int y, SDL_Color color) {
    if (!font || !text || !text[0]) return;
    SDL_Surface *surf = TTF_RenderUTF8_Blended(font, text, color);
    if (!surf) return;
    SDL_LockSurface(surf);
    int bpp = surf->format->BytesPerPixel;
    for (int iy = 0; iy < surf->h; ++iy) {
        uint8_t *row = (uint8_t *)surf->pixels + (size_t)iy * (size_t)surf->pitch;
        for (int ix = 0; ix < surf->w; ++ix) {
            uint32_t pix = 0;
            memcpy(&pix, row + (size_t)ix * (size_t)bpp, (size_t)bpp);
            uint8_t pr, pg, pb, pa;
            SDL_GetRGBA(pix, surf->format, &pr, &pg, &pb, &pa);
            if (pa) blend(rgb, w, h, x + ix, y + iy, pr, pg, pb, pa / 255.0f);
        }
    }
    SDL_UnlockSurface(surf);
    SDL_FreeSurface(surf);
}

static void sparkline(uint8_t *rgb, int w, int h, int x, int y, int bw, int bh,
                      const float *v, int n) {
    if (n < 2) return;
    float lo = v[0], hi = v[0];
    for (int i = 1; i < n; ++i) {
        if (v[i] < lo) lo = v[i];
        if (v[i] > hi) hi = v[i];
    }
    float span = hi - lo;
    if (span < 1.0e-3f) span = 1.0f;
    for (int i = 1; i < n; ++i) {
        float x0 = (float)x + (float)(i - 1) / (float)(n - 1) * (float)bw;
        float x1 = (float)x + (float)i / (float)(n - 1) * (float)bw;
        float y0 = (float)(y + bh) - (v[i - 1] - lo) / span * (float)bh;
        float y1 = (float)(y + bh) - (v[i] - lo) / span * (float)bh;
        thick_line(rgb, w, h, x0, y0, x1, y1, 1.6f, 43, 58, 103);
    }
}

typedef struct {
    uint8_t *rgb;
    int w, h;
} PpmCtx;

static void ppm_fill_bg(void *v, uint8_t r, uint8_t g, uint8_t b) {
    PpmCtx *c = (PpmCtx *)v;
    fill(c->rgb, c->w, c->h, r, g, b);
}

static void ppm_blit_rgb(void *v, const uint8_t *src, int w, int h) {
    PpmCtx *c = (PpmCtx *)v;
    if (src && w == c->w && h == c->h) {
        memcpy(c->rgb, src, (size_t)w * (size_t)h * 3u);
    }
}

static void ppm_disk(void *v, float x, float y, float r, uint8_t R, uint8_t G, uint8_t B) {
    PpmCtx *c = (PpmCtx *)v;
    disk(c->rgb, c->w, c->h, x, y, r, R, G, B);
}

static void ppm_thick_line(void *v, float x0, float y0, float x1, float y1, float thick,
                           uint8_t R, uint8_t G, uint8_t B) {
    PpmCtx *c = (PpmCtx *)v;
    thick_line(c->rgb, c->w, c->h, x0, y0, x1, y1, thick, R, G, B);
}

static void ppm_ring_arc(void *v, float x, float y, float rad, float frac, float thick,
                         uint8_t R, uint8_t G, uint8_t B) {
    PpmCtx *c = (PpmCtx *)v;
    ring_arc(c->rgb, c->w, c->h, x, y, rad, frac, thick, R, G, B);
}

static void ppm_disk_a(void *v, float x, float y, float r,
                       uint8_t R, uint8_t G, uint8_t B, uint8_t A) {
    PpmCtx *c = (PpmCtx *)v;
    disk_a(c->rgb, c->w, c->h, x, y, r, R, G, B, (float)A * (1.0f / 255.0f));
}

static void ppm_thick_line_a(void *v, float x0, float y0, float x1, float y1, float thick,
                             uint8_t R, uint8_t G, uint8_t B, uint8_t A) {
    PpmCtx *c = (PpmCtx *)v;
    thick_line_a(c->rgb, c->w, c->h, x0, y0, x1, y1, thick, R, G, B, (float)A * (1.0f / 255.0f));
}

static void ppm_ring_arc_a(void *v, float x, float y, float rad, float frac, float thick,
                           uint8_t R, uint8_t G, uint8_t B, uint8_t A) {
    PpmCtx *c = (PpmCtx *)v;
    ring_arc_a(c->rgb, c->w, c->h, x, y, rad, frac, thick, R, G, B, (float)A * (1.0f / 255.0f));
}

static void ppm_poly_a(void *v, const float *xs, const float *ys, int n,
                       uint8_t R, uint8_t G, uint8_t B, uint8_t A) {
    PpmCtx *c = (PpmCtx *)v;
    poly_a(c->rgb, c->w, c->h, xs, ys, n, R, G, B, (float)A * (1.0f / 255.0f));
}

/* Phase V4: Software PPM PortraitDrawOps adapter */
static void ppm_pt_fill_poly(void *v, const float *xs, const float *ys, int n,
                             uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    PpmCtx *c = (PpmCtx *)v;
    poly_a(c->rgb, c->w, c->h, xs, ys, n, r, g, b, (float)a * (1.0f / 255.0f));
}

static void ppm_pt_fill_rect(void *v, float x, float y, float w, float h,
                             uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    PpmCtx *c = (PpmCtx *)v;
    fill_rect_a(c->rgb, c->w, c->h, x, y, w, h, r, g, b, (float)a * (1.0f / 255.0f));
}

static void ppm_pt_stroke_rect(void *v, float x, float y, float w, float h, float thick,
                               uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (w <= 0.0f || h <= 0.0f || thick <= 0.0f || a == 0) return;
    float t = thick;
    ppm_pt_fill_rect(v, x, y, w, t, r, g, b, a);
    ppm_pt_fill_rect(v, x, y + h - t, w, t, r, g, b, a);
    ppm_pt_fill_rect(v, x, y + t, t, fmaxf(0.0f, h - 2.0f * t), r, g, b, a);
    ppm_pt_fill_rect(v, x + w - t, y + t, t, fmaxf(0.0f, h - 2.0f * t), r, g, b, a);
}

static void ppm_pt_fill_circle(void *v, float cx, float cy, float rad,
                               uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    PpmCtx *c = (PpmCtx *)v;
    disk_a(c->rgb, c->w, c->h, cx, cy, rad, r, g, b, (float)a * (1.0f / 255.0f));
}

static const char *portrait_mood_tag(PortraitMood m) {
    if (m == PORTRAIT_MOOD_TRIUMPH) return "TRIUMPH";
    if (m == PORTRAIT_MOOD_ALARMED) return "ALARMED";
    return NULL;
}

static int frame_render_rgb(uint8_t *rgb, int w, int h, World *world, const Scenario *scenario, int step) {
    style_init();
    PpmCtx ctx = { rgb, w, h };
    DrawOps ops = {
        &ctx,
        ppm_fill_bg,
        ppm_blit_rgb,
        ppm_disk,
        ppm_thick_line,
        ppm_ring_arc,
        ppm_disk_a,
        ppm_thick_line_a,
        ppm_ring_arc_a,
        ppm_poly_a
    };
    scene_draw_world(&ops, world, scenario, 0);

    /* Sleek dark obsidian & antique-gold top war-room banner */
    fill_rect_a(rgb, w, h, 0.0f, 0.0f, (float)w, 50.0f, 12, 15, 22, 0.88f);
    fill_rect_a(rgb, w, h, 0.0f, 49.0f, (float)w, 1.5f, 186, 154, 92, 0.85f);

    int is_combat = world_combat_enabled(world);
    SceneHud hud;
    scenario_hud(scenario, &hud);

    if (serif_font) {
        SDL_Color gold_ivory = {244, 238, 224, 255};
        fill_rect_a(rgb, w, h, 14.0f, 10.0f, 3.0f, 22.0f, 224, 186, 106, 0.95f);
        blit_text(rgb, w, h, serif_font, hud.title, 24, 6, gold_ivory);
    }

    int ba = 0, br = 0, bd = 0, ra = 0, rr = 0, rd = 0;
    if (is_combat) {
        world_faction_stats(world, 1, &ba, &br, &bd);
        world_faction_stats(world, 2, &ra, &rr, &rd);
        if (sans_font) {
            char tbuf[112];
            snprintf(tbuf, sizeof(tbuf), "t = %.1fs   |   Fallen: %d / %d   |   Routing: %d / %d",
                     step * PHYSICS_DT, bd, rd, br, rr);
            SDL_Color muted = {176, 170, 156, 255};
            blit_text(rgb, w, h, tiny_font ? tiny_font : sans_font, tbuf, 24, 31, muted);

            char b_s[32], r_s[32];
            snprintf(b_s, sizeof(b_s), "BLUE %d", ba);
            snprintf(r_s, sizeof(r_s), "RED %d", ra);
            int bw = 0, rw = 0;
            TTF_SizeText(sans_font, b_s, &bw, NULL);
            TTF_SizeText(sans_font, r_s, &rw, NULL);
            SDL_Color c_blue = {126, 194, 255, 255};
            SDL_Color c_red  = {255, 128, 120, 255};
            SDL_Color c_vs   = {164, 152, 126, 255};
            int rx_pos = w - 18 - rw;
            int vs_pos = rx_pos - 26;
            int bx_pos = vs_pos - bw - 8;
            blit_text(rgb, w, h, sans_font, b_s, bx_pos, 14, c_blue);
            blit_text(rgb, w, h, tiny_font ? tiny_font : sans_font, "vs", vs_pos, 17, c_vs);
            blit_text(rgb, w, h, sans_font, r_s, rx_pos, 14, c_red);
        }

        /* Tug-of-war balance bar along bottom of top header */
        int tot = ba + br + ra + rr;
        if (tot > 0) {
            float fw = (float)w * (float)(ba + br) / (float)tot;
            fill_rect_a(rgb, w, h, 0.0f, 46.0f, fw, 3.0f, 74, 154, 248, 0.96f);
            fill_rect_a(rgb, w, h, fw, 46.0f, (float)w - fw, 3.0f, 224, 72, 68, 0.96f);
            fill_rect_a(rgb, w, h, (float)w * 0.5f - 1.0f, 44.0f, 2.0f, 6.0f, 248, 218, 134, 0.95f);
        }

        /* Studio Painted Chiaroscuro General Portraits */
        PortraitDrawOps pops = {
            &ctx, ppm_pt_fill_poly, ppm_pt_fill_rect, ppm_pt_stroke_rect, ppm_pt_fill_circle
        };
        float psize = 76.0f;
        float py = 60.0f;
        float bx = 14.0f;
        float rx = (float)w - 14.0f - psize;
        PortraitMood b_mood = portrait_eval_mood(world, 1, NULL, 0.0f);
        PortraitMood r_mood = portrait_eval_mood(world, 2, NULL, 0.0f);
        portrait_draw_general(&pops, bx, py, psize, psize, 1, PORTRAIT_ARCH_STRATEGIST, b_mood, 0.0f);
        portrait_draw_general(&pops, rx, py, psize, psize, 2, PORTRAIT_ARCH_WARLORD,    r_mood, 0.0f);

        fill_rect_a(rgb, w, h, bx, py + psize + 2.0f, psize, 16.0f, 14, 18, 28, 0.92f);
        fill_rect_a(rgb, w, h, rx, py + psize + 2.0f, psize, 16.0f, 26, 14, 18, 0.92f);
        if (tiny_font) {
            const char *bm = portrait_mood_tag(b_mood);
            const char *rm = portrait_mood_tag(r_mood);
            const char *bt = bm ? bm : "STRATEGIST";
            const char *rt = rm ? rm : "WARLORD";
            int btw = 0, rtw = 0;
            TTF_SizeText(tiny_font, bt, &btw, NULL);
            TTF_SizeText(tiny_font, rt, &rtw, NULL);
            SDL_Color bcol = (b_mood == PORTRAIT_MOOD_ALARMED) ? (SDL_Color){252, 122, 118, 255}
                           : (b_mood == PORTRAIT_MOOD_TRIUMPH) ? (SDL_Color){250, 222, 134, 255}
                                                               : (SDL_Color){198, 214, 238, 255};
            SDL_Color rcol = (r_mood == PORTRAIT_MOOD_ALARMED) ? (SDL_Color){252, 122, 118, 255}
                           : (r_mood == PORTRAIT_MOOD_TRIUMPH) ? (SDL_Color){252, 214, 130, 255}
                                                               : (SDL_Color){236, 190, 182, 255};
            blit_text(rgb, w, h, tiny_font, bt, (int)(bx + (psize - (float)btw) * 0.5f), (int)(py + psize + 3.0f), bcol);
            blit_text(rgb, w, h, tiny_font, rt, (int)(rx + (psize - (float)rtw) * 0.5f), (int)(py + psize + 3.0f), rcol);
        }
    } else if (sans_font) {
        rounded_fill(rgb, w, h, w - 210, 58, 192, 68, 8, 18, 22, 32);
        sparkline(rgb, w, h, w - 196, 94, 160, 24, hud.spark, hud.spark_n);
    }

    /* Sleek auto-sized obsidian caption ribbon at bottom (never overflows!) */
    if (sans_font && hud.caption[0]) {
        int cap_tw = 0, cap_th = 0;
        TTF_SizeText(tiny_font ? tiny_font : sans_font, hud.caption, &cap_tw, &cap_th);
        int cap_w = cap_tw + 32;
        if (cap_w > w - 32) cap_w = w - 32;
        int cap_x = (w - cap_w) / 2;
        int cap_y = h - 32;
        fill_rect_a(rgb, w, h, (float)cap_x, (float)cap_y, (float)cap_w, 22.0f, 12, 15, 22, 0.86f);
        fill_rect_a(rgb, w, h, (float)cap_x, (float)cap_y, (float)cap_w, 1.0f, 178, 148, 88, 0.72f);
        SDL_Color ivory = {224, 218, 204, 255};
        blit_text(rgb, w, h, tiny_font ? tiny_font : sans_font, hud.caption,
                  cap_x + (cap_w - cap_tw) / 2, cap_y + (22 - cap_th) / 2, ivory);
    }

    return 1;
}

int frame_write_ppm(const char *path, World *world, const Scenario *scenario, int step) {
    const int w = WIN_WIDTH;
    const int h = WIN_HEIGHT;
    uint8_t *rgb = malloc((size_t)w * (size_t)h * 3u);
    if (!rgb) return 0;
    frame_render_rgb(rgb, w, h, world, scenario, step);
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        free(rgb);
        return 0;
    }
    fprintf(fp, "P6\n%d %d\n255\n", w, h);
    size_t n = (size_t)w * (size_t)h * 3u;
    size_t wrote = fwrite(rgb, 1, n, fp);
    fclose(fp);
    free(rgb);
    return wrote == n;
}

int frame_fill(uint8_t *dst, int dw, int dh, World *world, const Scenario *scenario, int step, int moblist) {
    UNUSED(moblist);
    if (!dst || dw < 8 || dh < 8 || !world) return 0;
    const int bw = WIN_WIDTH;
    const int bh = WIN_HEIGHT;
    uint8_t *base = malloc((size_t)bw * (size_t)bh * 3u);
    if (!base) return 0;
    frame_render_rgb(base, bw, bh, world, scenario, step);
    /* Deep obsidian war-room surround */
    for (int i = 0; i < dw * dh; ++i) {
        dst[(size_t)i * 3u]      = 11;
        dst[(size_t)i * 3u + 1u] = 14;
        dst[(size_t)i * 3u + 2u] = 20;
    }
    float scale = (float)dw / (float)bw;
    float sy = (float)dh / (float)bh;
    if (sy < scale) scale = sy;
    int vw = (int)((float)bw * scale);
    int vh = (int)((float)bh * scale);
    if (vw < 1) vw = 1;
    if (vh < 1) vh = 1;
    int ox = (dw - vw) / 2;
    int oy = (dh - vh) / 2;
    /* Bilinear upscale for crisp high-resolution exports */
    for (int y = 0; y < vh; ++y) {
        float fy = ((float)y + 0.5f) / scale - 0.5f;
        int y0 = (int)floorf(fy);
        float ty = fy - (float)y0;
        if (y0 < 0) { y0 = 0; ty = 0.0f; }
        int y1 = y0 + 1 < bh ? y0 + 1 : bh - 1;
        for (int x = 0; x < vw; ++x) {
            float fx = ((float)x + 0.5f) / scale - 0.5f;
            int x0 = (int)floorf(fx);
            float tx = fx - (float)x0;
            if (x0 < 0) { x0 = 0; tx = 0.0f; }
            int x1 = x0 + 1 < bw ? x0 + 1 : bw - 1;
            const uint8_t *p00 = base + ((size_t)y0 * (size_t)bw + (size_t)x0) * 3u;
            const uint8_t *p10 = base + ((size_t)y0 * (size_t)bw + (size_t)x1) * 3u;
            const uint8_t *p01 = base + ((size_t)y1 * (size_t)bw + (size_t)x0) * 3u;
            const uint8_t *p11 = base + ((size_t)y1 * (size_t)bw + (size_t)x1) * 3u;
            size_t d = ((size_t)(oy + y) * (size_t)dw + (size_t)(ox + x)) * 3u;
            for (int c = 0; c < 3; ++c) {
                float a = (float)p00[c] * (1.0f - tx) + (float)p10[c] * tx;
                float b = (float)p01[c] * (1.0f - tx) + (float)p11[c] * tx;
                dst[d + (size_t)c] = (uint8_t)(a * (1.0f - ty) + b * ty + 0.5f);
            }
        }
    }
    free(base);
    return 1;
}
