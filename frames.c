#include "scenario.h"
#include "scene_draw.h"

#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static TTF_Font *serif_font;
static TTF_Font *sans_font;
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
}

static void blend(uint8_t *rgb, int w, int h, int x, int y, uint8_t r, uint8_t g, uint8_t b, float a) {
    if (x < 0 || y < 0 || x >= w || y >= h || a <= 0.0f) return;
    if (a > 1.0f) a = 1.0f;
    size_t i = ((size_t)y * (size_t)w + (size_t)x) * 3u;
    rgb[i] = (uint8_t)(rgb[i] * (1.0f - a) + r * a);
    rgb[i + 1] = (uint8_t)(rgb[i + 1] * (1.0f - a) + g * a);
    rgb[i + 2] = (uint8_t)(rgb[i + 2] * (1.0f - a) + b * a);
}

static void fill(uint8_t *rgb, int w, int h, uint8_t r, uint8_t g, uint8_t b) {
    for (int i = 0; i < w * h; ++i) {
        rgb[(size_t)i * 3u] = r;
        rgb[(size_t)i * 3u + 1u] = g;
        rgb[(size_t)i * 3u + 2u] = b;
    }
}

static void disk(uint8_t *rgb, int w, int h, float cx, float cy, float radius,
                 uint8_t r, uint8_t g, uint8_t b) {
    int x0 = (int)floorf(cx - radius - 1.0f);
    int x1 = (int)ceilf(cx + radius + 1.0f);
    int y0 = (int)floorf(cy - radius - 1.0f);
    int y1 = (int)ceilf(cy + radius + 1.0f);
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            float dx = (float)x + 0.5f - cx;
            float dy = (float)y + 0.5f - cy;
            float d = sqrtf(dx * dx + dy * dy);
            float a = radius + 0.6f - d;
            if (a > 1.0f) a = 1.0f;
            if (a > 0.0f) blend(rgb, w, h, x, y, r, g, b, a);
        }
    }
}

static void thick_line(uint8_t *rgb, int w, int h, float x0, float y0, float x1, float y1,
                       float width, uint8_t r, uint8_t g, uint8_t b) {
    float dx = x1 - x0;
    float dy = y1 - y0;
    float len = sqrtf(dx * dx + dy * dy);
    int steps = (int)(len) + 1;
    if (steps < 1) steps = 1;
    float rad = width * 0.5f;
    for (int i = 0; i <= steps; ++i) {
        float t = (float)i / (float)steps;
        disk(rgb, w, h, x0 + dx * t, y0 + dy * t, rad, r, g, b);
    }
}

static void ring_arc(uint8_t *rgb, int w, int h, float cx, float cy, float radius, float frac,
                     float thick, uint8_t r, uint8_t g, uint8_t b) {
    if (frac <= 0.0f) return;
    if (frac > 1.0f) frac = 1.0f;
    int segs = (int)(36.0f * frac);
    if (segs < 4) segs = 4;
    float a0 = -1.5707963f; /* 12 o'clock */
    float span = 6.2831853f * frac;
    for (int s = 0; s < segs; ++s) {
        float t0 = a0 + span * ((float)s / (float)segs);
        float t1 = a0 + span * ((float)(s + 1) / (float)segs);
        thick_line(rgb, w, h,
                   cx + cosf(t0) * radius, cy + sinf(t0) * radius,
                   cx + cosf(t1) * radius, cy + sinf(t1) * radius,
                   thick, r, g, b);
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

static int frame_render_rgb(uint8_t *rgb, int w, int h, World *world, const Scenario *scenario, int step) {
    style_init();
    int crowd = scenario && strcmp(scenario_name(scenario), "funnel") != 0;
    PpmCtx ctx = { rgb, w, h };
    DrawOps ops = { &ctx, ppm_fill_bg, ppm_blit_rgb, ppm_disk, ppm_thick_line, ppm_ring_arc };
    scene_draw_world(&ops, world, scenario, 0, crowd);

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
        blit_text(rgb, w, h, serif_font, hud.title, 28, 22, ink);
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
        blit_text(rgb, w, h, sans_font, tbuf, 28, 50, ink);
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
