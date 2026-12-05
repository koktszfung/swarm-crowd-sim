#pragma once

#include <stdint.h>
#include "mob.h"

typedef enum {
    GEN_TACTICIAN  = 0, /* Riboku-style: flank/trap discipline, anti-cav squares, delayed wings */
    GEN_AGGRESSIVE = 1, /* Duke Hyou-style: bold wedge charges, shock push, high unpredictability */
    GEN_DEFENSIVE  = 2  /* Roman-style: high ground, Roman rank rotation, early shield squares */
} GeneralStyle;

const char *ai_general_style_name(GeneralStyle style);

/* Utility-scored rule engine with seeded controlled randomness.
   Queues one blind WegoOrder per alive mob of `faction` using only visible battlefield state. */
void world_wego_ai_plan(World *world, uint8_t faction, GeneralStyle style, float randomness);
