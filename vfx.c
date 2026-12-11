#include "vfx.h"
#include "common.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static inline float vfx_rand01(VfxSystem *vfx) {
    return xorshift32_unit(&vfx->rng);
}

static inline float vfx_rand_range(VfxSystem *vfx, float a, float b) {
    return a + (b - a) * vfx_rand01(vfx);
}

static void vfx_spawn_particle(VfxSystem *vfx, const VfxParticle *p) {
    if (!vfx || !p) return;
    if (vfx->particle_count < VFX_MAX_PARTICLES) {
        vfx->particles[vfx->particle_count++] = *p;
    } else {
        /* Overwrite oldest dust particle if full so sparks always appear */
        int idx = (int)(xorshift32_u32(&vfx->rng) % (uint32_t)VFX_MAX_PARTICLES);
        vfx->particles[idx] = *p;
    }
}

static void vfx_spawn_decal(VfxSystem *vfx, float x, float y, float angle,
                            float size, float alpha, uint8_t kind, uint8_t faction) {
    if (!vfx) return;
    VfxDecal *d = &vfx->decals[vfx->decal_head];
    d->x = x;
    d->y = y;
    d->angle = angle;
    d->size = size;
    d->alpha = alpha;
    d->kind = kind;
    d->faction = faction;
    vfx->decal_head = (vfx->decal_head + 1) % VFX_MAX_DECALS;
    if (vfx->decal_count < VFX_MAX_DECALS) vfx->decal_count++;
}

static void vfx_init_motes(VfxSystem *vfx) {
    for (int i = 0; i < VFX_MAX_MOTES; ++i) {
        vfx->motes[i].x = vfx_rand_range(vfx, 0.0f, (float)WIN_WIDTH);
        vfx->motes[i].y = vfx_rand_range(vfx, 0.0f, (float)WIN_HEIGHT);
        vfx->motes[i].vx = vfx_rand_range(vfx, 4.0f, 13.0f);
        vfx->motes[i].vy = vfx_rand_range(vfx, -3.5f, 4.5f);
        vfx->motes[i].size = vfx_rand_range(vfx, 1.4f, 3.6f);
        vfx->motes[i].phase = vfx_rand_range(vfx, 0.0f, 6.2831853f);
        vfx->motes[i].alpha = vfx_rand_range(vfx, 0.14f, 0.36f);
    }
    vfx->motes_init = 1;
}

void vfx_init(VfxSystem *vfx) {
    if (!vfx) return;
    memset(vfx, 0, sizeof(*vfx));
    vfx->rng = 0x9E3779B9u;
    vfx_init_motes(vfx);
}

void vfx_reset(VfxSystem *vfx) {
    if (!vfx) return;
    vfx->particle_count = 0;
    vfx->decal_head = 0;
    vfx->decal_count = 0;
    vfx->shake_trauma = 0.0f;
    vfx->shake_x = 0.0f;
    vfx->shake_y = 0.0f;
    if (vfx->prev_atk && vfx->track_cap > 0) {
        memset(vfx->prev_atk, 0, vfx->track_cap * sizeof(float));
        memset(vfx->prev_blk, 0, vfx->track_cap * sizeof(float));
        memset(vfx->prev_death, 0, vfx->track_cap * sizeof(float));
    }
    vfx_init_motes(vfx);
}

void vfx_destroy(VfxSystem *vfx) {
    if (!vfx) return;
    free(vfx->prev_atk);
    free(vfx->prev_blk);
    free(vfx->prev_death);
    memset(vfx, 0, sizeof(*vfx));
}

void vfx_add_trauma(VfxSystem *vfx, float amount) {
    if (!vfx || amount <= 0.0f) return;
    vfx->shake_trauma += amount;
    if (vfx->shake_trauma > 1.0f) vfx->shake_trauma = 1.0f;
}

void vfx_update(VfxSystem *vfx, World *world, float dt, int sim_running) {
    if (!vfx) return;
    if (dt < 0.0f) dt = 0.0f;
    if (dt > 0.05f) dt = 0.05f;
    vfx->time_s += dt;

    if (!vfx->motes_init) vfx_init_motes(vfx);

    /* Drift golden-hour sunlight dust motes continuously for living atmosphere */
    for (int i = 0; i < VFX_MAX_MOTES; ++i) {
        VfxMote *m = &vfx->motes[i];
        m->x += m->vx * dt;
        m->y += (m->vy + sinf(vfx->time_s * 0.7f + m->phase) * 2.5f) * dt;
        if (m->x > (float)WIN_WIDTH + 8.0f)  m->x -= (float)WIN_WIDTH + 16.0f;
        if (m->x < -8.0f)                    m->x += (float)WIN_WIDTH + 16.0f;
        if (m->y > (float)WIN_HEIGHT + 8.0f) m->y -= (float)WIN_HEIGHT + 16.0f;
        if (m->y < -8.0f)                    m->y += (float)WIN_HEIGHT + 16.0f;
    }

    /* Update existing particles */
    int write_i = 0;
    for (int i = 0; i < vfx->particle_count; ++i) {
        VfxParticle *p = &vfx->particles[i];
        p->age += dt;
        if (p->age >= p->life) continue;
        float drag = (p->kind == VFX_DUST) ? (1.0f - 2.4f * dt) :
                     (p->kind == VFX_SPARK) ? (1.0f - 4.2f * dt) :
                     (p->kind == VFX_BLOOD) ? (1.0f - 5.5f * dt) : (1.0f - 2.0f * dt);
        if (drag < 0.1f) drag = 0.1f;
        p->vx *= drag;
        p->vy *= drag;
        if (p->kind == VFX_DUST) {
            /* Subtle breeze drift SE */
            p->vx += 5.0f * dt;
            p->vy += 1.5f * dt;
        }
        p->x += p->vx * dt;
        p->y += p->vy * dt;
        p->angle += p->spin * dt;
        p->size += p->grow * dt;
        if (p->size < 0.2f) p->size = 0.2f;
        vfx->particles[write_i++] = *p;
    }
    vfx->particle_count = write_i;

    /* Update subtle camera shake */
    if (vfx->shake_trauma > 0.0f) {
        vfx->shake_trauma -= dt * 1.9f;
        if (vfx->shake_trauma < 0.0f) vfx->shake_trauma = 0.0f;
        float sh = vfx->shake_trauma * vfx->shake_trauma * 4.5f;
        vfx->shake_x = sinf(vfx->time_s * 53.0f) * sh;
        vfx->shake_y = cosf(vfx->time_s * 47.0f + 1.1f) * sh;
    } else {
        vfx->shake_x = 0.0f;
        vfx->shake_y = 0.0f;
    }

    if (!world || !world_combat_enabled(world) || !sim_running) return;

    Swarm *sw = world_swarm(world);
    if (!sw || sw->count == 0) return;

    if (sw->count > vfx->track_cap) {
        size_t nc = sw->count + 256;
        float *na = realloc(vfx->prev_atk,   nc * sizeof(float));
        float *nb = realloc(vfx->prev_blk,   nc * sizeof(float));
        float *nd = realloc(vfx->prev_death, nc * sizeof(float));
        if (na && nb && nd) {
            if (nc > vfx->track_cap) {
                memset(na + vfx->track_cap, 0, (nc - vfx->track_cap) * sizeof(float));
                memset(nb + vfx->track_cap, 0, (nc - vfx->track_cap) * sizeof(float));
                memset(nd + vfx->track_cap, 0, (nc - vfx->track_cap) * sizeof(float));
            }
            vfx->prev_atk = na;
            vfx->prev_blk = nb;
            vfx->prev_death = nd;
            vfx->track_cap = nc;
        } else {
            return;
        }
    }

    float S = world_px_per_meter(world);
    if (S < 1.0f) S = 10.0f;
    float inv_S = 1.0f / S;

    int frame_kills = 0;
    int frame_sparks = 0;
    int frame_dust = 0;

    for (size_t i = 0; i < sw->count; ++i) {
        float atk = sw->atk_anim_t[i];
        float blk = sw->block_anim_t[i];
        float dth = sw->death_anim_t[i];
        uint8_t st = sw->state[i];
        float x = sw->x[i];
        float y = sw->y[i];
        float rad = sw->r[i];

        /* Detect fresh melee attack / cavalry thrust */
        if (atk > vfx->prev_atk[i] + 0.03f && st == AGENT_ACTIVE && frame_sparks < 28) {
            float dir = sw->atk_anim_dir[i];
            float ca = cosf(dir), sa = sinf(dir);
            if (sw->unit_type[i] != UNIT_ARCHER) {
                /* Sweeping weapon gleam */
                VfxParticle sl = {
                    .x = x + ca * rad * 1.45f,
                    .y = y + sa * rad * 1.45f,
                    .vx = ca * 8.0f,
                    .vy = sa * 8.0f,
                    .angle = dir,
                    .spin = 0.0f,
                    .size = rad * (sw->unit_type[i] == UNIT_CAVALRY ? 2.4f : 1.85f),
                    .grow = rad * 1.8f,
                    .age = 0.0f,
                    .life = 0.14f,
                    .kind = VFX_SLASH,
                    .r = 255, .g = 244, .b = 208, .a = 205
                };
                vfx_spawn_particle(vfx, &sl);

                /* Steel clash sparks */
                int nsp = (sw->unit_type[i] == UNIT_CAVALRY) ? 3 : 2;
                for (int k = 0; k < nsp; ++k) {
                    float sp_ang = dir + vfx_rand_range(vfx, -1.1f, 1.1f);
                    float sp_spd = vfx_rand_range(vfx, 22.0f, 58.0f);
                    VfxParticle sp = {
                        .x = x + ca * rad * 1.3f,
                        .y = y + sa * rad * 1.3f,
                        .vx = cosf(sp_ang) * sp_spd,
                        .vy = sinf(sp_ang) * sp_spd,
                        .angle = sp_ang,
                        .spin = vfx_rand_range(vfx, -6.0f, 6.0f),
                        .size = vfx_rand_range(vfx, 1.8f, 3.6f),
                        .grow = -4.5f,
                        .age = 0.0f,
                        .life = vfx_rand_range(vfx, 0.14f, 0.28f),
                        .kind = VFX_SPARK,
                        .r = 255,
                        .g = (uint8_t)vfx_rand_range(vfx, 196.0f, 245.0f),
                        .b = (uint8_t)vfx_rand_range(vfx, 110.0f, 180.0f),
                        .a = 245
                    };
                    vfx_spawn_particle(vfx, &sp);
                }
                frame_sparks++;
            }
        }

        /* Detect fresh shield block */
        if (blk > vfx->prev_blk[i] + 0.03f && st == AGENT_ACTIVE && frame_sparks < 36) {
            float dir = sw->render_facing[i];
            float ca = cosf(dir), sa = sinf(dir);
            VfxParticle bp = {
                .x = x + ca * rad * 1.05f,
                .y = y + sa * rad * 1.05f,
                .vx = ca * 4.0f,
                .vy = sa * 4.0f,
                .angle = dir,
                .spin = 0.0f,
                .size = rad * 2.1f,
                .grow = rad * 2.5f,
                .age = 0.0f,
                .life = 0.16f,
                .kind = VFX_BLOCK,
                .r = 255, .g = 224, .b = 132, .a = 235
            };
            vfx_spawn_particle(vfx, &bp);
            for (int k = 0; k < 2; ++k) {
                float a2 = dir + vfx_rand_range(vfx, -1.4f, 1.4f);
                float spd2 = vfx_rand_range(vfx, 28.0f, 65.0f);
                VfxParticle sp = {
                    .x = x + ca * rad * 1.1f,
                    .y = y + sa * rad * 1.1f,
                    .vx = cosf(a2) * spd2,
                    .vy = sinf(a2) * spd2,
                    .angle = a2,
                    .spin = 0.0f,
                    .size = vfx_rand_range(vfx, 1.6f, 3.0f),
                    .grow = -4.0f,
                    .age = 0.0f,
                    .life = vfx_rand_range(vfx, 0.14f, 0.24f),
                    .kind = VFX_SPARK,
                    .r = 255, .g = 232, .b = 152, .a = 240
                };
                vfx_spawn_particle(vfx, &sp);
            }
            frame_sparks++;
        }

        /* Detect fresh kill */
        if (dth > vfx->prev_death[i] + 0.05f && st == AGENT_DEAD) {
            frame_kills++;
            float fx = x + sw->death_dx[i];
            float fy = y + sw->death_dy[i];
            /* Subtle dark painterly battle scar / crimson earth stain beneath fallen soldier */
            vfx_spawn_decal(vfx, fx, fy, vfx_rand_range(vfx, 0.0f, 6.2831853f),
                            rad * vfx_rand_range(vfx, 1.7f, 2.5f),
                            vfx_rand_range(vfx, 0.34f, 0.52f), 0, sw->faction[i]);
            /* Brief crimson/earth impact burst */
            for (int k = 0; k < 3; ++k) {
                float ba = vfx_rand_range(vfx, 0.0f, 6.2831853f);
                float bspd = vfx_rand_range(vfx, 10.0f, 32.0f);
                VfxParticle bl = {
                    .x = x, .y = y,
                    .vx = cosf(ba) * bspd + sw->death_dx[i] * 2.2f,
                    .vy = sinf(ba) * bspd + sw->death_dy[i] * 2.2f,
                    .angle = ba,
                    .spin = vfx_rand_range(vfx, -3.0f, 3.0f),
                    .size = vfx_rand_range(vfx, 1.4f, 2.8f),
                    .grow = 1.2f,
                    .age = 0.0f,
                    .life = vfx_rand_range(vfx, 0.22f, 0.40f),
                    .kind = VFX_BLOOD,
                    .r = 128, .g = 26, .b = 24, .a = 195
                };
                vfx_spawn_particle(vfx, &bl);
            }
            /* Dust puff from falling */
            if (frame_dust < 26) {
                VfxParticle dp = {
                    .x = fx, .y = fy,
                    .vx = vfx_rand_range(vfx, -6.0f, 6.0f),
                    .vy = vfx_rand_range(vfx, -6.0f, 6.0f),
                    .angle = vfx_rand_range(vfx, 0.0f, 6.2831853f),
                    .spin = vfx_rand_range(vfx, -1.2f, 1.2f),
                    .size = rad * 1.4f,
                    .grow = rad * 2.2f,
                    .age = 0.0f,
                    .life = vfx_rand_range(vfx, 0.55f, 0.95f),
                    .kind = VFX_DUST,
                    .r = 186, .g = 172, .b = 144, .a = 88
                };
                vfx_spawn_particle(vfx, &dp);
                frame_dust++;
            }
        }

        /* Billowing hoof dust behind galloping cavalry & occasional marching infantry dust */
        if (st == AGENT_ACTIVE && frame_dust < 32) {
            float spd_ms = sqrtf(sw->vx[i] * sw->vx[i] + sw->vy[i] * sw->vy[i]) * inv_S;
            if (sw->unit_type[i] == UNIT_CAVALRY && spd_ms > 2.4f) {
                if (vfx_rand01(vfx) < dt * 11.0f) {
                    float dir = sw->render_facing[i];
                    VfxParticle dp = {
                        .x = x - cosf(dir) * rad * 1.6f + vfx_rand_range(vfx, -2.0f, 2.0f),
                        .y = y - sinf(dir) * rad * 1.6f + vfx_rand_range(vfx, -2.0f, 2.0f),
                        .vx = -sw->vx[i] * 0.14f + vfx_rand_range(vfx, -5.0f, 5.0f),
                        .vy = -sw->vy[i] * 0.14f + vfx_rand_range(vfx, -5.0f, 5.0f),
                        .angle = vfx_rand_range(vfx, 0.0f, 6.2831853f),
                        .spin = vfx_rand_range(vfx, -1.0f, 1.0f),
                        .size = rad * vfx_rand_range(vfx, 1.3f, 2.2f),
                        .grow = rad * 2.8f,
                        .age = 0.0f,
                        .life = vfx_rand_range(vfx, 0.65f, 1.25f),
                        .kind = VFX_DUST,
                        .r = 198, .g = 184, .b = 152, .a = 95
                    };
                    vfx_spawn_particle(vfx, &dp);
                    frame_dust++;
                }
            } else if (spd_ms > 1.05f && vfx_rand01(vfx) < dt * 0.45f) {
                VfxParticle dp = {
                    .x = x + vfx_rand_range(vfx, -2.0f, 2.0f),
                    .y = y + vfx_rand_range(vfx, -2.0f, 2.0f),
                    .vx = vfx_rand_range(vfx, -3.0f, 3.0f),
                    .vy = vfx_rand_range(vfx, -3.0f, 3.0f),
                    .angle = vfx_rand_range(vfx, 0.0f, 6.2831853f),
                    .spin = vfx_rand_range(vfx, -0.7f, 0.7f),
                    .size = rad * 1.5f,
                    .grow = rad * 2.0f,
                    .age = 0.0f,
                    .life = vfx_rand_range(vfx, 0.6f, 1.1f),
                    .kind = VFX_DUST,
                    .r = 182, .g = 172, .b = 146, .a = 52
                };
                vfx_spawn_particle(vfx, &dp);
                frame_dust++;
            }
        }

        vfx->prev_atk[i] = atk;
        vfx->prev_blk[i] = blk;
        vfx->prev_death[i] = dth;
    }

    /* Ground-stuck arrows from volleys finishing their arcs */
    int an = world_arrow_count(world);
    for (int a = 0; a < an; ++a) {
        float x0, y0, x1, y1, prog = 0.0f;
        uint8_t fac = 0;
        if (world_arrow_info(world, a, &x0, &y0, &x1, &y1, &prog, &fac) && prog > 0.94f) {
            if (vfx_rand01(vfx) < 0.35f) {
                float ang = atan2f(y1 - y0, x1 - x0);
                vfx_spawn_decal(vfx, x1, y1, ang, 4.5f, 0.65f, 1, fac);
            }
        }
    }

    /* Subtle tactile camera impulse during heavy clashes (many simultaneous kills) */
    if (frame_kills >= 5) {
        vfx_add_trauma(vfx, fminf(0.28f, (float)frame_kills * 0.025f));
    }
}
