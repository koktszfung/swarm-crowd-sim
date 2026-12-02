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
} Walls;

Walls* walls_create(size_t initial_capacity);
void   walls_reserve(Walls* walls, size_t extra_capacity);
void   walls_add(Walls* walls, float x1, float y1, float x2, float y2);
void   walls_remove(Walls* walls, size_t i);
void   walls_destroy(Walls* walls);
