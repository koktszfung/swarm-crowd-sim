#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <stdio.h>
#include <math.h>

#define STR(x)  #x
#define XSTR(x) STR(x)

#define UNUSED(x)        (void)(x)
#define ARRAY_COUNT(arr) (sizeof(arr) / sizeof((arr)[0]))

#define PI_F              3.14159265f
#define TWO_PI_F          6.28318530f
#define PHYSICS_DT        0.01f
#define PHYSICS_SPEEDUP   2.0f
#define WEGO_TURN_STEPS   400
#define WEGO_TURN_SECONDS 4.0f
#define WIN_WIDTH          1600
#define WIN_HEIGHT         1000
#define WORLD_WIDTH        WIN_WIDTH
#define WORLD_HEIGHT       WIN_HEIGHT
#define DEFAULT_WIN_WIDTH  1280
#define DEFAULT_WIN_HEIGHT 800
#define MIN_WIN_WIDTH      800
#define MIN_WIN_HEIGHT     560
#define AGENT_RADIUS_MAX   15.0f
#define CELL_DIM           (AGENT_RADIUS_MAX * 2.0f)

#define CAMERA_SPEED 200.0f
#define MIN_SCALE    0.125f
#define MAX_SCALE    8.0f

#define FONT_SIZE_SM 13
#define FONT_SIZE_MD 16
#define DEBUG 1

/* Shared scalar math helpers */
static inline float clampf(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static inline float clamp01(float v) {
    return clampf(v, 0.0f, 1.0f);
}

static inline uint8_t clamp255(float v) {
    if (v <= 0.0f) return 0u;
    if (v >= 255.0f) return 255u;
    return (uint8_t)(v + 0.5f);
}

static inline int clampi(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static inline float lerpf(float a, float b, float t) {
    return a + (b - a) * t;
}

static inline float smoothstepf(float edge0, float edge1, float x) {
    float t = clamp01((x - edge0) / (edge1 - edge0));
    return t * t * (3.0f - 2.0f * t);
}

/* Deterministic single-source-of-truth xorshift32 PRNG */
static inline uint32_t xorshift32_u32(uint32_t *state) {
    uint32_t x = *state;
    if (x == 0) x = 0x6D2B79F5u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

static inline float xorshift32_unit(uint32_t *state) {
    return (float)(xorshift32_u32(state) >> 8) * (1.0f / 16777216.0f);
}

static inline float xorshift32_range(uint32_t *state, float lo, float hi) {
    return lo + (hi - lo) * xorshift32_unit(state);
}

/* Type-generic realloc helper */
static inline bool grow_array_raw(void **ptr, size_t elem_size, size_t count) {
    void *grown = realloc(*ptr, elem_size * count);
    if (!grown) return false;
    *ptr = grown;
    return true;
}

#define GROW_ARRAY(ptr, count) grow_array_raw((void **)&(ptr), sizeof(*(ptr)), (count))

/* 2D geometry helpers */
static inline float point_seg_dist_sq(float px, float py,
                                      float ax, float ay, float bx, float by,
                                      float *out_cx, float *out_cy) {
    float sx = bx - ax;
    float sy = by - ay;
    float len2 = sx * sx + sy * sy;
    float t = 0.0f;
    if (len2 > 1e-12f) {
        t = clamp01(((px - ax) * sx + (py - ay) * sy) / len2);
    }
    float cx = ax + t * sx;
    float cy = ay + t * sy;
    if (out_cx) *out_cx = cx;
    if (out_cy) *out_cy = cy;
    float dx = px - cx;
    float dy = py - cy;
    return dx * dx + dy * dy;
}

static inline bool seg_intersect_2d(float ax, float ay, float bx, float by,
                                    float cx, float cy, float dx, float dy,
                                    float u_eps) {
    float rx = bx - ax, ry = by - ay;
    float sx = dx - cx, sy = dy - cy;
    float den = rx * sy - ry * sx;
    if (fabsf(den) < 1e-8f) return false;
    float t = ((cx - ax) * sy - (cy - ay) * sx) / den;
    float u = ((cx - ax) * ry - (cy - ay) * rx) / den;
    return t > 1e-4f && t < 1.0f - 1e-4f && u >= u_eps && u <= 1.0f - u_eps;
}

static inline bool write_ppm_rgb24(const char *path, const uint8_t *rgb, int w, int h) {
    FILE *fp = fopen(path, "wb");
    if (!fp) return false;
    fprintf(fp, "P6\n%d %d\n255\n", w, h);
    size_t nbytes = (size_t)w * (size_t)h * 3u;
    bool ok = (fwrite(rgb, 1, nbytes, fp) == nbytes);
    fclose(fp);
    return ok;
}

