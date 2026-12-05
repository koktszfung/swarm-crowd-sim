/* Stage 4 WEGO Gameplay Footage Recorder (8x step skip -> MP4 via ffmpeg) */
#define _POSIX_C_SOURCE 200809L
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "common.h"
#include "mob.h"
#include "ai_general.h"
#include "scenario.h"
#include "scene_draw.h"

int frame_fill(uint8_t *dst, int dw, int dh, World *world, const Scenario *scenario, int step, int moblist);

static const char *shape_str(int s) {
    switch (s) {
        case FORM_LINE: return "LINE";
        case FORM_WEDGE: return "WEDGE";
        case FORM_RING: return "RING";
        case FORM_SQUARE: return "SQUARE";
        case FORM_SKIRMISH: return "SKIRMISH";
        default: return "FREE";
    }
}

static const char *drill_str(int d) {
    switch (d) {
        case DRILL_ROTATE_RANKS: return "ROTATE";
        case DRILL_BRACE: return "BRACE";
        case DRILL_PUSH: return "PUSH";
        case DRILL_SKIRMISH: return "SKIRMISH";
        default: return "NONE";
    }
}

static MobParams unit_params(float v0, float r, uint32_t col) {
    MobParams p;
    p.v0 = v0;
    p.tau = 0.45f;
    p.r_min = r;
    p.r_max = r;
    p.A = 42.0f;
    p.B = 1.6f;
    p.panic = 0.0f;
    p.aggression = 1.0f;
    p.cohesion = 0.0f;
    p.colour = col;
    return p;
}

static WegoOrder make_order(uint8_t fac, int cmd_node, MobId mob, Vec2 anchor, float facing,
                            int shape, float frontage, int ranks, int drill, float delay_s) {
    WegoOrder o;
    memset(&o, 0, sizeof(o));
    o.active = 1;
    o.faction = fac;
    o.cmd_node = cmd_node;
    o.mob_id = mob;
    o.anchor = anchor;
    o.facing_rad = facing;
    o.shape = shape;
    o.frontage_m = frontage;
    o.target_ranks = ranks;
    o.spacing_m = 0.85f;
    o.doctrine = drill;
    o.delay_s = delay_s;
    return o;
}

static void emit_frame(FILE *ff, uint8_t *buf, int dw, int dh, World *w, int step, int repeats) {
    if (!frame_fill(buf, dw, dh, w, NULL, step, 0)) return;
    size_t bytes = (size_t)dw * (size_t)dh * 3u;
    for (int r = 0; r < repeats; ++r) fwrite(buf, 1, bytes, ff);
}

int main(int argc, char **argv) {
    int ai_mode = 0;
    const char *out_mp4 = "/tmp/wego_battle_demo.mp4";
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--ai") == 0) ai_mode = 1;
        else out_mp4 = argv[i];
    }
    const int dw = 1280, dh = 800;
    const int skip = 8; /* 8x step skip (every 8th physics step) */

    World *w = world_create(1024, 64);
    if (!w) return 1;
    world_seed(w, ai_mode ? 42u : 7u);
    world_enable_combat(w, 1);
    world_set_evac_physics(w, 1, 2, 18.0f);

    /* Gentle central hill terrain for 2.5D depth */
    world_enable_terrain(w, 1, 0.70f, 1.2f);
    for (int y = 0; y < 60; ++y) {
        for (int x = 0; x < 80; ++x) {
            float dx = ((float)x - 40.0f) / 14.0f;
            float dy = ((float)y - 30.0f) / 16.0f;
            float h = 2.8f * expf(-(dx * dx + dy * dy));
            world_set_height(w, x, y, h);
        }
    }

    /* BLUE ARMY (260 soldiers): Center Roman Line (120, deep Go squads), North Square (80), South Cav Wedge (60) */
    MobId b_center = mob_create(w, unit_params(38.0f, 4.0f, 0x2B59C3u));
    MobId b_north  = mob_create(w, unit_params(36.0f, 4.0f, 0x3B82F6u));
    MobId b_cav    = mob_create(w, unit_params(82.0f, 5.2f, 0x1D4ED8u));
    mob_spawn_rect(w, b_center, 120, region_rect(120.0f, 220.0f, 95.0f, 160.0f), 11u);
    mob_spawn_rect(w, b_north,   80, region_rect(120.0f,  75.0f, 90.0f, 110.0f), 12u);
    mob_spawn_rect(w, b_cav,     60, region_rect(110.0f, 430.0f, 95.0f, 110.0f), 13u);
    mob_set_faction(w, b_center, 1); mob_set_unit_type(w, b_center, UNIT_INFANTRY);
    mob_set_faction(w, b_north,  1); mob_set_unit_type(w, b_north,  UNIT_INFANTRY);
    mob_set_faction(w, b_cav,    1); mob_set_unit_type(w, b_cav,    UNIT_CAVALRY);
    mob_set_retreat(w, b_center, vec2(30.0f, 300.0f));
    mob_set_retreat(w, b_north,  vec2(30.0f, 120.0f));
    mob_set_retreat(w, b_cav,    vec2(30.0f, 480.0f));
    /* Stage 3: Kingdom 5-man Go squads on Blue infantry, flat instant command on Blue cavalry */
    int b_inf_mobs[2] = {b_center, b_north};
    world_cmd_build_hierarchy(w, 1, b_inf_mobs, 2, 0, 5, 0.25f);
    world_cmd_build_hierarchy(w, 1, &b_cav, 1, 0, 0, 0.0f);

    /* RED ARMY (260 soldiers): Center Shock Push (120), North Heavy Cav Wedge (60), South Skirmish Archers (80) */
    MobId r_center = mob_create(w, unit_params(38.0f, 4.0f, 0xC83E3Bu));
    MobId r_cav    = mob_create(w, unit_params(82.0f, 5.2f, 0x991B1Bu));
    MobId r_arch   = mob_create(w, unit_params(42.0f, 3.8f, 0xEF4444u));
    mob_spawn_rect(w, r_center, 120, region_rect(585.0f, 220.0f, 95.0f, 160.0f), 21u);
    mob_spawn_rect(w, r_cav,     60, region_rect(585.0f,  80.0f, 95.0f, 110.0f), 22u);
    mob_spawn_rect(w, r_arch,    80, region_rect(585.0f, 430.0f, 90.0f, 110.0f), 23u);
    mob_set_faction(w, r_center, 2); mob_set_unit_type(w, r_center, UNIT_INFANTRY);
    mob_set_faction(w, r_cav,    2); mob_set_unit_type(w, r_cav,    UNIT_CAVALRY);
    mob_set_faction(w, r_arch,   2); mob_set_unit_type(w, r_arch,   UNIT_ARCHER);
    mob_set_retreat(w, r_center, vec2(770.0f, 300.0f));
    mob_set_retreat(w, r_cav,    vec2(770.0f, 120.0f));
    mob_set_retreat(w, r_arch,   vec2(770.0f, 480.0f));

    char cmd[640];
    snprintf(cmd, sizeof(cmd),
             "ffmpeg -y -loglevel error -f rawvideo -pix_fmt rgb24 -s %dx%d -r 25 -i - "
             "-c:v libx264 -pix_fmt yuv420p -movflags +faststart \"%s\"",
             dw, dh, out_mp4);
    FILE *ff = popen(cmd, "w");
    uint8_t *buf = malloc((size_t)dw * (size_t)dh * 3u);
    if (!ff || !buf) return 1;

    int step = 0;
    const float PI = 3.14159265f;

    const int total_turns = ai_mode ? 5 : 4;
    for (int turn = 1; turn <= total_turns; ++turn) {
        world_wego_clear_orders(w, 0);
        if (ai_mode) {
            world_wego_ai_plan(w, 1, GEN_TACTICIAN, 0.25f);
            world_wego_ai_plan(w, 2, GEN_AGGRESSIVE, 0.30f);
            printf("=== TURN %d (Blue: %s vs Red: %s) ===\n",
                   turn, ai_general_style_name(GEN_TACTICIAN), ai_general_style_name(GEN_AGGRESSIVE));
            int n_ord = world_wego_order_count(w);
            for (int oi = 0; oi < n_ord; ++oi) {
                WegoOrder o;
                if (!world_wego_order_info(w, oi, &o) || !o.active) continue;
                printf("  %s mob=%d -> %s + %s @ (%.0f, %.0f) delay=%.1fs\n",
                       o.faction == 1 ? "BLUE" : "RED ",
                       o.mob_id, shape_str(o.shape), drill_str(o.doctrine),
                       o.anchor.x, o.anchor.y, o.delay_s);
            }
        } else if (turn == 1) {
            /* BLUE Turn 1: Center Roman Rotate onto hill, North Hollow Square Brace, South Cav delayed flank */
            WegoOrder b1 = make_order(1, CMD_NONE, b_center, vec2(375.0f, 300.0f), 0.0f, FORM_LINE, 12.0f, 4, DRILL_ROTATE_RANKS, 0.0f);
            WegoOrder b2 = make_order(1, CMD_NONE, b_north,  vec2(290.0f, 145.0f), 0.0f, FORM_SQUARE, 0.0f, 3, DRILL_BRACE, 0.0f);
            WegoOrder b3 = make_order(1, CMD_NONE, b_cav,    vec2(420.0f, 475.0f), -0.15f, FORM_WEDGE, 0.0f, 0, DRILL_PUSH, 1.0f);
            world_wego_queue_order(w, &b1);
            world_wego_queue_order(w, &b2);
            world_wego_queue_order(w, &b3);

            /* RED Turn 1 (blind!): Center Shock Push, North Cav Wedge charges Blue North, South Archers Skirmish */
            WegoOrder r1 = make_order(2, CMD_NONE, r_center, vec2(415.0f, 300.0f), PI, FORM_LINE, 12.0f, 4, DRILL_PUSH, 0.0f);
            WegoOrder r2 = make_order(2, CMD_NONE, r_cav,    vec2(305.0f, 145.0f), PI, FORM_WEDGE, 0.0f, 0, DRILL_PUSH, 0.0f);
            WegoOrder r3 = make_order(2, CMD_NONE, r_arch,   vec2(520.0f, 450.0f), PI + 0.15f, FORM_SKIRMISH, 14.0f, 2, DRILL_SKIRMISH, 0.0f);
            world_wego_queue_order(w, &r1);
            world_wego_queue_order(w, &r2);
            world_wego_queue_order(w, &r3);
        } else if (turn == 2) {
            /* Turn 2: Blue Cav swings into Red's flank/archers; Red Cav wheels into Blue Center's rear */
            WegoOrder b1 = make_order(1, CMD_NONE, b_center, vec2(392.0f, 300.0f), 0.0f, FORM_LINE, 11.0f, 4, DRILL_ROTATE_RANKS, 0.0f);
            WegoOrder b2 = make_order(1, CMD_NONE, b_north,  vec2(320.0f, 175.0f), 0.45f, FORM_SQUARE, 0.0f, 3, DRILL_BRACE, 0.0f);
            WegoOrder b3 = make_order(1, CMD_NONE, b_cav,    vec2(530.0f, 415.0f), -0.55f, FORM_WEDGE, 0.0f, 0, DRILL_PUSH, 0.0f);
            world_wego_queue_order(w, &b1);
            world_wego_queue_order(w, &b2);
            world_wego_queue_order(w, &b3);

            WegoOrder r1 = make_order(2, CMD_NONE, r_center, vec2(400.0f, 300.0f), PI, FORM_LINE, 11.0f, 4, DRILL_PUSH, 0.0f);
            WegoOrder r2 = make_order(2, CMD_NONE, r_cav,    vec2(340.0f, 225.0f), 2.35f, FORM_WEDGE, 0.0f, 0, DRILL_PUSH, 0.0f);
            WegoOrder r3 = make_order(2, CMD_NONE, r_arch,   vec2(575.0f, 360.0f), PI, FORM_SKIRMISH, 12.0f, 2, DRILL_SKIRMISH, 0.0f);
            world_wego_queue_order(w, &r1);
            world_wego_queue_order(w, &r2);
            world_wego_queue_order(w, &r3);
        } else if (turn == 3) {
            /* Turn 3: Blue Cav crashes into Red Center's rear; Blue North reforms into Line to counterattack */
            WegoOrder b1 = make_order(1, CMD_NONE, b_center, vec2(405.0f, 300.0f), 0.0f, FORM_LINE, 10.0f, 4, DRILL_ROTATE_RANKS, 0.0f);
            WegoOrder b2 = make_order(1, CMD_NONE, b_north,  vec2(375.0f, 225.0f), 0.65f, FORM_LINE, 9.0f, 3, DRILL_PUSH, 0.0f);
            WegoOrder b3 = make_order(1, CMD_NONE, b_cav,    vec2(455.0f, 310.0f), -2.45f, FORM_WEDGE, 0.0f, 0, DRILL_PUSH, 0.0f);
            world_wego_queue_order(w, &b1);
            world_wego_queue_order(w, &b2);
            world_wego_queue_order(w, &b3);

            WegoOrder r1 = make_order(2, CMD_NONE, r_center, vec2(415.0f, 300.0f), PI, FORM_SQUARE, 0.0f, 3, DRILL_BRACE, 0.0f);
            WegoOrder r2 = make_order(2, CMD_NONE, r_cav,    vec2(435.0f, 210.0f), 0.85f, FORM_WEDGE, 0.0f, 0, DRILL_PUSH, 0.0f);
            WegoOrder r3 = make_order(2, CMD_NONE, r_arch,   vec2(610.0f, 300.0f), PI, FORM_SKIRMISH, 12.0f, 2, DRILL_SKIRMISH, 0.0f);
            world_wego_queue_order(w, &r1);
            world_wego_queue_order(w, &r2);
            world_wego_queue_order(w, &r3);
        } else {
            /* Turn 4: Final encirclement press */
            WegoOrder b1 = make_order(1, CMD_NONE, b_center, vec2(430.0f, 300.0f), 0.0f, FORM_LINE, 10.0f, 3, DRILL_PUSH, 0.0f);
            WegoOrder b2 = make_order(1, CMD_NONE, b_north,  vec2(420.0f, 255.0f), 0.55f, FORM_LINE, 9.0f, 3, DRILL_PUSH, 0.0f);
            WegoOrder b3 = make_order(1, CMD_NONE, b_cav,    vec2(520.0f, 300.0f), 0.0f, FORM_WEDGE, 0.0f, 0, DRILL_PUSH, 0.0f);
            world_wego_queue_order(w, &b1);
            world_wego_queue_order(w, &b2);
            world_wego_queue_order(w, &b3);

            WegoOrder r1 = make_order(2, CMD_NONE, r_center, vec2(445.0f, 300.0f), PI, FORM_RING, 0.0f, 3, DRILL_BRACE, 0.0f);
            WegoOrder r2 = make_order(2, CMD_NONE, r_cav,    vec2(475.0f, 260.0f), 2.6f, FORM_WEDGE, 0.0f, 0, DRILL_PUSH, 0.0f);
            world_wego_queue_order(w, &r1);
            world_wego_queue_order(w, &r2);
        }

        /* Show Blue's blind plan (0.5s), then Red's blind plan (0.5s), then commit simultaneously! */
        world_wego_set_phase(w, WEGO_PLAN_BLUE, turn, 0);
        emit_frame(ff, buf, dw, dh, w, step, 12);
        world_wego_set_phase(w, WEGO_PLAN_RED, turn, 0);
        emit_frame(ff, buf, dw, dh, w, step, 12);

        world_wego_commit(w);
        const int turn_steps = 480; /* 4.8 s simultaneous resolution */
        for (int s = 0; s < turn_steps; ++s) {
            world_wego_set_phase(w, WEGO_RESOLVE, turn, turn_steps - s);
            world_step(w);
            step++;
            if ((s % skip) == 0) {
                emit_frame(ff, buf, dw, dh, w, step, 1);
            }
        }
        if (ai_mode) {
            int ba = 0, br = 0, bd = 0, ra = 0, rr = 0, rd = 0;
            world_faction_stats(w, 1, &ba, &br, &bd);
            world_faction_stats(w, 2, &ra, &rr, &rd);
            printf("  End Turn %d: Blue %d active/%d rout/%d dead (rots=%u) | Red %d active/%d rout/%d dead\n",
                   turn, ba, br, bd, mob_rotation_count(w, b_center), ra, rr, rd);
        }
    }

    int ba = 0, br = 0, bd = 0, ra = 0, rr = 0, rd = 0;
    world_faction_stats(w, 1, &ba, &br, &bd);
    world_faction_stats(w, 2, &ra, &rr, &rd);
    printf("WEGO %d-TURN %s DONE (8x skip): Blue %d active/%d routing/%d dead (rots=%u) | Red %d active/%d routing/%d dead | crossings=%u nan=%u\n",
           total_turns, ai_mode ? "AI-VS-AI" : "DEMO",
           ba, br, bd, mob_rotation_count(w, b_center), ra, rr, rd,
           world_wall_crossings(w), world_nan_events(w));

    free(buf);
    pclose(ff);
    world_destroy(w);
    return 0;
}
