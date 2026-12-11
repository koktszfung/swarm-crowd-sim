#include "scenario.h"
#include "common.h"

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
static void build_war_castle_siege(World *w, Scenario *sc, uint32_t seed);
static void build_war_random(World *w, Scenario *sc, uint32_t seed);

typedef struct {
    const char *name;
    ScenarioMeta meta;
    void (*build)(World *w, Scenario *sc, uint32_t seed);
} ScenarioDesc;

/* All scenarios live on the grand 1600x1000 (~168m x 105m) battlefield with >= 58m initial separation
   between opposing deployment zones so archers must advance or contest territory before opening fire. */
static const ScenarioDesc SCENARIOS[] = {
    {
        "war_shukai",
        {
            1.0f,
            { ROLE_SYMMETRIC, ROLE_SYMMETRIC },
            0,
            {
                {   64.0f, 70.0f,  495.0f, 930.0f },
                { 1105.0f, 70.0f, 1536.0f, 930.0f }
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
                {   64.0f, 70.0f,  480.0f, 930.0f },
                { 1090.0f, 70.0f, 1536.0f, 930.0f }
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
                {   64.0f, 70.0f,  480.0f, 930.0f },
                { 1070.0f, 70.0f, 1536.0f, 930.0f }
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
                {   64.0f, 70.0f,  490.0f, 930.0f },
                { 1110.0f, 70.0f, 1536.0f, 930.0f }
            }
        },
        build_war_hammer_anvil
    },
    {
        "war_castle_siege",
        {
            1.55f,
            { ROLE_ATTACKER, ROLE_DEFENDER },
            2,
            {
                {   64.0f, 70.0f,  475.0f, 930.0f },
                { 1065.0f, 95.0f, 1520.0f, 905.0f }
            }
        },
        build_war_castle_siege
    },
    {
        "war_random",
        {
            1.0f,
            { ROLE_SYMMETRIC, ROLE_SYMMETRIC },
            0,
            {
                {   64.0f, 70.0f,  485.0f, 930.0f },
                { 1115.0f, 70.0f, 1536.0f, 930.0f }
            }
        },
        build_war_random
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
    if (name_is(name, "random")) name = "war_random";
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
    if (name_is(name, "random")) name = "war_random";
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

/* ==================== Shared Physics & Landscape Sculpting Helpers ==================== */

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

static float rng_range(uint32_t *rng, float lo, float hi) {
    return lo + (hi - lo) * xorshift32_unit(rng);
}

/* Organic multi-harmonic lake painter: smoothly transitions from shore -> wadeable shallows -> deep water */
static void paint_lake(World *w, float cx, float cy, float rx, float ry, float max_depth, uint32_t seed) {
    uint32_t rng = seed ? seed : 0x5A17u;
    float p1 = rng_range(&rng, 0.0f, 6.28318f);
    float p2 = rng_range(&rng, 0.0f, 6.28318f);
    float p3 = rng_range(&rng, 0.0f, 6.28318f);
    float a1 = rng_range(&rng, 0.10f, 0.22f);
    float a2 = rng_range(&rng, 0.06f, 0.14f);
    float a3 = rng_range(&rng, 0.03f, 0.08f);
    int fw = world_flow_width();
    int fh = world_flow_height();
    for (int y = 0; y < fh; ++y) {
        float wy = ((float)y + 0.5f) * 8.0f;
        for (int x = 0; x < fw; ++x) {
            float wx = ((float)x + 0.5f) * 8.0f;
            float dx = (wx - cx) / fmaxf(12.0f, rx);
            float dy = (wy - cy) / fmaxf(12.0f, ry);
            float ang = atan2f(dy, dx);
            float wobble = 1.0f + a1 * sinf(ang * 2.0f + p1)
                                + a2 * cosf(ang * 3.0f + p2)
                                + a3 * sinf(ang * 5.0f + p3);
            float r = sqrtf(dx * dx + dy * dy) / fmaxf(0.55f, wobble);
            if (r < 1.08f) {
                /* Gently flatten terrain into the lake basin */
                float cur_z = 0.0f;
                world_sample_terrain(w, wx, wy, &cur_z, NULL, NULL);
                float sink = 1.0f - fmaxf(0.0f, fminf(1.0f, (r - 0.80f) / 0.28f));
                world_set_height(w, x, y, cur_z * (1.0f - 0.90f * sink));
            }
            if (r < 1.0f) {
                float t = 1.0f - r;
                /* Smooth cubic shoreline slope: outer ~28% is wadeable shallows, core is deep */
                float depth = max_depth * powf(t, 1.35f) * 1.45f;
                if (depth > max_depth) depth = max_depth;
                float prev = world_water_depth_cell(w, x, y);
                if (depth > prev) world_set_water_depth(w, x, y, depth);
            }
        }
    }
}

/* Carve a dry stone causeway (target_depth=0) or wadeable gravel ford (target_depth~0.38m) across water */
static void carve_ford_band(World *w, float x0, float y0, float x1, float y1,
                            float half_w, float max_depth, int paint_road) {
    int fw = world_flow_width();
    int fh = world_flow_height();
    float vx = x1 - x0, vy = y1 - y0;
    float l2 = vx * vx + vy * vy;
    if (l2 < 1.0f) return;
    for (int y = 0; y < fh; ++y) {
        float wy = ((float)y + 0.5f) * 8.0f;
        for (int x = 0; x < fw; ++x) {
            float wx = ((float)x + 0.5f) * 8.0f;
            float t = ((wx - x0) * vx + (wy - y0) * vy) / l2;
            if (t < 0.0f) t = 0.0f; else if (t > 1.0f) t = 1.0f;
            float px = x0 + vx * t;
            float py = y0 + vy * t;
            float d = hypotf(wx - px, wy - py);
            if (d < half_w) {
                float cur = world_water_depth_cell(w, x, y);
                if (cur > max_depth) {
                    float blend = d / half_w;
                    float nd = max_depth + (cur - max_depth) * (blend * blend * blend);
                    if (d < half_w * 0.72f) nd = max_depth;
                    world_set_water_depth(w, x, y, nd);
                }
                if (paint_road && d < half_w * 0.65f && max_depth <= 0.05f) {
                    world_set_terrain_type(w, x, y, TERRAIN_ROAD);
                }
            }
        }
    }
}

/* Paint a meandering packed campaign road across the battlefield (never overwriting water) */
static void paint_road(World *w, float x0, float x1, float base_y, float amp, float freq, float phase, float half_w) {
    int fw = world_flow_width();
    int fh = world_flow_height();
    for (int y = 0; y < fh; ++y) {
        float wy = ((float)y + 0.5f) * 8.0f;
        for (int x = 0; x < fw; ++x) {
            float wx = ((float)x + 0.5f) * 8.0f;
            if (wx < x0 || wx > x1) continue;
            float ry = base_y + sinf(wx * freq + phase) * amp;
            if (fabsf(wy - ry) <= half_w) {
                if (world_water_depth_cell(w, x, y) <= 0.04f &&
                    world_terrain_type_cell(w, x, y) == TERRAIN_OPEN) {
                    world_set_terrain_type(w, x, y, TERRAIN_ROAD);
                }
            }
        }
    }
}

/* Paint stone courtyard flooring & gently flatten or elevate interior castle ground */
static void paint_castle_courtyard(World *w, float x0, float y0, float x1, float y1, float floor_z) {
    int fw = world_flow_width();
    int fh = world_flow_height();
    for (int y = 0; y < fh; ++y) {
        float wy = ((float)y + 0.5f) * 8.0f;
        if (wy < y0 || wy > y1) continue;
        for (int x = 0; x < fw; ++x) {
            float wx = ((float)x + 0.5f) * 8.0f;
            if (wx < x0 || wx > x1) continue;
            world_set_water_depth(w, x, y, 0.0f);
            world_set_terrain_type(w, x, y, TERRAIN_CASTLE_FLOOR);
            if (floor_z >= 0.0f) {
                float cur = 0.0f;
                world_sample_terrain(w, wx, wy, &cur, NULL, NULL);
                if (floor_z > cur) world_set_height(w, x, y, floor_z);
            }
        }
    }
}

static int point_in_closed_wall_box(const World *w, float x, float y, float pad) {
    const Walls *walls = world_walls((World *)w);
    if (!walls || walls->count < 4) return 0;
    for (size_t i = 0; i + 3 < walls->count; i += 4) {
        float minx = 1e9f, miny = 1e9f, maxx = -1e9f, maxy = -1e9f;
        int ok = 1;
        for (size_t k = 0; k < 4; ++k) {
            float x1 = walls->x1[i + k], y1 = walls->y1[i + k];
            float x2 = walls->x2[i + k], y2 = walls->y2[i + k];
            if (fabsf(y1 - y2) >= 2.0f && fabsf(x1 - x2) >= 2.0f) { ok = 0; break; }
            if (x1 < minx) minx = x1;
            if (x2 < minx) minx = x2;
            if (x1 > maxx) maxx = x1;
            if (x2 > maxx) maxx = x2;
            if (y1 < miny) miny = y1;
            if (y2 < miny) miny = y2;
            if (y1 > maxy) maxy = y1;
            if (y2 > maxy) maxy = y2;
        }
        if (ok && (maxx - minx) >= 6.0f && (maxy - miny) >= 6.0f) {
            if (x >= minx - pad && x <= maxx + pad && y >= miny - pad && y <= maxy + pad) return 1;
        }
    }
    return 0;
}

static int tree_too_close(const World *w, float x, float y, float min_dist) {
    int n = world_tree_count(w);
    float md2 = min_dist * min_dist;
    for (int i = 0; i < n; ++i) {
        WorldTree tr;
        if (world_tree_info(w, i, &tr)) {
            float dx = tr.x - x, dy = tr.y - y;
            if (dx * dx + dy * dy < md2) return 1;
        }
    }
    return 0;
}

/* Plant an organic woodland grove with solid spaced tree trunks + perimeter undergrowth bushes */
static void plant_forest_grove(World *w, float cx, float cy, float rx, float ry,
                               int target_trees, uint8_t dominant_kind, uint32_t *rng) {
    int planted = 0;
    int attempts = target_trees * 10;
    for (int k = 0; k < attempts && planted < target_trees; ++k) {
        float ang = rng_range(rng, 0.0f, 6.2831853f);
        float rad = sqrtf(xorshift32_unit(rng));
        float tx = cx + cosf(ang) * rx * rad;
        float ty = cy + sinf(ang) * ry * rad;
        if (tx < 36.0f || tx > (float)WIN_WIDTH - 36.0f || ty < 36.0f || ty > (float)WIN_HEIGHT - 36.0f) continue;
        if (world_water_depth_at(w, tx, ty) > 0.03f) continue;
        if (point_in_closed_wall_box(w, tx, ty, 22.0f)) continue;
        if (world_point_impassable(w, tx, ty, 24.0f)) continue;
        uint8_t tt = world_terrain_type_at(w, tx, ty);
        if (tt == TERRAIN_ROAD || tt == TERRAIN_CASTLE_FLOOR) continue;
        if (tree_too_close(w, tx, ty, 24.0f)) continue;

        float trunk_r  = rng_range(rng, 3.6f, 5.2f);
        float canopy_r = rng_range(rng, 14.5f, 22.5f);
        uint8_t kind = dominant_kind;
        float u = xorshift32_unit(rng);
        if (u > 0.80f) kind = (uint8_t)((dominant_kind + 1) % 3);
        uint8_t shade = (uint8_t)(xorshift32_u32(rng) & 255u);
        world_add_tree(w, tx, ty, trunk_r, canopy_r, kind, shade);
        planted++;
    }
    /* Scatter mossy undergrowth bushes along grove margins */
    int bush_n = target_trees / 3 + 2;
    for (int k = 0; k < bush_n * 5 && bush_n > 0; ++k) {
        float ang = rng_range(rng, 0.0f, 6.2831853f);
        float rad = rng_range(rng, 0.72f, 1.15f);
        float bx = cx + cosf(ang) * rx * rad;
        float by = cy + sinf(ang) * ry * rad;
        if (bx < 30.0f || bx > (float)WIN_WIDTH - 30.0f || by < 30.0f || by > (float)WIN_HEIGHT - 30.0f) continue;
        if (world_water_depth_at(w, bx, by) > 0.03f) continue;
        if (point_in_closed_wall_box(w, bx, by, 18.0f)) continue;
        if (world_point_impassable(w, bx, by, 18.0f)) continue;
        uint8_t tt = world_terrain_type_at(w, bx, by);
        if (tt == TERRAIN_ROAD || tt == TERRAIN_CASTLE_FLOOR) continue;
        float br = rng_range(rng, 9.5f, 16.0f);
        world_add_bush(w, bx, by, br, rng_range(rng, 0.65f, 0.95f), (uint8_t)(xorshift32_u32(rng) & 255u));
        bush_n--;
    }
}

/* Plant tactical ambush bushes / hedgerows */
static void plant_bush_cluster(World *w, float cx, float cy, float rx, float ry, int count, uint32_t *rng) {
    int planted = 0;
    for (int k = 0; k < count * 6 && planted < count; ++k) {
        float ang = rng_range(rng, 0.0f, 6.2831853f);
        float rad = sqrtf(xorshift32_unit(rng));
        float bx = cx + cosf(ang) * rx * rad;
        float by = cy + sinf(ang) * ry * rad;
        if (bx < 30.0f || bx > (float)WIN_WIDTH - 30.0f || by < 30.0f || by > (float)WIN_HEIGHT - 30.0f) continue;
        if (world_water_depth_at(w, bx, by) > 0.03f) continue;
        if (point_in_closed_wall_box(w, bx, by, 18.0f)) continue;
        if (world_point_impassable(w, bx, by, 18.0f)) continue;
        uint8_t tt = world_terrain_type_at(w, bx, by);
        if (tt == TERRAIN_ROAD || tt == TERRAIN_CASTLE_FLOOR) continue;
        float br = rng_range(rng, 10.5f, 17.5f);
        world_add_bush(w, bx, by, br, rng_range(rng, 0.70f, 1.0f), (uint8_t)(xorshift32_u32(rng) & 255u));
        planted++;
    }
}

/* Construct a full medieval stone castle enclosure on the eastern (or arbitrary) sector:
   outer curtain walls, wide gatehouse opening, optional flank breach, corner & gate towers,
   cobblestone courtyard, and elevated interior archer terraces! */
static void build_castle_fortress(World *w, float x0, float y0, float x1, float y1,
                                  float gate_y, float gate_half_h,
                                  int has_north_breach, int has_south_breach, uint8_t fac) {
    const float wt = 24.0f; /* stone curtain wall thickness */
    const float tr = 24.0f; /* corner & gatehouse round tower radius */

    /* Gently elevated stone citadel plateau with smooth approach ramps through gates */
    int fw = world_flow_width();
    int fh = world_flow_height();
    float cx = 0.5f * (x0 + x1);
    float cy = 0.5f * (y0 + y1);
    float rx = 0.5f * (x1 - x0);
    float ry = 0.5f * (y1 - y0);
    for (int y = 0; y < fh; ++y) {
        float wy = ((float)y + 0.5f) * 8.0f;
        for (int x = 0; x < fw; ++x) {
            float wx = ((float)x + 0.5f) * 8.0f;
            /* Smoothly ramp up from 110px outside walls to 1.45m courtyard plateau + 2.65m flanking terraces */
            float dx = fmaxf(0.0f, fabsf(wx - cx) - rx);
            float dy = fmaxf(0.0f, fabsf(wy - cy) - ry);
            float dist_out = sqrtf(dx * dx + dy * dy);
            float plat = 1.45f * expf(-(dist_out * dist_out) / (115.0f * 115.0f));
            /* Flanking interior elevated archer barbican terraces (North & South of main gate) */
            float tnx = (wx - (x0 + 135.0f)) / 92.0f, tny = (wy - (y0 + 115.0f)) / 78.0f;
            float tsx = (wx - (x0 + 135.0f)) / 92.0f, tsy = (wy - (y1 - 115.0f)) / 78.0f;
            float terraces = 1.45f * expf(-(tnx * tnx + tny * tny))
                           + 1.45f * expf(-(tsx * tsx + tsy * tsy));
            float cur = 0.0f;
            world_sample_terrain(w, wx, wy, &cur, NULL, NULL);
            if (plat + terraces > cur) world_set_height(w, x, y, plat + terraces);
        }
    }

    paint_castle_courtyard(w, x0, y0, x1, y1, -1.0f);

    /* West Front Curtain Wall (split for main central gatehouse + optional north/south breaches) */
    float g0 = gate_y - gate_half_h;
    float g1 = gate_y + gate_half_h;
    if (has_north_breach && g0 - y0 > 180.0f) {
        float b0 = y0 + 62.0f;
        float b1 = b0 + 88.0f;
        world_add_castle_wall(w, x0, y0, x0 + wt, b0, 0);
        world_add_castle_wall(w, x0, b1, x0 + wt, g0, 0);
    } else {
        world_add_castle_wall(w, x0, y0, x0 + wt, g0, 0);
    }
    if (has_south_breach && y1 - g1 > 180.0f) {
        float b1 = y1 - 62.0f;
        float b0 = b1 - 88.0f;
        world_add_castle_wall(w, x0, g1, x0 + wt, b0, 0);
        world_add_castle_wall(w, x0, b1, x0 + wt, y1, 0);
    } else {
        world_add_castle_wall(w, x0, g1, x0 + wt, y1, 0);
    }

    /* North & South Curtain Walls (with narrow postern exit gap near rear or solid curtain) */
    world_add_castle_wall(w, x0 + wt, y0, x1 - wt, y0 + wt, 0);
    world_add_castle_wall(w, x0 + wt, y1 - wt, x1 - wt, y1, 0);

    /* Rear East Curtain Wall (solid backdrop protecting the King's keep) */
    world_add_castle_wall(w, x1 - wt, y0, x1, y1, 1);

    /* 4 Corner Round Towers + 2 Gatehouse Bastion Towers + 2 Inner Keep Square Towers */
    world_add_castle_tower(w, x0 + wt * 0.5f, y0 + wt * 0.5f, tr, 4.2f, 0, fac);
    world_add_castle_tower(w, x0 + wt * 0.5f, y1 - wt * 0.5f, tr, 4.2f, 0, fac);
    world_add_castle_tower(w, x1 - wt * 0.5f, y0 + wt * 0.5f, tr, 4.2f, 0, fac);
    world_add_castle_tower(w, x1 - wt * 0.5f, y1 - wt * 0.5f, tr, 4.2f, 0, fac);

    world_add_castle_tower(w, x0 + wt * 0.5f, g0, tr * 0.92f, 4.6f, 0, fac);
    world_add_castle_tower(w, x0 + wt * 0.5f, g1, tr * 0.92f, 4.6f, 0, fac);

    /* Inner square keep flank towers framing the King's citadel sanctum */
    float kx = x1 - 120.0f;
    world_add_castle_tower(w, kx, cy - 115.0f, 20.0f, 5.0f, 1, fac);
    world_add_castle_tower(w, kx, cy + 115.0f, 20.0f, 5.0f, 1, fac);

    /* Stone approach road leading straight into the gatehouse */
    carve_ford_band(w, x0 - 220.0f, gate_y, x0 + 90.0f, gate_y, 34.0f, 0.0f, 1);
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
    Region spawn_box = region_rect(z.x + 22.0f, z.y + 22.0f,
                                   fmaxf(60.0f, z.w - 44.0f), fmaxf(60.0f, z.h - 44.0f));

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
                                             2.8f, 1.8f);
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
    float kpad = fmaxf(8.5f * S, 86.0f);
    float kx = fmaxf(z.x + 42.0f, fminf(z.x + z.w - 42.0f, want_pos.x));
    float ky = fmaxf(z.y + 42.0f, fminf(z.y + z.h - 42.0f, want_pos.y));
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
    mob_spawn_disc(w, gmob, (size_t)guard_n, region_disc(kx, ky, 36.0f), seed);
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

    /* Clamp the King + Royal Guard ring footprint cleanly inside zone & away from walls/lakes/towers */
    Vec2 kclamped = world_clamp_formation_in_zone(w, fac, gmob, vec2(kx, ky), facing,
                                                  FORM_RING, 0.0f, 0, 0.70f, 3.8f, 2.2f);
    mob_set_retreat(w, kmob, kclamped);
    mob_set_retreat(w, gmob, kclamped);
    mob_deploy_formation(w, kmob, kclamped, facing, FORM_LINE, 0.0f, 1, 0.80f);
}

static void finalize_war_agents(World *w, Scenario *sc) {
    world_rebuild_landscape(w);
    Swarm *sw = world_swarm(w);
    for (size_t i = 0; i < sw->count; ++i) {
        float zg = 0.0f;
        world_sample_terrain(w, sw->x[i], sw->y[i], &zg, NULL, NULL);
        sw->z[i] = zg;
    }
    sc->crowd0 = (int)sw->count;
}

/* ============================================================================
 * Scenario 1: war_shukai (F5) — Shukai Grand Plains (1600x1000 = 168m x 105m)
 * ============================================================================ */
static void build_war_shukai(World *w, Scenario *sc, uint32_t seed) {
    int total_n = env_int("SWARM_N", 2200);
    if (total_n < 400) total_n = 400;
    float S = (total_n > 3200) ? 8.0f : 9.5f;

    char title[80];
    snprintf(title, sizeof(title), "Shukai Grand Plains (%d Soldiers)", total_n);
    set_copy(sc, title,
             "Grand 168m valley: twin archer plateaus, northern mirror lake with ford, flank woods & ambush thickets.");
    setup_war_physics(w, S);

    /* Sweeping symmetric 2.5D valley: twin NW/NE archer plateaus + central ridge + south cavalry highland */
    int fw = world_flow_width();
    int fh = world_flow_height();
    for (int cy = 0; cy < fh; ++cy) {
        for (int cx = 0; cx < fw; ++cx) {
            float x = ((float)cx + 0.5f) * 8.0f;
            float y = ((float)cy + 0.5f) * 8.0f;
            float dx1 = (x - 420.0f) / 185.0f, dy1 = (y - 210.0f) / 115.0f;
            float h1 = 2.95f * expf(-(dx1 * dx1 + dy1 * dy1));
            float dx2 = (x - 1180.0f) / 185.0f, dy2 = (y - 210.0f) / 115.0f;
            float h2 = 2.95f * expf(-(dx2 * dx2 + dy2 * dy2));
            float dx3 = (x - 800.0f) / 300.0f, dy3 = (y - 835.0f) / 135.0f;
            float h3 = 2.15f * expf(-(dx3 * dx3 + dy3 * dy3));
            float dx4 = (x - 800.0f) / 150.0f, dy4 = (y - 525.0f) / 105.0f;
            float h4 = 1.25f * expf(-(dx4 * dx4 + dy4 * dy4));
            world_set_height(w, cx, cy, h1 + h2 + h3 + h4);
        }
    }

    /* Scenic Northern Mirror Lake with a wadeable southern gravel ford */
    paint_lake(w, 800.0f, 185.0f, 138.0f, 88.0f, 1.85f, seed + 101u);
    carve_ford_band(w, 650.0f, 245.0f, 950.0f, 245.0f, 28.0f, 0.36f, 0);

    /* Central winding campaign road */
    paint_road(w, 40.0f, 1560.0f, 520.0f, 44.0f, 0.0055f, 0.4f, 20.0f);

    /* Flanking oak & pine woodland groves + tactical roadside ambush thickets */
    uint32_t lrng = (seed ? seed : 1u) ^ 0x4C11DB7u;
    plant_forest_grove(w, 600.0f, 355.0f, 76.0f, 62.0f, 18, 0, &lrng);
    plant_forest_grove(w, 1000.0f, 355.0f, 76.0f, 62.0f, 18, 0, &lrng);
    plant_forest_grove(w, 570.0f, 825.0f, 88.0f, 72.0f, 22, 1, &lrng);
    plant_forest_grove(w, 1030.0f, 825.0f, 88.0f, 72.0f, 22, 1, &lrng);
    plant_forest_grove(w, 200.0f, 110.0f, 110.0f, 60.0f, 16, 2, &lrng);
    plant_forest_grove(w, 1400.0f, 110.0f, 110.0f, 60.0f, 16, 2, &lrng);
    plant_bush_cluster(w, 720.0f, 440.0f, 64.0f, 34.0f, 10, &lrng);
    plant_bush_cluster(w, 880.0f, 440.0f, 64.0f, 34.0f, 10, &lrng);
    plant_bush_cluster(w, 800.0f, 675.0f, 110.0f, 44.0f, 14, &lrng);
    world_rebuild_landscape(w);

    int half = total_n / 2;
    int guard_n = half / 24;
    if (guard_n < 16) guard_n = 16;
    if (guard_n > 40) guard_n = 40;
    int comb = half - guard_n - 1;
    int inf_center = (int)(comb * 0.44f);
    int arch_n     = (int)(comb * 0.16f);
    int cav_n      = (int)(comb * 0.14f);
    int flank_n    = comb - inf_center - arch_n - cav_n;

    /* BLUE ARMY (West — x=140..445, >= 65m away from Red!) */
    spawn_war_unit(w, 1, UNIT_INFANTRY, inf_center, S, 0x2B59C3u, seed + 1u,
                   vec2(430.0f, 500.0f), 0.0f, FORM_LINE, 28.0f, 0, 0.78f,
                   DRILL_ELASTIC_HOLD, AI_HOLD_COUNTER, vec2(120.0f, 500.0f), 0);
    spawn_war_unit(w, 1, UNIT_ARCHER, arch_n, S, 0x38BDF8u, seed + 7u,
                   vec2(385.0f, 225.0f), 0.15f, FORM_SKIRMISH, 18.0f, 4, 0.72f,
                   DRILL_SKIRMISH, AI_NONE, vec2(120.0f, 225.0f), 0);
    spawn_war_unit(w, 1, UNIT_CAVALRY, cav_n, S, 0x1D4ED8u, seed + 13u,
                   vec2(380.0f, 770.0f), -0.08f, FORM_WEDGE, 0.0f, 0, 1.05f,
                   DRILL_NONE, AI_NONE, vec2(120.0f, 770.0f), 1);
    spawn_war_unit(w, 1, UNIT_INFANTRY, flank_n, S, 0x60A5FAu, seed + 19u,
                   vec2(280.0f, 500.0f), 0.0f, FORM_LINE, 18.0f, 0, 0.78f,
                   DRILL_ROTATE_RANKS, AI_RESERVE, vec2(120.0f, 500.0f), 0);
    spawn_king_and_guard(w, 1, guard_n, S, 0x1E3A8Au, 0x2B59C3u,
                         vec2(165.0f, 500.0f), 0.0f, seed + 23u);

    /* RED ARMY (East — exact mirror x=1155..1460) */
    spawn_war_unit(w, 2, UNIT_INFANTRY, inf_center, S, 0xD1495Bu, seed + 31u,
                   vec2(1170.0f, 500.0f), 3.14159265f, FORM_LINE, 28.0f, 0, 0.78f,
                   DRILL_PUSH, AI_HOLD_COUNTER, vec2(1480.0f, 500.0f), 0);
    spawn_war_unit(w, 2, UNIT_ARCHER, arch_n, S, 0xA83C2Eu, seed + 43u,
                   vec2(1215.0f, 225.0f), 2.99159265f, FORM_SKIRMISH, 18.0f, 4, 0.72f,
                   DRILL_SKIRMISH, AI_NONE, vec2(1480.0f, 225.0f), 0);
    spawn_war_unit(w, 2, UNIT_CAVALRY, cav_n, S, 0xB91C1Cu, seed + 53u,
                   vec2(1220.0f, 770.0f), -3.06159265f, FORM_WEDGE, 0.0f, 0, 1.05f,
                   DRILL_NONE, AI_NONE, vec2(1480.0f, 770.0f), 1);
    spawn_war_unit(w, 2, UNIT_INFANTRY, flank_n, S, 0xE76F51u, seed + 37u,
                   vec2(1320.0f, 500.0f), 3.14159265f, FORM_LINE, 18.0f, 0, 0.78f,
                   DRILL_ROTATE_RANKS, AI_RESERVE, vec2(1480.0f, 500.0f), 0);
    spawn_king_and_guard(w, 2, guard_n, S, 0x991B1Bu, 0xD1495Bu,
                         vec2(1435.0f, 500.0f), 3.14159265f, seed + 61u);

    finalize_war_agents(w, sc);
}

/* ============================================================================
 * Scenario 2: war_ridge_assault (F6) — Ironcrest Ridge Siege
 * ============================================================================ */
static void build_war_ridge_assault(World *w, Scenario *sc, uint32_t seed) {
    int total_n = env_int("SWARM_N", 2100);
    if (total_n < 400) total_n = 400;
    float S = (total_n > 3200) ? 8.0f : 9.5f;

    char title[80];
    snprintf(title, sizeof(title), "Ironcrest Ridge Assault (%d Soldiers)", total_n);
    set_copy(sc, title,
             "Blue (2x) climbs wooded foothills to storm Red's 4m fortified eastern ridge & tarn lake flank.");
    setup_war_physics(w, S);

    int fw = world_flow_width();
    int fh = world_flow_height();
    for (int cy = 0; cy < fh; ++cy) {
        for (int cx = 0; cx < fw; ++cx) {
            float x = ((float)cx + 0.5f) * 8.0f;
            float y = ((float)cy + 0.5f) * 8.0f;
            float dx_r = (x - 1175.0f) / 205.0f;
            float dy_r = (y - 500.0f) / 365.0f;
            float ridge = 3.85f * expf(-(dx_r * dx_r + dy_r * dy_r * dy_r * dy_r * 0.55f));
            float dx_n = (x - 1145.0f) / 115.0f, dy_n = (y - 265.0f) / 105.0f;
            float dx_s = (x - 1145.0f) / 115.0f, dy_s = (y - 735.0f) / 105.0f;
            float knolls = 0.65f * expf(-(dx_n * dx_n + dy_n * dy_n))
                         + 0.65f * expf(-(dx_s * dx_s + dy_s * dy_s));
            float dx_w = (x - 360.0f) / 210.0f, dy_w = (y - 500.0f) / 260.0f;
            float west_swell = 0.65f * expf(-(dx_w * dx_w + dy_w * dy_w));
            world_set_height(w, cx, cy, ridge + knolls + west_swell);
        }
    }

    /* Mountain tarn lake anchoring southern flank + stone watchtowers guarding the ridge flanks */
    paint_lake(w, 860.0f, 845.0f, 155.0f, 92.0f, 1.90f, seed + 201u);
    carve_ford_band(w, 720.0f, 780.0f, 1020.0f, 780.0f, 26.0f, 0.38f, 0);
    world_add_castle_tower(w, 1095.0f, 190.0f, 22.0f, 4.4f, 0, 2);
    world_add_castle_tower(w, 1095.0f, 810.0f, 22.0f, 4.4f, 0, 2);

    paint_road(w, 40.0f, 1540.0f, 500.0f, 32.0f, 0.0045f, 0.0f, 20.0f);

    /* Wooded western foothill cover belts (shielding attackers from long-range plunging fire) */
    uint32_t lrng = (seed ? seed : 1u) ^ 0x91E10DA5u;
    plant_forest_grove(w, 690.0f, 285.0f, 105.0f, 92.0f, 28, 1, &lrng);
    plant_forest_grove(w, 665.0f, 645.0f, 98.0f, 82.0f, 24, 1, &lrng);
    plant_forest_grove(w, 935.0f, 120.0f, 110.0f, 58.0f, 18, 1, &lrng);
    plant_bush_cluster(w, 855.0f, 410.0f, 75.0f, 50.0f, 12, &lrng);
    plant_bush_cluster(w, 865.0f, 595.0f, 75.0f, 50.0f, 12, &lrng);
    world_rebuild_landscape(w);

    int blue_n = (int)(total_n * (2.0f / 3.0f));
    int red_n  = total_n - blue_n;
    int b_guard = blue_n / 36; if (b_guard < 16) b_guard = 16; if (b_guard > 36) b_guard = 36;
    int r_guard = red_n / 24;  if (r_guard < 16) r_guard = 16; if (r_guard > 32) r_guard = 32;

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
                   vec2(420.0f, 500.0f), 0.0f, FORM_LINE, 26.0f, 0, 0.78f,
                   DRILL_PUSH, AI_HOLD_COUNTER, vec2(120.0f, 500.0f), 0);
    spawn_war_unit(w, 1, UNIT_INFANTRY, b_nflk, S, 0x3B82F6u, seed + 7u,
                   vec2(395.0f, 220.0f), 0.12f, FORM_LINE, 16.0f, 0, 0.78f,
                   DRILL_PUSH, AI_HOLD_COUNTER, vec2(120.0f, 220.0f), 0);
    spawn_war_unit(w, 1, UNIT_INFANTRY, b_res, S, 0x60A5FAu, seed + 13u,
                   vec2(265.0f, 500.0f), 0.0f, FORM_LINE, 16.0f, 0, 0.78f,
                   DRILL_ELASTIC_HOLD, AI_RESERVE, vec2(120.0f, 500.0f), 0);
    spawn_war_unit(w, 1, UNIT_CAVALRY, b_cav, S, 0x1D4ED8u, seed + 19u,
                   vec2(375.0f, 785.0f), -0.10f, FORM_WEDGE, 0.0f, 0, 1.05f,
                   DRILL_NONE, AI_NONE, vec2(120.0f, 785.0f), 1);
    spawn_war_unit(w, 1, UNIT_ARCHER, b_arc, S, 0x38BDF8u, seed + 23u,
                   vec2(250.0f, 250.0f), 0.10f, FORM_SKIRMISH, 18.0f, 4, 0.72f,
                   DRILL_SKIRMISH, AI_NONE, vec2(120.0f, 260.0f), 0);
    spawn_king_and_guard(w, 1, b_guard, S, 0x1E3A8Au, 0x2B59C3u,
                         vec2(148.0f, 500.0f), 0.0f, seed + 29u);

    /* RED DEFENDER (Eastern 4m Ridge Crest) */
    spawn_war_unit(w, 2, UNIT_INFANTRY, r_main, S, 0xD1495Bu, seed + 31u,
                   vec2(1150.0f, 500.0f), 3.14159265f, FORM_LINE, 22.0f, 0, 0.78f,
                   DRILL_BRACE, AI_HOLD_COUNTER, vec2(1440.0f, 500.0f), 0);
    spawn_war_unit(w, 2, UNIT_INFANTRY, r_res, S, 0xE76F51u, seed + 37u,
                   vec2(1285.0f, 500.0f), 3.14159265f, FORM_LINE, 15.0f, 0, 0.78f,
                   DRILL_ROTATE_RANKS, AI_RESERVE, vec2(1440.0f, 500.0f), 0);
    spawn_war_unit(w, 2, UNIT_ARCHER, r_arc1, S, 0xA83C2Eu, seed + 43u,
                   vec2(1185.0f, 275.0f), 2.95f, FORM_SKIRMISH, 14.0f, 3, 0.72f,
                   DRILL_SKIRMISH, AI_NONE, vec2(1440.0f, 275.0f), 0);
    spawn_war_unit(w, 2, UNIT_ARCHER, r_arc2, S, 0xA83C2Eu, seed + 47u,
                   vec2(1185.0f, 725.0f), -2.95f, FORM_SKIRMISH, 14.0f, 3, 0.72f,
                   DRILL_SKIRMISH, AI_NONE, vec2(1440.0f, 725.0f), 0);
    spawn_king_and_guard(w, 2, r_guard, S, 0x991B1Bu, 0xD1495Bu,
                         vec2(1430.0f, 500.0f), 3.14159265f, seed + 53u);

    finalize_war_agents(w, sc);
}

/* ============================================================================
 * Scenario 3: war_choke_pass (F7) — Gorge & Lake Defile
 * ============================================================================ */
static void build_war_choke_pass(World *w, Scenario *sc, uint32_t seed) {
    int total_n = env_int("SWARM_N", 2000);
    if (total_n < 400) total_n = 400;
    float S = (total_n > 3200) ? 8.0f : 9.5f;

    char title[80];
    snprintf(title, sizeof(title), "Gorge & Lake Defile (%d Soldiers)", total_n);
    set_copy(sc, title,
             "Canyon monoliths & deep alpine lake form a central pass, wooded north trail & southern ford.");
    setup_war_physics(w, S);

    /* Monumental natural rock gorge bastions forming central pass (y=385..615) & North trail (y=24..185) */
    add_wall_box(w, 765.0f, 185.0f, 835.0f, 385.0f); /* North central gorge cliff */
    add_wall_box(w, 765.0f, 615.0f, 835.0f, 765.0f); /* South central gorge cliff */

    /* Deep alpine lake anchoring the southern canyon mouth with a narrow wadeable lakeside ford at very bottom */
    paint_lake(w, 800.0f, 855.0f, 175.0f, 100.0f, 2.0f, seed + 301u);
    carve_ford_band(w, 620.0f, 948.0f, 980.0f, 948.0f, 30.0f, 0.40f, 0);

    /* Flanking high-ground shoulders East of the pass + command rise */
    int fw = world_flow_width();
    int fh = world_flow_height();
    for (int cy = 0; cy < fh; ++cy) {
        for (int cx = 0; cx < fw; ++cx) {
            float x = ((float)cx + 0.5f) * 8.0f;
            float y = ((float)cy + 0.5f) * 8.0f;
            float dx1 = (x - 1030.0f) / 145.0f, dy1 = (y - 300.0f) / 115.0f;
            float h1 = 2.95f * expf(-(dx1 * dx1 + dy1 * dy1));
            float dx2 = (x - 1030.0f) / 145.0f, dy2 = (y - 690.0f) / 115.0f;
            float h2 = 2.95f * expf(-(dx2 * dx2 + dy2 * dy2));
            float dx3 = (x - 1290.0f) / 195.0f, dy3 = (y - 500.0f) / 210.0f;
            float h3 = 1.65f * expf(-(dx3 * dx3 + dy3 * dy3));
            float dx4 = (x - 490.0f) / 180.0f, dy4 = (y - 740.0f) / 130.0f;
            float h4 = 1.35f * expf(-(dx4 * dx4 + dy4 * dy4));
            float cur = 0.0f;
            world_sample_terrain(w, x, y, &cur, NULL, NULL);
            if (world_water_depth_cell(w, cx, cy) < 0.05f) {
                world_set_height(w, cx, cy, fmaxf(cur, h1 + h2 + h3 + h4));
            }
        }
    }

    paint_road(w, 40.0f, 1560.0f, 500.0f, 18.0f, 0.004f, 0.0f, 22.0f);

    uint32_t lrng = (seed ? seed : 1u) ^ 0x243F6A88u;
    plant_forest_grove(w, 650.0f, 115.0f, 120.0f, 58.0f, 22, 1, &lrng);
    plant_forest_grove(w, 955.0f, 115.0f, 120.0f, 58.0f, 22, 1, &lrng);
    plant_forest_grove(w, 575.0f, 680.0f, 95.0f, 82.0f, 20, 0, &lrng);
    plant_bush_cluster(w, 655.0f, 435.0f, 65.0f, 38.0f, 10, &lrng);
    plant_bush_cluster(w, 655.0f, 565.0f, 65.0f, 38.0f, 10, &lrng);
    world_rebuild_landscape(w);

    int blue_n = (int)(total_n * 0.565f);
    int red_n  = total_n - blue_n;
    int b_guard = blue_n / 32; if (b_guard < 16) b_guard = 16; if (b_guard > 34) b_guard = 34;
    int r_guard = red_n / 26;  if (r_guard < 16) r_guard = 16; if (r_guard > 34) r_guard = 34;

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
                   vec2(420.0f, 500.0f), 0.0f, FORM_WEDGE, 0.0f, 0, 0.80f,
                   DRILL_PUSH, AI_HOLD_COUNTER, vec2(120.0f, 500.0f), 1);
    spawn_war_unit(w, 1, UNIT_INFANTRY, b_north, S, 0x3B82F6u, seed + 7u,
                   vec2(400.0f, 145.0f), 0.0f, FORM_LINE, 12.0f, 4, 0.78f,
                   DRILL_PUSH, AI_HOLD_COUNTER, vec2(120.0f, 150.0f), 0);
    spawn_war_unit(w, 1, UNIT_CAVALRY, b_cav, S, 0x1D4ED8u, seed + 13u,
                   vec2(355.0f, 755.0f), -0.20f, FORM_WEDGE, 0.0f, 0, 1.05f,
                   DRILL_NONE, AI_NONE, vec2(120.0f, 755.0f), 1);
    spawn_war_unit(w, 1, UNIT_ARCHER, b_arc, S, 0x38BDF8u, seed + 19u,
                   vec2(260.0f, 345.0f), 0.10f, FORM_SKIRMISH, 18.0f, 4, 0.72f,
                   DRILL_SKIRMISH, AI_NONE, vec2(120.0f, 345.0f), 0);
    spawn_king_and_guard(w, 1, b_guard, S, 0x1E3A8Au, 0x2B59C3u,
                         vec2(148.0f, 515.0f), 0.0f, seed + 23u);

    /* RED DEFENDER (Pass Cork + High Ground Archers) */
    spawn_war_unit(w, 2, UNIT_INFANTRY, r_cork, S, 0xD1495Bu, seed + 31u,
                   vec2(1130.0f, 500.0f), 3.14159265f, FORM_SQUARE, 0.0f, 3, 0.72f,
                   DRILL_BRACE, AI_HOLD_COUNTER, vec2(1440.0f, 500.0f), 0);
    spawn_war_unit(w, 2, UNIT_INFANTRY, r_north, S, 0xE76F51u, seed + 37u,
                   vec2(1145.0f, 145.0f), 3.14159265f, FORM_LINE, 12.0f, 4, 0.78f,
                   DRILL_BRACE, AI_HOLD_COUNTER, vec2(1440.0f, 150.0f), 0);
    spawn_war_unit(w, 2, UNIT_INFANTRY, r_res, S, 0xEA580Cu, seed + 41u,
                   vec2(1300.0f, 500.0f), 3.14159265f, FORM_LINE, 15.0f, 0, 0.78f,
                   DRILL_ROTATE_RANKS, AI_RESERVE, vec2(1440.0f, 500.0f), 0);
    spawn_war_unit(w, 2, UNIT_ARCHER, r_arc1, S, 0xA83C2Eu, seed + 43u,
                   vec2(1180.0f, 310.0f), 2.85f, FORM_SKIRMISH, 14.0f, 3, 0.72f,
                   DRILL_SKIRMISH, AI_NONE, vec2(1440.0f, 310.0f), 0);
    spawn_war_unit(w, 2, UNIT_ARCHER, r_arc2, S, 0xA83C2Eu, seed + 47u,
                   vec2(1180.0f, 695.0f), -2.85f, FORM_SKIRMISH, 14.0f, 3, 0.72f,
                   DRILL_SKIRMISH, AI_NONE, vec2(1440.0f, 695.0f), 0);
    spawn_king_and_guard(w, 2, r_guard, S, 0x991B1Bu, 0xD1495Bu,
                         vec2(1440.0f, 500.0f), 3.14159265f, seed + 53u);

    finalize_war_agents(w, sc);
}

/* ============================================================================
 * Scenario 4: war_hammer_anvil (F8) — Emerald Steppe & Groves
 * ============================================================================ */
static void build_war_hammer_anvil(World *w, Scenario *sc, uint32_t seed) {
    int total_n = env_int("SWARM_N", 2000);
    if (total_n < 400) total_n = 400;
    float S = (total_n > 3200) ? 8.0f : 9.5f;

    char title[80];
    snprintf(title, sizeof(title), "Emerald Steppe — Hammer & Anvil (%d Soldiers)", total_n);
    set_copy(sc, title,
             "Sweeping cavalry steppe broken by oak copses (cavalry traps!), ambush hedgerows & steppe lake.");
    setup_war_physics(w, S);

    int fw = world_flow_width();
    int fh = world_flow_height();
    for (int cy = 0; cy < fh; ++cy) {
        for (int cx = 0; cx < fw; ++cx) {
            float x = ((float)cx + 0.5f) * 8.0f;
            float y = ((float)cy + 0.5f) * 8.0f;
            float dx1 = (x - 815.0f) / 290.0f, dy1 = (y - 500.0f) / 230.0f;
            float h1 = 1.45f * expf(-(dx1 * dx1 + dy1 * dy1));
            float dx2 = (x - 450.0f) / 220.0f, dy2 = (y - 230.0f) / 150.0f;
            float h2 = 1.65f * expf(-(dx2 * dx2 + dy2 * dy2));
            float dx3 = (x - 1150.0f) / 220.0f, dy3 = (y - 770.0f) / 150.0f;
            float h3 = 1.65f * expf(-(dx3 * dx3 + dy3 * dy3));
            world_set_height(w, cx, cy, h1 + h2 + h3);
        }
    }

    /* Scenic marshy steppe pond on the northern border + scattered infantry sanctuary oak copses */
    paint_lake(w, 825.0f, 145.0f, 140.0f, 75.0f, 1.55f, seed + 401u);
    paint_road(w, 40.0f, 1560.0f, 500.0f, 52.0f, 0.0042f, 1.1f, 20.0f);

    uint32_t lrng = (seed ? seed : 1u) ^ 0x85A308D3u;
    plant_forest_grove(w, 725.0f, 355.0f, 72.0f, 58.0f, 16, 0, &lrng);
    plant_forest_grove(w, 915.0f, 650.0f, 76.0f, 60.0f, 16, 2, &lrng);
    plant_forest_grove(w, 600.0f, 845.0f, 92.0f, 64.0f, 18, 0, &lrng);
    plant_forest_grove(w, 1020.0f, 855.0f, 92.0f, 64.0f, 18, 2, &lrng);
    plant_bush_cluster(w, 650.0f, 500.0f, 68.0f, 40.0f, 10, &lrng);
    plant_bush_cluster(w, 955.0f, 475.0f, 68.0f, 40.0f, 10, &lrng);
    world_rebuild_landscape(w);

    int blue_n = (int)(total_n * 0.45f);
    int red_n  = total_n - blue_n;
    int b_guard = blue_n / 28; if (b_guard < 16) b_guard = 16; if (b_guard > 32) b_guard = 32;
    int r_guard = red_n / 30;  if (r_guard < 16) r_guard = 16; if (r_guard > 34) r_guard = 34;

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
                   vec2(420.0f, 500.0f), 0.0f, FORM_LINE, 18.0f, 3, 0.78f,
                   DRILL_ELASTIC_HOLD, AI_HOLD_COUNTER, vec2(120.0f, 500.0f), 0);
    spawn_war_unit(w, 1, UNIT_CAVALRY, b_cav1, S, 0x1D4ED8u, seed + 7u,
                   vec2(365.0f, 225.0f), 0.08f, FORM_WEDGE, 0.0f, 0, 1.05f,
                   DRILL_NONE, AI_NONE, vec2(120.0f, 225.0f), 1);
    spawn_war_unit(w, 1, UNIT_CAVALRY, b_cav2, S, 0x1D4ED8u, seed + 13u,
                   vec2(365.0f, 775.0f), -0.08f, FORM_WEDGE, 0.0f, 0, 1.05f,
                   DRILL_NONE, AI_NONE, vec2(120.0f, 775.0f), 1);
    spawn_war_unit(w, 1, UNIT_ARCHER, b_arc, S, 0x38BDF8u, seed + 19u,
                   vec2(280.0f, 500.0f), 0.0f, FORM_SKIRMISH, 16.0f, 4, 0.72f,
                   DRILL_SKIRMISH, AI_NONE, vec2(120.0f, 500.0f), 0);
    spawn_king_and_guard(w, 1, b_guard, S, 0x1E3A8Au, 0x2B59C3u,
                         vec2(148.0f, 500.0f), 0.0f, seed + 23u);

    /* RED (Infantry-Heavy Braced Phalanx + Anti-Cav Square + Archer Core) */
    spawn_war_unit(w, 2, UNIT_INFANTRY, r_main, S, 0xD1495Bu, seed + 31u,
                   vec2(1175.0f, 500.0f), 3.14159265f, FORM_LINE, 20.0f, 0, 0.78f,
                   DRILL_BRACE, AI_HOLD_COUNTER, vec2(1450.0f, 500.0f), 0);
    spawn_war_unit(w, 2, UNIT_INFANTRY, r_sq, S, 0xB91C1Cu, seed + 37u,
                   vec2(1245.0f, 760.0f), 3.14159265f, FORM_SQUARE, 0.0f, 3, 0.72f,
                   DRILL_BRACE, AI_HOLD_COUNTER, vec2(1450.0f, 760.0f), 0);
    spawn_war_unit(w, 2, UNIT_INFANTRY, r_res, S, 0xE76F51u, seed + 41u,
                   vec2(1255.0f, 240.0f), 3.14159265f, FORM_LINE, 15.0f, 0, 0.78f,
                   DRILL_ROTATE_RANKS, AI_RESERVE, vec2(1450.0f, 240.0f), 0);
    spawn_war_unit(w, 2, UNIT_ARCHER, r_arc, S, 0xA83C2Eu, seed + 47u,
                   vec2(1335.0f, 500.0f), 3.14159265f, FORM_SKIRMISH, 16.0f, 4, 0.72f,
                   DRILL_SKIRMISH, AI_NONE, vec2(1450.0f, 500.0f), 0);
    spawn_king_and_guard(w, 2, r_guard, S, 0x991B1Bu, 0xD1495Bu,
                         vec2(1450.0f, 500.0f), 3.14159265f, seed + 53u);

    finalize_war_agents(w, sc);
}

/* ============================================================================
 * Scenario 5: war_castle_siege (F9) — Citadel of Highwatch (Full Castle Siege!)
 * ============================================================================ */
static void build_war_castle_siege(World *w, Scenario *sc, uint32_t seed) {
    int total_n = env_int("SWARM_N", 2200);
    if (total_n < 400) total_n = 400;
    float S = (total_n > 3200) ? 8.0f : 9.5f;

    char title[80];
    snprintf(title, sizeof(title), "Citadel of Highwatch — Castle Siege (%d Soldiers)", total_n);
    set_copy(sc, title,
             "Storm the stone fortress: central gatehouse, northern wall breach, moat lake & elevated keep terraces!");
    setup_war_physics(w, S);

    /* Gently undulating western siege meadow rising toward the eastern fortress plateau */
    int fw = world_flow_width();
    int fh = world_flow_height();
    for (int cy = 0; cy < fh; ++cy) {
        for (int cx = 0; cx < fw; ++cx) {
            float x = ((float)cx + 0.5f) * 8.0f;
            float y = ((float)cy + 0.5f) * 8.0f;
            float dxw = (x - 360.0f) / 220.0f, dyw = (y - 310.0f) / 190.0f;
            float h_west = 1.15f * expf(-(dxw * dxw + dyw * dyw));
            world_set_height(w, cx, cy, h_west);
        }
    }

    /* Flanking southern moat lake outside the castle curtain wall */
    paint_lake(w, 855.0f, 835.0f, 175.0f, 96.0f, 1.95f, seed + 501u);

    /* Build Highwatch Fortress (x=1030..1535, y=135..865) with central gatehouse + north wall breach */
    build_castle_fortress(w, 1030.0f, 135.0f, 1535.0f, 865.0f, 500.0f, 68.0f, 1, 0, 2);

    /* Siege causeway road from West straight into the Gatehouse */
    paint_road(w, 40.0f, 1040.0f, 500.0f, 22.0f, 0.005f, 0.2f, 22.0f);

    /* Siege-approach woodland groves & ambush thickets on the western approach */
    uint32_t lrng = (seed ? seed : 1u) ^ 0x6A09E667u;
    plant_forest_grove(w, 650.0f, 235.0f, 108.0f, 86.0f, 26, 0, &lrng);
    plant_forest_grove(w, 645.0f, 695.0f, 100.0f, 78.0f, 22, 1, &lrng);
    plant_forest_grove(w, 865.0f, 90.0f, 95.0f, 44.0f, 14, 2, &lrng);
    plant_bush_cluster(w, 775.0f, 405.0f, 74.0f, 38.0f, 12, &lrng);
    plant_bush_cluster(w, 775.0f, 595.0f, 74.0f, 38.0f, 12, &lrng);
    plant_bush_cluster(w, 940.0f, 255.0f, 52.0f, 46.0f, 9, &lrng);
    world_rebuild_landscape(w);

    int blue_n = (int)(total_n * 0.608f); /* ~1.55x besieger force */
    int red_n  = total_n - blue_n;
    int b_guard = blue_n / 34; if (b_guard < 16) b_guard = 16; if (b_guard > 36) b_guard = 36;
    int r_guard = red_n / 24;  if (r_guard < 16) r_guard = 16; if (r_guard > 34) r_guard = 34;

    int b_comb = blue_n - b_guard - 1;
    int b_ram  = (int)(b_comb * 0.34f); /* Gatehouse assault wedge */
    int b_brch = (int)(b_comb * 0.24f); /* Northern breach stormers */
    int b_res  = (int)(b_comb * 0.16f); /* Heavy reserve */
    int b_cav  = (int)(b_comb * 0.13f); /* Flanking shock cavalry */
    int b_arc  = b_comb - b_ram - b_brch - b_res - b_cav;

    int r_comb = red_n - r_guard - 1;
    int r_gate = (int)(r_comb * 0.36f); /* Braced gatehouse cork */
    int r_brch = (int)(r_comb * 0.22f); /* Northern breach plug */
    int r_res  = (int)(r_comb * 0.14f); /* Inner courtyard reserve */
    int r_arc1 = (int)(r_comb * 0.14f); /* North barbican terrace archers */
    int r_arc2 = r_comb - r_gate - r_brch - r_res - r_arc1;

    /* BLUE BESIEGERS (West — >= 60m from Castle Walls!) */
    spawn_war_unit(w, 1, UNIT_INFANTRY, b_ram, S, 0x2B59C3u, seed + 1u,
                   vec2(415.0f, 500.0f), 0.0f, FORM_WEDGE, 0.0f, 0, 0.80f,
                   DRILL_PUSH, AI_HOLD_COUNTER, vec2(120.0f, 500.0f), 1);
    spawn_war_unit(w, 1, UNIT_INFANTRY, b_brch, S, 0x3B82F6u, seed + 7u,
                   vec2(400.0f, 240.0f), 0.05f, FORM_LINE, 16.0f, 0, 0.78f,
                   DRILL_PUSH, AI_HOLD_COUNTER, vec2(120.0f, 240.0f), 0);
    spawn_war_unit(w, 1, UNIT_INFANTRY, b_res, S, 0x60A5FAu, seed + 13u,
                   vec2(265.0f, 500.0f), 0.0f, FORM_LINE, 16.0f, 0, 0.78f,
                   DRILL_ELASTIC_HOLD, AI_RESERVE, vec2(120.0f, 500.0f), 0);
    spawn_war_unit(w, 1, UNIT_CAVALRY, b_cav, S, 0x1D4ED8u, seed + 19u,
                   vec2(355.0f, 755.0f), -0.15f, FORM_WEDGE, 0.0f, 0, 1.05f,
                   DRILL_NONE, AI_NONE, vec2(120.0f, 755.0f), 1);
    spawn_war_unit(w, 1, UNIT_ARCHER, b_arc, S, 0x38BDF8u, seed + 23u,
                   vec2(255.0f, 340.0f), 0.12f, FORM_SKIRMISH, 18.0f, 4, 0.72f,
                   DRILL_SKIRMISH, AI_NONE, vec2(120.0f, 340.0f), 0);
    spawn_king_and_guard(w, 1, b_guard, S, 0x1E3A8Au, 0x2B59C3u,
                         vec2(145.0f, 500.0f), 0.0f, seed + 29u);

    /* RED GARRISON (Inside Highwatch Castle) */
    spawn_war_unit(w, 2, UNIT_INFANTRY, r_gate, S, 0xD1495Bu, seed + 31u,
                   vec2(1145.0f, 500.0f), 3.14159265f, FORM_SQUARE, 0.0f, 3, 0.74f,
                   DRILL_BRACE, AI_HOLD_COUNTER, vec2(1380.0f, 500.0f), 0);
    spawn_war_unit(w, 2, UNIT_INFANTRY, r_brch, S, 0xE76F51u, seed + 37u,
                   vec2(1145.0f, 250.0f), 3.14159265f, FORM_LINE, 11.0f, 4, 0.78f,
                   DRILL_BRACE, AI_HOLD_COUNTER, vec2(1380.0f, 260.0f), 0);
    spawn_war_unit(w, 2, UNIT_INFANTRY, r_res, S, 0xEA580Cu, seed + 41u,
                   vec2(1280.0f, 500.0f), 3.14159265f, FORM_LINE, 14.0f, 0, 0.78f,
                   DRILL_ROTATE_RANKS, AI_RESERVE, vec2(1380.0f, 500.0f), 0);
    spawn_war_unit(w, 2, UNIT_ARCHER, r_arc1, S, 0xA83C2Eu, seed + 43u,
                   vec2(1205.0f, 365.0f), 2.90f, FORM_SKIRMISH, 12.0f, 3, 0.72f,
                   DRILL_SKIRMISH, AI_NONE, vec2(1380.0f, 365.0f), 0);
    spawn_war_unit(w, 2, UNIT_ARCHER, r_arc2, S, 0xA83C2Eu, seed + 47u,
                   vec2(1205.0f, 675.0f), -2.85f, FORM_SKIRMISH, 12.0f, 3, 0.72f,
                   DRILL_SKIRMISH, AI_NONE, vec2(1380.0f, 675.0f), 0);
    spawn_king_and_guard(w, 2, r_guard, S, 0x991B1Bu, 0xD1495Bu,
                         vec2(1415.0f, 500.0f), 3.14159265f, seed + 53u);

    finalize_war_agents(w, sc);
}

/* ============================================================================
 * Scenario 6: war_random (F10 / --scenario random) — Procedural Grand Map!
 *   Deterministic from `seed`. Generates 5 rich archetypes (Lakeside Fortress,
 *   Twin Lakes & Fords, Highland Pine Woods, Canyon Watchtower Pass, River Valley)
 *   with hills, castles, lakes, woods, bushes, roads & guaranteed connectivity!
 * ============================================================================ */
static void build_war_random(World *w, Scenario *sc, uint32_t seed) {
    int total_n = env_int("SWARM_N", 2200);
    if (total_n < 400) total_n = 400;
    float S = (total_n > 3200) ? 8.0f : 9.5f;
    uint32_t rng = (seed ? seed : 1u) * 2654435761u + 0x9E3779B9u;
    int archetype = (int)(xorshift32_u32(&rng) % 5u);

    setup_war_physics(w, S);

    /* Configure asymmetric vs symmetric metadata per procedural archetype */
    int asymmetric = (archetype == 0 || archetype == 3);
    if (asymmetric) {
        sc->meta.expected_strength_ratio = (archetype == 0) ? 1.50f : 1.32f;
        sc->meta.faction_role[0] = ROLE_ATTACKER;
        sc->meta.faction_role[1] = ROLE_DEFENDER;
        sc->meta.timeout_winner  = 2;
        sc->meta.deploy_rect[0]  = (DeployRect){   64.0f, 70.0f,  475.0f, 930.0f };
        sc->meta.deploy_rect[1]  = (DeployRect){ 1070.0f, 90.0f, 1525.0f, 910.0f };
    } else {
        sc->meta.expected_strength_ratio = 1.0f;
        sc->meta.faction_role[0] = ROLE_SYMMETRIC;
        sc->meta.faction_role[1] = ROLE_SYMMETRIC;
        sc->meta.timeout_winner  = 0;
        sc->meta.deploy_rect[0]  = (DeployRect){   64.0f, 70.0f,  485.0f, 930.0f };
        sc->meta.deploy_rect[1]  = (DeployRect){ 1115.0f, 70.0f, 1536.0f, 930.0f };
    }
    apply_scenario_meta(w, &sc->meta);

    /* 1. Procedural multi-hill rolling topography */
    typedef struct { float x, y, rx, ry, h; } HillBlob;
    HillBlob hills[10];
    int nhills = 5 + (int)(xorshift32_u32(&rng) % 4u);
    for (int i = 0; i < nhills; ++i) {
        hills[i].x  = rng_range(&rng, 220.0f, 1380.0f);
        hills[i].y  = rng_range(&rng, 140.0f, 860.0f);
        hills[i].rx = rng_range(&rng, 130.0f, 260.0f);
        hills[i].ry = rng_range(&rng, 100.0f, 220.0f);
        hills[i].h  = rng_range(&rng, 1.15f, (archetype == 2) ? 3.20f : 2.35f);
    }
    int fw = world_flow_width();
    int fh = world_flow_height();
    for (int cy = 0; cy < fh; ++cy) {
        float y = ((float)cy + 0.5f) * 8.0f;
        for (int cx = 0; cx < fw; ++cx) {
            float x = ((float)cx + 0.5f) * 8.0f;
            float z = 0.0f;
            for (int i = 0; i < nhills; ++i) {
                float dx = (x - hills[i].x) / hills[i].rx;
                float dy = (y - hills[i].y) / hills[i].ry;
                z += hills[i].h * expf(-(dx * dx + dy * dy));
            }
            if (z > 4.2f) z = 4.2f;
            world_set_height(w, cx, cy, z);
        }
    }

    const char *arch_name = "Grand Valley";
    char caption[180];
    uint8_t tree_biome = (uint8_t)(xorshift32_u32(&rng) % 3u);

    /* 2. Archetype-specific grand landmarks (castles, lakes, bastions, woods, bushes) */
    if (archetype == 0) {
        /* Lakeside Fortress */
        arch_name = "Lakeside Fortress";
        float cy0 = rng_range(&rng, 125.0f, 175.0f);
        float cy1 = rng_range(&rng, 825.0f, 875.0f);
        float gate_y = rng_range(&rng, 440.0f, 560.0f);
        int nbr = (xorshift32_u32(&rng) & 1u) != 0;
        int sbr = !nbr || ((xorshift32_u32(&rng) & 3u) == 0);
        float lake_y = (xorshift32_u32(&rng) & 1u) ? rng_range(&rng, 165.0f, 240.0f)
                                                   : rng_range(&rng, 760.0f, 840.0f);
        paint_lake(w, rng_range(&rng, 740.0f, 880.0f), lake_y,
                   rng_range(&rng, 130.0f, 185.0f), rng_range(&rng, 78.0f, 110.0f), 1.95f, xorshift32_u32(&rng));
        build_castle_fortress(w, 1045.0f, cy0, 1530.0f, cy1, gate_y, 68.0f, nbr, sbr, 2);
        paint_road(w, 40.0f, 1055.0f, gate_y, rng_range(&rng, 15.0f, 38.0f), 0.005f, rng_range(&rng, 0.0f, 6.28f), 20.0f);
        snprintf(caption, sizeof(caption),
                 "Random Seed #%u: Fortified eastern castle with gatehouse, wall breach, moat lake & woodland approaches.",
                 seed);
    } else if (archetype == 1) {
        /* Twin Lakes & Fords */
        arch_name = "Twin Lakes & Fords";
        float ly1 = rng_range(&rng, 210.0f, 320.0f);
        float ly2 = rng_range(&rng, 680.0f, 790.0f);
        float lx1 = rng_range(&rng, 720.0f, 880.0f);
        float lx2 = rng_range(&rng, 720.0f, 880.0f);
        paint_lake(w, lx1, ly1, rng_range(&rng, 135.0f, 190.0f), rng_range(&rng, 92.0f, 128.0f), 2.0f, xorshift32_u32(&rng));
        paint_lake(w, lx2, ly2, rng_range(&rng, 135.0f, 190.0f), rng_range(&rng, 92.0f, 128.0f), 2.0f, xorshift32_u32(&rng));
        /* Optional shallow ford cutting across one lake + dry central causeway road */
        carve_ford_band(w, lx1 - 160.0f, ly1 + 55.0f, lx1 + 160.0f, ly1 + 55.0f, 28.0f, 0.36f, 0);
        carve_ford_band(w, 560.0f, 500.0f, 1040.0f, 500.0f, 44.0f, 0.0f, 1);
        paint_road(w, 40.0f, 1560.0f, 500.0f, 28.0f, 0.0045f, rng_range(&rng, 0.0f, 6.28f), 20.0f);
        /* Ruined bridgehead watchtower near the causeway */
        if (xorshift32_u32(&rng) & 1u) {
            world_add_castle_tower(w, 800.0f, rng_range(&rng, 425.0f, 455.0f), 19.0f, 3.8f, 0, 0);
        }
        snprintf(caption, sizeof(caption),
                 "Random Seed #%u: Twin deep lakes, central causeway, shallow gravel ford & lakeside groves.",
                 seed);
    } else if (archetype == 2) {
        /* Highland Pine Woods */
        arch_name = "Highland Timberlands";
        tree_biome = 1; /* pine dominant */
        paint_lake(w, rng_range(&rng, 680.0f, 920.0f),
                   (xorshift32_u32(&rng) & 1u) ? rng_range(&rng, 150.0f, 230.0f) : rng_range(&rng, 770.0f, 850.0f),
                   rng_range(&rng, 110.0f, 160.0f), rng_range(&rng, 68.0f, 96.0f), 1.8f, xorshift32_u32(&rng));
        paint_road(w, 40.0f, 1560.0f, rng_range(&rng, 440.0f, 560.0f),
                   rng_range(&rng, 30.0f, 65.0f), 0.0052f, rng_range(&rng, 0.0f, 6.28f), 20.0f);
        /* Extra deep woodland belts */
        for (int gi = 0; gi < 4; ++gi) {
            float gx = rng_range(&rng, 560.0f, 1040.0f);
            float gy = rng_range(&rng, 175.0f, 825.0f);
            plant_forest_grove(w, gx, gy, rng_range(&rng, 85.0f, 125.0f), rng_range(&rng, 70.0f, 105.0f),
                               22, tree_biome, &rng);
        }
        snprintf(caption, sizeof(caption),
                 "Random Seed #%u: Rugged highland ridges, dense pine forests (cavalry hazards & arrow cover) & tarn lake.",
                 seed);
    } else if (archetype == 3) {
        /* Canyon Watchtower Pass */
        arch_name = "Watchtower Defile";
        float pass_y = rng_range(&rng, 420.0f, 580.0f);
        float gx = rng_range(&rng, 760.0f, 860.0f);
        add_wall_box(w, gx - 32.0f, 175.0f, gx + 32.0f, pass_y - 105.0f);
        add_wall_box(w, gx - 32.0f, pass_y + 105.0f, gx + 32.0f, 815.0f);
        /* Fortified stone watchtowers guarding the eastern mouth of the pass */
        world_add_castle_tower(w, gx + 105.0f, pass_y - 110.0f, 21.0f, 4.4f, 0, 2);
        world_add_castle_tower(w, gx + 105.0f, pass_y + 110.0f, 21.0f, 4.4f, 0, 2);
        paint_lake(w, gx - 20.0f, 895.0f, 145.0f, 70.0f, 1.85f, xorshift32_u32(&rng));
        paint_road(w, 40.0f, 1560.0f, pass_y, 20.0f, 0.004f, 0.0f, 22.0f);
        snprintf(caption, sizeof(caption),
                 "Random Seed #%u: Fortified watchtower gorge, canyon monoliths, flanking trails & alpine lake.",
                 seed);
    } else {
        /* Grand River Valley / Central Redoubt */
        arch_name = "Emerald River Valley";
        float ly = rng_range(&rng, 390.0f, 610.0f);
        paint_lake(w, 800.0f, ly, rng_range(&rng, 105.0f, 145.0f), rng_range(&rng, 155.0f, 210.0f), 1.90f, xorshift32_u32(&rng));
        carve_ford_band(w, 640.0f, ly, 960.0f, ly, 34.0f, 0.34f, 0);
        /* Small stone outpost fort / redoubt on a flanking hill */
        float fx = rng_range(&rng, 720.0f, 880.0f);
        float fy = (ly > 500.0f) ? 185.0f : 815.0f;
        world_add_castle_wall(w, fx - 55.0f, fy - 12.0f, fx + 55.0f, fy + 12.0f, 0);
        world_add_castle_tower(w, fx - 55.0f, fy, 18.0f, 3.8f, 0, 0);
        world_add_castle_tower(w, fx + 55.0f, fy, 18.0f, 3.8f, 0, 0);
        paint_road(w, 40.0f, 1560.0f, (ly > 500.0f) ? 260.0f : 740.0f, 32.0f, 0.0048f, 0.5f, 20.0f);
        snprintf(caption, sizeof(caption),
                 "Random Seed #%u: Central fordable lake, hilltop stone redoubt, sweeping plains & ambush groves.",
                 seed);
    }

    /* 3. Scatter organic woodland groves & ambush bushes across contested middle & flanks */
    int n_groves = 4 + (int)(xorshift32_u32(&rng) % 3u);
    for (int gi = 0; gi < n_groves; ++gi) {
        float gx = rng_range(&rng, 520.0f, 1060.0f);
        float gy = rng_range(&rng, 120.0f, 880.0f);
        plant_forest_grove(w, gx, gy, rng_range(&rng, 68.0f, 105.0f), rng_range(&rng, 52.0f, 86.0f),
                           14 + (int)(xorshift32_u32(&rng) % 10u), tree_biome, &rng);
    }
    int n_bushes = 4 + (int)(xorshift32_u32(&rng) % 4u);
    for (int bi = 0; bi < n_bushes; ++bi) {
        float bx = rng_range(&rng, 540.0f, 1060.0f);
        float by = rng_range(&rng, 130.0f, 870.0f);
        plant_bush_cluster(w, bx, by, rng_range(&rng, 52.0f, 92.0f), rng_range(&rng, 34.0f, 58.0f),
                           8 + (int)(xorshift32_u32(&rng) % 7u), &rng);
    }

    /* 4. Connectivity Guarantee: verify passable route from West to East; carve dry causeway if blocked! */
    world_rebuild_landscape(w);
    if (!world_is_connected(w, 260.0f, 500.0f, 1340.0f, 500.0f)) {
        carve_ford_band(w, 480.0f, 500.0f, 1120.0f, 500.0f, 48.0f, 0.0f, 1);
        world_rebuild_landscape(w);
    }

    char title[80];
    snprintf(title, sizeof(title), "Random: %s #%u (%d Soldiers)", arch_name, seed, total_n);
    set_copy(sc, title, caption);

    /* 5. Spawn balanced combined-arms forces cleanly inside deployment zones (>= 58m separation!) */
    int blue_n = asymmetric ? (int)(total_n * (archetype == 0 ? 0.60f : 0.57f)) : (total_n / 2);
    int red_n  = total_n - blue_n;
    int b_guard = blue_n / 28; if (b_guard < 16) b_guard = 16; if (b_guard > 36) b_guard = 36;
    int r_guard = red_n / 26;  if (r_guard < 16) r_guard = 16; if (r_guard > 36) r_guard = 36;

    int b_comb = blue_n - b_guard - 1;
    int b_main = (int)(b_comb * 0.42f);
    int b_res  = (int)(b_comb * 0.25f);
    int b_cav  = (int)(b_comb * 0.16f);
    int b_arc  = b_comb - b_main - b_res - b_cav;

    int r_comb = red_n - r_guard - 1;
    int r_main = (int)(r_comb * 0.42f);
    int r_res  = (int)(r_comb * 0.24f);
    int r_cav  = asymmetric ? 0 : (int)(r_comb * 0.16f);
    int r_arc  = r_comb - r_main - r_res - r_cav;

    /* Blue West Army */
    spawn_war_unit(w, 1, UNIT_INFANTRY, b_main, S, 0x2B59C3u, seed + 11u,
                   vec2(420.0f, 500.0f), 0.0f, asymmetric ? FORM_WEDGE : FORM_LINE, 24.0f, 0, 0.78f,
                   asymmetric ? DRILL_PUSH : DRILL_ELASTIC_HOLD, AI_HOLD_COUNTER, vec2(120.0f, 500.0f), asymmetric);
    spawn_war_unit(w, 1, UNIT_INFANTRY, b_res, S, 0x60A5FAu, seed + 17u,
                   vec2(265.0f, 500.0f), 0.0f, FORM_LINE, 18.0f, 0, 0.78f,
                   DRILL_ROTATE_RANKS, AI_RESERVE, vec2(120.0f, 500.0f), 0);
    spawn_war_unit(w, 1, UNIT_CAVALRY, b_cav, S, 0x1D4ED8u, seed + 23u,
                   vec2(360.0f, 775.0f), -0.08f, FORM_WEDGE, 0.0f, 0, 1.05f,
                   DRILL_NONE, AI_NONE, vec2(120.0f, 775.0f), 1);
    spawn_war_unit(w, 1, UNIT_ARCHER, b_arc, S, 0x38BDF8u, seed + 29u,
                   vec2(290.0f, 200.0f), 0.12f, FORM_SKIRMISH, 18.0f, 4, 0.72f,
                   DRILL_SKIRMISH, AI_NONE, vec2(120.0f, 200.0f), 0);
    spawn_king_and_guard(w, 1, b_guard, S, 0x1E3A8Au, 0x2B59C3u,
                         vec2(142.0f, 500.0f), 0.0f, seed + 37u);

    /* Red East Army */
    spawn_war_unit(w, 2, UNIT_INFANTRY, r_main, S, 0xD1495Bu, seed + 41u,
                   vec2(1175.0f, 500.0f), 3.14159265f, asymmetric ? FORM_SQUARE : FORM_LINE, 24.0f, 0, 0.78f,
                   asymmetric ? DRILL_BRACE : DRILL_PUSH, AI_HOLD_COUNTER, vec2(1455.0f, 500.0f), 0);
    spawn_war_unit(w, 2, UNIT_INFANTRY, r_res, S, 0xE76F51u, seed + 47u,
                   vec2(1325.0f, 500.0f), 3.14159265f, FORM_LINE, 16.0f, 0, 0.78f,
                   DRILL_ROTATE_RANKS, AI_RESERVE, vec2(1455.0f, 500.0f), 0);
    if (r_cav > 0) {
        spawn_war_unit(w, 2, UNIT_CAVALRY, r_cav, S, 0xB91C1Cu, seed + 53u,
                       vec2(1235.0f, 775.0f), -3.06159265f, FORM_WEDGE, 0.0f, 0, 1.05f,
                       DRILL_NONE, AI_NONE, vec2(1455.0f, 775.0f), 1);
    }
    spawn_war_unit(w, 2, UNIT_ARCHER, r_arc, S, 0xA83C2Eu, seed + 59u,
                   vec2(1245.0f, asymmetric ? 720.0f : 200.0f), asymmetric ? -2.90f : 2.99f,
                   FORM_SKIRMISH, 18.0f, 4, 0.72f,
                   DRILL_SKIRMISH, AI_NONE, vec2(1455.0f, 220.0f), 0);
    spawn_king_and_guard(w, 2, r_guard, S, 0x991B1Bu, 0xD1495Bu,
                         vec2(1445.0f, 500.0f), 3.14159265f, seed + 67u);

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
