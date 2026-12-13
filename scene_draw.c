#include "scene_draw.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "common.h"

static inline uint32_t hash_u32_2d(int x, int y) {
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

static inline float hash_f01(int x, int y) {
    return (float)(hash_u32_2d(x, y) & 1023u) * (1.0f / 1023.0f);
}

static inline float smooth_vnoise(float x, float y) {
    int xi = (int)floorf(x);
    int yi = (int)floorf(y);
    float fx = x - (float)xi;
    float fy = y - (float)yi;
    float ux = fx * fx * (3.0f - 2.0f * fx);
    float uy = fy * fy * (3.0f - 2.0f * fy);
    float v00 = hash_f01(xi,     yi);
    float v10 = hash_f01(xi + 1, yi);
    float v01 = hash_f01(xi,     yi + 1);
    float v11 = hash_f01(xi + 1, yi + 1);
    float a = v00 + (v10 - v00) * ux;
    float b = v01 + (v11 - v01) * ux;
    return a + (b - a) * uy;
}

static inline float fbm3(float x, float y) {
    float v = 0.0f;
    v += 0.56f * smooth_vnoise(x, y);
    v += 0.29f * smooth_vnoise(x * 2.07f + 13.7f, y * 2.07f - 7.3f);
    v += 0.15f * smooth_vnoise(x * 4.21f - 5.1f,  y * 4.21f + 19.4f);
    return v;
}

/* Shared software 2D canvas rasterizer (RGB24 bpp=3 and RGBA32 bpp=4) */
void soft_canvas_blend(const SoftCanvas *c, int x, int y,
                       uint8_t r, uint8_t g, uint8_t b, float a) {
    if (!c || !c->buf || x < 0 || y < 0 || x >= c->w || y >= c->h || a <= 0.0f) return;
    if (c->bpp == 3) {
        scene_rgb_blend(c->buf, c->w, c->h, x, y, r, g, b, a);
        return;
    }
    float sa = clamp01(a);
    uint8_t *p = c->buf + ((size_t)y * (size_t)c->w + (size_t)x) * 4u;
    float da = (float)p[3] * (1.0f / 255.0f);
    float out_a = sa + da * (1.0f - sa);
    if (out_a <= 1e-5f) return;
    float inv = 1.0f / out_a;
    p[0] = clamp255(((float)r * sa + (float)p[0] * da * (1.0f - sa)) * inv);
    p[1] = clamp255(((float)g * sa + (float)p[1] * da * (1.0f - sa)) * inv);
    p[2] = clamp255(((float)b * sa + (float)p[2] * da * (1.0f - sa)) * inv);
    p[3] = clamp255(out_a * 255.0f);
}

int soft_point_in_poly(const float *xs, const float *ys, int n, float px, float py) {
    int inside = 0;
    for (int i = 0, j = n - 1; i < n; j = i++) {
        float yi = ys[i], yj = ys[j];
        if ((yi > py) != (yj > py)) {
            float x_int = xs[i] + (py - yi) * (xs[j] - xs[i]) / (yj - yi);
            if (px < x_int) inside = !inside;
        }
    }
    return inside;
}

void soft_canvas_fill_poly(const SoftCanvas *c, const float *xs, const float *ys, int n,
                           uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (!c || !c->buf || !xs || !ys || n < 3 || a == 0) return;
    float minx = xs[0], maxx = xs[0], miny = ys[0], maxy = ys[0];
    for (int i = 1; i < n; ++i) {
        if (xs[i] < minx) minx = xs[i];
        if (xs[i] > maxx) maxx = xs[i];
        if (ys[i] < miny) miny = ys[i];
        if (ys[i] > maxy) maxy = ys[i];
    }
    int x0 = clampi((int)floorf(minx) - 1, 0, c->w - 1);
    int x1 = clampi((int)ceilf(maxx) + 1,  0, c->w - 1);
    int y0 = clampi((int)floorf(miny) - 1, 0, c->h - 1);
    int y1 = clampi((int)ceilf(maxy) + 1,  0, c->h - 1);
    float fa = (float)a * (1.0f / 255.0f);
    static const float OFF[2] = { 0.25f, 0.75f };
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            int hits = 0;
            for (int sy = 0; sy < 2; ++sy) {
                for (int sx = 0; sx < 2; ++sx) {
                    hits += soft_point_in_poly(xs, ys, n, (float)x + OFF[sx], (float)y + OFF[sy]);
                }
            }
            if (hits > 0) soft_canvas_blend(c, x, y, r, g, b, fa * ((float)hits * 0.25f));
        }
    }
}

void soft_canvas_fill_rect(const SoftCanvas *c, float x, float y, float rw, float rh,
                           uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (!c || !c->buf || rw <= 0.0f || rh <= 0.0f || a == 0) return;
    int x0 = clampi((int)floorf(x),      0, c->w);
    int x1 = clampi((int)ceilf(x + rw),  0, c->w);
    int y0 = clampi((int)floorf(y),      0, c->h);
    int y1 = clampi((int)ceilf(y + rh),  0, c->h);
    float fa = (float)a * (1.0f / 255.0f);
    for (int py = y0; py < y1; ++py) {
        for (int px = x0; px < x1; ++px) {
            soft_canvas_blend(c, px, py, r, g, b, fa);
        }
    }
}

void soft_canvas_stroke_rect(const SoftCanvas *c, float x, float y, float rw, float rh,
                             float thick, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (thick <= 0.0f || a == 0) return;
    soft_canvas_fill_rect(c, x, y, rw, thick, r, g, b, a);
    soft_canvas_fill_rect(c, x, y + rh - thick, rw, thick, r, g, b, a);
    soft_canvas_fill_rect(c, x, y, thick, rh, r, g, b, a);
    soft_canvas_fill_rect(c, x + rw - thick, y, thick, rh, r, g, b, a);
}

void soft_canvas_fill_circle(const SoftCanvas *c, float cx, float cy, float rad,
                             uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (!c || !c->buf || rad <= 0.0f || a == 0) return;
    int x0 = clampi((int)floorf(cx - rad - 1.5f), 0, c->w - 1);
    int x1 = clampi((int)ceilf(cx + rad + 1.5f),  0, c->w - 1);
    int y0 = clampi((int)floorf(cy - rad - 1.5f), 0, c->h - 1);
    int y1 = clampi((int)ceilf(cy + rad + 1.5f),  0, c->h - 1);
    float fa = (float)a * (1.0f / 255.0f);
    for (int y = y0; y <= y1; ++y) {
        float dy = (float)y + 0.5f - cy;
        for (int x = x0; x <= x1; ++x) {
            float dx = (float)x + 0.5f - cx;
            float d = sqrtf(dx * dx + dy * dy);
            if (d < rad + 0.75f) {
                float cov = clamp01(rad + 0.75f - d);
                soft_canvas_blend(c, x, y, r, g, b, fa * cov);
            }
        }
    }
}

static void sc_pt_poly(void *v, const float *xs, const float *ys, int n,
                       uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    soft_canvas_fill_poly((const SoftCanvas *)v, xs, ys, n, r, g, b, a);
}
static void sc_pt_rect(void *v, float x, float y, float w, float h,
                       uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    soft_canvas_fill_rect((const SoftCanvas *)v, x, y, w, h, r, g, b, a);
}
static void sc_pt_srect(void *v, float x, float y, float w, float h, float t,
                        uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    soft_canvas_stroke_rect((const SoftCanvas *)v, x, y, w, h, t, r, g, b, a);
}
static void sc_pt_circ(void *v, float cx, float cy, float rad,
                       uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    soft_canvas_fill_circle((const SoftCanvas *)v, cx, cy, rad, r, g, b, a);
}

PortraitDrawOps soft_canvas_portrait_ops(SoftCanvas *c) {
    PortraitDrawOps ops = { c, sc_pt_poly, sc_pt_rect, sc_pt_srect, sc_pt_circ };
    return ops;
}

/* Visual-only perturbed elevation (meters) so smooth Gaussian hills become organic ridges */
static inline float sample_visual_z(World *world, float wx, float wy, float *out_phys_z) {
    float z = 0.0f;
    world_sample_terrain(world, wx, wy, &z, NULL, NULL);
    if (out_phys_z) *out_phys_z = z;
    float n_macro = fbm3(wx * 0.014f + 3.1f, wy * 0.014f + 7.9f) - 0.5f;
    float n_ridge = fbm3(wx * 0.042f - 11.2f, wy * 0.042f + 4.6f) - 0.5f;
    /* Preserve flat valley readability while giving hills craggy natural strata */
    float amp = 0.14f + 0.42f * clamp01(z / 2.2f);
    return z + n_macro * amp * 1.35f + n_ridge * amp * 0.55f;
}

/* Fast bilinear lookup from precomputed heightfield grid */
static inline float sample_grid_bilerp(const float *grid, int gw, int gh, float wx, float wy) {
    float gx = wx * ((float)(gw - 1) / (float)WIN_WIDTH);
    float gy = wy * ((float)(gh - 1) / (float)WIN_HEIGHT);
    if (gx < 0.0f) gx = 0.0f;
    if (gy < 0.0f) gy = 0.0f;
    if (gx > (float)(gw - 1) - 1e-4f) gx = (float)(gw - 1) - 1e-4f;
    if (gy > (float)(gh - 1) - 1e-4f) gy = (float)(gh - 1) - 1e-4f;
    int ix = (int)gx;
    int iy = (int)gy;
    float fx = gx - (float)ix;
    float fy = gy - (float)iy;
    int i00 = iy * gw + ix;
    float v00 = grid[i00];
    float v10 = grid[i00 + 1];
    float v01 = grid[i00 + gw];
    float v11 = grid[i00 + gw + 1];
    float a = v00 + (v10 - v00) * fx;
    float b = v01 + (v11 - v01) * fx;
    return a + (b - a) * fy;
}

typedef struct {
    float x, y, r;
    int kind; /* 0 = cypress/olive scrub cluster, 1 = weathered boulder */
    uint8_t shade;
} MapProp;

static int box_is_castle_wall(const World *world, const WallBox *wb, uint8_t *out_is_keep) {
    int n = world_castle_wall_count(world);
    for (int i = 0; i < n; ++i) {
        WorldCastleWall cw;
        if (world_castle_wall_info(world, i, &cw)) {
            if (fabsf(cw.x0 - wb->x0) < 3.0f && fabsf(cw.y0 - wb->y0) < 3.0f &&
                fabsf(cw.x1 - wb->x1) < 3.0f && fabsf(cw.y1 - wb->y1) < 3.0f) {
                if (out_is_keep) *out_is_keep = cw.is_keep;
                return 1;
            }
        }
    }
    return 0;
}

/* Shared cached painted 2.5D diorama terrain + lakes + medieval castle walls + bushes/trunks RGB baker. */
const uint8_t *scene_get_baked_terrain(World *world, int w, int h, uint64_t *out_version) {
    static uint8_t *t_cache = NULL;
    static int t_w = 0, t_h = 0;
    static const World *t_world = NULL;
    static uint64_t t_epoch = 0;
    static float t_sig = -1.0f;
    static size_t t_wall_n = (size_t)-1;
    static uint64_t t_ver = 0;

    if (!world || w < 8 || h < 8) return NULL;

    float z0 = 0.0f, z1 = 0.0f, z2 = 0.0f, z3 = 0.0f, z4 = 0.0f, z5 = 0.0f;
    world_sample_terrain(world, (float)WIN_WIDTH * 0.25f, (float)WIN_HEIGHT * 0.50f, &z0, NULL, NULL);
    world_sample_terrain(world, (float)WIN_WIDTH * 0.50f, (float)WIN_HEIGHT * 0.50f, &z1, NULL, NULL);
    world_sample_terrain(world, (float)WIN_WIDTH * 0.75f, (float)WIN_HEIGHT * 0.50f, &z2, NULL, NULL);
    world_sample_terrain(world, (float)WIN_WIDTH * 0.65f, (float)WIN_HEIGHT * 0.30f, &z3, NULL, NULL);
    world_sample_terrain(world, (float)WIN_WIDTH * 0.65f, (float)WIN_HEIGHT * 0.70f, &z4, NULL, NULL);
    world_sample_terrain(world, (float)WIN_WIDTH * 0.50f, (float)WIN_HEIGHT * 0.20f, &z5, NULL, NULL);
    Walls *walls = world_walls(world);
    size_t wall_n = walls ? walls->count : 0;
    uint64_t l_epoch = world_landscape_epoch(world);
    float sig = z0 * 13.0f + z1 * 37.0f + z2 * 71.0f + z3 * 113.0f + z4 * 157.0f + z5 * 193.0f;
    if (walls && wall_n > 0) {
        sig += walls->x1[0] * 0.31f + walls->y1[0] * 0.47f + walls->x2[wall_n - 1] * 0.19f;
    }

    if (!t_cache || t_w != w || t_h != h || t_world != world || t_epoch != l_epoch ||
        fabsf(t_sig - sig) > 1e-4f || t_wall_n != wall_n) {
        uint8_t *nb = realloc(t_cache, (size_t)w * (size_t)h * 3u);
        if (!nb) return NULL;
        t_cache = nb;
        t_w = w; t_h = h; t_world = world; t_epoch = l_epoch; t_sig = sig; t_wall_n = wall_n;
        t_ver++;

        WallBox boxes[64];
        uint8_t box_is_castle[64];
        uint8_t box_is_keep[64];
        int nboxes = walls_extract_boxes(walls, boxes, 64);
        for (int bi = 0; bi < nboxes; ++bi) {
            box_is_keep[bi] = 0;
            box_is_castle[bi] = (uint8_t)box_is_castle_wall(world, &boxes[bi], &box_is_keep[bi]);
        }
        int terrain_on = world_terrain_enabled(world);
        int has_feats  = world_has_landscape_features(world);
        int n_towers   = world_castle_tower_count(world);
        WorldCastleTower towers[WORLD_MAX_CASTLE_TOWERS];
        for (int ti = 0; ti < n_towers; ++ti) world_castle_tower_info(world, ti, &towers[ti]);

        /* Precompute smooth physical height, visual height, water depth & road/forest masks on 240x150 grid */
        enum { GW = 240, GH = 150 };
        float *pgrid = malloc((size_t)GW * (size_t)GH * sizeof(float));
        float *vgrid = malloc((size_t)GW * (size_t)GH * sizeof(float));
        float *wgrid = malloc((size_t)GW * (size_t)GH * sizeof(float));
        float *rgrid = malloc((size_t)GW * (size_t)GH * sizeof(float));
        float *fgrid = malloc((size_t)GW * (size_t)GH * sizeof(float));
        if (pgrid && vgrid && wgrid && rgrid && fgrid) {
#ifdef _OPENMP
            #pragma omp parallel for schedule(static)
#endif
            for (int gy = 0; gy < GH; ++gy) {
                float wy = (float)gy * ((float)WIN_HEIGHT / (float)(GH - 1));
                for (int gx = 0; gx < GW; ++gx) {
                    float wx = (float)gx * ((float)WIN_WIDTH / (float)(GW - 1));
                    float pz = 0.0f;
                    float vz = terrain_on ? sample_visual_z(world, wx, wy, &pz) : 0.0f;
                    float wd = world_water_depth_at(world, wx, wy);
                    uint8_t tt = world_terrain_type_at(world, wx, wy);
                    pgrid[gy * GW + gx] = pz;
                    vgrid[gy * GW + gx] = vz;
                    wgrid[gy * GW + gx] = wd;
                    rgrid[gy * GW + gx] = (tt == TERRAIN_ROAD) ? 1.0f : 0.0f;
                    fgrid[gy * GW + gx] = (tt == TERRAIN_FOREST) ? 1.0f : 0.0f;
                }
            }
            /* 1-pass box blur on rgrid & fgrid so roads and forest floors taper organically with zero stair-stepping */
            float *tmp = malloc((size_t)GW * (size_t)GH * sizeof(float));
            if (tmp) {
                for (int gy = 1; gy < GH - 1; ++gy) {
                    for (int gx = 1; gx < GW - 1; ++gx) {
                        int i = gy * GW + gx;
                        tmp[i] = (rgrid[i] * 4.0f + rgrid[i - 1] + rgrid[i + 1] + rgrid[i - GW] + rgrid[i + GW] +
                                  rgrid[i - GW - 1] + rgrid[i - GW + 1] + rgrid[i + GW - 1] + rgrid[i + GW + 1]) * (1.0f / 12.0f);
                    }
                }
                for (int gy = 1; gy < GH - 1; ++gy) {
                    for (int gx = 1; gx < GW - 1; ++gx) rgrid[gy * GW + gx] = tmp[gy * GW + gx];
                }
                for (int gy = 1; gy < GH - 1; ++gy) {
                    for (int gx = 1; gx < GW - 1; ++gx) {
                        int i = gy * GW + gx;
                        tmp[i] = (fgrid[i] * 4.0f + fgrid[i - 1] + fgrid[i + 1] + fgrid[i - GW] + fgrid[i + GW]) * 0.125f;
                    }
                }
                for (int gy = 1; gy < GH - 1; ++gy) {
                    for (int gx = 1; gx < GW - 1; ++gx) fgrid[gy * GW + gx] = tmp[gy * GW + gx];
                }
                free(tmp);
            }
        }

        /* Deterministic perimeter scrub & boulders when map has few explicit props */
        MapProp props[96];
        int nprops = 0;
        for (int pi = 0; pi < 96 && nprops < 64; ++pi) {
            uint32_t h1 = hash_u32_2d(pi * 17 + 3, (int)(sig * 10.0f) + (int)(l_epoch & 1023u) + 91);
            uint32_t h2 = hash_u32_2d(pi * 31 + 19, 409);
            float px = 16.0f + (float)(h1 & 1023u) * ((float)(WIN_WIDTH - 32) / 1023.0f);
            float py = 16.0f + (float)((h1 >> 10) & 1023u) * ((float)(WIN_HEIGHT - 32) / 1023.0f);
            if (world_water_depth_at(world, px, py) > 0.02f) continue;
            float edge_d = fminf(fminf(px, (float)WIN_WIDTH - px), fminf(py, (float)WIN_HEIGHT - py));
            int near_wall = 0;
            int inside_any = 0;
            for (int bi = 0; bi < nboxes; ++bi) {
                float bdx = fmaxf(fmaxf(boxes[bi].x0 - px, 0.0f), px - boxes[bi].x1);
                float bdy = fmaxf(fmaxf(boxes[bi].y0 - py, 0.0f), py - boxes[bi].y1);
                float bd = sqrtf(bdx * bdx + bdy * bdy);
                if (bd < 6.0f) inside_any = 1;
                if (bd >= 6.0f && bd < 26.0f) near_wall = 1;
            }
            if (inside_any) continue;
            if (edge_d > 52.0f && !near_wall) continue;
            props[nprops].x = px;
            props[nprops].y = py;
            props[nprops].r = 3.5f + (float)(h2 & 255u) * (4.5f / 255.0f);
            props[nprops].kind = (near_wall || ((h2 >> 8) & 3u) == 0u) ? 1 : 0;
            props[nprops].shade = (uint8_t)((h2 >> 12) & 255u);
            nprops++;
        }

        /* Sun direction (golden hour NW sun casting warm light + SE shadows) */
        const float sun_x = -0.60f;
        const float sun_y = -0.56f;
        const float sun_z =  0.57f;
        const float sx_scale = (float)WIN_WIDTH  / (float)w;
        const float sy_scale = (float)WIN_HEIGHT / (float)h;

#ifdef _OPENMP
        #pragma omp parallel for schedule(static)
#endif
        for (int y = 0; y < h; ++y) {
            float wy = ((float)y + 0.5f) * sy_scale;
            for (int x = 0; x < w; ++x) {
                float wx = ((float)x + 0.5f) * sx_scale;

                float phys_z = (terrain_on && pgrid) ? sample_grid_bilerp(pgrid, GW, GH, wx, wy) : 0.0f;
                float zc     = (terrain_on && vgrid) ? sample_grid_bilerp(vgrid, GW, GH, wx, wy) : 0.0f;
                float wdepth = wgrid ? sample_grid_bilerp(wgrid, GW, GH, wx, wy) : 0.0f;
                float rmask  = rgrid ? sample_grid_bilerp(rgrid, GW, GH, wx, wy) : 0.0f;
                float fmask  = fgrid ? sample_grid_bilerp(fgrid, GW, GH, wx, wy) : 0.0f;
                uint8_t surf = world_terrain_type_at(world, wx, wy);

                /* Fast grid finite-difference surface normal */
                float eps = 4.5f;
                float gx = 0.0f, gy = 0.0f;
                if (terrain_on && vgrid) {
                    float zx1 = sample_grid_bilerp(vgrid, GW, GH, wx + eps, wy);
                    float zx0 = sample_grid_bilerp(vgrid, GW, GH, wx - eps, wy);
                    float zy1 = sample_grid_bilerp(vgrid, GW, GH, wx, wy + eps);
                    float zy0 = sample_grid_bilerp(vgrid, GW, GH, wx, wy - eps);
                    gx = (zx1 - zx0) * (1.0f / (2.0f * eps)) * 12.0f;
                    gy = (zy1 - zy0) * (1.0f / (2.0f * eps)) * 12.0f;
                }
                float inv_n = 1.0f / sqrtf(gx * gx + gy * gy + 1.0f);
                float nx = -gx * inv_n;
                float ny = -gy * inv_n;
                float nz =  inv_n;
                float slope = sqrtf(gx * gx + gy * gy);

                /* Organic biome variation */
                float n_biome = smooth_vnoise(wx * 0.008f + 21.4f, wy * 0.008f - 9.2f) * 0.65f +
                                smooth_vnoise(wx * 0.019f - 6.1f,  wy * 0.019f + 12.3f) * 0.35f;
                float n_clump = smooth_vnoise(wx * 0.052f - 4.7f,  wy * 0.052f + 17.1f);
                float n_fine  = smooth_vnoise(wx * 0.24f, wy * 0.24f);
                float grain   = (hash_f01(x, y) - 0.5f);

                float elev = clamp01(phys_z / 3.4f);

                /* Lowland verdant sage-olive meadow */
                float lr = 90.0f  + n_biome * 22.0f + (n_clump - 0.5f) * 18.0f;
                float lg = 112.0f + n_biome * 16.0f + (n_clump - 0.5f) * 20.0f;
                float lb = 72.0f  + n_biome * 10.0f + (n_clump - 0.5f) * 12.0f;

                /* Sun-warmed autumn steppe / highland plateau */
                float hr = 178.0f + (n_clump - 0.5f) * 24.0f;
                float hg = 156.0f + (n_clump - 0.5f) * 20.0f;
                float hb = 108.0f + (n_clump - 0.5f) * 14.0f;

                float ht = clamp01(elev * 1.15f + (n_biome - 0.5f) * 0.24f);
                float br = lr + (hr - lr) * ht;
                float bg = lg + (hg - lg) * ht;
                float bb = lb + (hb - lb) * ht;

                /* Smooth woodland humus / moss ground darkening under forest canopies */
                if (fmask > 0.02f) {
                    float fm = clamp01(fmask) * (0.34f + 0.14f * n_clump);
                    br = br * (1.0f - fm) + 52.0f * fm;
                    bg = bg * (1.0f - fm) + 68.0f * fm;
                    bb = bb * (1.0f - fm) + 42.0f * fm;
                }

                /* Smooth organic packed dirt / sandstone campaign road */
                if (surf == TERRAIN_CASTLE_FLOOR) {
                    /* Medieval flagstone courtyard masonry with cut stone joints */
                    float fx_m = fmodf(wx, 14.0f);
                    float fy_m = fmodf(wy, 14.0f);
                    int row_i = (int)(wy / 14.0f);
                    float fx_off = fmodf(wx + (float)((row_i & 1) * 7), 14.0f);
                    int mortar = (fx_off < 1.3f || fy_m < 1.3f);
                    float tile_var = (hash_f01((int)(wx / 14.0f), row_i) - 0.5f) * 18.0f;
                    float cr = (mortar ? 86.0f : (134.0f + tile_var)) + (n_fine - 0.5f) * 12.0f;
                    float cg = (mortar ? 84.0f : (130.0f + tile_var)) + (n_fine - 0.5f) * 11.0f;
                    float cb = (mortar ? 78.0f : (119.0f + tile_var)) + (n_fine - 0.5f) * 10.0f;
                    (void)fx_m;
                    br = br * 0.14f + cr * 0.86f;
                    bg = bg * 0.14f + cg * 0.86f;
                    bb = bb * 0.14f + cb * 0.86f;
                } else if (rmask > 0.04f) {
                    float r_soft = clamp01((rmask - 0.08f) * 1.35f + (n_clump - 0.5f) * 0.22f);
                    float rm = r_soft * (0.72f + 0.14f * n_clump);
                    float rr = 156.0f + (n_fine - 0.5f) * 20.0f;
                    float rg = 136.0f + (n_fine - 0.5f) * 18.0f;
                    float rb = 102.0f + (n_fine - 0.5f) * 14.0f;
                    br = br * (1.0f - rm) + rr * rm;
                    bg = bg * (1.0f - rm) + rg * rm;
                    bb = bb * (1.0f - rm) + rb * rm;
                } else if (!has_feats) {
                    /* Legacy gentle dirt road when no explicit landscape features are present */
                    float road_y = (float)WIN_HEIGHT * 0.5f + sinf(wx * 0.008f) * 32.0f + (n_biome - 0.5f) * 28.0f;
                    float road_d = fabsf(wy - road_y);
                    float road_m = clamp01(1.0f - road_d / 28.0f) * clamp01(1.0f - elev * 1.4f);
                    road_m = road_m * road_m * (0.46f + 0.34f * n_clump);
                    br = br * (1.0f - road_m) + (146.0f + (n_fine - 0.5f) * 16.0f) * road_m;
                    bg = bg * (1.0f - road_m) + (130.0f + (n_fine - 0.5f) * 14.0f) * road_m;
                    bb = bb * (1.0f - road_m) + (98.0f  + (n_fine - 0.5f) * 10.0f) * road_m;
                }

                /* Exposed stratified rock on steep hill slopes */
                float rock_t = (surf == TERRAIN_CASTLE_FLOOR) ? 0.0f : clamp01((slope - 0.42f) / 0.55f);
                if (rock_t > 0.01f && wdepth <= 0.03f) {
                    float strata = sinf(zc * 11.0f + n_clump * 4.5f) * 0.5f + 0.5f;
                    float rr = 96.0f + strata * 34.0f + (n_fine - 0.5f) * 18.0f;
                    float rg = 90.0f + strata * 28.0f + (n_fine - 0.5f) * 16.0f;
                    float rb = 82.0f + strata * 20.0f + (n_fine - 0.5f) * 14.0f;
                    br = br * (1.0f - rock_t) + rr * rock_t;
                    bg = bg * (1.0f - rock_t) + rg * rock_t;
                    bb = bb * (1.0f - rock_t) + rb * rock_t;
                }

                /* Subtle grass & soil micro-dapple */
                float micro = (n_fine - 0.5f) * 8.5f + grain * 4.0f;
                br += micro; bg += micro * 1.05f; bb += micro * 0.85f;

                /* Lakes & Shoreline Water Rendering (beach rim -> turquoise shallows -> deep cobalt!) */
                int is_water = 0;
                if (wdepth > 0.005f) {
                    if (wdepth < 0.055f) {
                        /* Warm sandy/pebbly shoreline beach */
                        float bt = clamp01((wdepth - 0.005f) / 0.050f);
                        float sand_r = 166.0f + (n_fine - 0.5f) * 20.0f;
                        float sand_g = 152.0f + (n_fine - 0.5f) * 18.0f;
                        float sand_b = 114.0f + (n_fine - 0.5f) * 14.0f;
                        br = br * (1.0f - bt * 0.78f) + sand_r * (bt * 0.78f);
                        bg = bg * (1.0f - bt * 0.78f) + sand_g * (bt * 0.78f);
                        bb = bb * (1.0f - bt * 0.78f) + sand_b * (bt * 0.78f);
                    } else {
                        is_water = 1;
                        float d_norm = clamp01((wdepth - 0.055f) / 1.45f);
                        float deep_t = clamp01((wdepth - 0.78f) / 0.30f);
                        /* Subtle wind-wave ripples & golden-hour caustics */
                        float rip1 = sinf(wx * 0.14f + wy * 0.06f + n_clump * 5.0f) * 0.5f + 0.5f;
                        float rip2 = sinf(wx * 0.07f - wy * 0.16f + n_biome * 4.0f) * 0.5f + 0.5f;
                        float spec = powf(rip1 * rip2, 3.2f);
                        /* Shallow sunlit turquoise-teal -> rich alpine cobalt-emerald deep water */
                        float sh_r = 66.0f,  sh_g = 148.0f, sh_b = 146.0f;
                        float dp_r = 22.0f,  dp_g = 62.0f,  dp_b = 104.0f;
                        float wr = sh_r + (dp_r - sh_r) * d_norm;
                        float wg = sh_g + (dp_g - sh_g) * d_norm;
                        float wb = sh_b + (dp_b - sh_b) * d_norm;
                        /* Darken slightly deeper past impassable contour so players read ford vs deep clearly */
                        wr *= (1.0f - 0.18f * deep_t);
                        wg *= (1.0f - 0.14f * deep_t);
                        wb *= (1.0f - 0.06f * deep_t);
                        /* Gentle shore foam halo right at water's edge + subtle contour at deep-water line */
                        float foam = clamp01(1.0f - (wdepth - 0.055f) / 0.11f) * 0.42f;
                        float deep_ring = expf(-powf((wdepth - 0.85f) / 0.06f, 2.0f)) * 0.14f;
                        wr += spec * 54.0f + foam * 135.0f - deep_ring * 30.0f;
                        wg += spec * 62.0f + foam * 125.0f - deep_ring * 20.0f;
                        wb += spec * 48.0f + foam * 95.0f  + deep_ring * 12.0f;
                        /* Soft shoreline blend */
                        float wa = clamp01((wdepth - 0.055f) / 0.08f);
                        br = br * (1.0f - wa) + wr * wa;
                        bg = bg * (1.0f - wa) + wg * wa;
                        bb = bb * (1.0f - wa) + wb * wa;
                    }
                }

                /* Fast grid-raymarched soft cast shadow from terrain ridges along NW sun vector */
                float shadow = 1.0f;
                if (terrain_on && pgrid) {
                    float ray_step = 10.0f;
                    float sun_rise = 0.040f;
                    for (int s = 1; s <= 10; ++s) {
                        float dist = (float)s * ray_step;
                        float rx = wx + sun_x * dist;
                        float ry = wy + sun_y * dist;
                        if (rx < 0.0f || ry < 0.0f || rx >= (float)WIN_WIDTH || ry >= (float)WIN_HEIGHT) break;
                        float rz = sample_grid_bilerp(pgrid, GW, GH, rx, ry);
                        float occl = rz - (phys_z + dist * sun_rise);
                        if (occl > 0.0f) {
                            float sh = 1.0f - clamp01(occl * 1.45f) * (1.0f - (float)s * 0.065f);
                            if (sh < shadow) shadow = sh;
                        }
                    }
                }

                /* Castle Tower Ground Cast Shadows & Base Ambient Occlusion */
                float wall_ao = 1.0f;
                for (int ti = 0; ti < n_towers; ++ti) {
                    const WorldCastleTower *tw = &towers[ti];
                    float tsx = wx - (tw->x + 15.0f);
                    float tsy = wy - (tw->y + 14.0f);
                    float tsd = (tw->shape == 1)
                                ? fmaxf(fabsf(tsx), fabsf(tsy))
                                : sqrtf(tsx * tsx + tsy * tsy);
                    if (tsd < tw->radius + 10.0f) {
                        float shk = 0.45f + 0.55f * clamp01((tsd - tw->radius * 0.72f) / 14.0f);
                        if (shk < shadow) shadow = shk;
                    }
                    float tdx = wx - tw->x;
                    float tdy = wy - tw->y;
                    float td = (tw->shape == 1)
                               ? fmaxf(fabsf(tdx), fabsf(tdy))
                               : sqrtf(tdx * tdx + tdy * tdy);
                    if (td >= tw->radius && td < tw->radius + 10.0f) {
                        float aok = 0.68f + 0.32f * clamp01((td - tw->radius) / 10.0f);
                        if (aok < wall_ao) wall_ao = aok;
                    }
                }

                /* 3D Extruded Medieval Castle Curtain Walls & Canyon Bastion Monoliths */
                int inside_wall = 0;
                for (int bi = 0; bi < nboxes; ++bi) {
                    const WallBox *wb = &boxes[bi];
                    float sh_ox = box_is_castle[bi] ? 18.0f : 16.0f;
                    float sh_oy = box_is_castle[bi] ? 16.0f : 15.0f;
                    float sx0 = wb->x0 + sh_ox, sy0 = wb->y0 + sh_oy;
                    float sx1 = wb->x1 + sh_ox, sy1 = wb->y1 + sh_oy;
                    float sdx = fmaxf(fmaxf(sx0 - wx, 0.0f), wx - sx1);
                    float sdy = fmaxf(fmaxf(sy0 - wy, 0.0f), wy - sy1);
                    float sdist = sqrtf(sdx * sdx + sdy * sdy);
                    if (sdist < 10.5f) {
                        float sh_k = 0.48f + 0.52f * clamp01(sdist / 10.5f);
                        if (sh_k < shadow) shadow = sh_k;
                    }
                    float bdx = fmaxf(fmaxf(wb->x0 - wx, 0.0f), wx - wb->x1);
                    float bdy = fmaxf(fmaxf(wb->y0 - wy, 0.0f), wy - wb->y1);
                    float bdist = sqrtf(bdx * bdx + bdy * bdy);
                    if (bdist > 0.0f && bdist < 11.0f) {
                        float ao_k = 0.68f + 0.32f * clamp01(bdist / 11.0f);
                        if (ao_k < wall_ao) wall_ao = ao_k;
                    }

                    if (box_is_castle[bi]) {
                        /* Crisp Architectural Medieval Stone Castle Curtain Wall with Battlements! */
                        if (wx >= wb->x0 - 0.5f && wx <= wb->x1 + 0.5f &&
                            wy >= wb->y0 - 0.5f && wy <= wb->y1 + 0.5f) {
                            inside_wall = 1;
                            float d_l = wx - wb->x0;
                            float d_r = wb->x1 - wx;
                            float d_t = wy - wb->y0;
                            float d_b = wb->y1 - wy;
                            float d_edge = fminf(fminf(d_l, d_r), fminf(d_t, d_b));
                            int horiz = (wb->x1 - wb->x0) >= (wb->y1 - wb->y0);

                            /* Coursed ashlar limestone blocks */
                            float along = horiz ? wx : wy;
                            float across = horiz ? wy : wx;
                            float blk = fmodf(along, 16.0f);
                            float cr = 152.0f, cg = 146.0f, cb = 136.0f;
                            if (box_is_keep[bi]) { cr = 138.0f; cg = 136.0f; cb = 132.0f; }
                            float rn = (smooth_vnoise(wx * 0.28f, wy * 0.28f) - 0.5f) * 20.0f;
                            cr += rn; cg += rn * 0.95f; cb += rn * 0.90f;

                            /* Crenellated merlons along outer rim & recessed stone parapet walkway */
                            int is_merlon = (d_edge < 5.5f) && (blk < 9.5f);
                            int is_walk   = (d_edge >= 5.5f);
                            float shade_w = 1.0f;
                            if (is_merlon) {
                                shade_w = 1.20f;
                                if (d_r < 5.5f || d_b < 5.5f) shade_w = 0.72f;
                                if (blk < 1.2f || blk > 8.4f) shade_w *= 0.78f;
                            } else if (is_walk) {
                                /* Recessed battlement parapet walk */
                                shade_w = 0.86f;
                                if (fmodf(along + 8.0f, 16.0f) < 1.3f || fmodf(across, 9.0f) < 1.1f) {
                                    shade_w *= 0.82f;
                                }
                            } else {
                                /* Embrasure gap between merlons */
                                shade_w = 0.64f;
                            }
                            if (d_edge < 1.4f) shade_w *= 0.54f;

                            br = cr * shade_w + grain * 4.0f;
                            bg = cg * shade_w + grain * 4.0f;
                            bb = cb * shade_w + grain * 3.5f;
                            break;
                        }
                    } else {
                        /* Craggy Natural Canyon Rock Bastion */
                        float crag = (smooth_vnoise(wx * 0.14f + 5.0f, wy * 0.14f - 3.0f) - 0.5f) * 3.8f;
                        if (wx >= wb->x0 - 1.5f + crag && wx <= wb->x1 + 1.5f + crag &&
                            wy >= wb->y0 - 1.5f + crag && wy <= wb->y1 + 1.5f + crag) {
                            inside_wall = 1;
                            float d_l = wx - (wb->x0 - 1.5f + crag);
                            float d_r = (wb->x1 + 1.5f + crag) - wx;
                            float d_t = wy - (wb->y0 - 1.5f + crag);
                            float d_b = (wb->y1 + 1.5f + crag) - wy;
                            float d_edge = fminf(fminf(d_l, d_r), fminf(d_t, d_b));

                            float rn1 = fbm3(wx * 0.09f + 1.3f, wy * 0.09f + 8.7f);
                            float rn2 = smooth_vnoise(wx * 0.38f, wy * 0.38f);
                            float crack = fabsf(sinf(wx * 0.18f + wy * 0.11f + rn1 * 6.5f));
                            float cleft = crack < 0.13f ? (0.65f + 0.35f * (crack / 0.13f)) : 1.0f;

                            float wr = (120.0f + rn1 * 38.0f + (rn2 - 0.5f) * 18.0f) * cleft;
                            float wg = (112.0f + rn1 * 32.0f + (rn2 - 0.5f) * 16.0f) * cleft;
                            float wb_c = (101.0f + rn1 * 24.0f + (rn2 - 0.5f) * 14.0f) * cleft;

                            float bevel = 1.0f;
                            if (d_edge < 7.5f) {
                                int is_nw = (d_l < 7.5f && d_l <= d_r) || (d_t < 7.5f && d_t <= d_b);
                                int is_se = (d_r < 7.5f && d_r <  d_l) || (d_b < 7.5f && d_b <  d_t);
                                if (is_se) {
                                    bevel = 0.46f + 0.44f * clamp01(d_edge / 7.5f);
                                } else if (is_nw) {
                                    bevel = 1.28f - 0.20f * clamp01(d_edge / 7.5f);
                                }
                            } else {
                                float moss = clamp01((rn1 - 0.56f) * 3.0f);
                                wr = wr * (1.0f - moss * 0.45f) + 84.0f * (moss * 0.45f);
                                wg = wg * (1.0f - moss * 0.45f) + 102.0f * (moss * 0.45f);
                                wb_c = wb_c * (1.0f - moss * 0.45f) + 70.0f * (moss * 0.45f);
                                bevel = 1.10f;
                            }
                            if (d_edge < 1.6f) bevel *= 0.58f;

                            br = wr * bevel + grain * 5.0f;
                            bg = wg * bevel + grain * 5.0f;
                            bb = wb_c * bevel + grain * 4.0f;
                            break;
                        }
                    }
                }

                /* Non-box standalone stone ramparts */
                if (!inside_wall && walls && walls->count > 0 && nboxes == 0) {
                    for (size_t wi = 0; wi < walls->count; ++wi) {
                        float sd = sqrtf(point_seg_dist_sq(wx - 7.0f, wy - 7.0f,
                                         walls->x1[wi], walls->y1[wi], walls->x2[wi], walls->y2[wi], NULL, NULL));
                        if (sd < 7.0f) {
                            float sk = 0.60f + 0.40f * clamp01(sd / 7.0f);
                            if (sk < shadow) shadow = sk;
                        }
                        float wd = sqrtf(point_seg_dist_sq(wx, wy,
                                         walls->x1[wi], walls->y1[wi], walls->x2[wi], walls->y2[wi], NULL, NULL));
                        if (wd < 4.2f) {
                            inside_wall = 1;
                            float rn = smooth_vnoise(wx * 0.35f, wy * 0.35f);
                            float rim = wd > 2.8f ? 0.68f : 1.08f;
                            br = (118.0f + rn * 28.0f) * rim;
                            bg = (112.0f + rn * 24.0f) * rim;
                            bb = (102.0f + rn * 20.0f) * rim;
                            break;
                        }
                    }
                }

                if (!inside_wall && !is_water) {
                    /* Golden-hour key light + cool blue-slate hemisphere ambient fill */
                    float ndotl = nx * sun_x + ny * sun_y + nz * sun_z;
                    float diff = clamp01(ndotl);
                    float direct = diff * shadow;

                    float lit_r = 0.48f + direct * 0.78f;
                    float lit_g = 0.51f + direct * 0.68f;
                    float lit_b = 0.56f + direct * 0.54f;

                    float valley_ao = (0.90f + 0.12f * elev) * wall_ao;
                    br *= lit_r * valley_ao;
                    bg *= lit_g * valley_ao;
                    bb *= lit_b * valley_ao;

                    /* Subtle antique-ink topographic contours */
                    if (terrain_on && phys_z > 0.35f && rock_t < 0.45f && surf != TERRAIN_CASTLE_FLOOR) {
                        float f1 = fabsf(phys_z - roundf(phys_z));
                        float band = 0.024f + slope * 0.028f;
                        if (f1 < band) {
                            float a = (1.0f - f1 / band) * 0.075f * (1.0f - rock_t);
                            br *= (1.0f - a);
                            bg *= (1.0f - a);
                            bb *= (1.0f - a);
                        }
                    }
                } else if (is_water) {
                    float wsh = 0.72f + 0.28f * shadow;
                    br *= wsh; bg *= wsh; bb *= wsh;
                }

                /* Soft cinematic warm-dark atmospheric vignette around battlefield edges */
                float vx = (wx / (float)WIN_WIDTH)  * 2.0f - 1.0f;
                float vy = (wy / (float)WIN_HEIGHT) * 2.0f - 1.0f;
                float r2 = vx * vx * 0.85f + vy * vy * 0.85f;
                float vig = 1.0f - clamp01((r2 - 0.52f) * 0.32f);
                br *= vig; bg *= vig; bb *= vig;

                /* Refined dark antique-bronze inner frame rule */
                float edge_px = fminf(fminf(wx, (float)WIN_WIDTH - wx),
                                      fminf(wy, (float)WIN_HEIGHT - wy));
                if (edge_px < 2.5f) {
                    br = br * 0.32f + 16.0f;
                    bg = bg * 0.32f + 18.0f;
                    bb = bb * 0.32f + 22.0f;
                } else if (edge_px >= 4.5f && edge_px <= 6.0f) {
                    br = br * 0.68f + 56.0f;
                    bg = bg * 0.68f + 46.0f;
                    bb = bb * 0.68f + 28.0f;
                }

                size_t idx = ((size_t)y * (size_t)w + (size_t)x) * 3u;
                t_cache[idx]     = (uint8_t)clamp255(br);
                t_cache[idx + 1] = (uint8_t)clamp255(bg);
                t_cache[idx + 2] = (uint8_t)clamp255(bb);
            }
        }

        /* Stamp painterly perimeter boulders & scrub */
        for (int pi = 0; pi < nprops; ++pi) {
            const MapProp *mp = &props[pi];
            float pcx = mp->x / sx_scale;
            float pcy = mp->y / sy_scale;
            float prx = mp->r / sx_scale;
            float pry = mp->r / sy_scale;
            int bx0 = (int)floorf(pcx - prx * 1.8f);
            int bx1 = (int)ceilf(pcx + prx * 2.2f);
            int by0 = (int)floorf(pcy - pry * 1.8f);
            int by1 = (int)ceilf(pcy + pry * 2.2f);
            if (bx0 < 3) bx0 = 3;
            if (by0 < 3) by0 = 3;
            if (bx1 >= w - 3) bx1 = w - 4;
            if (by1 >= h - 3) by1 = h - 4;
            float sv = (float)mp->shade * (1.0f / 255.0f);
            for (int py = by0; py <= by1; ++py) {
                for (int px = bx0; px <= bx1; ++px) {
                    float dx = ((float)px - pcx) / prx;
                    float dy = ((float)py - pcy) / pry;
                    float sdx = dx - 0.55f, sdy = dy - 0.50f;
                    float sd = sqrtf(sdx * sdx + sdy * sdy);
                    if (sd < 1.05f) {
                        float sa = (1.0f - sd / 1.05f) * 0.34f;
                        size_t idx = ((size_t)py * (size_t)w + (size_t)px) * 3u;
                        t_cache[idx]     = (uint8_t)((float)t_cache[idx]     * (1.0f - sa));
                        t_cache[idx + 1] = (uint8_t)((float)t_cache[idx + 1] * (1.0f - sa));
                        t_cache[idx + 2] = (uint8_t)((float)t_cache[idx + 2] * (1.0f - sa));
                    }
                    float ang = atan2f(dy, dx);
                    float lobe = (mp->kind == 0)
                                 ? (0.86f + 0.16f * sinf(ang * 5.0f + sv * 6.28f))
                                 : (0.84f + 0.14f * cosf(ang * 3.0f + sv * 6.28f));
                    float d = sqrtf(dx * dx + dy * dy) / lobe;
                    if (d < 1.0f) {
                        float cov = clamp01((1.0f - d) * 3.2f);
                        float lit = clamp01(0.55f - dx * 0.38f - dy * 0.36f + (1.0f - d) * 0.25f);
                        float cr, cg, cb;
                        if (mp->kind == 0) {
                            cr = 46.0f + lit * 48.0f + sv * 12.0f;
                            cg = 64.0f + lit * 56.0f + sv * 10.0f;
                            cb = 38.0f + lit * 28.0f;
                        } else {
                            cr = 86.0f + lit * 68.0f + sv * 10.0f;
                            cg = 82.0f + lit * 62.0f + sv * 8.0f;
                            cb = 74.0f + lit * 52.0f + sv * 6.0f;
                        }
                        size_t idx = ((size_t)py * (size_t)w + (size_t)px) * 3u;
                        t_cache[idx]     = (uint8_t)clamp255((float)t_cache[idx]     * (1.0f - cov) + cr * cov);
                        t_cache[idx + 1] = (uint8_t)clamp255((float)t_cache[idx + 1] * (1.0f - cov) + cg * cov);
                        t_cache[idx + 2] = (uint8_t)clamp255((float)t_cache[idx + 2] * (1.0f - cov) + cb * cov);
                    }
                }
            }
        }

        /* Stamp physical tactical Bushes (multi-lobed dappled bramble thickets on ground layer) */
        int nbushes = world_bush_count(world);
        for (int bi = 0; bi < nbushes; ++bi) {
            WorldBush bsh;
            if (!world_bush_info(world, bi, &bsh)) continue;
            float pcx = bsh.x / sx_scale;
            float pcy = bsh.y / sy_scale;
            float prx = bsh.radius / sx_scale;
            float pry = bsh.radius / sy_scale;
            int bx0 = (int)floorf(pcx - prx * 1.4f), bx1 = (int)ceilf(pcx + prx * 1.8f);
            int by0 = (int)floorf(pcy - pry * 1.4f), by1 = (int)ceilf(pcy + pry * 1.8f);
            if (bx0 < 3) bx0 = 3;
            if (by0 < 3) by0 = 3;
            if (bx1 >= w - 3) bx1 = w - 4;
            if (by1 >= h - 3) by1 = h - 4;
            float sv = (float)bsh.shade * (1.0f / 255.0f);
            for (int py = by0; py <= by1; ++py) {
                for (int px = bx0; px <= bx1; ++px) {
                    float dx = ((float)px - pcx) / prx;
                    float dy = ((float)py - pcy) / pry;
                    float sdx = dx - 0.35f, sdy = dy - 0.32f;
                    float sd = sqrtf(sdx * sdx + sdy * sdy);
                    if (sd < 1.05f) {
                        float sa = (1.0f - sd / 1.05f) * 0.32f;
                        size_t idx = ((size_t)py * (size_t)w + (size_t)px) * 3u;
                        t_cache[idx]     = (uint8_t)((float)t_cache[idx]     * (1.0f - sa));
                        t_cache[idx + 1] = (uint8_t)((float)t_cache[idx + 1] * (1.0f - sa));
                        t_cache[idx + 2] = (uint8_t)((float)t_cache[idx + 2] * (1.0f - sa));
                    }
                    float ang = atan2f(dy, dx);
                    float lobe = 0.80f + 0.18f * sinf(ang * 5.0f + sv * 6.28f)
                                       + 0.08f * cosf(ang * 9.0f - sv * 4.0f);
                    float d = sqrtf(dx * dx + dy * dy) / lobe;
                    if (d < 1.0f) {
                        float dapple = smooth_vnoise((float)px * 0.28f + sv * 17.0f, (float)py * 0.28f);
                        float cov = clamp01((1.0f - d) * 2.6f) * (0.68f + 0.26f * dapple);
                        float lit = clamp01(0.50f - dx * 0.35f - dy * 0.35f + dapple * 0.30f);
                        float cr = 44.0f + lit * 56.0f + sv * 14.0f;
                        float cg = 72.0f + lit * 68.0f + sv * 10.0f;
                        float cb = 34.0f + lit * 26.0f;
                        size_t idx = ((size_t)py * (size_t)w + (size_t)px) * 3u;
                        t_cache[idx]     = (uint8_t)clamp255((float)t_cache[idx]     * (1.0f - cov) + cr * cov);
                        t_cache[idx + 1] = (uint8_t)clamp255((float)t_cache[idx + 1] * (1.0f - cov) + cg * cov);
                        t_cache[idx + 2] = (uint8_t)clamp255((float)t_cache[idx + 2] * (1.0f - cov) + cb * cov);
                    }
                }
            }
        }

        /* Stamp physical Tree SE Canopy Shadows & Solid Brown Trunks on ground layer */
        int ntrees = world_tree_count(world);
        for (int ti = 0; ti < ntrees; ++ti) {
            WorldTree tr;
            if (!world_tree_info(world, ti, &tr)) continue;
            /* Canopy cast shadow offset SE (+canopy_r*0.48, +canopy_r*0.42) */
            float sh_cx = (tr.x + tr.canopy_r * 0.48f) / sx_scale;
            float sh_cy = (tr.y + tr.canopy_r * 0.42f) / sy_scale;
            float sh_rx = (tr.canopy_r * 1.05f) / sx_scale;
            float sh_ry = (tr.canopy_r * 0.92f) / sy_scale;
            int sx0 = (int)floorf(sh_cx - sh_rx), sx1 = (int)ceilf(sh_cx + sh_rx);
            int sy0 = (int)floorf(sh_cy - sh_ry), sy1 = (int)ceilf(sh_cy + sh_ry);
            if (sx0 < 3) sx0 = 3;
            if (sy0 < 3) sy0 = 3;
            if (sx1 >= w - 3) sx1 = w - 4;
            if (sy1 >= h - 3) sy1 = h - 4;
            for (int py = sy0; py <= sy1; ++py) {
                for (int px = sx0; px <= sx1; ++px) {
                    float dx = ((float)px - sh_cx) / sh_rx;
                    float dy = ((float)py - sh_cy) / sh_ry;
                    float d = sqrtf(dx * dx + dy * dy);
                    if (d < 1.0f) {
                        float sa = (1.0f - d * d) * 0.34f;
                        size_t idx = ((size_t)py * (size_t)w + (size_t)px) * 3u;
                        t_cache[idx]     = (uint8_t)((float)t_cache[idx]     * (1.0f - sa));
                        t_cache[idx + 1] = (uint8_t)((float)t_cache[idx + 1] * (1.0f - sa));
                        t_cache[idx + 2] = (uint8_t)((float)t_cache[idx + 2] * (1.0f - sa));
                    }
                }
            }
            /* Solid bark trunk circle at exact physical (tr.x, tr.y, tr.trunk_r) */
            float tcx = tr.x / sx_scale;
            float tcy = tr.y / sy_scale;
            float trx = fmaxf(2.0f, tr.trunk_r / sx_scale);
            float try_ = fmaxf(2.0f, tr.trunk_r / sy_scale);
            int bx0 = (int)floorf(tcx - trx - 2.0f), bx1 = (int)ceilf(tcx + trx + 2.0f);
            int by0 = (int)floorf(tcy - try_ - 2.0f), by1 = (int)ceilf(tcy + try_ + 2.0f);
            if (bx0 < 3) bx0 = 3;
            if (by0 < 3) by0 = 3;
            if (bx1 >= w - 3) bx1 = w - 4;
            if (by1 >= h - 3) by1 = h - 4;
            for (int py = by0; py <= by1; ++py) {
                for (int px = bx0; px <= bx1; ++px) {
                    float dx = ((float)px - tcx) / trx;
                    float dy = ((float)py - tcy) / try_;
                    float d = sqrtf(dx * dx + dy * dy);
                    if (d < 1.15f) {
                        float cov = clamp01((1.15f - d) * 2.8f);
                        float lit = clamp01(0.55f - dx * 0.4f - dy * 0.4f);
                        float cr = 56.0f + lit * 44.0f;
                        float cg = 38.0f + lit * 28.0f;
                        float cb = 24.0f + lit * 16.0f;
                        size_t idx = ((size_t)py * (size_t)w + (size_t)px) * 3u;
                        t_cache[idx]     = (uint8_t)clamp255((float)t_cache[idx]     * (1.0f - cov) + cr * cov);
                        t_cache[idx + 1] = (uint8_t)clamp255((float)t_cache[idx + 1] * (1.0f - cov) + cg * cov);
                        t_cache[idx + 2] = (uint8_t)clamp255((float)t_cache[idx + 2] * (1.0f - cov) + cb * cov);
                    }
                }
            }
        }

        free(pgrid);
        free(vgrid);
        free(wgrid);
        free(rgrid);
        free(fgrid);
    }
    if (out_version) *out_version = t_ver;
    return t_cache;
}

static uint8_t *prep_layer_buf(uint8_t **buf, int *bw, int *bh, int w, int h,
                               const uint8_t *base_rgb, uint8_t bg_r, uint8_t bg_g, uint8_t bg_b) {
    if (!*buf || *bw != w || *bh != h) {
        uint8_t *nb = realloc(*buf, (size_t)w * (size_t)h * 3u);
        if (!nb) return NULL;
        *buf = nb; *bw = w; *bh = h;
    }
    if (base_rgb) {
        memcpy(*buf, base_rgb, (size_t)w * (size_t)h * 3u);
    } else {
        for (int i = 0; i < w * h; ++i) {
            (*buf)[(size_t)i * 3u]     = bg_r;
            (*buf)[(size_t)i * 3u + 1] = bg_g;
            (*buf)[(size_t)i * 3u + 2] = bg_b;
        }
    }
    return *buf;
}

static const uint8_t *compose_smoke_rgb(World *world, int w, int h,
                                        const uint8_t *base_rgb,
                                        uint8_t bg_r, uint8_t bg_g, uint8_t bg_b) {
    static uint8_t *s_buf = NULL;
    static int s_w = 0, s_h = 0;
    if (!prep_layer_buf(&s_buf, &s_w, &s_h, w, h, base_rgb, bg_r, bg_g, bg_b)) return base_rgb;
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
                uint8_t sr = (uint8_t)(65.0f + sm * 45.0f);
                uint8_t sg = (uint8_t)(62.0f + sm * 20.0f);
                uint8_t sb = (uint8_t)(68.0f - sm * 18.0f);
                scene_rgb_blend(s_buf, w, h, x, y, sr, sg, sb, a);
            }
        }
    }
    return s_buf;
}

static const uint8_t *compose_deploy_rgb(World *world, int w, int h,
                                         const uint8_t *base_rgb,
                                         uint8_t bg_r, uint8_t bg_g, uint8_t bg_b) {
    static uint8_t *d_buf = NULL;
    static int d_w = 0, d_h = 0;
    if (!prep_layer_buf(&d_buf, &d_w, &d_h, w, h, base_rgb, bg_r, bg_g, bg_b)) return base_rgb;
    for (uint8_t fac = 1; fac <= 2; ++fac) {
        Region z;
        world_deploy_zone(world, fac, &z);
        int x0 = clampi((int)floorf(z.x), 0, w);
        int y0 = clampi((int)floorf(z.y), 0, h);
        int x1 = clampi((int)ceilf(z.x + z.w), 0, w);
        int y1 = clampi((int)ceilf(z.y + z.h), 0, h);
        uint8_t tr = (fac == 1) ? 58  : 220;
        uint8_t tg = (fac == 1) ? 142 : 78;
        uint8_t tb = (fac == 1) ? 245 : 74;
        float alpha = (fac == 1) ? 0.14f : 0.07f;
        for (int y = y0; y < y1; ++y) {
            for (int x = x0; x < x1; ++x) {
                /* Subtle diagonal hatch on player (Blue) zone for crisp readability */
                float a = alpha;
                if (fac == 1 && (((x + y) % 16) == 0)) a += 0.06f;
                scene_rgb_blend(d_buf, w, h, x, y, tr, tg, tb, a);
            }
        }
    }
    return d_buf;
}

static inline void op_disk_a(const DrawOps *ops, float x, float y, float r,
                             uint8_t R, uint8_t G, uint8_t B, uint8_t A) {
    if (A == 0 || !ops->disk_a) return;
    ops->disk_a(ops->ctx, x, y, r, R, G, B, A);
}

static inline void op_line_a(const DrawOps *ops, float x0, float y0, float x1, float y1,
                             float thick, uint8_t R, uint8_t G, uint8_t B, uint8_t A) {
    if (A == 0 || !ops->thick_line_a) return;
    ops->thick_line_a(ops->ctx, x0, y0, x1, y1, thick, R, G, B, A);
}

static inline void op_ring_a(const DrawOps *ops, float x, float y, float rad, float frac,
                             float thick, uint8_t R, uint8_t G, uint8_t B, uint8_t A) {
    if (A == 0 || frac <= 0.0f || !ops->ring_arc_a) return;
    ops->ring_arc_a(ops->ctx, x, y, rad, frac, thick, R, G, B, A);
}

static inline void op_poly_a(const DrawOps *ops, const float *xs, const float *ys, int n,
                             uint8_t R, uint8_t G, uint8_t B, uint8_t A) {
    if (A == 0 || n < 3 || !ops->poly_a) return;
    ops->poly_a(ops->ctx, xs, ys, n, R, G, B, A);
}

void scene_draw_formation_footprint(const DrawOps *ops, float ax, float ay, float facing,
                                    int shape, float frontage_px, float depth_px,
                                    float line_w, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (!ops || a == 0) return;
    float ffx = cosf(facing), ffy = sinf(facing);
    float rrx = -ffy, rry = ffx;
    float hw = 0.5f * frontage_px;
    float hd = depth_px;
    if (shape == FORM_WEDGE) {
        float tipx = ax + ffx * 6.0f, tipy = ay + ffy * 6.0f;
        float lx  = ax - ffx * hd - rrx * hw * 0.7f, ly  = ay - ffy * hd - rry * hw * 0.7f;
        float rpx = ax - ffx * hd + rrx * hw * 0.7f, rpy = ay - ffy * hd + rry * hw * 0.7f;
        op_line_a(ops, tipx, tipy, lx, ly, line_w, r, g, b, a);
        op_line_a(ops, tipx, tipy, rpx, rpy, line_w, r, g, b, a);
        op_line_a(ops, lx, ly, rpx, rpy, line_w * 0.7f, r, g, b, a);
    } else if (shape == FORM_RING) {
        op_ring_a(ops, ax, ay, fmaxf(18.0f, hw * 0.6f), 1.0f, line_w, r, g, b, a);
    } else if (shape == FORM_SQUARE) {
        float srad = fmaxf(18.0f, hw * 0.55f);
        float c0x = ax + ffx * srad - rrx * srad, c0y = ay + ffy * srad - rry * srad;
        float c1x = ax + ffx * srad + rrx * srad, c1y = ay + ffy * srad + rry * srad;
        float c2x = ax - ffx * srad + rrx * srad, c2y = ay - ffy * srad + rry * srad;
        float c3x = ax - ffx * srad - rrx * srad, c3y = ay - ffy * srad - rry * srad;
        op_line_a(ops, c0x, c0y, c1x, c1y, line_w, r, g, b, a);
        op_line_a(ops, c1x, c1y, c2x, c2y, line_w, r, g, b, a);
        op_line_a(ops, c2x, c2y, c3x, c3y, line_w, r, g, b, a);
        op_line_a(ops, c3x, c3y, c0x, c0y, line_w, r, g, b, a);
    } else {
        float lx  = ax - rrx * hw, ly  = ay - rry * hw;
        float rpx = ax + rrx * hw, rpy = ay + rry * hw;
        op_line_a(ops, lx, ly, rpx, rpy, line_w + 0.6f, r, g, b, a);
        op_line_a(ops, lx, ly, lx - ffx * hd, ly - ffy * hd, line_w * 0.7f, r, g, b, a);
        op_line_a(ops, rpx, rpy, rpx - ffx * hd, rpy - ffy * hd, line_w * 0.7f, r, g, b, a);
        op_line_a(ops, ax, ay, ax + ffx * 12.0f, ay + ffy * 12.0f, line_w, 250, 215, 70, a);
    }
}

void scene_draw_reach_arrow(const DrawOps *ops, float sx, float sy, float ex, float ey,
                            float reach_px, float line_w, uint8_t r, uint8_t g, uint8_t b,
                            uint8_t a_solid, uint8_t a_dash, int draw_arrowhead) {
    if (!ops) return;
    float dx = ex - sx, dy = ey - sy;
    float dist = sqrtf(dx * dx + dy * dy);
    if (dist <= 6.0f) return;
    float ux = dx / dist, uy = dy / dist;
    float px_v = -uy, py_v = ux;
    float solid_end = (reach_px < dist) ? reach_px : dist;
    if (solid_end > 2.0f) {
        op_line_a(ops, sx, sy, sx + ux * solid_end, sy + uy * solid_end, line_w, r, g, b, a_solid);
    }
    int multi_turn = (dist > reach_px + 4.0f);
    uint8_t fr = (uint8_t)((r + 178) / 2);
    uint8_t fg = (uint8_t)((g + 176) / 2);
    uint8_t fb = (uint8_t)((b + 170) / 2);
    if (multi_turn) {
        float mx = sx + ux * reach_px, my = sy + uy * reach_px;
        if (draw_arrowhead >= 2) {
            op_ring_a(ops, mx, my, 4.8f, 1.0f, 1.6f, r, g, b, a_solid);
            op_line_a(ops, mx - px_v * 6.5f, my - py_v * 6.5f,
                      mx + px_v * 6.5f, my + py_v * 6.5f, 1.8f, 250, 215, 70, a_solid);
        }
        float seg = 9.0f;
        for (float t = reach_px + 4.0f; t < dist - 8.0f; t += seg * 1.85f) {
            float t1 = t + seg;
            if (t1 > dist - 6.0f) t1 = dist - 6.0f;
            op_line_a(ops, sx + ux * t, sy + uy * t, sx + ux * t1, sy + uy * t1,
                      line_w * 0.78f, fr, fg, fb, a_dash);
        }
    }
    if (draw_arrowhead > 0) {
        uint8_t ar = multi_turn ? fr : r;
        uint8_t ag = multi_turn ? fg : g;
        uint8_t ab = multi_turn ? fb : b;
        uint8_t aa = multi_turn ? a_dash : a_solid;
        op_line_a(ops, ex, ey, ex - ux * 10.0f + px_v * 5.0f, ey - uy * 10.0f + py_v * 5.0f, line_w, ar, ag, ab, aa);
        op_line_a(ops, ex, ey, ex - ux * 10.0f - px_v * 5.0f, ey - uy * 10.0f - py_v * 5.0f, line_w, ar, ag, ab, aa);
    }
}

static void draw_arc_a(const DrawOps *ops, float cx, float cy, float rad,
                       float a0, float a1, int segs, float thick,
                       uint8_t R, uint8_t G, uint8_t B, uint8_t A) {
    if (segs < 1 || A == 0) return;
    float da = (a1 - a0) / (float)segs;
    float px = cx + cosf(a0) * rad;
    float py = cy + sinf(a0) * rad;
    for (int s = 1; s <= segs; ++s) {
        float ang = a0 + da * (float)s;
        float nx = cx + cosf(ang) * rad;
        float ny = cy + sinf(ang) * rad;
        op_line_a(ops, px, py, nx, ny, thick, R, G, B, A);
        px = nx;
        py = ny;
    }
}

int scene_compute_banner_layout(const World *world, float view_scale,
                                BannerLayout *out, int max_out) {
    if (!world || !out || max_out <= 0 || !world_combat_enabled(world)) return 0;
    int bn = world_mob_banner_count(world);
    if (bn > max_out) bn = max_out;
    int n = 0;
    for (int b = 0; b < bn; ++b) {
        float cx = 0.0f, cy = 0.0f;
        uint8_t fac = 0, ut = 0;
        int alive_n = 0, init_n = 1;
        if (!world_mob_banner_info(world, b, &cx, &cy, &fac, &ut, &alive_n, &init_n)) continue;
        BannerLayout *bl = &out[n++];
        bl->mob_id = world_mob_banner_id(world, b);
        bl->cx = cx;
        bl->cy = cy;
        bl->wx = cx;
        bl->wy = cy - 16.0f;
        bl->bx = bl->wx;
        bl->by = bl->wy;
        bl->faction = fac;
        bl->unit_type = ut;
        bl->alive_n = alive_n;
        bl->initial_n = init_n;
    }
    if (n <= 1) return n;

    /* Lightweight screen-space repulsion (3 relaxation passes) so stacked melee icons separate */
    float sc = (view_scale > 0.25f) ? view_scale : 1.0f;
    float sc_clamped = fminf(1.45f, fmaxf(0.75f, sc));
    float min_w = 34.0f / sc_clamped;
    float min_h = 22.0f / sc_clamped;
    float max_disp = 34.0f / sc_clamped;

    for (int pass = 0; pass < 3; ++pass) {
        for (int i = 0; i < n; ++i) {
            for (int j = i + 1; j < n; ++j) {
                float dx = out[j].bx - out[i].bx;
                float dy = out[j].by - out[i].by;
                float adx = fabsf(dx);
                float ady = fabsf(dy);
                if (adx < min_w && ady < min_h) {
                    float ox = min_w - adx;
                    float oy = min_h - ady;
                    float sx = 0.0f, sy = 0.0f;
                    if (adx < 0.05f && ady < 0.05f) {
                        /* Deterministic tie-break: separate opposing factions horizontally, same vertically */
                        if (out[i].faction != out[j].faction) {
                            sx = (out[j].faction > out[i].faction) ? 1.0f : -1.0f;
                        } else {
                            sy = ((i + j) & 1) ? 1.0f : -1.0f;
                        }
                    } else if (ox * min_h < oy * min_w) {
                        sx = (dx >= 0.0f) ? 1.0f : -1.0f;
                    } else {
                        sy = (dy >= 0.0f) ? 1.0f : -1.0f;
                    }
                    float push_x = sx * ox * 0.54f;
                    float push_y = sy * oy * 0.54f;
                    out[i].bx -= push_x;
                    out[i].by -= push_y;
                    out[j].bx += push_x;
                    out[j].by += push_y;
                }
            }
        }
        for (int i = 0; i < n; ++i) {
            float ddx = out[i].bx - out[i].wx;
            float ddy = out[i].by - out[i].wy;
            float d = sqrtf(ddx * ddx + ddy * ddy);
            if (d > max_disp && d > 1e-4f) {
                float k = max_disp / d;
                out[i].bx = out[i].wx + ddx * k;
                out[i].by = out[i].wy + ddy * k;
            }
            if (out[i].bx < 24.0f) out[i].bx = 24.0f;
            if (out[i].bx > (float)WIN_WIDTH - 24.0f) out[i].bx = (float)WIN_WIDTH - 24.0f;
            if (out[i].by < 22.0f) out[i].by = 22.0f;
            if (out[i].by > (float)WIN_HEIGHT - 22.0f) out[i].by = (float)WIN_HEIGHT - 22.0f;
        }
    }
    return n;
}

void scene_draw_world(const DrawOps *ops, World *world, const Scenario *scenario, int colour_mode) {
    scene_draw_world_ex(ops, world, scenario, colour_mode, NULL);
}

void scene_draw_world_ex(const DrawOps *ops, World *world, const Scenario *scenario,
                         int colour_mode, const SceneUiState *ui) {
    if (!ops || !world) return;
    int w = WIN_WIDTH;
    int h = WIN_HEIGHT;
    const uint8_t bg_r = 238, bg_g = 234, bg_b = 226;

    if (ops->fill_bg) ops->fill_bg(ops->ctx, bg_r, bg_g, bg_b);

    /* 1. 2.5D terrain, smoke & WEGO_DEPLOY zone RGB backdrop */
    int use_painted = world_terrain_enabled(world) || world_combat_enabled(world);
    const uint8_t *bg_layer = NULL;
    if (use_painted) {
        bg_layer = scene_get_baked_terrain(world, w, h, NULL);
    }
    if (world_smoke_enabled(world)) {
        bg_layer = compose_smoke_rgb(world, w, h, bg_layer, bg_r, bg_g, bg_b);
    }
    if (world_wego_phase(world) == WEGO_DEPLOY) {
        bg_layer = compose_deploy_rgb(world, w, h, bg_layer, bg_r, bg_g, bg_b);
    }
    if (bg_layer && ops->blit_rgb) {
        ops->blit_rgb(ops->ctx, bg_layer, w, h);
    }

    /* 2. Active fire source cores */
    if (world_smoke_enabled(world)) {
        int fc = world_fire_count(world);
        for (int f = 0; f < fc; ++f) {
            float fx, fy, fr;
            int active = 0;
            if (world_fire_info(world, f, &fx, &fy, &fr, &active) && active) {
                op_disk_a(ops, fx, fy, 13.0f, 232, 92, 32, 255);
                op_disk_a(ops, fx, fy, 7.0f, 255, 204, 64, 255);
            }
        }
    }

    /* 3. Exit beacons */
    int ec = world_exit_count(world);
    for (int e = 0; e < ec; ++e) {
        float ex, ey;
        int open = 1, q = 0;
        if (world_exit_info(world, e, &ex, &ey, &open, &q)) {
            if (open) op_disk_a(ops, ex, ey, 8.0f, 46, 168, 98, 255);
            else      op_disk_a(ops, ex, ey, 8.0f, 212, 48, 48, 255);
        }
    }

    /* 4. Legacy non-combat walls (combat walls are baked as 3D rock bastions with cast shadows) */
    if (!use_painted) {
        Walls *walls = world_walls(world);
        for (size_t i = 0; i < walls->count; ++i) {
            op_line_a(ops, walls->x1[i], walls->y1[i], walls->x2[i], walls->y2[i],
                            7.0f, 52, 50, 48, 255);
        }
    }

    Swarm *swarm = world_swarm(world);
    int evac = world_evac_physics(world);
    int is_lanes = scenario && strcmp(scenario_name(scenario), "evac_lanes") == 0;
    int is_smoke = scenario && strcmp(scenario_name(scenario), "evac_smoke") == 0;
    int is_combat = world_combat_enabled(world);
    float S_px = world_px_per_meter(world);
    if (S_px < 0.1f) S_px = 10.0f;

    /* 5. Social group tethers */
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
                    op_line_a(ops, swarm->x[i], swarm->y[i],
                                    swarm->x[j], swarm->y[j], 1.5f, 70, 92, 132, 255);
                }
            }
        }
    }

    /* 6. Dying & fallen soldiers softly blended underneath live fighters (Phase V3 hit-flash + knockback slide/fade) */
    if (is_combat) {
        for (size_t i = 0; i < swarm->count; ++i) {
            if (swarm->state[i] != AGENT_DEAD) continue;
            float rad = swarm->r[i];
            uint8_t dr = (swarm->faction[i] == 1) ? 132 : 148;
            uint8_t dg = 132;
            uint8_t db = (swarm->faction[i] == 1) ? 142 : 124;
            float rem = swarm->death_anim_t[i];
            float th = swarm->render_facing[i];
            float ct = cosf(th), st = sinf(th);

            if (rem > 0.0f) {
                /* Active death transition: 0.10s hit-flash + 0.25s knockback slide/fade into corpse */
                float elapsed = fmaxf(0.0f, 0.35f - rem);
                float u_slide = fminf(1.0f, elapsed / 0.35f);
                float ease = 1.0f - (1.0f - u_slide) * (1.0f - u_slide);
                float px = swarm->x[i] + swarm->death_dx[i] * ease;
                float py = swarm->y[i] + swarm->death_dy[i] * ease;
                float fade = fminf(1.0f, rem / 0.25f);

                uint8_t fr = (swarm->faction[i] == 1) ? 60 : 208;
                uint8_t fg = (swarm->faction[i] == 1) ? 112 : 76;
                uint8_t fb = (swarm->faction[i] == 1) ? 214 : 78;
                MobId mob = world_agent_mob(world, i);
                if (mob_alive(world, mob)) mob_rgb(world, mob, &fr, &fg, &fb);

                uint8_t cr = (uint8_t)((float)dr + ((float)fr - (float)dr) * fade);
                uint8_t cg = (uint8_t)((float)dg + ((float)fg - (float)dg) * fade);
                uint8_t cb = (uint8_t)((float)db + ((float)fb - (float)db) * fade);
                uint8_t ca = (uint8_t)(185.0f + 70.0f * fade);
                float sc = 0.64f + 0.30f * fade;

                op_line_a(ops, px - ct * rad * sc * 0.7f, py - st * rad * sc * 0.7f,
                          px + ct * rad * sc * 0.7f, py + st * rad * sc * 0.7f,
                          rad * sc * 1.15f, cr, cg, cb, ca);
                op_disk_a(ops, px + ct * rad * sc * 0.45f, py + st * rad * sc * 0.45f,
                          rad * sc * 0.48f, (uint8_t)(cr * 0.72f), (uint8_t)(cg * 0.72f), (uint8_t)(cb * 0.72f), ca);

                if (rem > 0.25f) {
                    /* Crisp 0.10s hit-flash core + crimson shock ring */
                    float fl = (rem - 0.25f) / 0.10f;
                    op_disk_a(ops, px, py, rad * (1.15f + 0.35f * (1.0f - fl)),
                              255, 248, 224, (uint8_t)(215.0f * fl));
                    op_ring_a(ops, px, py, rad * (1.25f + 0.65f * (1.0f - fl)), 1.0f, 1.4f,
                              236, 72, 62, (uint8_t)(170.0f * fl));
                }
            } else {
                /* Settled muted fallen silhouette at final knockback position */
                float px = swarm->x[i] + swarm->death_dx[i];
                float py = swarm->y[i] + swarm->death_dy[i];
                float sc = (swarm->unit_type[i] == UNIT_CAVALRY) ? 0.72f : 0.60f;
                op_line_a(ops, px - ct * rad * sc * 0.65f, py - st * rad * sc * 0.65f,
                          px + ct * rad * sc * 0.65f, py + st * rad * sc * 0.65f,
                          rad * sc * 1.05f, dr, dg, db, 195);
                op_disk_a(ops, px + ct * rad * sc * 0.42f, py + st * rad * sc * 0.42f,
                          rad * sc * 0.40f, (uint8_t)(dr * 0.78f), (uint8_t)(dg * 0.78f), (uint8_t)(db * 0.78f), 185);
            }
        }
    }

    /* 7. Live agents */
    for (size_t i = 0; i < swarm->count; ++i) {
        if (is_combat && swarm->state[i] == AGENT_DEAD) continue;
        uint8_t r = 43, g = 58, b = 103;
        MobId mob = world_agent_mob(world, i);
        int mob_ok = mob_alive(world, mob);
        if (mob_ok) mob_rgb(world, mob, &r, &g, &b);

        if (colour_mode == 1) {
            float t = world_agent_speed(world, i) / 80.0f;
            if (t < 0.0f) t = 0.0f;
            if (t > 1.0f) t = 1.0f;
            r = (uint8_t)(43.0f + t * 180.0f);
            g = (uint8_t)(90.0f - t * 40.0f);
            b = (uint8_t)(103.0f - t * 70.0f);
        } else if (colour_mode == 2) {
            float t = world_agent_pressure(world, i) / 300.0f;
            if (t < 0.0f) t = 0.0f;
            if (t > 1.0f) t = 1.0f;
            r = (uint8_t)(43.0f + t * 190.0f);
            g = (uint8_t)(58.0f + t * 80.0f);
            b = (uint8_t)(103.0f - t * 40.0f);
        } else {
            if (swarm->state[i] == AGENT_FALLING) {
                r = 240; g = 105; b = 32;
                float zg = 0.0f;
                world_sample_terrain(world, swarm->x[i], swarm->y[i], &zg, NULL, NULL);
                float alt = fmaxf(0.0f, swarm->z[i] - zg);
                op_disk_a(ops, swarm->x[i] + alt * 3.5f, swarm->y[i] + alt * 3.5f,
                          swarm->r[i] * 0.7f, 60, 60, 68, 255);
            } else if (swarm->state[i] == AGENT_FALLEN) {
                r = 45; g = 45; b = 52;
            } else if (swarm->state[i] == AGENT_PRE_EVAC) {
                r = 158; g = 166; b = 184;
            } else if (is_combat) {
                /* Keep routing units clearly in their own faction hue, slightly desaturated */
                if (swarm->state[i] == AGENT_ROUTING) {
                    if (swarm->faction[i] == 1) {
                        r = 112; g = 148; b = 198;
                    } else {
                        r = 196; g = 112; b = 116;
                    }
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
        }

        /* Phase V2: use damped render_facing for combat agents; keep evac_* using raw theta */
        float th = is_combat ? swarm->render_facing[i] : swarm->theta[i];
        float ct = cosf(th);
        float st = sinf(th);
        /* Screen-space y-down basis: forward=(ct, st), right=(-st, ct) */
        float rx = -st;
        float ry =  ct;
        float rad = swarm->r[i];

        float px = swarm->x[i];
        float py = swarm->y[i];
        float sh_step = 0.0f;
        float atk_t = 0.0f;
        float jab = 0.0f;
        float blk_t = 0.0f;

        if (is_combat) {
            float speed_ms = world_agent_speed(world, i) / S_px;
            if (swarm->state[i] == AGENT_ACTIVE && speed_ms > 0.25f) {
                /* Subtle walking lateral shoulder sway & alternating step */
                float sway_amp = fminf(1.0f, (speed_ms - 0.25f) / 1.4f);
                float s_val = sinf(swarm->stride_phase[i]);
                px += rx * (s_val * rad * 0.14f * sway_amp);
                py += ry * (s_val * rad * 0.14f * sway_amp);
                sh_step = s_val * rad * 0.16f * sway_amp;
            }
            atk_t = swarm->atk_anim_t[i];
            if (atk_t > 0.0f) {
                float u = fminf(1.0f, atk_t / 0.15f);
                jab = sinf(u * 3.14159265f);
            }
            blk_t = swarm->block_anim_t[i];

            /* Subtle 2.5D ground contact shadow */
            op_disk_a(ops, px + 0.85f, py + 1.05f, rad * 0.96f, 52, 56, 46, 86);
        }

        if (!is_combat) {
            /* Legacy evacuation silhouette (untouched) */
            float sh = rad * 0.56f;
            float rad_sh = rad * 0.62f;
            op_disk_a(ops, px - st * sh, py + ct * sh, rad_sh, r, g, b, 255);
            op_disk_a(ops, px + st * sh, py - ct * sh, rad_sh, r, g, b, 255);
        } else if (swarm->unit_type[i] == UNIT_CAVALRY) {
            /* Phase V3 Cavalry: elongated diamond/oval mount + faction caparison + rider + extended lance */
            float speed_ms = world_agent_speed(world, i) / S_px;
            if (swarm->state[i] == AGENT_ACTIVE && speed_ms > 3.2f) {
                op_disk_a(ops, px - ct * rad * 1.95f, py - st * rad * 1.95f,
                          rad * 0.68f, 192, 184, 158, 120);
            }
            /* Elongated diamond/oval mount body */
            uint8_t mr = 106, mg = 68, mb = 44;
            float mxs[6] = {
                px + ct * rad * 1.48f,
                px + ct * rad * 0.52f + rx * rad * 0.56f,
                px - ct * rad * 0.78f + rx * rad * 0.50f,
                px - ct * rad * 1.38f,
                px - ct * rad * 0.78f - rx * rad * 0.50f,
                px + ct * rad * 0.52f - rx * rad * 0.56f
            };
            float mys[6] = {
                py + st * rad * 1.48f,
                py + st * rad * 0.52f + ry * rad * 0.56f,
                py - st * rad * 0.78f + ry * rad * 0.50f,
                py - st * rad * 1.38f,
                py - st * rad * 0.78f - ry * rad * 0.50f,
                py + st * rad * 0.52f - ry * rad * 0.56f
            };
            if (ops->poly_a) {
                op_poly_a(ops, mxs, mys, 6, mr, mg, mb, 255);
                /* Dark horse head/mane accent */
                op_disk_a(ops, px + ct * rad * 1.28f, py + st * rad * 1.28f,
                          rad * 0.30f, 72, 44, 28, 255);
                /* Faction saddle cloth / caparison */
                float cxs[4] = {
                    px + ct * rad * 0.45f,
                    px - ct * rad * 0.08f + rx * rad * 0.54f,
                    px - ct * rad * 0.62f,
                    px - ct * rad * 0.08f - rx * rad * 0.54f
                };
                float cys[4] = {
                    py + st * rad * 0.45f,
                    py - st * rad * 0.08f + ry * rad * 0.54f,
                    py - st * rad * 0.62f,
                    py - st * rad * 0.08f - ry * rad * 0.54f
                };
                op_poly_a(ops, cxs, cys, 4, r, g, b, 255);
            } else {
                float ext = rad * 0.78f;
                op_disk_a(ops, px - ct * ext, py - st * ext, rad * 0.72f, mr, mg, mb, 255);
                op_disk_a(ops, px + ct * ext, py + st * ext, rad * 0.66f, mr, mg, mb, 255);
            }
            /* Extended right-hand lance + thrust jab + translucent lance wedge */
            if (swarm->state[i] == AGENT_ACTIVE) {
                float lx0 = px + rx * rad * 0.44f + ct * rad * (0.15f + jab * 0.55f);
                float ly0 = py + ry * rad * 0.44f + st * rad * (0.15f + jab * 0.55f);
                float lx1 = px + rx * rad * 0.44f + ct * rad * (2.45f + jab * 0.85f);
                float ly1 = py + ry * rad * 0.44f + st * rad * (2.45f + jab * 0.85f);
                op_line_a(ops, lx0, ly0, lx1, ly1, fmaxf(1.2f, rad * 0.36f), 198, 180, 142, 255);
                /* Bright steel lance tip */
                float ltip0x = px + rx * rad * 0.44f + ct * rad * (1.92f + jab * 0.80f);
                float ltip0y = py + ry * rad * 0.44f + st * rad * (1.92f + jab * 0.80f);
                op_line_a(ops, ltip0x, ltip0y, lx1, ly1, fmaxf(1.5f, rad * 0.44f), 244, 248, 252, 255);
                if (atk_t > 0.085f && ops->poly_a) {
                    float ath = swarm->atk_anim_dir[i];
                    float ac = cosf(ath), as = sinf(ath);
                    float arx = -as, ary = ac;
                    uint8_t wa = (uint8_t)(165.0f * fminf(1.0f, atk_t / 0.15f));
                    float wxs[3] = {
                        px + ac * rad * 1.45f + arx * rad * 0.65f,
                        px + ac * rad * 3.35f,
                        px + ac * rad * 1.45f - arx * rad * 0.65f
                    };
                    float wys[3] = {
                        py + as * rad * 1.45f + ary * rad * 0.65f,
                        py + as * rad * 3.35f,
                        py + as * rad * 1.45f - ary * rad * 0.65f
                    };
                    op_poly_a(ops, wxs, wys, 3, 255, 248, 220, wa);
                }
            }
        } else if (swarm->unit_type[i] == UNIT_ARCHER) {
            /* Phase V3 Archers: compact torso + quiver + curved bow arc in faction-cohesive tint */
            float sh = rad * 0.46f;
            float rad_sh = rad * 0.52f;
            float lsx = px - rx * sh + ct * sh_step;
            float lsy = py - ry * sh + st * sh_step;
            float rsx = px + rx * sh - ct * sh_step;
            float rsy = py + ry * sh - st * sh_step;
            op_disk_a(ops, lsx, lsy, rad_sh, r, g, b, 255);
            op_disk_a(ops, rsx, rsy, rad_sh, r, g, b, 255);
            op_line_a(ops, lsx, lsy, rsx, rsy, rad_sh * 1.75f, r, g, b, 255);
            /* Quiver dot on back-right */
            op_disk_a(ops, px - ct * rad * 0.55f + rx * rad * 0.35f,
                      py - st * rad * 0.55f + ry * rad * 0.35f,
                      rad * 0.28f, 92, 66, 44, 240);
            if (swarm->state[i] == AGENT_ACTIVE) {
                /* Curved bow arc in faction-cohesive secondary tint */
                uint8_t br = (swarm->faction[i] == 1) ? 136 : 196;
                uint8_t bg = (swarm->faction[i] == 1) ? 194 : 118;
                uint8_t bb = (swarm->faction[i] == 1) ? 232 : 76;
                float bow_r = rad * 1.08f;
                draw_arc_a(ops, px, py, bow_r, th - 0.92f, th + 0.92f, 4,
                           fmaxf(1.3f, rad * 0.44f), br, bg, bb, 255);
                /* Bowstring + nocked arrow draw pulse */
                float b0x = px + cosf(th - 0.92f) * bow_r;
                float b0y = py + sinf(th - 0.92f) * bow_r;
                float b1x = px + cosf(th + 0.92f) * bow_r;
                float b1y = py + sinf(th + 0.92f) * bow_r;
                op_line_a(ops, b0x, b0y, b1x, b1y, 0.75f, 224, 218, 204, 155);
                if (atk_t > 0.0f) {
                    /* Release flash tick on shot */
                    float u = fminf(1.0f, atk_t / 0.14f);
                    op_line_a(ops, px + ct * rad * 0.35f, py + st * rad * 0.35f,
                              px + ct * rad * (1.75f + 0.4f * (1.0f - u)),
                              py + st * rad * (1.75f + 0.4f * (1.0f - u)),
                              1.1f, 255, 244, 204, (uint8_t)(210.0f * u));
                }
            }
        } else {
            /* Phase V3 Infantry: capsule shoulders + curved front shield arc (braced wall) + right-hand weapon tick */
            int braced = 0;
            if (mob_ok && swarm->state[i] == AGENT_ACTIVE) {
                int doc = mob_doctrine(world, mob);
                int shp = mob_formation_shape(world, mob);
                braced = (doc == DRILL_BRACE || shp == FORM_SQUARE || shp == FORM_RING);
            }
            float sh = rad * 0.54f;
            float rad_sh = rad * 0.58f;
            float lsx = px - rx * sh + ct * sh_step;
            float lsy = py - ry * sh + st * sh_step;
            float rsx = px + rx * sh - ct * sh_step;
            float rsy = py + ry * sh - st * sh_step;
            /* Capsule shoulders */
            op_disk_a(ops, lsx, lsy, rad_sh, r, g, b, 255);
            op_disk_a(ops, rsx, rsy, rad_sh, r, g, b, 255);
            op_line_a(ops, lsx, lsy, rsx, rsy, rad_sh * 1.85f, r, g, b, 255);

            if (swarm->state[i] == AGENT_ACTIVE) {
                /* Right-hand weapon tick (gladius/spear) with 0.15s forward jab */
                float w0x = px + rx * rad * 0.58f + ct * rad * (0.10f + jab * 0.55f);
                float w0y = py + ry * rad * 0.58f + st * rad * (0.10f + jab * 0.55f);
                float w1x = px + rx * rad * 0.58f + ct * rad * (1.42f + jab * 0.92f);
                float w1y = py + ry * rad * 0.58f + st * rad * (1.42f + jab * 0.92f);
                op_line_a(ops, w0x, w0y, w1x, w1y, fmaxf(1.25f, rad * 0.38f), 228, 234, 244, 255);

                /* Front curved shield arc (thickened & locked wide in DRILL_BRACE / FORM_SQUARE) */
                float shield_r = rad * 1.04f;
                float a_lo = braced ? (th - 1.15f) : (th - 1.02f);
                float a_hi = braced ? (th + 1.15f) : (th + 0.62f);
                float sh_w = braced ? fmaxf(2.15f, rad * 0.74f) : fmaxf(1.55f, rad * 0.52f);
                /* Dark metallic shield rim outline for crisp contrast */
                draw_arc_a(ops, px, py, shield_r, a_lo, a_hi, braced ? 4 : 3,
                           sh_w + 0.8f, 44, 48, 56, 220);
                /* Shield face */
                if (braced) {
                    draw_arc_a(ops, px, py, shield_r, a_lo, a_hi, 4, sh_w, 242, 238, 222, 255);
                } else {
                    uint8_t s_r = (swarm->faction[i] == 1) ? 214 : 230;
                    uint8_t s_g = (swarm->faction[i] == 1) ? 224 : 206;
                    uint8_t s_b = (swarm->faction[i] == 1) ? 236 : 186;
                    draw_arc_a(ops, px, py, shield_r, a_lo, a_hi, 3, sh_w, s_r, s_g, s_b, 255);
                }

                /* 2-3 frame translucent slash/thrust wedge during melee strike */
                if (atk_t > 0.085f && ops->poly_a) {
                    float ath = swarm->atk_anim_dir[i];
                    float ac = cosf(ath), as = sinf(ath);
                    float arx = -as, ary = ac;
                    uint8_t wa = (uint8_t)(165.0f * fminf(1.0f, atk_t / 0.15f));
                    float wxs[4] = {
                        px + ac * rad * 0.95f - arx * rad * 0.55f,
                        px + ac * rad * 2.25f - arx * rad * 0.25f,
                        px + ac * rad * 2.35f + arx * rad * 0.65f,
                        px + ac * rad * 0.95f + arx * rad * 0.75f
                    };
                    float wys[4] = {
                        py + as * rad * 0.95f - ary * rad * 0.55f,
                        py + as * rad * 2.25f - ary * rad * 0.25f,
                        py + as * rad * 2.35f + ary * rad * 0.65f,
                        py + as * rad * 0.95f + ary * rad * 0.75f
                    };
                    op_poly_a(ops, wxs, wys, 4, 255, 250, 226, wa);
                }

                /* 1-2 frame white/gold spark arc along front shield edge on shield block */
                if (blk_t > 0.0f) {
                    float bu = fminf(1.0f, blk_t / 0.12f);
                    uint8_t ba_gold  = (uint8_t)(230.0f * bu);
                    uint8_t ba_white = (uint8_t)(250.0f * bu);
                    draw_arc_a(ops, px, py, rad * 1.18f, th - 0.85f, th + 0.85f, 3,
                               fmaxf(2.0f, rad * 0.72f), 255, 214, 96, ba_gold);
                    draw_arc_a(ops, px, py, rad * 1.18f, th - 0.52f, th + 0.52f, 2,
                               fmaxf(1.2f, rad * 0.40f), 255, 255, 245, ba_white);
                }
            }
        }

        /* Head / helmet / role crown */
        uint8_t hr = (uint8_t)(r * 0.68f);
        uint8_t hg = (uint8_t)(g * 0.68f);
        uint8_t hb = (uint8_t)(b * 0.68f);
        float head_off = 0.12f;
        float head_rad = 0.52f;
        int king_cornered = 0;
        if (is_combat && swarm->state[i] == AGENT_ROUTING) {
            /* Crisp white retreat marker on top of faction-colored routing soldier */
            hr = 248; hg = 248; hb = 245;
        } else if (is_combat && swarm->role[i] == ROLE_KING) {
            float cap = swarm->capture[i];
            int isolated = world_king_isolated(world, swarm->faction[i]);
            int pinned = world_king_pinned(world, swarm->faction[i]);
            king_cornered = (swarm->state[i] == AGENT_ACTIVE && (isolated || pinned > 0 || cap > 0.20f));
            if (swarm->state[i] == AGENT_CAPTURED) {
                hr = 216; hg = 210; hb = 204;
                head_off = -0.18f;
                head_rad = 0.44f;
            } else if (king_cornered) {
                float t = fminf(1.0f, cap * 1.25f);
                hr = (uint8_t)(255.0f - 18.0f * t);
                hg = (uint8_t)(196.0f + 42.0f * t);
                hb = (uint8_t)(52.0f  + 178.0f * t);
                head_off = -0.16f;
                head_rad = 0.46f;
            } else {
                hr = 255; hg = 212; hb = 36;
            }
        } else if (is_combat && swarm->role[i] == ROLE_LEADER) {
            hr = 255; hg = 248; hb = 218;
        } else if (is_combat && swarm->unit_type[i] == UNIT_CAVALRY) {
            /* Offset rider dot slightly aft on saddle with bright faction helmet */
            head_off = -0.14f;
            head_rad = 0.48f;
            hr = (uint8_t)fminf(255.0f, (float)r * 1.12f + 16.0f);
            hg = (uint8_t)fminf(255.0f, (float)g * 1.12f + 16.0f);
            hb = (uint8_t)fminf(255.0f, (float)b * 1.12f + 16.0f);
        }
        op_disk_a(ops, px + ct * rad * head_off,
                  py + st * rad * head_off, rad * head_rad, hr, hg, hb, 255);

        if (is_combat && swarm->role[i] == ROLE_LEADER && swarm->state[i] == AGENT_ACTIVE) {
            op_ring_a(ops, px, py, rad + 4.0f, 1.0f, 1.8f, 252, 218, 86, 255);
            float lpx = px;
            float lpy = py - rad * 0.4f;
            op_line_a(ops, lpx, lpy, lpx, lpy - 19.0f, 1.8f, 52, 40, 28, 255);
            op_line_a(ops, lpx + 1.0f, lpy - 18.0f, lpx + 12.0f, lpy - 14.5f, 3.6f, r, g, b, 255);
            op_line_a(ops, lpx + 1.0f, lpy - 18.0f, lpx + 12.0f, lpy - 14.5f, 1.3f, 255, 220, 92, 255);
        } else if (is_combat && swarm->role[i] == ROLE_KING) {
            float cap = swarm->capture[i];
            int pinned = world_king_pinned(world, swarm->faction[i]);
            if (king_cornered) {
                uint8_t wr = 242;
                uint8_t wg = (cap > 0.25f || pinned >= 2) ? 68 : 142;
                uint8_t wb = (cap > 0.25f || pinned >= 2) ? 54 : 52;
                op_ring_a(ops, px, py, rad + 5.2f, 1.0f, 2.2f, wr, wg, wb, 255);
                op_ring_a(ops, px, py, rad + 8.2f, 0.75f, 1.3f, 255, 198, 120, 255);
                if (pinned > 0) {
                    float br_r = rad + 10.5f;
                    float tick = 4.2f;
                    int n_br = (pinned >= 2) ? 4 : 2;
                    uint8_t pr = (pinned >= 2) ? 242 : 248;
                    uint8_t pg = (pinned >= 2) ? 56  : 158;
                    uint8_t pb = (pinned >= 2) ? 52  : 46;
                    for (int bi = 0; bi < n_br; ++bi) {
                        float ang = 0.785398f + (float)bi * 1.570796f;
                        float cxp = px + cosf(ang) * br_r;
                        float cyp = py + sinf(ang) * br_r;
                        float tx = -sinf(ang) * tick;
                        float ty =  cosf(ang) * tick;
                        op_line_a(ops, cxp - tx, cyp - ty, cxp + tx, cyp + ty, 2.0f, pr, pg, pb, 255);
                    }
                }
                if (cap < 0.55f) {
                    float kfx = px + ct * rad * 0.72f;
                    float kfy = py + st * rad * 0.72f;
                    float kpx = -st * rad * 0.72f;
                    float kpy =  ct * rad * 0.72f;
                    op_line_a(ops, kfx - kpx, kfy - kpy, kfx + kpx, kfy + kpy, 2.0f, 224, 212, 182, 255);
                }
            } else {
                op_ring_a(ops, px, py, rad + 5.5f, 1.0f, 2.4f, 255, 204, 38, 255);
                op_ring_a(ops, px, py, rad + 8.5f, 1.0f, 1.1f, 255, 238, 145, 255);
            }
            if (cap > 0.01f) {
                op_ring_a(ops, px, py, rad + 11.5f, 1.0f, 1.5f, 44, 28, 32, 255);
                op_ring_a(ops, px, py, rad + 11.5f, cap, 3.2f + cap * 1.4f, 236, 42, 42, 255);
            }
            if ((king_cornered && cap >= 0.50f) || swarm->state[i] == AGENT_CAPTURED) {
                float sx = px + rad * 0.45f;
                float sy = py - rad * 0.25f;
                op_line_a(ops, sx, sy, sx, sy - 15.0f, 1.6f, 68, 56, 48, 255);
                op_line_a(ops, sx + 1.0f, sy - 14.0f, sx + 10.5f, sy - 11.5f, 4.2f, 248, 248, 245, 255);
                op_line_a(ops, sx + 1.0f, sy - 14.0f, sx + 10.5f, sy - 11.5f, 1.1f, 226, 62, 58, 255);
            }
            if (swarm->state[i] == AGENT_CAPTURED) {
                float d = rad * 1.2f;
                op_line_a(ops, px - d, py - d, px + d, py + d, 2.6f, 224, 38, 38, 255);
                op_line_a(ops, px - d, py + d, px + d, py - d, 2.6f, 224, 38, 38, 255);
            }
        }
        if (swarm->state[i] == AGENT_FALLEN) {
            float d = rad * 0.75f;
            op_line_a(ops, px - d, py - d, px + d, py + d, 2.0f, 220, 40, 40, 255);
            op_line_a(ops, px - d, py + d, px + d, py - d, 2.0f, 220, 40, 40, 255);
        }
    }

    /* 7b. Elevated 2.5D Castle Towers & Translucent Forest Tree Canopies (drawn over soldiers!) */
    {
        int n_towers = world_castle_tower_count(world);
        for (int ti = 0; ti < n_towers; ++ti) {
            WorldCastleTower tw;
            if (!world_castle_tower_info(world, ti, &tw)) continue;
            float tx = tw.x, ty = tw.y, tr = tw.radius;
            uint8_t rr = (tw.faction == 1) ? 58  : (tw.faction == 2 ? 156 : 92);
            uint8_t rg = (tw.faction == 1) ? 94  : (tw.faction == 2 ? 62  : 96);
            uint8_t rb = (tw.faction == 1) ? 148 : (tw.faction == 2 ? 58  : 108);
            if (tw.shape == 1) {
                /* Square Keep Tower: dark outline -> ashlar stone -> merlon parapet -> slate hipped roof */
                float r0 = tr + 1.5f;
                float ox[4] = {tx - r0, tx + r0, tx + r0, tx - r0};
                float oy[4] = {ty - r0, ty - r0, ty + r0, ty + r0};
                op_poly_a(ops, ox, oy, 4, 34, 32, 30, 255);
                float sx[4] = {tx - tr, tx + tr, tx + tr, tx - tr};
                float sy[4] = {ty - tr, ty - tr, ty + tr, ty + tr};
                op_poly_a(ops, sx, sy, 4, 152, 146, 136, 255);
                float ri = tr * 0.68f;
                float rx[4] = {tx - ri, tx + ri, tx + ri, tx - ri};
                float ry[4] = {ty - ri, ty - ri, ty + ri, ty + ri};
                op_poly_a(ops, rx, ry, 4, rr, rg, rb, 255);
                /* NW highlight roof bevel */
                float hx[3] = {tx - ri, tx + ri, tx};
                float hy[3] = {ty - ri, ty - ri, ty};
                op_poly_a(ops, hx, hy, 3, (uint8_t)fminf(255.0f, rr + 34), (uint8_t)fminf(255.0f, rg + 32),
                          (uint8_t)fminf(255.0f, rb + 28), 220);
                /* Corner merlons */
                float mc = tr * 0.84f;
                op_disk_a(ops, tx - mc, ty - mc, 3.2f, 192, 186, 174, 255);
                op_disk_a(ops, tx + mc, ty - mc, 3.2f, 174, 168, 158, 255);
                op_disk_a(ops, tx - mc, ty + mc, 3.2f, 164, 158, 148, 255);
                op_disk_a(ops, tx + mc, ty + mc, 3.2f, 128, 122, 114, 255);
                op_disk_a(ops, tx, ty, 3.0f, 232, 202, 118, 255);
            } else {
                /* Round Bastion Tower: stone drum -> machicolated rim -> conical turret roof */
                op_disk_a(ops, tx, ty, tr + 1.5f, 36, 34, 32, 255);
                op_disk_a(ops, tx, ty, tr, 148, 142, 132, 255);
                op_disk_a(ops, tx - tr * 0.10f, ty - tr * 0.10f, tr * 0.88f, 174, 168, 156, 210);
                /* Battlement merlons around perimeter */
                for (int m = 0; m < 8; ++m) {
                    float ang = (float)m * (6.2831853f / 8.0f);
                    float mx = tx + cosf(ang) * (tr * 0.86f);
                    float my = ty + sinf(ang) * (tr * 0.86f);
                    uint8_t lit = (cosf(ang) + sinf(ang) < 0.0f) ? 196 : 126;
                    op_disk_a(ops, mx, my, 2.8f, lit, (uint8_t)(lit - 6), (uint8_t)(lit - 14), 255);
                }
                /* Conical slate/terracotta roof + NW sunlit highlight + gilded finial */
                op_disk_a(ops, tx, ty, tr * 0.66f, rr, rg, rb, 255);
                op_disk_a(ops, tx - tr * 0.16f, ty - tr * 0.16f, tr * 0.36f,
                          (uint8_t)fminf(255.0f, rr + 38), (uint8_t)fminf(255.0f, rg + 34),
                          (uint8_t)fminf(255.0f, rb + 30), 210);
                op_disk_a(ops, tx, ty, 2.8f, 238, 208, 122, 255);
            }
        }

        /* Translucent 2.5D Tree Canopies above soldiers (oak, highland pine, russet autumn beech) */
        int n_trees = world_tree_count(world);
        for (int ti = 0; ti < n_trees; ++ti) {
            WorldTree tr;
            if (!world_tree_info(world, ti, &tr)) continue;
            float cx = tr.x, cy = tr.y, cr = tr.canopy_r;
            float sv = (float)tr.shade * (1.0f / 255.0f);
            uint8_t r_dk, g_dk, b_dk, r_md, g_md, b_md, r_hi, g_hi, b_hi;
            if (tr.kind == 1) {
                /* Deep alpine pine */
                r_dk = 24; g_dk = 54; b_dk = 32;
                r_md = 38; g_md = 82; b_md = 46;
                r_hi = 68; g_hi = 114; b_hi = 62;
            } else if (tr.kind == 2) {
                /* Warm russet-amber autumn beech */
                r_dk = 96;  g_dk = 52;  b_dk = 24;
                r_md = 152; g_md = 88;  b_md = 34;
                r_hi = 204; g_hi = 142; b_hi = 54;
            } else {
                /* Sunlit Mediterranean oak */
                r_dk = 34; g_dk = 66;  b_dk = 30;
                r_md = 58; g_md = 102; b_md = 44;
                r_hi = 98; g_hi = 142; b_hi = 62;
            }
            /* Base crown */
            op_disk_a(ops, cx, cy, cr, r_dk, g_dk, b_dk, 172);
            /* 4 organic foliage lobes */
            for (int l = 0; l < 4; ++l) {
                float ang = sv * 6.283f + (float)l * 1.5708f;
                float lx = cx + cosf(ang) * cr * 0.36f;
                float ly = cy + sinf(ang) * cr * 0.36f;
                op_disk_a(ops, lx, ly, cr * 0.62f, r_md, g_md, b_md, 162);
            }
            /* Golden-hour NW sunlit crown highlight */
            op_disk_a(ops, cx - cr * 0.28f, cy - cr * 0.28f, cr * 0.50f, r_hi, g_hi, b_hi, 155);
            op_disk_a(ops, cx - cr * 0.38f, cy - cr * 0.36f, cr * 0.24f,
                      (uint8_t)fminf(255.0f, r_hi + 32), (uint8_t)fminf(255.0f, g_hi + 28),
                      (uint8_t)fminf(255.0f, b_hi + 20), 135);
        }
    }

    /* 8. Parabolic 3D ballistic arrow volleys & Repelled NATO-style Tactical Unit Banners */
    if (is_combat) {
        float S = S_px;
        float shaft_px  = 0.90f * S;
        float shadow_w  = fmaxf(0.32f, 0.042f * S);
        float shaft_w   = fmaxf(0.50f, 0.060f * S);
        float fletch_w  = fmaxf(0.65f, 0.080f * S);
        float head_r    = fmaxf(0.42f, 0.052f * S);
        int an = world_arrow_count(world);
        for (int a = 0; a < an; ++a) {
            float x0, y0, x1, y1, prog = 0.5f;
            uint8_t fac = 0;
            if (!world_arrow_info(world, a, &x0, &y0, &x1, &y1, &prog, &fac)) continue;
            float dx = x1 - x0;
            float dy = y1 - y0;
            float dist = sqrtf(dx * dx + dy * dy);
            if (dist < 1e-3f) continue;
            float dp = fminf(0.22f, shaft_px / dist);
            float p1 = prog;
            float p0 = p1 - dp;
            if (p0 < 0.0f) p0 = 0.0f;
            float pf = p0 + (p1 - p0) * 0.30f;
            float arc_h = fminf(2.8f * S, dist * 0.14f);
            float gx0 = x0 + dx * p0;
            float gy0 = y0 + dy * p0;
            float gxf = x0 + dx * pf;
            float gyf = y0 + dy * pf;
            float gx1 = x0 + dx * p1;
            float gy1 = y0 + dy * p1;
            float lift0 = sinf(3.14159265f * p0) * arc_h;
            float liftf = sinf(3.14159265f * pf) * arc_h;
            float lift1 = sinf(3.14159265f * p1) * arc_h;
            op_line_a(ops, gx0, gy0, gx1, gy1, shadow_w, 72, 76, 68, 120);
            op_line_a(ops, gx0, gy0 - lift0, gx1, gy1 - lift1, shaft_w, 224, 214, 188, 255);
            /* Faction-cohesive fletching: cool sky-blue for Blue, crimson-bronze for Red */
            uint8_t fr = (fac == 1) ? 132 : 226;
            uint8_t fg = (fac == 1) ? 198 : 96;
            uint8_t fb = (fac == 1) ? 255 : 74;
            op_line_a(ops, gx0, gy0 - lift0, gxf, gyf - liftf, fletch_w, fr, fg, fb, 255);
            op_disk_a(ops, gx1, gy1 - lift1, head_r, 255, 250, 228, 255);
        }
        if (swarm->count >= 350) {
            BannerLayout banners[SCENE_MAX_BANNERS];
            float vscale = (ui && ui->view_scale > 0.25f) ? ui->view_scale : 1.0f;
            int bn = scene_compute_banner_layout(world, vscale, banners, SCENE_MAX_BANNERS);
            for (int b = 0; b < bn; ++b) {
                const BannerLayout *bl = &banners[b];
                float frac = bl->initial_n > 0 ? (float)bl->alive_n / (float)bl->initial_n : 1.0f;
                if (frac > 1.0f) frac = 1.0f;
                uint8_t br = (bl->faction == 1) ? 56  : 216;
                uint8_t bg = (bl->faction == 1) ? 132 : 66;
                uint8_t bb = (bl->faction == 1) ? 236 : 62;
                float bx = bl->bx;
                float by = bl->by;

                /* Subtle leader stem if badge was repelled away from dense melee */
                float disp = hypotf(bx - bl->wx, by - bl->wy);
                if (disp > 8.0f) {
                    op_line_a(ops, bx, by + 9.0f, bl->cx, bl->cy, 1.0f, br, bg, bb, 115);
                }

                /* Dark slate NATO banner plate (24x12 crisp rect) + faction border */
                if (ops->poly_a) {
                    float pxs[4] = { bx - 12.2f, bx + 12.2f, bx + 12.2f, bx - 12.2f };
                    float pys[4] = { by - 6.0f,  by - 6.0f,  by + 6.0f,  by + 6.0f  };
                    op_poly_a(ops, pxs, pys, 4, 18, 22, 32, 232);
                } else {
                    op_line_a(ops, bx - 12.0f, by, bx + 12.0f, by, 12.0f, 18, 22, 32, 232);
                }
                op_line_a(ops, bx - 12.5f, by - 6.0f, bx + 12.5f, by - 6.0f, 1.4f, br, bg, bb, 255);
                op_line_a(ops, bx - 12.5f, by + 6.0f, bx + 12.5f, by + 6.0f, 1.4f, br, bg, bb, 255);
                op_line_a(ops, bx - 12.0f, by - 6.0f, bx - 12.0f, by + 6.0f, 2.2f, br, bg, bb, 255);
                op_line_a(ops, bx + 12.0f, by - 6.0f, bx + 12.0f, by + 6.0f, 1.4f, br, bg, bb, 255);

                /* Crisp NATO unit-type emblem inside the plate */
                if (bl->unit_type == UNIT_CAVALRY) {
                    op_line_a(ops, bx - 7.0f, by + 4.0f, bx + 7.0f, by - 4.0f, 1.6f, 240, 226, 152, 255);
                } else if (bl->unit_type == UNIT_ARCHER) {
                    /* Faction-cohesive archer chevron + dot (silver-blue vs crimson-gold/bronze) */
                    uint8_t ar = (bl->faction == 1) ? 186 : 232;
                    uint8_t ag = (bl->faction == 1) ? 222 : 148;
                    uint8_t ab = (bl->faction == 1) ? 252 : 108;
                    op_line_a(ops, bx - 6.5f, by + 2.5f, bx, by - 3.5f, 1.6f, ar, ag, ab, 255);
                    op_line_a(ops, bx + 6.5f, by + 2.5f, bx, by - 3.5f, 1.6f, ar, ag, ab, 255);
                    op_disk_a(ops, bx, by + 2.5f, 1.4f, ar, ag, ab, 255);
                } else {
                    op_line_a(ops, bx - 6.5f, by - 3.8f, bx + 6.5f, by + 3.8f, 1.4f, 228, 236, 248, 255);
                    op_line_a(ops, bx - 6.5f, by + 3.8f, bx + 6.5f, by - 3.8f, 1.4f, 228, 236, 248, 255);
                }

                /* Strength fill bar immediately below the plate */
                float sy = by + 8.8f;
                if (ops->poly_a) {
                    float sxs[4] = { bx - 12.2f, bx + 12.2f, bx + 12.2f, bx - 12.2f };
                    float sys[4] = { sy - 1.7f,  sy - 1.7f,  sy + 1.7f,  sy + 1.7f  };
                    op_poly_a(ops, sxs, sys, 4, 14, 16, 22, 232);
                } else {
                    op_line_a(ops, bx - 12.0f, sy, bx + 12.0f, sy, 3.4f, 14, 16, 22, 232);
                }
                float fill_x = (bx - 11.5f) + 23.0f * frac;
                if (fill_x > bx - 11.0f) {
                    if (ops->poly_a) {
                        float fxs[4] = { bx - 11.5f, fill_x, fill_x, bx - 11.5f };
                        float fys[4] = { sy - 1.1f,  sy - 1.1f, sy + 1.1f, sy + 1.1f };
                        op_poly_a(ops, fxs, fys, 4, br, bg, bb, 255);
                    } else {
                        op_line_a(ops, bx - 11.5f, sy, fill_x, sy, 2.2f, br, bg, bb, 255);
                    }
                }
            }
        }
    }

    /* 9. Stage 4 WEGO Deployment Zones & Phase V1 Tiered Order Overlays */
    int wego_ph = world_wego_phase(world);
    if (wego_ph == WEGO_DEPLOY) {
        for (uint8_t fac = 1; fac <= 2; ++fac) {
            Region z;
            world_deploy_zone(world, fac, &z);
            uint8_t zr = (fac == 1) ? 76  : 230;
            uint8_t zg = (fac == 1) ? 158 : 88;
            uint8_t zb = (fac == 1) ? 248 : 84;
            float x0 = z.x, x1 = z.x + z.w;
            float y0 = z.y, y1 = z.y + z.h;
            float front_x = (fac == 1) ? x1 : x0;
            for (float y = y0; y < y1; y += 18.0f) {
                float y_end = y + 10.0f;
                if (y_end > y1) y_end = y1;
                op_line_a(ops, front_x, y, front_x, y_end, 2.2f, zr, zg, zb, 210);
            }
            float perim_w = (fac == 1) ? 1.5f : 1.1f;
            op_line_a(ops, x0, y0, x1, y0, perim_w, zr, zg, zb, 150);
            op_line_a(ops, x0, y1, x1, y1, perim_w, zr, zg, zb, 150);
            float back_x = (fac == 1) ? x0 : x1;
            op_line_a(ops, back_x, y0, back_x, y1, perim_w, zr, zg, zb, 150);
            float bl = fminf(18.0f, 0.2f * fminf(z.w, z.h));
            float bw = (fac == 1) ? 2.6f : 1.8f;
            op_line_a(ops, x0, y0, x0 + bl, y0, bw, zr, zg, zb, 230);
            op_line_a(ops, x0, y0, x0, y0 + bl, bw, zr, zg, zb, 230);
            op_line_a(ops, x1, y0, x1 - bl, y0, bw, zr, zg, zb, 230);
            op_line_a(ops, x1, y0, x1, y0 + bl, bw, zr, zg, zb, 230);
            op_line_a(ops, x0, y1, x0 + bl, y1, bw, zr, zg, zb, 230);
            op_line_a(ops, x0, y1, x0, y1 - bl, bw, zr, zg, zb, 230);
            op_line_a(ops, x1, y1, x1 - bl, y1, bw, zr, zg, zb, 230);
            op_line_a(ops, x1, y1, x1, y1 - bl, bw, zr, zg, zb, 230);
        }
    }

    if (wego_ph != WEGO_OFF && wego_ph != WEGO_DEPLOY) {
        int peek = (ui && ui->peek_orders) ? 1 : 0;
        /* Tier 1 (WEGO_RESOLVE): hide order arrows, formation brackets & yellow anchor rings
           by default; reveal them cleanly while holding Alt/Tab (peek_orders). */
        if (wego_ph == WEGO_RESOLVE && !peek) {
            return;
        }

        int oc = world_wego_order_count(world);
        float S = world_px_per_meter(world);
        if (S < 1.0f) S = 18.0f;
        for (int k = 0; k < oc; ++k) {
            WegoOrder o;
            if (!world_wego_order_info(world, k, &o) || !o.active) continue;
            if (wego_ph == WEGO_PLAN_BLUE && o.faction != 1) continue;
            if (wego_ph == WEGO_PLAN_RED && o.faction != 2) continue;

            /* Tier 2 (WEGO_PLAN): unselected orders render at ~25% alpha; selected/hovered at full brightness */
            int is_focus = 0;
            if (wego_ph == WEGO_RESOLVE) {
                is_focus = peek;
            } else if (ui) {
                if (o.mob_id != MOB_NONE && o.mob_id >= 0 && o.mob_id < 64) {
                    if ((ui->selected_mask & (1ULL << o.mob_id)) != 0 || ui->hovered_mob == o.mob_id) {
                        is_focus = 1;
                    }
                }
            } else {
                is_focus = 1;
            }

            uint8_t base_alpha = (wego_ph == WEGO_RESOLVE) ? 196 : (is_focus ? 242 : 64);
            uint8_t fade_alpha = (wego_ph == WEGO_RESOLVE) ? 132 : (is_focus ? 156 : 44);
            uint8_t gold_alpha = (wego_ph == WEGO_RESOLVE) ? 184 : (is_focus ? 240 : 62);
            if (o.persisted && !is_focus) {
                base_alpha = 52;
                fade_alpha = 36;
                gold_alpha = 50;
            }

            /* Find unit origin centroid */
            float ox = 0.0f, oy = 0.0f;
            int on = 0;
            if (o.mob_id != MOB_NONE) {
                for (size_t a = 0; a < swarm->count; ++a) {
                    if (world_agent_mob(world, a) == o.mob_id && swarm->state[a] == AGENT_ACTIVE) {
                        ox += swarm->x[a];
                        oy += swarm->y[a];
                        on++;
                    }
                }
            } else if (o.cmd_node != CMD_NONE) {
                int la = world_cmd_leader(world, o.cmd_node);
                if (la >= 0 && (size_t)la < swarm->count) {
                    ox = swarm->x[(size_t)la];
                    oy = swarm->y[(size_t)la];
                    on = 1;
                }
            }
            uint8_t gr = (o.faction == 1) ? 45 : 225;
            uint8_t gg = (o.faction == 1) ? 130 : 68;
            uint8_t gb = (o.faction == 1) ? 245 : 62;
            float lw = (wego_ph == WEGO_RESOLVE) ? 1.6f : (is_focus ? 2.4f : 1.5f);
            if (o.persisted) {
                gr = (uint8_t)((gr * 3 + 155 * 2) / 5);
                gg = (uint8_t)((gg * 3 + 155 * 2) / 5);
                gb = (uint8_t)((gb * 3 + 150 * 2) / 5);
                lw *= 0.78f;
            }
            float reach = mob_estimate_turn_reach_px(world, o.mob_id, o.cmd_node,
                                                     o.shape, o.doctrine,
                                                     o.persisted ? 0.0f : o.delay_s, NULL);
            if (on > 0) {
                ox /= (float)on;
                oy /= (float)on;
                scene_draw_reach_arrow(ops, ox, oy, o.anchor.x, o.anchor.y, reach, lw,
                                       gr, gg, gb, base_alpha, fade_alpha, is_focus ? 2 : 1);
            }

            float frontage_px = (o.frontage_m > 1.0f ? o.frontage_m : 7.0f) * S;
            float depth_px = (o.target_ranks > 0 ? (float)o.target_ranks * 0.65f : 2.2f) * S;
            scene_draw_formation_footprint(ops, o.anchor.x, o.anchor.y, o.facing_rad,
                                           o.shape, frontage_px, depth_px, lw, gr, gg, gb, base_alpha);
            if (o.delay_s > 0.1f) {
                op_ring_a(ops, o.anchor.x, o.anchor.y, 10.0f, 1.0f, 1.8f, 250, 200, 40, gold_alpha);
            }
        }
    }
}
