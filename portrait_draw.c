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

static const PortraitPalette PAL_BLUE = {
    .bg         = { 0x10, 0x17, 0x22 },
    .frame      = { 0x4b, 0x6c, 0x94 },
    .banner     = { 0x27, 0x67, 0xc8 },
    .banner_hi  = { 0x6b, 0xb2, 0xf8 },
    .armor_lit  = { 0x5c, 0x6d, 0x82 },
    .armor_dark = { 0x22, 0x2d, 0x3f },
    .accent     = { 0x9c, 0xb0, 0xc6 },
    .skin_lit   = { 0xdc, 0xc3, 0xa5 },
    .skin_dark  = { 0x9e, 0x80, 0x63 },
    .shadow     = { 0x0e, 0x14, 0x1e },
    .helm_lit   = { 0x74, 0x86, 0x9c },
    .helm_dark  = { 0x33, 0x41, 0x55 },
    .gold       = { 0xd4, 0x9f, 0x42 }
};

static const PortraitPalette PAL_RED = {
    .bg         = { 0x1e, 0x10, 0x14 },
    .frame      = { 0x88, 0x28, 0x28 },
    .banner     = { 0xc8, 0x2e, 0x2c },
    .banner_hi  = { 0xf4, 0x76, 0x6c },
    .armor_lit  = { 0x64, 0x5b, 0x56 },
    .armor_dark = { 0x2a, 0x24, 0x23 },
    .accent     = { 0xb9, 0x28, 0x24 },
    .skin_lit   = { 0xd8, 0xb6, 0x9a },
    .skin_dark  = { 0x96, 0x70, 0x58 },
    .shadow     = { 0x18, 0x0e, 0x10 },
    .helm_lit   = { 0x7e, 0x73, 0x6d },
    .helm_dark  = { 0x3f, 0x39, 0x36 },
    .gold       = { 0xda, 0x96, 0x38 }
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

static inline Rgb rgb_mix(Rgb a, Rgb b, float t) {
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    return (Rgb){
        (uint8_t)((float)a.r + ((float)b.r - (float)a.r) * t),
        (uint8_t)((float)a.g + ((float)b.g - (float)a.g) * t),
        (uint8_t)((float)a.b + ((float)b.b - (float)a.b) * t)
    };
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
            if (d_en_rt >= 12 || d_en_dead >= 14) tracker->triumph_timer = 4.2f;
            if (d_my_rt >= 12 || d_my_dead >= 14) tracker->alarmed_timer = 3.5f;
            tracker->prev_my_dead = my_dead;
            tracker->prev_enemy_dead = en_dead;
            tracker->prev_my_routing = my_rt;
            tracker->prev_enemy_routing = en_rt;
        }
    }

    if (winner == (int)enemy || my_k_cap || my_k_iso || my_k_pin > 0 || my_k_prog > 0.15f) {
        return PORTRAIT_MOOD_ALARMED;
    }
    if (my_rt >= 18 || my_rt_frac >= 0.14f) return PORTRAIT_MOOD_ALARMED;
    if (my_dead_frac >= 0.35f && my_dead_frac > en_dead_frac + 0.06f) return PORTRAIT_MOOD_ALARMED;
    if (my_tot > 0 && en_tot > 0 && my_dead_frac >= 0.55f && my_act < en_act) return PORTRAIT_MOOD_ALARMED;
    if (tracker && tracker->alarmed_timer > 0.0f && my_dead_frac >= en_dead_frac) return PORTRAIT_MOOD_ALARMED;

    if (winner == (int)faction || en_k_cap || en_k_iso || en_k_prog > 0.15f) return PORTRAIT_MOOD_TRIUMPH;
    if (en_rt >= 18 || en_rt_frac >= 0.14f) return PORTRAIT_MOOD_TRIUMPH;
    if (en_dead_frac >= 0.18f && en_dead_frac > my_dead_frac + 0.08f) return PORTRAIT_MOOD_TRIUMPH;
    if (tracker && tracker->triumph_timer > 0.0f) return PORTRAIT_MOOD_TRIUMPH;

    return PORTRAIT_MOOD_NEUTRAL;
}

void portrait_draw_general(const PortraitDrawOps *ops,
                           float frame_x, float frame_y, float frame_w, float frame_h,
                           uint8_t faction, PortraitArchetype archetype,
                           PortraitMood mood, float pulse_t) {
    if (!ops || frame_w < 8.0f || frame_h < 8.0f) return;
    const PortraitPalette *p = (faction == 2) ? &PAL_RED : &PAL_BLUE;
    PortraitFrame f = { ops, frame_x, frame_y, frame_w, frame_h };

    Rgb deep_bg  = (faction == 2) ? (Rgb){18, 10, 13}  : (Rgb){10, 15, 24};
    Rgb mid_bg   = (faction == 2) ? (Rgb){48, 18, 22}  : (Rgb){20, 36, 58};
    Rgb rim_glow = (mood == PORTRAIT_MOOD_ALARMED) ? (Rgb){228, 62, 56}
                 : (mood == PORTRAIT_MOOD_TRIUMPH) ? (Rgb){248, 206, 98}
                 : (faction == 2 ? (Rgb){206, 74, 60} : (Rgb){78, 148, 236});
    Rgb gold_hi  = {248, 220, 138};
    Rgb gold_mid = {198, 154, 74};
    Rgb gold_dk  = {108, 78, 34};
    Rgb ink      = {12, 14, 18};
    Rgb ivory    = {246, 242, 232};

    /* 1. Layered Atmospheric Backdrop Gradient */
    pf_rect(&f, 0.0f, 0.0f, 1.0f, 1.0f, deep_bg, 1.0f);
    for (int band = 0; band < 7; ++band) {
        float y0 = (float)band / 7.0f;
        float h = 1.0f / 7.0f + 0.01f;
        float t = 1.0f - fabsf(y0 - 0.52f) * 1.45f;
        pf_rect(&f, 0.0f, y0, 1.0f, h, rgb_mix(deep_bg, mid_bg, t), 0.92f);
    }

    /* Atmospheric backlight halo behind head */
    pf_circle(&f, 0.50f, 0.58f, 0.44f, rim_glow, (mood == PORTRAIT_MOOD_TRIUMPH) ? 0.25f : 0.14f);
    pf_circle(&f, 0.48f, 0.60f, 0.28f, rim_glow, (mood == PORTRAIT_MOOD_TRIUMPH) ? 0.30f : 0.18f);

    /* Subtle diagonal heraldic silk war-banner ribbon */
    const float ban1[] = { 0.04f, 0.16f, 0.96f, 0.72f, 0.96f, 0.54f, 0.04f, 0.04f };
    const float ban2[] = { 0.04f, 0.21f, 0.96f, 0.77f, 0.96f, 0.73f, 0.04f, 0.17f };
    pf_poly(&f, ban1, 4, p->banner, 0.34f);
    pf_poly(&f, ban2, 4, gold_mid, 0.40f);

    /* 2. Flowing Cape & Broad Sculpted Armored Shoulders */
    const float cape_pts[] = { 0.04f, 0.04f, 0.12f, 0.34f, 0.34f, 0.42f, 0.66f, 0.42f, 0.88f, 0.34f, 0.96f, 0.04f };
    pf_poly(&f, cape_pts, 6, rgb_mix(p->banner, ink, 0.52f), 1.0f);

    const float chest_l[] = { 0.14f, 0.04f, 0.20f, 0.31f, 0.36f, 0.40f, 0.50f, 0.38f, 0.50f, 0.04f };
    const float chest_r[] = { 0.50f, 0.04f, 0.50f, 0.38f, 0.64f, 0.40f, 0.80f, 0.31f, 0.86f, 0.04f };
    pf_poly(&f, chest_l, 5, p->armor_lit, 1.0f);
    pf_poly(&f, chest_r, 5, p->armor_dark, 1.0f);

    /* Lamellar horizontal breastplate ribs */
    for (int rib = 0; rib < 3; ++rib) {
        float ry = 0.10f + (float)rib * 0.075f;
        pf_rect(&f, 0.26f, ry, 0.24f, 0.022f, rgb_mix(p->armor_lit, ivory, 0.18f), 0.72f);
        pf_rect(&f, 0.50f, ry, 0.24f, 0.022f, ink, 0.45f);
        pf_rect(&f, 0.26f, ry - 0.012f, 0.48f, 0.010f, ink, 0.55f);
    }

    /* Sculpted layered pauldrons with warm gold trim */
    const float paul_l[] = { 0.08f, 0.08f, 0.14f, 0.31f, 0.29f, 0.39f, 0.36f, 0.28f, 0.24f, 0.08f };
    const float paul_r[] = { 0.92f, 0.08f, 0.86f, 0.31f, 0.71f, 0.39f, 0.64f, 0.28f, 0.76f, 0.08f };
    pf_poly(&f, paul_l, 5, rgb_mix(p->armor_lit, ivory, 0.20f), 1.0f);
    pf_poly(&f, paul_r, 5, rgb_mix(p->armor_dark, ink, 0.25f), 1.0f);
    const float ptrim_l[] = { 0.13f, 0.28f, 0.29f, 0.38f, 0.31f, 0.34f, 0.15f, 0.24f };
    const float ptrim_r[] = { 0.87f, 0.28f, 0.71f, 0.38f, 0.69f, 0.34f, 0.85f, 0.24f };
    pf_poly(&f, ptrim_l, 4, gold_hi, 0.95f);
    pf_poly(&f, ptrim_r, 4, gold_dk, 0.90f);

    /* Center breastplate sash & gilded gorget clasp */
    const float gorget_pts[] = { 0.34f, 0.37f, 0.50f, 0.29f, 0.66f, 0.37f, 0.62f, 0.43f, 0.38f, 0.43f };
    pf_poly(&f, gorget_pts, 5, p->banner, 0.95f);
    const float clasp_pts[]  = { 0.44f, 0.35f, 0.50f, 0.39f, 0.56f, 0.35f, 0.50f, 0.30f };
    pf_poly(&f, clasp_pts, 4, gold_hi, 1.0f);

    /* 3. Neck & Chiseled Head (Chiaroscuro Lit Left / Shaded Right) */
    const float neck_pts[] = { 0.42f, 0.38f, 0.58f, 0.38f, 0.56f, 0.49f, 0.44f, 0.49f };
    pf_poly(&f, neck_pts, 4, p->skin_dark, 1.0f);
    const float neck_sh[] = { 0.43f, 0.44f, 0.57f, 0.44f, 0.56f, 0.49f, 0.44f, 0.49f };
    pf_poly(&f, neck_sh, 4, ink, 0.42f);

    /* Soft sculptural oval head with 3-tone chiaroscuro (lit left -> warm mid -> cool right shadow) */
    const float face_base[] = {
        0.50f, 0.405f, 0.415f, 0.440f, 0.362f, 0.530f, 0.352f, 0.655f,
        0.398f, 0.755f, 0.500f, 0.780f, 0.602f, 0.755f, 0.648f, 0.655f,
        0.638f, 0.530f, 0.585f, 0.440f
    };
    pf_poly(&f, face_base, 10, rgb_mix(p->skin_lit, p->skin_dark, 0.36f), 1.0f);

    /* Warm sunlit left plane */
    const float face_l[] = {
        0.50f, 0.410f, 0.42f, 0.442f, 0.365f, 0.530f, 0.356f, 0.655f,
        0.402f, 0.752f, 0.500f, 0.775f, 0.520f, 0.640f, 0.512f, 0.520f
    };
    pf_poly(&f, face_l, 8, p->skin_lit, 0.92f);

    /* Cool shadow plane on right cheek & temple */
    const float face_r[] = {
        0.525f, 0.415f, 0.585f, 0.442f, 0.638f, 0.530f, 0.646f, 0.655f,
        0.600f, 0.752f, 0.538f, 0.768f, 0.548f, 0.630f, 0.540f, 0.515f
    };
    pf_poly(&f, face_r, 8, p->skin_dark, 0.90f);

    /* Warm sunlit cheekbone highlight, brow ridge light & chin accent */
    const float cheek_hi[] = { 0.378f, 0.555f, 0.455f, 0.605f, 0.478f, 0.540f, 0.415f, 0.495f };
    pf_poly(&f, cheek_hi, 4, rgb_mix(p->skin_lit, ivory, 0.28f), 0.58f);
    const float chin_hi[] = { 0.468f, 0.442f, 0.516f, 0.442f, 0.502f, 0.416f, 0.478f, 0.418f };
    pf_poly(&f, chin_hi, 4, rgb_mix(p->skin_lit, ivory, 0.20f), 0.50f);
    const float jaw_sh[] = { 0.55f, 0.43f, 0.63f, 0.52f, 0.64f, 0.64f, 0.585f, 0.58f, 0.525f, 0.455f };
    pf_poly(&f, jaw_sh, 5, ink, 0.24f);

    /* Subtle eye-socket ambient shading (soft ellipses instead of hard rectangles) */
    pf_circle(&f, 0.432f, 0.596f, 0.036f, rgb_mix(p->skin_dark, ink, 0.35f), 0.32f);
    pf_circle(&f, 0.568f, 0.596f, 0.036f, rgb_mix(p->skin_dark, ink, 0.45f), 0.38f);

    /* Sculpted nose bridge & soft shadow underneath */
    const float nose_hi[] = { 0.490f, 0.628f, 0.503f, 0.628f, 0.502f, 0.532f, 0.486f, 0.536f };
    const float nose_sh[] = { 0.501f, 0.626f, 0.516f, 0.618f, 0.518f, 0.532f, 0.496f, 0.522f };
    const float nose_tip[] = { 0.484f, 0.526f, 0.516f, 0.526f, 0.502f, 0.516f };
    pf_poly(&f, nose_hi, 4, rgb_mix(p->skin_lit, ivory, 0.28f), 0.78f);
    pf_poly(&f, nose_sh, 4, rgb_mix(p->skin_dark, ink, 0.38f), 0.65f);
    pf_poly(&f, nose_tip, 3, rgb_mix(p->skin_dark, ink, 0.55f), 0.52f);

    /* 4. Archetype Headgear, Plumes & Cheek-Guards */
    if (archetype == PORTRAIT_ARCH_STRATEGIST) {
        const float hair_l[] = { 0.33f, 0.52f, 0.36f, 0.72f, 0.40f, 0.72f, 0.37f, 0.52f };
        const float hair_r[] = { 0.67f, 0.52f, 0.64f, 0.72f, 0.60f, 0.72f, 0.63f, 0.52f };
        pf_poly(&f, hair_l, 4, ink, 0.92f);
        pf_poly(&f, hair_r, 4, ink, 0.92f);
        const float rib_l[] = { 0.34f, 0.68f, 0.24f, 0.50f, 0.28f, 0.48f, 0.36f, 0.65f };
        const float rib_r[] = { 0.66f, 0.68f, 0.76f, 0.50f, 0.72f, 0.48f, 0.64f, 0.65f };
        pf_poly(&f, rib_l, 4, p->banner_hi, 0.88f);
        pf_poly(&f, rib_r, 4, p->banner, 0.82f);
        const float guan_l[] = { 0.36f, 0.72f, 0.41f, 0.91f, 0.50f, 0.92f, 0.50f, 0.71f };
        const float guan_r[] = { 0.50f, 0.71f, 0.50f, 0.92f, 0.59f, 0.91f, 0.64f, 0.72f };
        pf_poly(&f, guan_l, 4, p->helm_lit, 1.0f);
        pf_poly(&f, guan_r, 4, p->helm_dark, 1.0f);
        pf_rect(&f, 0.30f, 0.815f, 0.40f, 0.022f, gold_hi, 0.98f);
        pf_circle(&f, 0.30f, 0.826f, 0.022f, gold_hi, 1.0f);
        pf_circle(&f, 0.70f, 0.826f, 0.022f, gold_mid, 1.0f);
        const float diadem[] = { 0.35f, 0.69f, 0.50f, 0.74f, 0.65f, 0.69f, 0.64f, 0.66f, 0.50f, 0.70f, 0.36f, 0.66f };
        pf_poly(&f, diadem, 6, gold_hi, 1.0f);
        pf_circle(&f, 0.50f, 0.72f, 0.028f, p->banner_hi, 1.0f);
    } else if (archetype == PORTRAIT_ARCH_WARLORD) {
        const float pl1[] = { 0.47f, 0.88f, 0.53f, 0.96f, 0.72f, 0.91f, 0.80f, 0.79f, 0.65f, 0.84f };
        const float pl2[] = { 0.48f, 0.87f, 0.56f, 0.93f, 0.74f, 0.85f, 0.63f, 0.81f };
        pf_poly(&f, pl1, 5, p->banner, 0.96f);
        pf_poly(&f, pl2, 4, p->banner_hi, 0.82f);
        const float hl[] = { 0.32f, 0.68f, 0.36f, 0.83f, 0.50f, 0.89f, 0.50f, 0.68f };
        const float hr[] = { 0.50f, 0.68f, 0.50f, 0.89f, 0.64f, 0.83f, 0.68f, 0.68f };
        pf_poly(&f, hl, 4, p->helm_lit, 1.0f);
        pf_poly(&f, hr, 4, p->helm_dark, 1.0f);
        const float horn_l[] = { 0.46f, 0.74f, 0.24f, 0.86f, 0.33f, 0.74f };
        const float horn_r[] = { 0.54f, 0.74f, 0.76f, 0.86f, 0.67f, 0.74f };
        pf_poly(&f, horn_l, 3, gold_hi, 1.0f);
        pf_poly(&f, horn_r, 3, gold_mid, 1.0f);
        const float vbrim[] = { 0.31f, 0.70f, 0.50f, 0.65f, 0.69f, 0.70f, 0.68f, 0.74f, 0.50f, 0.70f, 0.32f, 0.74f };
        pf_poly(&f, vbrim, 6, gold_hi, 0.98f);
        const float nasal[] = { 0.486f, 0.68f, 0.514f, 0.68f, 0.508f, 0.57f, 0.492f, 0.57f };
        pf_poly(&f, nasal, 4, p->helm_lit, 1.0f);
        const float chk_l[] = { 0.31f, 0.68f, 0.36f, 0.68f, 0.38f, 0.49f, 0.33f, 0.52f };
        const float chk_r[] = { 0.69f, 0.68f, 0.64f, 0.68f, 0.62f, 0.49f, 0.67f, 0.52f };
        pf_poly(&f, chk_l, 4, p->helm_lit, 0.98f);
        pf_poly(&f, chk_r, 4, p->helm_dark, 0.98f);
    } else {
        const float hl[] = { 0.28f, 0.68f, 0.36f, 0.84f, 0.50f, 0.89f, 0.50f, 0.68f };
        const float hr[] = { 0.50f, 0.68f, 0.50f, 0.89f, 0.64f, 0.84f, 0.72f, 0.68f };
        pf_poly(&f, hl, 4, p->helm_lit, 1.0f);
        pf_poly(&f, hr, 4, p->helm_dark, 1.0f);
        pf_rect(&f, 0.24f, 0.66f, 0.52f, 0.048f, gold_mid, 1.0f);
        pf_rect(&f, 0.24f, 0.695f, 0.26f, 0.016f, gold_hi, 0.95f);
        pf_rect(&f, 0.485f, 0.70f, 0.030f, 0.19f, gold_hi, 0.92f);
        const float chk_l[] = { 0.32f, 0.66f, 0.37f, 0.66f, 0.39f, 0.47f, 0.33f, 0.49f };
        const float chk_r[] = { 0.68f, 0.66f, 0.63f, 0.66f, 0.61f, 0.47f, 0.67f, 0.49f };
        pf_poly(&f, chk_l, 4, p->armor_lit, 0.98f);
        pf_poly(&f, chk_r, 4, p->armor_dark, 0.98f);
    }

    /* 5. Expressive Almond Eyes with Iris + Catchlight, Tapered Brows & Sculpted Mouth */
    Rgb eye_col = (mood == PORTRAIT_MOOD_TRIUMPH) ? (Rgb){255, 240, 198}
                : (mood == PORTRAIT_MOOD_ALARMED) ? (Rgb){255, 224, 218} : ivory;
    Rgb iris_col = (faction == 2) ? (Rgb){92, 42, 30} : (Rgb){36, 56, 86};

    /* Left almond eye + crisp upper lash line */
    const float eyel[] = { 0.404f, 0.598f, 0.432f, 0.610f, 0.464f, 0.596f, 0.434f, 0.587f };
    const float lidl[] = { 0.398f, 0.602f, 0.432f, 0.616f, 0.468f, 0.598f, 0.462f, 0.594f, 0.432f, 0.608f, 0.404f, 0.597f };
    pf_poly(&f, eyel, 4, eye_col, 0.96f);
    pf_circle(&f, 0.436f, 0.598f, 0.0125f, iris_col, 0.98f);
    pf_circle(&f, 0.436f, 0.598f, 0.0075f, ink, 1.0f);
    pf_circle(&f, 0.432f, 0.602f, 0.0040f, ivory, 0.95f);
    pf_poly(&f, lidl, 6, ink, 0.92f);

    /* Right almond eye + crisp upper lash line */
    const float eyer[] = { 0.536f, 0.596f, 0.568f, 0.610f, 0.596f, 0.598f, 0.566f, 0.587f };
    const float lidr[] = { 0.532f, 0.598f, 0.568f, 0.616f, 0.602f, 0.602f, 0.596f, 0.597f, 0.568f, 0.608f, 0.538f, 0.594f };
    pf_poly(&f, eyer, 4, eye_col, 0.90f);
    pf_circle(&f, 0.564f, 0.598f, 0.0125f, iris_col, 0.96f);
    pf_circle(&f, 0.564f, 0.598f, 0.0075f, ink, 1.0f);
    pf_circle(&f, 0.560f, 0.602f, 0.0040f, ivory, 0.88f);
    pf_poly(&f, lidr, 6, ink, 0.94f);

    /* Expressive tapered eyebrows */
    if (mood == PORTRAIT_MOOD_ALARMED) {
        const float bl[] = { 0.394f, 0.626f, 0.470f, 0.646f, 0.474f, 0.634f, 0.398f, 0.616f };
        const float br[] = { 0.606f, 0.626f, 0.530f, 0.646f, 0.526f, 0.634f, 0.602f, 0.616f };
        pf_poly(&f, bl, 4, ink, 0.92f);
        pf_poly(&f, br, 4, ink, 0.94f);
    } else if (mood == PORTRAIT_MOOD_TRIUMPH) {
        const float bl[] = { 0.392f, 0.640f, 0.474f, 0.624f, 0.474f, 0.614f, 0.396f, 0.628f };
        const float br[] = { 0.608f, 0.640f, 0.526f, 0.624f, 0.526f, 0.614f, 0.604f, 0.628f };
        pf_poly(&f, bl, 4, ink, 0.92f);
        pf_poly(&f, br, 4, ink, 0.94f);
    } else {
        const float bl[] = { 0.394f, 0.634f, 0.476f, 0.624f, 0.474f, 0.614f, 0.398f, 0.624f };
        const float br[] = { 0.606f, 0.634f, 0.524f, 0.624f, 0.526f, 0.614f, 0.602f, 0.624f };
        pf_poly(&f, bl, 4, ink, 0.92f);
        pf_poly(&f, br, 4, ink, 0.94f);
    }

    /* Sculpted mouth / scholar beard */
    if (archetype == PORTRAIT_ARCH_STRATEGIST) {
        const float stache[] = { 0.425f, 0.486f, 0.50f, 0.506f, 0.575f, 0.486f, 0.556f, 0.474f, 0.50f, 0.490f, 0.444f, 0.474f };
        pf_poly(&f, stache, 6, ink, 0.88f);
        const float beard[] = { 0.472f, 0.442f, 0.528f, 0.442f, 0.500f, 0.380f };
        pf_poly(&f, beard, 3, ink, 0.84f);
    } else if (mood == PORTRAIT_MOOD_ALARMED) {
        const float mth[] = { 0.456f, 0.472f, 0.500f, 0.488f, 0.544f, 0.472f, 0.538f, 0.460f, 0.500f, 0.470f, 0.462f, 0.460f };
        pf_poly(&f, mth, 6, ink, 0.88f);
    } else if (mood == PORTRAIT_MOOD_TRIUMPH) {
        const float sm[] = { 0.448f, 0.488f, 0.500f, 0.474f, 0.552f, 0.488f, 0.548f, 0.476f, 0.500f, 0.462f, 0.452f, 0.476f };
        pf_poly(&f, sm, 6, ink, 0.86f);
    } else {
        const float mth[] = { 0.452f, 0.482f, 0.500f, 0.486f, 0.548f, 0.482f, 0.542f, 0.474f, 0.500f, 0.476f, 0.458f, 0.474f };
        pf_poly(&f, mth, 6, rgb_mix(p->skin_dark, ink, 0.72f), 0.90f);
    }

    /* 6. Soft Top/Bottom Shadow Vignette */
    pf_rect(&f, 0.0f, 0.0f, 1.0f, 0.08f, ink, 0.42f);
    pf_rect(&f, 0.0f, 0.92f, 1.0f, 0.08f, ink, 0.32f);

    /* 7. Ornate Gilded Bronze Frame + Corner Rivets + Dynamic Mood Border */
    float thick = fmaxf(2.0f, frame_w * 0.042f);
    Rgb outer_col = (mood == PORTRAIT_MOOD_ALARMED) ? (Rgb){236, 68, 62}
                  : (mood == PORTRAIT_MOOD_TRIUMPH) ? gold_hi
                  : gold_mid;
    float border_a = 1.0f;
    if (mood == PORTRAIT_MOOD_ALARMED && pulse_t > 0.0f) {
        border_a = 0.72f + 0.28f * (0.5f + 0.5f * sinf(pulse_t * 5.0f));
    }
    pf_stroke_rect(&f, 0.0f, 0.0f, 1.0f, 1.0f, thick * 1.15f, ink, 0.95f);
    pf_stroke_rect(&f, 0.025f, 0.025f, 0.95f, 0.95f, thick * 0.75f, outer_col, border_a);
    pf_stroke_rect(&f, 0.055f, 0.055f, 0.89f, 0.89f, fmaxf(1.0f, thick * 0.32f), p->frame, 0.85f);

    float rv = 0.024f;
    pf_circle(&f, 0.055f, 0.055f, rv, gold_hi, 0.95f);
    pf_circle(&f, 0.945f, 0.055f, rv, gold_hi, 0.95f);
    pf_circle(&f, 0.055f, 0.945f, rv, gold_hi, 0.95f);
    pf_circle(&f, 0.945f, 0.945f, rv, gold_hi, 0.95f);
}
