#include "swarm.h"

static bool grow_float_array(float **ptr, size_t count) {
    float *grown = realloc(*ptr, sizeof(*grown) * count);
    if (!grown) return false;
    *ptr = grown;
    return true;
}

Swarm* swarm_create(size_t initial_capacity) {
    if (initial_capacity == 0) {
        fprintf(stderr, "Swarm capacity must not be 0\n");
        return NULL;
    }

    Swarm *swarm = calloc(1, sizeof(*swarm));
    if (swarm == NULL) {
        fprintf(stderr, "Failed to allocate memory for Swarm\n");
        return NULL;
    }

    swarm->r  = malloc(sizeof(*swarm->r) * initial_capacity);
    swarm->x  = malloc(sizeof(*swarm->x) * initial_capacity);
    swarm->y  = malloc(sizeof(*swarm->y) * initial_capacity);
    swarm->vx = malloc(sizeof(*swarm->vx) * initial_capacity);
    swarm->vy = malloc(sizeof(*swarm->vy) * initial_capacity);
    swarm->ax = malloc(sizeof(*swarm->ax) * initial_capacity);
    swarm->ay = malloc(sizeof(*swarm->ay) * initial_capacity);
    if (!swarm->r || !swarm->x || !swarm->y || !swarm->vx || !swarm->vy || !swarm->ax || !swarm->ay) {
        fprintf(stderr, "Failed to allocate memory for Swarm property\n");
        swarm_destroy(swarm);
        return NULL;
    }
    swarm->count = 0;
    swarm->capacity = initial_capacity;

    return swarm;
}

bool swarm_reserve(Swarm *swarm, size_t extra_capacity) {
    if (swarm->count + extra_capacity <= swarm->capacity) return true;

    size_t new_capacity = swarm->capacity + extra_capacity;
    if (new_capacity < swarm->capacity * 2) new_capacity = swarm->capacity * 2;  // exponential growth

    if (!grow_float_array(&swarm->r, new_capacity) ||
        !grow_float_array(&swarm->x, new_capacity) ||
        !grow_float_array(&swarm->y, new_capacity) ||
        !grow_float_array(&swarm->vx, new_capacity) ||
        !grow_float_array(&swarm->vy, new_capacity) ||
        !grow_float_array(&swarm->ax, new_capacity) ||
        !grow_float_array(&swarm->ay, new_capacity)) {
        fprintf(stderr, "Failed to grow Swarm\n");
        return false;
    }

    swarm->capacity = new_capacity;
    return true;
}

void swarm_add(Swarm *swarm, float r, float x, float y, float vx, float vy, float ax, float ay) {
    if (swarm->count == swarm->capacity) {
        if (!swarm_reserve(swarm, swarm->capacity)) return;
    }

    swarm->r [swarm->count] = r;
    swarm->x [swarm->count] = x;
    swarm->y [swarm->count] = y;
    swarm->vx[swarm->count] = vx;
    swarm->vy[swarm->count] = vy;
    swarm->ax[swarm->count] = ax;
    swarm->ay[swarm->count] = ay;
    
    swarm->count++;
}

void swarm_remove(Swarm *swarm, size_t i) {
    if (i >= swarm->count) return;
    swarm->count--;
    if (i != swarm->count) {
        swarm->r [i] = swarm->r [swarm->count];
        swarm->x [i] = swarm->x [swarm->count];
        swarm->y [i] = swarm->y [swarm->count];
        swarm->vx[i] = swarm->vx[swarm->count];
        swarm->vy[i] = swarm->vy[swarm->count];
        swarm->ax[i] = swarm->ax[swarm->count];
        swarm->ay[i] = swarm->ay[swarm->count];
    }
}

void swarm_destroy(Swarm *swarm) {
    if (!swarm) return;

    free(swarm->r);
    free(swarm->x);
    free(swarm->y);
    free(swarm->vx);
    free(swarm->vy);
    free(swarm->ax);
    free(swarm->ay);
    
    free(swarm);
}

void repel(Swarm* swarm, size_t a1, size_t a2, const float k, const float c, const float mu, const float cutoff) {
    if (a1 <= a2) return;
    float dx = swarm->x[a2] - swarm->x[a1];
    float dy = swarm->y[a2] - swarm->y[a1];
    float d2 = dx * dx + dy * dy;
    if (d2 < 1e-12f || d2 > cutoff * cutoff) return;
    float d = sqrtf(d2);
    const float r0 = swarm->r[a1] + swarm->r[a2];  // preferred distance
    float delta = r0 - d; // overlap
    if (delta <= 0) return;
    // Normal direction
    float nx = dx / d;
    float ny = dy / d;
    // Relative velocity
    float dvx = swarm->vx[a1] - swarm->vx[a2];
    float dvy = swarm->vy[a1] - swarm->vy[a2];
    float v_n = dvx * nx + dvy * ny;
    // Normal force
    float f_normal = k * delta + c * v_n;
    // Tangential velocity
    float v_tx = dvx - v_n * nx;
    float v_ty = dvy - v_n * ny;
    float v_t_mag = sqrtf(v_tx * v_tx + v_ty * v_ty);
    // Tangential force
    float f_friction_x = 0.0f;
    float f_friction_y = 0.0f;
    if (v_t_mag > 1e-6f) {
        float f_friction_mag = -mu * fabsf(f_normal);
        f_friction_x = f_friction_mag * (v_tx / v_t_mag);
        f_friction_y = f_friction_mag * (v_ty / v_t_mag);
    }
    // Total force
    float f_total_x = f_normal * nx + f_friction_x;
    float f_total_y = f_normal * ny + f_friction_y;
    swarm->ax[a1] -= f_total_x;
    swarm->ay[a1] -= f_total_y;
    swarm->ax[a2] += f_total_x;
    swarm->ay[a2] += f_total_y;
}
