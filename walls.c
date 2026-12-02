#include "walls.h"

Walls* walls_create(size_t initial_capacity) {
    Walls* walls = malloc(sizeof(*walls));
    if (!walls) {
        fprintf(stderr, "Failed to allocate memory for Walls");
        return NULL;
    }

    if (initial_capacity == 0) {
        fprintf(stderr, "Wall capacity must not be 0");
        return NULL;
    }

    walls->x1 = malloc(sizeof(*walls->x1) * initial_capacity);
    walls->y1 = malloc(sizeof(*walls->y1) * initial_capacity);
    walls->x2 = malloc(sizeof(*walls->x2) * initial_capacity);
    walls->y2 = malloc(sizeof(*walls->y2) * initial_capacity);
    if (!walls->x1 || !walls->y1 || !walls->x2 || !walls->y2) {
        fprintf(stderr, "Failed to allocate memory for Walls");
        return NULL;
    }
    walls->count = 0;
    walls->capacity = initial_capacity;

    return walls;
}

void walls_reserve(Walls *walls, size_t extra_capacity) {
    if (walls->count + extra_capacity <= walls->capacity) return;

    size_t new_capacity = walls->capacity + extra_capacity;
    if (new_capacity < walls->capacity * 2) new_capacity = walls->capacity * 2;  // exponential growth

    walls->x1 = realloc(walls->x1, sizeof(*walls->x1) * new_capacity);
    walls->y1 = realloc(walls->y1, sizeof(*walls->y1) * new_capacity);
    walls->x2 = realloc(walls->x2, sizeof(*walls->x2) * new_capacity);
    walls->y2 = realloc(walls->y2, sizeof(*walls->y2) * new_capacity);

    walls->capacity = new_capacity;
}

void walls_add(Walls *walls, float x1, float y1, float x2, float y2) {
    if (walls->count == walls->capacity)
        walls_reserve(walls, walls->capacity);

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
