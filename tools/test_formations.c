/* Stage 1 verification: arbitrary-N parametric formations & file-closing */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "common.h"
#include "mob.h"
#include "ai_general.h"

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

static void check_roman_rotation(void) {
    World *w = world_create(300, 32);
    assert(w != NULL);
    world_seed(w, 11u);
    world_enable_combat(w, 1);
    world_set_evac_physics(w, 1, 2, 18.0f);

    MobParams bp = test_infantry();
    bp.colour = 0x2B59C3u;
    MobParams rp = test_infantry();
    rp.colour = 0xC83E3Bu;

    MobId blue = mob_create(w, bp);
    MobId red  = mob_create(w, rp);
    size_t nb = mob_spawn_rect(w, blue, 120, region_rect(250.0f, 170.0f, 120.0f, 260.0f), 11u);
    size_t nr = mob_spawn_rect(w, red,  120, region_rect(430.0f, 170.0f, 120.0f, 260.0f), 22u);
    assert(nb == 120 && nr == 120);
    mob_set_faction(w, blue, 1);
    mob_set_faction(w, red, 2);
    mob_set_retreat(w, blue, vec2(40.0f, 300.0f));
    mob_set_retreat(w, red,  vec2(760.0f, 300.0f));

    mob_set_formation_auto(w, blue, vec2(394.0f, 300.0f), 0.0f, FORM_LINE, 0.0f, 4, 0.85f);
    mob_set_formation_auto(w, red,  vec2(406.0f, 300.0f), 3.14159265f, FORM_LINE, 0.0f, 4, 0.85f);
    mob_set_doctrine(w, blue, DRILL_YIELD);
    mob_set_doctrine(w, red,  DRILL_NONE);

    for (int step = 0; step < 1800; ++step) world_step(w);

    assert(world_nan_events(w) == 0);
    assert(world_wall_crossings(w) == 0);
    int b_act = 0, b_rt = 0, b_dead = 0;
    int r_act = 0, r_rt = 0, r_dead = 0;
    world_faction_stats(w, 1, &b_act, &b_rt, &b_dead);
    world_faction_stats(w, 2, &r_act, &r_rt, &r_dead);
    printf("  OK Elastic Yield: Blue(yield)=%d active/%d dead  vs  Red(static)=%d active/%d dead\n",
           b_act, b_dead, r_act, r_dead);
    assert(b_act > 0 && r_act >= 0);
    world_destroy(w);
}

static int run_cav_vs_inf(int inf_doctrine) {
    World *w = world_create(160, 32);
    assert(w != NULL);
    world_seed(w, 19u);
    world_enable_combat(w, 1);
    world_set_evac_physics(w, 1, 2, 18.0f);

    MobParams ip = test_infantry();
    MobParams cp = test_infantry();
    cp.v0 = 90.0f;
    cp.r_min = 5.5f;
    cp.r_max = 5.5f;
    cp.colour = 0xC83E3Bu;

    MobId inf = mob_create(w, ip);
    MobId cav = mob_create(w, cp);
    size_t ni = mob_spawn_rect(w, inf, 60, region_rect(260.0f, 200.0f, 90.0f, 200.0f), 19u);
    size_t nc = mob_spawn_rect(w, cav, 30, region_rect(520.0f, 210.0f, 110.0f, 180.0f), 29u);
    assert(ni == 60 && nc == 30);
    mob_set_faction(w, inf, 1);
    mob_set_faction(w, cav, 2);
    mob_set_unit_type(w, inf, UNIT_INFANTRY);
    mob_set_unit_type(w, cav, UNIT_CAVALRY);
    mob_set_retreat(w, inf, vec2(40.0f, 300.0f));
    mob_set_retreat(w, cav, vec2(760.0f, 300.0f));

    mob_set_formation_auto(w, inf, vec2(360.0f, 300.0f), 0.0f, FORM_LINE, 0.0f, 3, 0.85f);
    mob_set_doctrine(w, inf, inf_doctrine);
    mob_set_formation_auto(w, cav, vec2(355.0f, 300.0f), 3.14159265f, FORM_WEDGE, 0.0f, 0, 1.1f);
    mob_set_doctrine(w, cav, DRILL_PUSH);

    for (int step = 0; step < 600; ++step) world_step(w);
    assert(world_nan_events(w) == 0);
    int b_act = 0, b_rt = 0, b_dead = 0;
    world_faction_stats(w, 1, &b_act, &b_rt, &b_dead);
    world_destroy(w);
    return b_act;
}

static void check_brace_vs_cavalry(void) {
    int braced_alive = run_cav_vs_inf(DRILL_BRACE);
    int normal_alive = run_cav_vs_inf(DRILL_NONE);
    printf("  OK Shield Wall vs Cavalry: DRILL_BRACE=%d active vs DRILL_NONE=%d active\n",
           braced_alive, normal_alive);
    assert(braced_alive >= normal_alive);
}

static void check_skirmish_kite(void) {
    World *w = world_create(128, 32);
    assert(w != NULL);
    world_seed(w, 5u);
    world_enable_combat(w, 1);
    world_set_evac_physics(w, 1, 2, 18.0f);

    MobId sk = mob_create(w, test_infantry());
    MobId en = mob_create(w, test_infantry());
    mob_spawn_rect(w, sk, 20, region_rect(260.0f, 240.0f, 80.0f, 120.0f), 5u);
    mob_spawn_rect(w, en, 20, region_rect(370.0f, 240.0f, 80.0f, 120.0f), 6u);
    mob_set_faction(w, sk, 1);
    mob_set_faction(w, en, 2);

    mob_set_formation_auto(w, sk, vec2(320.0f, 300.0f), 0.0f, FORM_SKIRMISH, 0.0f, 2, 0.85f);
    mob_set_doctrine(w, sk, DRILL_SKIRMISH);
    mob_set_formation_auto(w, en, vec2(370.0f, 300.0f), 3.14159265f, FORM_LINE, 0.0f, 2, 0.85f);

    for (int step = 0; step < 250; ++step) world_step(w);
    Swarm *s = world_swarm(w);
    float mean_x = 0.0f;
    int cnt = 0;
    for (size_t i = 0; i < s->count; ++i) {
        if (s->faction[i] == 1 && s->state[i] == AGENT_ACTIVE) {
            mean_x += s->x[i];
            cnt++;
        }
    }
    mean_x = cnt > 0 ? mean_x / (float)cnt : 320.0f;
    printf("  OK Skirmish kite: skirmishers backed to mean_x=%.1f (start ~300)\n", mean_x);
    assert(mean_x < 275.0f);
    world_destroy(w);
}

static void check_command_hierarchy(void) {
    /* A) Flat 100-man elite strike unit: instant order execution, high decapitation shock */
    World *wf = world_create(160, 32);
    assert(wf != NULL);
    world_seed(wf, 31u);
    world_enable_combat(wf, 1);
    world_set_evac_physics(wf, 1, 2, 18.0f);
    MobId fm = mob_create(wf, test_infantry());
    mob_spawn_rect(wf, fm, 80, region_rect(200.0f, 200.0f, 120.0f, 200.0f), 31u);
    mob_set_faction(wf, fm, 1);
    int flat_root = world_cmd_build_hierarchy(wf, 1, &fm, 1, 0, 0, 0.0f);
    assert(flat_root >= 0);
    int flat_gen = world_cmd_leader(wf, flat_root);
    assert(flat_gen >= 0);

    world_cmd_issue_order(wf, flat_root, vec2(400.0f, 300.0f), 0.0f, FORM_WEDGE, 0.0f, 0, 0.85f, DRILL_PUSH);
    world_step(wf);
    assert(world_cmd_orders_executed(wf, flat_root) == 1u); /* instant 0-hop execution */

    /* Snipe General in flat army -> full decapitation panic */
    world_swarm(wf)->state[(size_t)flat_gen] = AGENT_DEAD;
    world_step(wf);
    float flat_panic = world_mean_panic(wf);
    assert(world_cmd_leader_losses(wf, flat_root) == 1u);
    assert(world_cmd_leader(wf, flat_root) == -1);
    /* Wait 3.6s -> veteran automatically succeeds slain General */
    for (int i = 0; i < 360; ++i) world_step(wf);
    int flat_new_gen = world_cmd_leader(wf, flat_root);
    assert(flat_new_gen >= 0 && flat_new_gen != flat_gen);
    world_destroy(wf);

    /* B) Deep Kingdom 3-tier army: General -> 2 Regiments -> 4 Companies -> 5-man Go squads */
    World *wd = world_create(240, 32);
    assert(wd != NULL);
    world_seed(wd, 31u);
    world_enable_combat(wd, 1);
    world_set_evac_physics(wd, 1, 2, 18.0f);
    MobId comps[4];
    for (int i = 0; i < 4; ++i) {
        comps[i] = mob_create(wd, test_infantry());
        mob_spawn_rect(wd, comps[i], 30, region_rect(140.0f, 120.0f + (float)i * 95.0f, 100.0f, 75.0f), 31u + (uint32_t)i);
        mob_set_faction(wd, comps[i], 1);
    }
    int deep_root = world_cmd_build_hierarchy(wd, 1, comps, 4, 2, 5, 0.50f);
    assert(deep_root >= 0);
    assert(world_cmd_count(wd) == 7); /* 1 General + 2 Regiments + 4 Companies */
    int deep_gen = world_cmd_leader(wd, deep_root);
    assert(deep_gen >= 0);

    /* Verify 5-man Go squad assignment via Swarm.group_id */
    Swarm *ds = world_swarm(wd);
    for (size_t a = 0; a < ds->count; ++a) assert(ds->group_id[a] >= 0);

    /* Issue macro order to General -> 2 hops * 0.50s = 1.0s relay delay */
    world_cmd_issue_order(wd, deep_root, vec2(460.0f, 300.0f), 0.0f, FORM_LINE, 28.0f, 3, 0.85f, DRILL_YIELD);
    for (int i = 0; i < 50; ++i) world_step(wd);
    int pending_at_half = 0;
    for (int n = 0; n < world_cmd_count(wd); ++n) pending_at_half += world_cmd_pending(wd, n);
    assert(pending_at_half == 4); /* still relaying at 0.50s */

    for (int i = 0; i < 65; ++i) world_step(wd);
    uint32_t exec_tot = 0;
    for (int n = 0; n < world_cmd_count(wd); ++n) exec_tot += world_cmd_orders_executed(wd, n);
    assert(exec_tot == 4u); /* all 4 companies executed by 1.15s */

    /* Snipe General in deep army -> intermediate officers + Go squads absorb shock */
    ds->state[(size_t)deep_gen] = AGENT_DEAD;
    world_step(wd);
    float deep_panic = world_mean_panic(wd);
    printf("  OK Hierarchy trade-off: flat_panic=%.3f (0.0s lag) vs deep_panic=%.3f (1.0s lag, 7 nodes, 5-man Go)\n",
           flat_panic, deep_panic);
    assert(flat_panic > 0.35f);
    assert(deep_panic < flat_panic * 0.25f);
    world_destroy(wd);
}

static void check_wego_queue(void) {
    World *w = world_create(160, 32);
    assert(w != NULL);
    world_seed(w, 41u);
    world_enable_combat(w, 1);
    world_set_evac_physics(w, 1, 2, 18.0f);

    MobId b = mob_create(w, test_infantry());
    MobId r = mob_create(w, test_infantry());
    mob_spawn_rect(w, b, 30, region_rect(140.0f, 220.0f, 80.0f, 160.0f), 41u);
    mob_spawn_rect(w, r, 30, region_rect(580.0f, 220.0f, 80.0f, 160.0f), 42u);
    mob_set_faction(w, b, 1);
    mob_set_faction(w, r, 2);

    world_wego_set_phase(w, WEGO_PLAN_BLUE, 1, 0);
    WegoOrder ob = {1, 1, CMD_NONE, b, vec2(320.0f, 300.0f), 0.0f, FORM_SQUARE, 0.0f, 2, 0.85f, DRILL_BRACE, 0.0f, 0, 0, MOB_NONE};
    WegoOrder ob2 = {1, 1, CMD_NONE, b, vec2(350.0f, 300.0f), 0.0f, FORM_LINE, 10.0f, 3, 0.85f, DRILL_YIELD, 0.5f, 0, 0, MOB_NONE};
    WegoOrder or1 = {1, 2, CMD_NONE, r, vec2(450.0f, 300.0f), 3.14159265f, FORM_WEDGE, 0.0f, 0, 0.85f, DRILL_PUSH, 0.0f, 0, 0, MOB_NONE};
    world_wego_queue_order(w, &ob);
    world_wego_queue_order(w, &ob2); /* replaces ob in-place for same mob */
    world_wego_queue_order(w, &or1);
    assert(world_wego_order_count(w) == 2);

    world_wego_commit(w);
    world_wego_set_phase(w, WEGO_RESOLVE, 1, 100);
    /* Red executes immediately (0.0s delay), Blue executes after 0.5s delay */
    for (int s = 0; s < 10; ++s) world_step(w);
    assert(mob_doctrine(w, r) == DRILL_PUSH);
    assert(mob_doctrine(w, b) == DRILL_NONE); /* still waiting on 0.5s delay */
    for (int s = 0; s < 55; ++s) world_step(w);
    assert(mob_doctrine(w, b) == DRILL_YIELD);
    /* Unfulfilled orders (>2.0m away) persist into next PHASE_PLAN with persisted=1 */
    world_wego_retain_unfulfilled(w, 2.0f);
    assert(world_wego_order_count(w) >= 1);
    WegoOrder po;
    assert(world_wego_order_info(w, 0, &po) && po.persisted == 1 && po.delay_s == 0.0f);
    float v_eff = 0.0f;
    float reach_px = mob_estimate_turn_reach_px(w, b, CMD_NONE, FORM_LINE, DRILL_PUSH, 0.0f, &v_eff);
    assert(reach_px > 10.0f && v_eff > 1.0f);
    assert(world_nan_events(w) == 0);
    printf("  OK WEGO simultaneous commit: replacement=1, immediate_red=PUSH, delayed_blue(+0.5s)=YIELD, persist=1, reach=%.1fpx\n", reach_px);
    world_destroy(w);
}

static uint64_t run_ai_vs_ai(uint32_t seed, int *out_blue, int *out_red) {
    World *w = world_create(320, 32);
    assert(w != NULL);
    world_seed(w, seed);
    world_enable_combat(w, 1);
    world_set_evac_physics(w, 1, 2, 18.0f);

    /* Blue (Tactician): 60 Inf + 30 Cav + 30 Archers */
    MobId bi = mob_create(w, test_infantry());
    MobId bc = mob_create(w, test_infantry());
    MobId ba = mob_create(w, test_infantry());
    mob_spawn_rect(w, bi, 60, region_rect(140.0f, 220.0f, 90.0f, 160.0f), seed + 1u);
    mob_spawn_rect(w, bc, 30, region_rect(140.0f, 430.0f, 80.0f, 90.0f),  seed + 2u);
    mob_spawn_rect(w, ba, 30, region_rect(110.0f,  90.0f, 80.0f, 90.0f),  seed + 3u);
    mob_set_faction(w, bi, 1); mob_set_unit_type(w, bi, UNIT_INFANTRY);
    mob_set_faction(w, bc, 1); mob_set_unit_type(w, bc, UNIT_CAVALRY);
    mob_set_faction(w, ba, 1); mob_set_unit_type(w, ba, UNIT_ARCHER);

    /* Red (Aggressive): 60 Inf + 30 Cav + 30 Archers */
    MobId ri = mob_create(w, test_infantry());
    MobId rc = mob_create(w, test_infantry());
    MobId ra = mob_create(w, test_infantry());
    mob_spawn_rect(w, ri, 60, region_rect(570.0f, 220.0f, 90.0f, 160.0f), seed + 11u);
    mob_spawn_rect(w, rc, 30, region_rect(570.0f,  90.0f, 80.0f, 90.0f),  seed + 12u);
    mob_spawn_rect(w, ra, 30, region_rect(610.0f, 430.0f, 80.0f, 90.0f),  seed + 13u);
    mob_set_faction(w, ri, 2); mob_set_unit_type(w, ri, UNIT_INFANTRY);
    mob_set_faction(w, rc, 2); mob_set_unit_type(w, rc, UNIT_CAVALRY);
    mob_set_faction(w, ra, 2); mob_set_unit_type(w, ra, UNIT_ARCHER);

    /* 3 Simultaneous WEGO turns: Blue Tactician vs Red Aggressive (0.35 randomness) */
    for (int turn = 1; turn <= 3; ++turn) {
        world_wego_clear_orders(w, 0);
        world_wego_ai_plan(w, 1, GEN_TACTICIAN,  0.35f);
        world_wego_ai_plan(w, 2, GEN_AGGRESSIVE, 0.35f);
        assert(world_wego_order_count(w) >= 4);
        world_wego_commit(w);
        for (int s = 0; s < 300; ++s) world_step(w);
    }

    assert(world_nan_events(w) == 0);
    assert(world_wall_crossings(w) == 0);
    int b_act = 0, b_rt = 0, b_dead = 0, r_act = 0, r_rt = 0, r_dead = 0;
    world_faction_stats(w, 1, &b_act, &b_rt, &b_dead);
    world_faction_stats(w, 2, &r_act, &r_rt, &r_dead);
    *out_blue = b_act;
    *out_red = r_act;
    uint64_t h = world_state_hash(w);
    world_destroy(w);
    return h;
}

static void check_ai_general(void) {
    /* 1. Verify reactive rule: infantry forms anti-cavalry square when cavalry closes within 8 m */
    World *w = world_create(128, 32);
    assert(w != NULL);
    world_seed(w, 55u);
    world_enable_combat(w, 1);
    world_set_evac_physics(w, 1, 2, 18.0f);
    MobId inf = mob_create(w, test_infantry());
    MobId cav = mob_create(w, test_infantry());
    mob_spawn_rect(w, inf, 40, region_rect(300.0f, 250.0f, 60.0f, 100.0f), 55u);
    mob_spawn_rect(w, cav, 25, region_rect(410.0f, 250.0f, 60.0f, 100.0f), 56u);
    mob_set_faction(w, inf, 1); mob_set_unit_type(w, inf, UNIT_INFANTRY);
    mob_set_faction(w, cav, 2); mob_set_unit_type(w, cav, UNIT_CAVALRY);
    world_wego_ai_plan(w, 1, GEN_DEFENSIVE, 0.0f);
    WegoOrder o;
    assert(world_wego_order_count(w) == 1);
    assert(world_wego_order_info(w, 0, &o));
    assert(o.shape == FORM_SQUARE && o.doctrine == DRILL_BRACE);
    world_destroy(w);

    /* 2. Verify AI vs AI (Tactician vs Aggressive) with randomness=0.35 is bit-for-bit deterministic */
    int b1 = 0, r1 = 0, b2 = 0, r2 = 0;
    uint64_t h1 = run_ai_vs_ai(77u, &b1, &r1);
    uint64_t h2 = run_ai_vs_ai(77u, &b2, &r2);
    assert(h1 == h2 && b1 == b2 && r1 == r2);
    printf("  OK AI General: anti-cav SQUARE+BRACE verified; AI-vs-AI (Tactician %d vs Aggressive %d) hash=%llu\n",
           b1, r1, (unsigned long long)h1);
}

static void check_general_genome(void) {
    GeneralGenome tac = ai_general_preset(GEN_TACTICIAN);
    GeneralGenome agg = ai_general_preset(GEN_AGGRESSIVE);
    GeneralGenome def = ai_general_preset(GEN_DEFENSIVE);

    assert(agg.w_agg > tac.w_agg && tac.w_agg > def.w_agg);
    assert(def.w_def > tac.w_def && tac.w_def > agg.w_def);
    assert(tac.w_tac > def.w_tac && def.w_tac > agg.w_tac);
    assert(agg.cmd_group_by == 1 && agg.cmd_hop_delay_s < def.cmd_hop_delay_s);
    assert(def.cmd_squad_size == 5 && def.cmd_group_by > 1);

    /* Bounds clamping verification */
    GeneralGenome bad;
    memset(&bad, 0, sizeof(bad));
    bad.w_agg = 9.0f;
    bad.w_def = -1.0f;
    bad.randomness = 2.0f;
    bad.wing_asymmetry = -5.0f;
    bad.reserve_frac = 0.99f;
    bad.crest_affinity = 5.0f;
    bad.inf_frontage_m = 100.0f;
    bad.inf_ranks = 99;
    bad.elastic_flex_m = -2.0f;
    bad.brace_bias = 4.0f;
    bad.rotate_stamina_thresh = 0.10f;
    bad.cav_delay_prob = 3.0f;
    bad.cav_delay_s = 12.0f;
    bad.cleanup_broken_frac = 0.90f;
    bad.king_guard_radius_m = 1.0f;
    bad.retreat_panic_thresh = 0.05f;
    bad.archer_standoff_m = 50.0f;
    bad.kite_dist_m = 2.0f;
    bad.split_flank_thresh = 2.0f;
    bad.merge_depleted_frac = 0.90f;
    bad.cmd_squad_size = 1;
    bad.cmd_group_by = 99;
    bad.cmd_hop_delay_s = 5.0f;
    ai_general_clamp_genome(&bad);
    assert(fabsf(bad.w_agg - 2.00f) < 1e-5f);
    assert(fabsf(bad.w_def - 0.40f) < 1e-5f);
    assert(fabsf(bad.randomness - 0.60f) < 1e-5f);
    assert(fabsf(bad.wing_asymmetry - (-1.00f)) < 1e-5f);
    assert(fabsf(bad.reserve_frac - 0.45f) < 1e-5f);
    assert(fabsf(bad.crest_affinity - 2.00f) < 1e-5f);
    assert(fabsf(bad.inf_frontage_m - 18.0f) < 1e-5f);
    assert(bad.inf_ranks == 6);
    assert(fabsf(bad.elastic_flex_m - 0.0f) < 1e-5f);
    assert(fabsf(bad.brace_bias - 1.00f) < 1e-5f);
    assert(fabsf(bad.rotate_stamina_thresh - 0.50f) < 1e-5f);
    assert(fabsf(bad.cav_delay_prob - 1.00f) < 1e-5f);
    assert(fabsf(bad.cav_delay_s - 3.0f) < 1e-5f);
    assert(fabsf(bad.cleanup_broken_frac - 0.50f) < 1e-5f);
    assert(fabsf(bad.king_guard_radius_m - 4.0f) < 1e-5f);
    assert(fabsf(bad.retreat_panic_thresh - 0.25f) < 1e-5f);
    assert(fabsf(bad.archer_standoff_m - 24.0f) < 1e-5f);
    assert(fabsf(bad.kite_dist_m - 8.0f) < 1e-5f);
    assert(fabsf(bad.split_flank_thresh - 1.00f) < 1e-5f);
    assert(fabsf(bad.merge_depleted_frac - 0.50f) < 1e-5f);
    assert(bad.cmd_squad_size == 5);
    assert(bad.cmd_group_by == 6);
    assert(fabsf(bad.cmd_hop_delay_s - 1.20f) < 1e-5f);

    /* Genome knobs alter orders: Aggressive 5-rank PUSH vs Defensive high-brace BRACE */
    World *w = world_create(160, 32);
    assert(w != NULL);
    world_seed(w, 61u);
    world_enable_combat(w, 1);
    world_set_evac_physics(w, 1, 2, 18.0f);
    MobId b = mob_create(w, test_infantry());
    MobId r = mob_create(w, test_infantry());
    mob_spawn_rect(w, b, 50, region_rect(250.0f, 240.0f, 60.0f, 120.0f), 61u);
    mob_spawn_rect(w, r, 40, region_rect(420.0f, 240.0f, 60.0f, 120.0f), 62u);
    mob_set_faction(w, b, 1); mob_set_unit_type(w, b, UNIT_INFANTRY);
    mob_set_faction(w, r, 2); mob_set_unit_type(w, r, UNIT_INFANTRY);
    mob_set_doctrine(w, r, DRILL_PUSH);

    GeneralGenome g_agg = ai_general_preset(GEN_AGGRESSIVE);
    g_agg.inf_ranks = 5;
    g_agg.randomness = 0.0f;
    world_wego_clear_orders(w, 0);
    world_wego_ai_plan_genome(w, 1, &g_agg, 0.0f);
    WegoOrder oa;
    assert(world_wego_order_count(w) == 1 && world_wego_order_info(w, 0, &oa));
    assert(oa.doctrine == DRILL_PUSH && oa.target_ranks == 5);

    GeneralGenome g_def = ai_general_preset(GEN_DEFENSIVE);
    g_def.w_def = 1.90f;
    g_def.w_agg = 0.45f;
    g_def.brace_bias = 0.95f;
    g_def.inf_ranks = 3;
    g_def.randomness = 0.0f;
    world_wego_clear_orders(w, 0);
    world_wego_ai_plan_genome(w, 1, &g_def, 0.0f);
    WegoOrder od;
    assert(world_wego_order_count(w) == 1 && world_wego_order_info(w, 0, &od));
    assert(od.doctrine == DRILL_BRACE && od.target_ranks == 3);
    world_destroy(w);
    printf("  OK GeneralGenome: presets, bounds clamping & genome-driven orders verified\n");
}

static void check_wego_deploy_and_hierarchy(void) {
    World *w = world_create(400, 32);
    assert(w != NULL);
    world_seed(w, 91u);
    world_enable_combat(w, 1);
    world_set_evac_physics(w, 1, 2, 14.0f);
    world_enable_terrain(w, 1, 0.72f, 0.90f);

    /* Add a North-West archer ridge (z = 2.5m around x=240, y=115) */
    int fw = world_flow_width();
    int fh = world_flow_height();
    for (int cy = 0; cy < fh; ++cy) {
        for (int cx = 0; cx < fw; ++cx) {
            float x = ((float)cx + 0.5f) * 8.0f;
            float y = ((float)cy + 0.5f) * 8.0f;
            float dx = (x - 240.0f) / 90.0f;
            float dy = (y - 115.0f) / 60.0f;
            world_set_height(w, cx, cy, 2.5f * expf(-(dx * dx + dy * dy)));
        }
    }

    MobId b_main = mob_create(w, test_infantry());
    MobId b_res  = mob_create(w, test_infantry());
    MobId b_arc  = mob_create(w, test_infantry());
    MobId b_cav  = mob_create(w, test_infantry());
    mob_spawn_rect(w, b_main, 60, region_rect(120.0f, 200.0f, 90.0f, 160.0f), 91u);
    mob_spawn_rect(w, b_res,  32, region_rect(90.0f,  240.0f, 60.0f, 100.0f), 92u);
    mob_spawn_rect(w, b_arc,  24, region_rect(110.0f, 380.0f, 60.0f,  80.0f), 93u);
    mob_spawn_rect(w, b_cav,  24, region_rect(130.0f, 280.0f, 70.0f,  80.0f), 94u);
    mob_set_faction(w, b_main, 1); mob_set_unit_type(w, b_main, UNIT_INFANTRY);
    mob_set_faction(w, b_res,  1); mob_set_unit_type(w, b_res,  UNIT_INFANTRY);
    mob_set_faction(w, b_arc,  1); mob_set_unit_type(w, b_arc,  UNIT_ARCHER);
    mob_set_faction(w, b_cav,  1); mob_set_unit_type(w, b_cav,  UNIT_CAVALRY);

    MobId r_main = mob_create(w, test_infantry());
    mob_spawn_rect(w, r_main, 60, region_rect(540.0f, 220.0f, 80.0f, 160.0f), 95u);
    mob_set_faction(w, r_main, 2); mob_set_unit_type(w, r_main, UNIT_INFANTRY);

    /* 1. Manual WEGO_DEPLOY repositioning & clean slot snapping */
    world_wego_set_phase(w, WEGO_DEPLOY, 0, 0);
    mob_deploy_formation(w, b_main, vec2(260.0f, 310.0f), 0.0f, FORM_LINE, 12.0f, 4, 0.80f);
    Swarm *s = world_swarm(w);
    float mx = 0.0f, my = 0.0f;
    int mn = 0;
    for (size_t a = 0; a < s->count; ++a) {
        if (world_agent_mob(w, a) == b_main) {
            assert(s->vx[a] == 0.0f && s->vy[a] == 0.0f);
            assert(s->form_file[a] >= 0 && s->form_rank[a] >= 0);
            mx += s->x[a]; my += s->y[a]; mn++;
        }
    }
    assert(mn == 60);
    mx /= (float)mn; my /= (float)mn;
    assert(fabsf(my - 310.0f) < 6.0f && mx <= 265.0f && mx >= 210.0f);

    /* 2. AI Deploy with North wing overload + high crest affinity + rear reserve */
    GeneralGenome g_north = ai_general_preset(GEN_DEFENSIVE);
    g_north.wing_asymmetry = -0.85f;
    g_north.reserve_frac = 0.30f;
    g_north.crest_affinity = 1.80f;
    g_north.cmd_group_by = 2;
    g_north.cmd_squad_size = 5;
    g_north.cmd_hop_delay_s = 0.55f;
    world_wego_ai_deploy_genome(w, 1, &g_north);

    assert(mob_tactical_ai(w, b_res) == AI_RESERVE);
    float arc_x = 0.0f, arc_y = 0.0f, cav_y_north = 0.0f;
    int an = 0, cn = 0;
    for (size_t a = 0; a < s->count; ++a) {
        if (world_agent_mob(w, a) == b_arc) { arc_x += s->x[a]; arc_y += s->y[a]; an++; }
        if (world_agent_mob(w, a) == b_cav) { cav_y_north += s->y[a]; cn++; }
    }
    arc_x /= (float)an; arc_y /= (float)an; cav_y_north /= (float)cn;
    float arc_z = 0.0f;
    world_sample_terrain(w, arc_x, arc_y, &arc_z, NULL, NULL);
    assert(arc_z > 1.2f);          /* archers claimed elevated ridge */
    assert(cav_y_north < 250.0f);  /* negative wing_asymmetry placed cavalry North */
    assert(world_cmd_faction_count(w, 1) == 7); /* 1 Army + 2 Regiments + 4 Companies */
    int deep_leaf = world_cmd_find_mob(w, b_main);
    assert(deep_leaf != CMD_NONE);
    float deep_delay = world_cmd_node_relay_delay(w, deep_leaf);
    assert(fabsf(deep_delay - 1.10f) < 0.02f); /* 2 hops * 0.55s */

    /* 3. Switch to Aggressive flat hierarchy + South overload -> fewer nodes, lower relay delay */
    GeneralGenome g_south = ai_general_preset(GEN_AGGRESSIVE);
    g_south.wing_asymmetry = 0.85f;
    g_south.reserve_frac = 0.0f;
    g_south.cmd_group_by = 1;
    g_south.cmd_squad_size = 20;
    g_south.cmd_hop_delay_s = 0.22f;
    world_wego_ai_deploy_genome(w, 1, &g_south);

    assert(mob_tactical_ai(w, b_res) == AI_HOLD_COUNTER);
    float cav_y_south = 0.0f;
    cn = 0;
    for (size_t a = 0; a < s->count; ++a) {
        if (world_agent_mob(w, a) == b_cav) { cav_y_south += s->y[a]; cn++; }
    }
    cav_y_south /= (float)cn;
    assert(cav_y_south > 350.0f); /* positive wing_asymmetry placed cavalry South */
    assert(world_cmd_faction_count(w, 1) == 5); /* 1 Army + 4 Companies (flat 2-tier) */
    int flat_leaf = world_cmd_find_mob(w, b_main);
    assert(flat_leaf != CMD_NONE);
    float flat_delay = world_cmd_node_relay_delay(w, flat_leaf);
    assert(fabsf(flat_delay - 0.22f) < 0.02f); /* 1 hop * 0.22s */

    /* 4. Start Turn 1: AI plan routes orders through built cmd_node with hierarchy relay delay */
    world_wego_set_phase(w, WEGO_PLAN_BLUE, 1, 0);
    world_wego_clear_orders(w, 0);
    world_wego_ai_plan_genome(w, 1, &g_south, 0.0f);
    assert(world_wego_order_count(w) == 4);
    WegoOrder o0;
    assert(world_wego_order_info(w, 0, &o0));
    assert(o0.cmd_node != CMD_NONE && o0.delay_s >= 0.21f);
    world_wego_commit(w);
    world_wego_set_phase(w, WEGO_RESOLVE, 1, 60);
    for (int st = 0; st < 60; ++st) world_step(w);
    assert(world_nan_events(w) == 0);
    assert(world_wall_crossings(w) == 0);
    assert(world_cmd_orders_executed(w, flat_leaf) >= 1u);

    printf("  OK WEGO_DEPLOY & Hierarchy: ridge_z=%.2fm, cav_y(N=%.0f -> S=%.0f), deep(7 nodes, %.2fs) vs flat(5 nodes, %.2fs)\n",
           arc_z, cav_y_north, cav_y_south, deep_delay, flat_delay);
    world_destroy(w);
}

static void check_king_surrender(void) {
    /* A) Stray arrows cannot kill or capture a King from afar */
    World *wa = world_create(128, 32);
    assert(wa != NULL);
    world_seed(wa, 101u);
    world_enable_combat(wa, 1);
    world_set_evac_physics(wa, 1, 2, 14.0f);

    MobId km = mob_create(wa, test_infantry());
    world_place_in_mob(wa, km, 4.2f, 200.0f, 300.0f);
    mob_set_faction(wa, km, 1);
    world_set_agent_role(wa, 0, ROLE_KING, 550.0f, 105.0f, 4.2f);
    mob_set_goal(wa, km, vec2(200.0f, 300.0f));

    MobId am = mob_create(wa, test_infantry());
    mob_spawn_rect(wa, am, 30, region_rect(370.0f, 250.0f, 50.0f, 100.0f), 102u);
    mob_set_faction(wa, am, 2);
    mob_set_unit_type(wa, am, UNIT_ARCHER);
    mob_set_formation_auto(wa, am, vec2(390.0f, 300.0f), 3.14159265f, FORM_SKIRMISH, 10.0f, 2, 0.85f);
    mob_set_target_mob(wa, am, km);

    for (int st = 0; st < 600; ++st) world_step(wa);
    Swarm *sa = world_swarm(wa);
    assert(sa->state[0] == AGENT_ACTIVE);
    assert(sa->hp[0] >= 100.0f);
    assert(world_king_capture(wa, 1) < 0.01f);
    world_destroy(wa);

    /* B) Collapsed army: isolated King surrenders rapidly (~1-2s) when enemies reach him, without dying */
    World *wb = world_create(128, 32);
    assert(wb != NULL);
    world_seed(wb, 103u);
    world_enable_combat(wb, 1);
    world_set_evac_physics(wb, 1, 2, 14.0f);

    MobId bkm = mob_create(wb, test_infantry());
    world_place_in_mob(wb, bkm, 4.2f, 220.0f, 300.0f);
    mob_set_faction(wb, bkm, 1);
    world_set_agent_role(wb, 0, ROLE_KING, 550.0f, 105.0f, 4.2f);
    mob_set_goal(wb, bkm, vec2(220.0f, 300.0f));

    MobId r_inf = mob_create(wb, test_infantry());
    mob_spawn_rect(wb, r_inf, 4, region_rect(226.0f, 290.0f, 18.0f, 20.0f), 104u);
    mob_set_faction(wb, r_inf, 2);
    mob_set_unit_type(wb, r_inf, UNIT_INFANTRY);
    mob_set_goal(wb, r_inf, vec2(220.0f, 300.0f));

    int cap_step = -1;
    for (int st = 1; st <= 300; ++st) {
        world_step(wb);
        assert(world_swarm(wb)->state[0] != AGENT_DEAD);
        if (world_king_captured(wb, 1)) {
            cap_step = st;
            break;
        }
    }
    assert(world_king_isolated(wb, 1) == 1);
    assert(cap_step > 0 && cap_step <= 220); /* surrenders within ~2.2s */
    assert(world_nan_events(wb) == 0);
    world_destroy(wb);
    printf("  OK King Surrender: ranged snipe blocked (kcap=0.00), collapsed isolated King surrendered in %.2fs\n",
           cap_step * 0.01f);
}

static void check_target_fleeing_soldiers(void) {
    World *w = world_create(160, 32);
    assert(w != NULL);
    world_seed(w, 111u);
    world_enable_combat(w, 1);
    world_set_evac_physics(w, 1, 2, 14.0f);

    MobId b_arc = mob_create(w, test_infantry());
    mob_spawn_rect(w, b_arc, 24, region_rect(180.0f, 250.0f, 40.0f, 100.0f), 111u);
    mob_set_faction(w, b_arc, 1);
    mob_set_unit_type(w, b_arc, UNIT_ARCHER);
    mob_set_formation_auto(w, b_arc, vec2(200.0f, 300.0f), 0.0f, FORM_SKIRMISH, 10.0f, 2, 0.85f);

    MobId r_flee = mob_create(w, test_infantry());
    mob_spawn_rect(w, r_flee, 25, region_rect(350.0f, 260.0f, 50.0f, 80.0f), 112u);
    mob_set_faction(w, r_flee, 2);
    mob_set_unit_type(w, r_flee, UNIT_INFANTRY);
    mob_set_retreat(w, r_flee, vec2(740.0f, 300.0f));

    /* Force Red unit into AGENT_ROUTING */
    Swarm *s = world_swarm(w);
    for (size_t a = 0; a < s->count; ++a) {
        if (world_agent_mob(w, a) == r_flee) {
            s->state[a] = AGENT_ROUTING;
            s->panic[a] = 1.0f;
            s->hp[a] = 35.0f;
        }
    }

    /* Explicitly target fleeing Red mob via WEGO order */
    world_wego_set_phase(w, WEGO_PLAN_BLUE, 1, 0);
    WegoOrder o;
    memset(&o, 0, sizeof(o));
    o.active = 1;
    o.faction = 1;
    o.cmd_node = CMD_NONE;
    o.mob_id = b_arc;
    o.anchor = vec2(200.0f, 300.0f);
    o.facing_rad = 0.0f;
    o.shape = FORM_SKIRMISH;
    o.frontage_m = 10.0f;
    o.target_ranks = 2;
    o.spacing_m = 0.85f;
    o.doctrine = DRILL_SKIRMISH;
    o.has_target_mob = 1;
    o.target_mob = r_flee;
    world_wego_queue_order(w, &o);
    world_wego_commit(w);
    assert(mob_target_mob(w, b_arc) == r_flee);

    for (int st = 0; st < 250; ++st) world_step(w);
    int r_act = 0, r_rt = 0, r_dead = 0;
    world_faction_stats(w, 2, &r_act, &r_rt, &r_dead);
    assert(r_dead > 0);
    assert(world_nan_events(w) == 0);
    printf("  OK Target Fleeing: archers explicitly engaged routing Red mob (%d fallen)\n", r_dead);
    world_destroy(w);
}

static int run_king_pin_bench(float kx, float ky, int *out_pinned) {
    World *w = world_create(128, 32);
    assert(w != NULL);
    world_seed(w, 121u);
    world_enable_combat(w, 1);
    world_set_evac_physics(w, 1, 2, 14.0f);

    /* Blue army fighting far away so army is NOT collapsed (>15% active), plus King + 2 enemies */
    MobId b_line = mob_create(w, test_infantry());
    mob_spawn_rect(w, b_line, 40, region_rect(420.0f, 260.0f, 60.0f, 80.0f), 121u);
    mob_set_faction(w, b_line, 1); mob_set_unit_type(w, b_line, UNIT_INFANTRY);
    mob_set_formation_auto(w, b_line, vec2(450.0f, 300.0f), 0.0f, FORM_LINE, 10.0f, 4, 0.80f);

    MobId bkm = mob_create(w, test_infantry());
    world_place_in_mob(w, bkm, 4.2f, kx, ky);
    int ka = world_king_agent(w, 1);
    (void)ka;
    Swarm *s = world_swarm(w);
    size_t kidx = s->count - 1;
    mob_set_faction(w, bkm, 1);
    world_set_agent_role(w, kidx, ROLE_KING, 550.0f, 105.0f, 4.2f);
    mob_set_goal(w, bkm, vec2(kx, ky));

    MobId r_atk = mob_create(w, test_infantry());
    mob_spawn_rect(w, r_atk, 3, region_rect(kx + 10.0f, ky + 4.0f, 14.0f, 14.0f), 122u);
    mob_set_faction(w, r_atk, 2); mob_set_unit_type(w, r_atk, UNIT_INFANTRY);
    mob_set_goal(w, r_atk, vec2(kx, ky));

    int cap_step = 999;
    for (int st = 1; st <= 500; ++st) {
        world_step(w);
        if (world_king_captured(w, 1)) {
            cap_step = st;
            break;
        }
    }
    if (out_pinned) *out_pinned = world_king_pinned(w, 1);
    world_destroy(w);
    return cap_step;
}

static void check_bounds_and_corner_pinning(void) {
    /* 1. Footprint-aware clamp keeps wide formation strictly inside map bounds */
    World *w = world_create(256, 32);
    assert(w != NULL);
    world_seed(w, 131u);
    world_enable_combat(w, 1);
    world_set_panic_contagion(w, 1);
    world_set_evac_physics(w, 1, 2, 12.0f);

    MobId inf = mob_create(w, test_infantry());
    mob_spawn_rect(w, inf, 80, region_rect(100.0f, 200.0f, 80.0f, 120.0f), 131u);
    mob_set_faction(w, inf, 1); mob_set_unit_type(w, inf, UNIT_INFANTRY);

    Vec2 clamped = world_clamp_formation_anchor(w, inf, vec2(5.0f, 5.0f), 0.0f, FORM_LINE, 18.0f, 4, 0.80f, 4.5f);
    mob_deploy_formation(w, inf, clamped, 0.0f, FORM_LINE, 18.0f, 4, 0.80f);
    Swarm *s = world_swarm(w);
    float min_x = 1e9f, max_x = -1e9f, min_y = 1e9f, max_y = -1e9f;
    for (size_t a = 0; a < s->count; ++a) {
        if (s->x[a] < min_x) min_x = s->x[a];
        if (s->x[a] > max_x) max_x = s->x[a];
        if (s->y[a] < min_y) min_y = s->y[a];
        if (s->y[a] > max_y) max_y = s->y[a];
    }
    assert(min_x >= 45.0f && max_x <= (float)WIN_WIDTH - 45.0f);
    assert(min_y >= 45.0f && max_y <= (float)WIN_HEIGHT - 45.0f);

    /* 2. AI King positioning stays behind battle line and >= 9m from borders (not corner) */
    mob_deploy_formation(w, inf, vec2(440.0f, 320.0f), 0.0f, FORM_LINE, 18.0f, 4, 0.80f);
    MobId bkm = mob_create(w, test_infantry());
    world_place_in_mob(w, bkm, 3.6f, 25.0f, 25.0f); /* deliberately start in top-left corner (> 22m from inf) */
    size_t kidx = s->count - 1;
    mob_set_faction(w, bkm, 1);
    world_set_agent_role(w, kidx, ROLE_KING, 550.0f, 105.0f, 3.6f);
    MobId r_inf = mob_create(w, test_infantry());
    mob_spawn_rect(w, r_inf, 60, region_rect(580.0f, 240.0f, 80.0f, 120.0f), 132u);
    mob_set_faction(w, r_inf, 2); mob_set_unit_type(w, r_inf, UNIT_INFANTRY);

    /* Before AI moves him, corner King is >22m from battle line -> abandoned=1 */
    for (int st = 0; st < 20; ++st) world_step(w);
    assert(world_king_abandoned(w, 1) == 1);

    /* AI deploy repositions King rear-center >= 9m from borders and restores command presence */
    world_wego_ai_deploy(w, 1, GEN_TACTICIAN);
    assert(s->x[kidx] >= 90.0f && s->x[kidx] <= (float)WIN_WIDTH - 90.0f);
    assert(s->y[kidx] >= 90.0f && s->y[kidx] <= (float)WIN_HEIGHT - 90.0f);
    for (int st = 0; st < 20; ++st) world_step(w);
    assert(world_king_abandoned(w, 1) == 0);
    world_destroy(w);

    /* 3. Corner-pinned King (within 4m of two edges) surrenders much faster than open-field King */
    int pin_open = 0, pin_corner = 0;
    int t_open   = run_king_pin_bench(240.0f, 300.0f, &pin_open);
    int t_corner = run_king_pin_bench(24.0f,   24.0f, &pin_corner);
    assert(pin_open == 0 && pin_corner == 2);
    assert(t_corner < t_open);
    printf("  OK Bounds & Corner Pinning: clamp_y=[%.0f..%.0f], open_cap=%.2fs vs corner_cap=%.2fs (pin=%d)\n",
           min_y, max_y, t_open * 0.01f, t_corner * 0.01f, pin_corner);
}

static void check_phase3a_deploy_and_timeout(void) {
    World *w = world_create(320, 32);
    assert(w != NULL);
    world_seed(w, 141u);
    world_enable_combat(w, 1);
    world_set_evac_physics(w, 1, 2, 10.0f);
    world_enable_terrain(w, 1, 0.72f, 0.90f);

    /* Central stone bastion wall (x=380..420, y=150..450) */
    world_add_wall(w, 380.0f, 150.0f, 420.0f, 150.0f);
    world_add_wall(w, 420.0f, 150.0f, 420.0f, 450.0f);
    world_add_wall(w, 420.0f, 450.0f, 380.0f, 450.0f);
    world_add_wall(w, 380.0f, 450.0f, 380.0f, 150.0f);

    /* Custom asymmetric deployment rectangles (intentionally overlapping wall margin on test edge) */
    Region b_zone = region_rect(60.0f, 70.0f, 280.0f, 460.0f);  /* x=[60..340], y=[70..530] */
    Region r_zone = region_rect(460.0f, 70.0f, 280.0f, 460.0f); /* x=[460..740], y=[70..530] */
    world_set_deploy_zone(w, 1, b_zone);
    world_set_deploy_zone(w, 2, r_zone);
    world_set_faction_role(w, 1, FACTION_ROLE_ATTACKER);
    world_set_faction_role(w, 2, FACTION_ROLE_DEFENDER);
    world_set_timeout_winner(w, 2);
    assert(world_faction_role(w, 1) == FACTION_ROLE_ATTACKER);
    assert(world_faction_role(w, 2) == FACTION_ROLE_DEFENDER);
    assert(world_timeout_winner(w) == 2);

    MobId b_inf = mob_create(w, test_infantry());
    MobId b_cav = mob_create(w, test_infantry());
    MobId r_inf = mob_create(w, test_infantry());
    mob_spawn_rect(w, b_inf, 64, region_rect(100.0f, 180.0f, 140.0f, 200.0f), 141u);
    mob_spawn_rect(w, b_cav, 24, region_rect(100.0f, 400.0f, 120.0f, 90.0f),  142u);
    mob_spawn_rect(w, r_inf, 48, region_rect(500.0f, 200.0f, 140.0f, 200.0f), 143u);
    mob_set_faction(w, b_inf, 1); mob_set_unit_type(w, b_inf, UNIT_INFANTRY);
    mob_set_faction(w, b_cav, 1); mob_set_unit_type(w, b_cav, UNIT_CAVALRY);
    mob_set_faction(w, r_inf, 2); mob_set_unit_type(w, r_inf, UNIT_INFANTRY);

    /* 1. Footprint + wall clamping keeps formation strictly inside custom deployment rect & clear of wall */
    Region wall_overlap_rect = region_rect(300.0f, 100.0f, 140.0f, 400.0f); /* straddles x=380..420 wall */
    Vec2 cl = world_clamp_formation_anchor_rect(w, b_inf, vec2(400.0f, 300.0f), 0.0f,
                                                FORM_LINE, 16.0f, 4, 0.80f, wall_overlap_rect, 2.5f, 1.5f);
    mob_deploy_formation(w, b_inf, cl, 0.0f, FORM_LINE, 16.0f, 4, 0.80f);
    Swarm *s = world_swarm(w);
    for (size_t a = 0; a < s->count; ++a) {
        if (world_agent_mob(w, a) == b_inf) {
            assert(!world_point_near_wall(w, s->x[a], s->y[a], s->r[a] + 1.0f));
        }
    }

    /* 2. AI deploy respects custom per-faction deployment rects with zero wall clips or crossings */
    world_wego_set_phase(w, WEGO_DEPLOY, 0, 0);
    world_wego_ai_deploy(w, 1, GEN_AGGRESSIVE);
    world_wego_ai_deploy(w, 2, GEN_DEFENSIVE);
    for (size_t a = 0; a < s->count; ++a) {
        Region z;
        world_deploy_zone(w, s->faction[a], &z);
        assert(s->x[a] >= z.x - 1.0f && s->x[a] <= z.x + z.w + 1.0f);
        assert(s->y[a] >= z.y - 1.0f && s->y[a] <= z.y + z.h + 1.0f);
        assert(!world_point_near_wall(w, s->x[a], s->y[a], s->r[a] + 1.0f));
    }
    for (int st = 0; st < 60; ++st) world_step(w);
    assert(world_wall_crossings(w) == 0);
    assert(world_nan_events(w) == 0);

    /* 3. Timeout winner rule: Defender wins on timeout, Draw on symmetric, Wipe overrides timeout */
    int out_code = OUTCOME_ONGOING;
    assert(world_battle_winner(w, 0, &out_code) == 0 && out_code == OUTCOME_ONGOING);
    assert(world_battle_winner(w, 1, &out_code) == 2 && out_code == OUTCOME_TIMEOUT_DEFENDER);
    world_set_timeout_winner(w, 0);
    assert(world_battle_winner(w, 1, &out_code) == 0 && out_code == OUTCOME_TIMEOUT_DRAW);
    world_set_timeout_winner(w, 2);
    for (size_t a = 0; a < s->count; ++a) {
        if (s->faction[a] == 2) s->state[a] = AGENT_DEAD;
    }
    assert(world_battle_winner(w, 1, &out_code) == 1 && out_code == OUTCOME_ARMY_WIPE);

    printf("  OK Phase 3A Deploy Rects, Wall Clamping & Timeout Winner: all assertions passed\n");
    world_destroy(w);
}

static void check_phase3b_split_merge(void) {
    World *w = world_create(400, 32);
    assert(w != NULL);
    world_seed(w, 151u);
    world_enable_combat(w, 1);
    world_set_evac_physics(w, 1, 2, 12.0f);

    MobId b_inf = mob_create(w, test_infantry());
    MobId b_sml = mob_create(w, test_infantry());
    MobId b_arc = mob_create(w, test_infantry());
    MobId r_en  = mob_create(w, test_infantry());
    mob_spawn_rect(w, b_inf, 60, region_rect(200.0f, 220.0f, 80.0f, 160.0f), 151u);
    mob_spawn_rect(w, b_sml, 16, region_rect(120.0f, 440.0f, 50.0f,  60.0f), 152u);
    mob_spawn_rect(w, b_arc, 24, region_rect(190.0f, 390.0f, 60.0f,  70.0f), 153u);
    mob_spawn_rect(w, r_en,  40, region_rect(480.0f, 240.0f, 70.0f, 120.0f), 154u);
    mob_set_faction(w, b_inf, 1); mob_set_unit_type(w, b_inf, UNIT_INFANTRY);
    mob_set_faction(w, b_sml, 1); mob_set_unit_type(w, b_sml, UNIT_INFANTRY);
    mob_set_faction(w, b_arc, 1); mob_set_unit_type(w, b_arc, UNIT_ARCHER);
    mob_set_faction(w, r_en,  2); mob_set_unit_type(w, r_en,  UNIT_INFANTRY);
    mob_set_doctrine(w, b_inf, DRILL_BRACE);
    mob_deploy_formation(w, b_inf, vec2(240.0f, 300.0f), 0.0f, FORM_LINE, 14.0f, 4, 0.80f);
    mob_deploy_formation(w, b_sml, vec2(150.0f, 470.0f), 0.0f, FORM_LINE,  6.0f, 3, 0.80f);
    mob_deploy_formation(w, b_arc, vec2(220.0f, 420.0f), 0.0f, FORM_SKIRMISH, 10.0f, 2, 0.80f);
    mob_deploy_formation(w, r_en,  vec2(510.0f, 300.0f), 3.14159265f, FORM_LINE, 12.0f, 4, 0.80f);

    /* Build Blue command hierarchy and queue a pending order on b_inf */
    MobId bmobs[3] = {b_inf, b_sml, b_arc};
    world_cmd_build_hierarchy(w, 1, bmobs, 3, 2, 10, 0.4f);
    int cn_before = world_cmd_faction_count(w, 1);
    world_wego_set_phase(w, WEGO_PLAN_BLUE, 2, 0);
    WegoOrder ord;
    memset(&ord, 0, sizeof(ord));
    ord.active = 1; ord.faction = 1; ord.cmd_node = world_cmd_find_mob(w, b_inf);
    ord.mob_id = b_inf; ord.anchor = vec2(320.0f, 300.0f); ord.shape = FORM_LINE;
    ord.doctrine = DRILL_BRACE; ord.spacing_m = 0.80f;
    world_wego_queue_order(w, &ord);
    assert(world_wego_order_count(w) == 1);

    /* 1. Guardrail: small 16-man mob (< MOB_SPLIT_MIN_ACTIVE=20) cannot split */
    assert(mob_can_split(w, b_sml) == 0);
    assert(mob_split_half(w, b_sml, MOB_SPLIT_MODE_WINGS) == MOB_NONE);

    /* 2. Split 60-man infantry into two 30-man wings; verify doctrine, CommandNode, WegoOrder & cooldown */
    assert(mob_can_split(w, b_inf) == 1);
    MobId b_half = mob_split_half(w, b_inf, MOB_SPLIT_MODE_WINGS);
    assert(b_half != MOB_NONE && mob_alive(w, b_half));
    assert(mob_doctrine(w, b_half) == DRILL_BRACE);
    assert(mob_formation_shape(w, b_inf) == FORM_LINE && mob_formation_shape(w, b_half) == FORM_LINE);
    assert(world_cmd_find_mob(w, b_half) != CMD_NONE);
    assert(world_cmd_faction_count(w, 1) == cn_before + 1);
    assert(world_wego_order_count(w) == 0); /* stale order canceled */

    Swarm *s = world_swarm(w);
    int n_a = 0, n_b = 0;
    for (size_t a = 0; a < s->count; ++a) {
        if (world_agent_mob(w, a) == b_inf  && s->state[a] == AGENT_ACTIVE) n_a++;
        if (world_agent_mob(w, a) == b_half && s->state[a] == AGENT_ACTIVE) n_b++;
    }
    assert(n_a == 30 && n_b == 30);

    /* 3. Cooldown hysteresis: blocked on Turn 2..4, unlocked on Turn 5 */
    assert(mob_reorg_cooldown_turns(w, b_inf) == MOB_REORG_COOLDOWN_TURNS);
    assert(mob_reorg_cooldown_turns(w, b_half) == MOB_REORG_COOLDOWN_TURNS);
    assert(mob_can_split(w, b_inf) == 0 && mob_can_merge(w, b_inf, b_half, 25.0f) == 0);
    world_wego_set_phase(w, WEGO_PLAN_BLUE, 2 + MOB_REORG_COOLDOWN_TURNS, 0);
    assert(mob_reorg_cooldown_turns(w, b_inf) == 0 && mob_reorg_cooldown_turns(w, b_half) == 0);

    /* 4. Merge guardrails: different unit_type blocked; adjacent same-type merges & remaps target_mob */
    assert(mob_can_merge(w, b_inf, b_arc, 40.0f) == 0);
    mob_set_target_mob(w, r_en, b_half);
    WegoOrder rord;
    memset(&rord, 0, sizeof(rord));
    rord.active = 1; rord.faction = 2; rord.cmd_node = CMD_NONE; rord.mob_id = r_en;
    rord.anchor = vec2(240.0f, 300.0f); rord.shape = FORM_LINE; rord.spacing_m = 0.80f;
    rord.has_target_mob = 1; rord.target_mob = b_half;
    world_wego_queue_order(w, &rord);

    assert(mob_can_merge(w, b_inf, b_half, 22.0f) == 1);
    assert(mob_merge_tactical(w, b_inf, b_half, 22.0f) == b_inf);
    assert(!mob_alive(w, b_half));
    assert(world_cmd_find_mob(w, b_half) == CMD_NONE);
    assert(mob_target_mob(w, r_en) == b_inf); /* enemy explicit target remapped */
    WegoOrder rchk;
    assert(world_wego_order_count(w) == 1 && world_wego_order_info(w, 0, &rchk));
    assert(rchk.has_target_mob == 1 && rchk.target_mob == b_inf); /* enemy WegoOrder target remapped */
    int n_merged = 0;
    for (size_t a = 0; a < s->count; ++a) {
        if (world_agent_mob(w, a) == b_inf && s->state[a] == AGENT_ACTIVE) n_merged++;
    }
    assert(n_merged == 60);
    assert(mob_reorg_cooldown_turns(w, b_inf) == MOB_REORG_COOLDOWN_TURNS);
    /* Verify CommandNode slot reuse on subsequent split after cooldown */
    int cmd_slots_before = world_cmd_count(w);
    world_wego_set_phase(w, WEGO_PLAN_BLUE, 2 + 2 * MOB_REORG_COOLDOWN_TURNS, 0);
    MobId b_ech = mob_split_half(w, b_inf, MOB_SPLIT_MODE_ECHELON);
    assert(b_ech != MOB_NONE && mob_alive(w, b_ech));
    assert(world_cmd_find_mob(w, b_ech) != CMD_NONE);
    assert(world_cmd_count(w) == cmd_slots_before);
    world_destroy(w);

    /* 5. AI General genome-driven split (high split_flank_thresh) */
    World *ws = world_create(300, 32);
    assert(ws != NULL);
    world_seed(ws, 161u);
    world_enable_combat(ws, 1);
    world_set_evac_physics(ws, 1, 2, 12.0f);
    MobId s_b = mob_create(ws, test_infantry());
    MobId s_r = mob_create(ws, test_infantry());
    mob_spawn_rect(ws, s_b, 90, region_rect(220.0f, 200.0f, 90.0f, 200.0f), 161u);
    mob_spawn_rect(ws, s_r, 45, region_rect(420.0f, 240.0f, 70.0f, 120.0f), 162u);
    mob_set_faction(ws, s_b, 1); mob_set_unit_type(ws, s_b, UNIT_INFANTRY);
    mob_set_faction(ws, s_r, 2); mob_set_unit_type(ws, s_r, UNIT_INFANTRY);
    mob_deploy_formation(ws, s_b, vec2(260.0f, 300.0f), 0.0f, FORM_LINE, 16.0f, 4, 0.80f);
    mob_deploy_formation(ws, s_r, vec2(450.0f, 300.0f), 3.14159265f, FORM_LINE, 12.0f, 4, 0.80f);
    GeneralGenome g_sp = ai_general_preset(GEN_AGGRESSIVE);
    g_sp.split_flank_thresh = 0.90f;
    g_sp.merge_depleted_frac = 0.0f;
    world_wego_set_phase(ws, WEGO_PLAN_BLUE, 2, 0);
    world_wego_ai_plan_genome(ws, 1, &g_sp, 0.0f);
    assert(world_wego_order_count(ws) == 2); /* split 90-man block into 2 wings & ordered both */
    world_wego_commit(ws);
    for (int st = 0; st < 60; ++st) world_step(ws);
    assert(world_nan_events(ws) == 0 && world_wall_crossings(ws) == 0);
    world_destroy(ws);

    /* 6. AI General genome-driven merge (high merge_depleted_frac) */
    World *wm = world_create(300, 32);
    assert(wm != NULL);
    world_seed(wm, 171u);
    world_enable_combat(wm, 1);
    world_set_evac_physics(wm, 1, 2, 12.0f);
    MobId m_b1 = mob_create(wm, test_infantry());
    MobId m_b2 = mob_create(wm, test_infantry());
    MobId m_r  = mob_create(wm, test_infantry());
    mob_spawn_rect(wm, m_b1, 40, region_rect(220.0f, 220.0f, 70.0f, 80.0f), 171u);
    mob_spawn_rect(wm, m_b2, 40, region_rect(220.0f, 310.0f, 70.0f, 80.0f), 172u);
    mob_spawn_rect(wm, m_r,  50, region_rect(460.0f, 240.0f, 70.0f, 120.0f), 173u);
    mob_set_faction(wm, m_b1, 1); mob_set_unit_type(wm, m_b1, UNIT_INFANTRY);
    mob_set_faction(wm, m_b2, 1); mob_set_unit_type(wm, m_b2, UNIT_INFANTRY);
    mob_set_faction(wm, m_r,  2); mob_set_unit_type(wm, m_r,  UNIT_INFANTRY);
    mob_deploy_formation(wm, m_b1, vec2(260.0f, 260.0f), 0.0f, FORM_LINE, 10.0f, 4, 0.80f);
    mob_deploy_formation(wm, m_b2, vec2(260.0f, 340.0f), 0.0f, FORM_LINE, 10.0f, 4, 0.80f);
    mob_deploy_formation(wm, m_r,  vec2(480.0f, 300.0f), 3.14159265f, FORM_LINE, 12.0f, 4, 0.80f);
    /* Step once so initial_n=40 is latched, then inflict heavy casualties -> 12/40 = 30% each */
    world_step(wm);
    Swarm *sm = world_swarm(wm);
    int k1 = 0, k2 = 0;
    for (size_t a = 0; a < sm->count; ++a) {
        if (world_agent_mob(wm, a) == m_b1) { if (++k1 > 12) sm->state[a] = AGENT_DEAD; }
        if (world_agent_mob(wm, a) == m_b2) { if (++k2 > 12) sm->state[a] = AGENT_DEAD; }
    }
    GeneralGenome g_mg = ai_general_preset(GEN_DEFENSIVE);
    g_mg.merge_depleted_frac = 0.45f;
    g_mg.split_flank_thresh = 0.0f;
    world_wego_set_phase(wm, WEGO_PLAN_BLUE, 2, 0);
    world_wego_ai_plan_genome(wm, 1, &g_mg, 0.0f);
    assert(mob_alive(wm, m_b1) != mob_alive(wm, m_b2)); /* one absorbed into the other */
    assert(world_wego_order_count(wm) == 1);
    world_wego_commit(wm);
    for (int st = 0; st < 60; ++st) world_step(wm);
    assert(world_nan_events(wm) == 0 && world_wall_crossings(wm) == 0);
    world_destroy(wm);

    /* 7. Verify Phase 4 expanded AI knobs: clamping, focus_fire target_mob lock, inf_wedge_bias,
          split_echelon_bias, defender_posture_shift & order_delay_s */
    {
        GeneralGenome gc = ai_general_preset(GEN_TACTICIAN);
        gc.defender_posture_shift = 5.0f;
        gc.inf_wedge_bias = 5.0f;
        gc.focus_fire_bias = -2.0f;
        gc.split_echelon_bias = 3.0f;
        gc.order_delay_s = 9.0f;
        ai_general_clamp_genome(&gc);
        assert(gc.defender_posture_shift <= 0.801f && gc.inf_wedge_bias <= 1.001f);
        assert(gc.focus_fire_bias >= -0.001f && gc.split_echelon_bias <= 1.001f);
        assert(gc.order_delay_s <= 2.001f);

        World *wk = world_create(300, 32);
        assert(wk != NULL);
        world_seed(wk, 181u);
        world_enable_combat(wk, 1);
        world_set_evac_physics(wk, 1, 2, 12.0f);
        world_set_faction_role(wk, 1, FACTION_ROLE_ATTACKER);
        world_set_faction_role(wk, 2, FACTION_ROLE_DEFENDER);
        MobId k_bi = mob_create(wk, test_infantry());
        MobId k_ba = mob_create(wk, test_infantry());
        MobId k_ri = mob_create(wk, test_infantry());
        mob_spawn_rect(wk, k_bi, 60, region_rect(260.0f, 240.0f, 70.0f, 120.0f), 181u);
        mob_spawn_rect(wk, k_ba, 24, region_rect(180.0f, 120.0f, 60.0f,  80.0f), 182u);
        mob_spawn_rect(wk, k_ri, 30, region_rect(420.0f, 240.0f, 60.0f, 120.0f), 183u);
        mob_set_faction(wk, k_bi, 1); mob_set_unit_type(wk, k_bi, UNIT_INFANTRY);
        mob_set_faction(wk, k_ba, 1); mob_set_unit_type(wk, k_ba, UNIT_ARCHER);
        mob_set_faction(wk, k_ri, 2); mob_set_unit_type(wk, k_ri, UNIT_INFANTRY);
        mob_deploy_formation(wk, k_bi, vec2(290.0f, 300.0f), 0.0f, FORM_LINE, 12.0f, 4, 0.80f);
        mob_deploy_formation(wk, k_ba, vec2(250.0f, 180.0f), 0.0f, FORM_SKIRMISH, 10.0f, 2, 0.80f);
        mob_deploy_formation(wk, k_ri, vec2(440.0f, 300.0f), 3.14159265f, FORM_LINE, 10.0f, 4, 0.80f);
        GeneralGenome g_atk = ai_general_preset(GEN_AGGRESSIVE);
        g_atk.inf_wedge_bias = 1.0f;
        g_atk.focus_fire_bias = 0.90f;
        g_atk.defender_posture_shift = 0.60f;
        g_atk.split_flank_thresh = 0.0f;
        world_wego_set_phase(wk, WEGO_PLAN_BLUE, 1, 0);
        world_wego_ai_plan_genome(wk, 1, &g_atk, 0.0f);
        int saw_wedge = 0, saw_target_lock = 0;
        for (int oi = 0; oi < world_wego_order_count(wk); ++oi) {
            WegoOrder o;
            if (world_wego_order_info(wk, oi, &o) && o.active) {
                if (o.mob_id == k_bi && o.shape == FORM_WEDGE) saw_wedge = 1;
                if (o.mob_id == k_ba && o.has_target_mob && o.target_mob == k_ri) saw_target_lock = 1;
            }
        }
        assert(saw_wedge == 1);
        assert(saw_target_lock == 1);
        world_destroy(wk);

        /* Verify GEN_CHAMPION preset, style parser, and runtime genome loader */
        GeneralStyle ps = GEN_TACTICIAN;
        assert(ai_general_parse_style("champion", &ps) == 1 && ps == GEN_CHAMPION);
        assert(strcmp(ai_general_style_name(GEN_CHAMPION), "Champion") == 0);
        GeneralGenome ch = ai_general_preset(GEN_CHAMPION);
        assert(ch.w_def > 1.50f && ch.inf_ranks >= 3 && ch.focus_fire_bias >= 0.65f);
        assert(ch.randomness >= 0.10f && ch.cmd_hop_delay_s >= 0.40f);

        const char *tmp_gpath = "/tmp/test_evolved_genome.h";
        FILE *gfp = fopen(tmp_gpath, "w");
        assert(gfp != NULL);
        fprintf(gfp, "/* test genome */\nstatic const GeneralGenome GEN_TEST = {\n"
                     "    .w_agg = 1.77f,\n"
                     "    .inf_ranks = 5,\n"
                     "    .cmd_squad_size = 17,\n"
                     "    .defender_posture_shift = 0.65f\n"
                     "};\n");
        fclose(gfp);
        GeneralGenome loaded;
        assert(ai_general_load_genome(tmp_gpath, &loaded) == 1);
        assert(fabsf(loaded.w_agg - 1.77f) < 1e-3f);
        assert(loaded.inf_ranks == 5 && loaded.cmd_squad_size == 17);
        assert(fabsf(loaded.defender_posture_shift - 0.65f) < 1e-3f);
        remove(tmp_gpath);
    }

    printf("  OK Phase 3B/4 Split/Merge & Expanded AI Knobs: guardrails, cooldown, sync, wedge, focus-fire & role shift verified\n");
}

static void check_phase2_ai_improvements(void) {
    /* 1. Edge-aware perception: deep cavalry wedge & infantry line whose centroids are ~12.5m apart
          (beyond 10.5m) still trigger anti-cav SQUARE because front-to-front edge distance < 10.5m */
    {
        World *w = world_create(200, 16);
        assert(w != NULL);
        world_seed(w, 201u);
        world_enable_combat(w, 1);
        world_set_evac_physics(w, 1, 2, 12.0f);
        MobId inf = mob_create(w, test_infantry());
        MobId cav = mob_create(w, test_infantry());
        mob_spawn_rect(w, inf, 60, region_rect(200.0f, 240.0f, 80.0f, 120.0f), 201u);
        mob_spawn_rect(w, cav, 40, region_rect(350.0f, 240.0f, 80.0f, 120.0f), 202u);
        mob_set_faction(w, inf, 1); mob_set_unit_type(w, inf, UNIT_INFANTRY);
        mob_set_faction(w, cav, 2); mob_set_unit_type(w, cav, UNIT_CAVALRY);
        /* Deploy deep 6-rank line (front at x=260, body West) & cav wedge (tip at x=360, body East):
           front-to-front ~8.3m (< 10.5m square trigger) while centroids are ~14m apart (> 11.5m) */
        mob_deploy_formation(w, inf, vec2(260.0f, 300.0f), 0.0f, FORM_LINE, 8.0f, 6, 0.85f);
        mob_deploy_formation(w, cav, vec2(360.0f, 300.0f), 3.14159265f, FORM_WEDGE, 0.0f, 0, 1.15f);
        world_wego_set_phase(w, WEGO_PLAN_BLUE, 1, 0);
        world_wego_ai_plan(w, 1, GEN_DEFENSIVE, 0.0f);
        WegoOrder o;
        assert(world_wego_order_count(w) == 1 && world_wego_order_info(w, 0, &o));
        assert(o.shape == FORM_SQUARE && o.doctrine == DRILL_BRACE);
        world_destroy(w);
    }

    /* 2. Army-level target allocation & saturation cap: 2 equal Blue infantry mobs facing 2 equal Red
          infantry mobs should split targets rather than both dogpiling the slightly closer Red mob */
    {
        World *w = world_create(240, 16);
        assert(w != NULL);
        world_seed(w, 211u);
        world_enable_combat(w, 1);
        world_set_evac_physics(w, 1, 2, 12.0f);
        MobId b1 = mob_create(w, test_infantry());
        MobId b2 = mob_create(w, test_infantry());
        MobId r1 = mob_create(w, test_infantry());
        MobId r2 = mob_create(w, test_infantry());
        mob_spawn_rect(w, b1, 40, region_rect(180.0f, 160.0f, 60.0f, 80.0f), 211u);
        mob_spawn_rect(w, b2, 40, region_rect(180.0f, 340.0f, 60.0f, 80.0f), 212u);
        mob_spawn_rect(w, r1, 40, region_rect(410.0f, 220.0f, 60.0f, 80.0f), 213u);
        mob_spawn_rect(w, r2, 40, region_rect(450.0f, 390.0f, 60.0f, 80.0f), 214u);
        mob_set_faction(w, b1, 1); mob_set_unit_type(w, b1, UNIT_INFANTRY);
        mob_set_faction(w, b2, 1); mob_set_unit_type(w, b2, UNIT_INFANTRY);
        mob_set_faction(w, r1, 2); mob_set_unit_type(w, r1, UNIT_INFANTRY);
        mob_set_faction(w, r2, 2); mob_set_unit_type(w, r2, UNIT_INFANTRY);
        mob_deploy_formation(w, b1, vec2(210.0f, 200.0f), 0.0f, FORM_LINE, 10.0f, 4, 0.80f);
        mob_deploy_formation(w, b2, vec2(210.0f, 310.0f), 0.0f, FORM_LINE, 10.0f, 4, 0.80f);
        mob_deploy_formation(w, r1, vec2(440.0f, 250.0f), 3.14159265f, FORM_LINE, 10.0f, 4, 0.80f);
        mob_deploy_formation(w, r2, vec2(475.0f, 410.0f), 3.14159265f, FORM_LINE, 10.0f, 4, 0.80f);
        GeneralGenome g = ai_general_preset(GEN_AGGRESSIVE);
        g.split_flank_thresh = 0.0f;
        world_wego_set_phase(w, WEGO_PLAN_BLUE, 1, 0);
        world_wego_ai_plan_genome(w, 1, &g, 0.0f);
        int p1 = 0, p2 = 0, t1 = -1, t2 = -1;
        MobId tgt1 = MOB_NONE, tgt2 = MOB_NONE;
        mob_get_ai_last_plan(w, b1, &p1, &tgt1, &t1);
        mob_get_ai_last_plan(w, b2, &p2, &tgt2, &t2);
        assert(p1 != 0 && p2 != 0 && t1 == 1 && t2 == 1);
        assert(tgt1 != MOB_NONE && tgt2 != MOB_NONE && tgt1 != tgt2);
        world_destroy(w);
    }

    /* 3. Turn-to-turn hysteresis: commitment bonus preserves previous turn's play/target across a small score flip */
    {
        World *w = world_create(160, 16);
        assert(w != NULL);
        world_seed(w, 221u);
        world_enable_combat(w, 1);
        world_set_evac_physics(w, 1, 2, 18.0f);
        MobId b = mob_create(w, test_infantry());
        MobId r = mob_create(w, test_infantry());
        mob_spawn_rect(w, b, 45, region_rect(220.0f, 240.0f, 60.0f, 120.0f), 221u);
        mob_spawn_rect(w, r, 45, region_rect(430.0f, 240.0f, 60.0f, 120.0f), 222u);
        mob_set_faction(w, b, 1); mob_set_unit_type(w, b, UNIT_INFANTRY);
        mob_set_faction(w, r, 2); mob_set_unit_type(w, r, UNIT_INFANTRY);

        GeneralGenome g1 = ai_general_preset(GEN_TACTICIAN);
        g1.w_agg = 1.25f; g1.w_def = 1.00f; g1.inf_wedge_bias = 0.0f; g1.split_flank_thresh = 0.0f;
        world_wego_set_phase(w, WEGO_PLAN_BLUE, 1, 0);
        world_wego_ai_plan_genome(w, 1, &g1, 0.0f);
        WegoOrder o1;
        assert(world_wego_order_count(w) == 1 && world_wego_order_info(w, 0, &o1));
        assert(o1.doctrine == DRILL_PUSH);
        int lp1 = 0, lt1 = -1;
        MobId ltgt1 = MOB_NONE;
        mob_get_ai_last_plan(w, b, &lp1, &ltgt1, &lt1);
        assert(lp1 != 0 && ltgt1 == r && lt1 == 1);

        /* Turn 2: nudge w_def slightly above w_agg (within +14% hysteresis band) -> stays committed to PUSH */
        GeneralGenome g2 = g1;
        g2.w_agg = 1.08f; g2.w_def = 1.12f;
        world_wego_clear_orders(w, 0);
        world_wego_set_phase(w, WEGO_PLAN_BLUE, 2, 0);
        world_wego_ai_plan_genome(w, 1, &g2, 0.0f);
        WegoOrder o2;
        assert(world_wego_order_count(w) == 1 && world_wego_order_info(w, 0, &o2));
        assert(o2.doctrine == DRILL_PUSH);
        world_destroy(w);
    }

    /* 4. Wall/choke-aware waypointing: when a stone wall blocks direct LOS to an enemy, anchor routes toward clear pass */
    {
        World *w = world_create(160, 32);
        assert(w != NULL);
        world_seed(w, 231u);
        world_enable_combat(w, 1);
        world_set_evac_physics(w, 1, 2, 11.0f);
        /* Gorge wall blocking y=360..580, open central pass y=230..360 */
        world_add_wall(w, 372.0f, 360.0f, 428.0f, 360.0f);
        world_add_wall(w, 428.0f, 360.0f, 428.0f, 580.0f);
        world_add_wall(w, 428.0f, 580.0f, 372.0f, 580.0f);
        world_add_wall(w, 372.0f, 580.0f, 372.0f, 360.0f);

        MobId b = mob_create(w, test_infantry());
        MobId r = mob_create(w, test_infantry());
        mob_spawn_rect(w, b, 40, region_rect(290.0f, 430.0f, 50.0f, 70.0f), 231u);
        mob_spawn_rect(w, r, 40, region_rect(460.0f, 430.0f, 50.0f, 70.0f), 232u);
        mob_set_faction(w, b, 1); mob_set_unit_type(w, b, UNIT_INFANTRY);
        mob_set_faction(w, r, 2); mob_set_unit_type(w, r, UNIT_INFANTRY);
        mob_deploy_formation(w, b, vec2(320.0f, 465.0f), 0.0f, FORM_LINE, 10.0f, 4, 0.80f);
        mob_deploy_formation(w, r, vec2(485.0f, 465.0f), 3.14159265f, FORM_LINE, 10.0f, 4, 0.80f);

        GeneralGenome g = ai_general_preset(GEN_AGGRESSIVE);
        g.split_flank_thresh = 0.0f;
        world_wego_set_phase(w, WEGO_PLAN_BLUE, 1, 0);
        world_wego_ai_plan_genome(w, 1, &g, 0.0f);
        WegoOrder o;
        assert(world_wego_order_count(w) == 1 && world_wego_order_info(w, 0, &o));
        /* Anchor must steer North toward the open pass (y < 440) with clear wall LOS from mob */
        assert(o.anchor.y < 440.0f);
        assert(walls_los_clear(world_walls(w), 320.0f, 465.0f, o.anchor.x, o.anchor.y));
        world_destroy(w);
    }

    printf("  OK Phase 2 AI Coordination: edge-aware perception, target saturation, hysteresis & choke waypointing verified\n");
}

static void check_phase3_genome_and_scoring(void) {
    /* 1. ai_general_apply_difficulty updates only handicap/style settings and clamps cleanly */
    {
        GeneralGenome g = ai_general_preset(GEN_TACTICIAN);
        float orig_agg = g.w_agg;
        int orig_ranks = g.inf_ranks;
        ai_general_apply_difficulty(&g, 0.12f, 0.45f);
        assert(fabsf(g.randomness - 0.12f) < 1e-5f);
        assert(fabsf(g.cmd_hop_delay_s - 0.45f) < 1e-5f);
        assert(fabsf(g.w_agg - orig_agg) < 1e-5f && g.inf_ranks == orig_ranks);
        ai_general_apply_difficulty(&g, 9.0f, 0.01f);
        assert(fabsf(g.randomness - 0.60f) < 1e-5f);
        assert(fabsf(g.cmd_hop_delay_s - 0.20f) < 1e-5f);
    }

    /* 2. cav_delay_s tied strictly to Hammer & Anvil timing (delay only on unpinned infantry with closing anvil) */
    {
        GeneralGenome g = ai_general_preset(GEN_TACTICIAN);
        g.w_tac = 1.80f; g.w_agg = 0.60f; g.w_def = 0.80f;
        g.cav_delay_prob = 1.0f;
        g.cav_delay_s = 2.0f;
        g.split_flank_thresh = 0.0f;

        /* Case A: Cavalry hunting enemy archers -> immediate strike (no artificial stagger delay) */
        World *wa = world_create(160, 16);
        assert(wa != NULL);
        world_seed(wa, 241u);
        world_enable_combat(wa, 1);
        world_set_evac_physics(wa, 1, 2, 12.0f);
        MobId bc = mob_create(wa, test_infantry());
        MobId ra = mob_create(wa, test_infantry());
        mob_spawn_rect(wa, bc, 25, region_rect(200.0f, 250.0f, 60.0f, 80.0f), 241u);
        mob_spawn_rect(wa, ra, 25, region_rect(420.0f, 250.0f, 60.0f, 80.0f), 242u);
        mob_set_faction(wa, bc, 1); mob_set_unit_type(wa, bc, UNIT_CAVALRY);
        mob_set_faction(wa, ra, 2); mob_set_unit_type(wa, ra, UNIT_ARCHER);
        world_wego_set_phase(wa, WEGO_PLAN_BLUE, 1, 0);
        world_wego_ai_plan_genome(wa, 1, &g, 0.0f);
        WegoOrder oa;
        assert(world_wego_order_count(wa) == 1 && world_wego_order_info(wa, 0, &oa));
        assert(oa.delay_s < 0.05f);
        world_destroy(wa);

        /* Case B: Cavalry hunting large unpinned enemy infantry while friendly infantry anvil is ~12m away -> staggered! */
        World *wb = world_create(240, 16);
        assert(wb != NULL);
        world_seed(wb, 245u);
        world_enable_combat(wb, 1);
        world_set_evac_physics(wb, 1, 2, 12.0f);
        MobId bi = mob_create(wb, test_infantry());
        MobId bc2 = mob_create(wb, test_infantry());
        MobId ri = mob_create(wb, test_infantry());
        mob_spawn_rect(wb, bi, 40, region_rect(250.0f, 260.0f, 60.0f, 80.0f), 245u);
        mob_spawn_rect(wb, bc2, 25, region_rect(310.0f, 385.0f, 60.0f, 60.0f), 246u);
        mob_spawn_rect(wb, ri, 80, region_rect(440.0f, 230.0f, 70.0f, 140.0f), 247u);
        mob_set_faction(wb, bi, 1); mob_set_unit_type(wb, bi, UNIT_INFANTRY);
        mob_set_faction(wb, bc2, 1); mob_set_unit_type(wb, bc2, UNIT_CAVALRY);
        mob_set_faction(wb, ri, 2); mob_set_unit_type(wb, ri, UNIT_INFANTRY);
        mob_deploy_formation(wb, bi, vec2(280.0f, 300.0f), 0.0f, FORM_LINE, 10.0f, 4, 0.80f);
        mob_deploy_formation(wb, bc2, vec2(345.0f, 415.0f), 0.0f, FORM_WEDGE, 0.0f, 0, 1.05f);
        mob_deploy_formation(wb, ri, vec2(450.0f, 300.0f), 3.14159265f, FORM_LINE, 12.0f, 4, 0.80f);
        world_wego_set_phase(wb, WEGO_PLAN_BLUE, 1, 0);
        world_wego_ai_plan_genome(wb, 1, &g, 0.0f);
        int found_cav = 0;
        for (int k = 0; k < world_wego_order_count(wb); ++k) {
            WegoOrder ob;
            assert(world_wego_order_info(wb, k, &ob));
            if (ob.mob_id == bc2) {
                found_cav = 1;
                assert(ob.delay_s >= 1.95f); /* synchronized Hammer & Anvil delay */
            }
        }
        assert(found_cav == 1);

        /* Case C: Once friendly infantry pins enemy infantry (<7m), cavalry strikes immediately (delay_s == 0) */
        mob_deploy_formation(wb, bi, vec2(420.0f, 300.0f), 0.0f, FORM_LINE, 10.0f, 4, 0.80f);
        world_wego_clear_orders(wb, 0);
        world_wego_set_phase(wb, WEGO_PLAN_BLUE, 2, 0);
        world_wego_ai_plan_genome(wb, 1, &g, 0.0f);
        found_cav = 0;
        for (int k = 0; k < world_wego_order_count(wb); ++k) {
            WegoOrder oc;
            assert(world_wego_order_info(wb, k, &oc));
            if (oc.mob_id == bc2) {
                found_cav = 1;
                assert(oc.delay_s < 0.05f); /* enemy already pinned -> immediate hammer strike */
            }
        }
        assert(found_cav == 1);
        world_destroy(wb);
    }

    printf("  OK Phase 3 Genome Cleanup & Normalized Scoring: difficulty separation & Hammer-Anvil cav timing verified\n");
}

static void check_grand_landscape_physics(void) {
    /* 1. Lake physics: deep water is impassable, shallow water slows wading, flow routes around lake */
    {
        World *w = world_create(128, 32);
        assert(w != NULL);
        world_seed(w, 301u);
        world_set_evac_physics(w, 1, 3, 9.5f);
        world_enable_combat(w, 1);

        /* Paint a deep circular lake centered at (800, 500), radius 80px */
        int fw = world_flow_width(), fh = world_flow_height();
        for (int cy = 0; cy < fh; ++cy) {
            float y = ((float)cy + 0.5f) * 8.0f;
            for (int cx = 0; cx < fw; ++cx) {
                float x = ((float)cx + 0.5f) * 8.0f;
                float d = hypotf(x - 800.0f, y - 500.0f);
                if (d < 85.0f) {
                    float depth = 2.0f * (1.0f - d / 85.0f);
                    world_set_water_depth(w, cx, cy, depth);
                }
            }
        }
        world_rebuild_landscape(w);
        assert(world_is_connected(w, 500.0f, 500.0f, 1100.0f, 500.0f) == 1);

        MobId m = mob_create(w, test_infantry());
        world_place_in_mob(w, m, 2.3f, 680.0f, 500.0f);
        mob_set_faction(w, m, 1);
        mob_set_unit_type(w, m, UNIT_INFANTRY);
        mob_set_goal(w, m, vec2(960.0f, 500.0f));
        for (int st = 0; st < 260; ++st) {
            world_step(w);
            Swarm *s = world_swarm(w);
            assert(world_water_depth_at(w, s->x[0], s->y[0]) < 0.92f); /* never enters deep water */
        }
        assert(world_nan_events(w) == 0);
        world_destroy(w);
    }

    /* 2. Shallow wading vs open grass speed + Forest cavalry slowdown + Bush viscous drag */
    {
        World *w = world_create(64, 32);
        assert(w != NULL);
        world_seed(w, 302u);
        world_set_evac_physics(w, 1, 3, 9.5f);
        world_enable_combat(w, 1);

        /* Lane 0 (y=200): open grass; Lane 1 (y=400): shallow water (0.55m);
           Lane 2 (y=600): forest canopy; Lane 3 (y=800): dense bush */
        int fw = world_flow_width(), fh = world_flow_height();
        for (int cy = 0; cy < fh; ++cy) {
            float y = ((float)cy + 0.5f) * 8.0f;
            for (int cx = 0; cx < fw; ++cx) {
                float x = ((float)cx + 0.5f) * 8.0f;
                if (x >= 260.0f && x <= 700.0f) {
                    if (fabsf(y - 400.0f) < 40.0f) world_set_water_depth(w, cx, cy, 0.55f);
                    else if (fabsf(y - 600.0f) < 40.0f) world_set_terrain_type(w, cx, cy, TERRAIN_FOREST);
                    else if (fabsf(y - 800.0f) < 40.0f) world_set_terrain_type(w, cx, cy, TERRAIN_BUSH);
                }
            }
        }
        world_rebuild_landscape(w);
        MobId lanes[4];
        float ys[4] = {200.0f, 400.0f, 600.0f, 800.0f};
        for (int i = 0; i < 4; ++i) {
            MobParams cp = test_infantry();
            cp.v0 = 3.2f * 9.5f;
            lanes[i] = mob_create(w, cp);
            world_place_in_mob(w, lanes[i], 2.5f, 300.0f, ys[i]);
            mob_set_faction(w, lanes[i], 1);
            mob_set_unit_type(w, lanes[i], UNIT_CAVALRY);
            mob_set_heading(w, lanes[i], vec2(1.0f, 0.0f));
        }
        for (int st = 0; st < 250; ++st) world_step(w);
        Swarm *s = world_swarm(w);
        assert(s->x[0] > s->x[1] + 20.0f); /* open faster than shallow water */
        assert(s->x[0] > s->x[2] + 20.0f); /* open faster than forest for cavalry */
        assert(s->x[0] > s->x[3] + 15.0f); /* open faster than bush */
        printf("  OK Surface Drag (2.5s cav): open=+%.1fpx, shallow_water=+%.1fpx, forest=+%.1fpx, bush=+%.1fpx\n",
               s->x[0] - 300.0f, s->x[1] - 300.0f, s->x[2] - 300.0f, s->x[3] - 300.0f);
        world_destroy(w);
    }

    /* 3. Solid tree trunk & castle tower collision + bush ranged ambush concealment */
    {
        World *w = world_create(128, 32);
        assert(w != NULL);
        world_seed(w, 303u);
        world_set_evac_physics(w, 1, 3, 9.5f);
        world_enable_combat(w, 1);

        world_add_tree(w, 400.0f, 300.0f, 5.0f, 18.0f, 0, 128);
        world_add_castle_tower(w, 400.0f, 500.0f, 22.0f, 4.5f, 0, 2);
        world_add_bush(w, 600.0f, 750.0f, 22.0f, 0.95f, 128);
        world_rebuild_landscape(w);

        /* Agent pushed straight at tree trunk & castle tower stays outside solid radii */
        MobId m_tree = mob_create(w, test_infantry());
        world_place_in_mob(w, m_tree, 2.3f, 380.0f, 300.0f);
        mob_set_faction(w, m_tree, 1);
        mob_set_goal(w, m_tree, vec2(420.0f, 300.0f));

        MobId m_twr = mob_create(w, test_infantry());
        world_place_in_mob(w, m_twr, 2.3f, 360.0f, 500.0f);
        mob_set_faction(w, m_twr, 1);
        mob_set_goal(w, m_twr, vec2(440.0f, 500.0f));

        /* Bush concealment: Blue archers 19m (~180px) from Red unit hidden in bush cannot fire! */
        MobId b_arc = mob_create(w, test_infantry());
        mob_spawn_rect(w, b_arc, 24, region_rect(405.0f, 735.0f, 24.0f, 30.0f), 311u);
        mob_set_faction(w, b_arc, 1);
        mob_set_unit_type(w, b_arc, UNIT_ARCHER);
        mob_hold(w, b_arc);

        MobId r_bush = mob_create(w, test_infantry());
        world_place_in_mob(w, r_bush, 2.3f, 600.0f, 750.0f);
        mob_set_faction(w, r_bush, 2);
        mob_set_unit_type(w, r_bush, UNIT_INFANTRY);
        mob_hold(w, r_bush);

        int ammo0 = mob_ammo_remaining(w, b_arc);
        for (int st = 0; st < 160; ++st) {
            world_step(w);
            Swarm *s = world_swarm(w);
            assert(hypotf(s->x[0] - 400.0f, s->y[0] - 300.0f) >= 5.5f);  /* outside trunk */
            assert(hypotf(s->x[1] - 400.0f, s->y[1] - 500.0f) >= 23.0f); /* outside tower */
        }
        int ammo1 = mob_ammo_remaining(w, b_arc);
        assert(ammo1 == ammo0); /* concealed in bush beyond 12.5m -> zero shots fired! */
        assert(world_nan_events(w) == 0);
        world_destroy(w);
    }

    /* 4. Default grand-map deployment separation prevents start-of-battle archer sniping */
    {
        World *w = world_create(256, 32);
        assert(w != NULL);
        world_seed(w, 304u);
        world_set_evac_physics(w, 1, 3, 9.5f);
        world_enable_combat(w, 1);
        Region bz, rz;
        world_deploy_zone(w, 1, &bz);
        world_deploy_zone(w, 2, &rz);
        assert(rz.x - (bz.x + bz.w) >= 500.0f); /* >= 52m no-man's-land separation */

        MobId ba = mob_create(w, test_infantry());
        mob_spawn_rect(w, ba, 30, region_rect(bz.x + bz.w - 60.0f, 450.0f, 40.0f, 100.0f), 321u);
        mob_set_faction(w, ba, 1); mob_set_unit_type(w, ba, UNIT_ARCHER); mob_hold(w, ba);
        MobId ra = mob_create(w, test_infantry());
        mob_spawn_rect(w, ra, 30, region_rect(rz.x + 20.0f, 450.0f, 40.0f, 100.0f), 322u);
        mob_set_faction(w, ra, 2); mob_set_unit_type(w, ra, UNIT_ARCHER); mob_hold(w, ra);
        int b0 = mob_ammo_remaining(w, ba), r0 = mob_ammo_remaining(w, ra);
        for (int st = 0; st < 120; ++st) world_step(w);
        assert(mob_ammo_remaining(w, ba) == b0);
        assert(mob_ammo_remaining(w, ra) == r0);
        assert(world_arrow_count(w) == 0);
        world_destroy(w);
    }

    printf("  OK Grand Landscape Physics: lakes, wading drag, tree trunks, bush concealment, castle towers & start-range safety verified\n");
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
    printf("=== Stage 2 Unit Doctrine & Roman Rank Rotation Tests ===\n");
    check_roman_rotation();
    check_brace_vs_cavalry();
    check_skirmish_kite();
    printf("=== Stage 3 Kingdom Command Hierarchy Tests ===\n");
    check_command_hierarchy();
    printf("=== Stage 4 WEGO Simultaneous Turn-Based Tests ===\n");
    check_wego_queue();
    printf("=== Stage 5 Rule-Based AI General Tests ===\n");
    check_ai_general();
    printf("=== Phase 1 & 2 GeneralGenome, WEGO_DEPLOY & Hierarchy Tests ===\n");
    check_general_genome();
    check_wego_deploy_and_hierarchy();
    printf("=== Phase 2.5 Dynamic King Surrender & Fleeing Pursuit Tests ===\n");
    check_king_surrender();
    check_target_fleeing_soldiers();
    check_bounds_and_corner_pinning();
    printf("=== Phase 3A Asymmetric Deploy Rects, Wall Clamping & Timeout Tests ===\n");
    check_phase3a_deploy_and_timeout();
    printf("=== Phase 3B Dynamic Split/Merge, Cooldown & Sync Tests ===\n");
    check_phase3b_split_merge();
    printf("=== Phase 2 AI General Coordination, Geometry, Memory & Waypointing Tests ===\n");
    check_phase2_ai_improvements();
    printf("=== Phase 3 Genome Cleanup & Normalized Scoring Tests ===\n");
    check_phase3_genome_and_scoring();
    printf("=== Grand Landscapes Physics Tests (Lakes, Trees, Bushes, Castles & Start Range) ===\n");
    check_grand_landscape_physics();
    printf("ALL FORMATION, DOCTRINE, HIERARCHY, WEGO & AI TESTS PASSED\n");
    return 0;
}
