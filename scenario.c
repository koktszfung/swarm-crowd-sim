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
    float S = (total_n > 3200) ? 8.0f : 9.5f; /* 800x600 = 84x63 m battlefield */

    char title[80];
    snprintf(title, sizeof(title), "Shukai Plains Combined Arms (%d Soldiers)", total_n);
    set_copy(sc, title,
             "Symmetric combined arms: shield walls, 2.5D hilltop archers, heavy cavalry wings & reserves.");

    world_set_evac_physics(w, 1, 3, S);
    world_set_contact(w, 1.1e5f, 4800.0f, 0.65f, 2.2e5f);
    world_set_wall_social(w, 300.0f, 0.07f);
    world_set_ttc(w, 1, 1.4f, 2.5f, 2.2f);
    world_set_fov(w, 100.0f, 1);
    world_set_panic_contagion(w, 1);
    world_enable_combat(w, 1);
    world_enable_terrain(w, 1, 0.72f, 0.90f);

    /* Symmetric 2.5D Shukai Plains: Twin North Archer Ridges (2.45 m) + South Cavalry Rise (1.85 m) */
    int fw = world_flow_width();
    int fh = world_flow_height();
    for (int cy = 0; cy < fh; ++cy) {
        for (int cx = 0; cx < fw; ++cx) {
            float x = ((float)cx + 0.5f) * 8.0f;
            float y = ((float)cy + 0.5f) * 8.0f;
            /* North-West ridge for Blue archers */
            float dx1 = (x - 255.0f) / 128.0f;
            float dy1 = (y - 118.0f) / 72.0f;
            float h1 = 2.45f * expf(-(dx1 * dx1 + dy1 * dy1));
            /* North-East ridge for Red archers (exact mirror) */
            float dx2 = (x - 545.0f) / 128.0f;
            float dy2 = (y - 118.0f) / 72.0f;
            float h2 = 2.45f * expf(-(dx2 * dx2 + dy2 * dy2));
            /* Southern gentle rise for heavy cavalry clash */
            float dx3 = (x - 400.0f) / 190.0f;
            float dy3 = (y - 490.0f) / 85.0f;
            float h3 = 1.85f * expf(-(dx3 * dx3 + dy3 * dy3));
            world_set_height(w, cx, cy, h1 + h2 + h3);
        }
    }

    int half = total_n / 2;
    int inf_center = (int)(half * 0.42f);
    int arch_n     = (int)(half * 0.14f);
    int cav_n      = (int)(half * 0.12f);
    int flank_n    = (int)(half * 0.17f);
    int guard_n    = half / 24;
    if (guard_n < 16) guard_n = 16;
    if (guard_n > 42) guard_n = 42;

    /* ==================== BLUE ARMY (WEST) ==================== */
    MobParams b_inf_p = params_of(1.35f * S, 0.55f, 0.22f * S, 0.24f * S,
                                  2.0f * S, 0.06f * S, 0.0f, 1.0f, 0.0f, 0x2B59C3u);
    /* 1. Blue Center Shield Wall */
    MobId b_center = mob_create(w, b_inf_p);
    mob_spawn_rect(w, b_center, (size_t)inf_center, region_rect(235.0f, 195.0f, 95.0f, 210.0f), seed + 1u);
    mob_assign_masses(w, b_center, 85.0f, 95.0f);
    mob_set_faction(w, b_center, 1);
    mob_set_unit_type(w, b_center, UNIT_INFANTRY);
    {
        Vec2 anc = world_clamp_formation_anchor(w, b_center, vec2(325.0f, 300.0f), 0.0f,
                                                FORM_LINE, 26.0f, 0, 0.78f, 4.5f);
        mob_set_formation_auto(w, b_center, anc, 0.0f, FORM_LINE, 26.0f, 0, 0.78f);
    }
    mob_set_doctrine(w, b_center, DRILL_YIELD);
    mob_set_tactical_ai(w, b_center, AI_HOLD_COUNTER);
    mob_set_retreat(w, b_center, vec2(85.0f, 300.0f));

    /* 2. Blue Northern Hilltop Archers */
    MobParams b_arch_p = b_inf_p;
    b_arch_p.v0 = 1.55f * S;
    b_arch_p.colour = 0x38BDF8u;
    MobId b_arch = mob_create(w, b_arch_p);
    mob_spawn_rect(w, b_arch, (size_t)arch_n, region_rect(195.0f, 75.0f, 105.0f, 75.0f), seed + 7u);
    mob_assign_masses(w, b_arch, 70.0f, 80.0f);
    mob_set_faction(w, b_arch, 1);
    mob_set_unit_type(w, b_arch, UNIT_ARCHER);
    {
        Vec2 anc = world_clamp_formation_anchor(w, b_arch, vec2(265.0f, 128.0f), 0.25f,
                                                FORM_SKIRMISH, 18.0f, 0, 0.65f, 4.5f);
        mob_set_formation_auto(w, b_arch, anc, 0.25f, FORM_SKIRMISH, 18.0f, 0, 0.65f);
    }
    mob_set_doctrine(w, b_arch, DRILL_SKIRMISH);
    mob_set_retreat(w, b_arch, vec2(85.0f, 130.0f));

    /* 3. Blue Southern Heavy Cavalry Wing (with mounted Leader embedded inside the mob) */
    MobParams b_cav_p = b_inf_p;
    b_cav_p.v0 = 3.45f * S;
    b_cav_p.tau = 0.85f;
    b_cav_p.colour = 0x1D4ED8u;
    MobId b_cav = mob_create(w, b_cav_p);
    mob_spawn_rect(w, b_cav, (size_t)cav_n, region_rect(170.0f, 415.0f, 115.0f, 95.0f), seed + 13u);
    mob_set_faction(w, b_cav, 1);
    mob_set_unit_type(w, b_cav, UNIT_CAVALRY);
    int b_cav_ldr = first_agent(w, b_cav);
    if (b_cav_ldr >= 0) world_set_agent_role(w, (size_t)b_cav_ldr, ROLE_LEADER, 450.0f, 540.0f, 0.37f * S);
    {
        Vec2 anc = world_clamp_formation_anchor(w, b_cav, vec2(275.0f, 460.0f), 0.0f,
                                                FORM_WEDGE, 0.0f, 0, 1.05f, 4.5f);
        mob_set_formation_auto(w, b_cav, anc, 0.0f, FORM_WEDGE, 0.0f, 0, 1.05f);
    }
    mob_set_retreat(w, b_cav, vec2(85.0f, 460.0f));

    /* 4. Blue Reserve / Flank Corps */
    MobParams b_res_p = b_inf_p;
    b_res_p.v0 = 1.45f * S;
    b_res_p.colour = 0x60A5FAu;
    MobId b_res = mob_create(w, b_res_p);
    mob_spawn_rect(w, b_res, (size_t)flank_n, region_rect(140.0f, 225.0f, 68.0f, 150.0f), seed + 19u);
    mob_assign_masses(w, b_res, 84.0f, 94.0f);
    mob_set_faction(w, b_res, 1);
    mob_set_unit_type(w, b_res, UNIT_INFANTRY);
    {
        Vec2 anc = world_clamp_formation_anchor(w, b_res, vec2(205.0f, 300.0f), 0.0f,
                                                FORM_LINE, 18.0f, 0, 0.78f, 4.5f);
        mob_set_formation_auto(w, b_res, anc, 0.0f, FORM_LINE, 18.0f, 0, 0.78f);
    }
    mob_set_tactical_ai(w, b_res, AI_RESERVE);
    mob_set_retreat(w, b_res, vec2(85.0f, 300.0f));

    /* 5. Blue King + Elite Royal Guard Ring (positioned rear-center, safely away from borders) */
    MobParams bk_p = b_inf_p;
    bk_p.v0 = 1.15f * S;
    bk_p.colour = 0x1E3A8Au;
    MobId bk_mob = mob_create(w, bk_p);
    world_place_in_mob(w, bk_mob, 0.30f * S, 120.0f, 300.0f);
    int b_king = first_agent(w, bk_mob);
    mob_set_faction(w, bk_mob, 1);
    if (b_king >= 0) world_set_agent_role(w, (size_t)b_king, ROLE_KING, 550.0f, 105.0f, 0.30f * S);
    mob_set_goal(w, bk_mob, vec2(120.0f, 300.0f));
    mob_set_approach(w, bk_mob, 10.0f, 28.0f);
    mob_set_retreat(w, bk_mob, vec2(110.0f, 300.0f));

    MobId b_guard = mob_create(w, b_inf_p);
    mob_spawn_disc(w, b_guard, (size_t)guard_n, region_disc(120.0f, 300.0f, 32.0f), seed + 23u);
    mob_assign_masses(w, b_guard, 92.0f, 104.0f);
    mob_set_faction(w, b_guard, 1);
    mob_set_unit_type(w, b_guard, UNIT_INFANTRY);
    {
        Swarm *gs = world_swarm(w);
        for (size_t a = 0; a < gs->count; ++a) {
            if (world_agent_mob(w, a) == b_guard) gs->hp[a] = 210.0f;
        }
    }
    mob_set_formation(w, b_guard, vec2(120.0f, 300.0f), 0.0f, 14, 0.70f);
    mob_set_formation_shape(w, b_guard, FORM_RING, b_king, 0.0f);
    mob_set_doctrine(w, b_guard, DRILL_BRACE);
    mob_set_retreat(w, b_guard, vec2(110.0f, 300.0f));

    /* ==================== RED ARMY (EAST — SYMMETRIC COMBINED ARMS) ==================== */
    MobParams r_inf_p = params_of(1.35f * S, 0.55f, 0.22f * S, 0.24f * S,
                                  2.0f * S, 0.06f * S, 0.0f, 1.0f, 0.0f, 0xD1495Bu);
    /* 1. Red Center Shield Wall */
    MobId r_center = mob_create(w, r_inf_p);
    mob_spawn_rect(w, r_center, (size_t)inf_center, region_rect(470.0f, 195.0f, 95.0f, 210.0f), seed + 31u);
    mob_assign_masses(w, r_center, 85.0f, 95.0f);
    mob_set_faction(w, r_center, 2);
    mob_set_unit_type(w, r_center, UNIT_INFANTRY);
    {
        Vec2 anc = world_clamp_formation_anchor(w, r_center, vec2(475.0f, 300.0f), 3.14159265f,
                                                FORM_LINE, 26.0f, 0, 0.78f, 4.5f);
        mob_set_formation_auto(w, r_center, anc, 3.14159265f, FORM_LINE, 26.0f, 0, 0.78f);
    }
    mob_set_doctrine(w, r_center, DRILL_PUSH);
    mob_set_tactical_ai(w, r_center, AI_HOLD_COUNTER);
    mob_set_retreat(w, r_center, vec2(715.0f, 300.0f));

    /* 2. Red Northern Hilltop Archers (symmetric twin ridge) */
    MobParams r_arch_p = r_inf_p;
    r_arch_p.v0 = 1.55f * S;
    r_arch_p.colour = 0xF59E0Bu;
    MobId r_arch = mob_create(w, r_arch_p);
    mob_spawn_rect(w, r_arch, (size_t)arch_n, region_rect(500.0f, 75.0f, 105.0f, 75.0f), seed + 43u);
    mob_assign_masses(w, r_arch, 70.0f, 80.0f);
    mob_set_faction(w, r_arch, 2);
    mob_set_unit_type(w, r_arch, UNIT_ARCHER);
    {
        Vec2 anc = world_clamp_formation_anchor(w, r_arch, vec2(535.0f, 128.0f), 2.89159265f,
                                                FORM_SKIRMISH, 18.0f, 0, 0.65f, 4.5f);
        mob_set_formation_auto(w, r_arch, anc, 2.89159265f, FORM_SKIRMISH, 18.0f, 0, 0.65f);
    }
    mob_set_doctrine(w, r_arch, DRILL_SKIRMISH);
    mob_set_retreat(w, r_arch, vec2(715.0f, 130.0f));

    /* 3. Red Southern Heavy Cavalry Wing (with mounted Leader embedded inside the mob) */
    MobParams r_cav_p = r_inf_p;
    r_cav_p.v0 = 3.45f * S;
    r_cav_p.tau = 0.85f;
    r_cav_p.colour = 0xB91C1Cu;
    MobId r_cav = mob_create(w, r_cav_p);
    mob_spawn_rect(w, r_cav, (size_t)cav_n, region_rect(515.0f, 415.0f, 115.0f, 95.0f), seed + 53u);
    mob_set_faction(w, r_cav, 2);
    mob_set_unit_type(w, r_cav, UNIT_CAVALRY);
    int r_cav_ldr = first_agent(w, r_cav);
    if (r_cav_ldr >= 0) world_set_agent_role(w, (size_t)r_cav_ldr, ROLE_LEADER, 450.0f, 540.0f, 0.37f * S);
    {
        Vec2 anc = world_clamp_formation_anchor(w, r_cav, vec2(525.0f, 460.0f), 3.14159265f,
                                                FORM_WEDGE, 0.0f, 0, 1.05f, 4.5f);
        mob_set_formation_auto(w, r_cav, anc, 3.14159265f, FORM_WEDGE, 0.0f, 0, 1.05f);
    }
    mob_set_retreat(w, r_cav, vec2(715.0f, 460.0f));

    /* 4. Red Reserve / Flank Corps */
    MobParams r_res_p = r_inf_p;
    r_res_p.v0 = 1.45f * S;
    r_res_p.colour = 0xE76F51u;
    MobId r_res = mob_create(w, r_res_p);
    mob_spawn_rect(w, r_res, (size_t)flank_n, region_rect(592.0f, 225.0f, 68.0f, 150.0f), seed + 37u);
    mob_assign_masses(w, r_res, 84.0f, 94.0f);
    mob_set_faction(w, r_res, 2);
    mob_set_unit_type(w, r_res, UNIT_INFANTRY);
    {
        Vec2 anc = world_clamp_formation_anchor(w, r_res, vec2(595.0f, 300.0f), 3.14159265f,
                                                FORM_LINE, 18.0f, 0, 0.78f, 4.5f);
        mob_set_formation_auto(w, r_res, anc, 3.14159265f, FORM_LINE, 18.0f, 0, 0.78f);
    }
    mob_set_tactical_ai(w, r_res, AI_RESERVE);
    mob_set_retreat(w, r_res, vec2(715.0f, 300.0f));

    /* 5. Red King + Elite Royal Guard Ring (positioned rear-center, safely away from borders) */
    MobParams rk_p = r_inf_p;
    rk_p.v0 = 1.15f * S;
    rk_p.colour = 0x991B1Bu;
    MobId rk_mob = mob_create(w, rk_p);
    world_place_in_mob(w, rk_mob, 0.30f * S, 680.0f, 300.0f);
    int r_king = first_agent(w, rk_mob);
    mob_set_faction(w, rk_mob, 2);
    if (r_king >= 0) world_set_agent_role(w, (size_t)r_king, ROLE_KING, 550.0f, 105.0f, 0.30f * S);
    mob_set_goal(w, rk_mob, vec2(680.0f, 300.0f));
    mob_set_approach(w, rk_mob, 10.0f, 28.0f);
    mob_set_retreat(w, rk_mob, vec2(690.0f, 300.0f));

    MobId r_guard = mob_create(w, r_inf_p);
    mob_spawn_disc(w, r_guard, (size_t)guard_n, region_disc(680.0f, 300.0f, 32.0f), seed + 61u);
    mob_assign_masses(w, r_guard, 92.0f, 104.0f);
    mob_set_faction(w, r_guard, 2);
    mob_set_unit_type(w, r_guard, UNIT_INFANTRY);
    {
        Swarm *gs = world_swarm(w);
        for (size_t a = 0; a < gs->count; ++a) {
            if (world_agent_mob(w, a) == r_guard) gs->hp[a] = 210.0f;
        }
    }
    mob_set_formation(w, r_guard, vec2(680.0f, 300.0f), 3.14159265f, 14, 0.70f);
    mob_set_formation_shape(w, r_guard, FORM_RING, r_king, 0.0f);
    mob_set_doctrine(w, r_guard, DRILL_BRACE);
    mob_set_retreat(w, r_guard, vec2(690.0f, 300.0f));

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
