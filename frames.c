#include "common.h"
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

static void fill(uint8_t *rgb, int w, int h, uint8_t r, uint8_t g, uint8_t b) {
    for (int i = 0; i < w * h; ++i) {
        rgb[(size_t)i * 3u] = r;
        rgb[(size_t)i * 3u + 1u] = g;
        rgb[(size_t)i * 3u + 2u] = b;
    }
}

static void thick_line_a(const SoftCanvas *c, float x0, float y0, float x1, float y1,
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
            soft_canvas_fill_circle(c, x0 + dx * t, y0 + dy * t, rad, r, g, b, 255);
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
    if (bx1 >= c->w) bx1 = c->w - 1;
    if (by1 >= c->h) by1 = c->h - 1;
    for (int y = by0; y <= by1; ++y) {
        float py = (float)y + 0.5f;
        for (int x = bx0; x <= bx1; ++x) {
            float px = (float)x + 0.5f;
            float d = sqrtf(point_seg_dist_sq(px, py, x0, y0, x1, y1, NULL, NULL));
            float cov = clamp01(rad + 0.55f - d);
            if (cov > 0.0f) scene_rgb_blend(c->buf, c->w, c->h, x, y, r, g, b, cov * alpha);
        }
    }
}

static void ring_arc_a(const SoftCanvas *c, float cx, float cy, float radius, float frac,
                       float thick, uint8_t r, uint8_t g, uint8_t b, float alpha) {
    if (frac <= 0.0f || alpha <= 0.0f) return;
    frac = clamp01(frac);
    int segs = (int)(36.0f * frac);
    if (segs < 4) segs = 4;
    float a0 = -1.5707963f; /* 12 o'clock */
    float span = 6.2831853f * frac;
    for (int s = 0; s < segs; ++s) {
        float t0 = a0 + span * ((float)s / (float)segs);
        float t1 = a0 + span * ((float)(s + 1) / (float)segs);
        thick_line_a(c,
                     cx + cosf(t0) * radius, cy + sinf(t0) * radius,
                     cx + cosf(t1) * radius, cy + sinf(t1) * radius,
                     thick, r, g, b, alpha);
    }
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
                float a = clamp01((float)rad + 0.4f - d);
                if (a > 0.0f) scene_rgb_blend(rgb, w, h, x + ix, y + iy, r, g, b, a);
            } else {
                scene_rgb_blend(rgb, w, h, x + ix, y + iy, r, g, b, 1.0f);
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
            if (pa) scene_rgb_blend(rgb, w, h, x + ix, y + iy, pr, pg, pb, pa / 255.0f);
        }
    }
    SDL_UnlockSurface(surf);
    SDL_FreeSurface(surf);
}

static void sparkline(const SoftCanvas *c, int x, int y, int bw, int bh,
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
        thick_line_a(c, x0, y0, x1, y1, 1.6f, 43, 58, 103, 1.0f);
    }
}

static void ppm_fill_bg(void *v, uint8_t r, uint8_t g, uint8_t b) {
    SoftCanvas *c = (SoftCanvas *)v;
    fill(c->buf, c->w, c->h, r, g, b);
}

static void ppm_blit_rgb(void *v, const uint8_t *src, int w, int h) {
    SoftCanvas *c = (SoftCanvas *)v;
    if (src && w == c->w && h == c->h) {
        memcpy(c->buf, src, (size_t)w * (size_t)h * 3u);
    }
}

static void ppm_disk_a(void *v, float x, float y, float r,
                       uint8_t R, uint8_t G, uint8_t B, uint8_t A) {
    soft_canvas_fill_circle((const SoftCanvas *)v, x, y, r, R, G, B, A);
}

static void ppm_thick_line_a(void *v, float x0, float y0, float x1, float y1, float thick,
                             uint8_t R, uint8_t G, uint8_t B, uint8_t A) {
    thick_line_a((const SoftCanvas *)v, x0, y0, x1, y1, thick, R, G, B, (float)A * (1.0f / 255.0f));
}

static void ppm_ring_arc_a(void *v, float x, float y, float rad, float frac, float thick,
                           uint8_t R, uint8_t G, uint8_t B, uint8_t A) {
    ring_arc_a((const SoftCanvas *)v, x, y, rad, frac, thick, R, G, B, (float)A * (1.0f / 255.0f));
}

static void ppm_poly_a(void *v, const float *xs, const float *ys, int n,
                       uint8_t R, uint8_t G, uint8_t B, uint8_t A) {
    soft_canvas_fill_poly((const SoftCanvas *)v, xs, ys, n, R, G, B, A);
}

static const char *portrait_mood_tag(PortraitMood m) {
    if (m == PORTRAIT_MOOD_TRIUMPH) return "TRIUMPH";
    if (m == PORTRAIT_MOOD_ALARMED) return "ALARMED";
    return NULL;
}

static int frame_render_rgb(uint8_t *rgb, int w, int h, World *world, const Scenario *scenario, int step) {
    style_init();
    SoftCanvas ctx = { rgb, w, h, 3 };
    DrawOps ops = {
        &ctx,
        ppm_fill_bg,
        ppm_blit_rgb,
        ppm_disk_a,
        ppm_thick_line_a,
        ppm_ring_arc_a,
        ppm_poly_a
    };
    scene_draw_world(&ops, world, scenario, 0);

    /* Sleek dark obsidian & antique-gold top war-room banner */
    soft_canvas_fill_rect(&ctx, 0.0f, 0.0f, (float)w, 50.0f, 12, 15, 22, clamp255(0.88f * 255.0f));
    soft_canvas_fill_rect(&ctx, 0.0f, 49.0f, (float)w, 1.5f, 186, 154, 92, clamp255(0.85f * 255.0f));

    int is_combat = world_combat_enabled(world);
    SceneHud hud;
    scenario_hud(scenario, &hud);

    if (serif_font) {
        SDL_Color gold_ivory = {244, 238, 224, 255};
        soft_canvas_fill_rect(&ctx, 14.0f, 10.0f, 3.0f, 22.0f, 224, 186, 106, clamp255(0.95f * 255.0f));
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
            soft_canvas_fill_rect(&ctx, 0.0f, 46.0f, fw, 3.0f, 74, 154, 248, clamp255(0.96f * 255.0f));
            soft_canvas_fill_rect(&ctx, fw, 46.0f, (float)w - fw, 3.0f, 224, 72, 68, clamp255(0.96f * 255.0f));
            soft_canvas_fill_rect(&ctx, (float)w * 0.5f - 1.0f, 44.0f, 2.0f, 6.0f, 248, 218, 134, clamp255(0.95f * 255.0f));
        }

        /* Studio Painted Chiaroscuro General Portraits */
        PortraitDrawOps pops = soft_canvas_portrait_ops(&ctx);
        float psize = 76.0f;
        float py = 60.0f;
        float bx = 14.0f;
        float rx = (float)w - 14.0f - psize;
        PortraitMood b_mood = portrait_eval_mood(world, 1, NULL, 0.0f);
        PortraitMood r_mood = portrait_eval_mood(world, 2, NULL, 0.0f);
        portrait_draw_general(&pops, bx, py, psize, psize, 1, PORTRAIT_ARCH_STRATEGIST, b_mood, 0.0f);
        portrait_draw_general(&pops, rx, py, psize, psize, 2, PORTRAIT_ARCH_WARLORD,    r_mood, 0.0f);

        soft_canvas_fill_rect(&ctx, bx, py + psize + 2.0f, psize, 16.0f, 14, 18, 28, clamp255(0.92f * 255.0f));
        soft_canvas_fill_rect(&ctx, rx, py + psize + 2.0f, psize, 16.0f, 26, 14, 18, clamp255(0.92f * 255.0f));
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
        sparkline(&ctx, w - 196, 94, 160, 24, hud.spark, hud.spark_n);
    }

    /* Sleek auto-sized obsidian caption ribbon at bottom (never overflows!) */
    if (sans_font && hud.caption[0]) {
        int cap_tw = 0, cap_th = 0;
        TTF_SizeText(tiny_font ? tiny_font : sans_font, hud.caption, &cap_tw, &cap_th);
        int cap_w = cap_tw + 32;
        if (cap_w > w - 32) cap_w = w - 32;
        int cap_x = (w - cap_w) / 2;
        int cap_y = h - 32;
        soft_canvas_fill_rect(&ctx, (float)cap_x, (float)cap_y, (float)cap_w, 22.0f, 12, 15, 22, clamp255(0.86f * 255.0f));
        soft_canvas_fill_rect(&ctx, (float)cap_x, (float)cap_y, (float)cap_w, 1.0f, 178, 148, 88, clamp255(0.72f * 255.0f));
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
    int ok = write_ppm_rgb24(path, rgb, w, h) ? 1 : 0;
    free(rgb);
    return ok;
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
