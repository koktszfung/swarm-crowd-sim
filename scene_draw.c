#include "scene_draw.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "common.h"

/* Shared cached 2.5D terrain RGB baker (reused across frames and across both backends). */
static const uint8_t *baked_terrain_rgb(World *world, int w, int h,
                                        uint8_t bg_r, uint8_t bg_g, uint8_t bg_b) {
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
        if (!nb) return NULL;
        t_cache = nb;
        t_w = w; t_h = h; t_world = world; t_sig = sig;
        for (int i = 0; i < w * h; ++i) {
            t_cache[(size_t)i * 3u]     = bg_r;
            t_cache[(size_t)i * 3u + 1] = bg_g;
            t_cache[(size_t)i * 3u + 2] = bg_b;
        }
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

void scene_draw_world(const DrawOps *ops, World *world, const Scenario *scenario, int colour_mode) {
    if (!ops || !world) return;
    int w = WIN_WIDTH;
    int h = WIN_HEIGHT;
    const uint8_t bg_r = 238, bg_g = 234, bg_b = 226;

    if (ops->fill_bg) ops->fill_bg(ops->ctx, bg_r, bg_g, bg_b);

    /* 1. 2.5D terrain & smoke RGB backdrop */
    const uint8_t *bg_layer = NULL;
    if (world_terrain_enabled(world)) {
        bg_layer = baked_terrain_rgb(world, w, h, bg_r, bg_g, bg_b);
    }
    if (world_smoke_enabled(world)) {
        bg_layer = compose_smoke_rgb(world, w, h, bg_layer, bg_r, bg_g, bg_b);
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

    /* 6. Dead soldiers underneath live fighters */
    if (is_combat) {
        for (size_t i = 0; i < swarm->count; ++i) {
            if (swarm->state[i] != AGENT_DEAD) continue;
            uint8_t dr = (swarm->faction[i] == 1) ? 115 : 145;
            uint8_t dg = 108;
            uint8_t db = (swarm->faction[i] == 1) ? 140 : 108;
            ops->disk(ops->ctx, swarm->x[i], swarm->y[i], swarm->r[i] * 0.72f, dr, dg, db);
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
                if (swarm->state[i] == AGENT_ROUTING) {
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
        }

        float th = swarm->theta[i];
        float ct = cosf(th);
        float st = sinf(th);
        if (is_combat && swarm->unit_type[i] == UNIT_CAVALRY) {
            float ext = swarm->r[i] * 0.72f;
            float mrad = swarm->r[i] * 0.72f;
            uint8_t mr = (uint8_t)(r * 0.55f + 52.0f);
            uint8_t mg = (uint8_t)(g * 0.45f + 40.0f);
            uint8_t mb = (uint8_t)(b * 0.40f + 30.0f);
            ops->disk(ops->ctx, swarm->x[i] - ct * ext, swarm->y[i] - st * ext, mrad, mr, mg, mb);
            ops->disk(ops->ctx, swarm->x[i] + ct * ext, swarm->y[i] + st * ext, mrad * 0.92f, mr, mg, mb);
            if (swarm->state[i] == AGENT_ACTIVE) {
                ops->thick_line(ops->ctx,
                                swarm->x[i] + ct * swarm->r[i] * 0.5f,
                                swarm->y[i] + st * swarm->r[i] * 0.5f,
                                swarm->x[i] + ct * swarm->r[i] * 2.1f,
                                swarm->y[i] + st * swarm->r[i] * 2.1f,
                                1.6f, 240, 228, 180);
            }
        } else {
            float sh = swarm->r[i] * 0.55f;
            float rad_sh = swarm->r[i] * 0.62f;
            ops->disk(ops->ctx, swarm->x[i] - st * sh, swarm->y[i] + ct * sh, rad_sh, r, g, b);
            ops->disk(ops->ctx, swarm->x[i] + st * sh, swarm->y[i] - ct * sh, rad_sh, r, g, b);
            if (is_combat && swarm->state[i] == AGENT_ACTIVE) {
                float fx = swarm->x[i] + ct * swarm->r[i] * 0.90f;
                float fy = swarm->y[i] + st * swarm->r[i] * 0.90f;
                float sw_len = swarm->r[i] * 0.85f;
                if (swarm->unit_type[i] == UNIT_ARCHER) {
                    ops->thick_line(ops->ctx, fx - st * sw_len, fy + ct * sw_len,
                                    fx + st * sw_len, fy - ct * sw_len, 1.8f, 170, 128, 62);
                } else {
                    ops->thick_line(ops->ctx, fx - st * sw_len, fy + ct * sw_len,
                                    fx + st * sw_len, fy - ct * sw_len, 2.2f, 245, 240, 220);
                }
            }
        }
        uint8_t hr = (uint8_t)(r * 0.72f);
        uint8_t hg = (uint8_t)(g * 0.72f);
        uint8_t hb = (uint8_t)(b * 0.72f);
        if (is_combat && swarm->state[i] == AGENT_ROUTING) {
            hr = 250; hg = 212; hb = 62;
        } else if (is_combat && swarm->role[i] == ROLE_KING) {
            hr = 250; hg = 204; hb = 21;
        } else if (is_combat && swarm->role[i] == ROLE_LEADER) {
            hr = 255; hg = 248; hb = 220;
        } else if (is_combat && swarm->unit_type[i] == UNIT_CAVALRY) {
            hr = r; hg = g; hb = b;
        }
        ops->disk(ops->ctx, swarm->x[i] + ct * swarm->r[i] * 0.12f,
                  swarm->y[i] + st * swarm->r[i] * 0.12f, swarm->r[i] * 0.52f, hr, hg, hb);

        if (is_combat && swarm->role[i] == ROLE_LEADER && swarm->state[i] == AGENT_ACTIVE) {
            ops->ring_arc(ops->ctx, swarm->x[i], swarm->y[i], swarm->r[i] + 3.5f, 1.0f, 1.6f, 250, 215, 90);
            float px = swarm->x[i];
            float py = swarm->y[i] - swarm->r[i] * 0.4f;
            ops->thick_line(ops->ctx, px, py, px, py - 18.0f, 1.8f, 60, 45, 30);
            ops->thick_line(ops->ctx, px + 1.0f, py - 17.0f, px + 11.0f, py - 14.0f, 3.2f, r, g, b);
            ops->thick_line(ops->ctx, px + 1.0f, py - 17.0f, px + 11.0f, py - 14.0f, 1.2f, 250, 215, 90);
        } else if (is_combat && swarm->role[i] == ROLE_KING) {
            ops->ring_arc(ops->ctx, swarm->x[i], swarm->y[i], swarm->r[i] + 4.5f, 1.0f, 2.2f, 245, 190, 25);
            if (swarm->capture[i] > 0.01f) {
                ops->ring_arc(ops->ctx, swarm->x[i], swarm->y[i], swarm->r[i] + 9.0f,
                              swarm->capture[i], 3.2f, 220, 38, 38);
            }
            if (swarm->state[i] == AGENT_CAPTURED) {
                float d = swarm->r[i] * 1.1f;
                ops->thick_line(ops->ctx, swarm->x[i] - d, swarm->y[i] - d,
                                swarm->x[i] + d, swarm->y[i] + d, 2.5f, 220, 38, 38);
                ops->thick_line(ops->ctx, swarm->x[i] - d, swarm->y[i] + d,
                                swarm->x[i] + d, swarm->y[i] - d, 2.5f, 220, 38, 38);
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

    /* 8. True parabolic 3D ballistic arrow volleys & Macro Tactical Unit Banners */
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
            ops->thick_line(ops->ctx, gx0, gy0, gx1, gy1, 1.0f, 115, 118, 108);
            uint8_t ar = (fac == 1) ? 175 : 255;
            uint8_t ag = (fac == 1) ? 210 : 215;
            uint8_t ab = (fac == 1) ? 255 : 130;
            ops->thick_line(ops->ctx, gx0, gy0 - lift0, gx1, gy1 - lift1, 1.5f, ar, ag, ab);
            ops->disk(ops->ctx, gx1, gy1 - lift1, 1.5f, 255, 250, 220);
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
                ops->thick_line(ops->ctx, bx - 13.0f, by, bx + 13.0f, by, 4.6f, 22, 24, 32);
                float fill_x = (bx - 12.0f) + 24.0f * frac;
                if (fill_x > bx - 11.5f) {
                    ops->thick_line(ops->ctx, bx - 12.0f, by, fill_x, by, 3.0f, br, bg, bb);
                }
                if (ut == UNIT_CAVALRY) {
                    ops->thick_line(ops->ctx, bx - 5.0f, by - 5.0f, bx, by - 9.0f, 1.8f, 250, 210, 60);
                    ops->thick_line(ops->ctx, bx + 5.0f, by - 5.0f, bx, by - 9.0f, 1.8f, 250, 210, 60);
                } else if (ut == UNIT_ARCHER) {
                    ops->thick_line(ops->ctx, bx - 5.0f, by - 6.0f, bx + 5.0f, by - 6.0f, 1.8f, 240, 190, 95);
                    ops->disk(ops->ctx, bx, by - 6.0f, 2.0f, 255, 245, 200);
                }
            }
        }
    }

    /* 9. Stage 4 WEGO Ghost Order Arrows & Formation Footprints (Fog-of-Intent aware) */
    int wego_ph = world_wego_phase(world);
    if (wego_ph != WEGO_OFF) {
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

            /* Dashed movement arrow from current centroid to planned anchor */
            if (on > 0) {
                ox /= (float)on;
                oy /= (float)on;
                float dx = o.anchor.x - ox;
                float dy = o.anchor.y - oy;
                float dist = sqrtf(dx * dx + dy * dy);
                if (dist > 6.0f) {
                    float ux = dx / dist;
                    float uy = dy / dist;
                    float seg = 10.0f;
                    for (float t = 0.0f; t < dist - 8.0f; t += seg * 1.8f) {
                        float t1 = t + seg;
                        if (t1 > dist - 6.0f) t1 = dist - 6.0f;
                        ops->thick_line(ops->ctx, ox + ux * t, oy + uy * t,
                                        ox + ux * t1, oy + uy * t1, lw, gr, gg, gb);
                    }
                    /* Arrowhead */
                    float ax = o.anchor.x;
                    float ay = o.anchor.y;
                    float px = -uy;
                    float py = ux;
                    ops->thick_line(ops->ctx, ax, ay, ax - ux * 10.0f + px * 5.0f, ay - uy * 10.0f + py * 5.0f, lw, gr, gg, gb);
                    ops->thick_line(ops->ctx, ax, ay, ax - ux * 10.0f - px * 5.0f, ay - uy * 10.0f - py * 5.0f, lw, gr, gg, gb);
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
