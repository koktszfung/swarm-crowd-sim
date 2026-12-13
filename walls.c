#include "walls.h"
#include <string.h>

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

    if (!GROW_ARRAY(walls->x1, new_capacity) ||
        !GROW_ARRAY(walls->y1, new_capacity) ||
        !GROW_ARRAY(walls->x2, new_capacity) ||
        !GROW_ARRAY(walls->y2, new_capacity)) {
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
    walls->grid_valid = 0;
}

void walls_destroy(Walls *walls) {
    if (!walls) return;

    free(walls->x1);
    free(walls->y1);
    free(walls->x2);
    free(walls->y2);
    free(walls->grid_off);
    free(walls->grid_idx);

    free(walls);
}

static inline void walls_bbox_cells(const Walls *walls,
                                    float minx, float maxx, float miny, float maxy,
                                    int *cx0, int *cx1, int *cy0, int *cy1) {
    float inv = 1.0f / walls->grid_cell;
    *cx0 = clampi((int)floorf((minx - walls->grid_x0) * inv), 0, walls->grid_w - 1);
    *cx1 = clampi((int)floorf((maxx - walls->grid_x0) * inv), 0, walls->grid_w - 1);
    *cy0 = clampi((int)floorf((miny - walls->grid_y0) * inv), 0, walls->grid_h - 1);
    *cy1 = clampi((int)floorf((maxy - walls->grid_y0) * inv), 0, walls->grid_h - 1);
}

static inline void wall_seg_cells(const Walls *walls, size_t i,
                                  int *cx0, int *cx1, int *cy0, int *cy1) {
    walls_bbox_cells(walls,
                     fminf(walls->x1[i], walls->x2[i]), fmaxf(walls->x1[i], walls->x2[i]),
                     fminf(walls->y1[i], walls->y2[i]), fmaxf(walls->y1[i], walls->y2[i]),
                     cx0, cx1, cy0, cy1);
}

void walls_build_grid(Walls *walls, float cell_size) {
    if (!walls) return;
    free(walls->grid_off);
    free(walls->grid_idx);
    walls->grid_off = NULL;
    walls->grid_idx = NULL;
    walls->grid_valid = 0;
    if (walls->count == 0 || cell_size < 1.0f) return;

    float minx = walls->x1[0], maxx = walls->x1[0];
    float miny = walls->y1[0], maxy = walls->y1[0];
    for (size_t i = 0; i < walls->count; ++i) {
        minx = fminf(minx, fminf(walls->x1[i], walls->x2[i]));
        maxx = fmaxf(maxx, fmaxf(walls->x1[i], walls->x2[i]));
        miny = fminf(miny, fminf(walls->y1[i], walls->y2[i]));
        maxy = fmaxf(maxy, fmaxf(walls->y1[i], walls->y2[i]));
    }
    float pad = cell_size;
    walls->grid_cell = cell_size;
    walls->grid_x0 = minx - pad;
    walls->grid_y0 = miny - pad;
    int gw = clampi((int)ceilf((maxx - minx + 2.0f * pad) / cell_size), 1, 512);
    int gh = clampi((int)ceilf((maxy - miny + 2.0f * pad) / cell_size), 1, 512);
    walls->grid_w = gw;
    walls->grid_h = gh;

    size_t ncells = (size_t)gw * (size_t)gh;
    int *counts = calloc(ncells, sizeof(int));
    int *off = malloc(sizeof(int) * (ncells + 1));
    if (!counts || !off) {
        free(counts);
        free(off);
        return;
    }

    for (size_t i = 0; i < walls->count; ++i) {
        int cx0, cx1, cy0, cy1;
        wall_seg_cells(walls, i, &cx0, &cx1, &cy0, &cy1);
        for (int cy = cy0; cy <= cy1; ++cy) {
            for (int cx = cx0; cx <= cx1; ++cx) {
                counts[(size_t)cy * (size_t)gw + (size_t)cx]++;
            }
        }
    }

    off[0] = 0;
    for (size_t c = 0; c < ncells; ++c) off[c + 1] = off[c] + counts[c];
    size_t total = (size_t)off[ncells];
    size_t *idx = malloc(sizeof(size_t) * (total > 0 ? total : 1));
    if (!idx) {
        free(counts);
        free(off);
        return;
    }

    for (size_t i = 0; i < walls->count; ++i) {
        int cx0, cx1, cy0, cy1;
        wall_seg_cells(walls, i, &cx0, &cx1, &cy0, &cy1);
        for (int cy = cy0; cy <= cy1; ++cy) {
            for (int cx = cx0; cx <= cx1; ++cx) {
                size_t c = (size_t)cy * (size_t)gw + (size_t)cx;
                int slot = off[c + 1] - counts[c];
                counts[c]--;
                idx[slot] = i;
            }
        }
    }

    free(counts);
    walls->grid_off = off;
    walls->grid_idx = idx;
    walls->grid_valid = 1;
}

static inline float cross2(float ax, float ay, float bx, float by) {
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
            float t_cross = -sd0 / sdm;
            if (t_cross > 1e-5f && t_cross <= 1.0f) {
                float qx = px + t_cross * mx;
                float qy = py + t_cross * my;
                float s = ((qx - ax) * dx + (qy - ay) * dy) / len2;
                float t = t_cross * 0.999f;
                if (t < 1e-4f) t = t_cross;
                if (s >= -1e-4f && s <= 1.0f + 1e-4f && t < best_t) {
                    best_t = t;
                    hnx = nx;
                    hny = ny;
                    hit = true;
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

float repel_wall_helbing(Swarm *swarm, size_t a, float x1, float y1, float x2, float y2,
                         float k, float c, float mu, float kappa, float A_w, float B_w, float dt) {
    float closest_x = 0.0f, closest_y = 0.0f;
    float d2 = point_seg_dist_sq(swarm->x[a], swarm->y[a], x1, y1, x2, y2, &closest_x, &closest_y);
    float radius = swarm->r[a];
    float soc_reach = (A_w > 0.0f && B_w >= 0.05f) ? (radius + 6.0f * B_w) : radius;
    if (d2 >= soc_reach * soc_reach) return 0.0f;

    float dx = closest_x - swarm->x[a];
    float dy = closest_y - swarm->y[a];
    float d = sqrtf(d2);
    float nx, ny; /* unit vector from agent toward wall */
    if (d > 1e-6f) {
        nx = dx / d;
        ny = dy / d;
    } else {
        float sx = x2 - x1, sy = y2 - y1;
        float len2 = sx * sx + sy * sy;
        if (len2 > 1e-12f) {
            float len = sqrtf(len2);
            nx = -sy / len;
            ny = sx / len;
        } else {
            nx = 1.0f;
            ny = 0.0f;
        }
    }

    float m = swarm->mass[a] > 1e-3f ? swarm->mass[a] : 1.0f;
    float inv_m = 1.0f / m;

    /* Wall social repulsion (keeps calm pedestrians off wall surfaces) */
    if (A_w > 0.0f && B_w >= 0.05f && d < soc_reach) {
        float arg = (radius - d) / B_w;
        if (arg > 3.0f) arg = 3.0f;
        float f_soc = A_w * expf(arg);
        swarm->ax[a] -= f_soc * nx * inv_m;
        swarm->ay[a] -= f_soc * ny * inv_m;
    }

    if (d >= radius) return 0.0f;

    float delta = radius - d;
    float v_n = swarm->vx[a] * nx + swarm->vy[a] * ny;
    float f_normal = k * delta + c * v_n;
    if (f_normal < 0.0f) f_normal = 0.0f;

    float v_tx = swarm->vx[a] - v_n * nx;
    float v_ty = swarm->vy[a] - v_n * ny;
    float v_t_mag = sqrtf(v_tx * v_tx + v_ty * v_ty);
    float f_tx = 0.0f;
    float f_ty = 0.0f;
    if (v_t_mag > 1e-5f) {
        float f_t_mag = mu * f_normal + kappa * delta * v_t_mag;
        if (dt > 1e-6f) {
            float max_stop = 0.9f * m * v_t_mag / dt;
            if (f_t_mag > max_stop) f_t_mag = max_stop;
        }
        f_tx = f_t_mag * (v_tx / v_t_mag);
        f_ty = f_t_mag * (v_ty / v_t_mag);

        float tx = -ny;
        float ty = nx;
        float ft_signed = f_tx * tx + f_ty * ty;
        float I = 0.5f * m * radius * radius;
        if (I > 1e-5f) swarm->torque[a] -= (ft_signed * radius) / I;
    }

    swarm->ax[a] -= (f_normal * nx + f_tx) * inv_m;
    swarm->ay[a] -= (f_normal * ny + f_ty) * inv_m;
    return f_normal;
}

float repel_walls_helbing(Swarm *swarm, size_t a, const Walls *walls,
                          float k, float c, float mu, float kappa, float A_w, float B_w, float dt) {
    if (!walls || walls->count == 0) return 0.0f;
    float total_fn = 0.0f;
    if (!walls->grid_valid || walls->count <= 16) {
        for (size_t w = 0; w < walls->count; ++w) {
            total_fn += repel_wall_helbing(swarm, a, walls->x1[w], walls->y1[w], walls->x2[w], walls->y2[w],
                                           k, c, mu, kappa, A_w, B_w, dt);
        }
        return total_fn;
    }
    float reach = swarm->r[a] + ((A_w > 0.0f && B_w >= 0.05f) ? 6.0f * B_w : 0.0f);
    int cx0, cx1, cy0, cy1;
    walls_bbox_cells(walls, swarm->x[a] - reach, swarm->x[a] + reach,
                     swarm->y[a] - reach, swarm->y[a] + reach, &cx0, &cx1, &cy0, &cy1);
    size_t seen[64];
    int seen_n = 0;
    for (int cy = cy0; cy <= cy1; ++cy) {
        for (int cx = cx0; cx <= cx1; ++cx) {
            size_t cell = (size_t)cy * (size_t)walls->grid_w + (size_t)cx;
            for (int p = walls->grid_off[cell]; p < walls->grid_off[cell + 1]; ++p) {
                size_t w = walls->grid_idx[p];
                int dup = 0;
                for (int s = 0; s < seen_n; ++s) {
                    if (seen[s] == w) { dup = 1; break; }
                }
                if (dup) continue;
                if (seen_n < 64) seen[seen_n++] = w;
                total_fn += repel_wall_helbing(swarm, a, walls->x1[w], walls->y1[w], walls->x2[w], walls->y2[w],
                                               k, c, mu, kappa, A_w, B_w, dt);
            }
        }
    }
    return total_fn;
}

static inline void sweep_wall_update(const Walls *walls, size_t w,
                                     float x0, float y0, float mx, float my, float r,
                                     bool *hit, float *best_t, float *nx, float *ny) {
    float t, hx, hy;
    if (sweep_circle_segment(x0, y0, mx, my, r,
                             walls->x1[w], walls->y1[w], walls->x2[w], walls->y2[w],
                             &t, &hx, &hy)) {
        if (!*hit || t < *best_t) {
            *best_t = t;
            *nx = hx;
            *ny = hy;
            *hit = true;
        }
    }
}

void wall_block_tunnel(Swarm *swarm, size_t a, const Walls *walls, float x0, float y0) {
    float mx = swarm->x[a] - x0;
    float my = swarm->y[a] - y0;
    if (mx * mx + my * my < 1e-12f) return;

    float r = swarm->r[a];
    float best_t = 2.0f;
    float nx = 0.0f;
    float ny = 0.0f;
    bool hit = false;
    if (walls->grid_valid && walls->count > 16) {
        int cx0, cx1, cy0, cy1;
        walls_bbox_cells(walls, fminf(x0, swarm->x[a]) - r, fmaxf(x0, swarm->x[a]) + r,
                         fminf(y0, swarm->y[a]) - r, fmaxf(y0, swarm->y[a]) + r,
                         &cx0, &cx1, &cy0, &cy1);
        for (int cy = cy0; cy <= cy1; ++cy) {
            for (int cx = cx0; cx <= cx1; ++cx) {
                size_t cell = (size_t)cy * (size_t)walls->grid_w + (size_t)cx;
                for (int p = walls->grid_off[cell]; p < walls->grid_off[cell + 1]; ++p) {
                    sweep_wall_update(walls, walls->grid_idx[p], x0, y0, mx, my, r, &hit, &best_t, &nx, &ny);
                }
            }
        }
    } else {
        for (size_t w = 0; w < walls->count; ++w) {
            sweep_wall_update(walls, w, x0, y0, mx, my, r, &hit, &best_t, &nx, &ny);
        }
    }
    if (!hit) return;

    const float skin = 0.02f;
    swarm->x[a] = x0 + mx * best_t + nx * skin;
    swarm->y[a] = y0 + my * best_t + ny * skin;
    float vn = swarm->vx[a] * nx + swarm->vy[a] * ny;
    if (vn < 0.0f) {
        swarm->vx[a] -= vn * nx;
        swarm->vy[a] -= vn * ny;
    }
}

bool walls_los_clear(const Walls *walls, float x0, float y0, float x1, float y1) {
    if (!walls || walls->count == 0) return true;
    if (!walls->grid_valid || walls->count <= 16) {
        for (size_t w = 0; w < walls->count; ++w) {
            if (seg_intersect_2d(x0, y0, x1, y1, walls->x1[w], walls->y1[w], walls->x2[w], walls->y2[w], 0.0f)) {
                return false;
            }
        }
        return true;
    }
    int cx0, cx1, cy0, cy1;
    walls_bbox_cells(walls, fminf(x0, x1), fmaxf(x0, x1), fminf(y0, y1), fmaxf(y0, y1),
                     &cx0, &cx1, &cy0, &cy1);
    for (int cy = cy0; cy <= cy1; ++cy) {
        for (int cx = cx0; cx <= cx1; ++cx) {
            size_t cell = (size_t)cy * (size_t)walls->grid_w + (size_t)cx;
            for (int p = walls->grid_off[cell]; p < walls->grid_off[cell + 1]; ++p) {
                size_t w = walls->grid_idx[p];
                if (seg_intersect_2d(x0, y0, x1, y1, walls->x1[w], walls->y1[w], walls->x2[w], walls->y2[w], 0.0f)) {
                    return false;
                }
            }
        }
    }
    return true;
}

int walls_extract_boxes(const Walls *walls, WallBox *out, int max_out) {
    if (!walls || walls->count < 4 || !out || max_out <= 0) return 0;
    int n = 0;
    uint8_t used[256];
    size_t wc = walls->count < 256 ? walls->count : 256;
    memset(used, 0, sizeof(used));
    for (size_t i = 0; i + 3 < wc && n < max_out; ++i) {
        if (used[i]) continue;
        float minx = 1e9f, miny = 1e9f, maxx = -1e9f, maxy = -1e9f;
        int ok = 1;
        for (size_t k = 0; k < 4; ++k) {
            float x1 = walls->x1[i + k], y1 = walls->y1[i + k];
            float x2 = walls->x2[i + k], y2 = walls->y2[i + k];
            int horiz = fabsf(y1 - y2) < 1.5f;
            int vert  = fabsf(x1 - x2) < 1.5f;
            if (!horiz && !vert) { ok = 0; break; }
            minx = fminf(minx, fminf(x1, x2));
            maxx = fmaxf(maxx, fmaxf(x1, x2));
            miny = fminf(miny, fminf(y1, y2));
            maxy = fmaxf(maxy, fmaxf(y1, y2));
        }
        if (ok && (maxx - minx) >= 6.0f && (maxy - miny) >= 6.0f) {
            for (size_t k = 0; k < 4; ++k) {
                float x1 = walls->x1[i + k], y1 = walls->y1[i + k];
                float x2 = walls->x2[i + k], y2 = walls->y2[i + k];
                int on_top = (fabsf(y1 - miny) < 1.5f && fabsf(y2 - miny) < 1.5f);
                int on_bot = (fabsf(y1 - maxy) < 1.5f && fabsf(y2 - maxy) < 1.5f);
                int on_lft = (fabsf(x1 - minx) < 1.5f && fabsf(x2 - minx) < 1.5f);
                int on_rgt = (fabsf(x1 - maxx) < 1.5f && fabsf(x2 - maxx) < 1.5f);
                if (!(on_top || on_bot || on_lft || on_rgt)) { ok = 0; break; }
            }
            if (ok) {
                out[n++] = (WallBox){ minx, miny, maxx, maxy };
                used[i] = used[i + 1] = used[i + 2] = used[i + 3] = 1;
                i += 3;
            }
        }
    }
    return n;
}

bool walls_point_in_box(const Walls *walls, float x, float y, float pad) {
    WallBox boxes[64];
    int n = walls_extract_boxes(walls, boxes, 64);
    for (int i = 0; i < n; ++i) {
        if (x >= boxes[i].x0 - pad && x <= boxes[i].x1 + pad &&
            y >= boxes[i].y0 - pad && y <= boxes[i].y1 + pad) {
            return true;
        }
    }
    return false;
}
