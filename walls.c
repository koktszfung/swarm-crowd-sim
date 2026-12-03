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

static float cross2(float ax, float ay, float bx, float by) {
    return ax * by - ay * bx;
}

// Earliest time in (0, 1] when the moving circle touches this segment.
// n points from the segment toward the agent (the side it must stay on).
static bool sweep_circle_segment(float px, float py, float mx, float my, float radius,
                                 float ax, float ay, float bx, float by,
                                 float *out_t, float *out_nx, float *out_ny) {
    float dx = bx - ax;
    float dy = by - ay;
    float len2 = dx * dx + dy * dy;
    float best_t = 2.0f;
    float hnx = 0.0f;
    float hny = 0.0f;
    bool hit = false;

    if (len2 > 1e-12f) {
        float len = sqrtf(len2);
        float sd0 = cross2(px - ax, py - ay, dx, dy) / len;
        float sdm = cross2(mx, my, dx, dy) / len;
        float side = sd0;
        if (fabsf(side) < 1e-4f) side = -sdm;
        float nx = dy / len;
        float ny = -dx / len;
        if (side < 0.0f) {
            nx = -nx;
            ny = -ny;
        }

        if (fabsf(sd0) >= radius - 1e-3f && fabsf(sdm) > 1e-8f) {
            float t = (copysignf(radius, side) - sd0) / sdm;
            if (t > 1e-5f && t <= 1.0f) {
                float qx = px + t * mx;
                float qy = py + t * my;
                float s = ((qx - ax) * dx + (qy - ay) * dy) / len2;
                if (s >= 0.0f && s <= 1.0f && t < best_t) {
                    best_t = t;
                    hnx = nx;
                    hny = ny;
                    hit = true;
                }
            }
        }

        // Center itself would cross the segment. Stop on the incoming side.
        if (fabsf(sdm) > 1e-8f) {
            float sd1 = sd0 + sdm;
            bool crosses = (sd0 > 0.0f && sd1 <= 0.0f) || (sd0 < 0.0f && sd1 >= 0.0f) ||
                           (fabsf(sd0) <= 1e-5f && side * sdm < 0.0f);
            if (crosses) {
                float t_cross = -sd0 / sdm;
                if (t_cross < 0.0f) t_cross = 0.0f;
                if (t_cross <= 1.0f) {
                    float qx = px + t_cross * mx;
                    float qy = py + t_cross * my;
                    float s = ((qx - ax) * dx + (qy - ay) * dy) / len2;
                    float t = t_cross * 0.999f;
                    if (s >= -1e-4f && s <= 1.0f + 1e-4f && t < best_t) {
                        best_t = t;
                        hnx = nx;
                        hny = ny;
                        hit = true;
                    }
                }
            }
        }
    }

    // Rounded ends. Only the entry from outside, and only in the cap's region.
    float caps[2][2] = {{ax, ay}, {bx, by}};
    for (int cap = 0; cap < 2; cap++) {
        if (len2 <= 1e-12f && cap == 1) break;
        float cx = caps[cap][0];
        float cy = caps[cap][1];
        float ox = px - cx;
        float oy = py - cy;
        float qa = mx * mx + my * my;
        float qb = 2.0f * (ox * mx + oy * my);
        float qc = ox * ox + oy * oy - radius * radius;
        if (qa < 1e-12f || qc < -1e-3f) continue;
        float disc = qb * qb - 4.0f * qa * qc;
        if (disc < 0.0f) continue;
        float root = sqrtf(disc);
        float t = (-qb - root) / (2.0f * qa);
        if (t <= 1e-5f || t > 1.0f || t >= best_t) continue;
        if (len2 > 1e-12f) {
            float qx = px + t * mx;
            float qy = py + t * my;
            float s = ((qx - ax) * dx + (qy - ay) * dy) / len2;
            if (cap == 0 && s > 1e-3f) continue;
            if (cap == 1 && s < 1.0f - 1e-3f) continue;
        }
        float nx = (px + t * mx) - cx;
        float ny = (py + t * my) - cy;
        float nlen = sqrtf(nx * nx + ny * ny);
        if (nlen < 1e-6f) continue;
        best_t = t;
        hnx = nx / nlen;
        hny = ny / nlen;
        hit = true;
    }

    if (!hit) return false;
    *out_t = best_t;
    *out_nx = hnx;
    *out_ny = hny;
    return true;
}

static bool seg_strictly_crosses(float ax, float ay, float bx, float by,
                                 float cx, float cy, float dx, float dy) {
    float rx = bx - ax;
    float ry = by - ay;
    float sx = dx - cx;
    float sy = dy - cy;
    float den = rx * sy - ry * sx;
    if (fabsf(den) < 1e-8f) return false;
    float t = ((cx - ax) * sy - (cy - ay) * sx) / den;
    float u = ((cx - ax) * ry - (cy - ay) * rx) / den;
    return t > 1e-4f && t < 1.0f - 1e-4f && u > -1e-4f && u < 1.0f + 1e-4f;
}

void wall_block_tunnel(Swarm *swarm, size_t a, const Walls *walls, float x0, float y0) {
    const float skin = 0.02f;
    for (int iter = 0; iter < 4; ++iter) {
        float mx = swarm->x[a] - x0;
        float my = swarm->y[a] - y0;
        if (mx * mx + my * my < 1e-12f) return;

        float best_t = 2.0f;
        float nx = 0.0f;
        float ny = 0.0f;
        bool hit = false;
        for (size_t w = 0; w < walls->count; ++w) {
            float t, hx, hy;
            if (!sweep_circle_segment(x0, y0, mx, my, swarm->r[a],
                                      walls->x1[w], walls->y1[w], walls->x2[w], walls->y2[w],
                                      &t, &hx, &hy)) continue;
            if (!hit || t < best_t) {
                best_t = t;
                nx = hx;
                ny = hy;
                hit = true;
            }
        }
        if (!hit) return;

        float cand_x = x0 + mx * best_t + nx * skin;
        float cand_y = y0 + my * best_t + ny * skin;
        float vn = swarm->vx[a] * nx + swarm->vy[a] * ny;
        if (vn < 0.0f) {
            swarm->vx[a] -= vn * nx;
            swarm->vy[a] -= vn * ny;
        }

        // Verify the resolved position does not cross another wall (e.g., at a corner).
        bool still_crossing = false;
        for (size_t w = 0; w < walls->count; ++w) {
            if (seg_strictly_crosses(x0, y0, cand_x, cand_y,
                                     walls->x1[w], walls->y1[w], walls->x2[w], walls->y2[w])) {
                still_crossing = true;
                break;
            }
        }
        if (!still_crossing) {
            swarm->x[a] = cand_x;
            swarm->y[a] = cand_y;
            return;
        }
        swarm->x[a] = x0 + mx * best_t;
        swarm->y[a] = y0 + my * best_t;
    }

    // Fallback if pinned between multiple walls: hold at previous valid position.
    swarm->x[a] = x0;
    swarm->y[a] = y0;
    swarm->vx[a] = 0.0f;
    swarm->vy[a] = 0.0f;
}
