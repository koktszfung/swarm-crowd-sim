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
    /* 2.5D Terrain: pre-baked hypsometric tint + NW hillshade + 1 m contour lines + dark cliff rim */
    if (world_terrain_enabled(world)) {
        static uint8_t *t_cache = NULL;
        static int t_w = 0, t_h = 0;
        static const World *t_world = NULL;
        static float t_sig = -1.0f;
        float z0 = 0.0f, z1 = 0.0f, z2 = 0.0f;
        world_sample_terrain(world, 200.0f, 300.0f, &z0, NULL, NULL);
        world_sample_terrain(world, 400.0f, 300.0f, &z1, NULL, NULL);
        world_sample_terrain(world, 600.0f, 300.0f, &z2, NULL, NULL);
        float sig = z0 * 13.0f + z1 * 37.0f + z2 * 71.0f;
        if (!t_cache || t_w != w || t_h != h || t_world != world || fabsf(t_sig - sig) > 1e-4f) {
            uint8_t *nb = realloc(t_cache, (size_t)w * (size_t)h * 3u);
            if (nb) {
                t_cache = nb;
                t_w = w; t_h = h; t_world = world; t_sig = sig;
                memcpy(t_cache, rgb, (size_t)w * (size_t)h * 3u);
                for (int y = 14; y < h - 14; ++y) {
                    for (int x = 14; x < w - 14; ++x) {
                        float z = 0.0f, gx = 0.0f, gy = 0.0f;
                        world_sample_terrain(world, (float)x, (float)y, &z, &gx, &gy);
                        float t = z / 4.5f;
                        if (t < 0.0f) t = 0.0f;
                        if (t > 1.0f) t = 1.0f;
                        float br = 212.0f + t * 28.0f;
                        float bg = 224.0f - t * 14.0f;
                        float bb = 204.0f - t * 34.0f;
                        float shade = 1.0f + (-gx * 0.55f - gy * 0.55f) * 0.35f;
                        if (shade < 0.65f) shade = 0.65f;
                        if (shade > 1.18f) shade = 1.18f;
                        br *= shade; bg *= shade; bb *= shade;
                        float gmag = sqrtf(gx * gx + gy * gy);
                        if (gmag > 0.72f) {
                            br = 88.0f; bg = 78.0f; bb = 72.0f;
                        } else {
                            float fz = z - floorf(z);
                            if (z > 0.2f && (fz < 0.06f || fz > 0.94f)) {
                                br *= 0.86f; bg *= 0.86f; bb *= 0.86f;
                            }
                        }
                        if (br > 255.0f) br = 255.0f;
                        if (bg > 255.0f) bg = 255.0f;
                        if (bb > 255.0f) bb = 255.0f;
                        size_t idx = ((size_t)y * (size_t)w + (size_t)x) * 3u;
                        t_cache[idx]     = (uint8_t)br;
                        t_cache[idx + 1] = (uint8_t)bg;
                        t_cache[idx + 2] = (uint8_t)bb;
                    }
                }
            }
        }
        if (t_cache && t_w == w && t_h == h) {
            memcpy(rgb, t_cache, (size_t)w * (size_t)h * 3u);
        }
    }
    /* Phase 3: Smoke plume overlay (drawn under walls & agents) */
    if (world_smoke_enabled(world)) {
        int fw = world_flow_width();
        int fh = world_flow_height();
        for (int y = 14; y < h - 14; ++y) {
            float fy = (float)y / 8.0f - 0.5f;
            int cy0 = (int)floorf(fy);
            float ty = fy - (float)cy0;
            if (cy0 < 0) { cy0 = 0; ty = 0.0f; }
            int cy1 = cy0 + 1 < fh ? cy0 + 1 : fh - 1;
            for (int x = 14; x < w - 14; ++x) {
                float fx = (float)x / 8.0f - 0.5f;
                int cx0 = (int)floorf(fx);
                float tx = fx - (float)cx0;
                if (cx0 < 0) { cx0 = 0; tx = 0.0f; }
                int cx1 = cx0 + 1 < fw ? cx0 + 1 : fw - 1;
                float s00 = world_smoke_at(world, cx0, cy0);
                float s10 = world_smoke_at(world, cx1, cy0);
                float s01 = world_smoke_at(world, cx0, cy1);
                float s11 = world_smoke_at(world, cx1, cy1);
                float sm = (s00 * (1.0f - tx) + s10 * tx) * (1.0f - ty) +
                           (s01 * (1.0f - tx) + s11 * tx) * ty;
                if (sm > 0.015f) {
                    float a = fminf(0.72f, sm * 0.78f);
                    /* Warm dark smoke transitioning to ember-grey at core */
                    uint8_t sr = (uint8_t)(65.0f + sm * 45.0f);
                    uint8_t sg = (uint8_t)(62.0f + sm * 20.0f);
                    uint8_t sb = (uint8_t)(68.0f - sm * 18.0f);
                    blend(rgb, w, h, x, y, sr, sg, sb, a);
                }
            }
        }
        /* Active fire source cores */
        int fc = world_fire_count(world);
        for (int f = 0; f < fc; ++f) {
            float fx, fy, fr;
            int active = 0;
            if (world_fire_info(world, f, &fx, &fy, &fr, &active) && active) {
                disk(rgb, w, h, fx, fy, 13.0f, 232, 92, 32);
                disk(rgb, w, h, fx, fy, 7.0f, 255, 204, 64);
            }
        }
    }

    /* Exit beacons */
    int ec = world_exit_count(world);
    for (int e = 0; e < ec; ++e) {
        float ex, ey;
        int open = 1, q = 0;
        if (world_exit_info(world, e, &ex, &ey, &open, &q)) {
            if (open) disk(rgb, w, h, ex, ey, 8.0f, 46, 168, 98);
            else disk(rgb, w, h, ex, ey, 8.0f, 212, 48, 48);
        }
    }

    Walls *walls = world_walls(world);
    for (size_t i = 0; i < walls->count; ++i) {
        thick_line(rgb, w, h, walls->x1[i], walls->y1[i], walls->x2[i], walls->y2[i],
                   7.0f, 27, 36, 68);
    }
    Swarm *swarm = world_swarm(world);
    int evac = world_evac_physics(world);
    int is_lanes = scenario && strcmp(scenario_name(scenario), "evac_lanes") == 0;
    int is_smoke = scenario && strcmp(scenario_name(scenario), "evac_smoke") == 0;
    int is_combat = world_combat_enabled(world);

    /* Phase 3: Social group tethers connecting family/group members */
    if (evac && swarm->count <= 512) {
        float max_d2 = 110.0f * 110.0f;
        for (size_t i = 0; i < swarm->count; ++i) {
            int g = swarm->group_id[i];
            if (g < 0 || swarm->state[i] != AGENT_ACTIVE) continue;
            for (size_t j = i + 1; j < swarm->count; ++j) {
                if (swarm->group_id[j] != g || swarm->state[j] != AGENT_ACTIVE) continue;
                float dx = swarm->x[j] - swarm->x[i];
                float dy = swarm->y[j] - swarm->y[i];
                if (dx * dx + dy * dy <= max_d2) {
                    thick_line(rgb, w, h, swarm->x[i], swarm->y[i],
                               swarm->x[j], swarm->y[j], 1.5f, 70, 92, 132);
                }
            }
        }
    }

    /* Draw dead soldiers underneath live fighters */
    if (is_combat) {
        for (size_t i = 0; i < swarm->count; ++i) {
            if (swarm->state[i] != AGENT_DEAD) continue;
            uint8_t dr = (swarm->faction[i] == 1) ? 115 : 145;
            uint8_t dg = 108;
            uint8_t db = (swarm->faction[i] == 1) ? 140 : 108;
            disk(rgb, w, h, swarm->x[i], swarm->y[i], swarm->r[i] * 0.72f, dr, dg, db);
        }
    }

    for (size_t i = 0; i < swarm->count; ++i) {
        if (is_combat && swarm->state[i] == AGENT_DEAD) continue;
        uint8_t r = 43, g = 58, b = 103;
        MobId mob = world_agent_mob(world, i);
        if (mob_alive(world, mob)) mob_rgb(world, mob, &r, &g, &b);
        if (evac) {
            if (swarm->state[i] == AGENT_FALLING) {
                r = 240; g = 105; b = 32;
                float zg = 0.0f;
                world_sample_terrain(world, swarm->x[i], swarm->y[i], &zg, NULL, NULL);
                float alt = fmaxf(0.0f, swarm->z[i] - zg);
                disk(rgb, w, h, swarm->x[i] + alt * 3.5f, swarm->y[i] + alt * 3.5f,
                     swarm->r[i] * 0.7f, 60, 60, 68);
            } else if (swarm->state[i] == AGENT_FALLEN) {
                r = 45; g = 45; b = 52;
            } else if (swarm->state[i] == AGENT_PRE_EVAC) {
                r = 158; g = 166; b = 184;
            } else if (is_combat) {
                if (swarm->state[i] == AGENT_ROUTING) {
                    /* Pale washed-out tint when broken/routing */
                    r = (uint8_t)(r * 0.45f + 135.0f);
                    g = (uint8_t)(g * 0.45f + 135.0f);
                    b = (uint8_t)(b * 0.45f + 135.0f);
                }
            } else if (!is_lanes) {
                float t = is_smoke ? swarm->panic[i] : (world_agent_pressure(world, i) / 1600.0f);
                if (t < 0.0f) t = 0.0f;
                if (t > 1.0f) t = 1.0f;
                if (t < 0.5f) {
                    float u = t * 2.0f;
                    r = (uint8_t)(42.0f + u * (235.0f - 42.0f));
                    g = (uint8_t)(128.0f + u * (175.0f - 128.0f));
                    b = (uint8_t)(152.0f + u * (45.0f - 152.0f));
                } else {
                    float u = (t - 0.5f) * 2.0f;
                    r = (uint8_t)(235.0f + u * (212.0f - 235.0f));
                    g = (uint8_t)(175.0f + u * (38.0f - 175.0f));
                    b = (uint8_t)(45.0f + u * (42.0f - 45.0f));
                }
            }
            float th = swarm->theta[i];
            float ct = cosf(th);
            float st = sinf(th);
            if (is_combat && swarm->unit_type[i] == UNIT_CAVALRY) {
                /* Elongated warhorse body along heading + forward lance */
                float ext = swarm->r[i] * 0.72f;
                float mrad = swarm->r[i] * 0.72f;
                uint8_t mr = (uint8_t)(r * 0.55f + 52.0f);
                uint8_t mg = (uint8_t)(g * 0.45f + 40.0f);
                uint8_t mb = (uint8_t)(b * 0.40f + 30.0f);
                disk(rgb, w, h, swarm->x[i] - ct * ext, swarm->y[i] - st * ext, mrad, mr, mg, mb);
                disk(rgb, w, h, swarm->x[i] + ct * ext, swarm->y[i] + st * ext, mrad * 0.92f, mr, mg, mb);
                if (swarm->state[i] == AGENT_ACTIVE) {
                    thick_line(rgb, w, h,
                               swarm->x[i] + ct * swarm->r[i] * 0.5f,
                               swarm->y[i] + st * swarm->r[i] * 0.5f,
                               swarm->x[i] + ct * swarm->r[i] * 2.1f,
                               swarm->y[i] + st * swarm->r[i] * 2.1f,
                               1.6f, 240, 228, 180);
                }
            } else {
                /* Shoulders perpendicular to heading (-st, ct) */
                float sh = swarm->r[i] * 0.55f;
                float rad_sh = swarm->r[i] * 0.62f;
                disk(rgb, w, h, swarm->x[i] - st * sh, swarm->y[i] + ct * sh, rad_sh, r, g, b);
                disk(rgb, w, h, swarm->x[i] + st * sh, swarm->y[i] - ct * sh, rad_sh, r, g, b);
                /* Front shield bar (Infantry) or wooden bow (Archers) */
                if (is_combat && swarm->state[i] == AGENT_ACTIVE) {
                    float fx = swarm->x[i] + ct * swarm->r[i] * 0.90f;
                    float fy = swarm->y[i] + st * swarm->r[i] * 0.90f;
                    float sw_len = swarm->r[i] * 0.85f;
                    if (swarm->unit_type[i] == UNIT_ARCHER) {
                        thick_line(rgb, w, h, fx - st * sw_len, fy + ct * sw_len,
                                   fx + st * sw_len, fy - ct * sw_len, 1.8f, 170, 128, 62);
                    } else {
                        thick_line(rgb, w, h, fx - st * sw_len, fy + ct * sw_len,
                                   fx + st * sw_len, fy - ct * sw_len, 2.2f, 245, 240, 220);
                    }
                }
            }
            /* Head centered slightly forward */
            uint8_t hr = (uint8_t)(r * 0.72f);
            uint8_t hg = (uint8_t)(g * 0.72f);
            uint8_t hb = (uint8_t)(b * 0.72f);
            if (is_combat && swarm->state[i] == AGENT_ROUTING) {
                hr = 250; hg = 212; hb = 62; /* bright yellow fleeing marker */
            } else if (is_combat && swarm->role[i] == ROLE_KING) {
                hr = 250; hg = 204; hb = 21; /* gold crown head */
            } else if (is_combat && swarm->role[i] == ROLE_LEADER) {
                hr = 255; hg = 248; hb = 220; /* bright commander helm */
            } else if (is_combat && swarm->unit_type[i] == UNIT_CAVALRY) {
                hr = r; hg = g; hb = b; /* bright armored rider tunic */
            }
            disk(rgb, w, h, swarm->x[i] + ct * swarm->r[i] * 0.12f,
                 swarm->y[i] + st * swarm->r[i] * 0.12f, swarm->r[i] * 0.52f, hr, hg, hb);
            if (is_combat && swarm->role[i] == ROLE_LEADER && swarm->state[i] == AGENT_ACTIVE) {
                /* Commander halo + vertical banner pole & faction pennant */
                ring_arc(rgb, w, h, swarm->x[i], swarm->y[i], swarm->r[i] + 3.5f, 1.0f, 1.6f, 250, 215, 90);
                float px = swarm->x[i];
                float py = swarm->y[i] - swarm->r[i] * 0.4f;
                thick_line(rgb, w, h, px, py, px, py - 18.0f, 1.8f, 60, 45, 30);
                thick_line(rgb, w, h, px + 1.0f, py - 17.0f, px + 11.0f, py - 14.0f, 3.2f, r, g, b);
                thick_line(rgb, w, h, px + 1.0f, py - 17.0f, px + 11.0f, py - 14.0f, 1.2f, 250, 215, 90);
            } else if (is_combat && swarm->role[i] == ROLE_KING) {
                /* King double gold halo + radial capture progress arc */
                ring_arc(rgb, w, h, swarm->x[i], swarm->y[i], swarm->r[i] + 4.5f, 1.0f, 2.2f, 245, 190, 25);
                if (swarm->capture[i] > 0.01f) {
                    ring_arc(rgb, w, h, swarm->x[i], swarm->y[i], swarm->r[i] + 9.0f,
                             swarm->capture[i], 3.2f, 220, 38, 38);
                }
                if (swarm->state[i] == AGENT_CAPTURED) {
                    float d = swarm->r[i] * 1.1f;
                    thick_line(rgb, w, h, swarm->x[i] - d, swarm->y[i] - d,
                               swarm->x[i] + d, swarm->y[i] + d, 2.5f, 220, 38, 38);
                    thick_line(rgb, w, h, swarm->x[i] - d, swarm->y[i] + d,
                               swarm->x[i] + d, swarm->y[i] - d, 2.5f, 220, 38, 38);
                }
            }
            if (swarm->state[i] == AGENT_FALLEN) {
                float d = swarm->r[i] * 0.75f;
                thick_line(rgb, w, h, swarm->x[i] - d, swarm->y[i] - d,
                           swarm->x[i] + d, swarm->y[i] + d, 2.0f, 220, 40, 40);
                thick_line(rgb, w, h, swarm->x[i] - d, swarm->y[i] + d,
                           swarm->x[i] + d, swarm->y[i] - d, 2.0f, 220, 40, 40);
            }
            continue;
        }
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

    /* Stage 3C: True parabolic 3D ballistic arrow volleys & Macro Tactical Unit Banners */
    if (is_combat) {
        int an = world_arrow_count(world);
        for (int a = 0; a < an; ++a) {
            float x0, y0, x1, y1, prog = 0.5f;
            uint8_t fac = 0;
            if (!world_arrow_info(world, a, &x0, &y0, &x1, &y1, &prog, &fac)) continue;
            float p1 = prog;
            float p0 = prog - 0.18f;
            if (p0 < 0.0f) p0 = 0.0f;
            float dx = x1 - x0;
            float dy = y1 - y0;
            float dist = sqrtf(dx * dx + dy * dy);
            float arc_h = fminf(34.0f, dist * 0.16f);
            float gx0 = x0 + dx * p0;
            float gy0 = y0 + dy * p0;
            float gx1 = x0 + dx * p1;
            float gy1 = y0 + dy * p1;
            float lift0 = sinf(3.14159265f * p0) * arc_h;
            float lift1 = sinf(3.14159265f * p1) * arc_h;
            /* Subtle ground shadow underneath flying arrow */
            thick_line(rgb, w, h, gx0, gy0, gx1, gy1, 1.0f, 115, 118, 108);
            /* Elevated ballistic arrow shaft + bright fletched/tipped head */
            uint8_t ar = (fac == 1) ? 175 : 255;
            uint8_t ag = (fac == 1) ? 210 : 215;
            uint8_t ab = (fac == 1) ? 255 : 130;
            thick_line(rgb, w, h, gx0, gy0 - lift0, gx1, gy1 - lift1, 1.5f, ar, ag, ab);
            disk(rgb, w, h, gx1, gy1 - lift1, 1.5f, 255, 250, 220);
        }
        if (swarm->count >= 350) {
            int bn = world_mob_banner_count(world);
            for (int b = 0; b < bn; ++b) {
                float cx, cy;
                uint8_t fac = 0, ut = 0;
                int alive_n = 0, init_n = 1;
                if (!world_mob_banner_info(world, b, &cx, &cy, &fac, &ut, &alive_n, &init_n)) continue;
                float frac = init_n > 0 ? (float)alive_n / (float)init_n : 1.0f;
                if (frac > 1.0f) frac = 1.0f;
                uint8_t br = (fac == 1) ? 40 : 210;
                uint8_t bg = (fac == 1) ? 95 : 52;
                uint8_t bb = (fac == 1) ? 215 : 58;
                float bx = cx;
                float by = cy - 16.0f;
                /* Dark backing strength bar + faction fill */
                thick_line(rgb, w, h, bx - 13.0f, by, bx + 13.0f, by, 4.6f, 22, 24, 32);
                float fill_x = (bx - 12.0f) + 24.0f * frac;
                if (fill_x > bx - 11.5f) {
                    thick_line(rgb, w, h, bx - 12.0f, by, fill_x, by, 3.0f, br, bg, bb);
                }
                /* Unit-type emblem above the bar: gold chevron = Cavalry, amber arc = Archer */
                if (ut == UNIT_CAVALRY) {
                    thick_line(rgb, w, h, bx - 5.0f, by - 5.0f, bx, by - 9.0f, 1.8f, 250, 210, 60);
                    thick_line(rgb, w, h, bx + 5.0f, by - 5.0f, bx, by - 9.0f, 1.8f, 250, 210, 60);
                } else if (ut == UNIT_ARCHER) {
                    thick_line(rgb, w, h, bx - 5.0f, by - 6.0f, bx + 5.0f, by - 6.0f, 1.8f, 240, 190, 95);
                    disk(rgb, w, h, bx, by - 6.0f, 2.0f, 255, 245, 200);
                }
            }
        }
    }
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
    char tmp[] = "/tmp/swarm-frame-base.ppm";
    if (!frame_write_ppm(tmp, world, scenario, step)) return 0;
    FILE *fp = fopen(tmp, "rb");
    if (!fp) return 0;
    int bw = 0, bh = 0;
    if (fscanf(fp, "P6\n%d %d\n255\n", &bw, &bh) != 2 || bw < 1 || bh < 1) {
        fclose(fp);
        return 0;
    }
    uint8_t *base = malloc((size_t)bw * (size_t)bh * 3u);
    if (!base) {
        fclose(fp);
        return 0;
    }
    size_t need = (size_t)bw * (size_t)bh * 3u;
    size_t got = fread(base, 1, need, fp);
    fclose(fp);
    if (got != need) {
        free(base);
        return 0;
    }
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
