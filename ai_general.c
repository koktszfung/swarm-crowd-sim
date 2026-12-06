#include "ai_general.h"
#include "common.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PI_F 3.14159265f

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
} MobIntel;

typedef struct {
    float score;
    WegoOrder order;
    float flex_m;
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

static Vec2 clamp_map(float x, float y) {
    return vec2(clampf_val(x, 48.0f, (float)WIN_WIDTH - 48.0f),
                clampf_val(y, 48.0f, (float)WIN_HEIGHT - 48.0f));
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
            /* Phase 4 GA-evolved Champion general (75% win / 75% King capture vs baselines + HoF) */
            g.w_agg                  = 1.607f;
            g.w_def                  = 1.153f;
            g.w_tac                  = 1.210f;
            g.randomness             = 0.023f;
            g.wing_asymmetry         = -0.011f;
            g.reserve_frac           = 0.194f;
            g.crest_affinity         = 0.564f;
            g.inf_frontage_m         = 11.910f;
            g.inf_ranks              = 2;
            g.elastic_flex_m         = 6.090f;
            g.brace_bias             = 0.702f;
            g.rotate_stamina_thresh  = 0.950f;
            g.cav_delay_prob         = 0.026f;
            g.cav_delay_s            = 0.000f;
            g.cleanup_broken_frac    = 0.267f;
            g.king_guard_radius_m    = 7.466f;
            g.retreat_panic_thresh   = 0.701f;
            g.archer_standoff_m      = 19.863f;
            g.kite_dist_m            = 12.831f;
            g.split_flank_thresh     = 1.000f;
            g.merge_depleted_frac    = 0.199f;
            g.cmd_squad_size         = 14;
            g.cmd_group_by           = 2;
            g.cmd_hop_delay_s        = 0.264f;
            g.defender_posture_shift = 0.153f;
            g.inf_wedge_bias         = 0.130f;
            g.focus_fire_bias        = 0.477f;
            g.split_echelon_bias     = 0.208f;
            g.order_delay_s          = 0.325f;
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
        }
        if (s->state[a] == AGENT_ROUTING) {
            mi->routing_n++;
            mi->rcx += s->x[a];
            mi->rcy += s->y[a];
            continue;
        }
        mi->alive = 1;
        mi->alive_n++;
        mi->cx += s->x[a];
        mi->cy += s->y[a];
        mi->vx += s->vx[a];
        mi->vy += s->vy[a];
        mi->avg_stamina += s->stamina[a];
        mi->mean_panic += s->panic[a];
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
    float kx = has_king ? s->x[(size_t)king_a] : (faction == 1 ? 95.0f : 705.0f);
    float ky = has_king ? s->y[(size_t)king_a] : 300.0f;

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
    for (int iter = 0; iter < 4; ++iter) {
        int moved = 0;
        for (int k = 0; k < n_placed; ++k) {
            float dx = pt->x - placed[k].x;
            float dy = pt->y - placed[k].y;
            float d = hypotf(dx, dy);
            if (d < min_sep) {
                float shift = (min_sep - d) + 6.0f;
                float dir_y = (dy >= 0.0f) ? 1.0f : -1.0f;
                if (fabsf(dy) < 1.0f) dir_y = (pt->y < 300.0f) ? -1.0f : 1.0f;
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

    Region zone;
    world_deploy_zone(w, faction, &zone);
    float fwd = (faction == 1) ? 1.0f : -1.0f;
    float base_face = (faction == 1) ? 0.0f : PI_F;

    MobIntel info[64];
    int slots = 0;
    if (!gather_mob_intel(w, info, &slots)) return;

    int king_a = world_king_agent(w, faction);
    int has_king = (king_a >= 0 && (size_t)king_a < s->count && s->state[(size_t)king_a] == AGENT_ACTIVE);
    float kx = has_king ? s->x[(size_t)king_a] : (faction == 1 ? 95.0f : 705.0f);
    float ky = has_king ? s->y[(size_t)king_a] : 300.0f;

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
    float mid_off  = fminf(95.0f,  zone.w * 0.34f);
    float rear_off = fminf(155.0f, zone.w * 0.56f);
    float front_x = (faction == 1) ? (zone.x + zone.w - 34.0f) : (zone.x + 34.0f);
    float mid_x   = front_x - fwd * mid_off;
    float rear_x  = front_x - fwd * rear_off;
    /* Defensive posture starts slightly deeper inside deployment zone */
    if (eff_def > eff_agg + 0.15f) {
        front_x -= fwd * 22.0f;
    } else if (eff_agg > eff_def + 0.15f) {
        front_x += fwd * 10.0f;
    }

    float wing_shift_y = g.wing_asymmetry * fminf(72.0f, zone.h * 0.16f); /* -North / +South */
    float overload_fwd = fabsf(g.wing_asymmetry) * 28.0f;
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
                find_zone_crest(w, zone, anchor.x, anchor.y, 70.0f, &cx, &cy, &cz);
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
            float ay = zone_cy + side * (fminf(125.0f, zone.h * 0.28f) + fabsf(g.wing_asymmetry) * 30.0f);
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
        float ay = zone_cy + default_side * fminf(172.0f, zone.h * 0.35f);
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
        float aface = atan2f(300.0f - anchor.y, 400.0f - anchor.x);
        mob_set_doctrine(w, mid, DRILL_SKIRMISH);
        mob_set_formation_flex(w, mid, 0.0f);
        anchor = world_clamp_formation_anchor_rect(w, mid, anchor, aface, FORM_SKIRMISH,
                                                   12.0f, 2, 0.80f, zone, 2.5f, 1.5f);
        aface = atan2f(300.0f - anchor.y, 400.0f - anchor.x);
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
        float ay = zone_cy + cav_side * (fminf(165.0f, zone.h * 0.34f) + fabsf(g.wing_asymmetry) * 30.0f);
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
            float kpad = fmaxf(9.0f * S, 85.0f);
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

                float d_m = hypotf(mi->cx - mj->cx, mi->cy - mj->cy) / S;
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

            /* Check nearest enemy and total local enemy force within 22m */
            float d_any = 1e9f;
            int local_en_n = 0;
            for (int j = 0; j < slots; ++j) {
                const MobIntel *en = &info[j];
                if (!en->alive || en->faction != enemy_fac || en->alive_n <= 2) continue;
                float dm = hypotf(en->cx - me->cx, en->cy - me->cy) / S;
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
                    if (hypotf(al->cx - en->cx, al->cy - en->cy) / S < 10.0f) {
                        other_pinned = 1;
                        break;
                    }
                }
            }

            float d_en_king = en_king_uncaptured ? hypotf(en_kx - me->cx, en_ky - me->cy) / S : 1e9f;
            int king_opp = en_king_uncaptured && (enemy_broken || d_en_king < 20.0f) && d_any < 26.0f;
            int local_sup = (local_en_n > 0 && (float)me->alive_n >= 1.55f * (float)local_en_n);
            int flank_opp = (d_any >= 8.0f && d_any <= 32.0f) && (other_pinned || local_sup);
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

    /* Army-level King awareness */
    int my_king_a = world_king_agent(w, faction);
    int has_my_king = (my_king_a >= 0 && (size_t)my_king_a < s->count && s->state[(size_t)my_king_a] == AGENT_ACTIVE);
    float my_kx = has_my_king ? s->x[(size_t)my_king_a] : (faction == 1 ? 95.0f : 705.0f);
    float my_ky = has_my_king ? s->y[(size_t)my_king_a] : 300.0f;

    int en_king_a = world_king_agent(w, enemy_fac);
    int has_en_king = (en_king_a >= 0 && (size_t)en_king_a < s->count && s->state[(size_t)en_king_a] == AGENT_ACTIVE);
    float en_kx = has_en_king ? s->x[(size_t)en_king_a] : (faction == 1 ? 705.0f : 95.0f);
    float en_ky = has_en_king ? s->y[(size_t)en_king_a] : 300.0f;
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

    /* Count friendly combat mobs, battle-line center of mass, and engagement state */
    int friendly_combat_mobs = 0;
    int my_engaged = 0;
    float my_line_cx = 0.0f, my_line_cy = 0.0f;
    int my_line_n = 0;
    float army_cm_x = 0.0f, army_cm_y = 0.0f;
    int army_cm_w = 0;
    for (int i = 0; i < slots; ++i) {
        const MobIntel *al = &info[i];
        if (!al->alive || al->faction != faction) continue;
        if (is_royal_guard_or_king(w, al, S, has_my_king, my_kx, my_ky, g.king_guard_radius_m)) continue;
        friendly_combat_mobs++;
        army_cm_x += al->cx * (float)al->alive_n;
        army_cm_y += al->cy * (float)al->alive_n;
        army_cm_w += al->alive_n;
        if (al->unit_type == UNIT_INFANTRY && al->ai_mode != AI_RESERVE) {
            my_line_cx += al->cx;
            my_line_cy += al->cy;
            my_line_n++;
        }
        if (al->avg_stamina < 0.80f || al->mean_panic > 0.15f) my_engaged = 1;
        for (int j = 0; j < slots && !my_engaged; ++j) {
            const MobIntel *en = &info[j];
            if (!en->alive || en->faction != enemy_fac || en->alive_n <= 2) continue;
            if (hypotf(al->cx - en->cx, al->cy - en->cy) / S < 11.0f) my_engaged = 1;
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

    /* Find closest enemy threat to our King */
    int king_threat = -1;
    float d_king_threat = 1e9f;
    if (has_my_king) {
        for (int j = 0; j < slots; ++j) {
            const MobIntel *en = &info[j];
            if (!en->alive || en->faction != enemy_fac || en->alive_n < 8) continue;
            float dk = hypotf(en->cx - my_kx, en->cy - my_ky) / S;
            if (dk < d_king_threat) {
                d_king_threat = dk;
                king_threat = j;
            }
        }
    }

    /* Identify which enemy infantry mobs are already pinned by one of our infantry mobs (Hammer & Anvil) */
    int pinned_by[64];
    for (int j = 0; j < 64; ++j) pinned_by[j] = -1;
    for (int j = 0; j < slots; ++j) {
        const MobIntel *en = &info[j];
        if (!en->alive || en->faction != enemy_fac || en->unit_type != UNIT_INFANTRY) continue;
        float best_d = 12.0f;
        for (int i = 0; i < slots; ++i) {
            const MobIntel *al = &info[i];
            if (!al->alive || al->faction != faction || al->unit_type != UNIT_INFANTRY || al->alive_n < 15) continue;
            float d = hypotf(al->cx - en->cx, al->cy - en->cy) / S;
            if (d < best_d) {
                best_d = d;
                pinned_by[j] = i;
            }
        }
    }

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
            float kpad = fmaxf(9.0f * S, 85.0f);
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
            mob_set_goal(w, kmob, vec2(tx, ty));
            mob_set_retreat(w, kmob, vec2(tx, ty));
        }
    }

    int king_rescuer_assigned = 0;

    /* 2. Score candidate plays per friendly mob and pick with controlled seeded randomness */
    for (int i = 0; i < slots; ++i) {
        const MobIntel *me = &info[i];
        if (!me->alive || me->faction != faction) continue;

        /* Skip King solo mob and Royal Guard Ring staying on the King */
        if (is_royal_guard_or_king(w, me, S, has_my_king, my_kx, my_ky, g.king_guard_radius_m)) {
            continue;
        }

        /* Locate nearest enemy threats by type & count nearby enemy mobs */
        int e_any = -1, e_inf = -1, e_cav = -1, e_arch = -1, e_sq = -1;
        float d_any = 1e9f, d_inf = 1e9f, d_cav = 1e9f, d_arch = 1e9f, d_sq = 1e9f;
        float cav_closing = 0.0f;
        int nearby_enemies = 0;

        for (int j = 0; j < slots; ++j) {
            const MobIntel *en = &info[j];
            if (!en->alive || en->faction != enemy_fac || en->alive_n <= 2) continue;
            float dx = en->cx - me->cx;
            float dy = en->cy - me->cy;
            float dist_m = hypotf(dx, dy) / S;
            if (dist_m < 14.0f) nearby_enemies++;
            if (dist_m < d_any) { d_any = dist_m; e_any = j; }
            if (en->unit_type == UNIT_INFANTRY && dist_m < d_inf) { d_inf = dist_m; e_inf = j; }
            if (en->unit_type == UNIT_ARCHER   && dist_m < d_arch) { d_arch = dist_m; e_arch = j; }
            if (en->shape == FORM_SQUARE       && dist_m < d_sq) { d_sq = dist_m; e_sq = j; }
            if (en->unit_type == UNIT_CAVALRY  && dist_m < d_cav) {
                d_cav = dist_m;
                e_cav = j;
                if (dist_m > 0.1f) {
                    float nx = -dx / (dist_m * S);
                    float ny = -dy / (dist_m * S);
                    cav_closing = (en->vx * nx + en->vy * ny) / S; /* m/s toward me */
                }
            }
        }
        float d_en_king = has_en_king ? hypotf(en_kx - me->cx, en_ky - me->cy) / S : 1e9f;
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
                } else {
                    apt = vec2(me->cx, me->cy);
                }
                WegoOrder aord = make_ai_order(w, faction, me->id, apt, kface,
                                               FORM_SKIRMISH, 12.0f, 2, DRILL_SKIRMISH, 0.0f);
                mob_set_formation_flex(w, me->id, 0.0f);
                world_wego_queue_order(w, &aord);
            } else {
                WegoOrder kord = make_ai_order_margin(w, faction, me->id, vec2(en_kx, en_ky), kface,
                                                      FORM_WEDGE, 0.0f, 0, DRILL_PUSH, 0.0f, 1.5f);
                mob_set_formation_flex(w, me->id, 0.0f);
                mob_set_target_king(w, me->id, enemy_fac);
                world_wego_queue_order(w, &kord);
            }
            continue;
        }
        if (e_any < 0) continue;

        const MobIntel *target = &info[e_any];
        float to_ex = target->cx - me->cx;
        float to_ey = target->cy - me->cy;
        float to_dist = hypotf(to_ex, to_ey);
        float ux = to_dist > 1e-3f ? to_ex / to_dist : fwd;
        float uy = to_dist > 1e-3f ? to_ey / to_dist : 0.0f;
        float face_enemy = atan2f(uy, ux);
        float force_ratio = (float)me->alive_n / (float)(target->alive_n > 0 ? target->alive_n : 1);
        float my_spd = hypotf(me->vx, me->vy) / S;

        float crest_x = me->cx, crest_y = me->cy, crest_z = 0.0f;
        find_local_crest(w, me->cx, me->cy, S, &crest_x, &crest_y, &crest_z);
        float my_z = 0.0f;
        if (world_terrain_enabled(w)) world_sample_terrain(w, me->cx, me->cy, &my_z, NULL, NULL);

        AiPlay plays[12];
        int np = 0;
        int king_cap_play = -1;
        int king_rescue_play = -1;

        if (me->unit_type == UNIT_INFANTRY) {
            /* Play 0 (opportunistic): Spotted Enemy King Capture Assault */
            if (en_king_spotted) {
                float kface = atan2f(en_ky - me->cy, en_kx - me->cx);
                king_cap_play = np;
                plays[np].score = (90.0f + (16.0f - d_en_king) * 2.5f) * w_agg;
                plays[np].flex_m = 0.0f;
                plays[np].order = make_ai_order_margin(w, faction, me->id, vec2(en_kx, en_ky), kface,
                                                       FORM_WEDGE, 0.0f, 0, DRILL_PUSH, 0.0f, 1.5f);
                np++;
            }

            /* Play 1: King Rescue Intercept (protect threatened King!) */
            if (king_threat >= 0 && d_king_threat < king_rescue_r && !king_rescuer_assigned &&
                hypotf(me->cx - my_kx, me->cy - my_ky) / S < king_rescue_r + 8.0f) {
                const MobIntel *kt = &info[king_threat];
                float ix = 0.55f * kt->cx + 0.45f * my_kx;
                float iy = 0.55f * kt->cy + 0.45f * my_ky;
                float kface = atan2f(kt->cy - iy, kt->cx - ix);
                int kshape = (kt->unit_type == UNIT_CAVALRY && hypotf(me->cx - kt->cx, me->cy - kt->cy) / S < 13.0f)
                             ? FORM_SQUARE : FORM_LINE;
                int kdrill = (kshape == FORM_SQUARE) ? DRILL_BRACE : DRILL_PUSH;
                king_rescue_play = np;
                plays[np].score = (98.0f + (king_rescue_r - d_king_threat) * 3.0f) * w_def;
                plays[np].flex_m = 0.0f;
                plays[np].order = make_ai_order(w, faction, me->id, vec2(ix, iy), kface,
                                                kshape, g.inf_frontage_m, g.inf_ranks, kdrill, 0.0f);
                np++;
            }

            /* Play 2: Anti-Cavalry Hollow Square (only when cav is genuinely close) */
            float sq_score = 10.0f;
            if (e_cav >= 0 && d_cav < 11.5f) {
                sq_score = (72.0f + (11.5f - d_cav) * 4.5f + (cav_closing > 1.0f ? 26.0f : 0.0f)) * w_def;
                if (e_arch >= 0 && d_arch < 26.0f && d_cav > 8.5f) sq_score -= 24.0f;
            }
            plays[np].score = sq_score;
            plays[np].flex_m = 0.0f;
            plays[np].order = make_ai_order(w, faction, me->id, vec2(me->cx, me->cy), face_enemy,
                                            FORM_SQUARE, 0.0f, 3, DRILL_BRACE, 0.0f);
            np++;

            /* Play 3: Hammer & Anvil Flank Swing around an already-pinned enemy infantry */
            int flank_tgt = -1;
            float best_fd = 1e9f;
            for (int j = 0; j < slots; ++j) {
                if (pinned_by[j] >= 0 && pinned_by[j] != i) {
                    float fd = hypotf(info[j].cx - me->cx, info[j].cy - me->cy) / S;
                    if (fd < best_fd && fd < 38.0f) {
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
                Vec2 fl_pt = vec2(ft->cx + px * side * 7.5f * S + ax * 2.5f * S,
                                  ft->cy + py * side * 7.5f * S + ay * 2.5f * S);
                float fl_face = atan2f(ft->cy - fl_pt.y, ft->cx - fl_pt.x);
                int fl_ranks = clampi_val(g.inf_ranks - 1, 2, 5);
                float fl_delay = (me->ai_mode == AI_RESERVE && g.order_delay_s >= 0.15f && best_fd > 9.0f)
                                 ? g.order_delay_s : 0.0f;
                plays[np].score = (74.0f + (best_fd < 22.0f ? 14.0f : 0.0f)) * w_tac;
                plays[np].flex_m = 0.0f;
                plays[np].order = make_ai_order(w, faction, me->id, fl_pt, fl_face,
                                                FORM_LINE, clampf_val(g.inf_frontage_m * 0.92f, 7.0f, 18.0f),
                                                fl_ranks, DRILL_PUSH, fl_delay);
                np++;
            }

            /* Play 4: Disciplined Counter-Line (BRACE/ELASTIC vs PUSH, ROTATE vs sustained lines) */
            float adv_m = fminf(6.8f, fmaxf(0.8f, d_any - 0.8f));
            int take_crest = (g.crest_affinity > 0.25f && crest_z > my_z + 0.35f && d_any < 11.0f);
            Vec2 y_pt = take_crest ? vec2(crest_x, crest_y)
                                   : vec2(me->cx + ux * adv_m * S, me->cy + uy * adv_m * S);
            int enemy_pushing = (e_inf >= 0 && d_inf < 15.0f && info[e_inf].doctrine == DRILL_PUSH);
            int def_drill;
            if (enemy_pushing) {
                float brace_dist_m = 5.0f + g.brace_bias * 4.5f;
                def_drill = (g.brace_bias >= 0.65f || d_inf < brace_dist_m) ? DRILL_BRACE : DRILL_ELASTIC_HOLD;
            } else {
                int use_rotate = (force_ratio >= 0.85f && me->avg_stamina <= g.rotate_stamina_thresh) ||
                                 (g.rotate_stamina_thresh >= 0.93f && force_ratio >= 0.75f);
                def_drill = use_rotate ? DRILL_ROTATE_RANKS : DRILL_ELASTIC_HOLD;
            }
            float yield_score = (58.0f + (force_ratio < 0.98f ? 18.0f : 4.0f) +
                                 (enemy_pushing ? 8.0f : 0.0f) +
                                 (take_crest ? 12.0f * g.crest_affinity : 0.0f) +
                                 (me->avg_stamina < 0.72f ? 14.0f : 0.0f)) * w_def;
            plays[np].score = yield_score;
            plays[np].flex_m = (def_drill == DRILL_ELASTIC_HOLD) ? g.elastic_flex_m : 0.0f;
            plays[np].order = make_ai_order(w, faction, me->id, y_pt, face_enemy,
                                            FORM_LINE, g.inf_frontage_m, g.inf_ranks, def_drill, 0.0f);
            np++;

            /* Play 5: Aggressive Shock Push (breakthrough when outnumbering or Aggressive general) */
            float push_m = fminf(8.5f, fmaxf(1.5f, d_any - 0.5f));
            Vec2 push_pt = vec2(me->cx + ux * push_m * S, me->cy + uy * push_m * S);
            float push_score = (56.0f + (force_ratio > 1.05f ? 22.0f : -4.0f) +
                                (me->avg_stamina > 0.60f ? 10.0f : -12.0f)) * w_agg;
            plays[np].score = push_score;
            plays[np].flex_m = 0.0f;
            plays[np].order = make_ai_order(w, faction, me->id, push_pt, face_enemy,
                                            FORM_LINE, clampf_val(g.inf_frontage_m * 0.96f, 7.0f, 18.0f),
                                            g.inf_ranks, DRILL_PUSH, 0.0f);
            np++;

            /* Play 6: Testudo Shield Circle Last-Stand (only when actively surrounded at close range) */
            float ring_score = 10.0f;
            if (nearby_enemies >= 2 && d_any < 6.5f && force_ratio < 0.70f) {
                ring_score = (66.0f + (nearby_enemies >= 3 ? 14.0f : 0.0f)) * w_def;
            }
            plays[np].score = ring_score;
            plays[np].flex_m = 0.0f;
            plays[np].order = make_ai_order(w, faction, me->id, vec2(me->cx, me->cy), face_enemy,
                                            FORM_RING, 0.0f, 3, DRILL_BRACE, 0.0f);
            np++;

            /* Play 7 (conditional): Pull Back Battered Mob behind fresh lines when panic exceeds threshold */
            int room_to_retreat = (faction == 1) ? (me->cx > 110.0f) : (me->cx < (float)WIN_WIDTH - 110.0f);
            if (me->mean_panic >= g.retreat_panic_thresh && d_any < 14.0f &&
                friendly_combat_mobs >= 2 && room_to_retreat) {
                float rx = my_kx - me->cx;
                float ry = my_ky - me->cy;
                float rd = hypotf(rx, ry);
                float rux = (rd > 1e-3f) ? (rx / rd) : (-fwd);
                float ruy = (rd > 1e-3f) ? (ry / rd) : 0.0f;
                Vec2 ret_pt = vec2(me->cx + rux * 8.0f * S, me->cy + ruy * 8.0f * S);
                plays[np].score = (72.0f + (me->mean_panic - g.retreat_panic_thresh) * 90.0f) * w_def;
                plays[np].flex_m = g.elastic_flex_m;
                plays[np].order = make_ai_order(w, faction, me->id, ret_pt, face_enemy,
                                                FORM_LINE, g.inf_frontage_m, g.inf_ranks, DRILL_ELASTIC_HOLD, 0.0f);
                np++;
            }

            /* Play 8 (conditional): Reserve Hold behind vanguard before main engagement */
            if (me->ai_mode == AI_RESERVE && g.reserve_frac >= 0.12f && !my_engaged && d_any > 18.0f && my_line_n > 0) {
                Vec2 rpt = vec2(my_line_cx - fwd * 8.5f * S, my_line_cy);
                plays[np].score = (64.0f + g.reserve_frac * 55.0f) * (0.5f * w_def + 0.5f * w_tac);
                plays[np].flex_m = g.elastic_flex_m;
                plays[np].order = make_ai_order(w, faction, me->id, rpt, face_enemy,
                                                FORM_LINE, clampf_val(g.inf_frontage_m * 0.90f, 7.0f, 18.0f),
                                                g.inf_ranks, DRILL_ELASTIC_HOLD, 0.0f);
                np++;
            }

            /* Play 9 (conditional): Infantry Shock Wedge Breakthrough (chokes / thin lines) */
            if (g.inf_wedge_bias >= 0.40f && me->avg_stamina > 0.50f &&
                target->shape != FORM_SQUARE && target->doctrine != DRILL_BRACE &&
                d_any >= 4.0f && d_any <= 20.0f) {
                float w_adv = fminf(9.0f, fmaxf(2.0f, d_any));
                Vec2 w_pt = vec2(me->cx + ux * w_adv * S, me->cy + uy * w_adv * S);
                float w_delay = (me->ai_mode == AI_RESERVE && g.order_delay_s >= 0.15f) ? g.order_delay_s : 0.0f;
                float wedge_sc = (50.0f + g.inf_wedge_bias * 44.0f +
                                  (force_ratio > 1.15f ? 14.0f : -4.0f) +
                                  (target->unit_type == UNIT_ARCHER ? 16.0f : 0.0f)) * w_agg;
                plays[np].score = wedge_sc;
                plays[np].flex_m = 0.0f;
                plays[np].order = make_ai_order(w, faction, me->id, w_pt, face_enemy,
                                                FORM_WEDGE, 0.0f, 0, DRILL_PUSH, w_delay);
                np++;
            }
        } else if (me->unit_type == UNIT_CAVALRY) {
            /* Play 0 (opportunistic): Spotted Enemy King Capture Charge */
            if (en_king_spotted) {
                float kface = atan2f(en_ky - me->cy, en_kx - me->cx);
                king_cap_play = np;
                plays[np].score = (94.0f + (16.0f - d_en_king) * 2.5f) * w_agg;
                plays[np].flex_m = 0.0f;
                plays[np].order = make_ai_order_margin(w, faction, me->id, vec2(en_kx, en_ky), kface,
                                                       FORM_WEDGE, 0.0f, 0, DRILL_PUSH, 0.0f, 1.5f);
                np++;
            }

            /* Play 1: King Rescue Counter-Charge */
            if (king_threat >= 0 && d_king_threat < (king_rescue_r - 2.0f) && !king_rescuer_assigned) {
                const MobIntel *kt = &info[king_threat];
                float kface = atan2f(kt->cy - me->cy, kt->cx - me->cx);
                king_rescue_play = np;
                plays[np].score = (96.0f + ((king_rescue_r - 2.0f) - d_king_threat) * 3.0f) * w_def;
                plays[np].flex_m = 0.0f;
                plays[np].order = make_ai_order(w, faction, me->id, vec2(kt->cx, kt->cy), kface,
                                                FORM_WEDGE, 0.0f, 0, DRILL_PUSH, 0.0f);
                np++;
            }

            /* Play 2: Cycle-Charge Disengage if stalled in static frontal melee against infantry */
            if (e_inf >= 0 && d_inf < 5.5f && my_spd < 1.35f) {
                Vec2 pull_pt = vec2(me->cx - ux * 12.0f * S, me->cy - uy * 12.0f * S);
                plays[np].score = (78.0f + (info[e_inf].shape == FORM_SQUARE ? 28.0f : 0.0f)) * w_tac;
                plays[np].flex_m = 0.0f;
                plays[np].order = make_ai_order(w, faction, me->id, pull_pt, face_enemy,
                                                FORM_WEDGE, 0.0f, 0, DRILL_NONE, 0.0f);
                np++;
            }

            /* Play 3: Archer / Rear / Fleeing Hunter Wedge (strictly avoids Squares & Braced fronts) */
            int best_tgt = -1;
            int best_tgt_routing = 0;
            float best_val = -1e9f;
            for (int j = 0; j < slots; ++j) {
                const MobIntel *en = &info[j];
                if (en->faction != enemy_fac) continue;
                int is_active_tgt = (en->alive && en->alive_n > 2);
                int is_routing_tgt = (!is_active_tgt && en->routing_n >= 6 && g.focus_fire_bias >= 0.60f);
                if (!is_active_tgt && !is_routing_tgt) continue;
                float tx = is_active_tgt ? en->cx : en->rcx;
                float ty = is_active_tgt ? en->cy : en->rcy;
                float dj = hypotf(tx - me->cx, ty - me->cy) / S;
                if (is_routing_tgt && dj > 26.0f) continue;
                float val = 50.0f - dj * 0.8f;
                if (is_routing_tgt) {
                    val += 18.0f * g.focus_fire_bias;
                } else {
                    if (en->unit_type == UNIT_ARCHER) val += 34.0f;
                    if (en->shape == FORM_SKIRMISH)   val += 22.0f;
                    if (pinned_by[j] >= 0)            val += 24.0f; /* rear hammer strike! */
                    if (en->shape == FORM_SQUARE)     val -= 75.0f; /* never charge a Square! */
                    if (en->doctrine == DRILL_BRACE)  val -= 45.0f;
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
                float delay = (g.cav_delay_prob > 0.01f && g.cav_delay_s > 0.01f &&
                               world_randf(w) < g.cav_delay_prob) ? g.cav_delay_s : 0.0f;
                plays[np].score = (48.0f + fmaxf(-25.0f, best_val * 0.55f)) * w_tac;
                plays[np].flex_m = 0.0f;
                plays[np].order = make_ai_order(w, faction, me->id, vec2(btx + fux * off, bty + fuy * off),
                                                atan2f(fuy, fux), FORM_WEDGE, 0.0f, 0, DRILL_PUSH, delay);
                if (best_tgt_routing || (g.focus_fire_bias >= 0.70f && delay <= 0.01f)) {
                    plays[np].order.has_target_mob = 1;
                    plays[np].order.target_mob = bt->id;
                }
                np++;
            }

            /* Play 4: Wide Flank Arc toward enemy rear / King (bypasses Squares/Braced lines) */
            float side = (me->cy < 300.0f) ? -1.0f : 1.0f;
            Vec2 swing_pt = vec2(me->cx + fwd * 11.0f * S, clampf_val(me->cy + side * 8.0f * S, 70.0f, 530.0f));
            if (has_en_king && hypotf(me->cx - en_kx, me->cy - en_ky) / S < 32.0f) {
                swing_pt = vec2(en_kx, en_ky);
            }
            float swing_score = (46.0f + (target->shape == FORM_SQUARE ? 40.0f : 0.0f) +
                                 (target->doctrine == DRILL_BRACE ? 26.0f : 0.0f)) * w_tac;
            plays[np].score = swing_score;
            plays[np].flex_m = 0.0f;
            plays[np].order = make_ai_order(w, faction, me->id, swing_pt,
                                            atan2f(swing_pt.y - me->cy, swing_pt.x - me->cx),
                                            FORM_WEDGE, 0.0f, 0, DRILL_NONE, 0.0f);
            np++;

            /* Play 5: Direct Heavy Wedge Charge (Aggressive style) */
            float chg_pen = (target->shape == FORM_SQUARE) ? -70.0f :
                            (target->doctrine == DRILL_BRACE ? -40.0f : 14.0f);
            plays[np].score = (56.0f + chg_pen) * w_agg;
            plays[np].flex_m = 0.0f;
            plays[np].order = make_ai_order(w, faction, me->id, vec2(target->cx, target->cy),
                                            face_enemy, FORM_WEDGE, 0.0f, 0, DRILL_PUSH, 0.0f);
            np++;

            /* Play 6 (conditional): Rally & Disengage if battered cavalry exceeds panic threshold */
            int room_to_retreat = (faction == 1) ? (me->cx > 110.0f) : (me->cx < (float)WIN_WIDTH - 110.0f);
            if (me->mean_panic >= g.retreat_panic_thresh && d_any < 14.0f &&
                friendly_combat_mobs >= 2 && room_to_retreat) {
                Vec2 ret_pt = vec2(me->cx - ux * 11.0f * S, me->cy - uy * 11.0f * S);
                plays[np].score = (74.0f + (me->mean_panic - g.retreat_panic_thresh) * 85.0f) * w_def;
                plays[np].flex_m = 0.0f;
                plays[np].order = make_ai_order(w, faction, me->id, ret_pt, face_enemy,
                                                FORM_WEDGE, 0.0f, 0, DRILL_NONE, 0.0f);
                np++;
            }
        } else {
            /* UNIT_ARCHER */
            int ammo_rem = mob_ammo_remaining(w, me->id);
            int near_edge = (me->cx < 85.0f || me->cx > (float)WIN_WIDTH - 85.0f ||
                             me->cy < 85.0f || me->cy > (float)WIN_HEIGHT - 85.0f);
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
                    plays[np].score = 100.0f;
                    plays[np].flex_m = 0.0f;
                    plays[np].order = make_ai_order(w, faction, me->id, safe_pt, face_enemy,
                                                    FORM_SKIRMISH, 10.0f, 2, DRILL_SKIRMISH, 0.0f);
                    np++;
                } else {
                    plays[np].score = 100.0f;
                    plays[np].flex_m = 0.0f;
                    plays[np].order = make_ai_order(w, faction, me->id, vec2(target->cx, target->cy), face_enemy,
                                                    FORM_LINE, 0.0f, 3, DRILL_NONE, 0.0f);
                    np++;
                }
            } else {
                /* Play 1: Kite & Screen when enemy melee closes within kite_dist_m */
                int urgent_kite = !near_edge && ((d_any < g.kite_dist_m) || (e_cav >= 0 && d_cav < g.kite_dist_m + 4.0f));
                float kite_score = urgent_kite ? (92.0f + fmaxf(0.0f, (g.kite_dist_m + 1.5f) - d_any) * 4.0f) : 14.0f;
                Vec2 back_pt = vec2(me->cx - ux * 7.5f * S, me->cy - uy * 7.5f * S);
                plays[np].score = kite_score;
                plays[np].flex_m = 0.0f;
                plays[np].order = make_ai_order(w, faction, me->id, back_pt, face_enemy,
                                                FORM_SKIRMISH, 12.0f, 2, DRILL_SKIRMISH, 0.0f);
                np++;

                /* Play 2: Hold High Ground firing line (prioritize enemy Archers, Cavalry, Squares, or fleeing mobs) */
                int prio_t = (e_arch >= 0 && d_arch < 30.0f) ? e_arch :
                             ((e_cav >= 0 && d_cav < 30.0f) ? e_cav :
                             ((e_sq >= 0 && d_sq < 30.0f) ? e_sq : e_any));
                int prio_is_routing = 0;
                if (g.focus_fire_bias >= 0.65f && prio_t == e_any) {
                    float best_rd = 21.5f;
                    for (int j = 0; j < slots; ++j) {
                        const MobIntel *en = &info[j];
                        if (en->faction != enemy_fac || en->routing_n < 6) continue;
                        float rd = hypotf(en->rcx - me->cx, en->rcy - me->cy) / S;
                        if (rd < best_rd) { best_rd = rd; prio_t = j; prio_is_routing = 1; }
                    }
                }
                float ptx = prio_is_routing ? info[prio_t].rcx : info[prio_t].cx;
                float pty = prio_is_routing ? info[prio_t].rcy : info[prio_t].cy;
                float prio_d = hypotf(ptx - me->cx, pty - me->cy) / S;
                float prio_face = atan2f(pty - crest_y, ptx - crest_x);
                float hill_score = (60.0f + (crest_z > my_z + 0.20f ? 18.0f * g.crest_affinity : 0.0f) +
                                    (e_arch >= 0 && d_arch < 30.0f ? 12.0f : 0.0f)) * w_def;
                plays[np].score = hill_score;
                plays[np].flex_m = 0.0f;
                plays[np].order = make_ai_order(w, faction, me->id, vec2(crest_x, crest_y), prio_face,
                                                FORM_SKIRMISH, 12.0f, 2, DRILL_SKIRMISH, 0.0f);
                if (g.focus_fire_bias >= 0.35f && prio_d <= 21.5f) {
                    plays[np].order.has_target_mob = 1;
                    plays[np].order.target_mob = info[prio_t].id;
                }
                np++;

                /* Play 3: Advance into preferred volley standoff (archer_standoff_m) */
                float move_m = (d_any > g.archer_standoff_m + 2.0f) ? fminf(7.5f, d_any - g.archer_standoff_m) : 0.0f;
                float adv_score = (d_any > g.archer_standoff_m + 3.0f ? 82.0f : 28.0f) * w_agg;
                plays[np].score = adv_score;
                plays[np].flex_m = 0.0f;
                plays[np].order = make_ai_order(w, faction, me->id,
                                                vec2(me->cx + ux * move_m * S, me->cy + uy * move_m * S),
                                                face_enemy, FORM_SKIRMISH, 12.0f, 2, DRILL_SKIRMISH, 0.0f);
                if (g.focus_fire_bias >= 0.35f && prio_t >= 0 && prio_d <= 21.5f) {
                    plays[np].order.has_target_mob = 1;
                    plays[np].order.target_mob = info[prio_t].id;
                }
                np++;
            }
        }

        /* Add controlled seeded randomness and pick highest-scoring play */
        int best_p = 0;
        float best_s = -1e9f;
        for (int p = 0; p < np; ++p) {
            float noise = (world_randf(w) - 0.5f) * 2.0f * (rand_amt * 20.0f);
            float sc = plays[p].score + noise;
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

        /* Subtle seeded anchor jitter so orders feel organic without being erratic */
        WegoOrder chosen = plays[best_p].order;
        if (rand_amt > 0.01f && best_p != king_cap_play) {
            float jx = (world_randf(w) - 0.5f) * 2.0f * (rand_amt * 1.4f * S);
            float jy = (world_randf(w) - 0.5f) * 2.0f * (rand_amt * 1.4f * S);
            chosen.anchor = world_clamp_formation_anchor(w, me->id,
                                                         vec2(chosen.anchor.x + jx, chosen.anchor.y + jy),
                                                         chosen.facing_rad, chosen.shape,
                                                         chosen.frontage_m, chosen.target_ranks,
                                                         chosen.spacing_m, 4.5f);
        }
        mob_set_formation_flex(w, me->id, plays[best_p].flex_m);
        world_wego_queue_order(w, &chosen);
    }
}

void world_wego_ai_plan(World *w, uint8_t faction, GeneralStyle style, float randomness) {
    GeneralGenome g = ai_general_preset(style);
    world_wego_ai_plan_genome(w, faction, &g, randomness);
}
