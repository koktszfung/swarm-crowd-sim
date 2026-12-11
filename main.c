#define _POSIX_C_SOURCE 200809L
#define SDL_MAIN_HANDLED
#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#ifdef _WIN32
#include <direct.h>
#else
#include <sys/stat.h>
#include <sys/types.h>
#endif
#include "common.h"
#include "render.h"
#include "mob.h"
#include "scenario.h"
#include "ai_general.h"

int frame_write_ppm(const char *path, World *world, const Scenario *scenario, int step);
int frame_fill(uint8_t *dst, int dw, int dh, World *world, const Scenario *scenario, int step, int moblist);

static TTF_Font *open_ui_font(int size) {
    const char *paths[] = {
        "C:\\Windows\\Fonts\\ARIAL.TTF",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
    };
    for (size_t i = 0; i < ARRAY_COUNT(paths); ++i) {
        TTF_Font *font = TTF_OpenFont(paths[i], size);
        if (font) return font;
    }
    return NULL;
}

static float screen_to_world_x(const Camera *cam, float sx) {
    return (sx - (float)cam->view_w * 0.5f) / cam->scale + cam->x;
}

static float screen_to_world_y(const Camera *cam, float sy) {
    return (sy - (float)cam->view_h * 0.5f) / cam->scale + cam->y;
}

static float world_to_screen_x(const Camera *cam, float wx) {
    return (wx - cam->x) * cam->scale + (float)cam->view_w * 0.5f;
}

static float world_to_screen_y(const Camera *cam, float wy) {
    return (wy - cam->y) * cam->scale + (float)cam->view_h * 0.5f;
}

static void camera_clamp(Camera *cam) {
    if (!cam) return;
    if (cam->target_scale < 0.35f) cam->target_scale = 0.35f;
    if (cam->target_scale > 6.0f)  cam->target_scale = 6.0f;
    if (cam->target_x < -120.0f) cam->target_x = -120.0f;
    if (cam->target_x > (float)WORLD_WIDTH + 120.0f) cam->target_x = (float)WORLD_WIDTH + 120.0f;
    if (cam->target_y < -120.0f) cam->target_y = -120.0f;
    if (cam->target_y > (float)WORLD_HEIGHT + 120.0f) cam->target_y = (float)WORLD_HEIGHT + 120.0f;
    if (cam->scale < 0.35f) cam->scale = 0.35f;
    if (cam->scale > 6.0f)  cam->scale = 6.0f;
}

static void camera_zoom_at(Camera *cam, float sx, float sy, float factor) {
    if (!cam || factor <= 0.0f) return;
    float wx = (sx - (float)cam->view_w * 0.5f) / cam->target_scale + cam->target_x;
    float wy = (sy - (float)cam->view_h * 0.5f) / cam->target_scale + cam->target_y;
    float next_scale = cam->target_scale * factor;
    if (next_scale < 0.35f) next_scale = 0.35f;
    if (next_scale > 6.0f)  next_scale = 6.0f;
    cam->target_scale = next_scale;
    cam->target_x = wx - (sx - (float)cam->view_w * 0.5f) / cam->target_scale;
    cam->target_y = wy - (sy - (float)cam->view_h * 0.5f) / cam->target_scale;
    camera_clamp(cam);
}

static void usage(void) {
    fprintf(stderr,
            "usage:\n"
            "  ./main [--scenario NAME | --random-map] [--wego] [--ai-vs-ai] [--seed S] [--steps N]\n"
            "         [--blue-general STYLE] [--red-general STYLE]\n"
            "         [--blue-genome FILE]   [--red-genome FILE]\n"
            "  ./main --headless --scenario NAME --seed S --steps N [--wego] [--csv out.csv] [--frames dir] [--stride K]\n"
            "  ./main --bench\n"
            "  ./main --record NAME --seed S --out file.mp4\n"
            "  ./main --shot NAME --seed S --out file.ppm\n"
            "scenarios:\n"
            "  war_shukai  |  war_ridge_assault  |  war_choke_pass  |  war_hammer_anvil  |  war_castle_siege  |  war_random\n"
            "controls:\n"
            "  Wheel / - =: zoom   WASD / Mid-Drag: pan   R: fit map   F: focus unit\n"
            "  LClick / Drag / 1-8: select units   RClick / RDrag: move, attack, or deploy line\n"
            "  Q/E/X: formation/doctrine/delay   U/M: split/merge   Enter: start/commit turn\n"
            "  V: WEGO/Live   B: AI vs AI   Space: pause   [ ]: speed   F5-F9: maps   F10: random map   F1: FPS\n");
}

typedef struct {
    GeneralStyle style;
    int has_custom;
    int use_custom;
    GeneralGenome custom;
    char label[24];
} GeneralSlot;

static void general_slot_init(GeneralSlot *gs, GeneralStyle st) {
    memset(gs, 0, sizeof(*gs));
    gs->style = st;
}

static const char *general_slot_name(const GeneralSlot *gs) {
    if (!gs) return "Tactician";
    if (gs->has_custom && gs->use_custom) {
        return gs->label[0] ? gs->label : "Custom";
    }
    return ai_general_style_name(gs->style);
}

static void general_slot_cycle(GeneralSlot *gs) {
    if (!gs) return;
    if (gs->has_custom) {
        if (gs->use_custom) {
            gs->use_custom = 0;
            gs->style = GEN_TACTICIAN;
        } else if ((int)gs->style + 1 >= (int)GEN_STYLE_COUNT) {
            gs->use_custom = 1;
        } else {
            gs->style = (GeneralStyle)((int)gs->style + 1);
        }
    } else {
        gs->style = (GeneralStyle)(((int)gs->style + 1) % (int)GEN_STYLE_COUNT);
    }
}

static void general_slot_deploy(World *w, uint8_t fac, const GeneralSlot *gs) {
    if (gs && gs->has_custom && gs->use_custom) {
        world_wego_ai_deploy_genome(w, fac, &gs->custom);
    } else {
        world_wego_ai_deploy(w, fac, gs ? gs->style : GEN_TACTICIAN);
    }
}

static void general_slot_build_hierarchy(World *w, uint8_t fac, const GeneralSlot *gs) {
    if (gs && gs->has_custom && gs->use_custom) {
        world_wego_ai_build_hierarchy_genome(w, fac, &gs->custom);
    } else {
        world_wego_ai_build_hierarchy(w, fac, gs ? gs->style : GEN_TACTICIAN);
    }
}

static void general_slot_plan(World *w, uint8_t fac, const GeneralSlot *gs) {
    if (gs && gs->has_custom && gs->use_custom) {
        world_wego_ai_plan_genome(w, fac, &gs->custom, -1.0f);
    } else if (gs && gs->style == GEN_CHAMPION) {
        GeneralGenome g = ai_general_preset(GEN_CHAMPION);
        world_wego_ai_plan_genome(w, fac, &g, -1.0f);
    } else {
        world_wego_ai_plan(w, fac, gs ? gs->style : GEN_TACTICIAN, 0.25f);
    }
}

static void extract_genome_label(const char *path, char *out, size_t cap) {
    const char *base = path;
    for (const char *p = path; p && *p; ++p) {
        if (*p == '/' || *p == '\\') base = p + 1;
    }
    size_t i = 0;
    while (base && base[i] && base[i] != '.' && i + 1 < cap && i < 14) {
        out[i] = base[i];
        i++;
    }
    out[i] = '\0';
    if (i == 0) snprintf(out, cap, "Custom");
}

typedef struct {
    int headless;
    const char *scenario;
    uint32_t seed;
    int steps;
    const char *csv;
    const char *frames;
    int stride;
    int bench;
    int record;
    int shot;
    int wego;
    int ai_vs_ai;
    const char *out;
    GeneralSlot blue_gen;
    GeneralSlot red_gen;
} Cli;

static int parse_cli(int argc, char **argv, Cli *cli) {
    memset(cli, 0, sizeof(*cli));
    cli->stride = 5;
    cli->seed = 0;
    general_slot_init(&cli->blue_gen, GEN_TACTICIAN);
    general_slot_init(&cli->red_gen,  GEN_AGGRESSIVE);
    int seed_set = 0;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--headless") == 0) cli->headless = 1;
        else if (strcmp(argv[i], "--wego") == 0) cli->wego = 1;
        else if (strcmp(argv[i], "--ai-vs-ai") == 0) { cli->ai_vs_ai = 1; cli->wego = 1; }
        else if (strcmp(argv[i], "--scenario") == 0 && i + 1 < argc) cli->scenario = argv[++i];
        else if (strcmp(argv[i], "--seed") == 0 && i + 1 < argc) {
            cli->seed = (uint32_t)strtoul(argv[++i], NULL, 10);
            seed_set = 1;
        } else if (strcmp(argv[i], "--steps") == 0 && i + 1 < argc) cli->steps = atoi(argv[++i]);
        else if (strcmp(argv[i], "--csv") == 0 && i + 1 < argc) cli->csv = argv[++i];
        else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) cli->frames = argv[++i];
        else if (strcmp(argv[i], "--stride") == 0 && i + 1 < argc) cli->stride = atoi(argv[++i]);
        else if (strcmp(argv[i], "--bench") == 0) cli->bench = 1;
        else if (strcmp(argv[i], "--record") == 0 && i + 1 < argc) {
            cli->record = 1;
            cli->scenario = argv[++i];
        } else if (strcmp(argv[i], "--shot") == 0 && i + 1 < argc) {
            cli->shot = 1;
            cli->scenario = argv[++i];
        } else if (strcmp(argv[i], "--out") == 0 && i + 1 < argc) cli->out = argv[++i];
        else if (strcmp(argv[i], "--blue-general") == 0 && i + 1 < argc) {
            const char *nm = argv[++i];
            if (!ai_general_parse_style(nm, &cli->blue_gen.style)) {
                fprintf(stderr, "Unknown --blue-general style: %s\n", nm);
                usage();
                return 0;
            }
            cli->blue_gen.use_custom = 0;
        } else if (strcmp(argv[i], "--red-general") == 0 && i + 1 < argc) {
            const char *nm = argv[++i];
            if (!ai_general_parse_style(nm, &cli->red_gen.style)) {
                fprintf(stderr, "Unknown --red-general style: %s\n", nm);
                usage();
                return 0;
            }
            cli->red_gen.use_custom = 0;
        } else if (strcmp(argv[i], "--blue-genome") == 0 && i + 1 < argc) {
            const char *path = argv[++i];
            if (!ai_general_load_genome(path, &cli->blue_gen.custom)) {
                fprintf(stderr, "Failed to load --blue-genome file: %s\n", path);
                return 0;
            }
            cli->blue_gen.has_custom = 1;
            cli->blue_gen.use_custom = 1;
            extract_genome_label(path, cli->blue_gen.label, sizeof(cli->blue_gen.label));
        } else if (strcmp(argv[i], "--red-genome") == 0 && i + 1 < argc) {
            const char *path = argv[++i];
            if (!ai_general_load_genome(path, &cli->red_gen.custom)) {
                fprintf(stderr, "Failed to load --red-genome file: %s\n", path);
                return 0;
            }
            cli->red_gen.has_custom = 1;
            cli->red_gen.use_custom = 1;
            extract_genome_label(path, cli->red_gen.label, sizeof(cli->red_gen.label));
        } else if (strcmp(argv[i], "--random-map") == 0) {
            cli->scenario = "war_random";
        } else if (strcmp(argv[i], "--help") == 0) {
            usage();
            return 0;
        } else {
            fprintf(stderr, "Unknown argument %s\n", argv[i]);
            usage();
            return 0;
        }
    }
    if (!seed_set) {
        int is_rand = cli->scenario &&
                      (strcmp(cli->scenario, "war_random") == 0 || strcmp(cli->scenario, "random") == 0);
        cli->seed = cli->headless ? 1u : (is_rand ? ((uint32_t)time(NULL) | 1u) : 0u);
    }
    if (cli->bench || cli->record || cli->shot) return 1;
    if (cli->headless && (!cli->scenario || cli->steps <= 0)) {
        usage();
        return 0;
    }
    if (cli->stride < 1) cli->stride = 1;
    return 1;
}

static const char *default_scenario(const Cli *cli) {
    if (cli->scenario && cli->scenario[0]) return cli->scenario;
    return "war_shukai";
}

static int run_headless(const Cli *cli) {
    World *world = world_create(4096, 1024);
    if (!world) return 1;
    world_seed(world, cli->seed);
    Scenario *scenario = scenario_begin(world, cli->scenario, cli->seed);
    if (!scenario) {
        world_destroy(world);
        return 1;
    }
    FILE *csv = NULL;
    if (cli->csv && cli->csv[0]) {
        csv = fopen(cli->csv, "w");
        if (!csv) {
            fprintf(stderr, "Failed to open %s\n", cli->csv);
            scenario_free(scenario);
            world_destroy(world);
            return 1;
        }
        scenario_csv_header(scenario, csv);
    }
    if (cli->frames && cli->frames[0]) {
#ifdef _WIN32
        _mkdir(cli->frames);
#else
        mkdir(cli->frames, 0755);
#endif
    }
    if (cli->wego) {
        world_wego_set_phase(world, WEGO_DEPLOY, 0, 0);
        general_slot_deploy(world, 1, &cli->blue_gen);
        general_slot_deploy(world, 2, &cli->red_gen);
    }
    for (int step = 0; step < cli->steps; ++step) {
        if (cli->wego && (step % 400) == 0) {
            int turn = step / 400 + 1;
            world_wego_clear_orders(world, 0);
            world_wego_set_phase(world, WEGO_PLAN_BLUE, turn, 0);
            general_slot_plan(world, 1, &cli->blue_gen);
            world_wego_set_phase(world, WEGO_PLAN_RED, turn, 0);
            general_slot_plan(world, 2, &cli->red_gen);
            world_wego_commit(world);
            world_wego_set_phase(world, WEGO_RESOLVE, turn, 400);
        }
        world_step(world);
        scenario_after_step(scenario, world, step);
        if (csv) scenario_csv_row(scenario, world, step, csv);
        if (cli->frames && cli->frames[0] && (step % cli->stride) == 0) {
            char path[512];
            snprintf(path, sizeof(path), "%s/frame_%04d.ppm", cli->frames, step / cli->stride);
            if (!frame_write_ppm(path, world, scenario, step)) fprintf(stderr, "Failed to write %s\n", path);
        }
        if (cli->wego) {
            int outcome = OUTCOME_ONGOING;
            int winner = scenario_battle_winner(scenario, world, 0, &outcome);
            if (winner != 0) {
                if (outcome == OUTCOME_KING_CAPTURE) {
                    fprintf(stdout, "KING_CAPTURED step=%d t=%.2fs winner=%d blue_kcap=%.2f red_kcap=%.2f\n",
                            step + 1, (step + 1) * PHYSICS_DT, winner,
                            world_king_capture(world, 1), world_king_capture(world, 2));
                } else {
                    fprintf(stdout, "ARMY_WIPED step=%d t=%.2fs winner=%d\n",
                            step + 1, (step + 1) * PHYSICS_DT, winner);
                }
                break;
            }
        }
    }
    scenario_report(scenario, world, stdout);
    if (csv) {
        scenario_report(scenario, world, csv);
        fclose(csv);
    }
    scenario_free(scenario);
    world_destroy(world);
    return 0;
}

static double bench_now_ms(void) {
#ifdef _WIN32
    return 1000.0 * (double)clock() / (double)CLOCKS_PER_SEC;
#else
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1000.0 + (double)t.tv_nsec / 1.0e6;
#endif
}

static int run_bench(void) {
#ifdef _WIN32
    _mkdir("data");
#else
    mkdir("data", 0755);
#endif
    FILE *fp = fopen("data/bench.csv", "w");
    if (!fp) return 1;
    fprintf(fp, "n,steps,physics_ms,us_per_step,physics_fps,render_ms,e2e_ms,e2e_fps\n");
    SDL_SetHint(SDL_HINT_RENDER_VSYNC, "0");
    SDL_Init(SDL_INIT_VIDEO);
    SDL_Window *win = SDL_CreateWindow("bench", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED,
                                       WIN_WIDTH, WIN_HEIGHT, SDL_WINDOW_HIDDEN);
    SDL_Renderer *ren = win ? SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED) : NULL;
    if (win && !ren) ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    StudioRenderer *sr = ren ? studio_renderer_create(ren) : NULL;
    Camera cam;
    memset(&cam, 0, sizeof(cam));
    cam.x = cam.target_x = (float)WORLD_WIDTH * 0.5f;
    cam.y = cam.target_y = (float)WORLD_HEIGHT * 0.5f;
    cam.speed = 0.0f;
    cam.scale = cam.target_scale = 1.0f;
    cam.view_w = WIN_WIDTH;
    cam.view_h = WIN_HEIGHT;
    const int ns[4] = {1000, 2000, 4000, 8000};
    for (int k = 0; k < 4; ++k) {
        int n = ns[k];
        World *world = world_create((size_t)n + 8, 32);
        if (!world) {
            fclose(fp);
            return 1;
        }
        world_set_gravity(world, 0.0f);
        world_set_skip_metrics(world, 1);
        MobParams p;
        memset(&p, 0, sizeof(p));
        p.v0 = 36.0f;
        p.tau = 0.45f;
        p.r_min = 2.0f;
        p.r_max = 2.0f;
        p.A = 40.0f;
        p.B = 2.0f;
        p.aggression = 1.0f;
        p.colour = 0x2B3A67u;
        MobId id = mob_create(world, p);
        int cols = 200;
        if (cols > n) cols = n;
        int rows = (n + cols - 1) / cols;
        for (int i = 0; i < n; ++i) {
            float x = 6.0f + (float)(i % cols) * (((float)WORLD_WIDTH - 12.0f) / (float)cols);
            float y = 6.0f + (float)(i / cols) * (((float)WORLD_HEIGHT - 12.0f) / (float)(rows > 1 ? rows : 1));
            world_place_in_mob(world, id, 2.0f, x, y);
        }
        mob_set_goal(world, id, vec2((float)WORLD_WIDTH * 0.5f, (float)WORLD_HEIGHT * 0.5f));
        for (int s = 0; s < 8; ++s) world_step(world);
        int steps = 40;
        double t0 = bench_now_ms();
        for (int s = 0; s < steps; ++s) world_step(world);
        double t1 = bench_now_ms();
        double ms = t1 - t0;
        double us = ms * 1000.0 / (double)steps;
        double fps = ms > 0.0 ? (1000.0 * (double)steps / ms) : 0.0;
        double render_ms = -1.0;
        double e2e_ms = -1.0;
        double e2e_fps = 0.0;
        if (ren && sr) {
            const int frames = 20;
            /* Warm terrain bake once outside frame loop */
            studio_render_world(sr, ren, &cam, world, NULL, NULL, NULL);
            SDL_RenderPresent(ren);
            t0 = bench_now_ms();
            for (int f = 0; f < frames; ++f) {
                studio_render_world(sr, ren, &cam, world, NULL, NULL, NULL);
                SDL_RenderPresent(ren);
            }
            t1 = bench_now_ms();
            render_ms = (t1 - t0) / (double)frames;
            t0 = bench_now_ms();
            for (int f = 0; f < frames; ++f) {
                world_step(world);
                studio_render_world(sr, ren, &cam, world, NULL, NULL, NULL);
                SDL_RenderPresent(ren);
            }
            t1 = bench_now_ms();
            e2e_ms = (t1 - t0) / (double)frames;
            e2e_fps = e2e_ms > 0.0 ? 1000.0 / e2e_ms : 0.0;
        }
        fprintf(fp, "%d,%d,%.2f,%.1f,%.2f,%.2f,%.2f,%.2f\n", n, steps, ms, us, fps, render_ms, e2e_ms, e2e_fps);
        fprintf(stdout, "RESULT bench n=%d physics_fps=%.2f render_ms=%.2f e2e_ms=%.2f e2e_fps=%.2f\n",
                n, fps, render_ms, e2e_ms, e2e_fps);
        fflush(stdout);
        world_destroy(world);
    }
    studio_renderer_destroy(sr);
    if (ren) SDL_DestroyRenderer(ren);
    if (win) SDL_DestroyWindow(win);
    SDL_Quit();
    fclose(fp);
    return 0;
}

static int run_record(const Cli *cli) {
    const char *out = cli->out ? cli->out : "out.mp4";
    World *world = world_create(4096, 1024);
    if (!world) return 1;
    world_seed(world, cli->seed);
    Scenario *scenario = scenario_begin(world, cli->scenario, cli->seed);
    if (!scenario) {
        world_destroy(world);
        return 1;
    }
    char cmd[640];
    snprintf(cmd, sizeof(cmd),
             "ffmpeg -y -loglevel error -f rawvideo -pix_fmt rgb24 -s 1080x1920 -r 30 -i - "
             "-c:v libx264 -pix_fmt yuv420p -movflags +faststart \"%s\"",
             out);
    FILE *ff = popen(cmd, "w");
    if (!ff) {
        scenario_free(scenario);
        world_destroy(world);
        return 1;
    }
    const int dw = 1080, dh = 1920, frames = 540;
    uint8_t *buf = malloc((size_t)dw * (size_t)dh * 3u);
    if (!buf) {
        pclose(ff);
        scenario_free(scenario);
        world_destroy(world);
        return 1;
    }
    int step = 0;
    for (int frame = 0; frame < frames; ++frame) {
        for (int s = 0; s < 3; ++s) {
            world_step(world);
            scenario_after_step(scenario, world, step++);
        }
        if (!frame_fill(buf, dw, dh, world, scenario, step, 0)) break;
        fwrite(buf, 1, (size_t)dw * (size_t)dh * 3u, ff);
    }
    free(buf);
    int rc = pclose(ff);
    scenario_report(scenario, world, stdout);
    scenario_free(scenario);
    world_destroy(world);
    return rc == 0 ? 0 : 1;
}

static int run_shot(const Cli *cli) {
    const char *out = cli->out ? cli->out : "hud.ppm";
    World *world = world_create(4096, 1024);
    if (!world) return 1;
    world_seed(world, cli->seed);
    Scenario *scenario = scenario_begin(world, cli->scenario ? cli->scenario : "war_shukai", cli->seed);
    if (!scenario) {
        world_destroy(world);
        return 1;
    }
    int nsteps = (cli->steps > 0) ? cli->steps : 80;
    if (cli->wego) {
        world_wego_set_phase(world, WEGO_DEPLOY, 0, 0);
        general_slot_deploy(world, 1, &cli->blue_gen);
        general_slot_deploy(world, 2, &cli->red_gen);
    }
    int final_step = 0;
    for (int step = 0; step < nsteps; ++step) {
        if (cli->wego && (step % 400) == 0) {
            int turn = step / 400 + 1;
            world_wego_clear_orders(world, 0);
            world_wego_set_phase(world, WEGO_PLAN_BLUE, turn, 0);
            general_slot_plan(world, 1, &cli->blue_gen);
            world_wego_set_phase(world, WEGO_PLAN_RED, turn, 0);
            general_slot_plan(world, 2, &cli->red_gen);
            world_wego_commit(world);
            world_wego_set_phase(world, WEGO_RESOLVE, turn, 400);
        }
        world_step(world);
        scenario_after_step(scenario, world, step);
        final_step = step + 1;
        if (cli->wego) {
            int outcome = OUTCOME_ONGOING;
            int winner = scenario_battle_winner(scenario, world, 0, &outcome);
            if (winner != 0) break;
        }
    }
    const int dw = 1280, dh = 800;
    uint8_t *buf = malloc((size_t)dw * (size_t)dh * 3u);
    int ok = buf && frame_fill(buf, dw, dh, world, scenario, final_step, 1);
    if (ok) {
        FILE *fp = fopen(out, "wb");
        if (!fp) ok = 0;
        else {
            fprintf(fp, "P6\n%d %d\n255\n", dw, dh);
            ok = fwrite(buf, 1, (size_t)dw * (size_t)dh * 3u, fp) == (size_t)dw * (size_t)dh * 3u;
            fclose(fp);
        }
    }
    free(buf);
    scenario_free(scenario);
    world_destroy(world);
    return ok ? 0 : 1;
}

#define UI_TOP_H     50
#define UI_BOT_H     92
#define UI_MAX_CARDS 10

static int ui_in_rect(int mx, int my, int x, int y, int w, int h) {
    return w > 0 && h > 0 && mx >= x && mx < x + w && my >= y && my < y + h;
}

static int ui_in_sdl_rect(int mx, int my, SDL_Rect rc) {
    return ui_in_rect(mx, my, rc.x, rc.y, rc.w, rc.h);
}

static void ui_truncate_text(const GlyphAtlas *atlas, const char *src, int max_w,
                             char *dst, size_t dst_cap) {
    if (!dst || dst_cap == 0) return;
    dst[0] = '\0';
    if (!src || !src[0]) return;
    if (!atlas || max_w <= 0 || glyphatlas_measure_text(atlas, src) <= max_w) {
        snprintf(dst, dst_cap, "%s", src);
        return;
    }
    int ell_w = glyphatlas_measure_text(atlas, "...");
    if (ell_w >= max_w) {
        dst[0] = '\0';
        return;
    }
    size_t len = strlen(src);
    if (len >= dst_cap) len = dst_cap - 1;
    memcpy(dst, src, len);
    dst[len] = '\0';
    while (len > 0) {
        if (glyphatlas_measure_text(atlas, dst) + ell_w <= max_w) break;
        dst[--len] = '\0';
    }
    if (len + 3 < dst_cap) {
        memcpy(dst + len, "...", 4);
    }
}

static void ui_button_rect(SDL_Renderer *r, GlyphAtlas *atlas, SDL_Rect rc,
                           const char *label, int active, int primary, int hovered) {
    if (rc.w <= 0 || rc.h <= 0) return;
    SDL_Color top, bot, border;
    uint8_t tr = 236, tg = 232, tb = 222;
    if (primary) {
        /* Burnished antique-gold / royal bronze primary CTA */
        top    = hovered ? (SDL_Color){168, 128, 52, 248} : (SDL_Color){136, 102, 42, 245};
        bot    = hovered ? (SDL_Color){114, 82, 30, 250}  : (SDL_Color){88, 64, 24, 248};
        border = hovered ? (SDL_Color){252, 224, 140, 255} : (SDL_Color){224, 186, 106, 245};
        tr = 255; tg = 248; tb = 232;
    } else if (active) {
        /* Lit cobalt-steel active state */
        top    = hovered ? (SDL_Color){54, 92, 146, 244}  : (SDL_Color){40, 72, 118, 240};
        bot    = hovered ? (SDL_Color){30, 54, 92, 246}   : (SDL_Color){22, 42, 74, 244};
        border = hovered ? (SDL_Color){142, 198, 255, 255} : (SDL_Color){104, 162, 232, 235};
        tr = 238; tg = 246; tb = 255;
    } else {
        /* Deep obsidian slate button */
        top    = hovered ? (SDL_Color){42, 48, 62, 242}   : (SDL_Color){28, 32, 42, 238};
        bot    = hovered ? (SDL_Color){26, 30, 40, 244}   : (SDL_Color){16, 19, 26, 242};
        border = hovered ? (SDL_Color){186, 156, 98, 235} : (SDL_Color){72, 78, 94, 210};
        tr = hovered ? 248 : 214; tg = hovered ? 242 : 210; tb = hovered ? 226 : 204;
    }
    ui_draw_panel(r, rc, top, bot, border, primary ? 3 : 2, primary);
    char fitted[64];
    ui_truncate_text(atlas, label, rc.w - 10, fitted, sizeof(fitted));
    int tw = glyphatlas_measure_text(atlas, fitted);
    int tx = rc.x + (rc.w - tw) / 2;
    if (tx < rc.x + 5) tx = rc.x + 5;
    int ty = rc.y + (rc.h - atlas->glyph_height) / 2;
    render_text_ui_shadow(r, atlas, fitted, tx, ty, tr, tg, tb);
}

typedef struct {
    int win_w, win_h;
    int top_h, bot_h;
    SDL_Rect top_bar;
    SDL_Rect bot_bar;
    int ncards;
    SDL_Rect cards[UI_MAX_CARDS];
    SDL_Rect btn_q, btn_e, btn_x, btn_k;
    SDL_Rect btn_n, btn_ai_j, btn_ai_k;
    SDL_Rect btn_mode, btn_aivai, btn_commit;
    SDL_Rect btn_pause, btn_sp05, btn_sp10, btn_sp20;
    SDL_Rect hint_rc;
    int show_hint;
} UiLayout;

static void ui_compute_layout(int win_w, int win_h, int wego_mode, int wego_ai_vs_ai,
                              int roster_count, UiLayout *L) {
    memset(L, 0, sizeof(*L));
    L->win_w = win_w;
    L->win_h = win_h;
    L->top_h = UI_TOP_H;
    L->bot_h = UI_BOT_H;
    L->top_bar = (SDL_Rect){0, 0, win_w, UI_TOP_H};
    L->bot_bar = (SDL_Rect){0, win_h - UI_BOT_H, win_w, UI_BOT_H};

    /* Playback controls in Top Bar right of center */
    int pb_x = win_w / 2 + 132;
    if (win_w >= 940) {
        int pb_y = (UI_TOP_H - 26) / 2;
        L->btn_pause = (SDL_Rect){pb_x,       pb_y, 28, 26};
        L->btn_sp05  = (SDL_Rect){pb_x + 32,  pb_y, 34, 26};
        L->btn_sp10  = (SDL_Rect){pb_x + 70,  pb_y, 28, 26};
        L->btn_sp20  = (SDL_Rect){pb_x + 102, pb_y, 28, 26};
    }

    int bot_y = win_h - UI_BOT_H;
    int ry1 = bot_y + 11;
    int ry2 = bot_y + 49;
    int right_edge = win_w - 14;

    if (wego_mode) {
        int commit_w = (win_w >= 1020) ? 196 : 150;
        L->btn_commit = (SDL_Rect){right_edge - commit_w, ry1, commit_w, 70};
        right_edge = L->btn_commit.x - 8;

        int mode_w = (win_w >= 1020) ? 90 : 78;
        L->btn_mode  = (SDL_Rect){right_edge - mode_w, ry1, mode_w, 32};
        L->btn_aivai = (SDL_Rect){right_edge - mode_w, ry2, mode_w, 32};
        right_edge = L->btn_mode.x - 10;
    } else {
        int mode_w = 108;
        L->btn_mode = (SDL_Rect){right_edge - mode_w, bot_y + 27, mode_w, 38};
        right_edge = L->btn_mode.x - 10;
    }

    if (wego_mode && !wego_ai_vs_ai) {
        int col2_w = (win_w >= 1020) ? 112 : 94;
        int col1_w = (win_w >= 1020) ? 114 : 96;
        L->btn_x = (SDL_Rect){right_edge - col2_w, ry1, col2_w, 32};
        L->btn_k = (SDL_Rect){right_edge - col2_w, ry2, col2_w, 32};
        right_edge = L->btn_x.x - 6;
        L->btn_q = (SDL_Rect){right_edge - col1_w, ry1, col1_w, 32};
        L->btn_e = (SDL_Rect){right_edge - col1_w, ry2, col1_w, 32};
        right_edge = L->btn_q.x - 12;
    } else if (wego_mode && wego_ai_vs_ai) {
        int gen_w = (win_w >= 1020) ? 138 : 114;
        int auto_w = (win_w >= 1020) ? 108 : 92;
        L->btn_ai_j = (SDL_Rect){right_edge - gen_w, ry1, gen_w, 32};
        L->btn_ai_k = (SDL_Rect){right_edge - gen_w, ry2, gen_w, 32};
        right_edge = L->btn_ai_j.x - 6;
        L->btn_n    = (SDL_Rect){right_edge - auto_w, ry1, auto_w, 70};
        right_edge = L->btn_n.x - 12;
    }

    /* Pack roster cards cleanly on the left within [14 .. right_edge] */
    int avail_w = right_edge - 14;
    if (roster_count > UI_MAX_CARDS) roster_count = UI_MAX_CARDS;
    int gap = 7;
    int card_w = 86;
    int fit_cards = roster_count;
    if (fit_cards > 0 && avail_w > 0) {
        int per = (avail_w - gap * (fit_cards - 1)) / fit_cards;
        if (per < card_w) card_w = per;
        if (card_w < 60) {
            card_w = 60;
            fit_cards = (avail_w + gap) / (card_w + gap);
            if (fit_cards > roster_count) fit_cards = roster_count;
            if (fit_cards < 0) fit_cards = 0;
        }
    } else {
        fit_cards = 0;
    }
    L->ncards = fit_cards;
    for (int i = 0; i < fit_cards; ++i) {
        int cx = 14 + i * (card_w + gap);
        L->cards[i] = (SDL_Rect){cx, ry1, card_w, 70};
    }
    L->show_hint = 0;
}

typedef struct {
    MobId id;
    int count;
    uint8_t faction;
    uint8_t unit_type;
    uint8_t is_king;
    float mean_stamina;
    float mean_morale;
} UiRosterCard;

/* Single O(N) pass roster collection (64x faster than scanning per-mob!) */
static int ui_collect_roster(World *w, uint8_t filter_faction, UiRosterCard *out, int max_cards) {
    const Swarm *sw = world_swarm(w);
    if (!sw) return 0;
    int cnt[64] = {0};
    uint8_t fac[64] = {0}, ut[64] = {0}, king[64] = {0};
    float stam[64] = {0}, pan[64] = {0};
    for (size_t i = 0; i < sw->count; ++i) {
        if (sw->state[i] == AGENT_DEAD) continue;
        MobId m = world_agent_mob(w, i);
        if (m < 0 || m >= 64) continue;
        if (cnt[m] == 0) {
            fac[m] = sw->faction[i];
            ut[m]  = sw->unit_type[i];
        }
        if (sw->role[i] == ROLE_KING) king[m] = 1;
        stam[m] += sw->stamina[i];
        pan[m]  += sw->panic[i];
        cnt[m]++;
    }
    int n = 0;
    for (int m = 0; m < 64 && n < max_cards; ++m) {
        if (cnt[m] == 0 || !mob_alive(w, m)) continue;
        if (filter_faction != 0 && fac[m] != filter_faction) continue;
        out[n].id = m;
        out[n].count = cnt[m];
        out[n].faction = fac[m];
        out[n].unit_type = ut[m];
        out[n].is_king = king[m];
        out[n].mean_stamina = stam[m] / (float)cnt[m];
        float mor = 1.0f - (pan[m] / (float)cnt[m]);
        out[n].mean_morale = mor < 0.0f ? 0.0f : (mor > 1.0f ? 1.0f : mor);
        n++;
    }
    return n;
}

#define MAX_SELECTED_MOBS 16

typedef struct {
    MobId ids[MAX_SELECTED_MOBS];
    int count;
} MobSel;

static void mobsel_clear(MobSel *s) { s->count = 0; }

static int mobsel_has(const MobSel *s, MobId id) {
    for (int i = 0; i < s->count; ++i) if (s->ids[i] == id) return 1;
    return 0;
}

static void mobsel_add(MobSel *s, MobId id) {
    if (id == MOB_NONE || mobsel_has(s, id) || s->count >= MAX_SELECTED_MOBS) return;
    s->ids[s->count++] = id;
}

static void mobsel_toggle(MobSel *s, MobId id) {
    if (id == MOB_NONE) return;
    for (int i = 0; i < s->count; ++i) {
        if (s->ids[i] == id) {
            s->ids[i] = s->ids[--s->count];
            return;
        }
    }
    mobsel_add(s, id);
}

static void mobsel_set_one(MobSel *s, MobId id) {
    s->count = 0;
    if (id != MOB_NONE) s->ids[s->count++] = id;
}

static int mob_centroid_info(World *w, MobId id, float *cx, float *cy, float *rad, uint8_t *faction) {
    const Swarm *sw = world_swarm(w);
    if (!sw || id == MOB_NONE || !mob_alive(w, id)) return 0;
    float sx = 0.0f, sy = 0.0f;
    int n = 0;
    uint8_t fac = 0;
    for (size_t i = 0; i < sw->count; ++i) {
        if (world_agent_mob(w, i) == id && sw->state[i] != AGENT_DEAD) {
            if (n == 0) fac = sw->faction[i];
            sx += sw->x[i];
            sy += sw->y[i];
            n++;
        }
    }
    if (n == 0) return 0;
    float mx = sx / (float)n;
    float my = sy / (float)n;
    float max_r2 = 100.0f;
    for (size_t i = 0; i < sw->count; ++i) {
        if (world_agent_mob(w, i) == id && sw->state[i] != AGENT_DEAD) {
            float dx = sw->x[i] - mx;
            float dy = sw->y[i] - my;
            float d2 = dx * dx + dy * dy;
            if (d2 > max_r2) max_r2 = d2;
        }
    }
    if (cx) *cx = mx;
    if (cy) *cy = my;
    if (rad) *rad = sqrtf(max_r2) + 6.0f;
    if (faction) *faction = fac;
    return n;
}

static void mobsel_prune(World *w, MobSel *s, uint8_t req_faction) {
    int dst = 0;
    for (int i = 0; i < s->count; ++i) {
        uint8_t fac = 0;
        if (mob_centroid_info(w, s->ids[i], NULL, NULL, NULL, &fac) > 0 &&
            (req_faction == 0 || fac == req_faction)) {
            s->ids[dst++] = s->ids[i];
        }
    }
    s->count = dst;
}

static int mob_find_wego_order(World *w, MobId id, WegoOrder *out) {
    int oc = world_wego_order_count(w);
    for (int k = 0; k < oc; ++k) {
        WegoOrder o;
        if (world_wego_order_info(w, k, &o) && o.active && o.mob_id == id) {
            if (out) *out = o;
            return 1;
        }
    }
    return 0;
}

static int mob_has_wego_order(World *w, MobId id) {
    return mob_find_wego_order(w, id, NULL);
}

static int mob_detailed_stats(World *w, MobId id, int *out_act, int *out_rt, int *out_dead,
                              float *out_morale, float *out_stamina,
                              uint8_t *out_fac, uint8_t *out_ut, int *out_king) {
    const Swarm *sw = world_swarm(w);
    if (!sw || id == MOB_NONE || !mob_alive(w, id)) return 0;
    int act = 0, rt = 0, dead = 0, has_king = 0;
    float panic_sum = 0.0f, stam_sum = 0.0f;
    uint8_t fac = 0, ut = 0;
    for (size_t i = 0; i < sw->count; ++i) {
        if (world_agent_mob(w, i) != id) continue;
        if (act + rt + dead == 0) {
            fac = sw->faction[i];
            ut = sw->unit_type[i];
        }
        if (sw->role[i] == ROLE_KING) has_king = 1;
        if (sw->state[i] == AGENT_DEAD) {
            dead++;
        } else {
            if (sw->state[i] == AGENT_ROUTING) rt++;
            else act++;
            panic_sum += sw->panic[i];
            stam_sum += sw->stamina[i];
        }
    }
    int live = act + rt;
    if (out_act) *out_act = act;
    if (out_rt) *out_rt = rt;
    if (out_dead) *out_dead = dead;
    if (out_morale) *out_morale = live > 0 ? fmaxf(0.0f, fminf(1.0f, 1.0f - panic_sum / (float)live)) : 0.0f;
    if (out_stamina) *out_stamina = live > 0 ? fmaxf(0.0f, fminf(1.0f, stam_sum / (float)live)) : 0.0f;
    if (out_fac) *out_fac = fac;
    if (out_ut) *out_ut = ut;
    if (out_king) *out_king = has_king;
    return live;
}

/* Banner-first picking in screen space (matching repelled NATO banner layout), falling back to nearest soldier. */
static MobId pick_mob_at(World *w, const Camera *cam, int sx, int sy, uint8_t req_faction) {
    MobId best_banner = MOB_NONE;
    float best_bd2 = 28.0f * 28.0f;
    BannerLayout banners[SCENE_MAX_BANNERS];
    int bn = scene_compute_banner_layout(w, cam ? cam->scale : 1.0f, banners, SCENE_MAX_BANNERS);
    for (int b = 0; b < bn; ++b) {
        if (banners[b].mob_id == MOB_NONE) continue;
        if (req_faction != 0 && banners[b].faction != req_faction) continue;
        float bsx = world_to_screen_x(cam, banners[b].bx);
        float bsy = world_to_screen_y(cam, banners[b].by);
        float dx = (float)sx - bsx;
        float dy = (float)sy - bsy;
        float d2 = dx * dx + dy * dy;
        if (d2 < best_bd2) {
            best_bd2 = d2;
            best_banner = banners[b].mob_id;
        }
    }
    if (best_banner != MOB_NONE) return best_banner;

    float wx = screen_to_world_x(cam, (float)sx);
    float wy = screen_to_world_y(cam, (float)sy);
    const Swarm *sw = world_swarm(w);
    if (!sw) return MOB_NONE;
    MobId best_mob = MOB_NONE;
    float best_d2 = 24.0f * 24.0f;
    for (size_t i = 0; i < sw->count; ++i) {
        if (sw->state[i] == AGENT_DEAD) continue;
        if (req_faction != 0 && sw->faction[i] != req_faction) continue;
        float dx = sw->x[i] - wx;
        float dy = sw->y[i] - wy;
        float d2 = dx * dx + dy * dy;
        if (d2 < best_d2) {
            best_d2 = d2;
            best_mob = world_agent_mob(w, i);
        }
    }
    return best_mob;
}

static float estimate_order_eta_turns(float dist, float reach_px, float v_eff, float delay_s) {
    if (v_eff <= 1.0e-3f) return 1.0f;
    float eta;
    if (dist <= reach_px) {
        eta = ((delay_s > 0.0f ? delay_s : 0.0f) + dist / v_eff) / 4.0f;
    } else {
        eta = 1.0f + (dist - reach_px) / (v_eff * 4.0f);
    }
    if (eta < 0.1f) eta = 0.1f;
    return eta;
}

static void draw_ghost_formation_sdl(SDL_Renderer *r, Camera *cam,
                                     float ox, float oy, Vec2 anchor, float facing_rad,
                                     int shape, float frontage_m, int target_ranks, float S,
                                     float reach_px,
                                     uint8_t cr, uint8_t cg, uint8_t cb) {
    /* 1-turn reach movement arrow: solid/bright up to reach_px (with tick/ring), dashed/faded beyond */
    float dx = anchor.x - ox;
    float dy = anchor.y - oy;
    float dist = sqrtf(dx * dx + dy * dy);
    if (dist > 6.0f) {
        float ux = dx / dist, uy = dy / dist;
        float px = -uy, py = ux;
        float solid_end = (reach_px > 0.0f && reach_px < dist) ? reach_px : dist;
        SDL_SetRenderDrawColor(r, cr, cg, cb, 235);
        if (solid_end > 2.0f) {
            render_segment(r, cam, ox, oy, ox + ux * solid_end, oy + uy * solid_end);
        }
        if (reach_px > 0.0f && dist > reach_px + 4.0f) {
            float mx = ox + ux * reach_px;
            float my = oy + uy * reach_px;
            render_ring_sdl(r, cam, mx, my, 4.8f, 1.6f, cr, cg, cb);
            SDL_SetRenderDrawColor(r, 255, 224, 90, 245);
            render_segment(r, cam, mx - px * 6.5f, my - py * 6.5f,
                           mx + px * 6.5f, my + py * 6.5f);
            SDL_SetRenderDrawColor(r, cr, cg, cb, 115);
            float seg = 9.0f;
            for (float t = reach_px + 4.0f; t < dist - 6.0f; t += seg * 1.85f) {
                float t1 = t + seg;
                if (t1 > dist - 4.0f) t1 = dist - 4.0f;
                render_segment(r, cam, ox + ux * t, oy + uy * t, ox + ux * t1, oy + uy * t1);
            }
        }
    }
    SDL_SetRenderDrawColor(r, cr, cg, cb, 220);
    /* Formation footprint */
    float fx = cosf(facing_rad), fy = sinf(facing_rad);
    float rx = -fy, ry = fx;
    float hw = (frontage_m > 1.0f ? 0.5f * frontage_m : 4.5f) * S;
    float hd = (target_ranks > 0 ? (float)target_ranks * 0.65f : 2.4f) * S;
    if (shape == FORM_WEDGE) {
        float tipx = anchor.x + fx * 6.0f, tipy = anchor.y + fy * 6.0f;
        float lx = anchor.x - fx * hd - rx * hw * 0.7f, ly = anchor.y - fy * hd - ry * hw * 0.7f;
        float rpx = anchor.x - fx * hd + rx * hw * 0.7f, rpy = anchor.y - fy * hd + ry * hw * 0.7f;
        render_segment(r, cam, tipx, tipy, lx, ly);
        render_segment(r, cam, tipx, tipy, rpx, rpy);
        render_segment(r, cam, lx, ly, rpx, rpy);
    } else if (shape == FORM_RING) {
        render_ring_sdl(r, cam, anchor.x, anchor.y, fmaxf(16.0f, hw * 0.6f), 2.0f, cr, cg, cb);
    } else if (shape == FORM_SQUARE) {
        float sr = fmaxf(16.0f, hw * 0.55f);
        float c0x = anchor.x + fx * sr - rx * sr, c0y = anchor.y + fy * sr - ry * sr;
        float c1x = anchor.x + fx * sr + rx * sr, c1y = anchor.y + fy * sr + ry * sr;
        float c2x = anchor.x - fx * sr + rx * sr, c2y = anchor.y - fy * sr + ry * sr;
        float c3x = anchor.x - fx * sr - rx * sr, c3y = anchor.y - fy * sr - ry * sr;
        render_segment(r, cam, c0x, c0y, c1x, c1y);
        render_segment(r, cam, c1x, c1y, c2x, c2y);
        render_segment(r, cam, c2x, c2y, c3x, c3y);
        render_segment(r, cam, c3x, c3y, c0x, c0y);
    } else {
        float lx = anchor.x - rx * hw, ly = anchor.y - ry * hw;
        float rpx = anchor.x + rx * hw, rpy = anchor.y + ry * hw;
        float blx = lx - fx * hd, bly = ly - fy * hd;
        float brx = rpx - fx * hd, bry = rpy - fy * hd;
        render_segment(r, cam, lx, ly, rpx, rpy);
        render_segment(r, cam, lx, ly, blx, bly);
        render_segment(r, cam, rpx, rpy, brx, bry);
        render_segment(r, cam, blx, bly, brx, bry);
    }
    /* Crisp gold facing arrow */
    float ax = anchor.x + fx * 16.0f, ay = anchor.y + fy * 16.0f;
    SDL_SetRenderDrawColor(r, 255, 224, 90, 255);
    render_segment(r, cam, anchor.x, anchor.y, ax, ay);
    render_segment(r, cam, ax, ay, ax - fx * 6.0f + rx * 4.5f, ay - fy * 6.0f + ry * 4.5f);
    render_segment(r, cam, ax, ay, ax - fx * 6.0f - rx * 4.5f, ay - fy * 6.0f - ry * 4.5f);
}

static Vec2 clamp_to_deploy_zone(const World *w, uint8_t fac, float x, float y) {
    Region z;
    world_deploy_zone(w, fac, &z);
    float pad = 14.0f;
    float x0 = z.x + pad, x1 = z.x + z.w - pad;
    float y0 = z.y + pad, y1 = z.y + z.h - pad;
    if (x < x0) x = x0;
    if (x > x1) x = x1;
    if (y < y0) y = y0;
    if (y > y1) y = y1;
    return vec2(x, y);
}

static void deploy_reslot_selected(World *w, const MobSel *sel, uint8_t fac,
                                   int shape, int ranks, int drill) {
    if (!w || !sel || sel->count <= 0) return;
    float def_face = (fac == 1) ? 0.0f : 3.14159265f;
    for (int si = 0; si < sel->count; ++si) {
        MobId mid = sel->ids[si];
        Vec2 anchor = vec2(0.0f, 0.0f);
        float facing = def_face;
        float frontage_m = 0.0f;
        int cur_shape = shape, cur_ranks = ranks;
        float cur_sp = 0.80f;
        if (!mob_formation_info(w, mid, &anchor, &facing, &cur_shape, &frontage_m, &cur_ranks, &cur_sp)) {
            float cx = 0.0f, cy = 0.0f;
            if (mob_centroid_info(w, mid, &cx, &cy, NULL, NULL) <= 0) continue;
            anchor = vec2(cx, cy);
        }
        float sp = (shape == FORM_WEDGE) ? 1.00f : 0.80f;
        mob_set_doctrine(w, mid, drill);
        mob_set_formation_flex(w, mid, (drill == DRILL_ELASTIC_HOLD) ? 5.0f : 0.0f);
        anchor = world_clamp_formation_in_zone(w, fac, mid, anchor, facing, shape, frontage_m, ranks, sp, 2.5f, 1.5f);
        mob_deploy_formation(w, mid, anchor, facing, shape, frontage_m, ranks, sp);
    }
}

static void player_try_split_selected(World *w, MobSel *sel, int mode,
                                      char *toast_text, size_t toast_cap,
                                      int *toast_kind, float *toast_timer) {
    if (!w || !sel || sel->count != 1) {
        if (toast_text) snprintf(toast_text, toast_cap, "Select 1 friendly unit to Split [U]");
        if (toast_kind) *toast_kind = 0;
        if (toast_timer) *toast_timer = 2.5f;
        return;
    }
    MobId mid = sel->ids[0];
    int cd = mob_reorg_cooldown_turns(w, mid);
    if (cd > 0) {
        if (toast_text) snprintf(toast_text, toast_cap, "Unit #%d on reorganize cooldown (%dt left)", (int)mid, cd);
        if (toast_kind) *toast_kind = 0;
        if (toast_timer) *toast_timer = 2.8f;
        return;
    }
    int act = 0, is_king = 0;
    uint8_t ut = UNIT_INFANTRY;
    mob_detailed_stats(w, mid, &act, NULL, NULL, NULL, NULL, NULL, &ut, &is_king);
    if (is_king || mob_formation_shape(w, mid) == FORM_RING) {
        if (toast_text) snprintf(toast_text, toast_cap, "Cannot split Royal King or Royal Guard");
        if (toast_kind) *toast_kind = 0;
        if (toast_timer) *toast_timer = 2.8f;
        return;
    }
    if (act < MOB_SPLIT_MIN_ACTIVE) {
        if (toast_text) snprintf(toast_text, toast_cap, "Need at least %d active soldiers to split (%d)",
                                 MOB_SPLIT_MIN_ACTIVE, act);
        if (toast_kind) *toast_kind = 0;
        if (toast_timer) *toast_timer = 2.8f;
        return;
    }
    MobId nid = mob_split_half(w, mid, mode);
    if (nid == MOB_NONE) {
        if (toast_text) snprintf(toast_text, toast_cap, "Unable to split unit #%d", (int)mid);
        if (toast_kind) *toast_kind = 0;
        if (toast_timer) *toast_timer = 2.5f;
        return;
    }
    mobsel_add(sel, nid);
    const char *ut_str = (ut == UNIT_CAVALRY) ? "CAV" : (ut == UNIT_ARCHER ? "ARC" : "INF");
    if (toast_text) {
        snprintf(toast_text, toast_cap, "Split %s #%d -> #%d & #%d (%s)",
                 ut_str, (int)mid, (int)mid, (int)nid,
                 mode == MOB_SPLIT_MODE_ECHELON ? "Echelon" : "Wings");
    }
    if (toast_kind) *toast_kind = 0;
    if (toast_timer) *toast_timer = 3.2f;
}

static void player_try_merge_selected(World *w, MobSel *sel,
                                      char *toast_text, size_t toast_cap,
                                      int *toast_kind, float *toast_timer) {
    if (!w || !sel || sel->count != 2) {
        if (toast_text) snprintf(toast_text, toast_cap, "Select 2 adjacent same-type units to Merge [M]");
        if (toast_kind) *toast_kind = 0;
        if (toast_timer) *toast_timer = 2.5f;
        return;
    }
    MobId a = sel->ids[0], b = sel->ids[1];
    int act_a = 0, act_b = 0;
    uint8_t ut_a = 0, ut_b = 0;
    mob_detailed_stats(w, a, &act_a, NULL, NULL, NULL, NULL, NULL, &ut_a, NULL);
    mob_detailed_stats(w, b, &act_b, NULL, NULL, NULL, NULL, NULL, &ut_b, NULL);
    MobId dst = (act_a >= act_b) ? a : b;
    MobId src = (dst == a) ? b : a;
    float max_dist_m = (world_wego_phase(w) == WEGO_DEPLOY) ? 0.0f : 22.0f;

    if (ut_a != ut_b) {
        if (toast_text) snprintf(toast_text, toast_cap, "Cannot merge: units must share the same unit type");
        if (toast_kind) *toast_kind = 0;
        if (toast_timer) *toast_timer = 2.8f;
        return;
    }
    int cd = mob_reorg_cooldown_turns(w, dst);
    int cd2 = mob_reorg_cooldown_turns(w, src);
    if (cd2 > cd) cd = cd2;
    if (cd > 0) {
        if (toast_text) snprintf(toast_text, toast_cap, "Cannot merge: reorganize cooldown (%dt left)", cd);
        if (toast_kind) *toast_kind = 0;
        if (toast_timer) *toast_timer = 2.8f;
        return;
    }
    if (!mob_can_merge(w, dst, src, max_dist_m)) {
        if (toast_text) snprintf(toast_text, toast_cap, "Cannot merge: units must be adjacent (<=22m) & non-Royal");
        if (toast_kind) *toast_kind = 0;
        if (toast_timer) *toast_timer = 2.8f;
        return;
    }
    if (mob_merge_tactical(w, dst, src, max_dist_m) == MOB_NONE) {
        if (toast_text) snprintf(toast_text, toast_cap, "Unable to merge units #%d & #%d", (int)dst, (int)src);
        if (toast_kind) *toast_kind = 0;
        if (toast_timer) *toast_timer = 2.5f;
        return;
    }
    mobsel_set_one(sel, dst);
    const char *ut_str = (ut_a == UNIT_CAVALRY) ? "CAV" : (ut_a == UNIT_ARCHER ? "ARC" : "INF");
    if (toast_text) {
        snprintf(toast_text, toast_cap, "Merged %s #%d into #%d (%d active)",
                 ut_str, (int)src, (int)dst, act_a + act_b);
    }
    if (toast_kind) *toast_kind = 0;
    if (toast_timer) *toast_timer = 3.2f;
}

static void enter_wego_deploy(World *w, int *paused, int *wego_turn, int *wego_steps_left,
                              int wego_ai_vs_ai, const GeneralSlot *b_gen, const GeneralSlot *r_gen) {
    *paused = 1;
    *wego_turn = 0;
    *wego_steps_left = 0;
    world_wego_clear_orders(w, 0);
    world_wego_set_phase(w, WEGO_DEPLOY, 0, 0);
    general_slot_deploy(w, 2, r_gen);
    if (wego_ai_vs_ai) {
        general_slot_deploy(w, 1, b_gen);
    } else {
        general_slot_build_hierarchy(w, 1, b_gen);
    }
}

static void handle_wego_commit_action(World *w, MobSel *sel,
                                      int *paused, float *accumulator,
                                      int *wego_turn, int *wego_steps_left,
                                      int wego_ai_vs_ai, int wego_hotseat,
                                      const GeneralSlot *b_gen, const GeneralSlot *r_gen,
                                      int *turn_start_bd, int *turn_start_rd) {
    int wph = world_wego_phase(w);
    if (wph == WEGO_DEPLOY) {
        if (world_cmd_faction_count(w, 1) == 0) general_slot_build_hierarchy(w, 1, b_gen);
        if (world_cmd_faction_count(w, 2) == 0) general_slot_build_hierarchy(w, 2, r_gen);
        *wego_turn = 1;
        if (wego_ai_vs_ai) {
            int a1, r1, a2, r2;
            world_faction_stats(w, 1, &a1, &r1, turn_start_bd);
            world_faction_stats(w, 2, &a2, &r2, turn_start_rd);
            world_wego_clear_orders(w, 0);
            general_slot_plan(w, 1, b_gen);
            general_slot_plan(w, 2, r_gen);
            world_wego_commit(w);
            *wego_steps_left = 400;
            world_wego_set_phase(w, WEGO_RESOLVE, *wego_turn, *wego_steps_left);
            *paused = 0;
            *accumulator = 0.0f;
        } else {
            world_wego_clear_orders(w, 0);
            world_wego_set_phase(w, WEGO_PLAN_BLUE, *wego_turn, 0);
            *paused = 1;
            *accumulator = 0.0f;
        }
        return;
    }
    if (wego_ai_vs_ai && (wph == WEGO_PLAN_BLUE || wph == WEGO_PLAN_RED)) {
        int a1, r1, a2, r2;
        world_faction_stats(w, 1, &a1, &r1, turn_start_bd);
        world_faction_stats(w, 2, &a2, &r2, turn_start_rd);
        world_wego_clear_orders(w, 0);
        general_slot_plan(w, 1, b_gen);
        general_slot_plan(w, 2, r_gen);
        world_wego_commit(w);
        *wego_steps_left = 400;
        world_wego_set_phase(w, WEGO_RESOLVE, *wego_turn, *wego_steps_left);
        *paused = 0;
        *accumulator = 0.0f;
    } else if (wph == WEGO_PLAN_BLUE && wego_hotseat) {
        world_wego_set_phase(w, WEGO_PLAN_RED, *wego_turn, 0);
        mobsel_clear(sel);
    } else if (wph == WEGO_PLAN_BLUE || wph == WEGO_PLAN_RED) {
        int a1, r1, a2, r2;
        world_faction_stats(w, 1, &a1, &r1, turn_start_bd);
        world_faction_stats(w, 2, &a2, &r2, turn_start_rd);
        if (!wego_hotseat && wph == WEGO_PLAN_BLUE) {
            world_wego_clear_orders(w, 2);
            general_slot_plan(w, 2, r_gen);
        }
        world_wego_commit(w);
        *wego_steps_left = 400;
        world_wego_set_phase(w, WEGO_RESOLVE, *wego_turn, *wego_steps_left);
        *paused = 0;
        *accumulator = 0.0f;
    }
}

int main(int argc, char **argv) {
    Cli cli;
    if (!parse_cli(argc, argv, &cli)) return argc > 1 ? 1 : 0;
    if (cli.bench) return run_bench();
    if (cli.record) return run_record(&cli);
    if (cli.shot) return run_shot(&cli);
    if (cli.headless) return run_headless(&cli);

    SDL_Window *window = NULL;
    SDL_Renderer *renderer = NULL;
    TTF_Font *font_sm = NULL;
    TTF_Font *font_md = NULL;
    Camera *world_camera = NULL;
    GlyphAtlas *atlas_sm = NULL;
    GlyphAtlas *atlas_md = NULL;
    StudioRenderer *studio = NULL;
    VfxSystem vfx;
    vfx_init(&vfx);
    World *world = NULL;
    Scenario *scenario = NULL;
    FILE *perf_csv = NULL;
    const char *shot_env = getenv("SWARM_SCREENSHOT");
    int shot_taken = 0;
    int win_w = DEFAULT_WIN_WIDTH;
    int win_h = DEFAULT_WIN_HEIGHT;
    bool curr_keys[SDL_NUM_SCANCODES] = {0};
    bool prev_keys[SDL_NUM_SCANCODES] = {0};
    bool show_debug = false;
    int rc = 1;
    uint32_t perf_frames = 0;
    uint32_t perf_stat_frames = 0;
    uint32_t perf_max_substeps = 0;
    double perf_sum_fps = 0.0;
    double perf_sum_dt_ms = 0.0;
    double perf_sum_substeps = 0.0;
    float perf_min_fps = 1.0e9f;
    float perf_max_frame_ms = 0.0f;
    uint32_t perf_start_ms = 0;
    char scenario_name[32];
    MobSel sel;
    mobsel_clear(&sel);
    int paused = 0;
    int step_once = 0;
    int dragging = 0;
    float drag_x0 = 0.0f, drag_y0 = 0.0f, drag_x1 = 0.0f, drag_y1 = 0.0f;
    int panning = 0;
    int pan_last_x = 0, pan_last_y = 0;
    int sim_step = 0;
    float sim_mul = 1.0f;
    int wego_mode = cli.wego;
    int wego_hotseat = 0;
    int wego_ai_vs_ai = cli.ai_vs_ai;
    int wego_auto_advance = cli.ai_vs_ai;
    int wego_turn = 1;
    int wego_steps_left = 0;
    int wego_shape = FORM_LINE;
    int wego_drill = DRILL_YIELD;
    int wego_ranks = 4;
    int wego_delay_idx = 0;
    GeneralSlot wego_blue_gen = cli.blue_gen;
    GeneralSlot wego_red_gen  = cli.red_gen;
    int rdragging = 0;
    float rdrag_x0 = 0.0f, rdrag_y0 = 0.0f, rdrag_x1 = 0.0f, rdrag_y1 = 0.0f;
    const float wego_delays[3] = {0.0f, 1.5f, 3.0f};
    int turn_start_bd = 0, turn_start_rd = 0;
    char toast_text[128] = {0};
    float toast_timer = 0.0f;
    int toast_kind = 0; /* 0 = neutral turn summary, 1 = blue victory, 2 = red victory */

    snprintf(scenario_name, sizeof(scenario_name), "%s", default_scenario(&cli));

    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        SDL_Log("SDL_Init failed: %s", SDL_GetError());
        return 1;
    }
    if (TTF_Init() == -1) {
        SDL_Log("TTF_Init failed: %s", TTF_GetError());
        SDL_Quit();
        return 1;
    }
    font_sm = open_ui_font(FONT_SIZE_SM);
    font_md = open_ui_font(FONT_SIZE_MD);
    if (!font_sm || !font_md) {
        SDL_Log("Failed to load font: %s", TTF_GetError());
        goto cleanup;
    }
    window = SDL_CreateWindow(
        "SWARM — Ancient Tactical Warfare",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        DEFAULT_WIN_WIDTH, DEFAULT_WIN_HEIGHT,
        SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE
    );
    if (!window) {
        SDL_Log("Window creation failed: %s", SDL_GetError());
        goto cleanup;
    }
    SDL_SetWindowMinimumSize(window, MIN_WIN_WIDTH, MIN_WIN_HEIGHT);
    SDL_GetWindowSize(window, &win_w, &win_h);

    Uint32 renderer_flags = SDL_RENDERER_ACCELERATED;
    const char *novsync = getenv("SWARM_NOVSYNC");
    if (!(novsync && novsync[0] == '1')) renderer_flags |= SDL_RENDERER_PRESENTVSYNC;
    renderer = SDL_CreateRenderer(window, -1, renderer_flags);
    if (!renderer) renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
    if (!renderer) {
        SDL_Log("Renderer creation failed: %s", SDL_GetError());
        goto cleanup;
    }

    world_camera = camera_create((float)WORLD_WIDTH * 0.5f, (float)WORLD_HEIGHT * 0.5f, CAMERA_SPEED, 1.0f);
    atlas_sm = glyphatlas_create(renderer, font_sm, (uint16_t)33, (uint16_t)126);
    atlas_md = glyphatlas_create(renderer, font_md, (uint16_t)33, (uint16_t)126);
    studio   = studio_renderer_create(renderer);
    if (!world_camera || !atlas_sm || !atlas_md || !studio) {
        fprintf(stderr, "Failed to create view\n");
        goto cleanup;
    }
    camera_fit_world(world_camera, win_w, win_h, UI_TOP_H, UI_BOT_H);
    world = world_create(4096, 1024);
    if (!world) goto cleanup;
    world_seed(world, cli.seed);
    scenario = scenario_begin(world, scenario_name, cli.seed);
    if (!scenario) goto cleanup;
    world_set_skip_metrics(world, 1);
    world_set_fast_open_flow(world, 1);
    {
        UiRosterCard init_cards[UI_MAX_CARDS];
        int n0 = ui_collect_roster(world, 1, init_cards, UI_MAX_CARDS);
        if (n0 > 0) mobsel_set_one(&sel, init_cards[0].id);
    }
    if (wego_mode) {
        enter_wego_deploy(world, &paused, &wego_turn, &wego_steps_left,
                          wego_ai_vs_ai, &wego_blue_gen, &wego_red_gen);
        if (wego_ai_vs_ai) {
            snprintf(toast_text, sizeof(toast_text),
                     "AI vs AI: Blue %s vs Red %s  —  Press [Enter] to start",
                     general_slot_name(&wego_blue_gen), general_slot_name(&wego_red_gen));
            toast_kind = 0;
            toast_timer = 5.0f;
        }
    }

    const char *log_path = getenv("SWARM_LOG");
    if (log_path && log_path[0]) {
        perf_csv = fopen(log_path, "w");
        if (!perf_csv) fprintf(stderr, "Failed to open perf log %s\n", log_path);
        else fprintf(perf_csv, "frame,t_ms,dt_ms,fps,substeps,warmup\n");
    }
    float run_seconds = 0.0f;
    const char *seconds_env = getenv("SWARM_SECONDS");
    if (seconds_env && seconds_env[0]) run_seconds = strtof(seconds_env, NULL);

    /* Optional fast-forward / camera framing for capturing dramatic mid-battle frames */
    const char *ff_env = getenv("SWARM_FASTFORWARD");
    if (ff_env && ff_env[0]) {
        int ff_steps = atoi(ff_env);
        if (wego_mode && wego_ai_vs_ai) {
            paused = 0;
            wego_auto_advance = 1;
            toast_timer = 0.0f;
            world_wego_clear_orders(world, 0);
            general_slot_plan(world, 1, &wego_blue_gen);
            general_slot_plan(world, 2, &wego_red_gen);
            world_wego_commit(world);
            wego_steps_left = 400;
            world_wego_set_phase(world, WEGO_RESOLVE, wego_turn, wego_steps_left);
        }
        for (int fs = 0; fs < ff_steps; ++fs) {
            world_step(world);
            scenario_after_step(scenario, world, sim_step++);
            if ((fs & 3) == 0) vfx_update(&vfx, world, 0.025f, 1);
            if (wego_mode && wego_ai_vs_ai) {
                wego_steps_left--;
                if (wego_steps_left <= 0) {
                    wego_turn++;
                    world_wego_clear_orders(world, 0);
                    general_slot_plan(world, 1, &wego_blue_gen);
                    general_slot_plan(world, 2, &wego_red_gen);
                    world_wego_commit(world);
                    wego_steps_left = 400;
                    world_wego_set_phase(world, WEGO_RESOLVE, wego_turn, wego_steps_left);
                }
            }
        }
    }
    const char *zoom_env = getenv("SWARM_ZOOM");
    if (zoom_env && zoom_env[0]) {
        float z = strtof(zoom_env, NULL);
        if (z >= MIN_SCALE && z <= MAX_SCALE) {
            world_camera->target_scale = world_camera->scale = z;
        }
    }
    const char *cx_env = getenv("SWARM_CAM_X");
    const char *cy_env = getenv("SWARM_CAM_Y");
    if (cx_env && cx_env[0]) world_camera->target_x = world_camera->x = strtof(cx_env, NULL);
    if (cy_env && cy_env[0]) world_camera->target_y = world_camera->y = strtof(cy_env, NULL);

    /* Pre-warm baked 1200x900 diorama terrain before starting the interactive loop (zero frame-1 hitch) */
    (void)scene_get_baked_terrain(world, WIN_WIDTH, WIN_HEIGHT, NULL);

    bool running = true;
    SDL_Event event;
    uint32_t last_tick = SDL_GetTicks();
    float accumulator = 0.0f;
    PortraitMoodTracker blue_mood_tr;
    PortraitMoodTracker red_mood_tr;
    memset(&blue_mood_tr, 0, sizeof(blue_mood_tr));
    memset(&red_mood_tr, 0, sizeof(red_mood_tr));

    while (running) {
        int wph_ev = world_wego_phase(world);
        uint8_t active_fac = (wego_mode && wph_ev == WEGO_PLAN_RED) ? 2 : 1;
        uint8_t enemy_fac  = (active_fac == 1) ? 2 : 1;
        mobsel_prune(world, &sel, active_fac);

        while (SDL_PollEvent(&event)) {
            switch (event.type) {
                case SDL_QUIT:
                    running = false;
                    break;
                case SDL_WINDOWEVENT:
                    if (event.window.event == SDL_WINDOWEVENT_SIZE_CHANGED ||
                        event.window.event == SDL_WINDOWEVENT_RESIZED) {
                        win_w = event.window.data1;
                        win_h = event.window.data2;
                        camera_set_viewport(world_camera, win_w, win_h);
                    }
                    break;
                case SDL_KEYDOWN:
                    curr_keys[event.key.keysym.scancode] = true;
                    break;
                case SDL_KEYUP:
                    curr_keys[event.key.keysym.scancode] = false;
                    break;
                case SDL_MOUSEWHEEL: {
                    int mx = 0, my = 0;
                    SDL_GetMouseState(&mx, &my);
                    if (my >= UI_TOP_H && my < win_h - UI_BOT_H && event.wheel.y != 0) {
                        float factor = (event.wheel.y > 0) ? 1.15f : (1.0f / 1.15f);
                        camera_zoom_at(world_camera, (float)mx, (float)my, factor);
                    }
                    break;
                }
                case SDL_MOUSEBUTTONDOWN: {
                    int mx = event.button.x, my = event.button.y;
                    SDL_Keymod kmod = SDL_GetModState();
                    int shift_held = (kmod & KMOD_SHIFT) != 0;
                    int alt_held   = (kmod & KMOD_ALT) != 0;

                    if (event.button.button == SDL_BUTTON_MIDDLE ||
                        (event.button.button == SDL_BUTTON_LEFT && alt_held &&
                         my >= UI_TOP_H && my < win_h - UI_BOT_H)) {
                        panning = 1;
                        pan_last_x = mx;
                        pan_last_y = my;
                    } else if (event.button.button == SDL_BUTTON_RIGHT) {
                        if (my < UI_TOP_H || my >= win_h - UI_BOT_H) break;
                        int wph = world_wego_phase(world);
                        if (sel.count > 0 &&
                            (!wego_mode || wph == WEGO_DEPLOY || wph == WEGO_PLAN_BLUE || wph == WEGO_PLAN_RED)) {
                            rdragging = 1;
                            rdrag_x0 = rdrag_x1 = (float)mx;
                            rdrag_y0 = rdrag_y1 = (float)my;
                        }
                    } else if (event.button.button == SDL_BUTTON_LEFT) {
                        UiRosterCard cards[UI_MAX_CARDS];
                        int wph = world_wego_phase(world);
                        uint8_t fac_filter = (wego_mode && wph == WEGO_PLAN_RED) ? 2 : 1;
                        int ncards = ui_collect_roster(world, fac_filter, cards, UI_MAX_CARDS);
                        UiLayout L;
                        ui_compute_layout(win_w, win_h, wego_mode, wego_ai_vs_ai, ncards, &L);

                        if (my < UI_TOP_H) {
                            /* Top Bar playback speed controls */
                            if (!wego_mode || wph == WEGO_RESOLVE) {
                                if (ui_in_sdl_rect(mx, my, L.btn_pause)) {
                                    paused = !paused;
                                    accumulator = 0.0f;
                                } else if (ui_in_sdl_rect(mx, my, L.btn_sp05)) {
                                    sim_mul = 0.5f;
                                } else if (ui_in_sdl_rect(mx, my, L.btn_sp10)) {
                                    sim_mul = 1.0f;
                                } else if (ui_in_sdl_rect(mx, my, L.btn_sp20)) {
                                    sim_mul = 2.0f;
                                }
                            }
                            break;
                        }
                        if (my >= win_h - UI_BOT_H) {
                            for (int ci = 0; ci < L.ncards; ++ci) {
                                if (ui_in_sdl_rect(mx, my, L.cards[ci])) {
                                    if (shift_held) mobsel_toggle(&sel, cards[ci].id);
                                    else            mobsel_set_one(&sel, cards[ci].id);
                                    if (event.button.clicks >= 2) {
                                        float cx = 0.0f, cy = 0.0f;
                                        if (mob_centroid_info(world, cards[ci].id, &cx, &cy, NULL, NULL) > 0) {
                                            world_camera->target_x = cx;
                                            world_camera->target_y = cy;
                                            camera_clamp(world_camera);
                                        }
                                    }
                                }
                            }
                            if (wego_mode && !wego_ai_vs_ai) {
                                if (ui_in_sdl_rect(mx, my, L.btn_q)) {
                                    wego_shape = (wego_shape + 1) % 5;
                                    if (wph == WEGO_DEPLOY) deploy_reslot_selected(world, &sel, active_fac, wego_shape, wego_ranks, wego_drill);
                                }
                                if (ui_in_sdl_rect(mx, my, L.btn_e)) {
                                    wego_drill = (wego_drill + 1) % 6;
                                    if (wph == WEGO_DEPLOY) deploy_reslot_selected(world, &sel, active_fac, wego_shape, wego_ranks, wego_drill);
                                }
                                if (ui_in_sdl_rect(mx, my, L.btn_x)) {
                                    if (wph == WEGO_DEPLOY) {
                                        wego_ranks = (wego_ranks >= 6) ? 2 : (wego_ranks + 1);
                                        deploy_reslot_selected(world, &sel, active_fac, wego_shape, wego_ranks, wego_drill);
                                    } else {
                                        wego_delay_idx = (wego_delay_idx + 1) % 3;
                                    }
                                }
                                if (ui_in_sdl_rect(mx, my, L.btn_k)) {
                                    general_slot_cycle(&wego_red_gen);
                                    if (wph == WEGO_DEPLOY) general_slot_deploy(world, 2, &wego_red_gen);
                                }
                            } else if (wego_mode && wego_ai_vs_ai) {
                                if (ui_in_sdl_rect(mx, my, L.btn_n)) wego_auto_advance = !wego_auto_advance;
                                if (ui_in_sdl_rect(mx, my, L.btn_ai_j)) {
                                    general_slot_cycle(&wego_blue_gen);
                                    if (wph == WEGO_DEPLOY) general_slot_deploy(world, 1, &wego_blue_gen);
                                }
                                if (ui_in_sdl_rect(mx, my, L.btn_ai_k)) {
                                    general_slot_cycle(&wego_red_gen);
                                    if (wph == WEGO_DEPLOY) general_slot_deploy(world, 2, &wego_red_gen);
                                }
                            }
                            if (ui_in_sdl_rect(mx, my, L.btn_mode)) {
                                wego_mode = !wego_mode;
                                if (wego_mode) {
                                    if (sim_step == 0) {
                                        enter_wego_deploy(world, &paused, &wego_turn, &wego_steps_left,
                                                          wego_ai_vs_ai, &wego_blue_gen, &wego_red_gen);
                                    } else {
                                        paused = 1; wego_turn = 1; wego_steps_left = 0;
                                        world_wego_clear_orders(world, 0);
                                        world_wego_set_phase(world, WEGO_PLAN_BLUE, wego_turn, 0);
                                    }
                                } else {
                                    world_wego_clear_orders(world, 0);
                                    world_wego_set_phase(world, WEGO_OFF, 0, 0);
                                    paused = 0;
                                }
                            }
                            if (wego_mode && ui_in_sdl_rect(mx, my, L.btn_aivai)) {
                                wego_ai_vs_ai = !wego_ai_vs_ai;
                                if (wego_ai_vs_ai) {
                                    wego_hotseat = 0;
                                    if (world_wego_phase(world) == WEGO_DEPLOY) {
                                        general_slot_deploy(world, 1, &wego_blue_gen);
                                    }
                                }
                            }
                            if (wego_mode && ui_in_sdl_rect(mx, my, L.btn_commit)) {
                                handle_wego_commit_action(world, &sel, &paused, &accumulator,
                                                          &wego_turn, &wego_steps_left,
                                                          wego_ai_vs_ai, wego_hotseat,
                                                          &wego_blue_gen, &wego_red_gen,
                                                          &turn_start_bd, &turn_start_rd);
                            }
                        } else {
                            int can_reorg = (!wego_mode || (!wego_ai_vs_ai &&
                                             (wph == WEGO_DEPLOY || wph == WEGO_PLAN_BLUE || wph == WEGO_PLAN_RED)));
                            int clicked_reorg = 0;
                            if (can_reorg && win_h >= 480) {
                                int btn_y = L.bot_bar.y - 134;
                                if (sel.count == 1) {
                                    SDL_Rect b_sw = {14,  btn_y, 128, 24};
                                    SDL_Rect b_se = {148, btn_y, 128, 24};
                                    if (ui_in_sdl_rect(mx, my, b_sw)) {
                                        player_try_split_selected(world, &sel, MOB_SPLIT_MODE_WINGS,
                                                                  toast_text, sizeof(toast_text), &toast_kind, &toast_timer);
                                        clicked_reorg = 1;
                                    } else if (ui_in_sdl_rect(mx, my, b_se)) {
                                        player_try_split_selected(world, &sel, MOB_SPLIT_MODE_ECHELON,
                                                                  toast_text, sizeof(toast_text), &toast_kind, &toast_timer);
                                        clicked_reorg = 1;
                                    }
                                } else if (sel.count == 2) {
                                    SDL_Rect b_mg = {14, btn_y, 262, 24};
                                    if (ui_in_sdl_rect(mx, my, b_mg)) {
                                        player_try_merge_selected(world, &sel,
                                                                  toast_text, sizeof(toast_text), &toast_kind, &toast_timer);
                                        clicked_reorg = 1;
                                    }
                                }
                            }
                            if (!clicked_reorg) {
                                dragging = 1;
                                drag_x0 = drag_x1 = (float)mx;
                                drag_y0 = drag_y1 = (float)my;
                            }
                        }
                    }
                    break;
                }
                case SDL_MOUSEMOTION:
                    if (panning) {
                        int dx = event.motion.x - pan_last_x;
                        int dy = event.motion.y - pan_last_y;
                        pan_last_x = event.motion.x;
                        pan_last_y = event.motion.y;
                        world_camera->target_x -= (float)dx / world_camera->scale;
                        world_camera->target_y -= (float)dy / world_camera->scale;
                        world_camera->x = world_camera->target_x;
                        world_camera->y = world_camera->target_y;
                        camera_clamp(world_camera);
                    }
                    if (dragging) {
                        drag_x1 = (float)event.motion.x;
                        drag_y1 = (float)event.motion.y;
                    }
                    if (rdragging) {
                        rdrag_x1 = (float)event.motion.x;
                        rdrag_y1 = (float)event.motion.y;
                    }
                    break;
                case SDL_MOUSEBUTTONUP: {
                    if (panning && (event.button.button == SDL_BUTTON_MIDDLE ||
                                    event.button.button == SDL_BUTTON_LEFT)) {
                        panning = 0;
                    }
                    if (event.button.button == SDL_BUTTON_RIGHT && rdragging) {
                        rdragging = 0;
                        rdrag_x1 = (float)event.button.x;
                        rdrag_y1 = (float)event.button.y;
                        int wph = world_wego_phase(world);
                        float sdx = rdrag_x1 - rdrag_x0;
                        float sdy = rdrag_y1 - rdrag_y0;
                        float sdist = sqrtf(sdx * sdx + sdy * sdy);
                        float x0 = screen_to_world_x(world_camera, rdrag_x0);
                        float y0 = screen_to_world_y(world_camera, rdrag_y0);
                        float x1 = screen_to_world_x(world_camera, rdrag_x1);
                        float y1 = screen_to_world_y(world_camera, rdrag_y1);
                        float S = world_px_per_meter(world);
                        if (S < 1.0f) S = 11.0f;

                        if (sel.count > 0 && wego_mode && wph == WEGO_DEPLOY) {
                            /* Pre-battle WEGO_DEPLOY: reposition & snap cleanly inside friendly deployment zone */
                            if (sdist < 14.0f) {
                                Vec2 dst_c = clamp_to_deploy_zone(world, active_fac, x0, y0);
                                float gcx = 0.0f, gcy = 0.0f;
                                int gn = 0;
                                for (int si = 0; si < sel.count; ++si) {
                                    float ux = 0.0f, uy = 0.0f;
                                    if (mob_centroid_info(world, sel.ids[si], &ux, &uy, NULL, NULL) > 0) {
                                        gcx += ux; gcy += uy; gn++;
                                    }
                                }
                                if (gn > 0) { gcx /= (float)gn; gcy /= (float)gn; }
                                float def_face = (active_fac == 1) ? 0.0f : 3.14159265f;
                                for (int si = 0; si < sel.count; ++si) {
                                    MobId mid = sel.ids[si];
                                    float ux = 0.0f, uy = 0.0f;
                                    if (mob_centroid_info(world, mid, &ux, &uy, NULL, NULL) <= 0) continue;
                                    float ox = sel.count > 1 ? (ux - gcx) * 0.75f : 0.0f;
                                    float oy = sel.count > 1 ? (uy - gcy) * 0.75f : 0.0f;
                                    float sp = (wego_shape == FORM_WEDGE) ? 1.00f : 0.80f;
                                    mob_set_doctrine(world, mid, wego_drill);
                                    mob_set_formation_flex(world, mid, (wego_drill == DRILL_ELASTIC_HOLD) ? 5.0f : 0.0f);
                                    Vec2 anc = world_clamp_formation_in_zone(world, active_fac, mid,
                                                                             vec2(dst_c.x + ox, dst_c.y + oy),
                                                                             def_face, wego_shape, 0.0f, wego_ranks,
                                                                             sp, 2.5f, 1.5f);
                                    mob_deploy_formation(world, mid, anc, def_face, wego_shape, 0.0f, wego_ranks, sp);
                                }
                            } else {
                                Vec2 p0 = clamp_to_deploy_zone(world, active_fac, x0, y0);
                                Vec2 p1 = clamp_to_deploy_zone(world, active_fac, x1, y1);
                                float dx = p1.x - p0.x;
                                float dy = p1.y - p0.y;
                                float total_len = sqrtf(dx * dx + dy * dy);
                                float facing = (total_len > 2.0f) ? (atan2f(dy, dx) - 1.57079632f)
                                                                  : (active_fac == 1 ? 0.0f : 3.14159265f);
                                int k = sel.count;
                                for (int si = 0; si < k; ++si) {
                                    MobId mid = sel.ids[si];
                                    float frac = ((float)si + 0.5f) / (float)k;
                                    float slot_m = (total_len / (float)k) / S;
                                    if (slot_m < 4.0f) slot_m = 4.0f;
                                    if (slot_m > 28.0f) slot_m = 28.0f;
                                    float sp = (wego_shape == FORM_WEDGE) ? 1.00f : 0.80f;
                                    mob_set_doctrine(world, mid, wego_drill);
                                    mob_set_formation_flex(world, mid, (wego_drill == DRILL_ELASTIC_HOLD) ? 5.0f : 0.0f);
                                    Vec2 anchor = world_clamp_formation_in_zone(world, active_fac, mid,
                                                                                vec2(p0.x + dx * frac, p0.y + dy * frac),
                                                                                facing, wego_shape, slot_m, wego_ranks,
                                                                                sp, 2.5f, 1.5f);
                                    mob_deploy_formation(world, mid, anchor, facing, wego_shape, slot_m, wego_ranks, sp);
                                }
                            }
                        } else if (sel.count > 0 && (!wego_mode || wph == WEGO_PLAN_BLUE || wph == WEGO_PLAN_RED)) {
                            if (sdist < 14.0f) {
                                /* Quick Right-Click: attack enemy mob if clicked, else move & auto-face */
                                MobId target_enemy = pick_mob_at(world, world_camera, event.button.x, event.button.y, enemy_fac);
                                float tx = x0, ty = y0;
                                int is_attack = 0;
                                if (target_enemy != MOB_NONE) {
                                    if (mob_centroid_info(world, target_enemy, &tx, &ty, NULL, NULL) > 0) {
                                        is_attack = 1;
                                    }
                                }
                                /* Compute group centroid to preserve relative spacing for multi-unit move */
                                float gcx = 0.0f, gcy = 0.0f;
                                int gn = 0;
                                for (int si = 0; si < sel.count; ++si) {
                                    float ux = 0.0f, uy = 0.0f;
                                    if (mob_centroid_info(world, sel.ids[si], &ux, &uy, NULL, NULL) > 0) {
                                        gcx += ux; gcy += uy; gn++;
                                    }
                                }
                                if (gn > 0) { gcx /= (float)gn; gcy /= (float)gn; }
                                for (int si = 0; si < sel.count; ++si) {
                                    MobId mid = sel.ids[si];
                                    float ux = 0.0f, uy = 0.0f;
                                    if (mob_centroid_info(world, mid, &ux, &uy, NULL, NULL) <= 0) continue;
                                    uint8_t my_ut = UNIT_INFANTRY;
                                    mob_detailed_stats(world, mid, NULL, NULL, NULL, NULL, NULL, NULL, &my_ut, NULL);
                                    float dst_x = is_attack ? tx : (tx + (sel.count > 1 ? (ux - gcx) * 0.65f : 0.0f));
                                    float dst_y = is_attack ? ty : (ty + (sel.count > 1 ? (uy - gcy) * 0.65f : 0.0f));
                                    float mdx = dst_x - ux, mdy = dst_y - uy;
                                    float mdist = sqrtf(mdx * mdx + mdy * mdy);
                                    float facing = (mdist > 4.0f) ? atan2f(mdy, mdx)
                                                                  : (active_fac == 1 ? 0.0f : 3.14159265f);
                                    /* Archers attacking a target hold firing standoff rather than charging into melee */
                                    if (is_attack && my_ut == UNIT_ARCHER && mdist > 1.0f) {
                                        float stand_px = 18.0f * S;
                                        if (mdist > stand_px) {
                                            float adv = mdist - stand_px;
                                            dst_x = ux + (mdx / mdist) * adv;
                                            dst_y = uy + (mdy / mdist) * adv;
                                        } else {
                                            dst_x = ux;
                                            dst_y = uy;
                                        }
                                    }
                                    if (wego_mode) {
                                        WegoOrder o;
                                        memset(&o, 0, sizeof(o));
                                        o.active = 1;
                                        o.faction = active_fac;
                                        o.cmd_node = CMD_NONE;
                                        o.mob_id = mid;
                                        o.anchor = vec2(dst_x, dst_y);
                                        o.facing_rad = facing;
                                        o.frontage_m = 0.0f;
                                        o.target_ranks = wego_ranks;
                                        o.spacing_m = 0.85f;
                                        o.shape = (is_attack && my_ut == UNIT_ARCHER) ? FORM_SKIRMISH : wego_shape;
                                        o.doctrine = is_attack
                                                     ? (my_ut == UNIT_ARCHER ? DRILL_SKIRMISH : DRILL_PUSH)
                                                     : wego_drill;
                                        o.delay_s = wego_delays[wego_delay_idx];
                                        if (is_attack && target_enemy != MOB_NONE) {
                                            o.has_target_mob = 1;
                                            o.target_mob = target_enemy;
                                        }
                                        world_wego_queue_order(world, &o);
                                    } else {
                                        if (is_attack && target_enemy != MOB_NONE) {
                                            mob_set_target_mob(world, mid, target_enemy);
                                            if (my_ut == UNIT_ARCHER) {
                                                mob_set_formation_auto(world, mid, vec2(dst_x, dst_y), facing,
                                                                       FORM_SKIRMISH, 12.0f, 2, 0.80f);
                                                mob_set_doctrine(world, mid, DRILL_SKIRMISH);
                                            } else {
                                                mob_set_goal(world, mid, vec2(dst_x, dst_y));
                                            }
                                        } else {
                                            mob_set_target_mob(world, mid, MOB_NONE);
                                            mob_set_goal(world, mid, vec2(dst_x, dst_y));
                                        }
                                    }
                                }
                            } else {
                                /* Total War front-line drag: drag P0->P1 sets frontage; facing is perpendicular */
                                float dx = x1 - x0;
                                float dy = y1 - y0;
                                float total_len = sqrtf(dx * dx + dy * dy);
                                float facing = atan2f(dy, dx) - 1.57079632f;
                                int k = sel.count;
                                for (int si = 0; si < k; ++si) {
                                    MobId mid = sel.ids[si];
                                    float frac = ((float)si + 0.5f) / (float)k;
                                    Vec2 anchor = vec2(x0 + dx * frac, y0 + dy * frac);
                                    float slot_m = (total_len / (float)k) / S;
                                    if (slot_m < 4.0f) slot_m = 4.0f;
                                    if (slot_m > 28.0f) slot_m = 28.0f;
                                    if (wego_mode) {
                                        WegoOrder o;
                                        memset(&o, 0, sizeof(o));
                                        o.active = 1;
                                        o.faction = active_fac;
                                        o.cmd_node = CMD_NONE;
                                        o.mob_id = mid;
                                        o.anchor = anchor;
                                        o.facing_rad = facing;
                                        o.frontage_m = slot_m;
                                        o.target_ranks = wego_ranks;
                                        o.spacing_m = 0.85f;
                                        o.shape = wego_shape;
                                        o.doctrine = wego_drill;
                                        o.delay_s = wego_delays[wego_delay_idx];
                                        world_wego_queue_order(world, &o);
                                    } else {
                                        mob_set_target_mob(world, mid, MOB_NONE);
                                        mob_set_formation_auto(world, mid, anchor, facing,
                                                               wego_shape, slot_m, wego_ranks, 0.85f);
                                    }
                                }
                            }
                        }
                    } else if (event.button.button == SDL_BUTTON_LEFT && dragging) {
                        dragging = 0;
                        drag_x1 = (float)event.button.x;
                        drag_y1 = (float)event.button.y;
                        SDL_Keymod kmod = SDL_GetModState();
                        int shift_held = (kmod & KMOD_SHIFT) != 0;
                        float sdx = drag_x1 - drag_x0;
                        float sdy = drag_y1 - drag_y0;
                        if (sdx * sdx + sdy * sdy < 36.0f) {
                            /* Click: banner-first friendly mob pick */
                            MobId picked = pick_mob_at(world, world_camera, event.button.x, event.button.y, active_fac);
                            if (shift_held) {
                                if (picked != MOB_NONE) mobsel_toggle(&sel, picked);
                            } else if (picked != MOB_NONE) {
                                mobsel_set_one(&sel, picked);
                                if (event.button.clicks >= 2) {
                                    float cx = 0.0f, cy = 0.0f;
                                    if (mob_centroid_info(world, picked, &cx, &cy, NULL, NULL) > 0) {
                                        world_camera->x = cx;
                                        world_camera->y = cy;
                                        camera_clamp(world_camera);
                                    }
                                }
                            } else {
                                mobsel_clear(&sel);
                            }
                        } else {
                            /* Box-select all friendly mobs inside the dragged rectangle */
                            float x0 = screen_to_world_x(world_camera, drag_x0);
                            float y0 = screen_to_world_y(world_camera, drag_y0);
                            float x1 = screen_to_world_x(world_camera, drag_x1);
                            float y1 = screen_to_world_y(world_camera, drag_y1);
                            float rx0 = x0 < x1 ? x0 : x1, rx1 = x0 > x1 ? x0 : x1;
                            float ry0 = y0 < y1 ? y0 : y1, ry1 = y0 > y1 ? y0 : y1;
                            if (!shift_held) mobsel_clear(&sel);
                            const Swarm *sw = world_swarm(world);
                            for (size_t i = 0; i < sw->count; ++i) {
                                if (sw->state[i] == AGENT_DEAD) continue;
                                if (sw->faction[i] != active_fac) continue;
                                if (sw->x[i] >= rx0 && sw->x[i] <= rx1 &&
                                    sw->y[i] >= ry0 && sw->y[i] <= ry1) {
                                    mobsel_add(&sel, world_agent_mob(world, i));
                                }
                            }
                        }
                    }
                    break;
                }
                default:
                    break;
            }
        }

        /* 1-8 hotkeys select friendly roster units (Shift toggles multi-select) */
        {
            UiRosterCard hk_cards[UI_MAX_CARDS];
            int hk_n = ui_collect_roster(world, active_fac, hk_cards, UI_MAX_CARDS);
            int shift_now = (SDL_GetModState() & KMOD_SHIFT) != 0;
            for (int i = 0; i < hk_n && i < 8; ++i) {
                SDL_Scancode code = (SDL_Scancode)(SDL_SCANCODE_1 + i);
                if (curr_keys[code] && !prev_keys[code]) {
                    if (shift_now) mobsel_toggle(&sel, hk_cards[i].id);
                    else           mobsel_set_one(&sel, hk_cards[i].id);
                }
            }
        }
        /* F5-F9 switch battlefields; F10 generates a brand-new random grand landscape! */
        {
            int do_reload = 0;
            const char *map_keys[6] = {
                "war_shukai", "war_ridge_assault", "war_choke_pass",
                "war_hammer_anvil", "war_castle_siege", "war_random"
            };
            for (int mi = 0; mi < 6; ++mi) {
                SDL_Scancode sc_k = (SDL_Scancode)(SDL_SCANCODE_F5 + mi);
                if (curr_keys[sc_k] && !prev_keys[sc_k]) {
                    snprintf(scenario_name, sizeof(scenario_name), "%s", map_keys[mi]);
                    if (mi == 5) {
                        /* Roll a fresh seed on every F10 press for endless random maps */
                        if (cli.seed == 0u) cli.seed = (uint32_t)time(NULL) | 1u;
                        else cli.seed = (cli.seed * 1664525u + 1013904223u) | 1u;
                    }
                    do_reload = 1;
                    break;
                }
            }
            if (do_reload) {
                World *rebuilt = world_create(4096, 1024);
                if (rebuilt) {
                    world_seed(rebuilt, cli.seed);
                    Scenario *next = scenario_begin(rebuilt, scenario_name, cli.seed);
                    if (next) {
                        scenario_free(scenario);
                        world_destroy(world);
                        world = rebuilt;
                        scenario = next;
                        world_set_skip_metrics(world, 1);
                        world_set_fast_open_flow(world, 1);
                        vfx_reset(&vfx);
                        mobsel_clear(&sel);
                        UiRosterCard init_cards[UI_MAX_CARDS];
                        int n0 = ui_collect_roster(world, 1, init_cards, UI_MAX_CARDS);
                        if (n0 > 0) mobsel_set_one(&sel, init_cards[0].id);
                        accumulator = 0.0f;
                        sim_step = 0;
                        wego_turn = 1;
                        wego_steps_left = 0;
                        if (wego_mode) {
                            enter_wego_deploy(world, &paused, &wego_turn, &wego_steps_left,
                                              wego_ai_vs_ai, &wego_blue_gen, &wego_red_gen);
                        }
                        camera_fit_world(world_camera, win_w, win_h, UI_TOP_H, UI_BOT_H);
                        memset(&blue_mood_tr, 0, sizeof(blue_mood_tr));
                        memset(&red_mood_tr, 0, sizeof(red_mood_tr));
                        const ScenarioMeta *sm = scenario_meta(scenario);
                        if (sm && sm->timeout_winner == 2) {
                            snprintf(toast_text, sizeof(toast_text),
                                     "%s  —  Red Defender holds advantage on timeout", scenario_name);
                        } else if (sm && sm->timeout_winner == 1) {
                            snprintf(toast_text, sizeof(toast_text),
                                     "%s  —  Blue Defender holds advantage on timeout", scenario_name);
                        } else {
                            snprintf(toast_text, sizeof(toast_text), "Battlefield: %s", scenario_name);
                        }
                        toast_kind = 0;
                        toast_timer = 3.5f;
                    } else {
                        world_destroy(rebuilt);
                    }
                }
            }
        }
        /* Tab cycles to next unordered friendly unit during planning (during WEGO_RESOLVE, Tab/Alt peeks orders) */
        if (curr_keys[SDL_SCANCODE_TAB] && !prev_keys[SDL_SCANCODE_TAB] &&
            world_wego_phase(world) != WEGO_RESOLVE) {
            UiRosterCard rc_list[UI_MAX_CARDS];
            int rn = ui_collect_roster(world, active_fac, rc_list, UI_MAX_CARDS);
            if (rn > 0) {
                int cur_idx = -1;
                if (sel.count > 0) {
                    for (int i = 0; i < rn; ++i) {
                        if (rc_list[i].id == sel.ids[0]) { cur_idx = i; break; }
                    }
                }
                int pick = -1;
                if (wego_mode) {
                    for (int step = 1; step <= rn; ++step) {
                        int idx = (cur_idx + step) % rn;
                        if (!mob_has_wego_order(world, rc_list[idx].id)) { pick = idx; break; }
                    }
                }
                if (pick < 0) pick = (cur_idx + 1) % rn;
                mobsel_set_one(&sel, rc_list[pick].id);
            }
        }
        /* F smoothly glides camera onto selected unit(s) */
        if (curr_keys[SDL_SCANCODE_F] && !prev_keys[SDL_SCANCODE_F] && sel.count > 0) {
            float sx = 0.0f, sy = 0.0f;
            int n = 0;
            for (int si = 0; si < sel.count; ++si) {
                float cx = 0.0f, cy = 0.0f;
                if (mob_centroid_info(world, sel.ids[si], &cx, &cy, NULL, NULL) > 0) {
                    sx += cx; sy += cy; n++;
                }
            }
            if (n > 0) {
                world_camera->target_x = sx / (float)n;
                world_camera->target_y = sy / (float)n;
                camera_clamp(world_camera);
            }
        }
        /* Backspace / Delete / Escape: cancel queued WEGO order(s) or clear selection */
        if ((curr_keys[SDL_SCANCODE_BACKSPACE] && !prev_keys[SDL_SCANCODE_BACKSPACE]) ||
            (curr_keys[SDL_SCANCODE_DELETE] && !prev_keys[SDL_SCANCODE_DELETE]) ||
            (curr_keys[SDL_SCANCODE_ESCAPE] && !prev_keys[SDL_SCANCODE_ESCAPE])) {
            int is_esc = curr_keys[SDL_SCANCODE_ESCAPE] && !prev_keys[SDL_SCANCODE_ESCAPE];
            int shift_now = (SDL_GetModState() & KMOD_SHIFT) != 0;
            if (wego_mode && shift_now && !is_esc) {
                world_wego_clear_orders(world, active_fac);
            } else {
                int canceled = 0;
                if (wego_mode) {
                    for (int si = 0; si < sel.count; ++si) {
                        if (mob_has_wego_order(world, sel.ids[si])) {
                            world_wego_cancel_mob(world, sel.ids[si]);
                            canceled = 1;
                        }
                    }
                }
                if (is_esc && !canceled) mobsel_clear(&sel);
            }
        }
        if (curr_keys[SDL_SCANCODE_F1] && !prev_keys[SDL_SCANCODE_F1]) show_debug = !show_debug;
        if (curr_keys[SDL_SCANCODE_SPACE] && !prev_keys[SDL_SCANCODE_SPACE]) {
            paused = !paused;
            accumulator = 0.0f;
        }
        if (curr_keys[SDL_SCANCODE_PERIOD] && !prev_keys[SDL_SCANCODE_PERIOD]) step_once = 1;
        if (curr_keys[SDL_SCANCODE_RIGHTBRACKET] && !prev_keys[SDL_SCANCODE_RIGHTBRACKET] && sim_mul < 8.0f) sim_mul *= 2.0f;
        if (curr_keys[SDL_SCANCODE_LEFTBRACKET] && !prev_keys[SDL_SCANCODE_LEFTBRACKET] && sim_mul > 0.25f) sim_mul *= 0.5f;
        {
            int wph_r = world_wego_phase(world);
            int can_reorg = (!wego_mode || (!wego_ai_vs_ai &&
                             (wph_r == WEGO_DEPLOY || wph_r == WEGO_PLAN_BLUE || wph_r == WEGO_PLAN_RED)));
            if (can_reorg && curr_keys[SDL_SCANCODE_U] && !prev_keys[SDL_SCANCODE_U]) {
                int shift_now = (SDL_GetModState() & KMOD_SHIFT) != 0;
                player_try_split_selected(world, &sel,
                                          shift_now ? MOB_SPLIT_MODE_ECHELON : MOB_SPLIT_MODE_WINGS,
                                          toast_text, sizeof(toast_text), &toast_kind, &toast_timer);
            }
            if (can_reorg && curr_keys[SDL_SCANCODE_M] && !prev_keys[SDL_SCANCODE_M]) {
                player_try_merge_selected(world, &sel,
                                          toast_text, sizeof(toast_text), &toast_kind, &toast_timer);
            }
        }

        /* Stage 4: WEGO simultaneous turn-based controls */
        if (curr_keys[SDL_SCANCODE_V] && !prev_keys[SDL_SCANCODE_V]) {
            wego_mode = !wego_mode;
            if (wego_mode) {
                if (sim_step == 0) {
                    enter_wego_deploy(world, &paused, &wego_turn, &wego_steps_left,
                                      wego_ai_vs_ai, &wego_blue_gen, &wego_red_gen);
                } else {
                    paused = 1;
                    wego_turn = 1;
                    wego_steps_left = 0;
                    world_wego_clear_orders(world, 0);
                    world_wego_set_phase(world, WEGO_PLAN_BLUE, wego_turn, 0);
                }
            } else {
                world_wego_clear_orders(world, 0);
                world_wego_set_phase(world, WEGO_OFF, 0, 0);
                paused = 0;
            }
        }
        if (wego_mode) {
            int wph_k = world_wego_phase(world);
            if (curr_keys[SDL_SCANCODE_B] && !prev_keys[SDL_SCANCODE_B]) {
                wego_ai_vs_ai = !wego_ai_vs_ai;
                if (wego_ai_vs_ai) {
                    wego_hotseat = 0;
                    if (wph_k == WEGO_DEPLOY) general_slot_deploy(world, 1, &wego_blue_gen);
                }
            }
            if (curr_keys[SDL_SCANCODE_N] && !prev_keys[SDL_SCANCODE_N]) {
                wego_auto_advance = !wego_auto_advance;
            }
            if (curr_keys[SDL_SCANCODE_J] && !prev_keys[SDL_SCANCODE_J]) {
                general_slot_cycle(&wego_blue_gen);
                if (wph_k == WEGO_DEPLOY) {
                    if (wego_ai_vs_ai) general_slot_deploy(world, 1, &wego_blue_gen);
                    else               general_slot_build_hierarchy(world, 1, &wego_blue_gen);
                }
            }
            if (curr_keys[SDL_SCANCODE_K] && !prev_keys[SDL_SCANCODE_K]) {
                general_slot_cycle(&wego_red_gen);
                if (wph_k == WEGO_DEPLOY) general_slot_deploy(world, 2, &wego_red_gen);
            }
            if (curr_keys[SDL_SCANCODE_Q] && !prev_keys[SDL_SCANCODE_Q]) {
                wego_shape = (wego_shape + 1) % 5;
                if (wph_k == WEGO_DEPLOY && !wego_ai_vs_ai) {
                    deploy_reslot_selected(world, &sel, active_fac, wego_shape, wego_ranks, wego_drill);
                }
            }
            if (curr_keys[SDL_SCANCODE_E] && !prev_keys[SDL_SCANCODE_E]) {
                wego_drill = (wego_drill + 1) % 6;
                if (wph_k == WEGO_DEPLOY && !wego_ai_vs_ai) {
                    deploy_reslot_selected(world, &sel, active_fac, wego_shape, wego_ranks, wego_drill);
                }
            }
            if (curr_keys[SDL_SCANCODE_T] && !prev_keys[SDL_SCANCODE_T]) {
                wego_ranks = (wego_ranks >= 6) ? 2 : (wego_ranks + 1);
                if (wph_k == WEGO_DEPLOY && !wego_ai_vs_ai) {
                    deploy_reslot_selected(world, &sel, active_fac, wego_shape, wego_ranks, wego_drill);
                }
            }
            if (curr_keys[SDL_SCANCODE_Y] && !prev_keys[SDL_SCANCODE_Y] && wph_k == WEGO_DEPLOY) {
                const GeneralSlot *gs = (active_fac == 1) ? &wego_blue_gen : &wego_red_gen;
                general_slot_deploy(world, active_fac, gs);
            }
            if (curr_keys[SDL_SCANCODE_X] && !prev_keys[SDL_SCANCODE_X]) wego_delay_idx = (wego_delay_idx + 1) % 3;
            if (curr_keys[SDL_SCANCODE_RETURN] && !prev_keys[SDL_SCANCODE_RETURN]) {
                handle_wego_commit_action(world, &sel, &paused, &accumulator,
                                          &wego_turn, &wego_steps_left,
                                          wego_ai_vs_ai, wego_hotseat,
                                          &wego_blue_gen, &wego_red_gen,
                                          &turn_start_bd, &turn_start_rd);
            }
        }

        uint32_t this_tick = SDL_GetTicks();
        uint32_t frame_tick = this_tick - last_tick;
        float frame_second = fminf(0.04f, frame_tick / 1000.0f);
        last_tick = this_tick;
        if (toast_timer > 0.0f) {
            toast_timer -= frame_second;
            if (toast_timer < 0.0f) toast_timer = 0.0f;
        }

        float cam_step = (world_camera->speed * 1.45f / world_camera->scale) * frame_second;
        if (curr_keys[SDL_SCANCODE_A] || curr_keys[SDL_SCANCODE_D] ||
            curr_keys[SDL_SCANCODE_W] || curr_keys[SDL_SCANCODE_S]) {
            world_camera->target_x -= cam_step * curr_keys[SDL_SCANCODE_A];
            world_camera->target_x += cam_step * curr_keys[SDL_SCANCODE_D];
            world_camera->target_y -= cam_step * curr_keys[SDL_SCANCODE_W];
            world_camera->target_y += cam_step * curr_keys[SDL_SCANCODE_S];
            camera_clamp(world_camera);
        }
        if (curr_keys[SDL_SCANCODE_EQUALS] && !prev_keys[SDL_SCANCODE_EQUALS]) {
            camera_zoom_at(world_camera, (float)win_w * 0.5f, (float)win_h * 0.5f, 1.25f);
        }
        if (curr_keys[SDL_SCANCODE_MINUS] && !prev_keys[SDL_SCANCODE_MINUS]) {
            camera_zoom_at(world_camera, (float)win_w * 0.5f, (float)win_h * 0.5f, 1.0f / 1.25f);
        }
        if ((curr_keys[SDL_SCANCODE_R] && !prev_keys[SDL_SCANCODE_R]) ||
            (curr_keys[SDL_SCANCODE_HOME] && !prev_keys[SDL_SCANCODE_HOME])) {
            camera_fit_world(world_camera, win_w, win_h, UI_TOP_H, UI_BOT_H);
        }
        camera_update(world_camera, frame_second);

        uint32_t substeps = 0;
        uint32_t max_sub = (sim_mul >= 2.0f) ? 6u : 3u;
        if (!paused) accumulator += frame_second * PHYSICS_SPEEDUP * sim_mul;
        if (accumulator > PHYSICS_DT * (float)(max_sub + 1u)) {
            accumulator = PHYSICS_DT * (float)max_sub;
        }
        while (accumulator >= PHYSICS_DT && substeps < max_sub) {
            accumulator -= PHYSICS_DT;
            world_step(world);
            scenario_after_step(scenario, world, sim_step++);
            substeps++;
            int max_reached = (cli.steps > 0 && sim_step >= cli.steps);
            if (!wego_mode && max_reached) {
                int outcome = OUTCOME_ONGOING;
                int winner = scenario_battle_winner(scenario, world, 1, &outcome);
                if (outcome == OUTCOME_KING_CAPTURE) {
                    snprintf(toast_text, sizeof(toast_text), "%s VICTORY — KING CAPTURED!",
                             winner == 1 ? "BLUE" : "RED");
                    toast_kind = winner;
                } else if (outcome == OUTCOME_ARMY_WIPE) {
                    snprintf(toast_text, sizeof(toast_text), "%s VICTORY — ENEMY ARMY WIPED!",
                             winner == 1 ? "BLUE" : "RED");
                    toast_kind = winner;
                } else if (outcome == OUTCOME_TIMEOUT_DEFENDER) {
                    snprintf(toast_text, sizeof(toast_text), "TIME LIMIT: %s DEFENDER VICTORY!",
                             winner == 1 ? "BLUE" : "RED");
                    toast_kind = winner;
                } else {
                    snprintf(toast_text, sizeof(toast_text), "TIME LIMIT: BATTLE DRAW");
                    toast_kind = 0;
                }
                toast_timer = 6.0f;
                paused = 1;
                accumulator = 0.0f;
                break;
            }
            if (wego_mode && world_wego_phase(world) == WEGO_RESOLVE) {
                wego_steps_left--;
                if (wego_steps_left <= 0 || max_reached) {
                    int a1 = 0, r1 = 0, d1 = 0, a2 = 0, r2 = 0, d2 = 0;
                    world_faction_stats(world, 1, &a1, &r1, &d1);
                    world_faction_stats(world, 2, &a2, &r2, &d2);
                    int b_lost = d1 - turn_start_bd;
                    int r_lost = d2 - turn_start_rd;
                    if (b_lost < 0) b_lost = 0;
                    if (r_lost < 0) r_lost = 0;
                    int outcome = OUTCOME_ONGOING;
                    int winner = scenario_battle_winner(scenario, world, max_reached, &outcome);
                    if (outcome == OUTCOME_KING_CAPTURE) {
                        snprintf(toast_text, sizeof(toast_text),
                                 "TURN %d: %s KING CAPTURED!  (Blue -%d  |  Red -%d)",
                                 wego_turn, winner == 1 ? "RED" : "BLUE", b_lost, r_lost);
                        toast_kind = winner;
                    } else if (outcome == OUTCOME_ARMY_WIPE) {
                        snprintf(toast_text, sizeof(toast_text),
                                 "TURN %d: %s VICTORY (ARMY WIPED)!  (Blue -%d  |  Red -%d)",
                                 wego_turn, winner == 1 ? "BLUE" : "RED", b_lost, r_lost);
                        toast_kind = winner;
                    } else if (outcome == OUTCOME_TIMEOUT_DEFENDER) {
                        snprintf(toast_text, sizeof(toast_text),
                                 "TIME LIMIT: %s DEFENDER VICTORY!  (Blue -%d  |  Red -%d)",
                                 winner == 1 ? "BLUE" : "RED", b_lost, r_lost);
                        toast_kind = winner;
                    } else if (outcome == OUTCOME_TIMEOUT_DRAW) {
                        snprintf(toast_text, sizeof(toast_text),
                                 "TIME LIMIT: BATTLE DRAW  (Blue -%d  |  Red -%d)", b_lost, r_lost);
                        toast_kind = 0;
                    } else {
                        snprintf(toast_text, sizeof(toast_text),
                                 "Turn %d Complete   |   Blue -%d   |   Red -%d", wego_turn, b_lost, r_lost);
                        toast_kind = 0;
                    }
                    toast_timer = (outcome != OUTCOME_ONGOING) ? 6.0f : 4.5f;
                    turn_start_bd = d1;
                    turn_start_rd = d2;

                    wego_turn++;
                    if (max_reached || outcome != OUTCOME_ONGOING) {
                        wego_steps_left = 0;
                        world_wego_set_phase(world, WEGO_PLAN_BLUE, wego_turn, 0);
                        paused = 1;
                        accumulator = 0.0f;
                        break;
                    } else if (wego_ai_vs_ai && wego_auto_advance) {
                        world_wego_clear_orders(world, 0);
                        general_slot_plan(world, 1, &wego_blue_gen);
                        general_slot_plan(world, 2, &wego_red_gen);
                        world_wego_commit(world);
                        wego_steps_left = 400;
                        world_wego_set_phase(world, WEGO_RESOLVE, wego_turn, wego_steps_left);
                    } else {
                        /* Persist unfulfilled orders (>2.0m away) so multi-turn marches continue seamlessly */
                        world_wego_retain_unfulfilled(world, 2.0f);
                        if (!wego_hotseat) world_wego_clear_orders(world, 2);
                        wego_steps_left = 0;
                        world_wego_set_phase(world, WEGO_PLAN_BLUE, wego_turn, 0);
                        paused = 1;
                        accumulator = 0.0f;
                        break;
                    }
                } else {
                    world_wego_set_phase(world, WEGO_RESOLVE, wego_turn, wego_steps_left);
                }
            }
        }
        if (step_once) {
            world_step(world);
            scenario_after_step(scenario, world, sim_step++);
            step_once = 0;
            substeps++;
        }

        vfx_update(&vfx, world, frame_second, substeps > 0);

        int mx_pre = 0, my_pre = 0;
        SDL_GetMouseState(&mx_pre, &my_pre);
        int wph_pre = world_wego_phase(world);
        UiRosterCard cards[UI_MAX_CARDS];
        uint8_t fac_filter = (wego_mode && wph_pre == WEGO_PLAN_RED) ? 2 : 1;
        int ncards = ui_collect_roster(world, fac_filter, cards, UI_MAX_CARDS);
        UiLayout L;
        ui_compute_layout(win_w, win_h, wego_mode, wego_ai_vs_ai, ncards, &L);

        MobId hovered_mob = MOB_NONE;
        if (my_pre >= win_h - UI_BOT_H) {
            for (int ci = 0; ci < L.ncards; ++ci) {
                if (ui_in_sdl_rect(mx_pre, my_pre, L.cards[ci])) {
                    hovered_mob = cards[ci].id;
                    break;
                }
            }
        } else if (my_pre >= UI_TOP_H && my_pre < win_h - UI_BOT_H) {
            hovered_mob = pick_mob_at(world, world_camera, mx_pre, my_pre, 0);
        }

        uint64_t sel_mask = 0;
        for (int si = 0; si < sel.count; ++si) {
            if (sel.ids[si] >= 0 && sel.ids[si] < 64) {
                sel_mask |= (1ULL << sel.ids[si]);
            }
        }
        int peek_orders = (curr_keys[SDL_SCANCODE_LALT] || curr_keys[SDL_SCANCODE_RALT] ||
                           (wph_pre == WEGO_RESOLVE && curr_keys[SDL_SCANCODE_TAB])) ? 1 : 0;

        SceneUiState scene_ui = {
            sel_mask,
            hovered_mob,
            peek_orders,
            world_camera->scale
        };
        studio_render_world(studio, renderer, world_camera, world, scenario, &scene_ui, &vfx);

        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);

        /* Selection & hover subtle ground rings */
        for (int si = 0; si < sel.count; ++si) {
            MobId mid = sel.ids[si];
            float cx = 0.0f, cy = 0.0f, rad = 0.0f;
            if (mob_centroid_info(world, mid, &cx, &cy, &rad, NULL) <= 0) continue;
            int u_king = 0;
            mob_detailed_stats(world, mid, NULL, NULL, NULL, NULL, NULL, NULL, NULL, &u_king);
            if (u_king) {
                render_dashed_ring_sdl(renderer, world_camera, cx, cy, fmaxf(rad, 34.0f), 1.3f,
                                       248, 214, 108, 108);
            } else {
                render_dashed_ring_sdl(renderer, world_camera, cx, cy, rad, 1.2f,
                                       active_fac == 2 ? 245 : 124,
                                       active_fac == 2 ? 128 : 204,
                                       active_fac == 2 ? 116 : 252, 92);
            }
            Vec2 goal;
            if (!wego_mode && mob_goal_point(world, mid, &goal)) {
                SDL_SetRenderDrawColor(renderer, 224, 198, 128, 175);
                render_segment(renderer, world_camera, cx, cy, goal.x, goal.y);
                render_segment(renderer, world_camera, goal.x - 7.0f, goal.y, goal.x + 7.0f, goal.y);
                render_segment(renderer, world_camera, goal.x, goal.y - 7.0f, goal.x, goal.y + 7.0f);
            }
        }
        if (hovered_mob != MOB_NONE && !mobsel_has(&sel, hovered_mob)) {
            int h_king = 0;
            uint8_t h_fac = 1;
            mob_detailed_stats(world, hovered_mob, NULL, NULL, NULL, NULL, NULL, &h_fac, NULL, &h_king);
            float hcx = 0.0f, hcy = 0.0f, hrad = 0.0f;
            if (mob_centroid_info(world, hovered_mob, &hcx, &hcy, &hrad, NULL) > 0) {
                render_dashed_ring_sdl(renderer, world_camera, hcx, hcy,
                                       h_king ? fmaxf(hrad, 34.0f) : hrad, 1.1f,
                                       h_king ? 248 : (h_fac == 2 ? 240 : 126),
                                       h_king ? 214 : (h_fac == 2 ? 124 : 200),
                                       h_king ? 108 : (h_fac == 2 ? 116 : 250), 76);
            }
        }

        /* Crisp docked soldier-count micro-badges neatly underneath each heraldic unit banner */
        {
            BannerLayout banners[SCENE_MAX_BANNERS];
            int bn = scene_compute_banner_layout(world, world_camera->scale, banners, SCENE_MAX_BANNERS);
            float b_sc = fminf(1.35f, fmaxf(0.85f, world_camera->scale));
            for (int bi = 0; bi < bn; ++bi) {
                const BannerLayout *bl = &banners[bi];
                MobId m = bl->mob_id;
                if (m == MOB_NONE) continue;
                int bsx = (int)world_to_screen_x(world_camera, bl->bx);
                int bsy = (int)world_to_screen_y(world_camera, bl->by);
                if (bsx < 16 || bsx > win_w - 24 || bsy < UI_TOP_H + 14 || bsy > win_h - UI_BOT_H - 18) continue;
                int is_sel = mobsel_has(&sel, m);
                int has_ord = wego_mode && (bl->faction == active_fac) && mob_has_wego_order(world, m);
                char cnt_s[16];
                snprintf(cnt_s, sizeof(cnt_s), "%d", bl->alive_n);
                int tw = glyphatlas_measure_text(atlas_sm, cnt_s);
                int pill_w = tw + 8 + (has_ord ? 7 : 0);
                int pill_h = atlas_sm->glyph_height;
                int px = bsx - pill_w / 2;
                int py = bsy + (int)(16.0f * b_sc);
                SDL_Rect tag = {px, py, pill_w, pill_h};
                SDL_SetRenderDrawColor(renderer, 12, 15, 22, 208);
                SDL_RenderFillRect(renderer, &tag);
                if (is_sel)             SDL_SetRenderDrawColor(renderer, 246, 212, 108, 245);
                else if (bl->faction == 2) SDL_SetRenderDrawColor(renderer, 198, 72, 68, 175);
                else                    SDL_SetRenderDrawColor(renderer, 74, 146, 234, 175);
                SDL_RenderDrawRect(renderer, &tag);
                render_text_ui_shadow(renderer, atlas_sm, cnt_s, px + 4, py, 242, 238, 228);
                if (has_ord) {
                    SDL_Rect dot = {px + tw + 6, py + pill_h / 2 - 2, 4, 4};
                    SDL_SetRenderDrawColor(renderer, 104, 236, 152, 255);
                    SDL_RenderFillRect(renderer, &dot);
                }
            }
        }

        /* Compact turn-ETA pills for selected/hovered WEGO orders */
        if (wego_mode) {
            int wph_eta = world_wego_phase(world);
            if (wph_eta == WEGO_PLAN_BLUE || wph_eta == WEGO_PLAN_RED ||
                (wph_eta == WEGO_RESOLVE && peek_orders)) {
                int oc = world_wego_order_count(world);
                for (int k = 0; k < oc; ++k) {
                    WegoOrder o;
                    if (!world_wego_order_info(world, k, &o) || !o.active) continue;
                    if (wph_eta == WEGO_PLAN_BLUE && o.faction != 1) continue;
                    if (wph_eta == WEGO_PLAN_RED && o.faction != 2) continue;
                    int is_focus = (wph_eta == WEGO_RESOLVE && peek_orders) ||
                                   (o.mob_id != MOB_NONE && (mobsel_has(&sel, o.mob_id) || hovered_mob == o.mob_id));
                    if (!is_focus) continue;
                    float ox = 0.0f, oy = 0.0f;
                    int has_o = (o.mob_id != MOB_NONE) && (mob_centroid_info(world, o.mob_id, &ox, &oy, NULL, NULL) > 0);
                    if (!has_o) continue;
                    float dx = o.anchor.x - ox, dy = o.anchor.y - oy;
                    float dist = sqrtf(dx * dx + dy * dy);
                    if (dist <= 12.0f) continue;
                    float v_eff = 0.0f;
                    float eff_delay = o.persisted ? 0.0f : o.delay_s;
                    float reach = mob_estimate_turn_reach_px(world, o.mob_id, o.cmd_node,
                                                             o.shape, o.doctrine, eff_delay, &v_eff);
                    float eta_t = estimate_order_eta_turns(dist, reach, v_eff, eff_delay);
                    float ux = dx / dist, uy = dy / dist;
                    float lbl_wx = (dist > reach + 4.0f) ? (ox + ux * reach) : (ox + dx * 0.55f);
                    float lbl_wy = (dist > reach + 4.0f) ? (oy + uy * reach) : (oy + dy * 0.55f);
                    int esx = (int)world_to_screen_x(world_camera, lbl_wx) + 6;
                    int esy = (int)world_to_screen_y(world_camera, lbl_wy) - 10;
                    if (esx < 6 || esx > win_w - 42 || esy < UI_TOP_H + 4 || esy > win_h - UI_BOT_H - 14) continue;
                    char eta_s[16];
                    snprintf(eta_s, sizeof(eta_s), "%.1ft", eta_t);
                    int ew = glyphatlas_measure_text(atlas_sm, eta_s);
                    SDL_Rect epill = {esx - 4, esy - 1, ew + 8, atlas_sm->glyph_height + 2};
                    SDL_SetRenderDrawColor(renderer, 14, 18, 26, o.persisted ? 175 : 220);
                    SDL_RenderFillRect(renderer, &epill);
                    SDL_SetRenderDrawColor(renderer, 186, 154, 92, 180);
                    SDL_RenderDrawRect(renderer, &epill);
                    render_text_ui_shadow(renderer, atlas_sm, eta_s, esx, esy,
                                          o.persisted ? 190 : 250,
                                          o.persisted ? 194 : 224,
                                          o.persisted ? 204 : 132);
                }
            }
        }

        /* Live Right-Drag Formation Preview & Left-Drag Selection Box */
        const char *shapes[] = {"LINE", "WEDGE", "RING", "SQUARE", "SKIRMISH"};
        const char *drills[] = {"NONE", "ROTATE", "BRACE", "PUSH", "SKIRMISH", "YIELD"};
        if (rdragging && sel.count > 0) {
            int wph_rd = world_wego_phase(world);
            int is_deploy_drag = (wego_mode && wph_rd == WEGO_DEPLOY);
            float sdx = rdrag_x1 - rdrag_x0, sdy = rdrag_y1 - rdrag_y0;
            float sdist = sqrtf(sdx * sdx + sdy * sdy);
            float x0 = screen_to_world_x(world_camera, rdrag_x0);
            float y0 = screen_to_world_y(world_camera, rdrag_y0);
            float x1 = screen_to_world_x(world_camera, rdrag_x1);
            float y1 = screen_to_world_y(world_camera, rdrag_y1);
            if (is_deploy_drag) {
                Vec2 c0 = clamp_to_deploy_zone(world, active_fac, x0, y0);
                Vec2 c1 = clamp_to_deploy_zone(world, active_fac, x1, y1);
                x0 = c0.x; y0 = c0.y; x1 = c1.x; y1 = c1.y;
            }
            float S = world_px_per_meter(world);
            if (S < 1.0f) S = 11.0f;
            float cur_delay = is_deploy_drag ? 0.0f : wego_delays[wego_delay_idx];
            char drag_lbl[96];
            float max_eta = 0.0f;
            if (sdist < 14.0f) {
                MobId target_enemy = is_deploy_drag ? MOB_NONE : pick_mob_at(world, world_camera, (int)rdrag_x1, (int)rdrag_y1, enemy_fac);
                float tx = x0, ty = y0;
                int is_atk = (target_enemy != MOB_NONE &&
                              mob_centroid_info(world, target_enemy, &tx, &ty, NULL, NULL) > 0);
                int eff_drill = is_atk ? DRILL_PUSH : wego_drill;
                uint8_t cr = is_atk ? 248 : (is_deploy_drag ? 128 : 114);
                uint8_t cg = is_atk ? 96  : (is_deploy_drag ? 232 : 206);
                uint8_t cb = is_atk ? 88  : (is_deploy_drag ? 176 : 252);
                for (int si = 0; si < sel.count; ++si) {
                    float ux = 0.0f, uy = 0.0f;
                    if (mob_centroid_info(world, sel.ids[si], &ux, &uy, NULL, NULL) <= 0) continue;
                    float facing = is_deploy_drag ? (active_fac == 1 ? 0.0f : 3.14159265f) : atan2f(ty - uy, tx - ux);
                    Vec2 dst_pt = vec2(tx, ty);
                    if (is_deploy_drag) {
                        float sp = (wego_shape == FORM_WEDGE) ? 1.00f : 0.80f;
                        dst_pt = world_clamp_formation_in_zone(world, active_fac, sel.ids[si], dst_pt,
                                                               facing, wego_shape, 0.0f, wego_ranks, sp, 2.5f, 1.5f);
                    }
                    float v_eff = 0.0f;
                    float reach = is_deploy_drag ? 0.0f : mob_estimate_turn_reach_px(world, sel.ids[si], CMD_NONE,
                                                             wego_shape, eff_drill, cur_delay, &v_eff);
                    float dist = hypotf(dst_pt.x - ux, dst_pt.y - uy);
                    float eta = is_deploy_drag ? 0.0f : estimate_order_eta_turns(dist, reach, v_eff, cur_delay);
                    if (eta > max_eta) max_eta = eta;
                    draw_ghost_formation_sdl(renderer, world_camera, ux, uy, dst_pt, facing,
                                             wego_shape, 7.0f, wego_ranks, S, reach, cr, cg, cb);
                }
                if (is_deploy_drag) {
                    snprintf(drag_lbl, sizeof(drag_lbl), "DEPLOY %d  |  %s  |  %s",
                             sel.count, shapes[wego_shape], drills[wego_drill]);
                } else if (is_atk) {
                    render_ring_sdl(renderer, world_camera, tx, ty, 18.0f, 2.2f, 248, 86, 82);
                    snprintf(drag_lbl, sizeof(drag_lbl), "ATTACK  |  %.1ft", max_eta);
                } else {
                    snprintf(drag_lbl, sizeof(drag_lbl), "ADVANCE %d  |  %s  |  %.1ft",
                             sel.count, drills[wego_drill], max_eta);
                }
            } else {
                float dx = x1 - x0, dy = y1 - y0;
                float total_len = sqrtf(dx * dx + dy * dy);
                float facing = atan2f(dy, dx) - 1.57079632f;
                int k = sel.count;
                float slot_m = (total_len / (float)k) / S;
                if (slot_m < 4.0f) slot_m = 4.0f;
                if (slot_m > 28.0f) slot_m = 28.0f;
                uint8_t cr = is_deploy_drag ? 128 : ((active_fac == 2) ? 248 : 114);
                uint8_t cg = is_deploy_drag ? 232 : ((active_fac == 2) ? 124 : 206);
                uint8_t cb = is_deploy_drag ? 176 : ((active_fac == 2) ? 114 : 252);
                for (int si = 0; si < k; ++si) {
                    float ux = 0.0f, uy = 0.0f;
                    if (mob_centroid_info(world, sel.ids[si], &ux, &uy, NULL, NULL) <= 0) continue;
                    float frac = ((float)si + 0.5f) / (float)k;
                    Vec2 anchor = vec2(x0 + dx * frac, y0 + dy * frac);
                    if (is_deploy_drag) {
                        float sp = (wego_shape == FORM_WEDGE) ? 1.00f : 0.80f;
                        anchor = world_clamp_formation_in_zone(world, active_fac, sel.ids[si], anchor,
                                                               facing, wego_shape, slot_m, wego_ranks, sp, 2.5f, 1.5f);
                    }
                    float v_eff = 0.0f;
                    float reach = is_deploy_drag ? 0.0f : mob_estimate_turn_reach_px(world, sel.ids[si], CMD_NONE,
                                                             wego_shape, wego_drill, cur_delay, &v_eff);
                    float dist = hypotf(anchor.x - ux, anchor.y - uy);
                    float eta = is_deploy_drag ? 0.0f : estimate_order_eta_turns(dist, reach, v_eff, cur_delay);
                    if (eta > max_eta) max_eta = eta;
                    draw_ghost_formation_sdl(renderer, world_camera, ux, uy, anchor, facing,
                                             wego_shape, slot_m, wego_ranks, S, reach, cr, cg, cb);
                }
                snprintf(drag_lbl, sizeof(drag_lbl), "%s  |  %s  |  %.0fm",
                         shapes[wego_shape], drills[wego_drill], slot_m);
            }
            int lw = glyphatlas_measure_text(atlas_sm, drag_lbl);
            int lx = (int)rdrag_x1 + 14;
            int ly = (int)rdrag_y1 - 28;
            if (lx + lw + 12 > win_w) lx = (int)rdrag_x1 - lw - 20;
            if (ly < UI_TOP_H + 6) ly = UI_TOP_H + 6;
            SDL_Rect pill = {lx - 7, ly - 4, lw + 14, atlas_sm->glyph_height + 8};
            ui_draw_panel(renderer, pill, (SDL_Color){22, 26, 36, 236}, (SDL_Color){12, 15, 22, 240},
                          (SDL_Color){216, 182, 108, 235}, 2, 0);
            render_text_ui_shadow(renderer, atlas_sm, drag_lbl, lx, ly, 250, 228, 146);
        }
        if (dragging) {
            int x0 = (int)drag_x0, y0 = (int)drag_y0, x1 = (int)drag_x1, y1 = (int)drag_y1;
            if (x1 < x0) { int t = x0; x0 = x1; x1 = t; }
            if (y1 < y0) { int t = y0; y0 = y1; y1 = t; }
            SDL_Rect box = {x0, y0, x1 - x0, y1 - y0};
            SDL_SetRenderDrawColor(renderer, 218, 186, 114, 34);
            SDL_RenderFillRect(renderer, &box);
            SDL_SetRenderDrawColor(renderer, 244, 214, 134, 225);
            SDL_RenderDrawRect(renderer, &box);
        }

        float fps = frame_tick > 0 ? 1000.0f / (float)frame_tick : 0.0f;
        SceneHud view;
        scenario_hud(scenario, &view);
        int mx_now = mx_pre, my_now = my_pre;
        int wph_ui = wph_pre;

        /* ==================== TOP WAR-ROOM BAR (Obsidian + Antique Gold) ==================== */
        ui_fill_vgrad(renderer, L.top_bar, (SDL_Color){20, 24, 34, 246}, (SDL_Color){11, 14, 21, 250});
        SDL_SetRenderDrawColor(renderer, 166, 136, 82, 210);
        SDL_RenderDrawLine(renderer, 0, UI_TOP_H - 1, win_w, UI_TOP_H - 1);

        /* Top Bar Center Pill (Phase / Turn / Live status) */
        char ph_badge[64];
        uint8_t badge_r = 248, badge_g = 218, badge_b = 128;
        SDL_Color pill_bdr = {178, 148, 88, 235};
        float resolve_prog = -1.0f;
        if (wego_mode) {
            if (wph_ui == WEGO_DEPLOY) {
                snprintf(ph_badge, sizeof(ph_badge), wego_ai_vs_ai
                         ? "PRE-BATTLE  |  AI DEPLOY" : "PRE-BATTLE  |  DEPLOY");
                badge_r = 158; badge_g = 238; badge_b = 196;
                pill_bdr = (SDL_Color){92, 186, 142, 235};
            } else if (wph_ui == WEGO_RESOLVE) {
                snprintf(ph_badge, sizeof(ph_badge), "TURN %d  |  CLASH %.1fs",
                         wego_turn, wego_steps_left * 0.01f);
                badge_r = 252; badge_g = 228; badge_b = 148;
                pill_bdr = (SDL_Color){216, 178, 96, 245};
                resolve_prog = 1.0f - fmaxf(0.0f, fminf(1.0f, (float)wego_steps_left / 400.0f));
            } else if (wph_ui == WEGO_PLAN_RED) {
                snprintf(ph_badge, sizeof(ph_badge), "TURN %d  |  RED ORDERS", wego_turn);
                badge_r = 255; badge_g = 152; badge_b = 144;
                pill_bdr = (SDL_Color){212, 82, 78, 240};
            } else if (wego_ai_vs_ai) {
                snprintf(ph_badge, sizeof(ph_badge), "TURN %d  |  AI SPECTATOR", wego_turn);
                badge_r = 248; badge_g = 216; badge_b = 124;
            } else {
                snprintf(ph_badge, sizeof(ph_badge), "TURN %d  |  PLAN ORDERS", wego_turn);
                badge_r = 158; badge_g = 208; badge_b = 255;
                pill_bdr = (SDL_Color){86, 152, 234, 240};
            }
        } else {
            if (paused) {
                snprintf(ph_badge, sizeof(ph_badge), "PAUSED  |  %.0fs", sim_step * PHYSICS_DT);
                badge_r = 248; badge_g = 212; badge_b = 112;
            } else {
                snprintf(ph_badge, sizeof(ph_badge), "LIVE  |  %.1fx  |  %.0fs", sim_mul, sim_step * PHYSICS_DT);
                badge_r = 236; badge_g = 232; badge_b = 218;
            }
        }
        int ph_tw = glyphatlas_measure_text(atlas_sm, ph_badge);
        int pill_w = ph_tw + 28;
        int pill_h = 28;
        SDL_Rect pill_rc = {(win_w - pill_w) / 2, (UI_TOP_H - 4 - pill_h) / 2, pill_w, pill_h};
        ui_draw_panel(renderer, pill_rc, (SDL_Color){30, 36, 50, 240}, (SDL_Color){16, 20, 30, 245},
                      pill_bdr, 2, 1);
        if (resolve_prog >= 0.0f) {
            int pw = (int)((float)(pill_rc.w - 4) * resolve_prog);
            if (pw > 0) {
                SDL_Rect prog_rc = {pill_rc.x + 2, pill_rc.y + pill_rc.h - 4, pw, 2};
                SDL_SetRenderDrawColor(renderer, 244, 206, 108, 245);
                SDL_RenderFillRect(renderer, &prog_rc);
            }
        }
        render_text_ui_shadow(renderer, atlas_sm, ph_badge,
                              pill_rc.x + 14, pill_rc.y + (pill_rc.h - atlas_sm->glyph_height) / 2,
                              badge_r, badge_g, badge_b);

        /* Top Bar Playback Controls */
        int right_limit_x = pill_rc.x + pill_rc.w + 16;
        if ((!wego_mode || wph_ui == WEGO_RESOLVE) && L.btn_pause.w > 0 &&
            L.btn_pause.x >= pill_rc.x + pill_rc.w + 8) {
            ui_button_rect(renderer, atlas_sm, L.btn_pause, paused ? ">" : "||",
                           paused, 0, ui_in_sdl_rect(mx_now, my_now, L.btn_pause));
            ui_button_rect(renderer, atlas_sm, L.btn_sp05, ".5x",
                           fabsf(sim_mul - 0.5f) < 0.05f, 0, ui_in_sdl_rect(mx_now, my_now, L.btn_sp05));
            ui_button_rect(renderer, atlas_sm, L.btn_sp10, "1x",
                           fabsf(sim_mul - 1.0f) < 0.05f, 0, ui_in_sdl_rect(mx_now, my_now, L.btn_sp10));
            ui_button_rect(renderer, atlas_sm, L.btn_sp20, "2x",
                           fabsf(sim_mul - 2.0f) < 0.05f, 0, ui_in_sdl_rect(mx_now, my_now, L.btn_sp20));
            right_limit_x = L.btn_sp20.x + L.btn_sp20.w + 14;
        }

        /* Top Bar Left: Scenario Title in crisp ivory gold-accented typography */
        if (view.title[0]) {
            int max_title_w = pill_rc.x - 28;
            char title_fit[128];
            ui_truncate_text(atlas_md, view.title, max_title_w, title_fit, sizeof(title_fit));
            SDL_Rect crest_dot = {14, (UI_TOP_H - 4 - 12) / 2, 4, 14};
            SDL_SetRenderDrawColor(renderer, 224, 186, 106, 245);
            SDL_RenderFillRect(renderer, &crest_dot);
            render_text_ui_shadow(renderer, atlas_md, title_fit,
                                  24, (UI_TOP_H - 4 - atlas_md->glyph_height) / 2, 244, 238, 224);
        }

        /* Top Bar Right: Blue vs Red Strength Readout + Full-Width Tug-of-War Balance Bar */
        int ba = 0, br = 0, bd = 0, ra = 0, rr = 0, rd = 0;
        world_faction_stats(world, 1, &ba, &br, &bd);
        world_faction_stats(world, 2, &ra, &rr, &rd);
        {
            char b_lbl[32], r_lbl[32];
            if (br > 0) snprintf(b_lbl, sizeof(b_lbl), "BLUE %d (+%d)", ba, br);
            else        snprintf(b_lbl, sizeof(b_lbl), "BLUE %d", ba);
            if (rr > 0) snprintf(r_lbl, sizeof(r_lbl), "RED %d (+%d)", ra, rr);
            else        snprintf(r_lbl, sizeof(r_lbl), "RED %d", ra);
            const char *vs_lbl = "  vs  ";
            int bw = glyphatlas_measure_text(atlas_md, b_lbl);
            int vw_s = glyphatlas_measure_text(atlas_sm, vs_lbl);
            int rw = glyphatlas_measure_text(atlas_md, r_lbl);
            int sx = win_w - 16 - (bw + vw_s + rw);
            if (sx < right_limit_x) {
                snprintf(b_lbl, sizeof(b_lbl), "B:%d", ba);
                snprintf(r_lbl, sizeof(r_lbl), "R:%d", ra);
                vs_lbl = " / ";
                bw = glyphatlas_measure_text(atlas_sm, b_lbl);
                vw_s = glyphatlas_measure_text(atlas_sm, vs_lbl);
                rw = glyphatlas_measure_text(atlas_sm, r_lbl);
                sx = win_w - 16 - (bw + vw_s + rw);
                int ty_s = (UI_TOP_H - 4 - atlas_sm->glyph_height) / 2;
                render_text_ui_shadow(renderer, atlas_sm, b_lbl, sx, ty_s, 132, 196, 255);
                render_text_ui_shadow(renderer, atlas_sm, vs_lbl, sx + bw, ty_s, 162, 152, 132);
                render_text_ui_shadow(renderer, atlas_sm, r_lbl, sx + bw + vw_s, ty_s, 255, 132, 122);
            } else {
                int ty_m = (UI_TOP_H - 4 - atlas_md->glyph_height) / 2;
                int ty_s = (UI_TOP_H - 4 - atlas_sm->glyph_height) / 2;
                render_text_ui_shadow(renderer, atlas_md, b_lbl, sx, ty_m, 132, 196, 255);
                render_text_ui_shadow(renderer, atlas_sm, vs_lbl, sx + bw, ty_s, 168, 154, 124);
                render_text_ui_shadow(renderer, atlas_md, r_lbl, sx + bw + vw_s, ty_m, 255, 132, 122);
            }
            /* Balance of Power Tug-of-War Bar across bottom edge of Top Bar */
            int tot = ba + br + ra + rr;
            if (tot > 0) {
                int bar_y = UI_TOP_H - 4;
                int w_ba = (int)((float)win_w * (float)ba / (float)tot);
                int w_br = (int)((float)win_w * (float)br / (float)tot);
                int w_rr = (int)((float)win_w * (float)rr / (float)tot);
                int w_ra = win_w - w_ba - w_br - w_rr;
                if (w_ba > 0) ui_fill_vgrad(renderer, (SDL_Rect){0, bar_y, w_ba, 3},
                                            (SDL_Color){92, 168, 252, 255}, (SDL_Color){42, 102, 204, 255});
                if (w_br > 0) {
                    SDL_SetRenderDrawColor(renderer, 118, 152, 198, 210);
                    SDL_RenderFillRect(renderer, &(SDL_Rect){w_ba, bar_y, w_br, 3});
                }
                if (w_rr > 0) {
                    SDL_SetRenderDrawColor(renderer, 198, 112, 112, 210);
                    SDL_RenderFillRect(renderer, &(SDL_Rect){w_ba + w_br, bar_y, w_rr, 3});
                }
                if (w_ra > 0) ui_fill_vgrad(renderer, (SDL_Rect){w_ba + w_br + w_rr, bar_y, w_ra, 3},
                                            (SDL_Color){244, 96, 86, 255}, (SDL_Color){182, 44, 42, 255});
                /* Center golden equilibrium diamond notch */
                SDL_SetRenderDrawColor(renderer, 250, 224, 146, 240);
                SDL_RenderFillRect(renderer, &(SDL_Rect){win_w / 2 - 1, bar_y - 2, 3, 6});
            }
        }

        /* ==================== BOTTOM TACTICAL COMMAND DECK ==================== */
        ui_fill_vgrad(renderer, L.bot_bar, (SDL_Color){16, 20, 29, 248}, (SDL_Color){9, 12, 18, 252});
        SDL_SetRenderDrawColor(renderer, 166, 136, 82, 210);
        SDL_RenderDrawLine(renderer, 0, L.bot_bar.y, win_w, L.bot_bar.y);

        /* Polished Unit Roster Cards with Custom Atlas Heraldic Emblems + Dual Bars */
        for (int ci = 0; ci < L.ncards; ++ci) {
            SDL_Rect card_rc = L.cards[ci];
            int is_sel = mobsel_has(&sel, cards[ci].id);
            int has_ord = wego_mode && mob_has_wego_order(world, cards[ci].id);
            int hov = ui_in_sdl_rect(mx_now, my_now, card_rc);

            SDL_Color c_top = is_sel ? (SDL_Color){42, 60, 92, 246}
                            : (hov ? (SDL_Color){34, 42, 58, 244} : (SDL_Color){24, 29, 40, 240});
            SDL_Color c_bot = is_sel ? (SDL_Color){20, 30, 50, 248}
                            : (hov ? (SDL_Color){20, 25, 36, 246} : (SDL_Color){13, 16, 24, 244});
            SDL_Color c_bdr = is_sel ? (SDL_Color){246, 212, 112, 255}
                            : (hov ? (SDL_Color){176, 148, 92, 235} : (SDL_Color){62, 70, 88, 215});
            ui_draw_panel(renderer, card_rc, c_top, c_bot, c_bdr, 2, is_sel);

            /* Top faction silk stripe */
            SDL_Rect stripe = {card_rc.x + 2, card_rc.y + 2, card_rc.w - 4, 3};
            if (cards[ci].faction == 2) SDL_SetRenderDrawColor(renderer, 224, 74, 68, 255);
            else                        SDL_SetRenderDrawColor(renderer, 74, 152, 246, 255);
            SDL_RenderFillRect(renderer, &stripe);

            /* Custom crisp procedural heraldic unit icon */
            int compact = (card_rc.w < 76);
            studio_draw_unit_icon(studio, renderer,
                                  (float)(card_rc.x + (compact ? 13 : 17)),
                                  (float)(card_rc.y + 26),
                                  compact ? 16.0f : 20.0f,
                                  cards[ci].unit_type, cards[ci].is_king, cards[ci].faction);

            char c_cnt[16], c_hk[8];
            snprintf(c_cnt, sizeof(c_cnt), "%d", cards[ci].count);
            snprintf(c_hk, sizeof(c_hk), "%d", ci + 1);
            GlyphAtlas *cnt_atlas = compact ? atlas_sm : atlas_md;
            render_text_ui_shadow(renderer, cnt_atlas, c_cnt,
                                  card_rc.x + (compact ? 24 : 32),
                                  card_rc.y + (compact ? 20 : 17), 246, 242, 232);

            /* Subtle hotkey numeral top-right */
            int hkw = glyphatlas_measure_text(atlas_sm, c_hk);
            render_text_ui(renderer, atlas_sm, c_hk,
                           card_rc.x + card_rc.w - hkw - 5, card_rc.y + 7, 124, 134, 154);

            /* Queued order emerald ready diamond */
            if (has_ord) {
                int ds = compact ? 5 : 6;
                SDL_Rect dot = {card_rc.x + card_rc.w - ds - 5, card_rc.y + (compact ? 30 : 28), ds, ds};
                SDL_SetRenderDrawColor(renderer, 102, 238, 152, 255);
                SDL_RenderFillRect(renderer, &dot);
            }

            /* Dual sleek micro-bars: Morale (top) + Stamina (bottom) */
            int bar_w = card_rc.w - 14;
            float mf = cards[ci].mean_morale;
            float sf = cards[ci].mean_stamina;
            SDL_Rect mor_rc = {card_rc.x + 7, card_rc.y + card_rc.h - 17, bar_w, 4};
            SDL_Rect stm_rc = {card_rc.x + 7, card_rc.y + card_rc.h - 10, bar_w, 4};
            ui_draw_bar_grad(renderer, mor_rc, mf,
                             mf > 0.45f ? (SDL_Color){56, 134, 224, 255} : (SDL_Color){204, 62, 58, 255},
                             mf > 0.45f ? (SDL_Color){118, 196, 255, 255} : (SDL_Color){246, 128, 92, 255});
            ui_draw_bar_grad(renderer, stm_rc, sf,
                             sf > 0.35f ? (SDL_Color){54, 168, 102, 255} : (SDL_Color){208, 114, 46, 255},
                             sf > 0.35f ? (SDL_Color){116, 226, 154, 255} : (SDL_Color){246, 186, 82, 255});
        }

        /* Tactical Command Cluster (Right Side of Bottom Deck) */
        if (wego_mode && !wego_ai_vs_ai) {
            char b_q[32], b_e[32], b_x[24], b_k[32];
            snprintf(b_q, sizeof(b_q), "[Q] %s", shapes[wego_shape]);
            snprintf(b_e, sizeof(b_e), "[E] %s", drills[wego_drill]);
            if (wph_ui == WEGO_DEPLOY) snprintf(b_x, sizeof(b_x), "[T] %d Ranks", wego_ranks);
            else                       snprintf(b_x, sizeof(b_x), "[X] +%.1fs", wego_delays[wego_delay_idx]);
            snprintf(b_k, sizeof(b_k), "[K] %s", general_slot_name(&wego_red_gen));
            ui_button_rect(renderer, atlas_sm, L.btn_q, b_q, 0, 0, ui_in_sdl_rect(mx_now, my_now, L.btn_q));
            ui_button_rect(renderer, atlas_sm, L.btn_e, b_e, 0, 0, ui_in_sdl_rect(mx_now, my_now, L.btn_e));
            ui_button_rect(renderer, atlas_sm, L.btn_x, b_x, 0, 0, ui_in_sdl_rect(mx_now, my_now, L.btn_x));
            ui_button_rect(renderer, atlas_sm, L.btn_k, b_k, 0, 0, ui_in_sdl_rect(mx_now, my_now, L.btn_k));
        } else if (wego_mode && wego_ai_vs_ai) {
            char b_n[32], b_j[40], b_k[40];
            snprintf(b_n, sizeof(b_n), "[N] Auto: %s", wego_auto_advance ? "ON" : "OFF");
            snprintf(b_j, sizeof(b_j), "[J] B:%s", general_slot_name(&wego_blue_gen));
            snprintf(b_k, sizeof(b_k), "[K] R:%s", general_slot_name(&wego_red_gen));
            ui_button_rect(renderer, atlas_sm, L.btn_n, b_n, wego_auto_advance, 0, ui_in_sdl_rect(mx_now, my_now, L.btn_n));
            ui_button_rect(renderer, atlas_sm, L.btn_ai_j, b_j, 0, 0, ui_in_sdl_rect(mx_now, my_now, L.btn_ai_j));
            ui_button_rect(renderer, atlas_sm, L.btn_ai_k, b_k, 0, 0, ui_in_sdl_rect(mx_now, my_now, L.btn_ai_k));
        }

        ui_button_rect(renderer, atlas_sm, L.btn_mode,
                       wego_mode ? "[V] WEGO" : "[V] LIVE", wego_mode, 0,
                       ui_in_sdl_rect(mx_now, my_now, L.btn_mode));
        if (wego_mode) {
            ui_button_rect(renderer, atlas_sm, L.btn_aivai,
                           "[B] AIvAI", wego_ai_vs_ai, 0,
                           ui_in_sdl_rect(mx_now, my_now, L.btn_aivai));
            const char *commit_lbl = (wph_ui == WEGO_DEPLOY)  ? "START BATTLE" :
                                     (wph_ui == WEGO_RESOLVE) ? "RESOLVING..." :
                                     (wego_ai_vs_ai ? "NEXT TURN" : "COMMIT TURN");
            ui_button_rect(renderer, atlas_md, L.btn_commit, commit_lbl,
                           0, wph_ui != WEGO_RESOLVE,
                           ui_in_sdl_rect(mx_now, my_now, L.btn_commit));
        }

        /* ==================== FLOATING UNIT INSPECTOR (Obsidian & Gold) ==================== */
        if (sel.count > 0 && win_h >= 480) {
            int can_reorg_ui = (!wego_mode || (!wego_ai_vs_ai &&
                                (wph_ui == WEGO_DEPLOY || wph_ui == WEGO_PLAN_BLUE || wph_ui == WEGO_PLAN_RED)));
            if (can_reorg_ui) {
                int btn_y = L.bot_bar.y - 134;
                if (sel.count == 1) {
                    int ok_split = mob_can_split(world, sel.ids[0]);
                    int cd = mob_reorg_cooldown_turns(world, sel.ids[0]);
                    SDL_Rect b_sw = {14,  btn_y, 128, 24};
                    SDL_Rect b_se = {148, btn_y, 128, 24};
                    char sw_lbl[24];
                    if (cd > 0) snprintf(sw_lbl, sizeof(sw_lbl), "Split CD %dt", cd);
                    else        snprintf(sw_lbl, sizeof(sw_lbl), "[U] Split Wings");
                    ui_button_rect(renderer, atlas_sm, b_sw, sw_lbl, ok_split, 0, ui_in_sdl_rect(mx_now, my_now, b_sw));
                    ui_button_rect(renderer, atlas_sm, b_se, "[S+U] Echelon", ok_split, 0, ui_in_sdl_rect(mx_now, my_now, b_se));
                } else if (sel.count == 2) {
                    float mdist = (wph_ui == WEGO_DEPLOY) ? 0.0f : 22.0f;
                    int ok_merge = mob_can_merge(world, sel.ids[0], sel.ids[1], mdist);
                    SDL_Rect b_mg = {14, btn_y, 262, 24};
                    ui_button_rect(renderer, atlas_sm, b_mg,
                                   ok_merge ? "[M] Merge Units" : "[M] Merge (same type <=22m)",
                                   ok_merge, 0, ui_in_sdl_rect(mx_now, my_now, b_mg));
                }
            }
            SDL_Rect ins = {14, L.bot_bar.y - 106, 262, 96};
            ui_draw_panel(renderer, ins, (SDL_Color){22, 27, 38, 236}, (SDL_Color){12, 15, 22, 242},
                          (SDL_Color){166, 136, 82, 220}, 3, 1);
            SDL_Rect acc = {ins.x + 2, ins.y + 2, ins.w - 4, 3};
            if (active_fac == 2) SDL_SetRenderDrawColor(renderer, 224, 74, 68, 255);
            else                 SDL_SetRenderDrawColor(renderer, 74, 152, 246, 255);
            SDL_RenderFillRect(renderer, &acc);

            if (sel.count == 1) {
                MobId mid = sel.ids[0];
                int u_act = 0, u_rt = 0, u_dead = 0, u_king = 0;
                float u_mor = 1.0f, u_stam = 1.0f;
                uint8_t u_fac = active_fac, u_ut = 0;
                mob_detailed_stats(world, mid, &u_act, &u_rt, &u_dead, &u_mor, &u_stam, &u_fac, &u_ut, &u_king);
                const char *ut_name = u_king ? "ROYAL GUARD" :
                                      (u_ut == UNIT_CAVALRY) ? "HEAVY CAVALRY" :
                                      (u_ut == UNIT_ARCHER)  ? "ARCHERS" : "INFANTRY";
                char hdr[48], str_line[64], ord_line[64];
                snprintf(hdr, sizeof(hdr), "%s %s", u_fac == 2 ? "CRIMSON" : "IMPERIAL", ut_name);
                if (u_rt > 0) snprintf(str_line, sizeof(str_line), "%d ready  |  %d routing  |  %d fallen", u_act, u_rt, u_dead);
                else          snprintf(str_line, sizeof(str_line), "%d ready  |  %d fallen", u_act, u_dead);

                studio_draw_unit_icon(studio, renderer, (float)(ins.x + 20), (float)(ins.y + 22), 20.0f,
                                      u_ut, u_king, u_fac);
                render_text_ui_shadow(renderer, atlas_sm, hdr, ins.x + 34, ins.y + 10,
                                      u_fac == 2 ? 255 : 148, u_fac == 2 ? 156 : 204, u_fac == 2 ? 146 : 255);
                render_text_ui(renderer, atlas_sm, str_line, ins.x + 34, ins.y + 26, 224, 220, 210);

                int bw = 114;
                render_text_ui(renderer, atlas_sm, "Morale",  ins.x + 12,  ins.y + 44, 158, 152, 138);
                render_text_ui(renderer, atlas_sm, "Stamina", ins.x + 136, ins.y + 44, 158, 152, 138);
                ui_draw_bar_grad(renderer, (SDL_Rect){ins.x + 12, ins.y + 60, bw, 6}, u_mor,
                                 u_mor > 0.45f ? (SDL_Color){56, 134, 224, 255} : (SDL_Color){204, 62, 58, 255},
                                 u_mor > 0.45f ? (SDL_Color){126, 204, 255, 255} : (SDL_Color){248, 132, 92, 255});
                ui_draw_bar_grad(renderer, (SDL_Rect){ins.x + 136, ins.y + 60, bw, 6}, u_stam,
                                 u_stam > 0.35f ? (SDL_Color){54, 168, 102, 255} : (SDL_Color){208, 114, 46, 255},
                                 u_stam > 0.35f ? (SDL_Color){118, 228, 156, 255} : (SDL_Color){246, 186, 82, 255});

                int d_idx = mob_doctrine(world, mid);
                if (d_idx < 0 || d_idx > 5) d_idx = 0;
                WegoOrder qo;
                if (wego_mode && mob_find_wego_order(world, mid, &qo)) {
                    int qs = (qo.shape >= 0 && qo.shape <= 4) ? qo.shape : 0;
                    int qd = (qo.doctrine >= 0 && qo.doctrine <= 5) ? qo.doctrine : 0;
                    snprintf(ord_line, sizeof(ord_line), "Order: %s  |  %s  |  +%.1fs", shapes[qs], drills[qd], qo.delay_s);
                    render_text_ui(renderer, atlas_sm, ord_line, ins.x + 12, ins.y + 73, 128, 236, 168);
                } else {
                    snprintf(ord_line, sizeof(ord_line), "Posture: %s", drills[d_idx]);
                    render_text_ui(renderer, atlas_sm, ord_line, ins.x + 12, ins.y + 73, 178, 172, 158);
                }
            } else {
                int tot_act = 0, tot_rt = 0, ord_n = 0;
                float sum_m = 0.0f, sum_s = 0.0f;
                for (int si = 0; si < sel.count; ++si) {
                    int a = 0, rt = 0, d = 0;
                    float m = 0.0f, st = 0.0f;
                    mob_detailed_stats(world, sel.ids[si], &a, &rt, &d, &m, &st, NULL, NULL, NULL);
                    tot_act += a; tot_rt += rt; sum_m += m; sum_s += st;
                    if (wego_mode && mob_has_wego_order(world, sel.ids[si])) ord_n++;
                }
                char hdr[48], str_line[64], ord_line[64];
                snprintf(hdr, sizeof(hdr), "BATTALION GROUP (%d UNITS)", sel.count);
                if (tot_rt > 0) snprintf(str_line, sizeof(str_line), "%d ready  |  %d routing", tot_act, tot_rt);
                else            snprintf(str_line, sizeof(str_line), "%d active soldiers", tot_act);
                render_text_ui_shadow(renderer, atlas_sm, hdr, ins.x + 12, ins.y + 10, 246, 218, 134);
                render_text_ui(renderer, atlas_sm, str_line, ins.x + 12, ins.y + 26, 224, 220, 210);
                int bw = 114;
                render_text_ui(renderer, atlas_sm, "Avg Morale",  ins.x + 12,  ins.y + 44, 158, 152, 138);
                render_text_ui(renderer, atlas_sm, "Avg Stamina", ins.x + 136, ins.y + 44, 158, 152, 138);
                ui_draw_bar_grad(renderer, (SDL_Rect){ins.x + 12, ins.y + 60, bw, 6}, sum_m / (float)sel.count,
                                 (SDL_Color){56, 134, 224, 255}, (SDL_Color){126, 204, 255, 255});
                ui_draw_bar_grad(renderer, (SDL_Rect){ins.x + 136, ins.y + 60, bw, 6}, sum_s / (float)sel.count,
                                 (SDL_Color){54, 168, 102, 255}, (SDL_Color){118, 228, 156, 255});
                if (wego_mode) snprintf(ord_line, sizeof(ord_line), "%d / %d ordered  |  RDrag: Line", ord_n, sel.count);
                else           snprintf(ord_line, sizeof(ord_line), "RDrag to form battle line");
                render_text_ui(renderer, atlas_sm, ord_line, ins.x + 12, ins.y + 73, 178, 172, 158);
            }
        }

        /* ==================== CACHED GENERAL PORTRAIT MEDALLIONS ==================== */
        if (world_combat_enabled(world) && win_h >= 420 && win_w >= 640) {
            int psize = (win_w >= 1100 && win_h >= 650) ? 88 : 72;
            int py = UI_TOP_H + 12;
            int bx = 14;
            int rx = win_w - 14 - psize;

            PortraitArchetype b_arch = portrait_archetype_for_style(wego_blue_gen.style, 1);
            PortraitArchetype r_arch = portrait_archetype_for_style(wego_red_gen.style,  2);
            PortraitMood b_mood = portrait_eval_mood(world, 1, &blue_mood_tr, frame_second);
            PortraitMood r_mood = portrait_eval_mood(world, 2, &red_mood_tr,  frame_second);

            studio_render_portrait(studio, renderer, 0, (float)bx, (float)py, (float)psize, (float)psize,
                                   1, b_arch, b_mood, blue_mood_tr.pulse_phase);
            studio_render_portrait(studio, renderer, 1, (float)rx, (float)py, (float)psize, (float)psize,
                                   2, r_arch, r_mood, red_mood_tr.pulse_phase);

            const char *b_lbl = (b_mood == PORTRAIT_MOOD_ALARMED) ? "ALARMED"
                              : (b_mood == PORTRAIT_MOOD_TRIUMPH) ? "TRIUMPH"
                              : (b_arch == PORTRAIT_ARCH_BASTION ? "BASTION"
                                 : (b_arch == PORTRAIT_ARCH_WARLORD ? "WARLORD" : "STRATEGIST"));
            const char *r_lbl = (r_mood == PORTRAIT_MOOD_ALARMED) ? "ALARMED"
                              : (r_mood == PORTRAIT_MOOD_TRIUMPH) ? "TRIUMPH"
                              : (r_arch == PORTRAIT_ARCH_BASTION ? "BASTION"
                                 : (r_arch == PORTRAIT_ARCH_STRATEGIST ? "STRATEGIST" : "WARLORD"));

            SDL_Rect bplate = { bx, py + psize + 3, psize, 20 };
            SDL_Rect rplate = { rx, py + psize + 3, psize, 20 };
            ui_draw_panel(renderer, bplate, (SDL_Color){20, 28, 42, 236}, (SDL_Color){11, 15, 24, 242},
                          b_mood == PORTRAIT_MOOD_ALARMED ? (SDL_Color){238, 68, 64, 245} : (SDL_Color){174, 144, 86, 225}, 2, 0);
            int btw = glyphatlas_measure_text(atlas_sm, b_lbl);
            render_text_ui_shadow(renderer, atlas_sm, b_lbl,
                                  bplate.x + (bplate.w - btw) / 2,
                                  bplate.y + (bplate.h - atlas_sm->glyph_height) / 2,
                                  b_mood == PORTRAIT_MOOD_ALARMED ? 255 : (b_mood == PORTRAIT_MOOD_TRIUMPH ? 250 : 210),
                                  b_mood == PORTRAIT_MOOD_ALARMED ? 132 : (b_mood == PORTRAIT_MOOD_TRIUMPH ? 222 : 220),
                                  b_mood == PORTRAIT_MOOD_ALARMED ? 126 : (b_mood == PORTRAIT_MOOD_TRIUMPH ? 134 : 238));

            ui_draw_panel(renderer, rplate, (SDL_Color){34, 18, 22, 236}, (SDL_Color){18, 10, 13, 242},
                          r_mood == PORTRAIT_MOOD_ALARMED ? (SDL_Color){238, 68, 64, 245} : (SDL_Color){174, 144, 86, 225}, 2, 0);
            int rtw = glyphatlas_measure_text(atlas_sm, r_lbl);
            render_text_ui_shadow(renderer, atlas_sm, r_lbl,
                                  rplate.x + (rplate.w - rtw) / 2,
                                  rplate.y + (rplate.h - atlas_sm->glyph_height) / 2,
                                  r_mood == PORTRAIT_MOOD_ALARMED ? 255 : (r_mood == PORTRAIT_MOOD_TRIUMPH ? 252 : 240),
                                  r_mood == PORTRAIT_MOOD_ALARMED ? 132 : (r_mood == PORTRAIT_MOOD_TRIUMPH ? 214 : 196),
                                  r_mood == PORTRAIT_MOOD_ALARMED ? 126 : (r_mood == PORTRAIT_MOOD_TRIUMPH ? 132 : 188));
        }

        /* ==================== CINEMATIC TOAST / VICTORY RIBBON ==================== */
        if (toast_timer > 0.0f && toast_text[0]) {
            float alpha_f = (toast_timer < 1.0f) ? toast_timer : 1.0f;
            int tw = glyphatlas_measure_text(atlas_md, toast_text);
            SDL_Rect trc = {(win_w - (tw + 36)) / 2, UI_TOP_H + 14, tw + 36, 34};
            SDL_Color bdr = (toast_kind == 1) ? (SDL_Color){96, 178, 255, (uint8_t)(245.0f * alpha_f)}
                          : (toast_kind == 2) ? (SDL_Color){244, 88, 82, (uint8_t)(245.0f * alpha_f)}
                                              : (SDL_Color){222, 186, 108, (uint8_t)(240.0f * alpha_f)};
            ui_draw_panel(renderer, trc,
                          (SDL_Color){22, 26, 36, (uint8_t)(235.0f * alpha_f)},
                          (SDL_Color){12, 15, 22, (uint8_t)(242.0f * alpha_f)},
                          bdr, 3, 1);
            render_text_ui_shadow(renderer, atlas_md, toast_text,
                                  trc.x + 18, trc.y + (trc.h - atlas_md->glyph_height) / 2,
                                  248, 242, 226);
        }

        /* Compact F1 FPS Telemetry Pill */
        if (show_debug) {
            char dt_text[64];
            snprintf(dt_text, sizeof(dt_text), "%.0f FPS  |  %u ms  |  %.2fx",
                     fps, frame_tick, world_camera->scale);
            int dw = glyphatlas_measure_text(atlas_sm, dt_text);
            SDL_Rect drc = {114, UI_TOP_H + 12, dw + 16, 22};
            ui_draw_panel(renderer, drc, (SDL_Color){18, 22, 30, 225}, (SDL_Color){12, 14, 20, 232},
                          (SDL_Color){132, 114, 76, 195}, 2, 0);
            render_text_ui(renderer, atlas_sm, dt_text, drc.x + 8, drc.y + 3, 228, 222, 208);
        }

        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);

        if (perf_start_ms == 0) perf_start_ms = this_tick;
        uint32_t elapsed_ms = this_tick - perf_start_ms;
        int warmup = elapsed_ms < 500;
        perf_frames++;
        if (!warmup && frame_tick > 0) {
            perf_stat_frames++;
            perf_sum_fps += fps;
            perf_sum_dt_ms += (double)frame_tick;
            perf_sum_substeps += (double)substeps;
            if (fps < perf_min_fps) perf_min_fps = fps;
            if ((float)frame_tick > perf_max_frame_ms) perf_max_frame_ms = (float)frame_tick;
            if (substeps > perf_max_substeps) perf_max_substeps = substeps;
        }
        if (perf_csv) {
            fprintf(perf_csv, "%u,%u,%u,%.2f,%u,%d\n",
                    perf_frames, elapsed_ms, frame_tick, fps, substeps, warmup);
            fflush(perf_csv);
        }

        /* Optional live framebuffer PPM capture via SWARM_SCREENSHOT=path.ppm */
        if (shot_env && shot_env[0] && !shot_taken && perf_frames >= 6) {
            uint8_t *px = malloc((size_t)win_w * (size_t)win_h * 3u);
            if (px) {
                if (SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_RGB24, px, win_w * 3) == 0) {
                    FILE *sfp = fopen(shot_env, "wb");
                    if (sfp) {
                        fprintf(sfp, "P6\n%d %d\n255\n", win_w, win_h);
                        fwrite(px, 1, (size_t)win_w * (size_t)win_h * 3u, sfp);
                        fclose(sfp);
                    }
                }
                free(px);
            }
            shot_taken = 1;
        }

        if (run_seconds > 0.0f && elapsed_ms >= (uint32_t)(run_seconds * 1000.0f)) running = false;

        memcpy(prev_keys, curr_keys, sizeof(curr_keys));
        SDL_RenderPresent(renderer);
    }

    rc = 0;
cleanup:
    if (perf_frames > 0 && world && world_swarm(world)) {
        Swarm *swarm = world_swarm(world);
        float mean_fps = perf_stat_frames ? (float)(perf_sum_fps / (double)perf_stat_frames) : 0.0f;
        float mean_dt = perf_stat_frames ? (float)(perf_sum_dt_ms / (double)perf_stat_frames) : 0.0f;
        float mean_sub = perf_stat_frames ? (float)(perf_sum_substeps / (double)perf_stat_frames) : 0.0f;
        float min_fps = perf_stat_frames ? perf_min_fps : 0.0f;
        FILE *summary = NULL;
        const char *summary_path = getenv("SWARM_SUMMARY");
        if (summary_path && summary_path[0]) summary = fopen(summary_path, "w");
        FILE *outs[2] = {stderr, summary};
        int nout = summary ? 2 : 1;
        for (int i = 0; i < nout; i++) {
            fprintf(outs[i],
                "scenario=%s\n"
                "agents=%zu\n"
                "frames=%u\n"
                "stat_frames=%u\n"
                "mean_fps=%.2f\n"
                "min_fps=%.2f\n"
                "mean_frame_ms=%.2f\n"
                "max_frame_ms=%.2f\n"
                "mean_substeps=%.2f\n"
                "max_substeps=%u\n",
                scenario_name,
                swarm->count,
                perf_frames,
                perf_stat_frames,
                mean_fps,
                min_fps,
                mean_dt,
                perf_max_frame_ms,
                mean_sub,
                perf_max_substeps);
        }
        if (summary) fclose(summary);
    }
    if (perf_csv) fclose(perf_csv);
    vfx_destroy(&vfx);
    scenario_free(scenario);
    world_destroy(world);
    studio_renderer_destroy(studio);
    glyphatlas_destroy(atlas_sm);
    glyphatlas_destroy(atlas_md);
    camera_destroy(world_camera);
    if (renderer) SDL_DestroyRenderer(renderer);
    if (window) SDL_DestroyWindow(window);
    if (font_sm) TTF_CloseFont(font_sm);
    if (font_md) TTF_CloseFont(font_md);
    TTF_Quit();
    SDL_Quit();
    return rc;
}
