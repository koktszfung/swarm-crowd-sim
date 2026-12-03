#include "mob.h"

#include <stdio.h>
#include <stdlib.h>
#include <math.h>

static void put_px(uint8_t *rgb, int w, int h, int x, int y, uint8_t r, uint8_t g, uint8_t b) {
    if (x < 0 || y < 0 || x >= w || y >= h) return;
    size_t i = ((size_t)y * (size_t)w + (size_t)x) * 3u;
    rgb[i] = r;
    rgb[i + 1] = g;
    rgb[i + 2] = b;
}

static void fill(uint8_t *rgb, int w, int h, uint8_t r, uint8_t g, uint8_t b) {
    for (int i = 0; i < w * h; ++i) {
        rgb[(size_t)i * 3u] = r;
        rgb[(size_t)i * 3u + 1u] = g;
        rgb[(size_t)i * 3u + 2u] = b;
    }
}

static void draw_line(uint8_t *rgb, int w, int h, int x0, int y0, int x1, int y1,
                      uint8_t r, uint8_t g, uint8_t b) {
    int dx = abs(x1 - x0);
    int dy = abs(y1 - y0);
    int sx = x0 < x1 ? 1 : -1;
    int sy = y0 < y1 ? 1 : -1;
    int err = dx - dy;
    for (;;) {
        for (int oy = -1; oy <= 1; ++oy) {
            for (int ox = -1; ox <= 1; ++ox) put_px(rgb, w, h, x0 + ox, y0 + oy, r, g, b);
        }
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 > -dy) {
            err -= dy;
            x0 += sx;
        }
        if (e2 < dx) {
            err += dx;
            y0 += sy;
        }
    }
}

static void fill_circle(uint8_t *rgb, int w, int h, int cx, int cy, int radius,
                        uint8_t r, uint8_t g, uint8_t b) {
    if (radius < 1) radius = 1;
    for (int y = -radius; y <= radius; ++y) {
        int xx = (int)sqrtf((float)(radius * radius - y * y));
        for (int x = -xx; x <= xx; ++x) put_px(rgb, w, h, cx + x, cy + y, r, g, b);
    }
}

int frame_write_ppm(const char *path, World *world) {
    const int w = WIN_WIDTH;
    const int h = WIN_HEIGHT;
    uint8_t *rgb = malloc((size_t)w * (size_t)h * 3u);
    if (!rgb) return 0;
    fill(rgb, w, h, 28, 34, 46);
    Walls *walls = world_walls(world);
    for (size_t i = 0; i < walls->count; ++i) {
        draw_line(rgb, w, h,
                  (int)walls->x1[i], (int)walls->y1[i],
                  (int)walls->x2[i], (int)walls->y2[i],
                  230, 236, 245);
    }
    for (int id = 0; id < world_mob_slots(); ++id) {
        Vec2 goal;
        if (!mob_goal_point(world, id, &goal)) continue;
        int gx = (int)goal.x;
        int gy = (int)goal.y;
        draw_line(rgb, w, h, gx - 8, gy, gx + 8, gy, 255, 255, 255);
        draw_line(rgb, w, h, gx, gy - 8, gx, gy + 8, 255, 255, 255);
    }
    Swarm *swarm = world_swarm(world);
    for (size_t i = 0; i < swarm->count; ++i) {
        uint8_t r = 230, g = 230, b = 230;
        MobId mob = world_agent_mob(world, i);
        if (mob_alive(world, mob)) mob_rgb(world, mob, &r, &g, &b);
        int rad = (int)(swarm->r[i] + 0.5f);
        fill_circle(rgb, w, h, (int)swarm->x[i], (int)swarm->y[i], rad + 1, 12, 14, 20);
        fill_circle(rgb, w, h, (int)swarm->x[i], (int)swarm->y[i], rad, r, g, b);
    }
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
