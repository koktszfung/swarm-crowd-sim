#pragma once

#include <stdio.h>
#include "mob.h"

typedef struct Scenario Scenario;

typedef enum {
    ROLE_SYMMETRIC = FACTION_ROLE_SYMMETRIC,
    ROLE_ATTACKER  = FACTION_ROLE_ATTACKER,
    ROLE_DEFENDER  = FACTION_ROLE_DEFENDER
} FactionRole;

typedef struct {
    float min_x;
    float min_y;
    float max_x;
    float max_y;
} DeployRect;

typedef struct {
    float expected_strength_ratio; /* Blue / Red initial combat strength ratio */
    FactionRole faction_role[2];   /* [0] = Blue (faction 1), [1] = Red (faction 2) */
    int timeout_winner;            /* 0 = draw, 1 = Blue win on timeout, 2 = Red win on timeout */
    DeployRect deploy_rect[2];     /* [0] = Blue (faction 1), [1] = Red (faction 2) */
} ScenarioMeta;

Scenario *scenario_begin(World *world, const char *name, uint32_t seed);
void      scenario_free(Scenario *scenario);
const char *scenario_name(const Scenario *scenario);
const ScenarioMeta *scenario_meta(const Scenario *scenario);
int       scenario_meta_for_name(const char *name, ScenarioMeta *out);
int       scenario_count(void);
const char *scenario_name_at(int index);
int       scenario_battle_winner(const Scenario *scenario, const World *world, int timed_out, int *out_outcome);
const char *scenario_outcome_name(int outcome);
void      scenario_after_step(Scenario *scenario, World *world, int step);
void      scenario_csv_header(const Scenario *scenario, FILE *fp);
void      scenario_csv_row(Scenario *scenario, World *world, int step, FILE *fp);
void      scenario_report(const Scenario *scenario, const World *world, FILE *fp);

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
