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

    /* Crisp navy frame border */
    for (int i = 10; i < 14; ++i) {
        for (int x = i; x < w - i; ++x) {
            blend(rgb, w, h, x, i, 27, 36, 68, 1.0f);
            blend(rgb, w, h, x, h - 1 - i, 27, 36, 68, 1.0f);
        }
        for (int y = i; y < h - i; ++y) {
            blend(rgb, w, h, i, y, 27, 36, 68, 1.0f);
            blend(rgb, w, h, w - 1 - i, y, 27, 36, 68, 1.0f);
        }
    }

    int evac = world_evac_physics(world);
    int is_lanes = scenario && strcmp(scenario_name(scenario), "evac_lanes") == 0;
    int is_smoke = scenario && strcmp(scenario_name(scenario), "evac_smoke") == 0;
    int is_combat = world_combat_enabled(world);

    SceneHud hud;
    scenario_hud(scenario, &hud);
    if (serif_font) {
        SDL_Color ink = {27, 36, 68, 255};
        blit_text(rgb, w, h, serif_font, hud.title, 28, is_combat ? 18 : 22, ink);
    }
    if (evac && sans_font) {
        char tbuf[112];
        SDL_Color ink = {27, 36, 68, 255};
        if (is_combat) {
            int ba = 0, br = 0, bd = 0, ra = 0, rr = 0, rd = 0;
            world_faction_stats(world, 1, &ba, &br, &bd);
            world_faction_stats(world, 2, &ra, &rr, &rd);
            if (world_king_agent(world, 1) >= 0) {
                int cap_done = world_king_captured(world, 1);
                int cap_pct = (int)(world_king_capture(world, 1) * 100.0f + 0.5f);
                if (cap_done) {
                    snprintf(tbuf, sizeof(tbuf), "t = %.1f s   KING SURRENDERED   rout: B %d / R %d   dead: B %d / R %d",
                             step * PHYSICS_DT, br, rr, bd, rd);
                } else if (cap_pct > 0) {
                    snprintf(tbuf, sizeof(tbuf), "t = %.1f s   King capture: %d%%   rout: B %d / R %d   dead: B %d / R %d",
                             step * PHYSICS_DT, cap_pct, br, rr, bd, rd);
                } else {
                    snprintf(tbuf, sizeof(tbuf), "t = %.1f s   King: SAFE   rout: B %d / R %d   dead: B %d / R %d",
                             step * PHYSICS_DT, br, rr, bd, rd);
                }
            } else {
                snprintf(tbuf, sizeof(tbuf), "t = %.1f s   rout: B %d / R %d   dead: B %d / R %d",
                         step * PHYSICS_DT, br, rr, bd, rd);
            }
        } else if (is_lanes) {
            snprintf(tbuf, sizeof(tbuf), "t = %.1f s", step * PHYSICS_DT);
        } else if (is_smoke) {
            snprintf(tbuf, sizeof(tbuf), "t = %.1f s   panic = %.2f", step * PHYSICS_DT, world_mean_panic(world));
        } else if (scenario && strcmp(scenario_name(scenario), "evac_react") == 0) {
            snprintf(tbuf, sizeof(tbuf), "t = %.1f s   waiting = %u", step * PHYSICS_DT, world_pre_evac_count(world));
        } else {
            snprintf(tbuf, sizeof(tbuf), "t = %.1f s   fallen = %u", step * PHYSICS_DT, world_fallen_count(world));
        }
        blit_text(rgb, w, h, sans_font, tbuf, 28, is_combat ? 44 : 50, ink);
    }
    int cap_w = (int)strlen(hud.caption) * 8 + 36;
    if (cap_w < 180) cap_w = 180;
    if (cap_w > 640) cap_w = 640;
    int cap_x = (w - cap_w) / 2;
    rounded_fill(rgb, w, h, cap_x, h - 58, cap_w, 36, 16, 255, 255, 255);
    if (sans_font) {
        SDL_Color ink = {27, 36, 68, 255};
        blit_text(rgb, w, h, sans_font, hud.caption, cap_x + 16, h - 50, ink);
    }
    if (is_combat) {
        /* Compact top-right metrics card cleanly above the Red general portrait */
        rounded_fill(rgb, w, h, w - 208, 18, 184, 52, 10, 255, 255, 255);
        if (sans_font) {
            char line[64];
            SDL_Color ink = {27, 36, 68, 255};
            snprintf(line, sizeof(line), "%s %.0f  |  %s %.0f", hud.a_label, hud.a, hud.b_label, hud.b);
            blit_text(rgb, w, h, tiny_font ? tiny_font : sans_font, line, w - 196, 23, ink);
        }
        sparkline(rgb, w, h, w - 196, 40, 158, 22, hud.spark, hud.spark_n);

        /* Phase V4: Ancient-Era Geometric General Portraits (Top-Left Blue, Top-Right Red) */
        PortraitDrawOps pops = {
            &ctx,
            ppm_pt_fill_poly,
            ppm_pt_fill_rect,
            ppm_pt_stroke_rect,
            ppm_pt_fill_circle
        };
        float psize = 78.0f;
        float py = 76.0f;
        float bx = 22.0f;
        float rx = (float)w - 22.0f - psize;
        PortraitMood b_mood = portrait_eval_mood(world, 1, NULL, 0.0f);
        PortraitMood r_mood = portrait_eval_mood(world, 2, NULL, 0.0f);
        portrait_draw_general(&pops, bx, py, psize, psize, 1, PORTRAIT_ARCH_STRATEGIST, b_mood, 0.0f);
        portrait_draw_general(&pops, rx, py, psize, psize, 2, PORTRAIT_ARCH_WARLORD,    r_mood, 0.0f);

        /* Crisp nameplate strip underneath each portrait */
        fill_rect_a(rgb, w, h, bx, py + psize + 2.0f, psize, 15.0f, 16, 22, 34, 0.88f);
        fill_rect_a(rgb, w, h, rx, py + psize + 2.0f, psize, 15.0f, 30, 16, 20, 0.88f);
        if (tiny_font) {
            const char *bm = portrait_mood_tag(b_mood);
            const char *rm = portrait_mood_tag(r_mood);
            SDL_Color bcol = (b_mood == PORTRAIT_MOOD_ALARMED) ? (SDL_Color){248, 113, 113, 255}
                           : (b_mood == PORTRAIT_MOOD_TRIUMPH) ? (SDL_Color){147, 197, 253, 255}
                                                               : (SDL_Color){186, 212, 245, 255};
            SDL_Color rcol = (r_mood == PORTRAIT_MOOD_ALARMED) ? (SDL_Color){252, 128, 128, 255}
                           : (r_mood == PORTRAIT_MOOD_TRIUMPH) ? (SDL_Color){253, 186, 116, 255}
                                                               : (SDL_Color){240, 178, 174, 255};
            blit_text(rgb, w, h, tiny_font, bm ? bm : "STRATEGIST", (int)bx + 6, (int)(py + psize + 3.0f), bcol);
            blit_text(rgb, w, h, tiny_font, rm ? rm : "WARLORD",    (int)rx + 6, (int)(py + psize + 3.0f), rcol);
        }
    } else {
        rounded_fill(rgb, w, h, w - 210, 22, 182, 78, 14, 255, 255, 255);
        if (sans_font) {
            char line[64];
            SDL_Color ink = {27, 36, 68, 255};
            snprintf(line, sizeof(line), "%s  %.1f", hud.a_label, hud.a);
            blit_text(rgb, w, h, sans_font, line, w - 196, 28, ink);
            snprintf(line, sizeof(line), "%s  %.1f", hud.b_label, hud.b);
            blit_text(rgb, w, h, sans_font, line, w - 196, 48, ink);
        }
        sparkline(rgb, w, h, w - 196, 68, 150, 24, hud.spark, hud.spark_n);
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
    if (!dst || dw < 8 || dh < 8 || !world) return 0;
    const int bw = WIN_WIDTH;
    const int bh = WIN_HEIGHT;
    uint8_t *base = malloc((size_t)bw * (size_t)bh * 3u);
    if (!base) return 0;
    frame_render_rgb(base, bw, bh, world, scenario, step);
    for (int i = 0; i < dw * dh; ++i) {
        dst[(size_t)i * 3u] = 238;
        dst[(size_t)i * 3u + 1u] = 234;
        dst[(size_t)i * 3u + 2u] = 226;
    }
    float scale = (float)dw / (float)bw;
    float sy = (float)dh / (float)bh;
    if (sy < scale) scale = sy;
    /* A mob list needs a margin, so don't scale the world over the whole frame. */
    if (moblist && dw >= bw + 220 && dh >= bh) scale = 1.0f;
    int vw = (int)((float)bw * scale);
    int vh = (int)((float)bh * scale);
    if (vw < 1) vw = 1;
    if (vh < 1) vh = 1;
    int ox = moblist ? 16 : (dw - vw) / 2;
    int oy = (dh - vh) / 2;
    for (int y = 0; y < vh; ++y) {
        int syi = (int)((float)y / scale);
        if (syi >= bh) syi = bh - 1;
        for (int x = 0; x < vw; ++x) {
            int sxi = (int)((float)x / scale);
            if (sxi >= bw) sxi = bw - 1;
            size_t s = ((size_t)syi * (size_t)bw + (size_t)sxi) * 3u;
            size_t d = ((size_t)(oy + y) * (size_t)dw + (size_t)(ox + x)) * 3u;
            dst[d] = base[s];
            dst[d + 1] = base[s + 1];
            dst[d + 2] = base[s + 2];
        }
    }
    free(base);
    if (moblist) {
        style_init();
        int card_x = ox + vw + 16;
        int card_w = dw - card_x - 16;
        if (card_w < 180) {
            card_x = 24;
            card_w = 280;
        }
        int card_y = 24;
        int rows = 0;
        for (int m = 0; m < world_mob_slots(); ++m) if (mob_alive(world, m)) rows++;
        int card_h = 36 + rows * 22 + 28;
        if (card_h < 80) card_h = 80;
        if (card_y + card_h > dh - 8) card_h = dh - card_y - 8;
        rounded_fill(dst, dw, dh, card_x, card_y, card_w, card_h, 12, 255, 255, 255);
        SDL_Color ink = {27, 36, 68, 255};
        blit_text(dst, dw, dh, sans_font, "mobs  v0  tau  panic  right", card_x + 12, card_y + 8, ink);
        char line[96];
        snprintf(line, sizeof(line), "physics %.2f ms", world_last_step_ms(world));
        blit_text(dst, dw, dh, sans_font, line, card_x + 12, card_y + card_h - 22, ink);
        int ly = card_y + 30;
        for (int m = 0; m < world_mob_slots(); ++m) {
            if (!mob_alive(world, m)) continue;
            MobParams p = mob_params(world, m);
            snprintf(line, sizeof(line), "%d   %.0f  %.2f  %.2f  %.2f",
                     m, p.v0, p.tau, p.panic, mob_keep_right(world, m));
            blit_text(dst, dw, dh, sans_font, line, card_x + 12, ly, ink);
            ly += 20;
            if (ly > card_y + card_h - 28) break;
        }
    }
    return 1;
}
