#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#define STR(x)  #x
#define XSTR(x) STR(x)

#define UNUSED(x)        (void)(x)
#define ARRAY_COUNT(arr) (sizeof(arr) / sizeof((arr)[0]))

#define PHYSICS_DT       0.01f
#define PHYSICS_SPEEDUP  2.0f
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
#define ZOOM_SCALE   2.0f
#define MIN_SCALE    0.125f
#define MAX_SCALE    8.0f

#define FONT_SIZE    16
#define FONT_SIZE_SM 13
#define FONT_SIZE_MD 16
#define DEBUG 1
#define DEBUG_DELTATIME 1
#define DEBUG_CAMERA_POS 1
#define DEBUG_SWARM_COORD 0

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
