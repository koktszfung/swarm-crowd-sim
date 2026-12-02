#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdbool.h>
#include <math.h>
#include "deps/uthash.h"

typedef struct HashSlab HashSlab;

typedef struct {
    uint64_t key;       // for hash table
    size_t   count;     // current number of indices in cell
    size_t   capacity;  // max number of indices in cell
    size_t  *indices;
    UT_hash_handle hh;
} HashCell;

typedef struct {
    HashCell *hashtable;

    HashSlab *slabs;
    size_t    slab_capacity;
    size_t    cell_capacity;
    float     cell_dim;
} HashGrid;

// floorf to a signed cell index. Negative world positions stay negative.
static inline int32_t cell_coord(float cell_dim, float v) {
    return (int32_t)floorf(v / cell_dim);
}

// Pack two signed cell coordinates. Both halves are the uint32 bit pattern of the int32.
static inline uint64_t cell_key_pack(int32_t cx, int32_t cy) {
    return ((uint64_t)(uint32_t)cx << 32) | (uint32_t)cy;
}

static inline uint64_t cell_key(float cell_dim, float x, float y) {
    return cell_key_pack(cell_coord(cell_dim, x), cell_coord(cell_dim, y));
}

static inline int32_t cell_key_cx(uint64_t key) {
    return (int32_t)(uint32_t)(key >> 32);
}

static inline int32_t cell_key_cy(uint64_t key) {
    return (int32_t)(uint32_t)key;
}

static inline HashCell *hashgrid_find(HashGrid *hashgrid, int32_t cx, int32_t cy) {
    uint64_t key = cell_key_pack(cx, cy);
    HashCell *cell = NULL;
    HASH_FIND(hh, hashgrid->hashtable, &key, sizeof(key), cell);
    return cell;
}

HashGrid* hashgrid_create(size_t pool_capacity, size_t cell_capacity, float cell_dim);
bool      hashgrid_add(HashGrid *hashgrid, float x, float y, size_t i);
void      hashgrid_clear(HashGrid *hashgrid);
void      hashgrid_destroy(HashGrid *hashgrid);
