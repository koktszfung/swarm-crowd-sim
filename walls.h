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
void   walls_remove(Walls* walls, size_t i);
void   walls_destroy(Walls* walls);
void   walls_build_grid(Walls* walls, float cell_size);

// Same contact terms as repel. The segment does not move, so only the agent accelerates.
void   repel_wall(Swarm* swarm, size_t a, float x1, float y1, float x2, float y2, const float k, const float c, const float mu);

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
