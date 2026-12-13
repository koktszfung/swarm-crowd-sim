#include "swarm.h"
#include "common.h"

#define SWARM_FIELDS(X) \
    X(r) X(mass) X(x) X(y) X(vx) X(vy) X(ax) X(ay) \
    X(theta) X(omega) X(torque) X(state) X(crush_time) \
    X(v0) X(pre_evac) X(mobility) X(panic) X(group_id) \
    X(exit_choice) X(familiarity) X(z) X(vz) X(faction) \
    X(hp) X(stamina) X(attack_cd) X(role) X(capture) \
    X(unit_type) X(ammo) X(form_file) X(form_rank) \
    X(render_facing) X(stride_phase) X(atk_anim_t) X(atk_anim_dir) \
    X(block_anim_t) X(death_anim_t) X(death_dx) X(death_dy)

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

    bool ok = true;
#define ALLOC_FIELD(f) \
    swarm->f = malloc(sizeof(*swarm->f) * initial_capacity); \
    if (!swarm->f) ok = false;
    SWARM_FIELDS(ALLOC_FIELD)
#undef ALLOC_FIELD

    if (!ok) {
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

#define GROW_FIELD(f) \
    if (!GROW_ARRAY(swarm->f, new_capacity)) { \
        fprintf(stderr, "Failed to grow Swarm\n"); \
        return false; \
    }
    SWARM_FIELDS(GROW_FIELD)
#undef GROW_FIELD

    swarm->capacity = new_capacity;
    return true;
}

void swarm_add(Swarm *swarm, float r, float x, float y, float vx, float vy, float ax, float ay) {
    if (swarm->count == swarm->capacity) {
        if (!swarm_reserve(swarm, swarm->capacity)) return;
    }

    size_t i = swarm->count;
    swarm->r[i]             = r;
    swarm->mass[i]          = 75.0f;
    swarm->x[i]             = x;
    swarm->y[i]             = y;
    swarm->vx[i]            = vx;
    swarm->vy[i]            = vy;
    swarm->ax[i]            = ax;
    swarm->ay[i]            = ay;
    swarm->theta[i]         = (vx * vx + vy * vy > 1e-4f) ? atan2f(vy, vx) : 0.0f;
    swarm->omega[i]         = 0.0f;
    swarm->torque[i]        = 0.0f;
    swarm->state[i]         = AGENT_ACTIVE;
    swarm->crush_time[i]    = 0.0f;
    swarm->v0[i]            = 0.0f;
    swarm->pre_evac[i]      = 0.0f;
    swarm->mobility[i]      = MOBILITY_ADULT;
    swarm->panic[i]         = 0.0f;
    swarm->group_id[i]      = -1;
    swarm->exit_choice[i]   = -1;
    swarm->familiarity[i]   = 0.5f;
    swarm->z[i]             = 0.0f;
    swarm->vz[i]            = 0.0f;
    swarm->faction[i]       = 0;
    swarm->hp[i]            = 100.0f;
    swarm->stamina[i]       = 1.0f;
    swarm->attack_cd[i]     = 0.0f;
    swarm->role[i]          = ROLE_SOLDIER;
    swarm->capture[i]       = 0.0f;
    swarm->unit_type[i]     = UNIT_INFANTRY;
    swarm->ammo[i]          = 0;
    swarm->form_file[i]     = -1;
    swarm->form_rank[i]     = -1;
    swarm->render_facing[i] = swarm->theta[i];
    swarm->stride_phase[i]  = (float)(i & 15u) * 0.3926991f;
    swarm->atk_anim_t[i]    = 0.0f;
    swarm->atk_anim_dir[i]  = swarm->theta[i];
    swarm->block_anim_t[i]  = 0.0f;
    swarm->death_anim_t[i]  = 0.0f;
    swarm->death_dx[i]      = 0.0f;
    swarm->death_dy[i]      = 0.0f;

    swarm->count++;
}

void swarm_remove(Swarm *swarm, size_t i) {
    if (i >= swarm->count) return;
    swarm->count--;
    if (i != swarm->count) {
        size_t last = swarm->count;
#define COPY_FIELD(f) swarm->f[i] = swarm->f[last];
        SWARM_FIELDS(COPY_FIELD)
#undef COPY_FIELD
    }
}

void swarm_destroy(Swarm *swarm) {
    if (!swarm) return;
#define FREE_FIELD(f) free(swarm->f);
    SWARM_FIELDS(FREE_FIELD)
#undef FREE_FIELD
    free(swarm);
}
