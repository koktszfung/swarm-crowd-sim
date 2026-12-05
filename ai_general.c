#include "ai_general.h"
#include "common.h"

#include <math.h>
#include <string.h>

typedef struct {
    int alive;
    MobId id;
    uint8_t faction;
    uint8_t unit_type;
    int alive_n;
    float cx, cy;
    float vx, vy;
    float avg_stamina;
    float mean_panic;
    int doctrine;
} MobIntel;

typedef struct {
    float score;
    WegoOrder order;
    float flex_m;
} AiPlay;

const char *ai_general_style_name(GeneralStyle style) {
    switch (style) {
        case GEN_TACTICIAN:  return "Tactician";
        case GEN_AGGRESSIVE: return "Aggressive";
        case GEN_DEFENSIVE:  return "Defensive";
        default:             return "Tactician";
    }
}

static float clampf_val(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static Vec2 clamp_map(float x, float y) {
    return vec2(clampf_val(x, 48.0f, (float)WIN_WIDTH - 48.0f),
                clampf_val(y, 48.0f, (float)WIN_HEIGHT - 48.0f));
}

static WegoOrder make_ai_order(uint8_t fac, MobId mob, Vec2 anchor, float facing,
                               int shape, float frontage_m, int ranks, int drill, float delay_s) {
    WegoOrder o;
    memset(&o, 0, sizeof(o));
    o.active = 1;
    o.faction = fac;
    o.cmd_node = CMD_NONE;
    o.mob_id = mob;
    o.anchor = clamp_map(anchor.x, anchor.y);
    o.facing_rad = facing;
    o.shape = shape;
    o.frontage_m = frontage_m;
    o.target_ranks = ranks;
    o.spacing_m = 0.85f;
    o.doctrine = drill;
    o.delay_s = delay_s;
    return o;
}

/* Sample nearby terrain to find highest ground within ~6 m */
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
    float step = 5.5f * S;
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

void world_wego_ai_plan(World *w, uint8_t faction, GeneralStyle style, float randomness) {
    if (!w || faction == 0) return;
    Swarm *s = world_swarm(w);
    if (!s || s->count == 0) return;

    float S = world_px_per_meter(w);
    if (S < 1.0f) S = 18.0f;
    float rand_amt = clampf_val(randomness, 0.0f, 1.0f);

    /* 1. Build battlefield perception snapshot (visible state only — true fog of intent) */
    int slots = world_mob_slots();
    if (slots > 64) slots = 64;
    MobIntel info[64];
    memset(info, 0, sizeof(info));

    for (size_t a = 0; a < s->count; ++a) {
        if (s->state[a] != AGENT_ACTIVE) continue;
        MobId mid = world_agent_mob(w, a);
        if (mid < 0 || mid >= slots) continue;
        MobIntel *mi = &info[mid];
        if (!mi->alive) {
            mi->alive = 1;
            mi->id = mid;
            mi->faction = s->faction[a];
            mi->unit_type = s->unit_type[a];
            mi->doctrine = mob_doctrine(w, mid);
        }
        mi->alive_n++;
        mi->cx += s->x[a];
        mi->cy += s->y[a];
        mi->vx += s->vx[a];
        mi->vy += s->vy[a];
        mi->avg_stamina += s->stamina[a];
        mi->mean_panic += s->panic[a];
    }
    for (int i = 0; i < slots; ++i) {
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

    /* Style personality weights */
    float w_agg = (style == GEN_AGGRESSIVE) ? 1.35f : (style == GEN_DEFENSIVE ? 0.72f : 1.00f);
    float w_def = (style == GEN_DEFENSIVE)  ? 1.35f : (style == GEN_AGGRESSIVE ? 0.72f : 1.10f);
    float w_tac = (style == GEN_TACTICIAN)  ? 1.35f : (style == GEN_AGGRESSIVE ? 0.80f : 1.05f);

    /* 2. Score candidate plays per friendly mob and pick with controlled seeded randomness */
    for (int i = 0; i < slots; ++i) {
        const MobIntel *me = &info[i];
        if (!me->alive || me->faction != faction) continue;

        /* Skip tiny Royal Guard / King solo mobs so King protection stays intact */
        if (me->alive_n <= 2) continue;

        /* Locate nearest enemy threats by type */
        int e_any = -1, e_inf = -1, e_cav = -1, e_arch = -1;
        float d_any = 1e9f, d_inf = 1e9f, d_cav = 1e9f, d_arch = 1e9f;
        float cav_closing = 0.0f;

        for (int j = 0; j < slots; ++j) {
            const MobIntel *en = &info[j];
            if (!en->alive || en->faction == 0 || en->faction == faction) continue;
            float dx = en->cx - me->cx;
            float dy = en->cy - me->cy;
            float dist_m = sqrtf(dx * dx + dy * dy) / S;
            if (dist_m < d_any) { d_any = dist_m; e_any = j; }
            if (en->unit_type == UNIT_INFANTRY && dist_m < d_inf) { d_inf = dist_m; e_inf = j; }
            if (en->unit_type == UNIT_ARCHER   && dist_m < d_arch) { d_arch = dist_m; e_arch = j; }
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
        if (e_any < 0) continue;

        const MobIntel *target = &info[e_any];
        float to_ex = target->cx - me->cx;
        float to_ey = target->cy - me->cy;
        float to_dist = sqrtf(to_ex * to_ex + to_ey * to_ey);
        float ux = to_dist > 1e-3f ? to_ex / to_dist : (faction == 1 ? 1.0f : -1.0f);
        float uy = to_dist > 1e-3f ? to_ey / to_dist : 0.0f;
        float face_enemy = atan2f(uy, ux);
        float force_ratio = (float)me->alive_n / (float)(target->alive_n > 0 ? target->alive_n : 1);

        float crest_x = me->cx, crest_y = me->cy, crest_z = 0.0f;
        find_local_crest(w, me->cx, me->cy, S, &crest_x, &crest_y, &crest_z);
        float my_z = 0.0f;
        if (world_terrain_enabled(w)) world_sample_terrain(w, me->cx, me->cy, &my_z, NULL, NULL);

        AiPlay plays[4];
        int np = 0;

        if (me->unit_type == UNIT_INFANTRY) {
            /* Play 1: Anti-Cavalry Hollow Square */
            float sq_score = 18.0f;
            if (e_cav >= 0 && d_cav < 11.0f) {
                sq_score = (68.0f + (11.0f - d_cav) * 4.5f + (cav_closing > 1.2f ? 22.0f : 0.0f)) * w_def;
            }
            plays[np].score = sq_score;
            plays[np].flex_m = 0.0f;
            plays[np].order = make_ai_order(faction, me->id, vec2(me->cx, me->cy), face_enemy,
                                            FORM_SQUARE, 0.0f, 3, DRILL_BRACE, 0.0f);
            np++;

            /* Play 2: Roman Rank Rotation on High Ground / Contested Front */
            float adv_m = fminf(4.5f, fmaxf(0.0f, d_any - 2.0f));
            Vec2 rot_pt = (crest_z > my_z + 0.35f) ? vec2(crest_x, crest_y)
                                                   : vec2(me->cx + ux * adv_m * S, me->cy + uy * adv_m * S);
            float rot_score = (56.0f + (crest_z > my_z + 0.35f ? 14.0f : 0.0f) +
                               (me->avg_stamina < 0.78f ? 16.0f : 0.0f) +
                               (e_inf >= 0 && d_inf < 10.0f ? 10.0f : 0.0f)) * w_def;
            plays[np].score = rot_score;
            plays[np].flex_m = 0.0f;
            plays[np].order = make_ai_order(faction, me->id, rot_pt, face_enemy,
                                            FORM_LINE, 11.0f, 4, DRILL_ROTATE_RANKS, 0.0f);
            np++;

            /* Play 3: Aggressive Shock Push (breakthrough when outnumbering or aggressive general) */
            float push_m = fminf(7.0f, fmaxf(1.0f, d_any - 0.8f));
            Vec2 push_pt = vec2(me->cx + ux * push_m * S, me->cy + uy * push_m * S);
            float push_score = (48.0f + (force_ratio > 1.15f ? 22.0f : -8.0f) +
                                (me->avg_stamina > 0.70f ? 10.0f : -15.0f)) * w_agg;
            plays[np].score = push_score;
            plays[np].flex_m = 0.0f;
            plays[np].order = make_ai_order(faction, me->id, push_pt, face_enemy,
                                            FORM_LINE, 10.5f, 4, DRILL_PUSH, 0.0f);
            np++;

            /* Play 4: Elastic Cannae Yield (draw stronger enemy into center pocket) */
            float flex_score = (38.0f + (force_ratio < 0.90f ? 28.0f : 0.0f)) * w_tac;
            plays[np].score = flex_score;
            plays[np].flex_m = 3.5f;
            plays[np].order = make_ai_order(faction, me->id, vec2(me->cx + ux * 1.8f * S, me->cy + uy * 1.8f * S),
                                            face_enemy, FORM_LINE, 12.0f, 4, DRILL_ROTATE_RANKS, 0.0f);
            np++;
        } else if (me->unit_type == UNIT_CAVALRY) {
            /* Play 1: Flank / Archer Strike Wedge (avoids braced squares!) */
            int best_tgt = (e_arch >= 0 && d_arch < 26.0f) ? e_arch : (e_inf >= 0 ? e_inf : e_any);
            const MobIntel *bt = &info[best_tgt];
            float fdx = bt->cx - me->cx;
            float fdy = bt->cy - me->cy;
            float fd = sqrtf(fdx * fdx + fdy * fdy);
            float fux = fd > 1e-3f ? fdx / fd : ux;
            float fuy = fd > 1e-3f ? fdy / fd : uy;
            /* Offset toward target's rear/flank if attacking infantry */
            float off_x = (bt->unit_type == UNIT_INFANTRY) ? (fux * 2.5f * S) : 0.0f;
            float off_y = (bt->unit_type == UNIT_INFANTRY) ? (fuy * 2.5f * S) : 0.0f;
            float flank_score = (64.0f + (bt->unit_type == UNIT_ARCHER ? 26.0f : 8.0f) +
                                 (bt->doctrine == DRILL_BRACE ? -55.0f : 0.0f)) * w_tac;
            float delay = (style == GEN_TACTICIAN && world_randf(w) < 0.45f) ? 1.5f : 0.0f;
            plays[np].score = flank_score;
            plays[np].flex_m = 0.0f;
            plays[np].order = make_ai_order(faction, me->id, vec2(bt->cx + off_x, bt->cy + off_y),
                                            atan2f(fuy, fux), FORM_WEDGE, 0.0f, 0, DRILL_PUSH, delay);
            np++;

            /* Play 2: Direct Heavy Wedge Charge */
            float chg_score = (54.0f + (target->doctrine == DRILL_BRACE ? -42.0f : 12.0f)) * w_agg;
            plays[np].score = chg_score;
            plays[np].flex_m = 0.0f;
            plays[np].order = make_ai_order(faction, me->id, vec2(target->cx, target->cy),
                                            face_enemy, FORM_WEDGE, 0.0f, 0, DRILL_PUSH, 0.0f);
            np++;

            /* Play 3: Wide Flank Swing / Screen (when enemy front is braced) */
            float side = (me->cy < 300.0f) ? -1.0f : 1.0f;
            Vec2 swing_pt = vec2(me->cx + ux * 6.5f * S, me->cy + side * 6.0f * S);
            float swing_score = (42.0f + (target->doctrine == DRILL_BRACE ? 34.0f : 0.0f)) * w_tac;
            plays[np].score = swing_score;
            plays[np].flex_m = 0.0f;
            plays[np].order = make_ai_order(faction, me->id, swing_pt, face_enemy,
                                            FORM_WEDGE, 0.0f, 0, DRILL_NONE, 0.0f);
            np++;
        } else {
            /* UNIT_ARCHER */
            /* Play 1: Kite & Screen when enemy melee closes within 7.5 m */
            float kite_score = (d_any < 7.5f) ? (92.0f + (7.5f - d_any) * 5.0f) : 22.0f;
            Vec2 back_pt = vec2(me->cx - ux * 6.5f * S, me->cy - uy * 6.5f * S);
            plays[np].score = kite_score;
            plays[np].flex_m = 0.0f;
            plays[np].order = make_ai_order(faction, me->id, back_pt, face_enemy,
                                            FORM_SKIRMISH, 12.0f, 2, DRILL_SKIRMISH, 0.0f);
            np++;

            /* Play 2: Hold High Ground firing line */
            float hill_score = (62.0f + (crest_z > my_z + 0.25f ? 18.0f : 0.0f)) * w_def;
            plays[np].score = hill_score;
            plays[np].flex_m = 0.0f;
            plays[np].order = make_ai_order(faction, me->id, vec2(crest_x, crest_y), face_enemy,
                                            FORM_LINE, 12.0f, 2, DRILL_NONE, 0.0f);
            np++;

            /* Play 3: Advance into comfortable volley standoff (~12 m) */
            float move_m = (d_any > 14.0f) ? fminf(5.0f, d_any - 12.0f) : 0.0f;
            float adv_score = (d_any > 15.0f ? 70.0f : 30.0f) * w_agg;
            plays[np].score = adv_score;
            plays[np].flex_m = 0.0f;
            plays[np].order = make_ai_order(faction, me->id, vec2(me->cx + ux * move_m * S, me->cy + uy * move_m * S),
                                            face_enemy, FORM_SKIRMISH, 12.0f, 2, DRILL_SKIRMISH, 0.0f);
            np++;
        }

        /* Add controlled seeded randomness and pick highest-scoring play */
        int best_p = 0;
        float best_s = -1e9f;
        for (int p = 0; p < np; ++p) {
            float noise = (world_randf(w) - 0.5f) * 2.0f * (rand_amt * 22.0f);
            float sc = plays[p].score + noise;
            if (sc > best_s) {
                best_s = sc;
                best_p = p;
            }
        }

        /* Subtle seeded anchor jitter so orders feel organic without being erratic */
        WegoOrder chosen = plays[best_p].order;
        if (rand_amt > 0.01f) {
            float jx = (world_randf(w) - 0.5f) * 2.0f * (rand_amt * 1.4f * S);
            float jy = (world_randf(w) - 0.5f) * 2.0f * (rand_amt * 1.4f * S);
            chosen.anchor = clamp_map(chosen.anchor.x + jx, chosen.anchor.y + jy);
        }
        mob_set_formation_flex(w, me->id, plays[best_p].flex_m);
        world_wego_queue_order(w, &chosen);
    }
}
