#include "hashgrid.h"

#include <stdlib.h>

struct HashSlab {
    HashCell *cells;
    size_t    used;
    size_t    capacity;
    HashSlab *next;
};

static HashSlab *hashslab_create(size_t capacity) {
    HashSlab *slab = malloc(sizeof(*slab));
    if (!slab) return NULL;

    slab->cells = calloc(capacity, sizeof(*slab->cells));
    if (!slab->cells) {
        free(slab);
        return NULL;
    }
    slab->used = 0;
    slab->capacity = capacity;
    slab->next = NULL;
    return slab;
}

static bool hashgrid_alloc_cell(HashGrid *hashgrid, HashSlab **slab_out, HashCell **cell_out) {
    for (HashSlab *slab = hashgrid->slabs; slab; slab = slab->next) {
        if (slab->used < slab->capacity) {
            *slab_out = slab;
            *cell_out = &slab->cells[slab->used++];
            return true;
        }
    }

    HashSlab *slab = hashslab_create(hashgrid->slab_capacity);
    if (!slab) return false;
    slab->next = hashgrid->slabs;
    hashgrid->slabs = slab;
    *slab_out = slab;
    *cell_out = &slab->cells[slab->used++];
    return true;
}

HashGrid* hashgrid_create(size_t pool_capacity, size_t cell_capacity, float cell_dim) {
    if (pool_capacity == 0 || cell_capacity == 0) {
        fprintf(stderr, "Hashgrid pool or cell capacity must not be 0\n");
        return NULL;
    }

    HashGrid *hashgrid = calloc(1, sizeof(*hashgrid));
    if (!hashgrid) {
        fprintf(stderr, "Failed to allocate memory for HashGrid\n");
        return NULL;
    }

    hashgrid->slab_capacity = pool_capacity;
    hashgrid->cell_capacity = cell_capacity;
    hashgrid->cell_dim = cell_dim;
    hashgrid->hashtable = NULL;
    hashgrid->slabs = hashslab_create(pool_capacity);
    if (!hashgrid->slabs) {
        fprintf(stderr, "Failed to allocate memory for HashGrid pool\n");
        hashgrid_destroy(hashgrid);
        return NULL;
    }

    return hashgrid;
}

bool hashgrid_add(HashGrid *hashgrid, float x, float y, size_t i) {
    uint64_t key = cell_key(hashgrid->cell_dim, x, y);

    HashCell *cell = NULL;
    HASH_FIND(hh, hashgrid->hashtable, &key, sizeof(key), cell);

    if (!cell) {
        HashSlab *slab = NULL;
        if (!hashgrid_alloc_cell(hashgrid, &slab, &cell)) {
            fprintf(stderr, "Failed to allocate hash cell\n");
            return false;
        }
        if (!cell->indices) {
            cell->indices = malloc(sizeof(*cell->indices) * hashgrid->cell_capacity);
            if (!cell->indices) {
                slab->used--;
                fprintf(stderr, "Failed to allocate hash cell indices\n");
                return false;
            }
            cell->capacity = hashgrid->cell_capacity;
        }
        cell->count = 0;
        cell->key = key;
        HASH_ADD(hh, hashgrid->hashtable, key, sizeof(key), cell);
    }

    if (cell->count >= cell->capacity) {
        size_t new_capacity = cell->capacity * 2;
        if (new_capacity < cell->capacity) {
            fprintf(stderr, "Hash cell index capacity overflow\n");
            return false;
        }
        size_t *indices = realloc(cell->indices, sizeof(*cell->indices) * new_capacity);
        if (!indices) {
            fprintf(stderr, "Failed to grow hash cell\n");
            return false;
        }
        cell->indices = indices;
        cell->capacity = new_capacity;
    }

    cell->indices[cell->count++] = i;
    return true;
}

void hashgrid_clear(HashGrid *hashgrid) {
    if (!hashgrid) return;

    HASH_CLEAR(hh, hashgrid->hashtable);
    for (HashSlab *slab = hashgrid->slabs; slab; slab = slab->next) {
        for (size_t i = 0; i < slab->used; ++i) {
            slab->cells[i].count = 0;
        }
        slab->used = 0;
    }
}

void hashgrid_destroy(HashGrid *hashgrid) {
    if (!hashgrid) return;

    HASH_CLEAR(hh, hashgrid->hashtable);
    HashSlab *slab = hashgrid->slabs;
    while (slab) {
        HashSlab *next = slab->next;
        if (slab->cells) {
            for (size_t i = 0; i < slab->capacity; ++i) {
                free(slab->cells[i].indices);
            }
            free(slab->cells);
        }
        free(slab);
        slab = next;
    }
    free(hashgrid);
}
