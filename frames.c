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

int frame_write_ppm(const char *path, World *world, const Scenario *scenario, int step) {
    (void)step;
    style_init();
    const int w = WIN_WIDTH;
    const int h = WIN_HEIGHT;
    uint8_t *rgb = malloc((size_t)w * (size_t)h * 3u);
    if (!rgb) return 0;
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
