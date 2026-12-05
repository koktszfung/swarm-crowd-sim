/* Stage 1 verification: arbitrary-N parametric formations & file-closing */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "mob.h"

static MobParams test_infantry(void) {
    MobParams p;
    p.v0 = 36.0f;
    p.tau = 0.45f;
    p.r_min = 4.0f;
    p.r_max = 4.0f;
    p.A = 40.0f;
    p.B = 1.6f;
    p.panic = 0.0f;
    p.aggression = 1.0f;
    p.cohesion = 0.0f;
    p.colour = 0x2B59C3u;
    return p;
}

static void check_shape(int shape, const char *label, int n) {
    World *w = world_create((size_t)(n + 16), 32);
    assert(w != NULL);
    world_seed(w, 42u);
    world_enable_combat(w, 1);
    world_set_evac_physics(w, 1, 2, 18.0f);

    MobId m = mob_create(w, test_infantry());
    mob_set_faction(w, m, 1);
    float spawn_r = 45.0f + sqrtf((float)n) * 9.0f;
    size_t got = mob_spawn_disc(w, m, (size_t)n, region_disc(400.0f, 300.0f, spawn_r), 42u);
    assert((int)got == n);

    float frontage = (shape == FORM_LINE) ? 14.0f : 0.0f;
    int ranks = (shape == FORM_SQUARE) ? 3 : 4;
    mob_set_formation_auto(w, m, vec2(400.0f, 300.0f), 0.0f, shape, frontage, ranks, 0.85f);

    for (int step = 0; step < 60; ++step) world_step(w);

    assert(world_nan_events(w) == 0);
    assert(world_wall_crossings(w) == 0);

    Swarm *s = world_swarm(w);
    float sum_y = 0.0f;
    for (size_t i = 0; i < s->count; ++i) {
        assert(s->form_file[i] >= 0);
        assert(s->form_rank[i] >= 0);
        sum_y += s->y[i];
    }
    float mean_y = sum_y / (float)n;
    /* Facing east (+x), lateral axis is y; formation should remain centered near y=300 */
    if (n >= 7) {
        assert(fabsf(mean_y - 300.0f) < 35.0f);
    }

    printf("  OK %-8s N=%-3d mean_y=%.1f nan=0\n", label, n, mean_y);
    world_destroy(w);
}

static void check_file_closing(void) {
    World *w = world_create(128, 32);
    assert(w != NULL);
    world_seed(w, 7u);
    world_enable_combat(w, 1);
    world_set_evac_physics(w, 1, 2, 20.0f);

    MobId m = mob_create(w, test_infantry());
    mob_set_faction(w, m, 1);
    size_t got = mob_spawn_rect(w, m, 60, region_rect(260.0f, 180.0f, 140.0f, 240.0f), 7u);
    assert(got == 60);
    mob_set_formation_auto(w, m, vec2(400.0f, 300.0f), 0.0f, FORM_LINE, 0.0f, 4, 0.85f);

    world_step(w);
    Swarm *s = world_swarm(w);

    int16_t orig_file[64];
    int16_t orig_rank[64];
    int max_file = 0;
    for (size_t i = 0; i < s->count; ++i) {
        orig_file[i] = s->form_file[i];
        orig_rank[i] = s->form_rank[i];
        if (orig_file[i] > max_file) max_file = orig_file[i];
    }
    assert(max_file == 14); /* 60 / 4 = 15 files (0..14) */

    /* Kill front-rank (rank 0) soldier in files 2, 5, 8, 11, 13 */
    int killed = 0;
    for (size_t i = 0; i < s->count; ++i) {
        int f = orig_file[i];
        if (orig_rank[i] == 0 && (f == 2 || f == 5 || f == 8 || f == 11 || f == 13)) {
            s->state[i] = AGENT_DEAD;
            killed++;
        }
    }
    assert(killed == 5);

    world_step(w);

    /* Verify: untouched files keep exact (file, rank); hit files step forward by 1 rank only */
    for (size_t i = 0; i < s->count; ++i) {
        if (s->state[i] != AGENT_ACTIVE) continue;
        int f = orig_file[i];
        int hit = (f == 2 || f == 5 || f == 8 || f == 11 || f == 13);
        assert(s->form_file[i] == orig_file[i]);
        if (hit) {
            assert(s->form_rank[i] == orig_rank[i] - 1);
        } else {
            assert(s->form_rank[i] == orig_rank[i]);
        }
    }

    /* Now wipe out ALL remaining soldiers in file 5 -> files should compact cleanly to 0..13 */
    for (size_t i = 0; i < s->count; ++i) {
        if (s->form_file[i] == 5) s->state[i] = AGENT_DEAD;
    }
    world_step(w);
    int new_max = 0;
    for (size_t i = 0; i < s->count; ++i) {
        if (s->state[i] != AGENT_ACTIVE) continue;
        if (s->form_file[i] > new_max) new_max = s->form_file[i];
        if (orig_file[i] < 5) assert(s->form_file[i] == orig_file[i]);
        else if (orig_file[i] > 5) assert(s->form_file[i] == orig_file[i] - 1);
    }
    assert(new_max == 13);
    printf("  OK file-closing & empty-file compaction (15 -> 14 files, 0 lateral drift)\n");
    world_destroy(w);
}

int main(void) {
    const int ns[] = {1, 7, 15, 50, 137, 250};
    const int shapes[] = {FORM_LINE, FORM_WEDGE, FORM_RING, FORM_SQUARE, FORM_SKIRMISH};
    const char *names[] = {"LINE", "WEDGE", "RING", "SQUARE", "SKIRMISH"};

    printf("=== Stage 1 Arbitrary-N Parametric Formation Tests ===\n");
    for (int si = 0; si < 5; ++si) {
        for (int ni = 0; ni < 6; ++ni) {
            check_shape(shapes[si], names[si], ns[ni]);
        }
    }
    check_file_closing();
    printf("ALL FORMATION TESTS PASSED\n");
    return 0;
}
