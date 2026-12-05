#include "swarm.h"

static bool grow_float_array(float **ptr, size_t count) {
    float *grown = realloc(*ptr, sizeof(*grown) * count);
    if (!grown) return false;
    *ptr = grown;
    return true;
}

static bool grow_u8_array(uint8_t **ptr, size_t count) {
    uint8_t *grown = realloc(*ptr, sizeof(*grown) * count);
    if (!grown) return false;
    *ptr = grown;
    return true;
}

static bool grow_i8_array(int8_t **ptr, size_t count) {
    int8_t *grown = realloc(*ptr, sizeof(*grown) * count);
    if (!grown) return false;
    *ptr = grown;
    return true;
}

static bool grow_i32_array(int32_t **ptr, size_t count) {
    int32_t *grown = realloc(*ptr, sizeof(*grown) * count);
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

    swarm->r           = malloc(sizeof(*swarm->r) * initial_capacity);
    swarm->mass        = malloc(sizeof(*swarm->mass) * initial_capacity);
    swarm->x           = malloc(sizeof(*swarm->x) * initial_capacity);
    swarm->y           = malloc(sizeof(*swarm->y) * initial_capacity);
    swarm->vx          = malloc(sizeof(*swarm->vx) * initial_capacity);
    swarm->vy          = malloc(sizeof(*swarm->vy) * initial_capacity);
    swarm->ax          = malloc(sizeof(*swarm->ax) * initial_capacity);
    swarm->ay          = malloc(sizeof(*swarm->ay) * initial_capacity);
    swarm->theta       = malloc(sizeof(*swarm->theta) * initial_capacity);
    swarm->omega       = malloc(sizeof(*swarm->omega) * initial_capacity);
    swarm->torque      = malloc(sizeof(*swarm->torque) * initial_capacity);
    swarm->state       = malloc(sizeof(*swarm->state) * initial_capacity);
    swarm->crush_time  = malloc(sizeof(*swarm->crush_time) * initial_capacity);
    swarm->v0          = malloc(sizeof(*swarm->v0) * initial_capacity);
    swarm->pre_evac    = malloc(sizeof(*swarm->pre_evac) * initial_capacity);
    swarm->mobility    = malloc(sizeof(*swarm->mobility) * initial_capacity);
    swarm->panic       = malloc(sizeof(*swarm->panic) * initial_capacity);
    swarm->group_id    = malloc(sizeof(*swarm->group_id) * initial_capacity);
    swarm->exit_choice = malloc(sizeof(*swarm->exit_choice) * initial_capacity);
    swarm->familiarity = malloc(sizeof(*swarm->familiarity) * initial_capacity);
    swarm->z           = malloc(sizeof(*swarm->z) * initial_capacity);
    swarm->vz          = malloc(sizeof(*swarm->vz) * initial_capacity);
    swarm->faction     = malloc(sizeof(*swarm->faction) * initial_capacity);
    swarm->hp          = malloc(sizeof(*swarm->hp) * initial_capacity);
    swarm->stamina     = malloc(sizeof(*swarm->stamina) * initial_capacity);
    swarm->attack_cd   = malloc(sizeof(*swarm->attack_cd) * initial_capacity);
    swarm->role        = malloc(sizeof(*swarm->role) * initial_capacity);
    swarm->capture     = malloc(sizeof(*swarm->capture) * initial_capacity);
    swarm->unit_type   = malloc(sizeof(*swarm->unit_type) * initial_capacity);
    if (!swarm->r || !swarm->mass || !swarm->x || !swarm->y || !swarm->vx || !swarm->vy ||
        !swarm->ax || !swarm->ay || !swarm->theta || !swarm->omega || !swarm->torque ||
        !swarm->state || !swarm->crush_time || !swarm->v0 || !swarm->pre_evac || !swarm->mobility ||
        !swarm->panic || !swarm->group_id || !swarm->exit_choice || !swarm->familiarity ||
        !swarm->z || !swarm->vz || !swarm->faction || !swarm->hp || !swarm->stamina ||
        !swarm->attack_cd || !swarm->role || !swarm->capture || !swarm->unit_type) {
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
        !grow_float_array(&swarm->mass, new_capacity) ||
        !grow_float_array(&swarm->x, new_capacity) ||
        !grow_float_array(&swarm->y, new_capacity) ||
        !grow_float_array(&swarm->vx, new_capacity) ||
        !grow_float_array(&swarm->vy, new_capacity) ||
        !grow_float_array(&swarm->ax, new_capacity) ||
        !grow_float_array(&swarm->ay, new_capacity) ||
        !grow_float_array(&swarm->theta, new_capacity) ||
        !grow_float_array(&swarm->omega, new_capacity) ||
        !grow_float_array(&swarm->torque, new_capacity) ||
        !grow_u8_array(&swarm->state, new_capacity) ||
        !grow_float_array(&swarm->crush_time, new_capacity) ||
        !grow_float_array(&swarm->v0, new_capacity) ||
        !grow_float_array(&swarm->pre_evac, new_capacity) ||
        !grow_u8_array(&swarm->mobility, new_capacity) ||
        !grow_float_array(&swarm->panic, new_capacity) ||
        !grow_i32_array(&swarm->group_id, new_capacity) ||
        !grow_i8_array(&swarm->exit_choice, new_capacity) ||
        !grow_float_array(&swarm->familiarity, new_capacity) ||
        !grow_float_array(&swarm->z, new_capacity) ||
        !grow_float_array(&swarm->vz, new_capacity) ||
        !grow_u8_array(&swarm->faction, new_capacity) ||
        !grow_float_array(&swarm->hp, new_capacity) ||
        !grow_float_array(&swarm->stamina, new_capacity) ||
        !grow_float_array(&swarm->attack_cd, new_capacity) ||
        !grow_u8_array(&swarm->role, new_capacity) ||
        !grow_float_array(&swarm->capture, new_capacity) ||
        !grow_u8_array(&swarm->unit_type, new_capacity)) {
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

    size_t i = swarm->count;
    swarm->r[i]           = r;
    swarm->mass[i]        = 1.0f;
    swarm->x[i]           = x;
    swarm->y[i]           = y;
    swarm->vx[i]          = vx;
    swarm->vy[i]          = vy;
    swarm->ax[i]          = ax;
    swarm->ay[i]          = ay;
    swarm->theta[i]       = (vx * vx + vy * vy > 1e-4f) ? atan2f(vy, vx) : 0.0f;
    swarm->omega[i]       = 0.0f;
    swarm->torque[i]      = 0.0f;
    swarm->state[i]       = AGENT_ACTIVE;
    swarm->crush_time[i]  = 0.0f;
    swarm->v0[i]          = 0.0f;
    swarm->pre_evac[i]    = 0.0f;
    swarm->mobility[i]    = MOBILITY_ADULT;
    swarm->panic[i]       = 0.0f;
    swarm->group_id[i]    = -1;
    swarm->exit_choice[i] = -1;
    swarm->familiarity[i] = 0.5f;
    swarm->z[i]           = 0.0f;
    swarm->vz[i]          = 0.0f;
    swarm->faction[i]     = 0;
    swarm->hp[i]          = 100.0f;
    swarm->stamina[i]     = 1.0f;
    swarm->attack_cd[i]   = 0.0f;
    swarm->role[i]        = ROLE_SOLDIER;
    swarm->capture[i]     = 0.0f;
    swarm->unit_type[i]   = UNIT_INFANTRY;

    swarm->count++;
}

void swarm_remove(Swarm *swarm, size_t i) {
    if (i >= swarm->count) return;
    swarm->count--;
    if (i != swarm->count) {
        size_t last = swarm->count;
        swarm->r[i]           = swarm->r[last];
        swarm->mass[i]        = swarm->mass[last];
        swarm->x[i]           = swarm->x[last];
        swarm->y[i]           = swarm->y[last];
        swarm->vx[i]          = swarm->vx[last];
        swarm->vy[i]          = swarm->vy[last];
        swarm->ax[i]          = swarm->ax[last];
        swarm->ay[i]          = swarm->ay[last];
        swarm->theta[i]       = swarm->theta[last];
        swarm->omega[i]       = swarm->omega[last];
        swarm->torque[i]      = swarm->torque[last];
        swarm->state[i]       = swarm->state[last];
        swarm->crush_time[i]  = swarm->crush_time[last];
        swarm->v0[i]          = swarm->v0[last];
        swarm->pre_evac[i]    = swarm->pre_evac[last];
        swarm->mobility[i]    = swarm->mobility[last];
        swarm->panic[i]       = swarm->panic[last];
        swarm->group_id[i]    = swarm->group_id[last];
        swarm->exit_choice[i] = swarm->exit_choice[last];
        swarm->familiarity[i] = swarm->familiarity[last];
        swarm->z[i]           = swarm->z[last];
        swarm->vz[i]          = swarm->vz[last];
        swarm->faction[i]     = swarm->faction[last];
        swarm->hp[i]          = swarm->hp[last];
        swarm->stamina[i]     = swarm->stamina[last];
        swarm->attack_cd[i]   = swarm->attack_cd[last];
        swarm->role[i]        = swarm->role[last];
        swarm->capture[i]     = swarm->capture[last];
        swarm->unit_type[i]   = swarm->unit_type[last];
    }
}

void swarm_destroy(Swarm *swarm) {
    if (!swarm) return;

    free(swarm->r);
    free(swarm->mass);
    free(swarm->x);
    free(swarm->y);
    free(swarm->vx);
    free(swarm->vy);
    free(swarm->ax);
    free(swarm->ay);
    free(swarm->theta);
    free(swarm->omega);
    free(swarm->torque);
    free(swarm->state);
    free(swarm->crush_time);
    free(swarm->v0);
    free(swarm->pre_evac);
    free(swarm->mobility);
    free(swarm->panic);
    free(swarm->group_id);
    free(swarm->exit_choice);
    free(swarm->familiarity);
    free(swarm->z);
    free(swarm->vz);
    free(swarm->faction);
    free(swarm->hp);
    free(swarm->stamina);
    free(swarm->attack_cd);
    free(swarm->role);
    free(swarm->capture);
    free(swarm->unit_type);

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

float repel_helbing(Swarm* swarm, size_t a1, size_t a2, float k, float c, float mu, float kappa, float dt) {
    if (a1 <= a2) return 0.0f;
    float dx = swarm->x[a2] - swarm->x[a1];
    float dy = swarm->y[a2] - swarm->y[a1];
    float d2 = dx * dx + dy * dy;
    float r0 = swarm->r[a1] + swarm->r[a2];
    if (d2 < 1e-12f || d2 >= r0 * r0) return 0.0f;

    float d = sqrtf(d2);
    float delta = r0 - d;
    float nx = dx / d; /* unit vector from a1 to a2 */
    float ny = dy / d;

    /* Relative velocity of a1 w.r.t. a2 */
    float dvx = swarm->vx[a1] - swarm->vx[a2];
    float dvy = swarm->vy[a1] - swarm->vy[a2];
    float v_n = dvx * nx + dvy * ny; /* > 0 when approaching */

    /* Strictly repulsive normal contact force (N) */
    float f_normal = k * delta + c * v_n;
    if (f_normal < 0.0f) f_normal = 0.0f;

    /* Tangential relative velocity of a1 w.r.t. a2 */
    float v_tx = dvx - v_n * nx;
    float v_ty = dvy - v_n * ny;
    float v_t_mag = sqrtf(v_tx * v_tx + v_ty * v_ty);

    float m1 = swarm->mass[a1] > 1e-3f ? swarm->mass[a1] : 1.0f;
    float m2 = swarm->mass[a2] > 1e-3f ? swarm->mass[a2] : 1.0f;
    float inv_m1 = 1.0f / m1;
    float inv_m2 = 1.0f / m2;
    float m_eff = 1.0f / (inv_m1 + inv_m2);

    /* Resistive tangential friction: Coulomb + Helbing viscous term.
       Clamped to the stopping impulse so it can lock arches without reversing velocity. */
    float f_tx = 0.0f;
    float f_ty = 0.0f;
    if (v_t_mag > 1e-5f) {
        float f_t_mag = mu * f_normal + kappa * delta * v_t_mag;
        if (dt > 1e-6f) {
            float max_stop = 0.9f * m_eff * v_t_mag / dt;
            if (f_t_mag > max_stop) f_t_mag = max_stop;
        }
        f_tx = f_t_mag * (v_tx / v_t_mag);
        f_ty = f_t_mag * (v_ty / v_t_mag);

        /* Contact torque rotates torsos when rubbing past each other */
        float tx = -ny;
        float ty = nx;
        float ft_signed = f_tx * tx + f_ty * ty;
        float I1 = 0.5f * m1 * swarm->r[a1] * swarm->r[a1];
        float I2 = 0.5f * m2 * swarm->r[a2] * swarm->r[a2];
        if (I1 > 1e-5f) swarm->torque[a1] -= (ft_signed * swarm->r[a1]) / I1;
        if (I2 > 1e-5f) swarm->torque[a2] -= (ft_signed * swarm->r[a2]) / I2;
    }

    /* Force applied to a1 is -(f_normal * n + f_t); equal and opposite on a2 */
    float fx = f_normal * nx + f_tx;
    float fy = f_normal * ny + f_ty;
    swarm->ax[a1] -= fx * inv_m1;
    swarm->ay[a1] -= fy * inv_m1;
    swarm->ax[a2] += fx * inv_m2;
    swarm->ay[a2] += fy * inv_m2;

    return f_normal;
}
