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
    int shape;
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
    o.spacing_m = (shape == FORM_WEDGE) ? 1.00f : 0.80f;
    o.doctrine = drill;
    o.delay_s = delay_s;
    return o;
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

void world_wego_ai_plan(World *w, uint8_t faction, GeneralStyle style, float randomness) {
    if (!w || faction == 0) return;
    Swarm *s = world_swarm(w);
    if (!s || s->count == 0) return;

    float S = world_px_per_meter(w);
    if (S < 1.0f) S = 18.0f;
    float rand_amt = clampf_val(randomness, 0.0f, 1.0f);
    uint8_t enemy_fac = (faction == 1) ? 2 : 1;

    /* 1. Build battlefield perception snapshot (visible state only — true fog of intent) */
    int slots = world_mob_slots();
    if (slots > 64) slots = 64;
    MobIntel info[64];
    memset(info, 0, sizeof(info));

    int en_active_combat = 0;
    int en_total_combat = 0;
    for (size_t a = 0; a < s->count; ++a) {
        if (s->faction[a] == enemy_fac && s->role[a] != ROLE_KING) {
            en_total_combat++;
            if (s->state[a] == AGENT_ACTIVE) en_active_combat++;
        }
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
            mi->shape = mob_formation_shape(w, mid);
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
    int enemy_broken = (en_total_combat > 0 && en_strength_frac < 0.25f);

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

    /* Style personality weights (identical fairness for Blue & Red) */
    float w_agg = (style == GEN_AGGRESSIVE) ? 1.38f : (style == GEN_DEFENSIVE ? 0.72f : 1.00f);
    float w_def = (style == GEN_DEFENSIVE)  ? 1.38f : (style == GEN_AGGRESSIVE ? 0.72f : 1.10f);
    float w_tac = (style == GEN_TACTICIAN)  ? 1.38f : (style == GEN_AGGRESSIVE ? 0.82f : 1.08f);

    int king_rescuer_assigned = 0;

    /* 2. Score candidate plays per friendly mob and pick with controlled seeded randomness */
    for (int i = 0; i < slots; ++i) {
        const MobIntel *me = &info[i];
        if (!me->alive || me->faction != faction) continue;

        /* Skip King solo mob and Royal Guard Ring staying on the King */
        if (me->alive_n <= 2) continue;
        if (has_my_king && me->shape == FORM_RING &&
            hypotf(me->cx - my_kx, me->cy - my_ky) / S < 7.5f) {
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

        /* Dedicated King-Capture / Cleanup priority:
           When no enemy combat mobs remain, or enemy army is broken (<25% active),
           converge available combat units on the enemy King's live position until captured. */
        if (en_king_uncaptured && (e_any < 0 || enemy_broken)) {
            float kdx = en_kx - me->cx;
            float kdy = en_ky - me->cy;
            float kd = hypotf(kdx, kdy);
            float kface = atan2f(kdy, kdx);
            if (me->unit_type == UNIT_ARCHER && e_any >= 0 && en_active_combat > 4) {
                /* Archers advance within ~13m of the enemy King to shoot down remaining Royal Guard */
                Vec2 apt = vec2(en_kx, en_ky);
                if (kd > 13.0f * S) {
                    float step_m = fminf(12.0f, (kd / S) - 12.5f);
                    apt = vec2(me->cx + (kdx / kd) * step_m * S, me->cy + (kdy / kd) * step_m * S);
                } else {
                    apt = vec2(me->cx, me->cy);
                }
                WegoOrder aord = make_ai_order(faction, me->id, apt, kface,
                                               FORM_SKIRMISH, 12.0f, 2, DRILL_SKIRMISH, 0.0f);
                mob_set_formation_flex(w, me->id, 0.0f);
                world_wego_queue_order(w, &aord);
            } else {
                WegoOrder kord = make_ai_order(faction, me->id, vec2(en_kx, en_ky), kface,
                                               FORM_WEDGE, 0.0f, 0, DRILL_PUSH, 0.0f);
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
        float ux = to_dist > 1e-3f ? to_ex / to_dist : (faction == 1 ? 1.0f : -1.0f);
        float uy = to_dist > 1e-3f ? to_ey / to_dist : 0.0f;
        float face_enemy = atan2f(uy, ux);
        float force_ratio = (float)me->alive_n / (float)(target->alive_n > 0 ? target->alive_n : 1);
        float my_spd = hypotf(me->vx, me->vy) / S;

        float crest_x = me->cx, crest_y = me->cy, crest_z = 0.0f;
        find_local_crest(w, me->cx, me->cy, S, &crest_x, &crest_y, &crest_z);
        float my_z = 0.0f;
        if (world_terrain_enabled(w)) world_sample_terrain(w, me->cx, me->cy, &my_z, NULL, NULL);

        AiPlay plays[8];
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
                plays[np].order = make_ai_order(faction, me->id, vec2(en_kx, en_ky), kface,
                                                FORM_WEDGE, 0.0f, 0, DRILL_PUSH, 0.0f);
                np++;
            }

            /* Play 1: King Rescue Intercept (protect threatened King!) */
            if (king_threat >= 0 && d_king_threat < 24.0f && !king_rescuer_assigned &&
                hypotf(me->cx - my_kx, me->cy - my_ky) / S < 32.0f) {
                const MobIntel *kt = &info[king_threat];
                float ix = 0.55f * kt->cx + 0.45f * my_kx;
                float iy = 0.55f * kt->cy + 0.45f * my_ky;
                float kface = atan2f(kt->cy - iy, kt->cx - ix);
                int kshape = (kt->unit_type == UNIT_CAVALRY && hypotf(me->cx - kt->cx, me->cy - kt->cy) / S < 13.0f)
                             ? FORM_SQUARE : FORM_LINE;
                int kdrill = (kshape == FORM_SQUARE) ? DRILL_BRACE : DRILL_PUSH;
                king_rescue_play = np;
                plays[np].score = (98.0f + (24.0f - d_king_threat) * 3.0f) * w_def;
                plays[np].flex_m = 0.0f;
                plays[np].order = make_ai_order(faction, me->id, vec2(ix, iy), kface,
                                                kshape, 12.0f, 4, kdrill, 0.0f);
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
            plays[np].order = make_ai_order(faction, me->id, vec2(me->cx, me->cy), face_enemy,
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
                if (alen < 1e-3f) { ax = (faction == 1 ? 1.0f : -1.0f); ay = 0.0f; alen = 1.0f; }
                ax /= alen; ay /= alen;
                /* Pick whichever flank side is closer to us */
                float px = -ay, py = ax;
                float side = ((me->cx - ft->cx) * px + (me->cy - ft->cy) * py >= 0.0f) ? 1.0f : -1.0f;
                Vec2 fl_pt = vec2(ft->cx + px * side * 7.5f * S + ax * 2.5f * S,
                                  ft->cy + py * side * 7.5f * S + ay * 2.5f * S);
                float fl_face = atan2f(ft->cy - fl_pt.y, ft->cx - fl_pt.x);
                plays[np].score = (74.0f + (best_fd < 22.0f ? 14.0f : 0.0f)) * w_tac;
                plays[np].flex_m = 0.0f;
                plays[np].order = make_ai_order(faction, me->id, fl_pt, fl_face,
                                                FORM_LINE, 11.0f, 3, DRILL_PUSH, 0.0f);
                np++;
            }

            /* Play 4: Disciplined Counter-Line (BRACE/ELASTIC vs PUSH, ROTATE vs sustained lines) */
            float adv_m = fminf(6.8f, fmaxf(0.8f, d_any - 0.8f));
            int take_crest = (crest_z > my_z + 0.35f && d_any < 11.0f);
            Vec2 y_pt = take_crest ? vec2(crest_x, crest_y)
                                   : vec2(me->cx + ux * adv_m * S, me->cy + uy * adv_m * S);
            int enemy_pushing = (e_inf >= 0 && d_inf < 15.0f && info[e_inf].doctrine == DRILL_PUSH);
            int def_drill;
            if (enemy_pushing) {
                def_drill = (style == GEN_DEFENSIVE || d_inf < 7.0f) ? DRILL_BRACE : DRILL_ELASTIC_HOLD;
            } else {
                int use_rotate = (force_ratio >= 0.85f && me->avg_stamina < 0.88f) || (style == GEN_TACTICIAN);
                def_drill = use_rotate ? DRILL_ROTATE_RANKS : DRILL_ELASTIC_HOLD;
            }
            float yield_score = (58.0f + (force_ratio < 0.98f ? 18.0f : 4.0f) +
                                 (enemy_pushing ? 8.0f : 0.0f) +
                                 (take_crest ? 12.0f : 0.0f) +
                                 (me->avg_stamina < 0.72f ? 14.0f : 0.0f)) * w_def;
            plays[np].score = yield_score;
            plays[np].flex_m = (def_drill == DRILL_ELASTIC_HOLD) ? 5.0f : 0.0f;
            plays[np].order = make_ai_order(faction, me->id, y_pt, face_enemy,
                                            FORM_LINE, 12.0f, 4, def_drill, 0.0f);
            np++;

            /* Play 5: Aggressive Shock Push (breakthrough when outnumbering or Aggressive general) */
            float push_m = fminf(8.5f, fmaxf(1.5f, d_any - 0.5f));
            Vec2 push_pt = vec2(me->cx + ux * push_m * S, me->cy + uy * push_m * S);
            float push_score = (56.0f + (force_ratio > 1.05f ? 22.0f : -4.0f) +
                                (me->avg_stamina > 0.60f ? 10.0f : -12.0f)) * w_agg;
            plays[np].score = push_score;
            plays[np].flex_m = 0.0f;
            plays[np].order = make_ai_order(faction, me->id, push_pt, face_enemy,
                                            FORM_LINE, 11.5f, 4, DRILL_PUSH, 0.0f);
            np++;

            /* Play 6: Testudo Shield Circle Last-Stand (only when actively surrounded at close range) */
            float ring_score = 10.0f;
            if (nearby_enemies >= 2 && d_any < 6.5f && force_ratio < 0.70f) {
                ring_score = (66.0f + (nearby_enemies >= 3 ? 14.0f : 0.0f)) * w_def;
            }
            plays[np].score = ring_score;
            plays[np].flex_m = 0.0f;
            plays[np].order = make_ai_order(faction, me->id, vec2(me->cx, me->cy), face_enemy,
                                            FORM_RING, 0.0f, 3, DRILL_BRACE, 0.0f);
            np++;
        } else if (me->unit_type == UNIT_CAVALRY) {
            /* Play 0 (opportunistic): Spotted Enemy King Capture Charge */
            if (en_king_spotted) {
                float kface = atan2f(en_ky - me->cy, en_kx - me->cx);
                king_cap_play = np;
                plays[np].score = (94.0f + (16.0f - d_en_king) * 2.5f) * w_agg;
                plays[np].flex_m = 0.0f;
                plays[np].order = make_ai_order(faction, me->id, vec2(en_kx, en_ky), kface,
                                                FORM_WEDGE, 0.0f, 0, DRILL_PUSH, 0.0f);
                np++;
            }

            /* Play 1: King Rescue Counter-Charge */
            if (king_threat >= 0 && d_king_threat < 22.0f && !king_rescuer_assigned) {
                const MobIntel *kt = &info[king_threat];
                float kface = atan2f(kt->cy - me->cy, kt->cx - me->cx);
                king_rescue_play = np;
                plays[np].score = (96.0f + (22.0f - d_king_threat) * 3.0f) * w_def;
                plays[np].flex_m = 0.0f;
                plays[np].order = make_ai_order(faction, me->id, vec2(kt->cx, kt->cy), kface,
                                                FORM_WEDGE, 0.0f, 0, DRILL_PUSH, 0.0f);
                np++;
            }

            /* Play 2: Cycle-Charge Disengage if stalled in static frontal melee against infantry */
            if (e_inf >= 0 && d_inf < 5.5f && my_spd < 1.35f) {
                Vec2 pull_pt = vec2(me->cx - ux * 12.0f * S, me->cy - uy * 12.0f * S);
                plays[np].score = (78.0f + (info[e_inf].shape == FORM_SQUARE ? 28.0f : 0.0f)) * w_tac;
                plays[np].flex_m = 0.0f;
                plays[np].order = make_ai_order(faction, me->id, pull_pt, face_enemy,
                                                FORM_WEDGE, 0.0f, 0, DRILL_NONE, 0.0f);
                np++;
            }

            /* Play 3: Archer / Rear / Exposed-King Hunter Wedge (strictly avoids Squares & Braced fronts) */
            int best_tgt = -1;
            float best_val = -1e9f;
            for (int j = 0; j < slots; ++j) {
                const MobIntel *en = &info[j];
                if (!en->alive || en->faction != enemy_fac || en->alive_n <= 2) continue;
                float dj = hypotf(en->cx - me->cx, en->cy - me->cy) / S;
                float val = 50.0f - dj * 0.8f;
                if (en->unit_type == UNIT_ARCHER) val += 34.0f;
                if (en->shape == FORM_SKIRMISH)   val += 22.0f;
                if (pinned_by[j] >= 0)            val += 24.0f; /* rear hammer strike! */
                if (en->shape == FORM_SQUARE)     val -= 75.0f; /* never charge a Square! */
                if (en->doctrine == DRILL_BRACE)  val -= 45.0f;
                if (val > best_val) { best_val = val; best_tgt = j; }
            }
            if (best_tgt >= 0) {
                const MobIntel *bt = &info[best_tgt];
                float fdx = bt->cx - me->cx;
                float fdy = bt->cy - me->cy;
                float fd = hypotf(fdx, fdy);
                float fux = fd > 1e-3f ? fdx / fd : ux;
                float fuy = fd > 1e-3f ? fdy / fd : uy;
                float off = (bt->unit_type == UNIT_INFANTRY) ? (3.0f * S) : 0.0f;
                float delay = (style == GEN_TACTICIAN && world_randf(w) < 0.35f) ? 1.5f : 0.0f;
                plays[np].score = (48.0f + fmaxf(-25.0f, best_val * 0.55f)) * w_tac;
                plays[np].flex_m = 0.0f;
                plays[np].order = make_ai_order(faction, me->id, vec2(bt->cx + fux * off, bt->cy + fuy * off),
                                                atan2f(fuy, fux), FORM_WEDGE, 0.0f, 0, DRILL_PUSH, delay);
                np++;
            }

            /* Play 4: Wide Flank Arc toward enemy rear / King (bypasses Squares/Braced lines) */
            float side = (me->cy < 300.0f) ? -1.0f : 1.0f;
            float fwd = (faction == 1) ? 1.0f : -1.0f;
            Vec2 swing_pt = vec2(me->cx + fwd * 11.0f * S, clampf_val(me->cy + side * 8.0f * S, 70.0f, 530.0f));
            if (has_en_king && hypotf(me->cx - en_kx, me->cy - en_ky) / S < 32.0f) {
                swing_pt = vec2(en_kx, en_ky);
            }
            float swing_score = (46.0f + (target->shape == FORM_SQUARE ? 40.0f : 0.0f) +
                                 (target->doctrine == DRILL_BRACE ? 26.0f : 0.0f)) * w_tac;
            plays[np].score = swing_score;
            plays[np].flex_m = 0.0f;
            plays[np].order = make_ai_order(faction, me->id, swing_pt,
                                            atan2f(swing_pt.y - me->cy, swing_pt.x - me->cx),
                                            FORM_WEDGE, 0.0f, 0, DRILL_NONE, 0.0f);
            np++;

            /* Play 5: Direct Heavy Wedge Charge (Aggressive style) */
            float chg_pen = (target->shape == FORM_SQUARE) ? -70.0f :
                            (target->doctrine == DRILL_BRACE ? -40.0f : 14.0f);
            plays[np].score = (56.0f + chg_pen) * w_agg;
            plays[np].flex_m = 0.0f;
            plays[np].order = make_ai_order(faction, me->id, vec2(target->cx, target->cy),
                                            face_enemy, FORM_WEDGE, 0.0f, 0, DRILL_PUSH, 0.0f);
            np++;
        } else {
            /* UNIT_ARCHER */
            /* Play 1: Kite & Screen when enemy melee closes within 12.5 m (avoid backing into wall corner) */
            int near_edge = (me->cx < 85.0f || me->cx > (float)WIN_WIDTH - 85.0f ||
                             me->cy < 85.0f || me->cy > (float)WIN_HEIGHT - 85.0f);
            int urgent_kite = !near_edge && ((d_any < 12.5f) || (e_cav >= 0 && d_cav < 16.5f));
            float kite_score = urgent_kite ? (92.0f + fmaxf(0.0f, 14.0f - d_any) * 4.0f) : 14.0f;
            Vec2 back_pt = vec2(me->cx - ux * 7.5f * S, me->cy - uy * 7.5f * S);
            plays[np].score = kite_score;
            plays[np].flex_m = 0.0f;
            plays[np].order = make_ai_order(faction, me->id, back_pt, face_enemy,
                                            FORM_SKIRMISH, 12.0f, 2, DRILL_SKIRMISH, 0.0f);
            np++;

            /* Play 2: Hold High Ground firing line (prioritize enemy Squares & Cavalry) */
            int prio_t = (e_sq >= 0 && d_sq < 30.0f) ? e_sq :
                         ((e_cav >= 0 && d_cav < 30.0f) ? e_cav : e_any);
            float prio_face = atan2f(info[prio_t].cy - crest_y, info[prio_t].cx - crest_x);
            float hill_score = (60.0f + (crest_z > my_z + 0.20f ? 18.0f : 0.0f) +
                                (e_sq >= 0 && d_sq < 30.0f ? 16.0f : 0.0f)) * w_def;
            plays[np].score = hill_score;
            plays[np].flex_m = 0.0f;
            plays[np].order = make_ai_order(faction, me->id, vec2(crest_x, crest_y), prio_face,
                                            FORM_SKIRMISH, 12.0f, 2, DRILL_SKIRMISH, 0.0f);
            np++;

            /* Play 3: Advance into comfortable volley standoff (~19 m) */
            float move_m = (d_any > 21.0f) ? fminf(7.5f, d_any - 19.0f) : 0.0f;
            float adv_score = (d_any > 22.0f ? 82.0f : 28.0f) * w_agg;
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
            chosen.anchor = clamp_map(chosen.anchor.x + jx, chosen.anchor.y + jy);
        }
        mob_set_formation_flex(w, me->id, plays[best_p].flex_m);
        world_wego_queue_order(w, &chosen);
    }
}
