#include "ai_general.h"
#include "common.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PI_F 3.14159265f

typedef enum {
    AI_PLAY_NONE = 0,
    AI_PLAY_KING_CAP,
    AI_PLAY_KING_RESCUE,
    AI_PLAY_INF_SQUARE,
    AI_PLAY_INF_FLANK,
    AI_PLAY_INF_COUNTER,
    AI_PLAY_INF_PUSH,
    AI_PLAY_INF_RING,
    AI_PLAY_INF_RETREAT,
    AI_PLAY_INF_RESERVE,
    AI_PLAY_INF_WEDGE,
    AI_PLAY_CAV_DISENGAGE,
    AI_PLAY_CAV_HUNTER,
    AI_PLAY_CAV_SWING,
    AI_PLAY_CAV_CHARGE,
    AI_PLAY_CAV_RETREAT,
    AI_PLAY_ARCH_NOAMMO,
    AI_PLAY_ARCH_KITE,
    AI_PLAY_ARCH_HOLD_CREST,
    AI_PLAY_ARCH_ADVANCE
} AiPlayType;

enum {
    AI_ALLOC_NONE   = 0,
    AI_ALLOC_MELEE  = 1,
    AI_ALLOC_FLANK  = 2,
    AI_ALLOC_RANGED = 3
};

typedef struct {
    int alive;
    MobId id;
    uint8_t faction;
    uint8_t unit_type;
    int alive_n;
    int routing_n;
    float cx, cy;
    float rcx, rcy;
    float vx, vy;
    float avg_stamina;
    float mean_panic;
    int doctrine;
    int shape;
    int ai_mode;
    /* Oriented formation extent (px) for edge-to-edge perception */
    float facing_rad;
    float fx, fy;        /* unit forward vector */
    float px, py;        /* unit lateral (frontage) vector */
    float half_depth_px; /* half-extent along forward axis */
    float half_front_px; /* half-extent along frontage axis */
    float bound_r_px;    /* conservative effective radius */
} MobIntel;

typedef struct {
    float score;
    WegoOrder order;
    float flex_m;
    int play_type;
    MobId target_mob;
    int alloc_kind;
} AiPlay;

static float clampf_val(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static int clampi_val(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

/* Smoothly map value `v` in [lo, hi] onto normalized [0, 1]. */
static float norm01(float v, float lo, float hi) {
    if (hi <= lo) return (v >= hi) ? 1.0f : 0.0f;
    return clampf_val((v - lo) / (hi - lo), 0.0f, 1.0f);
}

static Vec2 clamp_map(float x, float y) {
    float mx = fminf(48.0f, 0.12f * (float)WIN_WIDTH);
    float my = fminf(48.0f, 0.12f * (float)WIN_HEIGHT);
    return vec2(clampf_val(x, mx, (float)WIN_WIDTH - mx),
                clampf_val(y, my, (float)WIN_HEIGHT - my));
}

static Vec2 clamp_zone(float x, float y, Region z) {
    float pad = 18.0f;
    float x0 = z.x + pad;
    float x1 = z.x + z.w - pad;
    float y0 = z.y + pad;
    float y1 = z.y + z.h - pad;
    if (x0 > x1) { x0 = z.x; x1 = z.x + z.w; }
    if (y0 > y1) { y0 = z.y; y1 = z.y + z.h; }
    return vec2(clampf_val(x, x0, x1), clampf_val(y, y0, y1));
}

/* Derive fallback King coordinates from the faction's deploy zone & map size. */
static Vec2 fallback_king_pos(const World *w, uint8_t faction) {
    Region z;
    world_deploy_zone(w, faction, &z);
    float inset = fminf(0.18f * z.w, 0.12f * (float)WIN_WIDTH);
    float x = (faction == 1) ? (z.x + inset) : (z.x + z.w - inset);
    float y = z.y + 0.5f * z.h;
    return clamp_map(x, y);
}

/* Oriented half-extent of mob `m` along unit vector (ux, uy), in pixels. */
static float mob_support_px(const MobIntel *m, float ux, float uy) {
    if (!m || !m->alive) return 0.0f;
    float pf = fabsf(ux * m->fx + uy * m->fy);
    float pl = fabsf(ux * m->px + uy * m->py);
    return pf * m->half_depth_px + pl * m->half_front_px;
}

/* Front-to-front (edge-to-edge) distance between two mobs in meters. */
static float mob_edge_dist_m(const MobIntel *a, const MobIntel *b, float S) {
    float dx = b->cx - a->cx;
    float dy = b->cy - a->cy;
    float d = hypotf(dx, dy);
    if (d <= 1e-3f) return 0.0f;
    float ux = dx / d;
    float uy = dy / d;
    float ext = mob_support_px(a, ux, uy) + mob_support_px(b, ux, uy);
    return fmaxf(0.0f, d - ext) / S;
}

/* Edge-to-point distance from mob `a` to world point (qx, qy) in meters. */
static float mob_point_edge_dist_m(const MobIntel *a, float qx, float qy, float S) {
    float dx = qx - a->cx;
    float dy = qy - a->cy;
    float d = hypotf(dx, dy);
    if (d <= 1e-3f) return 0.0f;
    float ux = dx / d;
    float uy = dy / d;
    float ext = mob_support_px(a, ux, uy);
    return fmaxf(0.0f, d - ext) / S;
}

static int segment_clear_of_walls(const World *w, const Walls *walls,
                                  Vec2 a, Vec2 b, float near_clr) {
    if (walls && walls->count > 0 && !walls_los_clear(walls, a.x, a.y, b.x, b.y)) return 0;
    const float ts[5] = { 0.16f, 0.33f, 0.50f, 0.67f, 0.84f };
    for (int k = 0; k < 5; ++k) {
        float sx = a.x + (b.x - a.x) * ts[k];
        float sy = a.y + (b.y - a.y) * ts[k];
        if (world_point_impassable(w, sx, sy, near_clr)) return 0;
    }
    return 1;
}

static void add_waypoint_cand(Vec2 *cands, int *n_cands, int max_cands,
                              const World *w, float x, float y, float wall_clr) {
    if (*n_cands >= max_cands) return;
    Vec2 p = clamp_map(x, y);
    if (world_point_impassable(w, p.x, p.y, wall_clr)) return;
    for (int i = 0; i < *n_cands; ++i) {
        if (hypotf(cands[i].x - p.x, cands[i].y - p.y) < 18.0f) return;
    }
    cands[(*n_cands)++] = p;
}

/* Wall/lake/choke-aware waypointing: when direct LOS from `from` to `to` is blocked
   by walls, towers, or deep lakes, steer toward the best clear gap/gate/causeway portal. */
static Vec2 ai_route_around_walls(World *w, Vec2 from, Vec2 to, float S, float *io_facing) {
    Walls *walls = world_walls(w);
    int has_obs = (walls && walls->count > 0) || world_has_landscape_features(w);
    if (!has_obs) return to;

    float direct_d = hypotf(to.x - from.x, to.y - from.y);
    if (direct_d < 1.0f * S) return to;

    float graze_clr = fmaxf(0.85f * S, 8.0f);
    if (segment_clear_of_walls(w, walls, from, to, graze_clr)) return to;

    float wall_clr = fmaxf(1.45f * S, 16.0f);
    float corner_off = fmaxf(2.4f * S, 26.0f);
    Vec2 cands[64];
    int n_cands = 0;

    /* 1. Scan vertical & horizontal choke planes for contiguous impassable-clear gap centers */
    float mid_x = 0.5f * (from.x + to.x);
    float mid_y = 0.5f * (from.y + to.y);
    float pad_x = fminf(44.0f, 0.08f * (float)WIN_WIDTH);
    float pad_y = fminf(44.0f, 0.08f * (float)WIN_HEIGHT);
    const int SAMPLES = 40;

    /* Vertical scan at mid_x (catches vertical gorge bastions, castle gates, and central lakes) */
    int in_gap = 0;
    float gap_start = 0.0f;
    for (int i = 0; i <= SAMPLES; ++i) {
        float y = pad_y + ((float)WIN_HEIGHT - 2.0f * pad_y) * ((float)i / (float)SAMPLES);
        int clear = (i < SAMPLES) && !world_point_impassable(w, mid_x, y, wall_clr);
        if (clear && !in_gap) {
            in_gap = 1;
            gap_start = y;
        } else if (!clear && in_gap) {
            float prev_y = pad_y + ((float)WIN_HEIGHT - 2.0f * pad_y) * ((float)(i - 1) / (float)SAMPLES);
            add_waypoint_cand(cands, &n_cands, 64, w, mid_x, 0.5f * (gap_start + prev_y), wall_clr);
            in_gap = 0;
        }
    }

    /* Horizontal scan at mid_y (catches horizontal wall dividers and lakes) */
    in_gap = 0;
    gap_start = 0.0f;
    for (int i = 0; i <= SAMPLES; ++i) {
        float x = pad_x + ((float)WIN_WIDTH - 2.0f * pad_x) * ((float)i / (float)SAMPLES);
        int clear = (i < SAMPLES) && !world_point_impassable(w, x, mid_y, wall_clr);
        if (clear && !in_gap) {
            in_gap = 1;
            gap_start = x;
        } else if (!clear && in_gap) {
            float prev_x = pad_x + ((float)WIN_WIDTH - 2.0f * pad_x) * ((float)(i - 1) / (float)SAMPLES);
            add_waypoint_cand(cands, &n_cands, 64, w, 0.5f * (gap_start + prev_x), mid_y, wall_clr);
            in_gap = 0;
        }
    }

    /* 2. Wall-endpoint clearance portals (handles thick box bastions and castle walls) */
    if (walls) {
        for (size_t k = 0; k < walls->count && n_cands < 60; ++k) {
            float wx1 = walls->x1[k], wy1 = walls->y1[k];
            float wx2 = walls->x2[k], wy2 = walls->y2[k];
            float dx = wx2 - wx1, dy = wy2 - wy1;
            float wl = hypotf(dx, dy);
            if (wl < 1e-3f) continue;
            float tx = dx / wl, ty = dy / wl;
            float nx = -ty, ny = tx;
            /* Extend past both ends along the wall and diagonally outward */
            add_waypoint_cand(cands, &n_cands, 64, w, wx1 - tx * corner_off, wy1 - ty * corner_off, wall_clr);
            add_waypoint_cand(cands, &n_cands, 64, w, wx2 + tx * corner_off, wy2 + ty * corner_off, wall_clr);
            add_waypoint_cand(cands, &n_cands, 64, w, wx1 - tx * corner_off + nx * corner_off,
                              wy1 - ty * corner_off + ny * corner_off, wall_clr);
            add_waypoint_cand(cands, &n_cands, 64, w, wx1 - tx * corner_off - nx * corner_off,
                              wy1 - ty * corner_off - ny * corner_off, wall_clr);
            add_waypoint_cand(cands, &n_cands, 64, w, wx2 + tx * corner_off + nx * corner_off,
                              wy2 + ty * corner_off + ny * corner_off, wall_clr);
            add_waypoint_cand(cands, &n_cands, 64, w, wx2 + tx * corner_off - nx * corner_off,
                              wy2 + ty * corner_off - ny * corner_off, wall_clr);
        }
    }

    /* 3. Pick lowest-cost reachable waypoint toward the destination */
    int best_i = -1;
    float best_cost = 1e9f;
    float wide_clr = fmaxf(2.3f * S, 24.0f);
    for (int i = 0; i < n_cands; ++i) {
        Vec2 wp = cands[i];
        float d1 = hypotf(wp.x - from.x, wp.y - from.y);
        if (d1 < 0.75f * S) continue;
        if (!segment_clear_of_walls(w, walls, from, wp, graze_clr * 0.5f)) continue;
        float d2 = hypotf(to.x - wp.x, to.y - wp.y);
        int leg2_clear = segment_clear_of_walls(w, walls, wp, to, graze_clr * 0.5f);
        float cost = d1 + d2 + (leg2_clear ? 0.0f : 140.0f);
        if (!world_point_impassable(w, wp.x, wp.y, wide_clr)) cost -= 16.0f;
        if (cost < best_cost) {
            best_cost = cost;
            best_i = i;
        }
    }

    if (best_i < 0) return to;

    Vec2 wp = cands[best_i];
    float wx = wp.x - from.x;
    float wy = wp.y - from.y;
    float wd = hypotf(wx, wy);
    if (wd < 1e-3f) return to;
    float step = fminf(wd, fmaxf(direct_d, 6.5f * S));
    Vec2 routed = clamp_map(from.x + (wx / wd) * step, from.y + (wy / wd) * step);
    if (io_facing) {
        *io_facing = atan2f(wy, wx);
    }
    return routed;
}

const char *ai_general_style_name(GeneralStyle style) {
    switch (style) {
        case GEN_TACTICIAN:  return "Tactician";
        case GEN_AGGRESSIVE: return "Aggressive";
        case GEN_DEFENSIVE:  return "Defensive";
        case GEN_CHAMPION:   return "Champion";
        default:             return "Tactician";
    }
}

static int ci_eq(const char *a, const char *b) {
    if (!a || !b) return 0;
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

int ai_general_parse_style(const char *name, GeneralStyle *out) {
    if (!name || !out) return 0;
    if (ci_eq(name, "tactician") || ci_eq(name, "tac"))  { *out = GEN_TACTICIAN;  return 1; }
    if (ci_eq(name, "aggressive") || ci_eq(name, "agg")) { *out = GEN_AGGRESSIVE; return 1; }
    if (ci_eq(name, "defensive") || ci_eq(name, "def"))  { *out = GEN_DEFENSIVE;  return 1; }
    if (ci_eq(name, "champion") || ci_eq(name, "champ") || ci_eq(name, "evolved")) {
        *out = GEN_CHAMPION;
        return 1;
    }
    return 0;
}

void ai_general_clamp_genome(GeneralGenome *g) {
    if (!g) return;
    g->w_agg                 = clampf_val(g->w_agg, 0.40f, 2.00f);
    g->w_def                 = clampf_val(g->w_def, 0.40f, 2.00f);
    g->w_tac                 = clampf_val(g->w_tac, 0.40f, 2.00f);
    g->randomness            = clampf_val(g->randomness, 0.00f, 0.60f);

    g->wing_asymmetry        = clampf_val(g->wing_asymmetry, -1.00f, 1.00f);
    g->reserve_frac          = clampf_val(g->reserve_frac, 0.00f, 0.45f);
    g->crest_affinity        = clampf_val(g->crest_affinity, 0.00f, 2.00f);

    g->inf_frontage_m        = clampf_val(g->inf_frontage_m, 7.0f, 18.0f);
    g->inf_ranks             = clampi_val(g->inf_ranks, 2, 6);
    g->elastic_flex_m        = clampf_val(g->elastic_flex_m, 0.0f, 8.0f);
    g->brace_bias            = clampf_val(g->brace_bias, 0.00f, 1.00f);
    g->rotate_stamina_thresh = clampf_val(g->rotate_stamina_thresh, 0.50f, 0.95f);

    g->cav_delay_prob        = clampf_val(g->cav_delay_prob, 0.00f, 1.00f);
    g->cav_delay_s           = clampf_val(g->cav_delay_s, 0.0f, 3.0f);
    g->cleanup_broken_frac   = clampf_val(g->cleanup_broken_frac, 0.10f, 0.50f);
    g->king_guard_radius_m   = clampf_val(g->king_guard_radius_m, 4.0f, 12.0f);
    g->retreat_panic_thresh  = clampf_val(g->retreat_panic_thresh, 0.25f, 0.85f);

    g->archer_standoff_m     = clampf_val(g->archer_standoff_m, 14.0f, 24.0f);
    g->kite_dist_m           = clampf_val(g->kite_dist_m, 8.0f, 16.0f);
    g->split_flank_thresh    = clampf_val(g->split_flank_thresh, 0.00f, 1.00f);
    g->merge_depleted_frac   = clampf_val(g->merge_depleted_frac, 0.00f, 0.50f);

    g->cmd_squad_size        = clampi_val(g->cmd_squad_size, 5, 25);
    g->cmd_group_by          = clampi_val(g->cmd_group_by, 1, 6);
    g->cmd_hop_delay_s       = clampf_val(g->cmd_hop_delay_s, 0.20f, 1.20f);

    g->defender_posture_shift= clampf_val(g->defender_posture_shift, -0.50f, 0.80f);
    g->inf_wedge_bias        = clampf_val(g->inf_wedge_bias, 0.00f, 1.00f);
    g->focus_fire_bias       = clampf_val(g->focus_fire_bias, 0.00f, 1.00f);
    g->split_echelon_bias    = clampf_val(g->split_echelon_bias, 0.00f, 1.00f);
    g->order_delay_s         = clampf_val(g->order_delay_s, 0.00f, 2.00f);
}

void ai_general_apply_difficulty(GeneralGenome *g, float randomness, float cmd_hop_delay_s) {
    if (!g) return;
    if (randomness >= 0.0f)      g->randomness      = clampf_val(randomness, 0.00f, 0.60f);
    if (cmd_hop_delay_s >= 0.0f) g->cmd_hop_delay_s = clampf_val(cmd_hop_delay_s, 0.20f, 1.20f);
}

GeneralGenome ai_general_preset(GeneralStyle style) {
    GeneralGenome g;
    memset(&g, 0, sizeof(g));
    switch (style) {
        case GEN_AGGRESSIVE:
            g.w_agg                  = 1.38f;
            g.w_def                  = 0.72f;
            g.w_tac                  = 0.82f;
            g.randomness             = 0.35f;
            g.wing_asymmetry         = 0.55f;
            g.reserve_frac           = 0.08f;
            g.crest_affinity         = 0.60f;
            g.inf_frontage_m         = 11.5f;
            g.inf_ranks              = 4;
            g.elastic_flex_m         = 5.0f;
            g.brace_bias             = 0.45f;
            g.rotate_stamina_thresh  = 0.88f;
            g.cav_delay_prob         = 0.00f;
            g.cav_delay_s            = 0.00f;
            g.cleanup_broken_frac    = 0.25f;
            g.king_guard_radius_m    = 7.5f;
            g.retreat_panic_thresh   = 0.84f;
            g.archer_standoff_m      = 19.0f;
            g.kite_dist_m            = 12.5f;
            g.split_flank_thresh     = 0.75f;
            g.merge_depleted_frac    = 0.20f;
            g.cmd_squad_size         = 20;
            g.cmd_group_by           = 1;
            g.cmd_hop_delay_s        = 0.22f;
            g.defender_posture_shift = 0.15f;
            g.inf_wedge_bias         = 0.35f;
            g.focus_fire_bias        = 0.40f;
            g.split_echelon_bias     = 0.15f;
            g.order_delay_s          = 0.00f;
            break;

        case GEN_DEFENSIVE:
            g.w_agg                  = 0.72f;
            g.w_def                  = 1.38f;
            g.w_tac                  = 1.08f;
            g.randomness             = 0.10f;
            g.wing_asymmetry         = 0.00f;
            g.reserve_frac           = 0.30f;
            g.crest_affinity         = 1.50f;
            g.inf_frontage_m         = 12.0f;
            g.inf_ranks              = 4;
            g.elastic_flex_m         = 5.0f;
            g.brace_bias             = 0.85f;
            g.rotate_stamina_thresh  = 0.88f;
            g.cav_delay_prob         = 0.00f;
            g.cav_delay_s            = 0.00f;
            g.cleanup_broken_frac    = 0.25f;
            g.king_guard_radius_m    = 7.5f;
            g.retreat_panic_thresh   = 0.78f;
            g.archer_standoff_m      = 19.0f;
            g.kite_dist_m            = 12.5f;
            g.split_flank_thresh     = 0.30f;
            g.merge_depleted_frac    = 0.42f;
            g.cmd_squad_size         = 5;
            g.cmd_group_by           = 3;
            g.cmd_hop_delay_s        = 0.65f;
            g.defender_posture_shift = 0.50f;
            g.inf_wedge_bias         = 0.05f;
            g.focus_fire_bias        = 0.60f;
            g.split_echelon_bias     = 0.50f;
            g.order_delay_s          = 0.00f;
            break;

        case GEN_CHAMPION:
            /* Phase 4 Sep-CMA-ES + Multi-Fidelity evolved Champion (HoF g4, fixed difficulty):
             * 88.3% win / 79.2% KCap (120-battle 5-seed decisive: 82.5% Tac, 92.5% Agg, 90.0% Def),
             * 97.5% (39/40) H2H vs legacy Champion, +15.9% survival (t=+8.19) on 72 full 2000-agent 96s battles. */
            g.w_agg                  = 1.011f;
            g.w_def                  = 1.732f;
            g.w_tac                  = 0.797f;
            g.randomness             = 0.120f;
            g.wing_asymmetry         = -0.829f;
            g.reserve_frac           = 0.335f;
            g.crest_affinity         = 1.333f;
            g.inf_frontage_m         = 12.300f;
            g.inf_ranks              = 3;
            g.elastic_flex_m         = 2.378f;
            g.brace_bias             = 0.207f;
            g.rotate_stamina_thresh  = 0.556f;
            g.cav_delay_prob         = 0.116f;
            g.cav_delay_s            = 1.103f;
            g.cleanup_broken_frac    = 0.158f;
            g.king_guard_radius_m    = 4.138f;
            g.retreat_panic_thresh   = 0.797f;
            g.archer_standoff_m      = 17.281f;
            g.kite_dist_m            = 12.152f;
            g.split_flank_thresh     = 0.904f;
            g.merge_depleted_frac    = 0.414f;
            g.cmd_squad_size         = 8;
            g.cmd_group_by           = 1;
            g.cmd_hop_delay_s        = 0.450f;
            g.defender_posture_shift = -0.028f;
            g.inf_wedge_bias         = 0.208f;
            g.focus_fire_bias        = 0.705f;
            g.split_echelon_bias     = 0.046f;
            g.order_delay_s          = 0.022f;
            break;

        case GEN_TACTICIAN:
        default:
            g.w_agg                  = 1.00f;
            g.w_def                  = 1.10f;
            g.w_tac                  = 1.38f;
            g.randomness             = 0.15f;
            g.wing_asymmetry         = 0.20f;
            g.reserve_frac           = 0.25f;
            g.crest_affinity         = 1.10f;
            g.inf_frontage_m         = 12.0f;
            g.inf_ranks              = 4;
            g.elastic_flex_m         = 5.0f;
            g.brace_bias             = 0.45f;
            g.rotate_stamina_thresh  = 0.95f;
            g.cav_delay_prob         = 0.35f;
            g.cav_delay_s            = 1.50f;
            g.cleanup_broken_frac    = 0.25f;
            g.king_guard_radius_m    = 7.5f;
            g.retreat_panic_thresh   = 0.80f;
            g.archer_standoff_m      = 19.0f;
            g.kite_dist_m            = 12.5f;
            g.split_flank_thresh     = 0.60f;
            g.merge_depleted_frac    = 0.35f;
            g.cmd_squad_size         = 10;
            g.cmd_group_by           = 2;
            g.cmd_hop_delay_s        = 0.45f;
            g.defender_posture_shift = 0.35f;
            g.inf_wedge_bias         = 0.20f;
            g.focus_fire_bias        = 0.55f;
            g.split_echelon_bias     = 0.25f;
            g.order_delay_s          = 0.00f;
            break;
    }
    ai_general_clamp_genome(&g);
    return g;
}

int ai_general_load_genome(const char *path, GeneralGenome *out) {
    if (!path || !out) return 0;
    FILE *fp = fopen(path, "r");
    if (!fp) return 0;

    GeneralGenome g = ai_general_preset(GEN_TACTICIAN);
    char line[256];
    int parsed = 0;

    while (fgets(line, sizeof(line), fp)) {
        char *p = line;
        while (*p && isspace((unsigned char)*p)) p++;
        if (*p == '\0' || *p == '#' || (*p == '/' && (p[1] == '/' || p[1] == '*'))) continue;
        if (*p == '.') p++;
        char key[64];
        size_t ki = 0;
        while (*p && (isalnum((unsigned char)*p) || *p == '_') && ki + 1 < sizeof(key)) {
            key[ki++] = *p++;
        }
        key[ki] = '\0';
        if (ki == 0) continue;
        while (*p && isspace((unsigned char)*p)) p++;
        if (*p != '=') continue;
        p++;
        while (*p && isspace((unsigned char)*p)) p++;
        char *endp = NULL;
        float val = strtof(p, &endp);
        if (endp == p) continue;

        int matched = 1;
        if      (strcmp(key, "w_agg") == 0)                  g.w_agg = val;
        else if (strcmp(key, "w_def") == 0)                  g.w_def = val;
        else if (strcmp(key, "w_tac") == 0)                  g.w_tac = val;
        else if (strcmp(key, "randomness") == 0)             g.randomness = val;
        else if (strcmp(key, "wing_asymmetry") == 0)         g.wing_asymmetry = val;
        else if (strcmp(key, "reserve_frac") == 0)           g.reserve_frac = val;
        else if (strcmp(key, "crest_affinity") == 0)         g.crest_affinity = val;
        else if (strcmp(key, "inf_frontage_m") == 0)         g.inf_frontage_m = val;
        else if (strcmp(key, "inf_ranks") == 0)              g.inf_ranks = (int)lroundf(val);
        else if (strcmp(key, "elastic_flex_m") == 0)         g.elastic_flex_m = val;
        else if (strcmp(key, "brace_bias") == 0)             g.brace_bias = val;
        else if (strcmp(key, "rotate_stamina_thresh") == 0)  g.rotate_stamina_thresh = val;
        else if (strcmp(key, "cav_delay_prob") == 0)         g.cav_delay_prob = val;
        else if (strcmp(key, "cav_delay_s") == 0)            g.cav_delay_s = val;
        else if (strcmp(key, "cleanup_broken_frac") == 0)    g.cleanup_broken_frac = val;
        else if (strcmp(key, "king_guard_radius_m") == 0)    g.king_guard_radius_m = val;
        else if (strcmp(key, "retreat_panic_thresh") == 0)   g.retreat_panic_thresh = val;
        else if (strcmp(key, "archer_standoff_m") == 0)      g.archer_standoff_m = val;
        else if (strcmp(key, "kite_dist_m") == 0)            g.kite_dist_m = val;
        else if (strcmp(key, "split_flank_thresh") == 0)     g.split_flank_thresh = val;
        else if (strcmp(key, "merge_depleted_frac") == 0)    g.merge_depleted_frac = val;
        else if (strcmp(key, "cmd_squad_size") == 0)         g.cmd_squad_size = (int)lroundf(val);
        else if (strcmp(key, "cmd_group_by") == 0)           g.cmd_group_by = (int)lroundf(val);
        else if (strcmp(key, "cmd_hop_delay_s") == 0)        g.cmd_hop_delay_s = val;
        else if (strcmp(key, "defender_posture_shift") == 0) g.defender_posture_shift = val;
        else if (strcmp(key, "inf_wedge_bias") == 0)         g.inf_wedge_bias = val;
        else if (strcmp(key, "focus_fire_bias") == 0)        g.focus_fire_bias = val;
        else if (strcmp(key, "split_echelon_bias") == 0)     g.split_echelon_bias = val;
        else if (strcmp(key, "order_delay_s") == 0)          g.order_delay_s = val;
        else matched = 0;

        if (matched) parsed++;
    }
    fclose(fp);
    if (parsed == 0) return 0;
    ai_general_clamp_genome(&g);
    *out = g;
    return 1;
}

static WegoOrder make_ai_order_margin(const World *w, uint8_t fac, MobId mob, Vec2 anchor, float facing,
                                      int shape, float frontage_m, int ranks, int drill, float delay_s,
                                      float edge_margin_m) {
    WegoOrder o;
    memset(&o, 0, sizeof(o));
    o.active = 1;
    o.faction = fac;
    int cn = world_cmd_find_mob(w, mob);
    o.cmd_node = cn;
    o.mob_id = mob;
    float sp = (shape == FORM_WEDGE) ? 1.00f : 0.80f;
    o.anchor = world_clamp_formation_anchor(w, mob, anchor, facing, shape, frontage_m, ranks, sp, edge_margin_m);
    o.facing_rad = facing;
    o.shape = shape;
    o.frontage_m = frontage_m;
    o.target_ranks = ranks;
    o.spacing_m = sp;
    o.doctrine = drill;
    float relay_s = (cn != CMD_NONE) ? world_cmd_node_relay_delay(w, cn) : 0.0f;
    o.delay_s = delay_s + relay_s;
    return o;
}

static WegoOrder make_ai_order(const World *w, uint8_t fac, MobId mob, Vec2 anchor, float facing,
                               int shape, float frontage_m, int ranks, int drill, float delay_s) {
    return make_ai_order_margin(w, fac, mob, anchor, facing, shape, frontage_m, ranks, drill, delay_s, 4.5f);
}

/* Sample nearby terrain to find highest ground within ~6.5 m */
static void find_local_crest(const World *w, float cx, float cy, float S,
                             float *best_x, float *best_y, float *best_z) {
    *best_x = cx;
    *best_y = cy;
    *best_z = 0.0f;
    if (!world_terrain_enabled(w)) return;
    float z0 = 0.0f;
    world_sample_terrain(w, cx, cy, &z0, NULL, NULL);
    *best_z = z0;
    const float dirs[8][2] = {
        {1,0}, {-1,0}, {0,1}, {0,-1}, {0.707f,0.707f}, {-0.707f,0.707f}, {0.707f,-0.707f}, {-0.707f,-0.707f}
    };
    float step = 6.5f * S;
    for (int d = 0; d < 8; ++d) {
        Vec2 p = clamp_map(cx + dirs[d][0] * step, cy + dirs[d][1] * step);
        float z = 0.0f;
        world_sample_terrain(w, p.x, p.y, &z, NULL, NULL);
        if (z > *best_z + 0.15f) {
            *best_z = z;
            *best_x = p.x;
            *best_y = p.y;
        }
    }
}

/* Scan a deployment zone for the highest ground point within optional search bounds */
static void find_zone_crest(const World *w, Region zone, float pref_x, float pref_y,
                            float search_r_px, float *best_x, float *best_y, float *best_z) {
    *best_x = pref_x;
    *best_y = pref_y;
    *best_z = 0.0f;
    if (!world_terrain_enabled(w)) return;
    float z0 = 0.0f;
    world_sample_terrain(w, pref_x, pref_y, &z0, NULL, NULL);
    *best_z = z0;

    float x0 = zone.x + 22.0f;
    float x1 = zone.x + zone.w - 22.0f;
    float y0 = zone.y + 22.0f;
    float y1 = zone.y + zone.h - 22.0f;
    if (search_r_px > 0.0f) {
        if (pref_x - search_r_px > x0) x0 = pref_x - search_r_px;
        if (pref_x + search_r_px < x1) x1 = pref_x + search_r_px;
        if (pref_y - search_r_px > y0) y0 = pref_y - search_r_px;
        if (pref_y + search_r_px < y1) y1 = pref_y + search_r_px;
    }
    for (float y = y0; y <= y1; y += 20.0f) {
        for (float x = x0; x <= x1; x += 20.0f) {
            if (world_point_near_wall(w, x, y, 22.0f)) continue;
            float z = 0.0f;
            world_sample_terrain(w, x, y, &z, NULL, NULL);
            if (z > *best_z + 0.05f) {
                *best_z = z;
                *best_x = x;
                *best_y = y;
            }
        }
    }
}

static int gather_mob_intel(World *w, MobIntel info[64], int *out_slots) {
    Swarm *s = world_swarm(w);
    if (!s) return 0;
    int slots = world_mob_slots();
    if (slots > 64) slots = 64;
    memset(info, 0, sizeof(MobIntel) * 64);

    float min_fwd[64], max_fwd[64], min_lat[64], max_lat[64];
    double sum_fwd[64], sum_fwd2[64], sum_lat[64], sum_lat2[64];
    float sum_r[64];
    for (int i = 0; i < slots; ++i) {
        min_fwd[i] = 1e9f;  max_fwd[i] = -1e9f;
        min_lat[i] = 1e9f;  max_lat[i] = -1e9f;
        sum_fwd[i] = 0.0;   sum_fwd2[i] = 0.0;
        sum_lat[i] = 0.0;   sum_lat2[i] = 0.0;
        sum_r[i] = 0.0f;
    }

    for (size_t a = 0; a < s->count; ++a) {
        if (s->state[a] != AGENT_ACTIVE && s->state[a] != AGENT_ROUTING) continue;
        MobId mid = world_agent_mob(w, a);
        if (mid < 0 || mid >= slots) continue;
        MobIntel *mi = &info[mid];
        if (mi->faction == 0) {
            mi->id = mid;
            mi->faction = s->faction[a];
            mi->unit_type = s->unit_type[a];
            mi->doctrine = mob_doctrine(w, mid);
            mi->shape = mob_formation_shape(w, mid);
            mi->ai_mode = mob_tactical_ai(w, mid);
            float frad = (mi->faction == 1) ? 0.0f : PI_F;
            mob_formation_info(w, mid, NULL, &frad, NULL, NULL, NULL, NULL);
            mi->facing_rad = frad;
            mi->fx = cosf(frad);
            mi->fy = sinf(frad);
            mi->px = -mi->fy;
            mi->py = mi->fx;
        }
        if (s->state[a] == AGENT_ROUTING) {
            mi->routing_n++;
            mi->rcx += s->x[a];
            mi->rcy += s->y[a];
            continue;
        }
        mi->alive = 1;
        mi->alive_n++;
        float ax = s->x[a], ay = s->y[a];
        mi->cx += ax;
        mi->cy += ay;
        mi->vx += s->vx[a];
        mi->vy += s->vy[a];
        mi->avg_stamina += s->stamina[a];
        mi->mean_panic += s->panic[a];
        sum_r[mid] += s->r[a];

        float pf = ax * mi->fx + ay * mi->fy;
        float pl = ax * mi->px + ay * mi->py;
        if (pf < min_fwd[mid]) min_fwd[mid] = pf;
        if (pf > max_fwd[mid]) max_fwd[mid] = pf;
        if (pl < min_lat[mid]) min_lat[mid] = pl;
        if (pl > max_lat[mid]) max_lat[mid] = pl;
        sum_fwd[mid] += (double)pf;
        sum_fwd2[mid] += (double)pf * (double)pf;
        sum_lat[mid] += (double)pl;
        sum_lat2[mid] += (double)pl * (double)pl;
    }
    for (int i = 0; i < slots; ++i) {
        if (info[i].routing_n > 0) {
            float invr = 1.0f / (float)info[i].routing_n;
            info[i].rcx *= invr;
            info[i].rcy *= invr;
        }
        if (!info[i].alive || info[i].alive_n <= 0) {
            info[i].alive = 0;
            continue;
        }
        float inv = 1.0f / (float)info[i].alive_n;
        info[i].cx *= inv;
        info[i].cy *= inv;
        info[i].vx *= inv;
        info[i].vy *= inv;
        info[i].avg_stamina *= inv;
        info[i].mean_panic *= inv;

        float avg_r = sum_r[i] * inv;
        if (info[i].alive_n > 1) {
            double mf = sum_fwd[i] * (double)inv;
            double ml = sum_lat[i] * (double)inv;
            double vf = sum_fwd2[i] * (double)inv - mf * mf;
            double vl = sum_lat2[i] * (double)inv - ml * ml;
            float std_f = (vf > 0.0) ? (float)sqrt(vf) : 0.0f;
            float std_l = (vl > 0.0) ? (float)sqrt(vl) : 0.0f;
            float span_f = 0.5f * (max_fwd[i] - min_fwd[i]);
            float span_l = 0.5f * (max_lat[i] - min_lat[i]);
            /* Cap by 1.85*sigma so a single stray straggler cannot distort formation bounds */
            info[i].half_depth_px = fminf(span_f, 1.85f * std_f) + avg_r;
            info[i].half_front_px = fminf(span_l, 1.85f * std_l) + avg_r;
        } else {
            info[i].half_depth_px = avg_r;
            info[i].half_front_px = avg_r;
        }
        info[i].bound_r_px = hypotf(info[i].half_depth_px, info[i].half_front_px);
    }
    if (out_slots) *out_slots = slots;
    return 1;
}

static int is_royal_guard_or_king(const World *w, const MobIntel *mi, float S,
                                  int has_king, float kx, float ky, float guard_r_m) {
    if (!mi || !mi->alive) return 1;
    if (mi->alive_n <= 2) return 1;
    if (has_king && mi->shape == FORM_RING &&
        hypotf(mi->cx - kx, mi->cy - ky) / S < guard_r_m) {
        return 1;
    }
    (void)w;
    return 0;
}

int world_wego_ai_build_hierarchy_genome(World *w, uint8_t faction, const GeneralGenome *genome) {
    if (!w || faction == 0) return CMD_NONE;
    Swarm *s = world_swarm(w);
    if (!s || s->count == 0) return CMD_NONE;

    GeneralGenome g = genome ? *genome : ai_general_preset(GEN_TACTICIAN);
    ai_general_clamp_genome(&g);

    float S = world_px_per_meter(w);
    if (S < 1.0f) S = 18.0f;

    MobIntel info[64];
    int slots = 0;
    if (!gather_mob_intel(w, info, &slots)) return CMD_NONE;

    int king_a = world_king_agent(w, faction);
    int has_king = (king_a >= 0 && (size_t)king_a < s->count && s->state[(size_t)king_a] == AGENT_ACTIVE);
    Vec2 fb_k = fallback_king_pos(w, faction);
    float kx = has_king ? s->x[(size_t)king_a] : fb_k.x;
    float ky = has_king ? s->y[(size_t)king_a] : fb_k.y;

    MobId combat_mobs[64];
    int n_mobs = 0;
    for (int i = 0; i < slots; ++i) {
        const MobIntel *mi = &info[i];
        if (!mi->alive || mi->faction != faction) continue;
        if (is_royal_guard_or_king(w, mi, S, has_king, kx, ky, g.king_guard_radius_m)) continue;
        combat_mobs[n_mobs++] = mi->id;
    }
    if (n_mobs == 0) return CMD_NONE;

    world_cmd_clear_faction(w, faction);
    return world_cmd_build_hierarchy(w, faction, combat_mobs, n_mobs,
                                     g.cmd_group_by, g.cmd_squad_size, g.cmd_hop_delay_s);
}

int world_wego_ai_build_hierarchy(World *w, uint8_t faction, GeneralStyle style) {
    GeneralGenome g = ai_general_preset(style);
    return world_wego_ai_build_hierarchy_genome(w, faction, &g);
}

static void separate_anchor(Vec2 *pt, const Vec2 *placed, int n_placed, Region zone, float min_sep) {
    float zone_mid_y = zone.y + 0.5f * zone.h;
    for (int iter = 0; iter < 4; ++iter) {
        int moved = 0;
        for (int k = 0; k < n_placed; ++k) {
            float dx = pt->x - placed[k].x;
            float dy = pt->y - placed[k].y;
            float d = hypotf(dx, dy);
            if (d < min_sep) {
                float shift = (min_sep - d) + 6.0f;
                float dir_y = (dy >= 0.0f) ? 1.0f : -1.0f;
                if (fabsf(dy) < 1.0f) dir_y = (pt->y < zone_mid_y) ? -1.0f : 1.0f;
                pt->y += dir_y * shift;
                *pt = clamp_zone(pt->x, pt->y, zone);
                moved = 1;
            }
        }
        if (!moved) break;
    }
}

void world_wego_ai_deploy_genome(World *w, uint8_t faction, const GeneralGenome *genome) {
    if (!w || faction == 0) return;
    Swarm *s = world_swarm(w);
    if (!s || s->count == 0) return;

    GeneralGenome g = genome ? *genome : ai_general_preset(GEN_TACTICIAN);
    ai_general_clamp_genome(&g);

    float S = world_px_per_meter(w);
    if (S < 1.0f) S = 18.0f;

    uint8_t enemy_fac = (faction == 1) ? 2 : 1;
    Region zone, ezone;
    world_deploy_zone(w, faction, &zone);
    world_deploy_zone(w, enemy_fac, &ezone);
    float battle_cx = 0.5f * ((zone.x + 0.5f * zone.w) + (ezone.x + 0.5f * ezone.w));
    float battle_cy = 0.5f * ((zone.y + 0.5f * zone.h) + (ezone.y + 0.5f * ezone.h));
    float fwd = (faction == 1) ? 1.0f : -1.0f;
    float base_face = (faction == 1) ? 0.0f : PI_F;

    MobIntel info[64];
    int slots = 0;
    if (!gather_mob_intel(w, info, &slots)) return;

    int king_a = world_king_agent(w, faction);
    int has_king = (king_a >= 0 && (size_t)king_a < s->count && s->state[(size_t)king_a] == AGENT_ACTIVE);
    Vec2 fb_k = fallback_king_pos(w, faction);
    float kx = has_king ? s->x[(size_t)king_a] : fb_k.x;
    float ky = has_king ? s->y[(size_t)king_a] : fb_k.y;

    /* Optional pre-battle WEGO_DEPLOY split for high-initiative splitting generals */
    if (g.split_flank_thresh >= 0.78f) {
        int f_combat = 0;
        MobId best_sp = MOB_NONE;
        int best_n = 0;
        for (int i = 0; i < slots; ++i) {
            const MobIntel *mi = &info[i];
            if (!mi->alive || mi->faction != faction) continue;
            if (is_royal_guard_or_king(w, mi, S, has_king, kx, ky, g.king_guard_radius_m)) continue;
            f_combat++;
            int min_pre = (mi->unit_type == UNIT_CAVALRY) ? 70 : (mi->unit_type == UNIT_INFANTRY ? 120 : 9999);
            if (mi->alive_n >= min_pre && mi->alive_n > best_n && mob_can_split(w, mi->id)) {
                best_n = mi->alive_n;
                best_sp = mi->id;
            }
        }
        if (f_combat < 7 && best_sp != MOB_NONE) {
            int smode = (g.split_echelon_bias >= 0.55f) ? MOB_SPLIT_MODE_ECHELON : MOB_SPLIT_MODE_WINGS;
            if (mob_split_half(w, best_sp, smode) != MOB_NONE) {
                if (!gather_mob_intel(w, info, &slots)) return;
            }
        }
    }

    MobId inf_mobs[64], arch_mobs[64], cav_mobs[64];
    int n_inf = 0, n_arch = 0, n_cav = 0;
    int tot_combat = 0;

    for (int i = 0; i < slots; ++i) {
        const MobIntel *mi = &info[i];
        if (!mi->alive || mi->faction != faction) continue;
        if (is_royal_guard_or_king(w, mi, S, has_king, kx, ky, g.king_guard_radius_m)) continue;
        tot_combat += mi->alive_n;
        if (mi->unit_type == UNIT_ARCHER)       arch_mobs[n_arch++] = mi->id;
        else if (mi->unit_type == UNIT_CAVALRY) cav_mobs[n_cav++]   = mi->id;
        else                                    inf_mobs[n_inf++]   = mi->id;
    }

    /* Sort infantry mobs largest -> smallest so inf_mobs[0] is the main center battle line */
    for (int i = 1; i < n_inf; ++i) {
        MobId key = inf_mobs[i];
        int j = i - 1;
        while (j >= 0 && info[inf_mobs[j]].alive_n < info[key].alive_n) {
            inf_mobs[j + 1] = inf_mobs[j];
            j--;
        }
        inf_mobs[j + 1] = key;
    }

    /* Role-aware posture shift on asymmetric scenarios (zero shift on FACTION_ROLE_SYMMETRIC) */
    int fac_role = world_faction_role(w, faction);
    float eff_agg = g.w_agg;
    float eff_def = g.w_def;
    if (fac_role == FACTION_ROLE_DEFENDER) {
        eff_def = clampf_val(eff_def + g.defender_posture_shift, 0.35f, 2.40f);
        eff_agg = clampf_val(eff_agg - 0.45f * g.defender_posture_shift, 0.35f, 2.40f);
    } else if (fac_role == FACTION_ROLE_ATTACKER) {
        eff_agg = clampf_val(eff_agg + 0.65f * g.defender_posture_shift, 0.35f, 2.40f);
        eff_def = clampf_val(eff_def - 0.35f * g.defender_posture_shift, 0.35f, 2.40f);
    }

    /* Zone depth bands & vertical center */
    float zone_cy = zone.y + 0.5f * zone.h;
    float mid_off  = fminf(0.12f * (float)WIN_WIDTH, zone.w * 0.34f);
    float rear_off = fminf(0.20f * (float)WIN_WIDTH, zone.w * 0.56f);
    float front_x = (faction == 1) ? (zone.x + zone.w - 34.0f) : (zone.x + 34.0f);
    float mid_x   = front_x - fwd * mid_off;
    float rear_x  = front_x - fwd * rear_off;
    /* Defensive posture starts slightly deeper inside deployment zone */
    if (eff_def > eff_agg + 0.15f) {
        front_x -= fwd * 22.0f;
    } else if (eff_agg > eff_def + 0.15f) {
        front_x += fwd * 10.0f;
    }

    float wing_shift_y = g.wing_asymmetry * fminf(0.12f * (float)WIN_HEIGHT, zone.h * 0.16f); /* -North / +South */
    float overload_fwd = fabsf(g.wing_asymmetry) * fminf(28.0f, zone.w * 0.10f);
    float crest_blend  = clampf_val(g.crest_affinity * 0.50f, 0.0f, 1.0f);

    Vec2 placed[64];
    int n_placed = 0;

    /* 1. Determine which secondary infantry mobs are held in reserve (from smallest upward) */
    int is_reserve[64];
    memset(is_reserve, 0, sizeof(is_reserve));
    if (n_inf >= 2 && g.reserve_frac >= 0.12f && tot_combat > 0) {
        int res_soldiers = 0;
        for (int i = n_inf - 1; i >= 1; --i) {
            int sz = info[inf_mobs[i]].alive_n;
            float next_frac = (float)(res_soldiers + sz) / (float)tot_combat;
            if (res_soldiers == 0 || next_frac <= g.reserve_frac + 0.06f) {
                is_reserve[i] = 1;
                res_soldiers += sz;
                if ((float)res_soldiers / (float)tot_combat >= g.reserve_frac) break;
            }
        }
    }

    /* 2. Deploy Infantry (Main Center Line + Active Flank Wings + Rear Reserve) */
    int flank_idx = 0;
    for (int i = 0; i < n_inf; ++i) {
        MobId mid = inf_mobs[i];
        Vec2 anchor;
        int doc;
        float front_m = g.inf_frontage_m;
        int ranks = g.inf_ranks;

        if (i == 0) {
            /* Main center battle line */
            float ax = front_x;
            float ay = zone_cy + wing_shift_y * 0.45f;
            anchor = clamp_zone(ax, ay, zone);
            if (world_terrain_enabled(w) && g.crest_affinity > 0.50f) {
                float cx = anchor.x, cy = anchor.y, cz = 0.0f, z0 = 0.0f;
                world_sample_terrain(w, anchor.x, anchor.y, &z0, NULL, NULL);
                find_zone_crest(w, zone, anchor.x, anchor.y, fminf(70.0f, 0.22f * zone.w), &cx, &cy, &cz);
                if (cz > z0 + 0.25f) {
                    anchor = clamp_zone(anchor.x + (cx - anchor.x) * (crest_blend * 0.55f),
                                        anchor.y + (cy - anchor.y) * (crest_blend * 0.55f), zone);
                }
            }
            if (g.w_agg > g.w_def + 0.20f) doc = DRILL_PUSH;
            else if (g.brace_bias >= 0.65f) doc = DRILL_BRACE;
            else doc = DRILL_ELASTIC_HOLD;
            mob_set_tactical_ai(w, mid, AI_HOLD_COUNTER);
        } else if (is_reserve[i]) {
            /* Rear reserve behind center/refused wing */
            float ax = rear_x;
            float ay = zone_cy - wing_shift_y * 0.35f;
            anchor = clamp_zone(ax, ay, zone);
            front_m = clampf_val(g.inf_frontage_m * 0.85f, 7.0f, 18.0f);
            doc = DRILL_ELASTIC_HOLD;
            mob_set_tactical_ai(w, mid, AI_RESERVE);
        } else {
            /* Active flank corps pushed toward overloaded wing */
            float side = (g.wing_asymmetry >= 0.0f) ? 1.0f : -1.0f;
            if (flank_idx & 1) side = -side;
            flank_idx++;
            float ax = front_x - fwd * 14.0f + fwd * overload_fwd * 0.55f;
            float ay = zone_cy + side * (fminf(0.21f * (float)WIN_HEIGHT, zone.h * 0.28f) + fabsf(g.wing_asymmetry) * 30.0f);
            anchor = clamp_zone(ax, ay, zone);
            front_m = clampf_val(g.inf_frontage_m * 0.90f, 7.0f, 18.0f);
            doc = (g.w_agg >= 1.15f) ? DRILL_PUSH : DRILL_ELASTIC_HOLD;
            mob_set_tactical_ai(w, mid, AI_HOLD_COUNTER);
        }

        separate_anchor(&anchor, placed, n_placed, zone, 58.0f);
        mob_set_doctrine(w, mid, doc);
        mob_set_formation_flex(w, mid, (doc == DRILL_ELASTIC_HOLD) ? g.elastic_flex_m : 0.0f);
        anchor = world_clamp_formation_anchor_rect(w, mid, anchor, base_face, FORM_LINE,
                                                   front_m, ranks, 0.78f, zone, 2.5f, 1.5f);
        placed[n_placed++] = anchor;
        mob_deploy_formation(w, mid, anchor, base_face, FORM_LINE, front_m, ranks, 0.78f);
    }

    /* 3. Deploy Archers (seek elevated ridges inside deployment zone weighted by crest_affinity) */
    for (int i = 0; i < n_arch; ++i) {
        MobId mid = arch_mobs[i];
        float default_side = (g.wing_asymmetry < -0.35f) ? 1.0f : -1.0f; /* usually North ridge unless North overloaded */
        if (i & 1) default_side = -default_side;
        float ax = mid_x + fwd * 30.0f;
        float ay = zone_cy + default_side * fminf(0.29f * (float)WIN_HEIGHT, zone.h * 0.35f);
        Vec2 anchor = clamp_zone(ax, ay, zone);

        if (world_terrain_enabled(w) && g.crest_affinity > 0.20f) {
            float cx = anchor.x, cy = anchor.y, cz = 0.0f, z0 = 0.0f;
            world_sample_terrain(w, anchor.x, anchor.y, &z0, NULL, NULL);
            /* Split multi-archer batteries across North/South zone halves so each claims its own ridge */
            Region scan_zone = zone;
            if (n_arch >= 2) {
                if (default_side < 0.0f) {
                    scan_zone.h = 0.5f * zone.h;
                } else {
                    scan_zone.y = zone_cy;
                    scan_zone.h = 0.5f * zone.h;
                }
            }
            find_zone_crest(w, scan_zone, anchor.x, anchor.y, 0.0f, &cx, &cy, &cz);
            if (cz > z0 + 0.15f || cz > 0.8f) {
                float w_c = clampf_val(g.crest_affinity * 0.65f, 0.0f, 1.0f);
                anchor = clamp_zone(anchor.x + (cx - anchor.x) * w_c,
                                    anchor.y + (cy - anchor.y) * w_c, zone);
            }
        }

        separate_anchor(&anchor, placed, n_placed, zone, 54.0f);
        float aface = atan2f(battle_cy - anchor.y, battle_cx - anchor.x);
        mob_set_doctrine(w, mid, DRILL_SKIRMISH);
        mob_set_formation_flex(w, mid, 0.0f);
        anchor = world_clamp_formation_anchor_rect(w, mid, anchor, aface, FORM_SKIRMISH,
                                                   12.0f, 2, 0.80f, zone, 2.5f, 1.5f);
        aface = atan2f(battle_cy - anchor.y, battle_cx - anchor.x);
        anchor = world_clamp_formation_anchor_rect(w, mid, anchor, aface, FORM_SKIRMISH,
                                                   12.0f, 2, 0.80f, zone, 2.5f, 1.5f);
        placed[n_placed++] = anchor;
        mob_deploy_formation(w, mid, anchor, aface, FORM_SKIRMISH, 12.0f, 2, 0.80f);
    }

    /* 4. Deploy Cavalry Wings (weighted onto overloaded wing, echeloned forward for Aggressive) */
    for (int i = 0; i < n_cav; ++i) {
        MobId mid = cav_mobs[i];
        float cav_side = (g.wing_asymmetry < -0.15f) ? -1.0f : 1.0f;
        if (i & 1) cav_side = -cav_side;
        float ax = (g.w_agg >= 1.15f) ? (front_x - fwd * 28.0f) : (mid_x + fwd * 36.0f);
        ax += fwd * overload_fwd * 0.45f;
        float ay = zone_cy + cav_side * (fminf(0.275f * (float)WIN_HEIGHT, zone.h * 0.34f) + fabsf(g.wing_asymmetry) * 30.0f);
        Vec2 anchor = clamp_zone(ax, ay, zone);

        separate_anchor(&anchor, placed, n_placed, zone, 58.0f);
        mob_set_doctrine(w, mid, DRILL_NONE);
        mob_set_formation_flex(w, mid, 0.0f);
        anchor = world_clamp_formation_anchor_rect(w, mid, anchor, base_face, FORM_WEDGE,
                                                   0.0f, 0, 1.05f, zone, 2.5f, 1.5f);
        placed[n_placed++] = anchor;
        mob_deploy_formation(w, mid, anchor, base_face, FORM_WEDGE, 0.0f, 0, 1.05f);
    }

    /* 4b. Deploy King & Royal Guard 12m behind combat center of mass, >= 9m away from borders/corners */
    if (has_king && n_placed > 0) {
        MobId kmob = world_agent_mob(w, (size_t)king_a);
        if (kmob != MOB_NONE) {
            float cmx = 0.0f, cmy = 0.0f;
            for (int k = 0; k < n_placed; ++k) {
                cmx += placed[k].x;
                cmy += placed[k].y;
            }
            cmx /= (float)n_placed;
            cmy /= (float)n_placed;
            float kpad = fmaxf(9.0f * S, 0.14f * (float)WIN_HEIGHT);
            if (kpad > 0.32f * (float)WIN_HEIGHT) kpad = 0.32f * (float)WIN_HEIGHT;
            Vec2 kpos = vec2(clampf_val(cmx - fwd * 12.0f * S, kpad, (float)WIN_WIDTH - kpad),
                             clampf_val(cmy, kpad, (float)WIN_HEIGHT - kpad));
            /* Find Royal Guard ring mob if attached so its full ring footprint stays in-zone & wall-clear */
            MobId gmob = MOB_NONE;
            for (int i = 0; i < slots; ++i) {
                const MobIntel *mi = &info[i];
                if (mi->alive && mi->faction == faction && mi->id != kmob && mi->shape == FORM_RING) {
                    gmob = mi->id;
                    break;
                }
            }
            Region kzone = zone;
            float kx0 = fmaxf(kzone.x, kpad);
            float ky0 = fmaxf(kzone.y, kpad);
            float kx1 = fminf(kzone.x + kzone.w, (float)WIN_WIDTH - kpad);
            float ky1 = fminf(kzone.y + kzone.h, (float)WIN_HEIGHT - kpad);
            if (kx1 > kx0 + 8.0f && ky1 > ky0 + 8.0f) {
                kzone = region_rect(kx0, ky0, kx1 - kx0, ky1 - ky0);
            }
            if (gmob != MOB_NONE) {
                kpos = world_clamp_formation_anchor_rect(w, gmob, kpos, base_face, FORM_RING,
                                                         0.0f, 0, 0.70f, kzone, 3.5f, 2.0f);
            } else {
                kpos = world_clamp_formation_anchor_rect(w, kmob, kpos, base_face, FORM_LINE,
                                                         0.0f, 1, 0.80f, kzone, 3.5f, 2.0f);
            }
            mob_set_retreat(w, kmob, kpos);
            if (gmob != MOB_NONE) mob_set_retreat(w, gmob, kpos);
            mob_deploy_formation(w, kmob, kpos, base_face, FORM_LINE, 0.0f, 1, 0.80f);
        }
    }

    /* 5. Build general-specific command hierarchy (squads, regiments, hop delay) */
    world_wego_ai_build_hierarchy_genome(w, faction, &g);
}

void world_wego_ai_deploy(World *w, uint8_t faction, GeneralStyle style) {
    GeneralGenome g = ai_general_preset(style);
    world_wego_ai_deploy_genome(w, faction, &g);
}

/* Phase 3B: Genome-driven dynamic team merging (depleted same-type neighbors) &
   splitting (large healthy flankers / King-pursuit detachments), bounded by
   minimum-size guardrails and per-mob cooldown hysteresis. Returns 1 if mobs changed. */
static int ai_try_dynamic_reorg(World *w, uint8_t faction, uint8_t enemy_fac,
                                const GeneralGenome *g, float S,
                                const MobIntel info[64], int slots,
                                int has_my_king, float my_kx, float my_ky,
                                int en_king_uncaptured, float en_kx, float en_ky,
                                int enemy_broken) {
    if (!w || !g || world_wego_turn(w) < 2) return 0;

    /* 1. Try merging two adjacent depleted same-type combat mobs to restore mass & prevent routs */
    if (g->merge_depleted_frac > 0.05f) {
        MobId best_dst = MOB_NONE, best_src = MOB_NONE;
        float best_dist = 1e9f;
        for (int i = 0; i < slots; ++i) {
            const MobIntel *mi = &info[i];
            if (!mi->alive || mi->faction != faction) continue;
            if (is_royal_guard_or_king(w, mi, S, has_my_king, my_kx, my_ky, g->king_guard_radius_m)) continue;
            int init_i = mob_initial_count(w, mi->id);
            float frac_i = (init_i > 0) ? ((float)mi->alive_n / (float)init_i) : 1.0f;
            if (frac_i > g->merge_depleted_frac + 0.20f) continue;

            for (int j = i + 1; j < slots; ++j) {
                const MobIntel *mj = &info[j];
                if (!mj->alive || mj->faction != faction || mj->unit_type != mi->unit_type) continue;
                if (is_royal_guard_or_king(w, mj, S, has_my_king, my_kx, my_ky, g->king_guard_radius_m)) continue;
                int init_j = mob_initial_count(w, mj->id);
                float frac_j = (init_j > 0) ? ((float)mj->alive_n / (float)init_j) : 1.0f;

                int both_dep = (frac_i <= g->merge_depleted_frac && frac_j <= g->merge_depleted_frac);
                int one_crit = ((frac_i <= g->merge_depleted_frac * 0.65f && mi->alive_n <= 18 &&
                                 frac_j <= g->merge_depleted_frac + 0.20f) ||
                                (frac_j <= g->merge_depleted_frac * 0.65f && mj->alive_n <= 18 &&
                                 frac_i <= g->merge_depleted_frac + 0.20f));
                if (!both_dep && !one_crit) continue;
                if (!mob_can_merge(w, mi->id, mj->id, 16.0f)) continue;

                float d_m = mob_edge_dist_m(mi, mj, S);
                if (d_m < best_dist) {
                    best_dist = d_m;
                    if (mi->alive_n >= mj->alive_n) { best_dst = mi->id; best_src = mj->id; }
                    else                            { best_dst = mj->id; best_src = mi->id; }
                }
            }
        }
        if (best_dst != MOB_NONE && best_src != MOB_NONE) {
            if (mob_merge_tactical(w, best_dst, best_src, 16.0f) != MOB_NONE) {
                return 1;
            }
        }
    }

    /* 2. Try splitting a large healthy unengaged infantry/cavalry mob to flank or pursue the King */
    if (g->split_flank_thresh >= 0.35f) {
        int friendly_combat = 0;
        for (int i = 0; i < slots; ++i) {
            const MobIntel *al = &info[i];
            if (!al->alive || al->faction != faction) continue;
            if (is_royal_guard_or_king(w, al, S, has_my_king, my_kx, my_ky, g->king_guard_radius_m)) continue;
            friendly_combat++;
        }
        if (friendly_combat >= 8) return 0;

        /* Require large enough mass that each half remains combat-viable (no shattering 50-man centers) */
        int inf_min_n = (int)lroundf(116.0f - g->split_flank_thresh * 44.0f);
        if (inf_min_n < 2 * MOB_SPLIT_MIN_ACTIVE) inf_min_n = 2 * MOB_SPLIT_MIN_ACTIVE;
        int cav_min_n = (int)lroundf(64.0f - g->split_flank_thresh * 24.0f);
        if (cav_min_n < 2 * MOB_SPLIT_MIN_ACTIVE) cav_min_n = 2 * MOB_SPLIT_MIN_ACTIVE;

        MobId best_split = MOB_NONE;
        float best_score = 0.0f;
        for (int i = 0; i < slots; ++i) {
            const MobIntel *me = &info[i];
            if (!me->alive || me->faction != faction) continue;
            if (me->unit_type != UNIT_INFANTRY && me->unit_type != UNIT_CAVALRY) continue;
            if (is_royal_guard_or_king(w, me, S, has_my_king, my_kx, my_ky, g->king_guard_radius_m)) continue;
            int min_n = (me->unit_type == UNIT_CAVALRY) ? cav_min_n : inf_min_n;
            if (me->alive_n < min_n || me->mean_panic >= 0.25f || me->avg_stamina < 0.55f) continue;
            if (!mob_can_split(w, me->id)) continue;

            /* Check nearest enemy and total local enemy force within 22m (edge-to-edge) */
            float d_any = 1e9f;
            int local_en_n = 0;
            for (int j = 0; j < slots; ++j) {
                const MobIntel *en = &info[j];
                if (!en->alive || en->faction != enemy_fac || en->alive_n <= 2) continue;
                float dm = mob_edge_dist_m(me, en, S);
                if (dm < d_any) d_any = dm;
                if (dm <= 22.0f) local_en_n += en->alive_n;
            }
            if (d_any > 40.0f) continue;

            /* Check whether ANOTHER friendly infantry mob is already pinning an enemy infantry line */
            int other_pinned = 0;
            for (int j = 0; j < slots && !other_pinned; ++j) {
                const MobIntel *en = &info[j];
                if (!en->alive || en->faction != enemy_fac || en->unit_type != UNIT_INFANTRY) continue;
                for (int k = 0; k < slots; ++k) {
                    const MobIntel *al = &info[k];
                    if (!al->alive || al->faction != faction || al->id == me->id) continue;
                    if (al->unit_type != UNIT_INFANTRY || al->alive_n < 20) continue;
                    if (mob_edge_dist_m(al, en, S) < 6.5f) {
                        other_pinned = 1;
                        break;
                    }
                }
            }

            float d_en_king = en_king_uncaptured ? mob_point_edge_dist_m(me, en_kx, en_ky, S) : 1e9f;
            int king_opp = en_king_uncaptured && (enemy_broken || d_en_king < 20.0f) && d_any < 26.0f;
            int local_sup = (local_en_n > 0 && (float)me->alive_n >= 1.55f * (float)local_en_n);
            int flank_opp = (d_any >= 5.5f && d_any <= 32.0f) && (other_pinned || local_sup);
            if (!king_opp && !flank_opp) continue;

            float sc = (float)(me->alive_n - min_n) + (king_opp ? 28.0f : 14.0f) * g->split_flank_thresh;
            if (sc > best_score) {
                best_score = sc;
                best_split = me->id;
            }
        }
        if (best_split != MOB_NONE) {
            int smode = (g->split_echelon_bias >= 0.55f ||
                         (world_faction_role(w, faction) == FACTION_ROLE_DEFENDER && g->split_echelon_bias >= 0.40f))
                        ? MOB_SPLIT_MODE_ECHELON : MOB_SPLIT_MODE_WINGS;
            if (mob_split_half(w, best_split, smode) != MOB_NONE) {
                return 1;
            }
        }
    }

    return 0;
}

typedef struct {
    int slot;
    int group_prio;  /* 0=infantry, 1=cavalry, 2=archer */
    float dist_m;    /* nearest enemy edge distance */
} PlanOrderEntry;

static int cmp_plan_order(const void *a, const void *b) {
    const PlanOrderEntry *pa = (const PlanOrderEntry *)a;
    const PlanOrderEntry *pb = (const PlanOrderEntry *)b;
    if (pa->group_prio != pb->group_prio) return pa->group_prio - pb->group_prio;
    if (pa->dist_m < pb->dist_m) return -1;
    if (pa->dist_m > pb->dist_m) return 1;
    return pa->slot - pb->slot;
}

void world_wego_ai_plan_genome(World *w, uint8_t faction, const GeneralGenome *genome,
                               float randomness_override) {
    if (!w || faction == 0) return;
    Swarm *s = world_swarm(w);
    if (!s || s->count == 0) return;

    GeneralGenome g = genome ? *genome : ai_general_preset(GEN_TACTICIAN);
    ai_general_clamp_genome(&g);

    float S = world_px_per_meter(w);
    if (S < 1.0f) S = 18.0f;
    float rand_amt = clampf_val(randomness_override >= 0.0f ? randomness_override : g.randomness, 0.0f, 1.0f);
    uint8_t enemy_fac = (faction == 1) ? 2 : 1;
    int cur_turn = world_wego_turn(w);

    /* 1. Build battlefield perception snapshot (visible state only — true fog of intent) */
    MobIntel info[64];
    int slots = 0;
    if (!gather_mob_intel(w, info, &slots)) return;

    int en_active_combat = 0;
    int en_total_combat = 0;
    for (size_t a = 0; a < s->count; ++a) {
        if (s->faction[a] == enemy_fac && s->role[a] != ROLE_KING) {
            en_total_combat++;
            if (s->state[a] == AGENT_ACTIVE) en_active_combat++;
        }
    }

    /* Army-level King awareness (map-size & deploy-zone derived fallbacks) */
    int my_king_a = world_king_agent(w, faction);
    int has_my_king = (my_king_a >= 0 && (size_t)my_king_a < s->count && s->state[(size_t)my_king_a] == AGENT_ACTIVE);
    Vec2 my_fb_k = fallback_king_pos(w, faction);
    float my_kx = has_my_king ? s->x[(size_t)my_king_a] : my_fb_k.x;
    float my_ky = has_my_king ? s->y[(size_t)my_king_a] : my_fb_k.y;

    int en_king_a = world_king_agent(w, enemy_fac);
    int has_en_king = (en_king_a >= 0 && (size_t)en_king_a < s->count && s->state[(size_t)en_king_a] == AGENT_ACTIVE);
    Vec2 en_fb_k = fallback_king_pos(w, enemy_fac);
    float en_kx = has_en_king ? s->x[(size_t)en_king_a] : en_fb_k.x;
    float en_ky = has_en_king ? s->y[(size_t)en_king_a] : en_fb_k.y;
    int en_king_uncaptured = has_en_king && !world_king_captured(w, enemy_fac) &&
                             world_king_capture(w, enemy_fac) < 1.0f;
    float en_strength_frac = (en_total_combat > 0) ? ((float)en_active_combat / (float)en_total_combat) : 0.0f;
    int enemy_broken = (en_total_combat > 0 && en_strength_frac < g.cleanup_broken_frac);

    /* Phase 3B: On-the-fly tactical split/merge before issuing this turn's orders */
    if (ai_try_dynamic_reorg(w, faction, enemy_fac, &g, S, info, slots,
                             has_my_king, my_kx, my_ky,
                             en_king_uncaptured, en_kx, en_ky, enemy_broken)) {
        if (!gather_mob_intel(w, info, &slots)) return;
    }

    /* Count friendly combat mobs, battle-line center of mass, and engagement state (edge-aware) */
    int friendly_combat_mobs = 0;
    int my_engaged = 0;
    float my_line_cx = 0.0f, my_line_cy = 0.0f;
    int my_line_n = 0;
    float army_cm_x = 0.0f, army_cm_y = 0.0f;
    int army_cm_w = 0;
    int my_melee_count = 0;
    int my_melee_soldiers = 0;
    for (int i = 0; i < slots; ++i) {
        const MobIntel *al = &info[i];
        if (!al->alive || al->faction != faction) continue;
        if (is_royal_guard_or_king(w, al, S, has_my_king, my_kx, my_ky, g.king_guard_radius_m)) continue;
        friendly_combat_mobs++;
        army_cm_x += al->cx * (float)al->alive_n;
        army_cm_y += al->cy * (float)al->alive_n;
        army_cm_w += al->alive_n;
        if (al->unit_type != UNIT_ARCHER) {
            my_melee_count++;
            my_melee_soldiers += al->alive_n;
        }
        if (al->unit_type == UNIT_INFANTRY && al->ai_mode != AI_RESERVE) {
            my_line_cx += al->cx;
            my_line_cy += al->cy;
            my_line_n++;
        }
        if (al->avg_stamina < 0.80f || al->mean_panic > 0.15f) my_engaged = 1;
        for (int j = 0; j < slots && !my_engaged; ++j) {
            const MobIntel *en = &info[j];
            if (!en->alive || en->faction != enemy_fac || en->alive_n <= 2) continue;
            if (mob_edge_dist_m(al, en, S) < 6.5f) my_engaged = 1;
        }
    }
    if (my_line_n > 0) {
        my_line_cx /= (float)my_line_n;
        my_line_cy /= (float)my_line_n;
    }
    if (army_cm_w > 0) {
        army_cm_x /= (float)army_cm_w;
        army_cm_y /= (float)army_cm_w;
    }
    float avg_my_melee_n = (my_melee_count > 0) ? ((float)my_melee_soldiers / (float)my_melee_count) : 40.0f;
    if (avg_my_melee_n < 12.0f) avg_my_melee_n = 12.0f;

    /* Find closest enemy threat to our King (edge-to-point distance) */
    int king_threat = -1;
    float d_king_threat = 1e9f;
    if (has_my_king) {
        for (int j = 0; j < slots; ++j) {
            const MobIntel *en = &info[j];
            if (!en->alive || en->faction != enemy_fac || en->alive_n < 8) continue;
            float dk = mob_point_edge_dist_m(en, my_kx, my_ky, S);
            if (dk < d_king_threat) {
                d_king_threat = dk;
                king_threat = j;
            }
        }
    }

    /* Identify which enemy infantry mobs are already pinned by one of our infantry mobs (edge-to-edge) */
    int pinned_by[64];
    for (int j = 0; j < 64; ++j) pinned_by[j] = -1;
    for (int j = 0; j < slots; ++j) {
        const MobIntel *en = &info[j];
        if (!en->alive || en->faction != enemy_fac || en->unit_type != UNIT_INFANTRY) continue;
        float best_d = 7.0f;
        for (int i = 0; i < slots; ++i) {
            const MobIntel *al = &info[i];
            if (!al->alive || al->faction != faction || al->unit_type != UNIT_INFANTRY || al->alive_n < 15) continue;
            float d = mob_edge_dist_m(al, en, S);
            if (d < best_d) {
                best_d = d;
                pinned_by[j] = i;
            }
        }
    }

    /* Army-level target saturation caps & planning order */
    int en_melee_cap[64];
    int assigned_melee[64];
    int assigned_flank[64];
    int assigned_ranged[64];
    memset(assigned_melee, 0, sizeof(assigned_melee));
    memset(assigned_flank, 0, sizeof(assigned_flank));
    memset(assigned_ranged, 0, sizeof(assigned_ranged));
    int active_enemy_mobs = 0;
    for (int j = 0; j < slots; ++j) {
        const MobIntel *en = &info[j];
        if (!en->alive || en->faction != enemy_fac || en->alive_n <= 2) {
            en_melee_cap[j] = 1;
            continue;
        }
        active_enemy_mobs++;
        if (en->unit_type == UNIT_ARCHER) {
            en_melee_cap[j] = 1;
        } else {
            float sz_ratio = (float)en->alive_n / avg_my_melee_n;
            int cap = (sz_ratio >= 2.20f) ? 3 : ((sz_ratio >= 1.25f) ? 2 : 1);
            en_melee_cap[j] = cap;
        }
    }

    /* Order friendly mobs: front-line infantry first -> free infantry -> cavalry -> archers */
    PlanOrderEntry plan_order[64];
    int n_plan = 0;
    for (int i = 0; i < slots; ++i) {
        const MobIntel *me = &info[i];
        if (!me->alive || me->faction != faction) continue;
        if (is_royal_guard_or_king(w, me, S, has_my_king, my_kx, my_ky, g.king_guard_radius_m)) continue;
        float min_d = 1e9f;
        for (int j = 0; j < slots; ++j) {
            const MobIntel *en = &info[j];
            if (!en->alive || en->faction != enemy_fac || en->alive_n <= 2) continue;
            float dm = mob_edge_dist_m(me, en, S);
            if (dm < min_d) min_d = dm;
        }
        plan_order[n_plan].slot = i;
        plan_order[n_plan].group_prio = (me->unit_type == UNIT_INFANTRY) ? 0 :
                                        (me->unit_type == UNIT_CAVALRY ? 1 : 2);
        plan_order[n_plan].dist_m = min_d;
        n_plan++;
    }
    qsort(plan_order, (size_t)n_plan, sizeof(PlanOrderEntry), cmp_plan_order);

    float w_agg = g.w_agg;
    float w_def = g.w_def;
    float w_tac = g.w_tac;
    {
        int fac_role = world_faction_role(w, faction);
        if (fac_role == FACTION_ROLE_DEFENDER) {
            w_def = clampf_val(w_def + g.defender_posture_shift, 0.35f, 2.40f);
            w_agg = clampf_val(w_agg - 0.45f * g.defender_posture_shift, 0.35f, 2.40f);
        } else if (fac_role == FACTION_ROLE_ATTACKER) {
            w_agg = clampf_val(w_agg + 0.65f * g.defender_posture_shift, 0.35f, 2.40f);
            w_def = clampf_val(w_def - 0.35f * g.defender_posture_shift, 0.35f, 2.40f);
        }
    }
    float king_rescue_r = 16.5f + g.king_guard_radius_m; /* ~24.0 m at default 7.5 m */
    float fwd = (faction == 1) ? 1.0f : -1.0f;

    /* Steer friendly King & Royal Guard 10-15m behind active battle line, >= 9m from borders/corners */
    if (has_my_king && army_cm_w > 0) {
        MobId kmob = world_agent_mob(w, (size_t)my_king_a);
        if (kmob != MOB_NONE) {
            float kpad = fmaxf(9.0f * S, 0.14f * (float)WIN_HEIGHT);
            if (kpad > 0.32f * (float)WIN_HEIGHT) kpad = 0.32f * (float)WIN_HEIGHT;
            float stand_m = clampf_val(12.5f + (g.w_def - g.w_agg) * 2.0f, 10.0f, 15.0f);
            float tx = army_cm_x - fwd * stand_m * S;
            float ty = army_cm_y;
            /* Sidestep away from nearby enemy threat without retreating into a corner */
            if (king_threat >= 0 && d_king_threat < 14.0f) {
                const MobIntel *kt = &info[king_threat];
                float ex = tx - kt->cx;
                float ey = ty - kt->cy;
                float ed = hypotf(ex, ey);
                if (ed > 1e-3f) {
                    tx += (ex / ed) * 4.5f * S;
                    ty += (ey / ed) * 4.5f * S;
                }
            }
            tx = clampf_val(tx, kpad, (float)WIN_WIDTH - kpad);
            ty = clampf_val(ty, kpad, (float)WIN_HEIGHT - kpad);
            Vec2 kgoal = ai_route_around_walls(w, vec2(my_kx, my_ky), vec2(tx, ty), S, NULL);
            kgoal.x = clampf_val(kgoal.x, kpad, (float)WIN_WIDTH - kpad);
            kgoal.y = clampf_val(kgoal.y, kpad, (float)WIN_HEIGHT - kpad);
            mob_set_goal(w, kmob, kgoal);
            mob_set_retreat(w, kmob, kgoal);
        }
    }

    int king_rescuer_assigned = 0;

    /* 2. Score candidate plays per friendly mob in army-coordinated order */
    for (int pi = 0; pi < n_plan; ++pi) {
        int i = plan_order[pi].slot;
        const MobIntel *me = &info[i];

        /* Locate nearest enemy threats by type (edge-to-edge) & allocation-aware primary target */
        int e_any = -1, e_primary = -1, e_inf = -1, e_cav = -1, e_arch = -1;
        float d_any = 1e9f, d_primary = 1e9f, d_inf = 1e9f, d_cav = 1e9f, d_arch = 1e9f;
        float best_primary_cost = 1e9f;
        float cav_closing = 0.0f;
        int nearby_enemies = 0;
        int has_unsaturated_enemy = 0;

        for (int j = 0; j < slots; ++j) {
            const MobIntel *en = &info[j];
            if (!en->alive || en->faction != enemy_fac || en->alive_n <= 2) continue;
            float dx = en->cx - me->cx;
            float dy = en->cy - me->cy;
            float center_d = hypotf(dx, dy);
            float dist_m = mob_edge_dist_m(me, en, S);

            if (assigned_melee[j] < en_melee_cap[j]) has_unsaturated_enemy = 1;
            if (dist_m < 9.5f) nearby_enemies++;
            if (dist_m < d_any) { d_any = dist_m; e_any = j; }
            if (en->unit_type == UNIT_INFANTRY && dist_m < d_inf) { d_inf = dist_m; e_inf = j; }
            if (en->unit_type == UNIT_ARCHER   && dist_m < d_arch) { d_arch = dist_m; e_arch = j; }
            if (en->unit_type == UNIT_CAVALRY  && dist_m < d_cav) {
                d_cav = dist_m;
                e_cav = j;
                if (center_d > 1e-3f) {
                    float nx = -dx / center_d;
                    float ny = -dy / center_d;
                    cav_closing = (en->vx * nx + en->vy * ny) / S; /* m/s toward me */
                }
            }

            /* Army-level target allocation cost: penalize saturated enemies unless already locked in melee */
            float alloc_cost = dist_m;
            if (me->unit_type != UNIT_ARCHER && dist_m >= 3.0f && assigned_melee[j] >= en_melee_cap[j]) {
                int over = assigned_melee[j] - en_melee_cap[j] + 1;
                alloc_cost += 14.0f * (float)over;
            }
            if (alloc_cost < best_primary_cost) {
                best_primary_cost = alloc_cost;
                e_primary = j;
                d_primary = dist_m;
            }
        }
        if (e_primary < 0) { e_primary = e_any; d_primary = d_any; }

        float d_en_king = has_en_king ? mob_point_edge_dist_m(me, en_kx, en_ky, S) : 1e9f;
        int en_king_spotted = en_king_uncaptured && d_en_king <= 16.0f &&
                              (!world_terrain_enabled(w) ||
                               world_terrain_los_clear(w, me->cx, me->cy, 1.9f, en_kx, en_ky, 2.0f));

        /* Dedicated King-Capture / Cleanup priority */
        if (en_king_uncaptured && (e_any < 0 || enemy_broken)) {
            float kdx = en_kx - me->cx;
            float kdy = en_ky - me->cy;
            float kd = hypotf(kdx, kdy);
            float kface = atan2f(kdy, kdx);
            if (me->unit_type == UNIT_ARCHER && e_any >= 0 && en_active_combat > 4) {
                Vec2 apt = vec2(en_kx, en_ky);
                float stand_m = fminf(15.0f, g.archer_standoff_m * 0.70f);
                if (kd > stand_m * S) {
                    float step_m = fminf(12.0f, (kd / S) - (stand_m - 0.5f));
                    apt = vec2(me->cx + (kdx / kd) * step_m * S, me->cy + (kdy / kd) * step_m * S);
                    apt = ai_route_around_walls(w, vec2(me->cx, me->cy), apt, S, &kface);
                } else {
                    apt = vec2(me->cx, me->cy);
                }
                WegoOrder aord = make_ai_order(w, faction, me->id, apt, kface,
                                               FORM_SKIRMISH, 12.0f, 2, DRILL_SKIRMISH, 0.0f);
                mob_set_formation_flex(w, me->id, 0.0f);
                mob_set_ai_last_plan(w, me->id, AI_PLAY_KING_CAP, MOB_NONE, cur_turn);
                world_wego_queue_order(w, &aord);
            } else {
                Vec2 kpt = ai_route_around_walls(w, vec2(me->cx, me->cy), vec2(en_kx, en_ky), S, &kface);
                WegoOrder kord = make_ai_order_margin(w, faction, me->id, kpt, kface,
                                                      FORM_WEDGE, 0.0f, 0, DRILL_PUSH, 0.0f, 1.5f);
                mob_set_formation_flex(w, me->id, 0.0f);
                mob_set_target_king(w, me->id, enemy_fac);
                mob_set_ai_last_plan(w, me->id, AI_PLAY_KING_CAP, MOB_NONE, cur_turn);
                world_wego_queue_order(w, &kord);
            }
            continue;
        }
        if (e_any < 0) continue;

        /* Primary offensive target (allocation-aware) vs immediate nearest threat */
        const MobIntel *nearest = &info[e_any];
        const MobIntel *target  = &info[e_primary];
        float to_ex = target->cx - me->cx;
        float to_ey = target->cy - me->cy;
        float to_dist = hypotf(to_ex, to_ey);
        float ux = to_dist > 1e-3f ? to_ex / to_dist : fwd;
        float uy = to_dist > 1e-3f ? to_ey / to_dist : 0.0f;
        float face_enemy = atan2f(uy, ux);

        float nr_ex = nearest->cx - me->cx;
        float nr_ey = nearest->cy - me->cy;
        float nr_dist = hypotf(nr_ex, nr_ey);
        float nux = nr_dist > 1e-3f ? nr_ex / nr_dist : ux;
        float nuy = nr_dist > 1e-3f ? nr_ey / nr_dist : uy;
        float face_nearest = atan2f(nuy, nux);

        float force_ratio = (float)me->alive_n / (float)(target->alive_n > 0 ? target->alive_n : 1);
        float my_spd = hypotf(me->vx, me->vy) / S;

        float crest_x = me->cx, crest_y = me->cy, crest_z = 0.0f;
        find_local_crest(w, me->cx, me->cy, S, &crest_x, &crest_y, &crest_z);
        float my_z = 0.0f;
        if (world_terrain_enabled(w)) world_sample_terrain(w, me->cx, me->cy, &my_z, NULL, NULL);

        float retreat_edge_x = fmaxf(6.0f * S, 0.135f * (float)WIN_WIDTH);
        int room_to_retreat = (faction == 1) ? (me->cx > retreat_edge_x)
                                             : (me->cx < (float)WIN_WIDTH - retreat_edge_x);

        /* Normalized [0, 1] saturation penalty when targeting a saturated enemy while unsaturated threats exist */
        float sat_pen_norm = 0.0f;
        if (active_enemy_mobs > 1 && has_unsaturated_enemy && d_primary >= 3.0f &&
            assigned_melee[e_primary] >= en_melee_cap[e_primary]) {
            sat_pen_norm = norm01((float)(assigned_melee[e_primary] - en_melee_cap[e_primary] + 1), 0.0f, 2.0f);
        }

        AiPlay plays[12];
        memset(plays, 0, sizeof(plays));
        int np = 0;
        int king_cap_play = -1;
        int king_rescue_play = -1;

        if (me->unit_type == UNIT_INFANTRY) {
            /* Play 0 (opportunistic): Spotted Enemy King Capture Assault */
            if (en_king_spotted) {
                float kface = atan2f(en_ky - me->cy, en_kx - me->cx);
                float u = clampf_val(0.86f + 0.14f * norm01(16.0f - d_en_king, 0.0f, 16.0f), 0.05f, 1.00f);
                king_cap_play = np;
                plays[np].score = u * w_agg;
                plays[np].flex_m = 0.0f;
                plays[np].play_type = AI_PLAY_KING_CAP;
                plays[np].target_mob = MOB_NONE;
                plays[np].alloc_kind = AI_ALLOC_NONE;
                plays[np].order = make_ai_order_margin(w, faction, me->id, vec2(en_kx, en_ky), kface,
                                                       FORM_WEDGE, 0.0f, 0, DRILL_PUSH, 0.0f, 1.5f);
                np++;
            }

            /* Play 1: King Rescue Intercept (protect threatened King!) */
            if (king_threat >= 0 && d_king_threat < king_rescue_r && !king_rescuer_assigned &&
                mob_point_edge_dist_m(me, my_kx, my_ky, S) < king_rescue_r + 8.0f) {
                const MobIntel *kt = &info[king_threat];
                float ix = 0.55f * kt->cx + 0.45f * my_kx;
                float iy = 0.55f * kt->cy + 0.45f * my_ky;
                float kface = atan2f(kt->cy - iy, kt->cx - ix);
                int kshape = (kt->unit_type == UNIT_CAVALRY && mob_edge_dist_m(me, kt, S) < 10.5f)
                             ? FORM_SQUARE : FORM_LINE;
                int kdrill = (kshape == FORM_SQUARE) ? DRILL_BRACE : DRILL_PUSH;
                float u = clampf_val(0.90f + 0.10f * norm01(king_rescue_r - d_king_threat, 0.0f, king_rescue_r),
                                     0.05f, 1.00f);
                king_rescue_play = np;
                plays[np].score = u * w_def;
                plays[np].flex_m = 0.0f;
                plays[np].play_type = AI_PLAY_KING_RESCUE;
                plays[np].target_mob = kt->id;
                plays[np].alloc_kind = AI_ALLOC_MELEE;
                plays[np].order = make_ai_order(w, faction, me->id, vec2(ix, iy), kface,
                                                kshape, g.inf_frontage_m, g.inf_ranks, kdrill, 0.0f);
                np++;
            }

            /* Play 2: Anti-Cavalry Hollow Square (edge-to-edge cav distance) */
            float sq_score = 0.08f;
            if (e_cav >= 0 && d_cav < 10.5f) {
                float f_prox = norm01(10.5f - d_cav, 0.0f, 10.5f);
                float f_close = norm01(cav_closing, 0.5f, 3.0f);
                float f_arch_risk = (e_arch >= 0 && d_arch < 24.0f && d_cav > 7.5f) ? 0.22f : 0.0f;
                float u = clampf_val(0.68f + 0.24f * f_prox + 0.20f * f_close - f_arch_risk, 0.05f, 1.00f);
                sq_score = u * w_def;
            }
            plays[np].score = sq_score;
            plays[np].flex_m = 0.0f;
            plays[np].play_type = AI_PLAY_INF_SQUARE;
            plays[np].target_mob = (e_cav >= 0) ? info[e_cav].id : MOB_NONE;
            plays[np].alloc_kind = AI_ALLOC_NONE;
            plays[np].order = make_ai_order(w, faction, me->id, vec2(me->cx, me->cy), face_nearest,
                                            FORM_SQUARE, 0.0f, 3, DRILL_BRACE, 0.0f);
            np++;

            /* Play 3: Hammer & Anvil Flank Swing around an already-pinned enemy infantry (saturation-aware) */
            int flank_tgt = -1;
            float best_fd = 1e9f;
            float best_flank_cost = 1e9f;
            for (int j = 0; j < slots; ++j) {
                if (pinned_by[j] >= 0 && pinned_by[j] != i) {
                    float fd = mob_edge_dist_m(me, &info[j], S);
                    if (fd >= 36.0f) continue;
                    float fcost = fd + 16.0f * (float)assigned_flank[j];
                    if (fcost < best_flank_cost) {
                        best_flank_cost = fcost;
                        best_fd = fd;
                        flank_tgt = j;
                    }
                }
            }
            if (flank_tgt >= 0) {
                const MobIntel *ft = &info[flank_tgt];
                const MobIntel *pinner = &info[pinned_by[flank_tgt]];
                float ax = ft->cx - pinner->cx;
                float ay = ft->cy - pinner->cy;
                float alen = hypotf(ax, ay);
                if (alen < 1e-3f) { ax = fwd; ay = 0.0f; alen = 1.0f; }
                ax /= alen; ay /= alen;
                float px = -ay, py = ax;
                float side = ((me->cx - ft->cx) * px + (me->cy - ft->cy) * py >= 0.0f) ? 1.0f : -1.0f;
                /* Offset beyond enemy frontage extent so flanker actually clears the line */
                float lat_off = fmaxf(7.5f * S, ft->half_front_px + me->half_front_px + 2.0f * S);
                float rear_off = fmaxf(2.5f * S, ft->half_depth_px + 1.5f * S);
                Vec2 fl_pt = vec2(ft->cx + px * side * lat_off + ax * rear_off,
                                  ft->cy + py * side * lat_off + ay * rear_off);
                float fl_face = atan2f(ft->cy - fl_pt.y, ft->cx - fl_pt.x);
                int fl_ranks = clampi_val(g.inf_ranks - 1, 2, 5);
                float fl_delay = (me->ai_mode == AI_RESERVE && g.order_delay_s >= 0.15f && best_fd > 9.0f)
                                 ? g.order_delay_s : 0.0f;
                float f_prox = norm01(36.0f - best_fd, 0.0f, 26.0f);
                float f_fl_sat = (assigned_flank[flank_tgt] > 0)
                                 ? clampf_val(0.22f * (float)assigned_flank[flank_tgt], 0.0f, 0.45f) : 0.0f;
                float u = clampf_val(0.68f + 0.20f * f_prox - f_fl_sat, 0.05f, 1.00f);
                plays[np].score = u * w_tac;
                plays[np].flex_m = 0.0f;
                plays[np].play_type = AI_PLAY_INF_FLANK;
                plays[np].target_mob = ft->id;
                plays[np].alloc_kind = AI_ALLOC_FLANK;
                plays[np].order = make_ai_order(w, faction, me->id, fl_pt, fl_face,
                                                FORM_LINE, clampf_val(g.inf_frontage_m * 0.92f, 7.0f, 18.0f),
                                                fl_ranks, DRILL_PUSH, fl_delay);
                np++;
            }

            /* Play 4: Disciplined Counter-Line (BRACE/ELASTIC vs PUSH, ROTATE vs sustained lines) */
            float adv_cap = (d_primary > 18.0f) ? 14.0f : 6.8f;
            float adv_m = fminf(adv_cap, fmaxf(0.8f, d_primary + 0.5f));
            int take_crest = (g.crest_affinity > 0.25f && crest_z > my_z + 0.35f && d_any < 10.0f);
            Vec2 y_pt = take_crest ? vec2(crest_x, crest_y)
                                   : vec2(me->cx + ux * adv_m * S, me->cy + uy * adv_m * S);
            int enemy_pushing = (e_inf >= 0 && d_inf < 13.0f && info[e_inf].doctrine == DRILL_PUSH);
            int def_drill;
            if (enemy_pushing) {
                float brace_dist_m = 4.0f + g.brace_bias * 4.5f;
                def_drill = (g.brace_bias >= 0.65f || d_inf < brace_dist_m) ? DRILL_BRACE : DRILL_ELASTIC_HOLD;
            } else {
                int use_rotate = (force_ratio >= 0.85f && me->avg_stamina <= g.rotate_stamina_thresh) ||
                                 (g.rotate_stamina_thresh >= 0.93f && force_ratio >= 0.75f);
                def_drill = use_rotate ? DRILL_ROTATE_RANKS : DRILL_ELASTIC_HOLD;
            }
            {
                float f_outnum  = 0.18f * norm01(1.15f - force_ratio, 0.0f, 0.55f);
                float f_push    = enemy_pushing ? 0.10f : 0.0f;
                float f_crest   = take_crest ? (0.14f * clampf_val(g.crest_affinity * 0.50f, 0.0f, 1.0f)) : 0.0f;
                float f_fatigue = 0.14f * norm01(0.80f - me->avg_stamina, 0.0f, 0.45f);
                float u = clampf_val(0.52f + f_outnum + f_push + f_crest + f_fatigue - 0.12f * sat_pen_norm,
                                     0.05f, 1.00f);
                plays[np].score = u * w_def;
            }
            plays[np].flex_m = (def_drill == DRILL_ELASTIC_HOLD) ? g.elastic_flex_m : 0.0f;
            plays[np].play_type = AI_PLAY_INF_COUNTER;
            plays[np].target_mob = target->id;
            plays[np].alloc_kind = AI_ALLOC_MELEE;
            plays[np].order = make_ai_order(w, faction, me->id, y_pt, face_enemy,
                                            FORM_LINE, g.inf_frontage_m, g.inf_ranks, def_drill, 0.0f);
            np++;

            /* Play 5: Aggressive Shock Push (breakthrough when outnumbering or Aggressive general) */
            float push_cap = (d_primary > 18.0f) ? 16.0f : 8.5f;
            float push_m = fminf(push_cap, fmaxf(1.5f, d_primary + 0.8f));
            Vec2 push_pt = vec2(me->cx + ux * push_m * S, me->cy + uy * push_m * S);
            {
                float f_adv  = 0.24f * norm01(force_ratio, 0.85f, 1.45f);
                float f_stam = 0.14f * norm01(me->avg_stamina, 0.35f, 0.90f);
                float u = clampf_val(0.48f + f_adv + f_stam - 0.20f * sat_pen_norm, 0.05f, 1.00f);
                plays[np].score = u * w_agg;
            }
            plays[np].flex_m = 0.0f;
            plays[np].play_type = AI_PLAY_INF_PUSH;
            plays[np].target_mob = target->id;
            plays[np].alloc_kind = AI_ALLOC_MELEE;
            plays[np].order = make_ai_order(w, faction, me->id, push_pt, face_enemy,
                                            FORM_LINE, clampf_val(g.inf_frontage_m * 0.96f, 7.0f, 18.0f),
                                            g.inf_ranks, DRILL_PUSH, 0.0f);
            np++;

            /* Play 6: Testudo Shield Circle Last-Stand (only when actively surrounded at close range) */
            float ring_score = 0.08f;
            if (nearby_enemies >= 2 && d_any < 4.5f && force_ratio < 0.70f) {
                float f_surr = 0.14f * norm01((float)nearby_enemies, 2.0f, 4.0f);
                float f_out  = 0.12f * norm01(0.70f - force_ratio, 0.0f, 0.40f);
                float u = clampf_val(0.66f + f_surr + f_out, 0.05f, 1.00f);
                ring_score = u * w_def;
            }
            plays[np].score = ring_score;
            plays[np].flex_m = 0.0f;
            plays[np].play_type = AI_PLAY_INF_RING;
            plays[np].target_mob = MOB_NONE;
            plays[np].alloc_kind = AI_ALLOC_NONE;
            plays[np].order = make_ai_order(w, faction, me->id, vec2(me->cx, me->cy), face_nearest,
                                            FORM_RING, 0.0f, 3, DRILL_BRACE, 0.0f);
            np++;

            /* Play 7 (conditional): Pull Back Battered Mob behind fresh lines when panic exceeds threshold */
            if (me->mean_panic >= g.retreat_panic_thresh && d_any < 11.0f &&
                friendly_combat_mobs >= 2 && room_to_retreat) {
                float rx = my_kx - me->cx;
                float ry = my_ky - me->cy;
                float rd = hypotf(rx, ry);
                float rux = (rd > 1e-3f) ? (rx / rd) : (-fwd);
                float ruy = (rd > 1e-3f) ? (ry / rd) : 0.0f;
                Vec2 ret_pt = vec2(me->cx + rux * 8.0f * S, me->cy + ruy * 8.0f * S);
                float u = clampf_val(0.70f + 0.30f * norm01(me->mean_panic, g.retreat_panic_thresh, 1.0f),
                                     0.05f, 1.00f);
                plays[np].score = u * w_def;
                plays[np].flex_m = g.elastic_flex_m;
                plays[np].play_type = AI_PLAY_INF_RETREAT;
                plays[np].target_mob = MOB_NONE;
                plays[np].alloc_kind = AI_ALLOC_NONE;
                plays[np].order = make_ai_order(w, faction, me->id, ret_pt, face_nearest,
                                                FORM_LINE, g.inf_frontage_m, g.inf_ranks, DRILL_ELASTIC_HOLD, 0.0f);
                np++;
            }

            /* Play 8 (conditional): Reserve Hold behind vanguard before main engagement */
            if (me->ai_mode == AI_RESERVE && g.reserve_frac >= 0.12f && !my_engaged && d_any > 14.0f && my_line_n > 0) {
                Vec2 rpt = vec2(my_line_cx - fwd * 8.5f * S, my_line_cy);
                float u = clampf_val(0.62f + 0.28f * norm01(g.reserve_frac, 0.12f, 0.45f), 0.05f, 1.00f);
                plays[np].score = u * (0.5f * w_def + 0.5f * w_tac);
                plays[np].flex_m = g.elastic_flex_m;
                plays[np].play_type = AI_PLAY_INF_RESERVE;
                plays[np].target_mob = MOB_NONE;
                plays[np].alloc_kind = AI_ALLOC_NONE;
                plays[np].order = make_ai_order(w, faction, me->id, rpt, face_enemy,
                                                FORM_LINE, clampf_val(g.inf_frontage_m * 0.90f, 7.0f, 18.0f),
                                                g.inf_ranks, DRILL_ELASTIC_HOLD, 0.0f);
                np++;
            }

            /* Play 9 (conditional): Infantry Shock Wedge Breakthrough (chokes / thin lines) */
            if (g.inf_wedge_bias >= 0.40f && me->avg_stamina > 0.50f &&
                target->shape != FORM_SQUARE && target->doctrine != DRILL_BRACE &&
                d_primary >= 2.5f && d_primary <= 18.0f) {
                float w_adv = fminf(9.0f, fmaxf(2.0f, d_primary + 1.0f));
                Vec2 w_pt = vec2(me->cx + ux * w_adv * S, me->cy + uy * w_adv * S);
                float w_delay = (me->ai_mode == AI_RESERVE && g.order_delay_s >= 0.15f) ? g.order_delay_s : 0.0f;
                float f_bias = 0.36f * g.inf_wedge_bias;
                float f_adv  = 0.16f * norm01(force_ratio, 0.90f, 1.50f);
                float f_soft = (target->unit_type == UNIT_ARCHER) ? 0.16f : 0.0f;
                float u = clampf_val(0.42f + f_bias + f_adv + f_soft - 0.20f * sat_pen_norm, 0.05f, 1.00f);
                plays[np].score = u * w_agg;
                plays[np].flex_m = 0.0f;
                plays[np].play_type = AI_PLAY_INF_WEDGE;
                plays[np].target_mob = target->id;
                plays[np].alloc_kind = AI_ALLOC_MELEE;
                plays[np].order = make_ai_order(w, faction, me->id, w_pt, face_enemy,
                                                FORM_WEDGE, 0.0f, 0, DRILL_PUSH, w_delay);
                np++;
            }
        } else if (me->unit_type == UNIT_CAVALRY) {
            /* Play 0 (opportunistic): Spotted Enemy King Capture Charge */
            if (en_king_spotted) {
                float kface = atan2f(en_ky - me->cy, en_kx - me->cx);
                float u = clampf_val(0.90f + 0.10f * norm01(16.0f - d_en_king, 0.0f, 16.0f), 0.05f, 1.00f);
                king_cap_play = np;
                plays[np].score = u * w_agg;
                plays[np].flex_m = 0.0f;
                plays[np].play_type = AI_PLAY_KING_CAP;
                plays[np].target_mob = MOB_NONE;
                plays[np].alloc_kind = AI_ALLOC_NONE;
                plays[np].order = make_ai_order_margin(w, faction, me->id, vec2(en_kx, en_ky), kface,
                                                       FORM_WEDGE, 0.0f, 0, DRILL_PUSH, 0.0f, 1.5f);
                np++;
            }

            /* Play 1: King Rescue Counter-Charge */
            if (king_threat >= 0 && d_king_threat < (king_rescue_r - 2.0f) && !king_rescuer_assigned) {
                const MobIntel *kt = &info[king_threat];
                float kface = atan2f(kt->cy - me->cy, kt->cx - me->cx);
                float u = clampf_val(0.90f + 0.10f * norm01((king_rescue_r - 2.0f) - d_king_threat,
                                                            0.0f, king_rescue_r), 0.05f, 1.00f);
                king_rescue_play = np;
                plays[np].score = u * w_def;
                plays[np].flex_m = 0.0f;
                plays[np].play_type = AI_PLAY_KING_RESCUE;
                plays[np].target_mob = kt->id;
                plays[np].alloc_kind = AI_ALLOC_MELEE;
                plays[np].order = make_ai_order(w, faction, me->id, vec2(kt->cx, kt->cy), kface,
                                                FORM_WEDGE, 0.0f, 0, DRILL_PUSH, 0.0f);
                np++;
            }

            /* Play 2: Cycle-Charge Disengage if stalled in static frontal melee against infantry */
            if (e_inf >= 0 && d_inf < 2.8f && my_spd < 1.35f) {
                Vec2 pull_pt = vec2(me->cx - nux * 12.0f * S, me->cy - nuy * 12.0f * S);
                float u = clampf_val(0.76f + (info[e_inf].shape == FORM_SQUARE ? 0.24f : 0.0f), 0.05f, 1.00f);
                plays[np].score = u * w_tac;
                plays[np].flex_m = 0.0f;
                plays[np].play_type = AI_PLAY_CAV_DISENGAGE;
                plays[np].target_mob = MOB_NONE;
                plays[np].alloc_kind = AI_ALLOC_NONE;
                plays[np].order = make_ai_order(w, faction, me->id, pull_pt, face_nearest,
                                                FORM_WEDGE, 0.0f, 0, DRILL_NONE, 0.0f);
                np++;
            }

            /* Play 3: Archer / Rear / Fleeing Hunter Wedge (normalized [0,1] target value, Hammer & Anvil delay) */
            int best_tgt = -1;
            int best_tgt_routing = 0;
            float best_val = -1e9f;
            for (int j = 0; j < slots; ++j) {
                const MobIntel *en = &info[j];
                if (en->faction != enemy_fac) continue;
                int is_active_tgt = (en->alive && en->alive_n > 2);
                int is_routing_tgt = (!is_active_tgt && en->routing_n >= 6 && g.focus_fire_bias >= 0.60f);
                if (!is_active_tgt && !is_routing_tgt) continue;
                float dj = is_active_tgt ? mob_edge_dist_m(me, en, S)
                                         : mob_point_edge_dist_m(me, en->rcx, en->rcy, S);
                if (is_routing_tgt && dj > 26.0f) continue;
                float val = 0.45f + 0.18f * norm01(30.0f - dj, 0.0f, 30.0f);
                if (is_routing_tgt) {
                    val += 0.18f * g.focus_fire_bias;
                } else {
                    if (en->unit_type == UNIT_ARCHER) val += 0.26f;
                    if (en->shape == FORM_SKIRMISH)   val += 0.16f;
                    if (pinned_by[j] >= 0)            val += 0.22f; /* rear hammer strike! */
                    if (en->shape == FORM_SQUARE)     val -= 0.70f; /* never charge a Square! */
                    if (en->doctrine == DRILL_BRACE)  val -= 0.42f;
                }
                /* Prevent multiple cavalry wings from dogpiling the same archer/flank target */
                val -= 0.24f * (float)assigned_flank[j];
                if (assigned_melee[j] >= en_melee_cap[j]) {
                    val -= 0.14f * (float)(assigned_melee[j] - en_melee_cap[j] + 1);
                }
                if (val > best_val) { best_val = val; best_tgt = j; best_tgt_routing = is_routing_tgt; }
            }
            if (best_tgt >= 0) {
                const MobIntel *bt = &info[best_tgt];
                float btx = best_tgt_routing ? bt->rcx : bt->cx;
                float bty = best_tgt_routing ? bt->rcy : bt->cy;
                float fdx = btx - me->cx;
                float fdy = bty - me->cy;
                float fd = hypotf(fdx, fdy);
                float fux = fd > 1e-3f ? fdx / fd : ux;
                float fuy = fd > 1e-3f ? fdy / fd : uy;
                float off = (!best_tgt_routing && bt->unit_type == UNIT_INFANTRY) ? (3.0f * S) : 0.0f;

                /* Step 3.1: Tie cav_delay_s specifically to coordinated Hammer & Anvil timing
                   (wait briefly ONLY when targeting unpinned enemy infantry while a friendly anvil is closing) */
                int anvil_closing = 0;
                if (!best_tgt_routing && bt->unit_type == UNIT_INFANTRY && pinned_by[best_tgt] < 0) {
                    for (int k = 0; k < slots; ++k) {
                        const MobIntel *al = &info[k];
                        if (!al->alive || al->faction != faction || al->unit_type != UNIT_INFANTRY ||
                            al->alive_n < 15) continue;
                        if (mob_edge_dist_m(al, bt, S) <= 22.0f) {
                            anvil_closing = 1;
                            break;
                        }
                    }
                }
                float delay = (anvil_closing && g.cav_delay_prob > 0.01f && g.cav_delay_s > 0.01f &&
                               world_randf(w) < g.cav_delay_prob) ? g.cav_delay_s : 0.0f;

                float u = clampf_val(best_val, 0.05f, 0.98f);
                plays[np].score = u * w_tac;
                plays[np].flex_m = 0.0f;
                plays[np].play_type = AI_PLAY_CAV_HUNTER;
                plays[np].target_mob = bt->id;
                plays[np].alloc_kind = AI_ALLOC_FLANK;
                plays[np].order = make_ai_order(w, faction, me->id, vec2(btx + fux * off, bty + fuy * off),
                                                atan2f(fuy, fux), FORM_WEDGE, 0.0f, 0, DRILL_PUSH, delay);
                if (best_tgt_routing || (g.focus_fire_bias >= 0.70f && delay <= 0.01f)) {
                    plays[np].order.has_target_mob = 1;
                    plays[np].order.target_mob = bt->id;
                }
                np++;
            }

            /* Play 4: Wide Flank Arc toward enemy rear / King (map-height derived bounds) */
            float map_mid_y = 0.5f * (float)WIN_HEIGHT;
            float swing_margin_y = fmaxf(4.0f * S, 0.115f * (float)WIN_HEIGHT);
            if (swing_margin_y > 0.35f * (float)WIN_HEIGHT) swing_margin_y = 0.35f * (float)WIN_HEIGHT;
            float side = (me->cy < map_mid_y) ? -1.0f : 1.0f;
            Vec2 swing_pt = vec2(me->cx + fwd * 11.0f * S,
                                 clampf_val(me->cy + side * 8.0f * S,
                                            swing_margin_y, (float)WIN_HEIGHT - swing_margin_y));
            if (has_en_king && mob_point_edge_dist_m(me, en_kx, en_ky, S) < 30.0f) {
                swing_pt = vec2(en_kx, en_ky);
            }
            {
                float u = clampf_val(0.46f + (nearest->shape == FORM_SQUARE ? 0.36f : 0.0f) +
                                     (nearest->doctrine == DRILL_BRACE ? 0.24f : 0.0f), 0.05f, 0.96f);
                plays[np].score = u * w_tac;
            }
            plays[np].flex_m = 0.0f;
            plays[np].play_type = AI_PLAY_CAV_SWING;
            plays[np].target_mob = MOB_NONE;
            plays[np].alloc_kind = AI_ALLOC_NONE;
            plays[np].order = make_ai_order(w, faction, me->id, swing_pt,
                                            atan2f(swing_pt.y - me->cy, swing_pt.x - me->cx),
                                            FORM_WEDGE, 0.0f, 0, DRILL_NONE, 0.0f);
            np++;

            /* Play 5: Direct Heavy Wedge Charge (Aggressive style) */
            {
                float chg_mod = (target->shape == FORM_SQUARE) ? -0.51f :
                                (target->doctrine == DRILL_BRACE ? -0.34f : 0.14f);
                float u = clampf_val(0.56f + chg_mod - 0.18f * sat_pen_norm, 0.05f, 0.92f);
                plays[np].score = u * w_agg;
            }
            plays[np].flex_m = 0.0f;
            plays[np].play_type = AI_PLAY_CAV_CHARGE;
            plays[np].target_mob = target->id;
            plays[np].alloc_kind = AI_ALLOC_MELEE;
            plays[np].order = make_ai_order(w, faction, me->id, vec2(target->cx, target->cy),
                                            face_enemy, FORM_WEDGE, 0.0f, 0, DRILL_PUSH, 0.0f);
            np++;

            /* Play 6 (conditional): Rally & Disengage if battered cavalry exceeds panic threshold */
            if (me->mean_panic >= g.retreat_panic_thresh && d_any < 11.0f &&
                friendly_combat_mobs >= 2 && room_to_retreat) {
                Vec2 ret_pt = vec2(me->cx - nux * 11.0f * S, me->cy - nuy * 11.0f * S);
                float u = clampf_val(0.72f + 0.28f * norm01(me->mean_panic, g.retreat_panic_thresh, 1.0f),
                                     0.05f, 1.00f);
                plays[np].score = u * w_def;
                plays[np].flex_m = 0.0f;
                plays[np].play_type = AI_PLAY_CAV_RETREAT;
                plays[np].target_mob = MOB_NONE;
                plays[np].alloc_kind = AI_ALLOC_NONE;
                plays[np].order = make_ai_order(w, faction, me->id, ret_pt, face_nearest,
                                                FORM_WEDGE, 0.0f, 0, DRILL_NONE, 0.0f);
                np++;
            }
        } else {
            /* UNIT_ARCHER */
            int ammo_rem = mob_ammo_remaining(w, me->id);
            float edge_x = fmaxf(4.5f * S, 0.105f * (float)WIN_WIDTH);
            float edge_y = fmaxf(4.5f * S, 0.14f * (float)WIN_HEIGHT);
            int near_edge = (me->cx < edge_x || me->cx > (float)WIN_WIDTH - edge_x ||
                             me->cy < edge_y || me->cy > (float)WIN_HEIGHT - edge_y);
            if (ammo_rem <= 0) {
                /* Out of arrows: fall back behind friendly melee lines, or engage as light melee if alone/cornered */
                float fx_sum = 0.0f, fy_sum = 0.0f;
                int fn = 0;
                for (int j = 0; j < slots; ++j) {
                    const MobIntel *fm = &info[j];
                    if (!fm->alive || fm->faction != faction || fm->unit_type == UNIT_ARCHER ||
                        fm->alive_n <= 2) continue;
                    fx_sum += fm->cx * (float)fm->alive_n;
                    fy_sum += fm->cy * (float)fm->alive_n;
                    fn += fm->alive_n;
                }
                if (fn > 0 && !near_edge) {
                    Vec2 safe_pt = vec2(fx_sum / (float)fn - fwd * 9.0f * S, fy_sum / (float)fn);
                    plays[np].score = 1.00f;
                    plays[np].flex_m = 0.0f;
                    plays[np].play_type = AI_PLAY_ARCH_NOAMMO;
                    plays[np].target_mob = MOB_NONE;
                    plays[np].alloc_kind = AI_ALLOC_NONE;
                    plays[np].order = make_ai_order(w, faction, me->id, safe_pt, face_nearest,
                                                    FORM_SKIRMISH, 10.0f, 2, DRILL_SKIRMISH, 0.0f);
                    np++;
                } else {
                    plays[np].score = 1.00f;
                    plays[np].flex_m = 0.0f;
                    plays[np].play_type = AI_PLAY_ARCH_NOAMMO;
                    plays[np].target_mob = target->id;
                    plays[np].alloc_kind = AI_ALLOC_MELEE;
                    plays[np].order = make_ai_order(w, faction, me->id, vec2(target->cx, target->cy), face_enemy,
                                                    FORM_LINE, 0.0f, 3, DRILL_NONE, 0.0f);
                    np++;
                }
            } else {
                /* Play 1: Kite & Screen when enemy front closes within kite_dist_m (edge-to-edge) */
                int urgent_kite = !near_edge && ((d_any < g.kite_dist_m) || (e_cav >= 0 && d_cav < g.kite_dist_m + 3.5f));
                float kite_score = 0.12f;
                if (urgent_kite) {
                    float u = clampf_val(0.88f + 0.12f * norm01(g.kite_dist_m - d_any, 0.0f, g.kite_dist_m),
                                         0.05f, 1.00f);
                    kite_score = u * fmaxf(1.0f, w_def);
                }
                Vec2 back_pt = vec2(me->cx - nux * 7.5f * S, me->cy - nuy * 7.5f * S);
                plays[np].score = kite_score;
                plays[np].flex_m = 0.0f;
                plays[np].play_type = AI_PLAY_ARCH_KITE;
                plays[np].target_mob = MOB_NONE;
                plays[np].alloc_kind = AI_ALLOC_NONE;
                plays[np].order = make_ai_order(w, faction, me->id, back_pt, face_nearest,
                                                FORM_SKIRMISH, 12.0f, 2, DRILL_SKIRMISH, 0.0f);
                np++;

                /* Play 2: Hold High Ground firing line (saturation-aware ranged priority) */
                int prio_t = e_any;
                int prio_is_routing = 0;
                float best_r_val = -1e9f;
                for (int j = 0; j < slots; ++j) {
                    const MobIntel *en = &info[j];
                    if (en->faction != enemy_fac) continue;
                    int act = (en->alive && en->alive_n > 2);
                    int rtg = (!act && en->routing_n >= 6 && g.focus_fire_bias >= 0.65f);
                    if (!act && !rtg) continue;
                    float dj = act ? mob_edge_dist_m(me, en, S)
                                   : mob_point_edge_dist_m(me, en->rcx, en->rcy, S);
                    if (dj > 30.0f) continue;
                    if (rtg && dj > 21.5f) continue;
                    float rv = 0.40f + 0.20f * norm01(30.0f - dj, 0.0f, 30.0f) - 0.16f * (float)assigned_ranged[j];
                    if (rtg) {
                        rv += 0.26f * g.focus_fire_bias;
                    } else {
                        if (en->unit_type == UNIT_ARCHER)  rv += 0.26f;
                        if (en->unit_type == UNIT_CAVALRY) rv += 0.22f;
                        if (en->shape == FORM_SQUARE)      rv += 0.20f;
                    }
                    if (rv > best_r_val) {
                        best_r_val = rv;
                        prio_t = j;
                        prio_is_routing = rtg;
                    }
                }
                float ptx = prio_is_routing ? info[prio_t].rcx : info[prio_t].cx;
                float pty = prio_is_routing ? info[prio_t].rcy : info[prio_t].cy;
                float prio_d = prio_is_routing ? mob_point_edge_dist_m(me, ptx, pty, S)
                                               : mob_edge_dist_m(me, &info[prio_t], S);
                float prio_face = atan2f(pty - crest_y, ptx - crest_x);
                int fac_role_a = world_faction_role(w, faction);
                {
                    float f_crest = (crest_z > my_z + 0.20f)
                                    ? (0.18f * clampf_val(g.crest_affinity * 0.50f, 0.0f, 1.0f)) : 0.0f;
                    float f_duel  = (e_arch >= 0 && d_arch < 28.0f) ? 0.12f : 0.0f;
                    float out_of_range_pen = (d_any > 32.0f && fac_role_a != FACTION_ROLE_DEFENDER)
                                             ? (0.36f * norm01(d_any, 30.0f, 52.0f)) : 0.0f;
                    float u = clampf_val(0.58f + f_crest + f_duel - out_of_range_pen, 0.05f, 0.96f);
                    plays[np].score = u * w_def;
                }
                plays[np].flex_m = 0.0f;
                plays[np].play_type = AI_PLAY_ARCH_HOLD_CREST;
                plays[np].target_mob = info[prio_t].id;
                plays[np].alloc_kind = AI_ALLOC_RANGED;
                plays[np].order = make_ai_order(w, faction, me->id, vec2(crest_x, crest_y), prio_face,
                                                FORM_SKIRMISH, 12.0f, 2, DRILL_SKIRMISH, 0.0f);
                if (g.focus_fire_bias >= 0.35f && prio_d <= 21.5f) {
                    plays[np].order.has_target_mob = 1;
                    plays[np].order.target_mob = info[prio_t].id;
                }
                np++;

                /* Play 3: Advance into preferred volley standoff (archer_standoff_m, edge-to-edge) */
                float max_step_m = (d_any > 34.0f) ? 16.0f : 9.0f;
                float move_m = (d_any > g.archer_standoff_m + 1.5f) ? fminf(max_step_m, d_any - g.archer_standoff_m) : 0.0f;
                {
                    float u = clampf_val(0.26f + 0.62f * norm01(d_any - g.archer_standoff_m, 0.5f, 6.0f),
                                         0.05f, 0.94f);
                    plays[np].score = u * fmaxf(w_agg, (d_any > 36.0f && fac_role_a != FACTION_ROLE_DEFENDER) ? 1.15f : w_agg);
                }
                plays[np].flex_m = 0.0f;
                plays[np].play_type = AI_PLAY_ARCH_ADVANCE;
                plays[np].target_mob = info[prio_t].id;
                plays[np].alloc_kind = AI_ALLOC_RANGED;
                plays[np].order = make_ai_order(w, faction, me->id,
                                                vec2(me->cx + nux * move_m * S, me->cy + nuy * move_m * S),
                                                face_nearest, FORM_SKIRMISH, 12.0f, 2, DRILL_SKIRMISH, 0.0f);
                if (g.focus_fire_bias >= 0.35f && prio_t >= 0 && prio_d <= 21.5f) {
                    plays[np].order.has_target_mob = 1;
                    plays[np].order.target_mob = info[prio_t].id;
                }
                np++;
            }
        }

        /* Turn-to-turn hysteresis: commitment bonus for continuing previous turn's play/target */
        int last_play = AI_PLAY_NONE;
        MobId last_target = MOB_NONE;
        int last_turn = -1;
        mob_get_ai_last_plan(w, me->id, &last_play, &last_target, &last_turn);
        int apply_hyst = (last_play != AI_PLAY_NONE && cur_turn > last_turn);

        /* Add hysteresis + normalized controlled randomness and pick highest-scoring play */
        int best_p = 0;
        float best_s = -1e9f;
        for (int p = 0; p < np; ++p) {
            float base_sc = plays[p].score;
            if (apply_hyst && base_sc > 0.20f) {
                int same_play = (plays[p].play_type == last_play);
                int same_tgt  = (last_target != MOB_NONE && plays[p].target_mob == last_target);
                if (same_play && same_tgt)      base_sc *= 1.14f;
                else if (same_play)             base_sc *= 1.10f;
                else if (same_tgt)              base_sc *= 1.05f;
            }
            float noise = (world_randf(w) - 0.5f) * 2.0f * (rand_amt * 0.20f);
            float sc = base_sc + noise;
            if (sc > best_s) {
                best_s = sc;
                best_p = p;
            }
        }
        if (king_rescue_play >= 0 && best_p == king_rescue_play) {
            king_rescuer_assigned = 1;
        }
        if (king_cap_play >= 0 && best_p == king_cap_play) {
            mob_set_target_king(w, me->id, enemy_fac);
        }

        /* Record chosen assignment into army-level target allocation counters & mob hysteresis memory */
        MobId chosen_tgt = plays[best_p].target_mob;
        if (chosen_tgt >= 0 && chosen_tgt < slots) {
            if (plays[best_p].alloc_kind == AI_ALLOC_MELEE)       assigned_melee[chosen_tgt]++;
            else if (plays[best_p].alloc_kind == AI_ALLOC_FLANK)  assigned_flank[chosen_tgt]++;
            else if (plays[best_p].alloc_kind == AI_ALLOC_RANGED) assigned_ranged[chosen_tgt]++;
        }
        mob_set_ai_last_plan(w, me->id, plays[best_p].play_type, chosen_tgt, cur_turn);

        /* Subtle seeded anchor jitter so orders feel organic without being erratic */
        WegoOrder chosen = plays[best_p].order;
        float edge_margin = (best_p == king_cap_play) ? 1.5f : 4.5f;
        if (rand_amt > 0.01f && best_p != king_cap_play) {
            float jx = (world_randf(w) - 0.5f) * 2.0f * (rand_amt * 1.4f * S);
            float jy = (world_randf(w) - 0.5f) * 2.0f * (rand_amt * 1.4f * S);
            chosen.anchor = vec2(chosen.anchor.x + jx, chosen.anchor.y + jy);
        }

        /* Wall/choke-aware waypointing when direct LOS to moving anchor is blocked */
        if (chosen.shape != FORM_SQUARE && chosen.shape != FORM_RING &&
            hypotf(chosen.anchor.x - me->cx, chosen.anchor.y - me->cy) > 1.5f * S) {
            float routed_face = chosen.facing_rad;
            Vec2 routed = ai_route_around_walls(w, vec2(me->cx, me->cy), chosen.anchor, S, &routed_face);
            if (hypotf(routed.x - chosen.anchor.x, routed.y - chosen.anchor.y) > 1.0f) {
                chosen.anchor = routed;
                chosen.facing_rad = routed_face;
            }
        }
        chosen.anchor = world_clamp_formation_anchor(w, me->id, chosen.anchor,
                                                     chosen.facing_rad, chosen.shape,
                                                     chosen.frontage_m, chosen.target_ranks,
                                                     chosen.spacing_m, edge_margin);

        mob_set_formation_flex(w, me->id, plays[best_p].flex_m);
        world_wego_queue_order(w, &chosen);
    }
}

void world_wego_ai_plan(World *w, uint8_t faction, GeneralStyle style, float randomness) {
    GeneralGenome g = ai_general_preset(style);
    world_wego_ai_plan_genome(w, faction, &g, randomness);
}
