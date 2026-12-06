#include "portrait_draw.h"

#include <math.h>
#include <stddef.h>

typedef struct {
    uint8_t r, g, b;
} Rgb;

typedef struct {
    Rgb bg;
    Rgb frame;
    Rgb banner;
    Rgb banner_hi;
    Rgb armor_lit;
    Rgb armor_dark;
    Rgb accent;
    Rgb skin_lit;
    Rgb skin_dark;
    Rgb shadow;
    Rgb helm_lit;
    Rgb helm_dark;
    Rgb gold;
} PortraitPalette;

/* Exact palettes ported from plot_generals.py */
static const PortraitPalette PAL_BLUE = {
    .bg         = { 0x14, 0x1c, 0x26 },
    .frame      = { 0x3d, 0x5a, 0x80 },
    .banner     = { 0x25, 0x63, 0xeb },
    .banner_hi  = { 0x60, 0xa5, 0xfa },
    .armor_lit  = { 0x47, 0x55, 0x69 },
    .armor_dark = { 0x1e, 0x29, 0x3b },
    .accent     = { 0x94, 0xa3, 0xb8 },
    .skin_lit   = { 0xd6, 0xbf, 0xa3 },
    .skin_dark  = { 0xa6, 0x8a, 0x6d },
    .shadow     = { 0x11, 0x18, 0x27 },
    .helm_lit   = { 0x64, 0x74, 0x8b },
    .helm_dark  = { 0x33, 0x41, 0x55 },
    .gold       = { 0xca, 0x8a, 0x04 }
};

static const PortraitPalette PAL_RED = {
    .bg         = { 0x24, 0x13, 0x16 },
    .frame      = { 0x7f, 0x1d, 0x1d },
    .banner     = { 0xdc, 0x26, 0x26 },
    .banner_hi  = { 0xf8, 0x71, 0x71 },
    .armor_lit  = { 0x57, 0x53, 0x4e },
    .armor_dark = { 0x29, 0x25, 0x24 },
    .accent     = { 0xb9, 0x1c, 0x1c },
    .skin_lit   = { 0xd6, 0xb5, 0x9c },
    .skin_dark  = { 0x9e, 0x78, 0x5e },
    .shadow     = { 0x1c, 0x10, 0x10 },
    .helm_lit   = { 0x78, 0x71, 0x6c },
    .helm_dark  = { 0x44, 0x40, 0x3c },
    .gold       = { 0xd9, 0x77, 0x06 }
};

typedef struct {
    const PortraitDrawOps *ops;
    float fx, fy, fw, fh;
} PortraitFrame;

static void pf_poly(const PortraitFrame *f, const float *pts_xy, int n, Rgb col, float alpha) {
    if (!f->ops->fill_poly || n < 3 || n > 16) return;
    float xs[16], ys[16];
    for (int i = 0; i < n; ++i) {
        xs[i] = f->fx + pts_xy[i * 2] * f->fw;
        ys[i] = f->fy + (1.0f - pts_xy[i * 2 + 1]) * f->fh;
    }
    uint8_t a = (uint8_t)(fmaxf(0.0f, fminf(1.0f, alpha)) * 255.0f + 0.5f);
    f->ops->fill_poly(f->ops->ctx, xs, ys, n, col.r, col.g, col.b, a);
}

static void pf_rect(const PortraitFrame *f, float rx, float ry, float rw, float rh, Rgb col, float alpha) {
    if (!f->ops->fill_rect) return;
    float sx = f->fx + rx * f->fw;
    float sy = f->fy + (1.0f - (ry + rh)) * f->fh;
    float sw = rw * f->fw;
    float sh = rh * f->fh;
    uint8_t a = (uint8_t)(fmaxf(0.0f, fminf(1.0f, alpha)) * 255.0f + 0.5f);
    f->ops->fill_rect(f->ops->ctx, sx, sy, sw, sh, col.r, col.g, col.b, a);
}

static void pf_stroke_rect(const PortraitFrame *f, float rx, float ry, float rw, float rh,
                           float thick, Rgb col, float alpha) {
    if (!f->ops->stroke_rect) return;
    float sx = f->fx + rx * f->fw;
    float sy = f->fy + (1.0f - (ry + rh)) * f->fh;
    float sw = rw * f->fw;
    float sh = rh * f->fh;
    uint8_t a = (uint8_t)(fmaxf(0.0f, fminf(1.0f, alpha)) * 255.0f + 0.5f);
    f->ops->stroke_rect(f->ops->ctx, sx, sy, sw, sh, thick, col.r, col.g, col.b, a);
}

static void pf_circle(const PortraitFrame *f, float cx, float cy, float cr, Rgb col, float alpha) {
    if (!f->ops->fill_circle) return;
    float sx = f->fx + cx * f->fw;
    float sy = f->fy + (1.0f - cy) * f->fh;
    float srad = cr * (f->fw < f->fh ? f->fw : f->fh);
    uint8_t a = (uint8_t)(fmaxf(0.0f, fminf(1.0f, alpha)) * 255.0f + 0.5f);
    f->ops->fill_circle(f->ops->ctx, sx, sy, srad, col.r, col.g, col.b, a);
}

PortraitArchetype portrait_archetype_for_style(GeneralStyle style, uint8_t faction) {
    switch (style) {
        case GEN_TACTICIAN:  return PORTRAIT_ARCH_STRATEGIST;
        case GEN_AGGRESSIVE: return PORTRAIT_ARCH_WARLORD;
        case GEN_DEFENSIVE:  return PORTRAIT_ARCH_BASTION;
        case GEN_CHAMPION:   return (faction == 1) ? PORTRAIT_ARCH_STRATEGIST : PORTRAIT_ARCH_WARLORD;
        default:             return (faction == 1) ? PORTRAIT_ARCH_STRATEGIST : PORTRAIT_ARCH_WARLORD;
    }
}

PortraitMood portrait_eval_mood(const World *world, uint8_t faction,
                                PortraitMoodTracker *tracker, float dt) {
    if (!world || (faction != 1 && faction != 2)) return PORTRAIT_MOOD_NEUTRAL;
    uint8_t enemy = (faction == 1) ? 2 : 1;

    int my_act = 0, my_rt = 0, my_dead = 0;
    int en_act = 0, en_rt = 0, en_dead = 0;
    world_faction_stats(world, faction, &my_act, &my_rt, &my_dead);
    world_faction_stats(world, enemy,   &en_act, &en_rt, &en_dead);

    int my_tot = my_act + my_rt + my_dead;
    int en_tot = en_act + en_rt + en_dead;
    int my_live = my_act + my_rt;
    int en_live = en_act + en_rt;

    float my_dead_frac = my_tot > 0 ? (float)my_dead / (float)my_tot : 0.0f;
    float en_dead_frac = en_tot > 0 ? (float)en_dead / (float)en_tot : 0.0f;
    float my_rt_frac   = my_live > 0 ? (float)my_rt / (float)my_live : 0.0f;
    float en_rt_frac   = en_live > 0 ? (float)en_rt / (float)en_live : 0.0f;

    int my_k_iso = world_king_isolated(world, faction);
    int my_k_pin = world_king_pinned(world, faction);
    int my_k_cap = world_king_captured(world, faction);
    float my_k_prog = world_king_capture(world, faction);

    int en_k_iso = world_king_isolated(world, enemy);
    int en_k_cap = world_king_captured(world, enemy);
    float en_k_prog = world_king_capture(world, enemy);

    int outcome = OUTCOME_ONGOING;
    int winner = world_battle_winner(world, 0, &outcome);

    if (tracker) {
        if (dt > 0.0f) {
            tracker->pulse_phase += dt * 4.5f;
            if (tracker->pulse_phase > 6.2831853f) tracker->pulse_phase -= 6.2831853f;
            tracker->triumph_timer = fmaxf(0.0f, tracker->triumph_timer - dt);
            tracker->alarmed_timer = fmaxf(0.0f, tracker->alarmed_timer - dt);
        }
        if (!tracker->initialized || my_dead < tracker->prev_my_dead || en_dead < tracker->prev_enemy_dead) {
            tracker->initialized = 1;
            tracker->prev_my_dead = my_dead;
            tracker->prev_enemy_dead = en_dead;
            tracker->prev_my_routing = my_rt;
            tracker->prev_enemy_routing = en_rt;
            tracker->triumph_timer = 0.0f;
            tracker->alarmed_timer = 0.0f;
        } else {
            int d_en_rt = en_rt - tracker->prev_enemy_routing;
            int d_my_rt = my_rt - tracker->prev_my_routing;
            int d_en_dead = en_dead - tracker->prev_enemy_dead;
            int d_my_dead = my_dead - tracker->prev_my_dead;
            /* Trigger ~4s TRIUMPH on enemy rout wave or decisive charge kills */
            if (d_en_rt >= 12 || d_en_dead >= 14) {
                tracker->triumph_timer = 4.2f;
            }
            /* Trigger ~3.5s ALARMED on sudden friendly rout or heavy casualty spike */
            if (d_my_rt >= 12 || d_my_dead >= 14) {
                tracker->alarmed_timer = 3.5f;
            }
            tracker->prev_my_dead = my_dead;
            tracker->prev_enemy_dead = en_dead;
            tracker->prev_my_routing = my_rt;
            tracker->prev_enemy_routing = en_rt;
        }
    }

    /* 1. ALARMED conditions: king danger, defeat, friendly rout, or heavy friendly casualties */
    if (winner == (int)enemy || my_k_cap || my_k_iso || my_k_pin > 0 || my_k_prog > 0.15f) {
        return PORTRAIT_MOOD_ALARMED;
    }
    if (my_rt >= 18 || my_rt_frac >= 0.14f) {
        return PORTRAIT_MOOD_ALARMED;
    }
    if (my_dead_frac >= 0.35f && my_dead_frac > en_dead_frac + 0.06f) {
        return PORTRAIT_MOOD_ALARMED;
    }
    if (my_tot > 0 && en_tot > 0 && my_dead_frac >= 0.55f && my_act < en_act) {
        return PORTRAIT_MOOD_ALARMED;
    }
    if (tracker && tracker->alarmed_timer > 0.0f && my_dead_frac >= en_dead_frac) {
        return PORTRAIT_MOOD_ALARMED;
    }

    /* 2. TRIUMPH conditions: victory, enemy king endangered, enemy routs, or big momentum lead */
    if (winner == (int)faction || en_k_cap || en_k_iso || en_k_prog > 0.15f) {
        return PORTRAIT_MOOD_TRIUMPH;
    }
    if (en_rt >= 18 || en_rt_frac >= 0.14f) {
        return PORTRAIT_MOOD_TRIUMPH;
    }
    if (en_dead_frac >= 0.18f && en_dead_frac > my_dead_frac + 0.08f) {
        return PORTRAIT_MOOD_TRIUMPH;
    }
    if (tracker && tracker->triumph_timer > 0.0f) {
        return PORTRAIT_MOOD_TRIUMPH;
    }

    return PORTRAIT_MOOD_NEUTRAL;
}

void portrait_draw_general(const PortraitDrawOps *ops,
                           float frame_x, float frame_y, float frame_w, float frame_h,
                           uint8_t faction, PortraitArchetype archetype,
                           PortraitMood mood, float pulse_t) {
    if (!ops || frame_w < 8.0f || frame_h < 8.0f) return;
    const PortraitPalette *p = (faction == 2) ? &PAL_RED : &PAL_BLUE;
    PortraitFrame f = { ops, frame_x, frame_y, frame_w, frame_h };

    /* 1. HUD Background (zorder=0) */
    pf_rect(&f, 0.0f, 0.0f, 1.0f, 1.0f, p->bg, 1.0f);

    /* 2. Heraldic Diagonal War-Banner (zorder=1) */
    Rgb banner_col = (mood == PORTRAIT_MOOD_TRIUMPH) ? p->banner_hi : p->banner;
    const float banner_pts[] = { 0.06f, 0.28f, 0.94f, 0.78f, 0.94f, 0.52f, 0.06f, 0.06f };
    const float banner_tri[] = { 0.06f, 0.06f, 0.45f, 0.06f, 0.06f, 0.28f };
    pf_poly(&f, banner_pts, 4, banner_col, 0.85f);
    pf_poly(&f, banner_tri, 3, p->armor_dark, 0.50f);

    /* 3. Ancient Armor Shoulders & High Collar (zorder=2..4) */
    const float torso_pts[]  = { 0.12f, 0.04f, 0.88f, 0.04f, 0.78f, 0.30f, 0.22f, 0.30f };
    const float chest_lit[]  = { 0.16f, 0.04f, 0.50f, 0.04f, 0.50f, 0.30f, 0.24f, 0.30f };
    const float pauld_l[]    = { 0.08f, 0.14f, 0.33f, 0.32f, 0.26f, 0.08f };
    const float pauld_r[]    = { 0.92f, 0.14f, 0.67f, 0.32f, 0.74f, 0.08f };
    pf_poly(&f, torso_pts, 4, p->armor_dark, 1.0f);
    pf_poly(&f, chest_lit, 4, p->armor_lit, 1.0f);
    pf_poly(&f, pauld_l, 3, p->armor_lit, 1.0f);
    pf_poly(&f, pauld_r, 3, p->armor_dark, 1.0f);

    if (archetype == PORTRAIT_ARCH_WARLORD) {
        /* Aggressive spiked pauldron trim */
        const float spike_l[] = { 0.06f, 0.18f, 0.24f, 0.33f, 0.14f, 0.28f };
        const float spike_r[] = { 0.94f, 0.18f, 0.76f, 0.33f, 0.86f, 0.28f };
        pf_poly(&f, spike_l, 3, p->accent, 1.0f);
        pf_poly(&f, spike_r, 3, p->accent, 1.0f);
    } else if (archetype == PORTRAIT_ARCH_BASTION) {
        /* Heavy reinforced bastion shoulder plates */
        const float bpl_l[] = { 0.07f, 0.17f, 0.30f, 0.34f, 0.34f, 0.26f, 0.13f, 0.12f };
        const float bpl_r[] = { 0.93f, 0.17f, 0.70f, 0.34f, 0.66f, 0.26f, 0.87f, 0.12f };
        pf_poly(&f, bpl_l, 4, p->helm_lit, 1.0f);
        pf_poly(&f, bpl_r, 4, p->helm_dark, 1.0f);
    }

    /* High ancient crossed collar / gorget (zorder=4) */
    if (archetype == PORTRAIT_ARCH_BASTION) {
        const float gorget_out[] = { 0.28f, 0.20f, 0.72f, 0.20f, 0.66f, 0.39f, 0.34f, 0.39f };
        const float gorget_lit[] = { 0.32f, 0.22f, 0.50f, 0.22f, 0.50f, 0.37f, 0.36f, 0.37f };
        const float gorget_rim[] = { 0.34f, 0.365f, 0.66f, 0.365f, 0.65f, 0.395f, 0.35f, 0.395f };
        pf_poly(&f, gorget_out, 4, p->helm_dark, 1.0f);
        pf_poly(&f, gorget_lit, 4, p->helm_lit, 1.0f);
        pf_poly(&f, gorget_rim, 4, p->gold, 1.0f);
    } else {
        const float collar_out[] = { 0.31f, 0.22f, 0.69f, 0.22f, 0.63f, 0.37f, 0.37f, 0.37f };
        const float collar_lit[] = { 0.35f, 0.24f, 0.50f, 0.24f, 0.50f, 0.36f, 0.39f, 0.36f };
        pf_poly(&f, collar_out, 4, p->accent, 1.0f);
        pf_poly(&f, collar_lit, 4, p->armor_lit, 1.0f);
    }
    const float neck_pts[] = { 0.42f, 0.33f, 0.58f, 0.33f, 0.56f, 0.43f, 0.44f, 0.43f };
    pf_poly(&f, neck_pts, 4, p->shadow, 1.0f);

    /* 4. Faceted Face split at x=0.50 (zorder=5..7) */
    const float face_l[]  = { 0.36f, 0.66f, 0.50f, 0.68f, 0.50f, 0.38f, 0.41f, 0.42f, 0.36f, 0.54f };
    const float face_r[]  = { 0.50f, 0.68f, 0.64f, 0.66f, 0.64f, 0.54f, 0.59f, 0.42f, 0.50f, 0.38f };
    const float cheek_s[] = { 0.52f, 0.54f, 0.64f, 0.55f, 0.59f, 0.43f };
    pf_poly(&f, face_l, 5, p->skin_lit, 1.0f);
    pf_poly(&f, face_r, 5, p->skin_dark, 1.0f);
    pf_poly(&f, cheek_s, 3, p->shadow, 0.22f);

    /* Nose bridge + underside shadow triangle + eye slits + chin-guard (zorder=6) */
    const float nose_br[] = { 0.49f, 0.60f, 0.51f, 0.60f, 0.518f, 0.50f, 0.482f, 0.50f };
    const float nose_sh[] = { 0.482f, 0.50f, 0.518f, 0.50f, 0.50f, 0.482f };
    const float eye_l[]   = { 0.39f, 0.585f, 0.47f, 0.578f, 0.46f, 0.562f, 0.40f, 0.566f };
    const float eye_r[]   = { 0.53f, 0.578f, 0.61f, 0.585f, 0.60f, 0.566f, 0.54f, 0.562f };
    const float beard[]   = { 0.44f, 0.41f, 0.56f, 0.41f, 0.52f, 0.35f, 0.48f, 0.35f };
    pf_poly(&f, nose_br, 4, p->skin_lit, 1.0f);
    pf_poly(&f, nose_sh, 3, p->shadow, 0.55f);
    pf_poly(&f, eye_l, 4, p->shadow, 1.0f);
    pf_poly(&f, eye_r, 4, p->shadow, 1.0f);
    pf_poly(&f, beard, 4, p->shadow, 1.0f);

    /* Parametric Brows & Mouth driven by battlefield mood (zorder=7) */
    float brow_in_y = 0.598f, brow_out_y = 0.610f;
    float mouth_pts[8] = { 0.455f, 0.452f, 0.545f, 0.452f, 0.538f, 0.443f, 0.462f, 0.443f };
    if (mood == PORTRAIT_MOOD_TRIUMPH) {
        brow_in_y = 0.586f; brow_out_y = 0.622f;
        mouth_pts[0] = 0.450f; mouth_pts[1] = 0.454f;
        mouth_pts[2] = 0.550f; mouth_pts[3] = 0.454f;
        mouth_pts[4] = 0.542f; mouth_pts[5] = 0.442f;
        mouth_pts[6] = 0.458f; mouth_pts[7] = 0.442f;
    } else if (mood == PORTRAIT_MOOD_ALARMED) {
        brow_in_y = 0.614f; brow_out_y = 0.594f;
        mouth_pts[0] = 0.460f; mouth_pts[1] = 0.456f;
        mouth_pts[2] = 0.540f; mouth_pts[3] = 0.456f;
        mouth_pts[4] = 0.535f; mouth_pts[5] = 0.438f;
        mouth_pts[6] = 0.465f; mouth_pts[7] = 0.438f;
    }
    const float brow_l[] = {
        0.38f, brow_out_y, 0.48f, brow_in_y,
        0.48f, brow_in_y - 0.014f, 0.38f, brow_out_y - 0.014f
    };
    const float brow_r[] = {
        0.52f, brow_in_y, 0.62f, brow_out_y,
        0.62f, brow_out_y - 0.014f, 0.52f, brow_in_y - 0.014f
    };
    pf_poly(&f, brow_l, 4, p->shadow, 1.0f);
    pf_poly(&f, brow_r, 4, p->shadow, 1.0f);
    pf_poly(&f, mouth_pts, 4, p->shadow, 1.0f);

    /* 5. Ancient Headgear (zorder=7..9, plus rivets at zorder=10) */
    if (archetype == PORTRAIT_ARCH_STRATEGIST) {
        /* Side lamellar ear-guards (zorder=7) */
        const float ear_l[] = { 0.31f, 0.66f, 0.36f, 0.66f, 0.36f, 0.47f, 0.31f, 0.49f };
        const float ear_r[] = { 0.64f, 0.66f, 0.69f, 0.66f, 0.69f, 0.49f, 0.64f, 0.47f };
        pf_poly(&f, ear_l, 4, p->helm_lit, 1.0f);
        pf_poly(&f, ear_r, 4, p->helm_dark, 1.0f);

        /* Warring States Strategist Cap (Guan) + Bronze Brow-Band (zorder=8) */
        const float band[]  = { 0.34f, 0.64f, 0.66f, 0.64f, 0.65f, 0.70f, 0.35f, 0.70f };
        const float cap_l[] = { 0.36f, 0.70f, 0.50f, 0.70f, 0.50f, 0.82f, 0.41f, 0.82f };
        const float cap_r[] = { 0.50f, 0.70f, 0.64f, 0.70f, 0.59f, 0.82f, 0.50f, 0.82f };
        const float knot[]  = { 0.45f, 0.82f, 0.55f, 0.82f, 0.54f, 0.90f, 0.46f, 0.90f };
        pf_poly(&f, band,  4, p->gold, 1.0f);
        pf_poly(&f, cap_l, 4, p->helm_lit, 1.0f);
        pf_poly(&f, cap_r, 4, p->helm_dark, 1.0f);
        pf_poly(&f, knot,  4, p->helm_dark, 1.0f);

        /* Horizontal gold hairpin bar (zorder=9) */
        pf_rect(&f, 0.37f, 0.852f, 0.26f, 0.015f, p->gold, 1.0f);
    } else if (archetype == PORTRAIT_ARCH_BASTION) {
        /* Defensive Bastion: Side cheek straps (zorder=7) */
        const float strap_l[] = { 0.32f, 0.67f, 0.37f, 0.67f, 0.39f, 0.45f, 0.33f, 0.48f };
        const float strap_r[] = { 0.68f, 0.67f, 0.63f, 0.67f, 0.61f, 0.45f, 0.67f, 0.48f };
        pf_poly(&f, strap_l, 4, p->helm_lit, 1.0f);
        pf_poly(&f, strap_r, 4, p->helm_dark, 1.0f);

        /* Broad flat-brimmed bastion iron helm (zorder=8..9) */
        const float dome_l[] = { 0.33f, 0.70f, 0.50f, 0.70f, 0.50f, 0.85f, 0.39f, 0.83f };
        const float dome_r[] = { 0.50f, 0.70f, 0.67f, 0.70f, 0.61f, 0.83f, 0.50f, 0.85f };
        const float ridge[]  = { 0.485f, 0.70f, 0.515f, 0.70f, 0.510f, 0.875f, 0.490f, 0.875f };
        const float brim[]   = { 0.23f, 0.665f, 0.77f, 0.665f, 0.73f, 0.715f, 0.27f, 0.715f };
        const float btrim[]  = { 0.26f, 0.655f, 0.74f, 0.655f, 0.74f, 0.672f, 0.26f, 0.672f };
        pf_poly(&f, dome_l, 4, p->helm_lit, 1.0f);
        pf_poly(&f, dome_r, 4, p->helm_dark, 1.0f);
        pf_poly(&f, ridge,  4, p->gold, 1.0f);
        pf_poly(&f, brim,   4, p->helm_dark, 1.0f);
        pf_poly(&f, btrim,  4, p->gold, 1.0f);
    } else {
        /* Warlord: Tall triangular crest + swept plume (zorder=7) */
        const float crest[] = { 0.46f, 0.84f, 0.54f, 0.84f, 0.57f, 0.95f, 0.44f, 0.92f };
        const float plume[] = { 0.54f, 0.84f, 0.67f, 0.87f, 0.57f, 0.95f };
        pf_poly(&f, crest, 4, p->accent, 1.0f);
        pf_poly(&f, plume, 3, p->banner, 1.0f);

        /* Helm dome + angular cheek-guards (zorder=8) */
        const float helm_l[]  = { 0.35f, 0.71f, 0.50f, 0.71f, 0.50f, 0.84f, 0.41f, 0.84f };
        const float helm_r[]  = { 0.50f, 0.71f, 0.65f, 0.71f, 0.59f, 0.84f, 0.50f, 0.84f };
        const float cheek_l[] = { 0.32f, 0.67f, 0.38f, 0.65f, 0.41f, 0.43f, 0.33f, 0.47f };
        const float cheek_r[] = { 0.68f, 0.67f, 0.62f, 0.65f, 0.59f, 0.43f, 0.67f, 0.47f };
        pf_poly(&f, helm_l,  4, p->helm_lit, 1.0f);
        pf_poly(&f, helm_r,  4, p->helm_dark, 1.0f);
        pf_poly(&f, cheek_l, 4, p->helm_lit, 1.0f);
        pf_poly(&f, cheek_r, 4, p->helm_dark, 1.0f);

        /* Heavy V-brow brim (decomposed cleanly into 2 convex quads) + nasal guard (zorder=9) */
        const float vbrim_l[] = { 0.32f, 0.67f, 0.50f, 0.62f, 0.50f, 0.68f, 0.34f, 0.72f };
        const float vbrim_r[] = { 0.50f, 0.62f, 0.68f, 0.67f, 0.66f, 0.72f, 0.50f, 0.68f };
        const float nasal[]   = { 0.482f, 0.64f, 0.518f, 0.64f, 0.50f, 0.525f };
        pf_poly(&f, vbrim_l, 4, p->gold, 1.0f);
        pf_poly(&f, vbrim_r, 4, p->gold, 1.0f);
        pf_poly(&f, nasal,   3, p->gold, 1.0f);
    }

    /* 6. Alarmed State: Dramatic Half-Face Shadow Cut (zorder=9) */
    if (mood == PORTRAIT_MOOD_ALARMED) {
        const float shadow_cut[] = { 0.50f, 0.03f, 0.97f, 0.03f, 0.97f, 0.97f, 0.50f, 0.97f };
        Rgb black = { 0, 0, 0 };
        pf_poly(&f, shadow_cut, 4, black, 0.32f);
    }

    /* Decorative rivets at zorder=10 (matching plot_generals.py) */
    if (archetype == PORTRAIT_ARCH_WARLORD) {
        pf_circle(&f, 0.36f, 0.69f, 0.012f, p->gold, 1.0f);
        pf_circle(&f, 0.64f, 0.69f, 0.012f, p->gold, 1.0f);
    } else if (archetype == PORTRAIT_ARCH_BASTION) {
        pf_circle(&f, 0.32f, 0.69f, 0.012f, p->gold, 1.0f);
        pf_circle(&f, 0.68f, 0.69f, 0.012f, p->gold, 1.0f);
    }

    /* 7. HUD Frame Border (zorder=10) */
    Rgb frame_col = p->frame;
    float frame_alpha = 1.0f;
    if (mood == PORTRAIT_MOOD_TRIUMPH) {
        frame_col = p->banner_hi;
    } else if (mood == PORTRAIT_MOOD_ALARMED) {
        float pulse = 0.5f + 0.5f * sinf(pulse_t);
        frame_col.r = (uint8_t)(216.0f + 39.0f * pulse);
        frame_col.g = (uint8_t)(54.0f + 26.0f * pulse);
        frame_col.b = (uint8_t)(54.0f + 26.0f * pulse);
    }
    float border_thick = fmaxf(2.0f, (frame_w < frame_h ? frame_w : frame_h) * 0.028f);
    pf_stroke_rect(&f, 0.03f, 0.03f, 0.94f, 0.94f, border_thick, frame_col, frame_alpha);
}
