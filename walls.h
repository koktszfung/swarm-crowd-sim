#pragma once

#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "common.h"
#include "swarm.h"

typedef struct {
    size_t count;
    size_t capacity;
    float *x1, *y1;
    float *x2, *y2;

    /* Optional uniform spatial grid for O(1) local wall queries on large floorplans */
    int grid_valid;
    float grid_cell;
    float grid_x0, grid_y0;
    int grid_w, grid_h;
    int *grid_off;
    size_t *grid_idx;
} Walls;

Walls* walls_create(size_t initial_capacity);
bool   walls_reserve(Walls* walls, size_t extra_capacity);
void   walls_add(Walls* walls, float x1, float y1, float x2, float y2);
void   walls_destroy(Walls* walls);
void   walls_build_grid(Walls* walls, float cell_size);

/* Physically grounded wall social repulsion + Helbing/Coulomb contact for one segment.
   Returns the normal contact force (N) on agent a. */
float  repel_wall_helbing(Swarm* swarm, size_t a, float x1, float y1, float x2, float y2,
                          float k, float c, float mu, float kappa, float A_w, float B_w, float dt);

/* Applies repel_wall_helbing across nearby walls using the spatial grid when available. */
float  repel_walls_helbing(Swarm* swarm, size_t a, const Walls* walls,
                           float k, float c, float mu, float kappa, float A_w, float B_w, float dt);

// The center moved from (x0, y0) to its current position this tick. Stop it at the
// first contact with a segment so it cannot cross to the other side. Resting
// overlaps that do not reach the segment are left for repel_wall.
void   wall_block_tunnel(Swarm* swarm, size_t a, const Walls* walls, float x0, float y0);

/* Returns true if the line of sight between (x0,y0) and (x1,y1) is not blocked by any wall. */
bool   walls_los_clear(const Walls* walls, float x0, float y0, float x1, float y1);

typedef struct {
    float x0, y0, x1, y1;
} WallBox;

/* Detect closed axis-aligned rectangular wall bastions (groups of 4 consecutive segments). */
int    walls_extract_boxes(const Walls* walls, WallBox* out, int max_out);
bool   walls_point_in_box(const Walls* walls, float x, float y, float pad);
