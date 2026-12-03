#include "scenario.h"

#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static TTF_Font *serif_font;
static TTF_Font *sans_font;
static int style_ready;
static int style_owns_sdl;
static int style_owns_ttf;

static void style_cleanup(void) {
    if (serif_font) {
        TTF_CloseFont(serif_font);
        serif_font = NULL;
    }
    if (sans_font) {
        TTF_CloseFont(sans_font);
        sans_font = NULL;
    }
    if (style_owns_ttf) {
        TTF_Quit();
        style_owns_ttf = 0;
    }
    if (style_owns_sdl) {
        SDL_Quit();
        style_owns_sdl = 0;
    }
}

static void style_init(void) {
    if (style_ready) return;
    style_ready = 1;
    if (SDL_WasInit(SDL_INIT_VIDEO) == 0) {
        SDL_SetHint(SDL_HINT_VIDEODRIVER, "dummy");
        if (SDL_Init(SDL_INIT_VIDEO) == 0) style_owns_sdl = 1;
    }
    if (TTF_WasInit() == 0) {
        if (TTF_Init() == 0) style_owns_ttf = 1;
    }
    atexit(style_cleanup);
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

static void frame_render_rgb(uint8_t *rgb, int w, int h, World *world, const Scenario *scenario, int step) {
    (void)step;
    style_init();
    int crowd = scenario && strcmp(scenario_name(scenario), "funnel") != 0;
    if (crowd) fill(rgb, w, h, 238, 234, 226);
    else fill(rgb, w, h, 232, 236, 242);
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
    Walls *walls = world_walls(world);
    for (size_t i = 0; i < walls->count; ++i) {
        thick_line(rgb, w, h, walls->x1[i], walls->y1[i], walls->x2[i], walls->y2[i],
                   7.0f, 27, 36, 68);
    }
    Swarm *swarm = world_swarm(world);
    for (size_t i = 0; i < swarm->count; ++i) {
        uint8_t r = 43, g = 58, b = 103;
        MobId mob = world_agent_mob(world, i);
        if (mob_alive(world, mob)) mob_rgb(world, mob, &r, &g, &b);
        disk(rgb, w, h, swarm->x[i], swarm->y[i], swarm->r[i], r, g, b);
        float vx = swarm->vx[i];
        float vy = swarm->vy[i];
        float sp = sqrtf(vx * vx + vy * vy);
        if (sp > 2.0f) {
            float nx = vx / sp;
            float ny = vy / sp;
            thick_line(rgb, w, h,
                       swarm->x[i] + nx * swarm->r[i] * 0.2f,
                       swarm->y[i] + ny * swarm->r[i] * 0.2f,
                       swarm->x[i] + nx * (swarm->r[i] + 4.0f),
                       swarm->y[i] + ny * (swarm->r[i] + 4.0f),
                       2.0f, r, g, b);
        }
    }
    SceneHud hud;
    scenario_hud(scenario, &hud);
    if (serif_font) {
        SDL_Color ink = {27, 36, 68, 255};
        blit_text(rgb, w, h, serif_font, hud.title, 28, 22, ink);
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
