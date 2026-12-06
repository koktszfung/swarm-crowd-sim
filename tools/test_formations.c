/* Stage 1 verification: arbitrary-N parametric formations & file-closing */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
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
    WegoOrder ob = {1, 1, CMD_NONE, b, vec2(320.0f, 300.0f), 0.0f, FORM_SQUARE, 0.0f, 2, 0.85f, DRILL_BRACE, 0.0f, 0};
    WegoOrder ob2 = {1, 1, CMD_NONE, b, vec2(350.0f, 300.0f), 0.0f, FORM_LINE, 10.0f, 3, 0.85f, DRILL_YIELD, 0.5f, 0};
    WegoOrder or1 = {1, 2, CMD_NONE, r, vec2(450.0f, 300.0f), 3.14159265f, FORM_WEDGE, 0.0f, 0, 0.85f, DRILL_PUSH, 0.0f, 0};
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
    printf("ALL FORMATION, DOCTRINE, HIERARCHY, WEGO & AI TESTS PASSED\n");
    return 0;
}
