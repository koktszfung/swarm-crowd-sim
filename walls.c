#include "walls.h"

static bool grow_float_array(float **ptr, size_t count) {
    float *grown = realloc(*ptr, sizeof(*grown) * count);
    if (!grown) return false;
    *ptr = grown;
    return true;
}

Walls* walls_create(size_t initial_capacity) {
    if (initial_capacity == 0) {
        fprintf(stderr, "Wall capacity must not be 0\n");
        return NULL;
    }

    Walls* walls = calloc(1, sizeof(*walls));
    if (!walls) {
        fprintf(stderr, "Failed to allocate memory for Walls\n");
        return NULL;
    }

    walls->x1 = malloc(sizeof(*walls->x1) * initial_capacity);
    walls->y1 = malloc(sizeof(*walls->y1) * initial_capacity);
    walls->x2 = malloc(sizeof(*walls->x2) * initial_capacity);
    walls->y2 = malloc(sizeof(*walls->y2) * initial_capacity);
    if (!walls->x1 || !walls->y1 || !walls->x2 || !walls->y2) {
        fprintf(stderr, "Failed to allocate memory for Walls\n");
        walls_destroy(walls);
        return NULL;
    }
    walls->count = 0;
    walls->capacity = initial_capacity;

    return walls;
}

bool walls_reserve(Walls *walls, size_t extra_capacity) {
    if (walls->count + extra_capacity <= walls->capacity) return true;

    size_t new_capacity = walls->capacity + extra_capacity;
    if (new_capacity < walls->capacity * 2) new_capacity = walls->capacity * 2;  // exponential growth

    if (!grow_float_array(&walls->x1, new_capacity) ||
        !grow_float_array(&walls->y1, new_capacity) ||
        !grow_float_array(&walls->x2, new_capacity) ||
        !grow_float_array(&walls->y2, new_capacity)) {
        fprintf(stderr, "Failed to grow Walls\n");
        return false;
    }

    walls->capacity = new_capacity;
    return true;
}

void walls_add(Walls *walls, float x1, float y1, float x2, float y2) {
    if (walls->count == walls->capacity) {
        if (!walls_reserve(walls, walls->capacity)) return;
    }

    walls->x1[walls->count] = x1;
    walls->y1[walls->count] = y1;
    walls->x2[walls->count] = x2;
    walls->y2[walls->count] = y2;

    walls->count++;
}

void walls_remove(Walls *walls, size_t i) {
    if (i >= walls->count) return;
    walls->count--;
    if (i != walls->count) {
        walls->x1[i] = walls->x1[walls->count];
        walls->y1[i] = walls->y1[walls->count];
        walls->x2[i] = walls->x2[walls->count];
        walls->y2[i] = walls->y2[walls->count];
    }
}

void walls_destroy(Walls *walls) {
    if (!walls) return;

    free(walls->x1);
    free(walls->y1);
    free(walls->x2);
    free(walls->y2);
    
    free(walls);
}

void repel_wall(Swarm *swarm, size_t a, float x1, float y1, float x2, float y2,
                const float k, const float c, const float mu) {
    float sx = x2 - x1;
    float sy = y2 - y1;
    float len2 = sx * sx + sy * sy;
    float t = 0.0f;
    if (len2 > 1e-12f) {
        t = ((swarm->x[a] - x1) * sx + (swarm->y[a] - y1) * sy) / len2;
        if (t < 0.0f) t = 0.0f;
        else if (t > 1.0f) t = 1.0f;
    }

    float closest_x = x1 + t * sx;
    float closest_y = y1 + t * sy;
    float dx = closest_x - swarm->x[a];
    float dy = closest_y - swarm->y[a];
    float d2 = dx * dx + dy * dy;
    float radius = swarm->r[a];
    if (d2 >= radius * radius) return;

    float d = sqrtf(d2);
    float nx, ny;
    if (d > 1e-6f) {
        nx = dx / d;
        ny = dy / d;
    } else if (len2 > 1e-12f) {
        float len = sqrtf(len2);
        nx = -sy / len;
        ny = sx / len;
    } else {
        nx = 1.0f;
        ny = 0.0f;
    }

    float delta = radius - d;
    float v_n = swarm->vx[a] * nx + swarm->vy[a] * ny;
    float f_normal = k * delta + c * v_n;
    float v_tx = swarm->vx[a] - v_n * nx;
    float v_ty = swarm->vy[a] - v_n * ny;
    float v_t_mag = sqrtf(v_tx * v_tx + v_ty * v_ty);
    float f_friction_x = 0.0f;
    float f_friction_y = 0.0f;
    if (v_t_mag > 1e-6f) {
        float f_friction_mag = -mu * fabsf(f_normal);
        f_friction_x = f_friction_mag * (v_tx / v_t_mag);
        f_friction_y = f_friction_mag * (v_ty / v_t_mag);
    }
    float f_total_x = f_normal * nx + f_friction_x;
    float f_total_y = f_normal * ny + f_friction_y;
    swarm->ax[a] -= f_total_x;
    swarm->ay[a] -= f_total_y;
}
