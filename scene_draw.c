#include "scene_draw.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "common.h"

static inline float terrain_hash_noise(int x, int y) {
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= (h >> 16);
    return (float)(h & 255u) * (1.0f / 255.0f) - 0.5f;
}

/* Shared cached 2.5D terrain RGB baker (reused across frames and across both backends). */
static const uint8_t *baked_terrain_rgb(World *world, int w, int h,
                                        uint8_t bg_r, uint8_t bg_g, uint8_t bg_b) {
    static uint8_t *t_cache = NULL;
    static int t_w = 0, t_h = 0;
    static const World *t_world = NULL;
    static float t_sig = -1.0f;
    UNUSED(bg_r); UNUSED(bg_g); UNUSED(bg_b);

    float z0 = 0.0f, z1 = 0.0f, z2 = 0.0f, z3 = 0.0f, z4 = 0.0f;
    world_sample_terrain(world, 200.0f, 300.0f, &z0, NULL, NULL);
    world_sample_terrain(world, 400.0f, 300.0f, &z1, NULL, NULL);
    world_sample_terrain(world, 600.0f, 300.0f, &z2, NULL, NULL);
    world_sample_terrain(world, 520.0f, 175.0f, &z3, NULL, NULL);
    world_sample_terrain(world, 520.0f, 430.0f, &z4, NULL, NULL);
    float sig = z0 * 13.0f + z1 * 37.0f + z2 * 71.0f + z3 * 113.0f + z4 * 157.0f;

    if (!t_cache || t_w != w || t_h != h || t_world != world || fabsf(t_sig - sig) > 1e-4f) {
        uint8_t *nb = realloc(t_cache, (size_t)w * (size_t)h * 3u);
        if (!nb) return NULL;
        t_cache = nb;
        t_w = w; t_h = h; t_world = world; t_sig = sig;
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                float z = 0.0f, gx = 0.0f, gy = 0.0f;
                world_sample_terrain(world, (float)x, (float)y, &z, &gx, &gy);
                float t = z / 3.2f;
                if (t < 0.0f) t = 0.0f;
                if (t > 1.0f) t = 1.0f;

                /* Rich tactical meadow -> sun-baked highland parchment palette */
                float br = 194.0f + t * 30.0f;
                float bg = 204.0f + t * 4.0f - t * t * 10.0f;
                float bb = 172.0f - t * 18.0f;

                /* Gentle low-frequency grass/earth variation + fine paper grain */
                float patch = sinf((float)x * 0.017f) * cosf((float)y * 0.019f) * 4.5f;
                float grain = terrain_hash_noise(x, y) * 5.5f;
                br += patch + grain;
                bg += patch * 1.1f + grain;
                bb += patch * 0.6f + grain;

                /* Directional NW hillshading for crisp 2.5D relief */
                float dot_sun = -gx * 0.68f - gy * 0.73f;
                float shade = 1.0f + dot_sun * 0.42f;
                if (shade < 0.68f) shade = 0.68f;
                if (shade > 1.18f) shade = 1.18f;
                br *= shade; bg *= shade; bb *= shade;

                float gmag = sqrtf(gx * gx + gy * gy);
                if (gmag > 0.72f) {
                    /* Steep rock escarpment */
                    br = 104.0f + grain * 1.5f;
                    bg = 96.0f + grain * 1.5f;
                    bb = 88.0f + grain * 1.5f;
                } else if (z > 0.18f) {
                    /* Soft anti-aliased topographic contours (0.5m minor, 1.0m major) */
                    float f1 = fabsf(z - roundf(z));
                    float band_major = 0.038f + gmag * 0.06f;
                    if (f1 < band_major) {
                        float a = 1.0f - (f1 / band_major);
                        float dark = 1.0f - a * 0.14f;
                        br *= dark; bg *= dark; bb *= dark;
                    } else {
                        float z2x = z * 2.0f;
                        float f2 = fabsf(z2x - roundf(z2x));
                        float band_minor = 0.055f + gmag * 0.08f;
                        if (f2 < band_minor) {
                            float a = 1.0f - (f2 / band_minor);
                            float dark = 1.0f - a * 0.06f;
                            br *= dark; bg *= dark; bb *= dark;
                        }
                    }
                }

                /* Subtle tactical map grid lines (every 100px) */
                if ((x > 8 && x < w - 8 && (x % 100) == 0) ||
                    (y > 8 && y < h - 8 && (y % 100) == 0)) {
                    br = br * 0.94f + 6.0f;
                    bg = bg * 0.94f + 6.0f;
                    bb = bb * 0.94f + 5.0f;
                }

                /* Soft vignette & tactical map border frame */
                int edge = x < y ? x : y;
                if (w - 1 - x < edge) edge = w - 1 - x;
                if (h - 1 - y < edge) edge = h - 1 - y;
                if (edge < 24) {
                    float vf = (float)edge / 24.0f;
                    float vig = 0.88f + 0.12f * vf;
                    br *= vig; bg *= vig; bb *= vig;
                }
                if (edge == 6 || edge == 7) {
                    br *= 0.82f; bg *= 0.82f; bb *= 0.82f;
                }

                if (br < 0.0f) br = 0.0f; else if (br > 255.0f) br = 255.0f;
                if (bg < 0.0f) bg = 0.0f; else if (bg > 255.0f) bg = 255.0f;
                if (bb < 0.0f) bb = 0.0f; else if (bb > 255.0f) bb = 255.0f;
                size_t idx = ((size_t)y * (size_t)w + (size_t)x) * 3u;
                t_cache[idx]     = (uint8_t)br;
                t_cache[idx + 1] = (uint8_t)bg;
                t_cache[idx + 2] = (uint8_t)bb;
            }
        }
    }
    return t_cache;
}

static const uint8_t *compose_smoke_rgb(World *world, int w, int h,
                                        const uint8_t *base_rgb,
                                        uint8_t bg_r, uint8_t bg_g, uint8_t bg_b) {
    static uint8_t *s_buf = NULL;
    static int s_w = 0, s_h = 0;
    if (!s_buf || s_w != w || s_h != h) {
        uint8_t *nb = realloc(s_buf, (size_t)w * (size_t)h * 3u);
        if (!nb) return base_rgb;
        s_buf = nb; s_w = w; s_h = h;
    }
    if (base_rgb) {
        memcpy(s_buf, base_rgb, (size_t)w * (size_t)h * 3u);
    } else {
        for (int i = 0; i < w * h; ++i) {
            s_buf[(size_t)i * 3u]     = bg_r;
            s_buf[(size_t)i * 3u + 1] = bg_g;
            s_buf[(size_t)i * 3u + 2] = bg_b;
        }
    }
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
    if (!d_buf || d_w != w || d_h != h) {
        uint8_t *nb = realloc(d_buf, (size_t)w * (size_t)h * 3u);
        if (!nb) return base_rgb;
        d_buf = nb; d_w = w; d_h = h;
    }
    if (base_rgb) {
        memcpy(d_buf, base_rgb, (size_t)w * (size_t)h * 3u);
    } else {
        for (int i = 0; i < w * h; ++i) {
            d_buf[(size_t)i * 3u]     = bg_r;
            d_buf[(size_t)i * 3u + 1] = bg_g;
            d_buf[(size_t)i * 3u + 2] = bg_b;
        }
    }
    for (uint8_t fac = 1; fac <= 2; ++fac) {
        Region z;
        world_deploy_zone(world, fac, &z);
        int x0 = (int)floorf(z.x);
        int y0 = (int)floorf(z.y);
        int x1 = (int)ceilf(z.x + z.w);
        int y1 = (int)ceilf(z.y + z.h);
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > w) x1 = w;
        if (y1 > h) y1 = h;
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

void scene_draw_world(const DrawOps *ops, World *world, const Scenario *scenario, int colour_mode) {
    if (!ops || !world) return;
    int w = WIN_WIDTH;
    int h = WIN_HEIGHT;
    const uint8_t bg_r = 238, bg_g = 234, bg_b = 226;

    if (ops->fill_bg) ops->fill_bg(ops->ctx, bg_r, bg_g, bg_b);

    /* 1. 2.5D terrain, smoke & WEGO_DEPLOY zone RGB backdrop */
    const uint8_t *bg_layer = NULL;
    if (world_terrain_enabled(world)) {
        bg_layer = baked_terrain_rgb(world, w, h, bg_r, bg_g, bg_b);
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
                ops->disk(ops->ctx, fx, fy, 13.0f, 232, 92, 32);
                ops->disk(ops->ctx, fx, fy, 7.0f, 255, 204, 64);
            }
        }
    }

    /* 3. Exit beacons */
    int ec = world_exit_count(world);
    for (int e = 0; e < ec; ++e) {
        float ex, ey;
        int open = 1, q = 0;
        if (world_exit_info(world, e, &ex, &ey, &open, &q)) {
            if (open) ops->disk(ops->ctx, ex, ey, 8.0f, 46, 168, 98);
            else      ops->disk(ops->ctx, ex, ey, 8.0f, 212, 48, 48);
        }
    }

    /* 4. Walls */
    Walls *walls = world_walls(world);
    for (size_t i = 0; i < walls->count; ++i) {
        ops->thick_line(ops->ctx, walls->x1[i], walls->y1[i], walls->x2[i], walls->y2[i],
                        7.0f, 27, 36, 68);
    }

    Swarm *swarm = world_swarm(world);
    int evac = world_evac_physics(world);
    int is_lanes = scenario && strcmp(scenario_name(scenario), "evac_lanes") == 0;
    int is_smoke = scenario && strcmp(scenario_name(scenario), "evac_smoke") == 0;
    int is_combat = world_combat_enabled(world);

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
                    ops->thick_line(ops->ctx, swarm->x[i], swarm->y[i],
                                    swarm->x[j], swarm->y[j], 1.5f, 70, 92, 132);
                }
            }
        }
    }

    /* 6. Dead soldiers softly blended underneath live fighters */
    if (is_combat) {
        for (size_t i = 0; i < swarm->count; ++i) {
            if (swarm->state[i] != AGENT_DEAD) continue;
            uint8_t dr = (swarm->faction[i] == 1) ? 148 : 164;
            uint8_t dg = 148;
            uint8_t db = (swarm->faction[i] == 1) ? 156 : 136;
            ops->disk(ops->ctx, swarm->x[i], swarm->y[i], swarm->r[i] * 0.62f, dr, dg, db);
        }
    }

    /* 7. Live agents */
    for (size_t i = 0; i < swarm->count; ++i) {
        if (is_combat && swarm->state[i] == AGENT_DEAD) continue;
        uint8_t r = 43, g = 58, b = 103;
        MobId mob = world_agent_mob(world, i);
        if (mob_alive(world, mob)) mob_rgb(world, mob, &r, &g, &b);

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
                ops->disk(ops->ctx, swarm->x[i] + alt * 3.5f, swarm->y[i] + alt * 3.5f,
                          swarm->r[i] * 0.7f, 60, 60, 68);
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

        float th = swarm->theta[i];
        float ct = cosf(th);
        float st = sinf(th);

        /* Subtle 2.5D ground contact shadow */
        if (is_combat) {
            ops->disk(ops->ctx, swarm->x[i] + 0.85f, swarm->y[i] + 1.05f,
                      swarm->r[i] * 0.92f, 118, 122, 106);
        }

        if (is_combat && swarm->unit_type[i] == UNIT_CAVALRY) {
            float ext = swarm->r[i] * 0.78f;
            float mrad = swarm->r[i] * 0.74f;
            /* Charging dust trail behind fast cavalry */
            if (swarm->state[i] == AGENT_ACTIVE && world_agent_speed(world, i) > 36.0f) {
                ops->disk(ops->ctx, swarm->x[i] - ct * swarm->r[i] * 1.9f,
                          swarm->y[i] - st * swarm->r[i] * 1.9f,
                          swarm->r[i] * 0.65f, 186, 178, 154);
            }
            /* Warm chestnut/bay mount */
            uint8_t mr = 104, mg = 68, mb = 44;
            ops->disk(ops->ctx, swarm->x[i] - ct * ext, swarm->y[i] - st * ext, mrad, mr, mg, mb);
            ops->disk(ops->ctx, swarm->x[i] + ct * ext, swarm->y[i] + st * ext, mrad * 0.90f, mr, mg, mb);
            if (swarm->state[i] == AGENT_ACTIVE) {
                ops->thick_line(ops->ctx,
                                swarm->x[i] + ct * swarm->r[i] * 0.4f,
                                swarm->y[i] + st * swarm->r[i] * 0.4f,
                                swarm->x[i] + ct * swarm->r[i] * 2.3f,
                                swarm->y[i] + st * swarm->r[i] * 2.3f,
                                1.6f, 242, 236, 206);
            }
        } else {
            float sh = swarm->r[i] * 0.56f;
            float rad_sh = swarm->r[i] * 0.62f;
            ops->disk(ops->ctx, swarm->x[i] - st * sh, swarm->y[i] + ct * sh, rad_sh, r, g, b);
            ops->disk(ops->ctx, swarm->x[i] + st * sh, swarm->y[i] - ct * sh, rad_sh, r, g, b);
            if (is_combat && swarm->state[i] == AGENT_ACTIVE) {
                float fx = swarm->x[i] + ct * swarm->r[i] * 0.92f;
                float fy = swarm->y[i] + st * swarm->r[i] * 0.92f;
                float sw_len = swarm->r[i] * 0.88f;
                if (swarm->unit_type[i] == UNIT_ARCHER) {
                    ops->thick_line(ops->ctx, fx - st * sw_len, fy + ct * sw_len,
                                    fx + st * sw_len, fy - ct * sw_len, 1.8f, 150, 108, 48);
                } else {
                    ops->thick_line(ops->ctx, fx - st * sw_len, fy + ct * sw_len,
                                    fx + st * sw_len, fy - ct * sw_len, 2.2f, 238, 234, 218);
                }
            }
        }

        /* Head / helmet / role crown */
        uint8_t hr = (uint8_t)(r * 0.68f);
        uint8_t hg = (uint8_t)(g * 0.68f);
        uint8_t hb = (uint8_t)(b * 0.68f);
        float head_off = 0.12f;
        float head_rad = 0.54f;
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
                /* Lowered / hunched cornered posture: crown retreats & desaturates under capture pressure */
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
            hr = r; hg = g; hb = b;
        }
        ops->disk(ops->ctx, swarm->x[i] + ct * swarm->r[i] * head_off,
                  swarm->y[i] + st * swarm->r[i] * head_off, swarm->r[i] * head_rad, hr, hg, hb);

        /* Subtle melee clash sparks at high-pressure combat fronts */
        if (is_combat && swarm->state[i] == AGENT_ACTIVE &&
            world_agent_pressure(world, i) > 260.0f && ((i * 37u) & 7u) == 0u) {
            float spx = swarm->x[i] + ct * swarm->r[i] * 1.15f;
            float spy = swarm->y[i] + st * swarm->r[i] * 1.15f;
            ops->disk(ops->ctx, spx, spy, 1.4f, 255, 224, 128);
        }

        if (is_combat && swarm->role[i] == ROLE_LEADER && swarm->state[i] == AGENT_ACTIVE) {
            ops->ring_arc(ops->ctx, swarm->x[i], swarm->y[i], swarm->r[i] + 4.0f, 1.0f, 1.8f, 252, 218, 86);
            float px = swarm->x[i];
            float py = swarm->y[i] - swarm->r[i] * 0.4f;
            ops->thick_line(ops->ctx, px, py, px, py - 19.0f, 1.8f, 52, 40, 28);
            ops->thick_line(ops->ctx, px + 1.0f, py - 18.0f, px + 12.0f, py - 14.5f, 3.6f, r, g, b);
            ops->thick_line(ops->ctx, px + 1.0f, py - 18.0f, px + 12.0f, py - 14.5f, 1.3f, 255, 220, 92);
        } else if (is_combat && swarm->role[i] == ROLE_KING) {
            float cap = swarm->capture[i];
            int pinned = world_king_pinned(world, swarm->faction[i]);
            if (king_cornered) {
                /* Distressed warning halo replaces proud royal gold when guard is gone, pinned, or under pressure */
                uint8_t wr = 242;
                uint8_t wg = (cap > 0.25f || pinned >= 2) ? 68 : 142;
                uint8_t wb = (cap > 0.25f || pinned >= 2) ? 54 : 52;
                ops->ring_arc(ops->ctx, swarm->x[i], swarm->y[i], swarm->r[i] + 5.2f, 1.0f, 2.2f, wr, wg, wb);
                ops->ring_arc(ops->ctx, swarm->x[i], swarm->y[i], swarm->r[i] + 8.2f, 0.75f, 1.3f, 255, 198, 120);
                if (pinned > 0) {
                    /* Cornered / boundary-pinned warning brackets around halo (2=border, 4=corner) */
                    float br_r = swarm->r[i] + 10.5f;
                    float tick = 4.2f;
                    int n_br = (pinned >= 2) ? 4 : 2;
                    uint8_t pr = (pinned >= 2) ? 242 : 248;
                    uint8_t pg = (pinned >= 2) ? 56  : 158;
                    uint8_t pb = (pinned >= 2) ? 52  : 46;
                    for (int bi = 0; bi < n_br; ++bi) {
                        float ang = 0.785398f + (float)bi * 1.570796f;
                        float cxp = swarm->x[i] + cosf(ang) * br_r;
                        float cyp = swarm->y[i] + sinf(ang) * br_r;
                        float tx = -sinf(ang) * tick;
                        float ty =  cosf(ang) * tick;
                        ops->thick_line(ops->ctx, cxp - tx, cyp - ty, cxp + tx, cyp + ty, 2.0f, pr, pg, pb);
                    }
                }
                if (cap < 0.55f) {
                    /* Hunched defensive guard bar in front of cornered King */
                    float fx = swarm->x[i] + ct * swarm->r[i] * 0.72f;
                    float fy = swarm->y[i] + st * swarm->r[i] * 0.72f;
                    float px = -st * swarm->r[i] * 0.72f;
                    float py =  ct * swarm->r[i] * 0.72f;
                    ops->thick_line(ops->ctx, fx - px, fy - py, fx + px, fy + py, 2.0f, 224, 212, 182);
                }
            } else {
                ops->ring_arc(ops->ctx, swarm->x[i], swarm->y[i], swarm->r[i] + 5.5f, 1.0f, 2.4f, 255, 204, 38);
                ops->ring_arc(ops->ctx, swarm->x[i], swarm->y[i], swarm->r[i] + 8.5f, 1.0f, 1.1f, 255, 238, 145);
            }
            if (cap > 0.01f) {
                /* Subtle track + bold crimson capture fill arc reflecting rapid capture progress */
                ops->ring_arc(ops->ctx, swarm->x[i], swarm->y[i], swarm->r[i] + 11.5f,
                              1.0f, 1.5f, 44, 28, 32);
                ops->ring_arc(ops->ctx, swarm->x[i], swarm->y[i], swarm->r[i] + 11.5f,
                              cap, 3.2f + cap * 1.4f, 236, 42, 42);
            }
            if ((king_cornered && cap >= 0.50f) || swarm->state[i] == AGENT_CAPTURED) {
                /* Raised white surrender pennant cue when yielding or captured */
                float sx = swarm->x[i] + swarm->r[i] * 0.45f;
                float sy = swarm->y[i] - swarm->r[i] * 0.25f;
                ops->thick_line(ops->ctx, sx, sy, sx, sy - 15.0f, 1.6f, 68, 56, 48);
                ops->thick_line(ops->ctx, sx + 1.0f, sy - 14.0f, sx + 10.5f, sy - 11.5f, 4.2f, 248, 248, 245);
                ops->thick_line(ops->ctx, sx + 1.0f, sy - 14.0f, sx + 10.5f, sy - 11.5f, 1.1f, 226, 62, 58);
            }
            if (swarm->state[i] == AGENT_CAPTURED) {
                float d = swarm->r[i] * 1.2f;
                ops->thick_line(ops->ctx, swarm->x[i] - d, swarm->y[i] - d,
                                swarm->x[i] + d, swarm->y[i] + d, 2.6f, 224, 38, 38);
                ops->thick_line(ops->ctx, swarm->x[i] - d, swarm->y[i] + d,
                                swarm->x[i] + d, swarm->y[i] - d, 2.6f, 224, 38, 38);
            }
        }
        if (swarm->state[i] == AGENT_FALLEN) {
            float d = swarm->r[i] * 0.75f;
            ops->thick_line(ops->ctx, swarm->x[i] - d, swarm->y[i] - d,
                            swarm->x[i] + d, swarm->y[i] + d, 2.0f, 220, 40, 40);
            ops->thick_line(ops->ctx, swarm->x[i] - d, swarm->y[i] + d,
                            swarm->x[i] + d, swarm->y[i] - d, 2.0f, 220, 40, 40);
        }
    }

    /* 8. Parabolic 3D ballistic arrow volleys & NATO-style Tactical Unit Banners */
    if (is_combat) {
        float S = world_px_per_meter(world);
        if (S < 0.1f) S = 10.0f;
        float shaft_px  = 0.90f * S; /* ~0.90 m world-space arrow shaft */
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
            float pf = p0 + (p1 - p0) * 0.30f; /* subtle tail fletching segment */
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
            /* Ground shadow */
            ops->thick_line(ops->ctx, gx0, gy0, gx1, gy1, shadow_w, 108, 112, 102);
            /* Crisp wooden shaft */
            ops->thick_line(ops->ctx, gx0, gy0 - lift0, gx1, gy1 - lift1, shaft_w, 224, 214, 188);
            /* Subtle faction-colored fletching at tail */
            uint8_t fr = (fac == 1) ? 145 : 255;
            uint8_t fg = (fac == 1) ? 205 : 195;
            uint8_t fb = (fac == 1) ? 255 : 110;
            ops->thick_line(ops->ctx, gx0, gy0 - lift0, gxf, gyf - liftf, fletch_w, fr, fg, fb);
            /* Small bright arrowhead tip */
            ops->disk(ops->ctx, gx1, gy1 - lift1, head_r, 255, 250, 228);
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
                uint8_t br = (fac == 1) ? 56  : 220;
                uint8_t bg = (fac == 1) ? 132 : 64;
                uint8_t bb = (fac == 1) ? 236 : 64;
                float bx = cx;
                float by = cy - 16.0f;

                /* Dark slate NATO banner plate (24x12) + faction border */
                ops->thick_line(ops->ctx, bx - 12.0f, by, bx + 12.0f, by, 12.0f, 18, 22, 32);
                ops->thick_line(ops->ctx, bx - 12.5f, by - 6.0f, bx + 12.5f, by - 6.0f, 1.4f, br, bg, bb);
                ops->thick_line(ops->ctx, bx - 12.5f, by + 6.0f, bx + 12.5f, by + 6.0f, 1.4f, br, bg, bb);
                ops->thick_line(ops->ctx, bx - 12.0f, by - 6.0f, bx - 12.0f, by + 6.0f, 2.2f, br, bg, bb);
                ops->thick_line(ops->ctx, bx + 12.0f, by - 6.0f, bx + 12.0f, by + 6.0f, 1.4f, br, bg, bb);

                /* Crisp NATO unit-type emblem inside the plate */
                if (ut == UNIT_CAVALRY) {
                    /* Cavalry diagonal slash */
                    ops->thick_line(ops->ctx, bx - 7.0f, by + 4.0f, bx + 7.0f, by - 4.0f, 1.6f, 245, 222, 118);
                } else if (ut == UNIT_ARCHER) {
                    /* Archer chevron + dot */
                    ops->thick_line(ops->ctx, bx - 6.5f, by + 2.5f, bx, by - 3.5f, 1.6f, 240, 212, 132);
                    ops->thick_line(ops->ctx, bx + 6.5f, by + 2.5f, bx, by - 3.5f, 1.6f, 240, 212, 132);
                    ops->disk(ops->ctx, bx, by + 2.5f, 1.4f, 245, 232, 175);
                } else {
                    /* Infantry cross X */
                    ops->thick_line(ops->ctx, bx - 6.5f, by - 3.8f, bx + 6.5f, by + 3.8f, 1.4f, 228, 236, 248);
                    ops->thick_line(ops->ctx, bx - 6.5f, by + 3.8f, bx + 6.5f, by - 3.8f, 1.4f, 228, 236, 248);
                }

                /* Strength fill bar immediately below the plate */
                float sy = by + 8.8f;
                ops->thick_line(ops->ctx, bx - 12.0f, sy, bx + 12.0f, sy, 3.4f, 14, 16, 22);
                float fill_x = (bx - 11.5f) + 23.0f * frac;
                if (fill_x > bx - 11.0f) {
                    ops->thick_line(ops->ctx, bx - 11.5f, sy, fill_x, sy, 2.2f, br, bg, bb);
                }
            }
        }
    }

    /* 9. Stage 4 WEGO Deployment Zones & Ghost Order Arrows (Fog-of-Intent aware) */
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
            /* Crisp dashed front line of deployment zone */
            for (float y = y0; y < y1; y += 18.0f) {
                float y_end = y + 10.0f;
                if (y_end > y1) y_end = y1;
                ops->thick_line(ops->ctx, front_x, y, front_x, y_end, 2.2f, zr, zg, zb);
            }
            /* Subtle outer zone perimeter */
            float perim_w = (fac == 1) ? 1.5f : 1.1f;
            ops->thick_line(ops->ctx, x0, y0, x1, y0, perim_w, zr, zg, zb);
            ops->thick_line(ops->ctx, x0, y1, x1, y1, perim_w, zr, zg, zb);
            float back_x = (fac == 1) ? x0 : x1;
            ops->thick_line(ops->ctx, back_x, y0, back_x, y1, perim_w, zr, zg, zb);
            /* Crisp corner L-brackets highlighting exact deployment bounds */
            float bl = fminf(18.0f, 0.2f * fminf(z.w, z.h));
            float bw = (fac == 1) ? 2.6f : 1.8f;
            ops->thick_line(ops->ctx, x0, y0, x0 + bl, y0, bw, zr, zg, zb);
            ops->thick_line(ops->ctx, x0, y0, x0, y0 + bl, bw, zr, zg, zb);
            ops->thick_line(ops->ctx, x1, y0, x1 - bl, y0, bw, zr, zg, zb);
            ops->thick_line(ops->ctx, x1, y0, x1, y0 + bl, bw, zr, zg, zb);
            ops->thick_line(ops->ctx, x0, y1, x0 + bl, y1, bw, zr, zg, zb);
            ops->thick_line(ops->ctx, x0, y1, x0, y1 - bl, bw, zr, zg, zb);
            ops->thick_line(ops->ctx, x1, y1, x1 - bl, y1, bw, zr, zg, zb);
            ops->thick_line(ops->ctx, x1, y1, x1, y1 - bl, bw, zr, zg, zb);
        }
    }
    if (wego_ph != WEGO_OFF && wego_ph != WEGO_DEPLOY) {
        int oc = world_wego_order_count(world);
        float S = world_px_per_meter(world);
        if (S < 1.0f) S = 18.0f;
        for (int k = 0; k < oc; ++k) {
            WegoOrder o;
            if (!world_wego_order_info(world, k, &o) || !o.active) continue;
            if (wego_ph == WEGO_PLAN_BLUE && o.faction != 1) continue;
            if (wego_ph == WEGO_PLAN_RED && o.faction != 2) continue;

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
            float lw = (wego_ph == WEGO_RESOLVE) ? 1.4f : 2.4f;
            if (o.persisted) {
                /* Continuing unfulfilled order from previous turn: dimmer ghost path */
                gr = (uint8_t)((gr * 3 + 155 * 2) / 5);
                gg = (uint8_t)((gg * 3 + 155 * 2) / 5);
                gb = (uint8_t)((gb * 3 + 150 * 2) / 5);
                lw *= 0.72f;
            }
            /* Faded color for segments beyond 1-turn reach */
            uint8_t fr = (uint8_t)((gr + 178) / 2);
            uint8_t fg = (uint8_t)((gg + 176) / 2);
            uint8_t fb = (uint8_t)((gb + 170) / 2);

            float v_eff = 0.0f;
            float reach = mob_estimate_turn_reach_px(world, o.mob_id, o.cmd_node,
                                                     o.shape, o.doctrine,
                                                     o.persisted ? 0.0f : o.delay_s, &v_eff);
            (void)v_eff;

            /* 1-turn reach arrow: solid/bright up to reach mark (with tick/ring), dashed/faded beyond */
            if (on > 0) {
                ox /= (float)on;
                oy /= (float)on;
                float dx = o.anchor.x - ox;
                float dy = o.anchor.y - oy;
                float dist = sqrtf(dx * dx + dy * dy);
                if (dist > 6.0f) {
                    float ux = dx / dist;
                    float uy = dy / dist;
                    float px = -uy;
                    float py = ux;
                    float solid_end = (reach < dist) ? reach : dist;
                    if (solid_end > 2.0f) {
                        ops->thick_line(ops->ctx, ox, oy,
                                        ox + ux * solid_end, oy + uy * solid_end,
                                        lw, gr, gg, gb);
                    }
                    int multi_turn = (dist > reach + 4.0f);
                    if (multi_turn) {
                        float mx = ox + ux * reach;
                        float my = oy + uy * reach;
                        /* 1-turn reach tick + ring */
                        ops->ring_arc(ops->ctx, mx, my, 4.8f, 1.0f, 1.6f, gr, gg, gb);
                        ops->thick_line(ops->ctx, mx - px * 6.5f, my - py * 6.5f,
                                        mx + px * 6.5f, my + py * 6.5f, 1.8f, 250, 215, 70);
                        /* Dashed/faded remainder beyond 1-turn reach */
                        float seg = 9.0f;
                        for (float t = reach + 4.0f; t < dist - 8.0f; t += seg * 1.85f) {
                            float t1 = t + seg;
                            if (t1 > dist - 6.0f) t1 = dist - 6.0f;
                            ops->thick_line(ops->ctx, ox + ux * t, oy + uy * t,
                                            ox + ux * t1, oy + uy * t1,
                                            lw * 0.78f, fr, fg, fb);
                        }
                    }
                    /* Arrowhead */
                    float ax = o.anchor.x;
                    float ay = o.anchor.y;
                    uint8_t ar = multi_turn ? fr : gr;
                    uint8_t ag = multi_turn ? fg : gg;
                    uint8_t ab = multi_turn ? fb : gb;
                    ops->thick_line(ops->ctx, ax, ay, ax - ux * 10.0f + px * 5.0f, ay - uy * 10.0f + py * 5.0f, lw, ar, ag, ab);
                    ops->thick_line(ops->ctx, ax, ay, ax - ux * 10.0f - px * 5.0f, ay - uy * 10.0f - py * 5.0f, lw, ar, ag, ab);
                }
            }

            /* Ghost formation footprint at anchor oriented along facing_rad */
            float fx = cosf(o.facing_rad);
            float fy = sinf(o.facing_rad);
            float rx = -fy;
            float ry = fx;
            float hw = (o.frontage_m > 1.0f ? 0.5f * o.frontage_m : 3.5f) * S;
            float hd = (o.target_ranks > 0 ? (float)o.target_ranks * 0.65f : 2.2f) * S;
            if (o.shape == FORM_WEDGE) {
                float tipx = o.anchor.x + fx * 6.0f;
                float tipy = o.anchor.y + fy * 6.0f;
                float lx = o.anchor.x - fx * hd - rx * hw * 0.7f;
                float ly = o.anchor.y - fy * hd - ry * hw * 0.7f;
                float rpx = o.anchor.x - fx * hd + rx * hw * 0.7f;
                float rpy = o.anchor.y - fy * hd + ry * hw * 0.7f;
                ops->thick_line(ops->ctx, tipx, tipy, lx, ly, lw, gr, gg, gb);
                ops->thick_line(ops->ctx, tipx, tipy, rpx, rpy, lw, gr, gg, gb);
                ops->thick_line(ops->ctx, lx, ly, rpx, rpy, lw * 0.7f, gr, gg, gb);
            } else if (o.shape == FORM_RING) {
                ops->ring_arc(ops->ctx, o.anchor.x, o.anchor.y, fmaxf(18.0f, hw * 0.6f), 1.0f, lw, gr, gg, gb);
            } else if (o.shape == FORM_SQUARE) {
                float srad = fmaxf(18.0f, hw * 0.55f);
                float c0x = o.anchor.x + fx * srad - rx * srad, c0y = o.anchor.y + fy * srad - ry * srad;
                float c1x = o.anchor.x + fx * srad + rx * srad, c1y = o.anchor.y + fy * srad + ry * srad;
                float c2x = o.anchor.x - fx * srad + rx * srad, c2y = o.anchor.y - fy * srad + ry * srad;
                float c3x = o.anchor.x - fx * srad - rx * srad, c3y = o.anchor.y - fy * srad - ry * srad;
                ops->thick_line(ops->ctx, c0x, c0y, c1x, c1y, lw, gr, gg, gb);
                ops->thick_line(ops->ctx, c1x, c1y, c2x, c2y, lw, gr, gg, gb);
                ops->thick_line(ops->ctx, c2x, c2y, c3x, c3y, lw, gr, gg, gb);
                ops->thick_line(ops->ctx, c3x, c3y, c0x, c0y, lw, gr, gg, gb);
            } else {
                /* FORM_LINE / FORM_SKIRMISH */
                float lx = o.anchor.x - rx * hw, ly = o.anchor.y - ry * hw;
                float rpx = o.anchor.x + rx * hw, rpy = o.anchor.y + ry * hw;
                ops->thick_line(ops->ctx, lx, ly, rpx, rpy, lw + 0.6f, gr, gg, gb);
                ops->thick_line(ops->ctx, lx, ly, lx - fx * hd, ly - fy * hd, lw * 0.7f, gr, gg, gb);
                ops->thick_line(ops->ctx, rpx, rpy, rpx - fx * hd, rpy - fy * hd, lw * 0.7f, gr, gg, gb);
                ops->thick_line(ops->ctx, o.anchor.x, o.anchor.y,
                                o.anchor.x + fx * 12.0f, o.anchor.y + fy * 12.0f, lw, 250, 215, 70);
            }
            if (o.delay_s > 0.1f) {
                ops->ring_arc(ops->ctx, o.anchor.x, o.anchor.y, 10.0f, 1.0f, 1.8f, 250, 200, 40);
            }
        }
    }
}
