#pragma once

#include <stdio.h>
#include "mob.h"

typedef struct Scenario Scenario;

typedef struct {
    size_t in_beaker;
    size_t below_floor;
    size_t above_mouth;
    size_t elsewhere;
} Census;

Scenario *scenario_begin(World *world, const char *name, uint32_t seed);
void      scenario_free(Scenario *scenario);
const char *scenario_name(const Scenario *scenario);
void      scenario_after_step(Scenario *scenario, World *world, int step);
void      scenario_csv_header(const Scenario *scenario, FILE *fp);
void      scenario_csv_row(Scenario *scenario, World *world, int step, FILE *fp);
void      scenario_report(const Scenario *scenario, const World *world, FILE *fp);
Census    scenario_funnel_census(const World *world);

typedef struct {
    char title[80];
    char caption[180];
    char a_label[24];
    char b_label[24];
    float a, b;
    float spark[96];
    int spark_n;
} SceneHud;

void scenario_hud(const Scenario *scenario, SceneHud *hud);
