#include "scenario.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

struct Scenario {
    char name[32];
    char title[80];
    char caption[180];
    ScenarioMeta meta;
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
static void build_war_ridge_assault(World *w, Scenario *sc, uint32_t seed);
static void build_war_choke_pass(World *w, Scenario *sc, uint32_t seed);
static void build_war_hammer_anvil(World *w, Scenario *sc, uint32_t seed);

typedef struct {
    const char *name;
    ScenarioMeta meta;
    void (*build)(World *w, Scenario *sc, uint32_t seed);
} ScenarioDesc;

static const ScenarioDesc SCENARIOS[] = {
    {
        "war_shukai",
        {
            1.0f,
            { ROLE_SYMMETRIC, ROLE_SYMMETRIC },
            0,
            {
                {  48.0f, 56.0f, 360.0f, 544.0f },
                { 440.0f, 56.0f, 752.0f, 544.0f }
            }
        },
        build_war_shukai
    },
    {
        "war_ridge_assault",
        {
            2.0f,
            { ROLE_ATTACKER, ROLE_DEFENDER },
            2,
            {
                {  48.0f, 56.0f, 340.0f, 544.0f },
                { 465.0f, 56.0f, 752.0f, 544.0f }
            }
        },
        build_war_ridge_assault
    },
    {
        "war_choke_pass",
        {
            1.30f,
            { ROLE_ATTACKER, ROLE_DEFENDER },
            2,
            {
                {  48.0f, 56.0f, 345.0f, 544.0f },
                { 455.0f, 56.0f, 752.0f, 544.0f }
            }
        },
        build_war_choke_pass
    },
    {
        "war_hammer_anvil",
        {
            1.0f,
            { ROLE_SYMMETRIC, ROLE_SYMMETRIC },
            0,
            {
                {  48.0f, 56.0f, 345.0f, 544.0f },
                { 455.0f, 56.0f, 752.0f, 544.0f }
            }
        },
        build_war_hammer_anvil
    }
};

static const int SCENARIO_COUNT = (int)(sizeof(SCENARIOS) / sizeof(SCENARIOS[0]));

static Region deploy_rect_to_region(DeployRect r) {
    return region_rect(r.min_x, r.min_y, r.max_x - r.min_x, r.max_y - r.min_y);
}

static void apply_scenario_meta(World *w, const ScenarioMeta *meta) {
    if (!w || !meta) return;
    world_set_deploy_zone(w, 1, deploy_rect_to_region(meta->deploy_rect[0]));
    world_set_deploy_zone(w, 2, deploy_rect_to_region(meta->deploy_rect[1]));
    world_set_faction_role(w, 1, (int)meta->faction_role[0]);
    world_set_faction_role(w, 2, (int)meta->faction_role[1]);
    world_set_timeout_winner(w, meta->timeout_winner);
}

int scenario_count(void) {
    return SCENARIO_COUNT;
}

const char *scenario_name_at(int index) {
    if (index < 0 || index >= SCENARIO_COUNT) return NULL;
    return SCENARIOS[index].name;
}

int scenario_meta_for_name(const char *name, ScenarioMeta *out) {
    if (!name || !out) return 0;
    for (int i = 0; i < SCENARIO_COUNT; ++i) {
        if (name_is(name, SCENARIOS[i].name)) {
            *out = SCENARIOS[i].meta;
            return 1;
        }
    }
    return 0;
}

const ScenarioMeta *scenario_meta(const Scenario *scenario) {
    return scenario ? &scenario->meta : NULL;
}

const char *scenario_outcome_name(int outcome) {
    switch (outcome) {
        case OUTCOME_KING_CAPTURE:     return "king_capture";
        case OUTCOME_ARMY_WIPE:        return "army_wipe";
        case OUTCOME_TIMEOUT_DRAW:     return "timeout_draw";
        case OUTCOME_TIMEOUT_DEFENDER: return "timeout_defender";
        default:                       return "ongoing";
    }
}

int scenario_battle_winner(const Scenario *scenario, const World *world, int timed_out, int *out_outcome) {
    (void)scenario;
    return world_battle_winner(world, timed_out, out_outcome);
}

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
    const ScenarioDesc *desc = NULL;
    for (int i = 0; i < SCENARIO_COUNT; ++i) {
        if (name_is(name, SCENARIOS[i].name)) {
            desc = &SCENARIOS[i];
            break;
        }
    }
    if (!desc) {
        fprintf(stderr, "Unknown scenario '%s' (available:", name);
        for (int i = 0; i < SCENARIO_COUNT; ++i) {
            fprintf(stderr, "%s%s", i == 0 ? " " : ", ", SCENARIOS[i].name);
        }
        fprintf(stderr, ")\n");
        return NULL;
    }
    Scenario *sc = calloc(1, sizeof(*sc));
    if (!sc) return NULL;
    snprintf(sc->name, sizeof(sc->name), "%s", desc->name);
    sc->meta = desc->meta;
    apply_scenario_meta(world, &sc->meta);
    desc->build(world, sc, seed);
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
    int outcome = OUTCOME_ONGOING;
    int winner = scenario_battle_winner(sc, w, 1, &outcome);
    fprintf(fp,
            "RESULT %s n=%zu king_captured=%d winner=%d outcome=%s blue_active=%d blue_routing=%d blue_dead=%d red_active=%d red_routing=%d red_dead=%d crossings=%u nan=%u hash=%llu\n",
            sc->name, world_swarm((World *)w)->count, kcap,
            winner, scenario_outcome_name(outcome),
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
    r_arch_p.colour = 0xA83C2Eu;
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

static void setup_war_physics(World *w, float S) {
    world_set_gravity(w, 0.0f);
    world_set_evac_physics(w, 1, 3, S);
    world_set_contact(w, 1.1e5f, 4800.0f, 0.65f, 2.2e5f);
    world_set_wall_social(w, 300.0f, 0.07f);
    world_set_ttc(w, 1, 1.4f, 2.5f, 2.2f);
    world_set_fov(w, 100.0f, 1);
    world_set_panic_contagion(w, 1);
    world_enable_combat(w, 1);
    world_enable_terrain(w, 1, 0.72f, 0.90f);
}

static void add_wall_box(World *w, float x0, float y0, float x1, float y1) {
    world_add_wall(w, x0, y0, x1, y0);
    world_add_wall(w, x1, y0, x1, y1);
    world_add_wall(w, x1, y1, x0, y1);
    world_add_wall(w, x0, y1, x0, y0);
}

static MobId spawn_war_unit(World *w, uint8_t fac, uint8_t unit_type, int count,
                            float S, uint32_t colour, uint32_t seed,
                            Vec2 want_anchor, float facing,
                            int shape, float frontage_m, int target_ranks, float spacing_m,
                            int doctrine, int ai_mode, Vec2 retreat_pt, int add_leader) {
    if (count < 1) count = 1;
    MobParams p = params_of(1.35f * S, 0.55f, 0.22f * S, 0.24f * S,
                            2.0f * S, 0.06f * S, 0.0f, 1.0f, 0.0f, colour);
    if (unit_type == UNIT_ARCHER) {
        p.v0 = 1.55f * S;
    } else if (unit_type == UNIT_CAVALRY) {
        p.v0 = 3.45f * S;
        p.tau = 0.85f;
    } else if (ai_mode == AI_RESERVE) {
        p.v0 = 1.45f * S;
    }

    Region z;
    world_deploy_zone(w, fac, &z);
    Region spawn_box = region_rect(z.x + 18.0f, z.y + 18.0f,
                                   fmaxf(40.0f, z.w - 36.0f), fmaxf(40.0f, z.h - 36.0f));

    MobId id = mob_create(w, p);
    if (id == MOB_NONE) return MOB_NONE;
    mob_spawn_rect(w, id, (size_t)count, spawn_box, seed);
    if (unit_type == UNIT_ARCHER) mob_assign_masses(w, id, 70.0f, 80.0f);
    else if (unit_type == UNIT_INFANTRY) mob_assign_masses(w, id, 85.0f, 95.0f);
    mob_set_faction(w, id, fac);
    mob_set_unit_type(w, id, unit_type);
    if (add_leader) {
        int ldr = first_agent(w, id);
        if (ldr >= 0) {
            float lrad = (unit_type == UNIT_CAVALRY) ? (0.37f * S) : (0.28f * S);
            float lmass = (unit_type == UNIT_CAVALRY) ? 540.0f : 105.0f;
            world_set_agent_role(w, (size_t)ldr, ROLE_LEADER, 450.0f, lmass, lrad);
        }
    }
    mob_set_doctrine(w, id, doctrine);
    mob_set_formation_flex(w, id, (doctrine == DRILL_ELASTIC_HOLD) ? 5.0f : 0.0f);
    if (ai_mode != AI_NONE) mob_set_tactical_ai(w, id, ai_mode);
    mob_set_retreat(w, id, retreat_pt);

    Vec2 anc = world_clamp_formation_in_zone(w, fac, id, want_anchor, facing,
                                             shape, frontage_m, target_ranks, spacing_m,
                                             2.5f, 1.5f);
    mob_deploy_formation(w, id, anc, facing, shape, frontage_m, target_ranks, spacing_m);
    return id;
}

static void spawn_king_and_guard(World *w, uint8_t fac, int guard_n, float S,
                                 uint32_t king_col, uint32_t guard_col,
                                 Vec2 want_pos, float facing, uint32_t seed) {
    if (guard_n < 16) guard_n = 16;
    if (guard_n > 40) guard_n = 40;
    Region z;
    world_deploy_zone(w, fac, &z);
    float kpad = fmaxf(8.5f * S, 82.0f);
    float kx = fmaxf(z.x + 38.0f, fminf(z.x + z.w - 38.0f, want_pos.x));
    float ky = fmaxf(z.y + 38.0f, fminf(z.y + z.h - 38.0f, want_pos.y));
    kx = fmaxf(kpad, fminf((float)WIN_WIDTH - kpad, kx));
    ky = fmaxf(kpad, fminf((float)WIN_HEIGHT - kpad, ky));

    MobParams inf_p = params_of(1.35f * S, 0.55f, 0.22f * S, 0.24f * S,
                                2.0f * S, 0.06f * S, 0.0f, 1.0f, 0.0f, guard_col);
    MobParams k_p = inf_p;
    k_p.v0 = 1.15f * S;
    k_p.colour = king_col;

    MobId kmob = mob_create(w, k_p);
    world_place_in_mob(w, kmob, 0.30f * S, kx, ky);
    int k_agent = first_agent(w, kmob);
    mob_set_faction(w, kmob, fac);
    if (k_agent >= 0) world_set_agent_role(w, (size_t)k_agent, ROLE_KING, 550.0f, 105.0f, 0.30f * S);
    mob_set_goal(w, kmob, vec2(kx, ky));
    mob_set_approach(w, kmob, 10.0f, 28.0f);
    mob_set_retreat(w, kmob, vec2(kx, ky));

    MobId gmob = mob_create(w, inf_p);
    mob_spawn_disc(w, gmob, (size_t)guard_n, region_disc(kx, ky, 34.0f), seed);
    mob_assign_masses(w, gmob, 92.0f, 104.0f);
    mob_set_faction(w, gmob, fac);
    mob_set_unit_type(w, gmob, UNIT_INFANTRY);
    {
        Swarm *gs = world_swarm(w);
        for (size_t a = 0; a < gs->count; ++a) {
            if (world_agent_mob(w, a) == gmob) gs->hp[a] = 210.0f;
        }
    }
    mob_set_formation(w, gmob, vec2(kx, ky), facing, 14, 0.70f);
    mob_set_formation_shape(w, gmob, FORM_RING, k_agent, 0.0f);
    mob_set_doctrine(w, gmob, DRILL_BRACE);
    mob_set_retreat(w, gmob, vec2(kx, ky));

    /* Clamp the King + Royal Guard ring footprint cleanly inside zone & away from walls */
    Vec2 kclamped = world_clamp_formation_in_zone(w, fac, gmob, vec2(kx, ky), facing,
                                                  FORM_RING, 0.0f, 0, 0.70f, 3.5f, 2.0f);
    mob_set_retreat(w, kmob, kclamped);
    mob_set_retreat(w, gmob, kclamped);
    mob_deploy_formation(w, kmob, kclamped, facing, FORM_LINE, 0.0f, 1, 0.80f);
}

static void finalize_war_agents(World *w, Scenario *sc) {
    Swarm *sw = world_swarm(w);
    for (size_t i = 0; i < sw->count; ++i) {
        float zg = 0.0f;
        world_sample_terrain(w, sw->x[i], sw->y[i], &zg, NULL, NULL);
        sw->z[i] = zg;
    }
    sc->crowd0 = (int)sw->count;
}

/* ============================================================================
 * Asymmetric Scenario 1: war_ridge_assault
 *   Blue Attacker (~1.4x force, West lowland) vs Red Defender (~0.7x force,
 *   elevated Eastern ridge crest). Timeout = Red Defender win (timeout_winner=2).
 * ============================================================================ */
static void build_war_ridge_assault(World *w, Scenario *sc, uint32_t seed) {
    int total_n = env_int("SWARM_N", 2100);
    if (total_n < 400) total_n = 400;
    float S = (total_n > 3200) ? 8.0f : 9.5f;

    char title[80];
    snprintf(title, sizeof(title), "Ridge Assault — Uphill Siege (%d Soldiers)", total_n);
    set_copy(sc, title,
             "Blue (1.4x) assaults uphill vs Red (0.7x) entrenched on an elevated ridge; timeout favors Defender.");
    setup_war_physics(w, S);

    /* Prominent Eastern ridge (3.6m crest along x=555) with gentler flanking saddles */
    int fw = world_flow_width();
    int fh = world_flow_height();
    for (int cy = 0; cy < fh; ++cy) {
        for (int cx = 0; cx < fw; ++cx) {
            float x = ((float)cx + 0.5f) * 8.0f;
            float y = ((float)cy + 0.5f) * 8.0f;
            float dx_r = (x - 560.0f) / 118.0f;
            float dy_r = (y - 300.0f) / 225.0f;
            float ridge = 3.45f * expf(-(dx_r * dx_r + dy_r * dy_r * dy_r * dy_r * 0.55f));
            float dx_n = (x - 545.0f) / 72.0f, dy_n = (y - 175.0f) / 68.0f;
            float dx_s = (x - 545.0f) / 72.0f, dy_s = (y - 425.0f) / 68.0f;
            float knolls = 0.55f * expf(-(dx_n * dx_n + dy_n * dy_n))
                         + 0.55f * expf(-(dx_s * dx_s + dy_s * dy_s));
            float dx_w = (x - 200.0f) / 135.0f, dy_w = (y - 300.0f) / 170.0f;
            float west_swell = 0.40f * expf(-(dx_w * dx_w + dy_w * dy_w));
            world_set_height(w, cx, cy, ridge + knolls + west_swell);
        }
    }

    int blue_n = (int)(total_n * (2.0f / 3.0f)); /* ~1.4x vs 0.7x -> 2:1 ratio */
    int red_n  = total_n - blue_n;
    int b_guard = blue_n / 36;
    if (b_guard < 16) b_guard = 16;
    if (b_guard > 36) b_guard = 36;
    int r_guard = red_n / 24;
    if (r_guard < 16) r_guard = 16;
    if (r_guard > 32) r_guard = 32;

    int b_comb = blue_n - b_guard - 1;
    int b_main = (int)(b_comb * 0.36f);
    int b_nflk = (int)(b_comb * 0.21f);
    int b_res  = (int)(b_comb * 0.16f);
    int b_cav  = (int)(b_comb * 0.15f);
    int b_arc  = b_comb - b_main - b_nflk - b_res - b_cav;

    int r_comb = red_n - r_guard - 1;
    int r_main = (int)(r_comb * 0.44f);
    int r_res  = (int)(r_comb * 0.24f);
    int r_arc1 = (int)(r_comb * 0.16f);
    int r_arc2 = r_comb - r_main - r_res - r_arc1;

    /* BLUE ATTACKER (West Lowland) */
    spawn_war_unit(w, 1, UNIT_INFANTRY, b_main, S, 0x2B59C3u, seed + 1u,
                   vec2(325.0f, 300.0f), 0.0f, FORM_LINE, 24.0f, 0, 0.78f,
                   DRILL_PUSH, AI_HOLD_COUNTER, vec2(85.0f, 300.0f), 0);
    spawn_war_unit(w, 1, UNIT_INFANTRY, b_nflk, S, 0x3B82F6u, seed + 7u,
                   vec2(305.0f, 118.0f), 0.12f, FORM_LINE, 15.0f, 0, 0.78f,
                   DRILL_PUSH, AI_HOLD_COUNTER, vec2(85.0f, 125.0f), 0);
    spawn_war_unit(w, 1, UNIT_INFANTRY, b_res, S, 0x60A5FAu, seed + 13u,
                   vec2(200.0f, 295.0f), 0.0f, FORM_LINE, 15.0f, 0, 0.78f,
                   DRILL_ELASTIC_HOLD, AI_RESERVE, vec2(85.0f, 300.0f), 0);
    spawn_war_unit(w, 1, UNIT_CAVALRY, b_cav, S, 0x1D4ED8u, seed + 19u,
                   vec2(275.0f, 485.0f), -0.12f, FORM_WEDGE, 0.0f, 0, 1.05f,
                   DRILL_NONE, AI_NONE, vec2(85.0f, 475.0f), 1);
    spawn_war_unit(w, 1, UNIT_ARCHER, b_arc, S, 0x38BDF8u, seed + 23u,
                   vec2(175.0f, 130.0f), 0.12f, FORM_SKIRMISH, 18.0f, 4, 0.72f,
                   DRILL_SKIRMISH, AI_NONE, vec2(85.0f, 150.0f), 0);
    spawn_king_and_guard(w, 1, b_guard, S, 0x1E3A8Au, 0x2B59C3u,
                         vec2(96.0f, 300.0f), 0.0f, seed + 29u);

    /* RED DEFENDER (Eastern Ridge Crest) */
    spawn_war_unit(w, 2, UNIT_INFANTRY, r_main, S, 0xD1495Bu, seed + 31u,
                   vec2(520.0f, 300.0f), 3.14159265f, FORM_LINE, 20.0f, 0, 0.78f,
                   DRILL_BRACE, AI_HOLD_COUNTER, vec2(700.0f, 300.0f), 0);
    spawn_war_unit(w, 2, UNIT_INFANTRY, r_res, S, 0xE76F51u, seed + 37u,
                   vec2(605.0f, 300.0f), 3.14159265f, FORM_LINE, 14.0f, 0, 0.78f,
                   DRILL_ROTATE_RANKS, AI_RESERVE, vec2(700.0f, 300.0f), 0);
    spawn_war_unit(w, 2, UNIT_ARCHER, r_arc1, S, 0xA83C2Eu, seed + 43u,
                   vec2(550.0f, 155.0f), 2.95f, FORM_SKIRMISH, 14.0f, 3, 0.72f,
                   DRILL_SKIRMISH, AI_NONE, vec2(700.0f, 160.0f), 0);
    spawn_war_unit(w, 2, UNIT_ARCHER, r_arc2, S, 0xA83C2Eu, seed + 47u,
                   vec2(550.0f, 445.0f), -2.95f, FORM_SKIRMISH, 14.0f, 3, 0.72f,
                   DRILL_SKIRMISH, AI_NONE, vec2(700.0f, 440.0f), 0);
    spawn_king_and_guard(w, 2, r_guard, S, 0x991B1Bu, 0xD1495Bu,
                         vec2(700.0f, 300.0f), 3.14159265f, seed + 53u);

    finalize_war_agents(w, sc);
}

/* ============================================================================
 * Asymmetric Scenario 2: war_choke_pass
 *   Impassable gorge walls create a narrow central pass (y=225..375) plus a
 *   narrow secondary Northern flank trail (y=18..118). Red holds the pass and
 *   flanking high ground; Blue attacks with a ~1.3x numerical/shock edge.
 *   Timeout = Red Defender win (timeout_winner=2).
 * ============================================================================ */
static void build_war_choke_pass(World *w, Scenario *sc, uint32_t seed) {
    int total_n = env_int("SWARM_N", 2000);
    if (total_n < 400) total_n = 400;
    float S = (total_n > 3200) ? 8.0f : 9.5f;

    char title[80];
    snprintf(title, sizeof(title), "Gorge Choke Pass (%d Soldiers)", total_n);
    set_copy(sc, title,
             "Central pass & narrow North flank trail: braced choke defense + high-ground archers vs wedge assault.");
    setup_war_physics(w, S);

    /* Closed stone gorge bastions forming main central pass (y=225..375) & narrow North trail (y=14..118) */
    add_wall_box(w, 382.0f, 118.0f, 418.0f, 225.0f); /* North central bastion */
    add_wall_box(w, 382.0f, 375.0f, 418.0f, 584.0f); /* South gorge wall */

    /* Flanking high-ground shoulders East of the pass + gentle command rise */
    int fw = world_flow_width();
    int fh = world_flow_height();
    for (int cy = 0; cy < fh; ++cy) {
        for (int cx = 0; cx < fw; ++cx) {
            float x = ((float)cx + 0.5f) * 8.0f;
            float y = ((float)cy + 0.5f) * 8.0f;
            float dx1 = (x - 505.0f) / 95.0f, dy1 = (y - 175.0f) / 68.0f;
            float h1 = 2.65f * expf(-(dx1 * dx1 + dy1 * dy1));
            float dx2 = (x - 505.0f) / 95.0f, dy2 = (y - 430.0f) / 72.0f;
            float h2 = 2.65f * expf(-(dx2 * dx2 + dy2 * dy2));
            float dx3 = (x - 635.0f) / 120.0f, dy3 = (y - 300.0f) / 140.0f;
            float h3 = 1.45f * expf(-(dx3 * dx3 + dy3 * dy3));
            float dx4 = (x - 245.0f) / 110.0f, dy4 = (y - 460.0f) / 80.0f;
            float h4 = 1.15f * expf(-(dx4 * dx4 + dy4 * dy4));
            world_set_height(w, cx, cy, h1 + h2 + h3 + h4);
        }
    }

    int blue_n = (int)(total_n * 0.565f); /* ~1.30x Attacker edge */
    int red_n  = total_n - blue_n;
    int b_guard = blue_n / 32;
    if (b_guard < 16) b_guard = 16;
    if (b_guard > 34) b_guard = 34;
    int r_guard = red_n / 26;
    if (r_guard < 16) r_guard = 16;
    if (r_guard > 34) r_guard = 34;

    int b_comb = blue_n - b_guard - 1;
    int b_shock = (int)(b_comb * 0.38f);
    int b_north = (int)(b_comb * 0.24f);
    int b_cav   = (int)(b_comb * 0.18f);
    int b_arc   = b_comb - b_shock - b_north - b_cav;

    int r_comb = red_n - r_guard - 1;
    int r_cork  = (int)(r_comb * 0.37f);
    int r_north = (int)(r_comb * 0.20f);
    int r_res   = (int)(r_comb * 0.17f);
    int r_arc1  = (int)(r_comb * 0.13f);
    int r_arc2  = r_comb - r_cork - r_north - r_res - r_arc1;

    /* BLUE ATTACKER (West of Pass) */
    spawn_war_unit(w, 1, UNIT_INFANTRY, b_shock, S, 0x2B59C3u, seed + 1u,
                   vec2(325.0f, 300.0f), 0.0f, FORM_WEDGE, 0.0f, 0, 0.80f,
                   DRILL_PUSH, AI_HOLD_COUNTER, vec2(85.0f, 300.0f), 1);
    spawn_war_unit(w, 1, UNIT_INFANTRY, b_north, S, 0x3B82F6u, seed + 7u,
                   vec2(305.0f, 108.0f), 0.0f, FORM_LINE, 10.0f, 4, 0.78f,
                   DRILL_PUSH, AI_HOLD_COUNTER, vec2(85.0f, 110.0f), 0);
    spawn_war_unit(w, 1, UNIT_CAVALRY, b_cav, S, 0x1D4ED8u, seed + 13u,
                   vec2(265.0f, 465.0f), -0.25f, FORM_WEDGE, 0.0f, 0, 1.05f,
                   DRILL_NONE, AI_NONE, vec2(85.0f, 465.0f), 1);
    spawn_war_unit(w, 1, UNIT_ARCHER, b_arc, S, 0x38BDF8u, seed + 19u,
                   vec2(175.0f, 200.0f), 0.12f, FORM_SKIRMISH, 18.0f, 4, 0.72f,
                   DRILL_SKIRMISH, AI_NONE, vec2(85.0f, 200.0f), 0);
    spawn_king_and_guard(w, 1, b_guard, S, 0x1E3A8Au, 0x2B59C3u,
                         vec2(96.0f, 320.0f), 0.0f, seed + 23u);

    /* RED DEFENDER (Pass Cork + High Ground Archers) */
    spawn_war_unit(w, 2, UNIT_INFANTRY, r_cork, S, 0xD1495Bu, seed + 31u,
                   vec2(505.0f, 300.0f), 3.14159265f, FORM_SQUARE, 0.0f, 3, 0.72f,
                   DRILL_BRACE, AI_HOLD_COUNTER, vec2(700.0f, 300.0f), 0);
    spawn_war_unit(w, 2, UNIT_INFANTRY, r_north, S, 0xE76F51u, seed + 37u,
                   vec2(515.0f, 108.0f), 3.14159265f, FORM_LINE, 10.0f, 4, 0.78f,
                   DRILL_BRACE, AI_HOLD_COUNTER, vec2(700.0f, 110.0f), 0);
    spawn_war_unit(w, 2, UNIT_INFANTRY, r_res, S, 0xEA580Cu, seed + 41u,
                   vec2(632.0f, 300.0f), 3.14159265f, FORM_LINE, 14.0f, 0, 0.78f,
                   DRILL_ROTATE_RANKS, AI_RESERVE, vec2(700.0f, 300.0f), 0);
    spawn_war_unit(w, 2, UNIT_ARCHER, r_arc1, S, 0xA83C2Eu, seed + 43u,
                   vec2(565.0f, 188.0f), 2.75f, FORM_SKIRMISH, 14.0f, 3, 0.72f,
                   DRILL_SKIRMISH, AI_NONE, vec2(700.0f, 190.0f), 0);
    spawn_war_unit(w, 2, UNIT_ARCHER, r_arc2, S, 0xA83C2Eu, seed + 47u,
                   vec2(535.0f, 445.0f), -2.75f, FORM_SKIRMISH, 14.0f, 3, 0.72f,
                   DRILL_SKIRMISH, AI_NONE, vec2(700.0f, 445.0f), 0);
    spawn_king_and_guard(w, 2, r_guard, S, 0x991B1Bu, 0xD1495Bu,
                         vec2(708.0f, 300.0f), 3.14159265f, seed + 53u);

    finalize_war_agents(w, sc);
}

/* ============================================================================
 * Asymmetric Scenario 3: war_hammer_anvil
 *   Asymmetric unit composition on open gently rolling plains: Blue fields a
 *   cavalry-heavy mobile force with lighter infantry screen vs Red's infantry-
 *   heavy braced phalanx + archer core. Symmetric objective (timeout_winner=0).
 * ============================================================================ */
static void build_war_hammer_anvil(World *w, Scenario *sc, uint32_t seed) {
    int total_n = env_int("SWARM_N", 2000);
    if (total_n < 400) total_n = 400;
    float S = (total_n > 3200) ? 8.0f : 9.5f;

    char title[80];
    snprintf(title, sizeof(title), "Hammer & Anvil — Combined Arms (%d Soldiers)", total_n);
    set_copy(sc, title,
             "Blue heavy cavalry wings + light screen vs Red braced phalanx & archer core on rolling plains.");
    setup_war_physics(w, S);

    /* Open, gently rolling terrain for wide cavalry sweeps and phalanx maneuvers */
    int fw = world_flow_width();
    int fh = world_flow_height();
    for (int cy = 0; cy < fh; ++cy) {
        for (int cx = 0; cx < fw; ++cx) {
            float x = ((float)cx + 0.5f) * 8.0f;
            float y = ((float)cy + 0.5f) * 8.0f;
            float dx1 = (x - 415.0f) / 185.0f, dy1 = (y - 300.0f) / 150.0f;
            float h1 = 1.15f * expf(-(dx1 * dx1 + dy1 * dy1));
            float dx2 = (x - 235.0f) / 135.0f, dy2 = (y - 145.0f) / 95.0f;
            float h2 = 1.25f * expf(-(dx2 * dx2 + dy2 * dy2));
            float dx3 = (x - 565.0f) / 135.0f, dy3 = (y - 455.0f) / 95.0f;
            float h3 = 1.25f * expf(-(dx3 * dx3 + dy3 * dy3));
            world_set_height(w, cx, cy, h1 + h2 + h3);
        }
    }

    int blue_n = (int)(total_n * 0.45f); /* Cavalry-heavy mobile force (fewer bodies, higher shock/mass) */
    int red_n  = total_n - blue_n;       /* Infantry-heavy braced phalanx + archer core */
    int b_guard = blue_n / 28;
    if (b_guard < 16) b_guard = 16;
    if (b_guard > 32) b_guard = 32;
    int r_guard = red_n / 30;
    if (r_guard < 16) r_guard = 16;
    if (r_guard > 34) r_guard = 34;

    int b_comb = blue_n - b_guard - 1;
    int b_scr  = (int)(b_comb * 0.44f);
    int b_cav1 = (int)(b_comb * 0.21f);
    int b_cav2 = (int)(b_comb * 0.21f);
    int b_arc  = b_comb - b_scr - b_cav1 - b_cav2;

    int r_comb = red_n - r_guard - 1;
    int r_main = (int)(r_comb * 0.42f);
    int r_sq   = (int)(r_comb * 0.21f);
    int r_res  = (int)(r_comb * 0.18f);
    int r_arc  = r_comb - r_main - r_sq - r_res;

    /* BLUE (Cavalry-Heavy Mobile Force + Light Infantry Screen) */
    spawn_war_unit(w, 1, UNIT_INFANTRY, b_scr, S, 0x2B59C3u, seed + 1u,
                   vec2(325.0f, 300.0f), 0.0f, FORM_LINE, 18.0f, 3, 0.78f,
                   DRILL_ELASTIC_HOLD, AI_HOLD_COUNTER, vec2(85.0f, 300.0f), 0);
    spawn_war_unit(w, 1, UNIT_CAVALRY, b_cav1, S, 0x1D4ED8u, seed + 7u,
                   vec2(265.0f, 128.0f), 0.08f, FORM_WEDGE, 0.0f, 0, 1.05f,
                   DRILL_NONE, AI_NONE, vec2(85.0f, 130.0f), 1);
    spawn_war_unit(w, 1, UNIT_CAVALRY, b_cav2, S, 0x1D4ED8u, seed + 13u,
                   vec2(265.0f, 472.0f), -0.08f, FORM_WEDGE, 0.0f, 0, 1.05f,
                   DRILL_NONE, AI_NONE, vec2(85.0f, 470.0f), 1);
    spawn_war_unit(w, 1, UNIT_ARCHER, b_arc, S, 0x38BDF8u, seed + 19u,
                   vec2(220.0f, 300.0f), 0.0f, FORM_SKIRMISH, 16.0f, 4, 0.72f,
                   DRILL_SKIRMISH, AI_NONE, vec2(85.0f, 300.0f), 0);
    spawn_king_and_guard(w, 1, b_guard, S, 0x1E3A8Au, 0x2B59C3u,
                         vec2(96.0f, 300.0f), 0.0f, seed + 23u);

    /* RED (Infantry-Heavy Braced Phalanx + Anti-Cav Square + Archer Core) */
    spawn_war_unit(w, 2, UNIT_INFANTRY, r_main, S, 0xD1495Bu, seed + 31u,
                   vec2(485.0f, 300.0f), 3.14159265f, FORM_LINE, 18.0f, 0, 0.78f,
                   DRILL_BRACE, AI_HOLD_COUNTER, vec2(700.0f, 300.0f), 0);
    spawn_war_unit(w, 2, UNIT_INFANTRY, r_sq, S, 0xB91C1Cu, seed + 37u,
                   vec2(540.0f, 470.0f), 3.14159265f, FORM_SQUARE, 0.0f, 3, 0.72f,
                   DRILL_BRACE, AI_HOLD_COUNTER, vec2(700.0f, 470.0f), 0);
    spawn_war_unit(w, 2, UNIT_INFANTRY, r_res, S, 0xE76F51u, seed + 41u,
                   vec2(555.0f, 130.0f), 3.14159265f, FORM_LINE, 14.0f, 0, 0.78f,
                   DRILL_ROTATE_RANKS, AI_RESERVE, vec2(700.0f, 135.0f), 0);
    spawn_war_unit(w, 2, UNIT_ARCHER, r_arc, S, 0xA83C2Eu, seed + 47u,
                   vec2(605.0f, 300.0f), 3.14159265f, FORM_SKIRMISH, 16.0f, 4, 0.72f,
                   DRILL_SKIRMISH, AI_NONE, vec2(700.0f, 300.0f), 0);
    spawn_king_and_guard(w, 2, r_guard, S, 0x991B1Bu, 0xD1495Bu,
                         vec2(708.0f, 300.0f), 3.14159265f, seed + 53u);

    finalize_war_agents(w, sc);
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
