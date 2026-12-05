#include "scenario.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

struct Scenario {
    char name[32];
    char title[80];
    char caption[180];
    int crowd0;
    float ahead;
    float behind;
    float spark[96];
    int spark_n;
};

static int name_is(const char *name, const char *want) {
    return name && strcmp(name, want) == 0;
}

static int env_int(const char *key, int fallback) {
    const char *v = getenv(key);
    if (!v || !v[0]) return fallback;
    return atoi(v);
}

static void build_war_shukai(World *w, Scenario *sc, uint32_t seed);

static MobParams params_of(float v0, float tau, float r0, float r1, float A, float B,
                           float panic, float aggression, float cohesion, uint32_t colour) {
    MobParams p;
    p.v0 = v0;
    p.tau = tau;
    p.r_min = r0;
    p.r_max = r1;
    p.A = A;
    p.B = B;
    p.panic = panic;
    p.aggression = aggression;
    p.cohesion = cohesion;
    p.colour = colour;
    return p;
}

static int first_agent(World *w, MobId id) {
    Swarm *s = world_swarm(w);
    for (size_t i = 0; i < s->count; ++i) {
        if (world_agent_mob(w, i) == id) return (int)i;
    }
    return -1;
}

static void set_copy(Scenario *sc, const char *title, const char *caption) {
    snprintf(sc->title, sizeof(sc->title), "%s", title);
    snprintf(sc->caption, sizeof(sc->caption), "%s", caption);
}

Scenario *scenario_begin(World *world, const char *name, uint32_t seed) {
    if (!world) return NULL;
    if (!name || !name[0]) name = "war_shukai";
    Scenario *sc = calloc(1, sizeof(*sc));
    if (!sc) return NULL;
    snprintf(sc->name, sizeof(sc->name), "%s", name);
    if (name_is(name, "war_shukai")) {
        build_war_shukai(world, sc, seed);
    } else {
        fprintf(stderr, "Unknown scenario '%s' (available: war_shukai)\n", name);
        free(sc);
        return NULL;
    }
    if (!sc->title[0]) set_copy(sc, name, name);
    Swarm *swarm = world_swarm(world);
    for (size_t i = 0; i < swarm->count; ++i) {
        if (swarm->r[i] * 2.0f > CELL_DIM) {
            fprintf(stderr, "Agent %zu radius %.1f exceeds CELL_DIM\n", i, swarm->r[i]);
            free(sc);
            return NULL;
        }
    }
    return sc;
}

void scenario_free(Scenario *scenario) {
    free(scenario);
}

const char *scenario_name(const Scenario *scenario) {
    return scenario ? scenario->name : "";
}

void scenario_after_step(Scenario *sc, World *w, int step) {
    if (!sc || !w) return;
    int b_act = 0, b_rt = 0, b_dead = 0;
    int r_act = 0, r_rt = 0, r_dead = 0;
    world_faction_stats(w, 1, &b_act, &b_rt, &b_dead);
    world_faction_stats(w, 2, &r_act, &r_rt, &r_dead);
    sc->ahead = (float)b_act;
    sc->behind = (float)r_act;
    if ((step % 20) == 0 && sc->spark_n < 96) {
        int tot = b_act + r_act;
        sc->spark[sc->spark_n++] = tot > 0 ? 100.0f * (float)b_act / (float)tot : 50.0f;
    }
}

void scenario_csv_header(const Scenario *sc, FILE *fp) {
    if (!fp || !sc) return;
    fprintf(fp, "step,agents,nan,wall_crossings,overlap_peak\n");
}

void scenario_csv_row(Scenario *sc, World *w, int step, FILE *fp) {
    if (!fp || !sc || !w) return;
    Swarm *s = world_swarm(w);
    fprintf(fp, "%d,%zu,%u,%u,%.5f\n",
            step, s->count, world_nan_events(w), world_wall_crossings(w), world_overlap_peak(w));
}

void scenario_report(const Scenario *sc, const World *w, FILE *fp) {
    if (!fp || !sc || !w) return;
    uint64_t hash = world_state_hash(w);
    int b_act = 0, b_rt = 0, b_dead = 0;
    int r_act = 0, r_rt = 0, r_dead = 0;
    world_faction_stats(w, 1, &b_act, &b_rt, &b_dead);
    world_faction_stats(w, 2, &r_act, &r_rt, &r_dead);
    int kcap = world_king_captured(w, 1) ? 1 : (world_king_captured(w, 2) ? 2 : 0);
    fprintf(fp,
            "RESULT %s n=%zu king_captured=%d blue_active=%d blue_routing=%d blue_dead=%d red_active=%d red_routing=%d red_dead=%d crossings=%u nan=%u hash=%llu\n",
            sc->name, world_swarm((World *)w)->count, kcap,
            b_act, b_rt, b_dead, r_act, r_rt, r_dead,
            world_wall_crossings(w), world_nan_events(w), (unsigned long long)hash);
}

static void build_war_shukai(World *w, Scenario *sc, uint32_t seed) {
    world_set_gravity(w, 0.0f);
    int total_n = env_int("SWARM_N", 2200);
    if (total_n < 400) total_n = 400;
    float S = (total_n > 3200) ? 8.5f : 11.0f; /* 800x600 = 73x55 m battlefield */

    char title[80];
    snprintf(title, sizeof(title), "Shukai Plains Combined Arms (%d Soldiers)", total_n);
    set_copy(sc, title,
             "Elastic shield wall, 2.5D hilltop archers, heavy cavalry wedges & reactive reserve.");

    world_set_evac_physics(w, 1, 3, S);
    world_set_contact(w, 1.1e5f, 2400.0f, 0.55f, 2.0e5f);
    world_set_wall_social(w, 300.0f, 0.07f);
    world_set_ttc(w, 1, 1.4f, 2.5f, 2.2f);
    world_set_fov(w, 100.0f, 1);
    world_set_panic_contagion(w, 1);
    world_enable_combat(w, 1);
    world_enable_terrain(w, 1, 0.72f, 0.90f);

    /* Undulating 2.5D Shukai Plains: North Archer Ridge (2.5 m) + South Cavalry Rise (1.9 m) */
    int fw = world_flow_width();
    int fh = world_flow_height();
    for (int cy = 0; cy < fh; ++cy) {
        for (int cx = 0; cx < fw; ++cx) {
            float x = ((float)cx + 0.5f) * 8.0f;
            float y = ((float)cy + 0.5f) * 8.0f;
            /* North-West ridge for Blue archers */
            float dx1 = (x - 270.0f) / 130.0f;
            float dy1 = (y - 115.0f) / 72.0f;
            float h1 = 2.55f * expf(-(dx1 * dx1 + dy1 * dy1));
            /* North-East ridge for Red archers */
            float dx2 = (x - 535.0f) / 130.0f;
            float dy2 = (y - 120.0f) / 72.0f;
            float h2 = 2.35f * expf(-(dx2 * dx2 + dy2 * dy2));
            /* Southern gentle rise for heavy cavalry clash */
            float dx3 = (x - 400.0f) / 190.0f;
            float dy3 = (y - 490.0f) / 85.0f;
            float h3 = 1.85f * expf(-(dx3 * dx3 + dy3 * dy3));
            world_set_height(w, cx, cy, h1 + h2 + h3);
        }
    }

    int half = total_n / 2;
    int inf_center = (int)(half * 0.44f);
    int arch_n     = (int)(half * 0.13f);
    int cav_n      = (int)(half * 0.11f);
    int flank_n    = (int)(half * 0.16f);
    int guard_n    = 24;

    /* ==================== BLUE ARMY (WEST — DEFENSIVE COMBINED ARMS) ==================== */
    MobParams b_inf_p = params_of(2.15f * S, 0.45f, 0.22f * S, 0.24f * S,
                                  2.2f * S, 0.06f * S, 0.0f, 1.0f, 0.0f, 0x2B59C3u);
    /* 1. Elastic Center Shield Wall (bends under Red push + AI_HOLD_COUNTER wheels vs flankers) */
    MobId b_center = mob_create(w, b_inf_p);
    mob_spawn_rect(w, b_center, (size_t)inf_center, region_rect(225.0f, 210.0f, 120.0f, 180.0f), seed + 1u);
    mob_assign_masses(w, b_center, 80.0f, 94.0f);
    mob_set_faction(w, b_center, 1);
    mob_set_formation(w, b_center, vec2(345.0f, 300.0f), 0.0f, 30, 0.66f);
    mob_set_formation_flex(w, b_center, 4.6f);
    mob_set_tactical_ai(w, b_center, AI_HOLD_COUNTER);
    mob_set_retreat(w, b_center, vec2(35.0f, 300.0f));

    /* 2. Blue Northern Hilltop Archers (2.5D high-ground plunging fire!) */
    MobParams b_arch_p = b_inf_p;
    b_arch_p.colour = 0x38BDF8u;
    MobId b_arch = mob_create(w, b_arch_p);
    mob_spawn_rect(w, b_arch, (size_t)arch_n, region_rect(210.0f, 80.0f, 110.0f, 75.0f), seed + 7u);
    mob_assign_masses(w, b_arch, 66.0f, 78.0f);
    mob_set_faction(w, b_arch, 1);
    mob_set_unit_type(w, b_arch, UNIT_ARCHER);
    mob_set_formation(w, b_arch, vec2(290.0f, 118.0f), 0.35f, 20, 0.78f);
    mob_set_retreat(w, b_arch, vec2(35.0f, 110.0f));

    /* 3. Blue Southern Heavy Cavalry Wing (counter-charging Red's southern flank!) */
    MobParams b_cav_p = b_inf_p;
    b_cav_p.v0 = 5.6f * S;
    b_cav_p.colour = 0x1D4ED8u;
    MobId b_cav = mob_create(w, b_cav_p);
    mob_spawn_rect(w, b_cav, (size_t)cav_n, region_rect(145.0f, 435.0f, 130.0f, 95.0f), seed + 13u);
    mob_set_faction(w, b_cav, 1);
    mob_set_unit_type(w, b_cav, UNIT_CAVALRY);
    Vec2 bc_wps[3] = { vec2(385.0f, 485.0f), vec2(560.0f, 440.0f), vec2(665.0f, 300.0f) };
    mob_set_waypoints(w, b_cav, bc_wps, 3, 0);
    mob_set_target_king(w, b_cav, 2);
    mob_set_approach(w, b_cav, 24.0f, 60.0f);
    mob_set_retreat(w, b_cav, vec2(35.0f, 485.0f));

    /* 4. Blue Reactive Reserve Corps (AI_RESERVE: plugs breaches or rescues the Blue King!) */
    MobParams b_res_p = b_inf_p;
    b_res_p.v0 = 2.65f * S;
    b_res_p.colour = 0x60A5FAu;
    MobId b_res = mob_create(w, b_res_p);
    mob_spawn_rect(w, b_res, (size_t)flank_n, region_rect(135.0f, 240.0f, 75.0f, 120.0f), seed + 19u);
    mob_assign_masses(w, b_res, 82.0f, 96.0f);
    mob_set_faction(w, b_res, 1);
    mob_set_formation(w, b_res, vec2(195.0f, 300.0f), 0.0f, 16, 0.72f);
    mob_set_tactical_ai(w, b_res, AI_RESERVE);
    mob_set_approach(w, b_res, 22.0f, 55.0f);
    mob_set_retreat(w, b_res, vec2(35.0f, 300.0f));

    /* 5. Blue King + Royal Guard Ring */
    MobParams bk_p = b_inf_p;
    bk_p.v0 = 1.75f * S;
    bk_p.colour = 0x1E3A8Au;
    MobId bk_mob = mob_create(w, bk_p);
    world_place_in_mob(w, bk_mob, 0.30f * S, 95.0f, 300.0f);
    int b_king = first_agent(w, bk_mob);
    mob_set_faction(w, bk_mob, 1);
    if (b_king >= 0) world_set_agent_role(w, (size_t)b_king, ROLE_KING, 260.0f, 95.0f, 0.30f * S);
    mob_set_goal(w, bk_mob, vec2(95.0f, 300.0f));
    mob_set_approach(w, bk_mob, 10.0f, 28.0f);
    mob_set_retreat(w, bk_mob, vec2(35.0f, 300.0f));

    MobId b_guard = mob_create(w, b_inf_p);
    mob_spawn_disc(w, b_guard, (size_t)guard_n, region_disc(95.0f, 300.0f, 34.0f), seed + 23u);
    mob_assign_masses(w, b_guard, 88.0f, 102.0f);
    mob_set_faction(w, b_guard, 1);
    mob_set_formation(w, b_guard, vec2(95.0f, 300.0f), 0.0f, 12, 0.68f);
    mob_set_formation_shape(w, b_guard, FORM_RING, b_king, 0.0f);
    mob_set_retreat(w, b_guard, vec2(35.0f, 300.0f));

    /* ==================== RED ARMY (EAST — HAMMER & ANVIL COMBINED ARMS) ==================== */
    MobParams r_inf_p = params_of(2.40f * S, 0.45f, 0.22f * S, 0.24f * S,
                                  2.2f * S, 0.06f * S, 0.0f, 1.0f, 0.0f, 0xD1495Bu);
    /* 1. Red Heavy Center Infantry Assault (drives into Blue's elastic shield wall) */
    MobId r_center = mob_create(w, r_inf_p);
    mob_spawn_rect(w, r_center, (size_t)inf_center, region_rect(445.0f, 200.0f, 130.0f, 200.0f), seed + 31u);
    mob_assign_masses(w, r_center, 78.0f, 92.0f);
    mob_set_faction(w, r_center, 2);
    mob_set_goal(w, r_center, vec2(305.0f, 300.0f));
    mob_set_approach(w, r_center, 28.0f, 70.0f);
    mob_set_retreat(w, r_center, vec2(765.0f, 300.0f));

    /* 2. Red Northern Ridge Stormers (assault Blue's hilltop archers!) */
    MobParams r_flank_p = r_inf_p;
    r_flank_p.v0 = 2.75f * S;
    r_flank_p.colour = 0xE76F51u;
    MobId r_north = mob_create(w, r_flank_p);
    mob_spawn_rect(w, r_north, (size_t)flank_n, region_rect(455.0f, 75.0f, 115.0f, 95.0f), seed + 37u);
    mob_assign_masses(w, r_north, 74.0f, 88.0f);
    mob_set_faction(w, r_north, 2);
    Vec2 rn_wps[2] = { vec2(285.0f, 115.0f), vec2(150.0f, 250.0f) };
    mob_set_waypoints(w, r_north, rn_wps, 2, 0);
    mob_set_target_king(w, r_north, 1);
    mob_set_approach(w, r_north, 22.0f, 55.0f);
    mob_set_retreat(w, r_north, vec2(765.0f, 110.0f));

    /* 3. Red Hilltop Archers (covering fire from East ridge) */
    MobParams r_arch_p = r_inf_p;
    r_arch_p.colour = 0xF59E0Bu;
    MobId r_arch = mob_create(w, r_arch_p);
    mob_spawn_rect(w, r_arch, (size_t)arch_n, region_rect(575.0f, 95.0f, 90.0f, 80.0f), seed + 43u);
    mob_assign_masses(w, r_arch, 66.0f, 78.0f);
    mob_set_faction(w, r_arch, 2);
    mob_set_unit_type(w, r_arch, UNIT_ARCHER);
    mob_set_formation(w, r_arch, vec2(575.0f, 130.0f), 2.78f, 18, 0.78f);
    mob_set_retreat(w, r_arch, vec2(765.0f, 120.0f));

    /* 4. Red Southern Heavy Cavalry Wedge + General (hunting Blue's flank & King!) */
    MobParams r_cav_p = r_inf_p;
    r_cav_p.v0 = 5.8f * S;
    r_cav_p.colour = 0xB91C1Cu;
    MobId r_gen_mob = mob_create(w, r_cav_p);
    world_place_in_mob(w, r_gen_mob, 0.34f * S, 515.0f, 480.0f);
    int r_gen = first_agent(w, r_gen_mob);
    mob_set_faction(w, r_gen_mob, 2);
    mob_set_unit_type(w, r_gen_mob, UNIT_CAVALRY);
    if (r_gen >= 0) world_set_agent_role(w, (size_t)r_gen, ROLE_LEADER, 480.0f, 460.0f, 0.36f * S);
    Vec2 rc_wps[3] = { vec2(405.0f, 485.0f), vec2(235.0f, 445.0f), vec2(115.0f, 300.0f) };
    mob_set_waypoints(w, r_gen_mob, rc_wps, 3, 0);
    mob_set_target_king(w, r_gen_mob, 1);
    mob_set_approach(w, r_gen_mob, 14.0f, 35.0f);
    mob_set_retreat(w, r_gen_mob, vec2(765.0f, 480.0f));

    MobId r_cav = mob_create(w, r_cav_p);
    mob_spawn_rect(w, r_cav, (size_t)cav_n, region_rect(525.0f, 430.0f, 135.0f, 100.0f), seed + 53u);
    mob_set_faction(w, r_cav, 2);
    mob_set_unit_type(w, r_cav, UNIT_CAVALRY);
    mob_set_waypoints(w, r_cav, rc_wps, 3, 0);
    mob_set_target_king(w, r_cav, 1);
    mob_set_approach(w, r_cav, 24.0f, 60.0f);
    mob_set_retreat(w, r_cav, vec2(765.0f, 480.0f));

    /* 5. Red King + Royal Guard Ring */
    MobParams rk_p = r_inf_p;
    rk_p.v0 = 1.75f * S;
    rk_p.colour = 0x991B1Bu;
    MobId rk_mob = mob_create(w, rk_p);
    world_place_in_mob(w, rk_mob, 0.30f * S, 695.0f, 300.0f);
    int r_king = first_agent(w, rk_mob);
    mob_set_faction(w, rk_mob, 2);
    if (r_king >= 0) world_set_agent_role(w, (size_t)r_king, ROLE_KING, 260.0f, 95.0f, 0.30f * S);
    mob_set_goal(w, rk_mob, vec2(695.0f, 300.0f));
    mob_set_approach(w, rk_mob, 10.0f, 28.0f);
    mob_set_retreat(w, rk_mob, vec2(765.0f, 300.0f));

    MobId r_guard = mob_create(w, r_inf_p);
    mob_spawn_disc(w, r_guard, (size_t)guard_n, region_disc(695.0f, 300.0f, 34.0f), seed + 61u);
    mob_assign_masses(w, r_guard, 88.0f, 102.0f);
    mob_set_faction(w, r_guard, 2);
    mob_set_formation(w, r_guard, vec2(695.0f, 300.0f), 3.14159265f, 12, 0.68f);
    mob_set_formation_shape(w, r_guard, FORM_RING, r_king, 0.0f);
    mob_set_retreat(w, r_guard, vec2(765.0f, 300.0f));

    Swarm *sw = world_swarm(w);
    for (size_t i = 0; i < sw->count; ++i) {
        float zg = 0.0f;
        world_sample_terrain(w, sw->x[i], sw->y[i], &zg, NULL, NULL);
        sw->z[i] = zg;
        sw->theta[i] = (sw->faction[i] == 1) ? 0.0f : 3.14159265f;
    }
    sc->crowd0 = (int)sw->count;
}

void scenario_hud(const Scenario *sc, SceneHud *hud) {
    if (!hud) return;
    memset(hud, 0, sizeof(*hud));
    if (!sc) return;
    snprintf(hud->title, sizeof(hud->title), "%s", sc->title[0] ? sc->title : sc->name);
    snprintf(hud->caption, sizeof(hud->caption), "%s", sc->caption[0] ? sc->caption : sc->name);
    hud->spark_n = sc->spark_n;
    if (hud->spark_n > 96) hud->spark_n = 96;
    memcpy(hud->spark, sc->spark, sizeof(float) * (size_t)hud->spark_n);
    snprintf(hud->a_label, sizeof(hud->a_label), "Blue");
    snprintf(hud->b_label, sizeof(hud->b_label), "Red");
    hud->a = sc->ahead;
    hud->b = sc->behind;
}
