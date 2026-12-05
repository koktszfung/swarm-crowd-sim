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
    return (sx - (float)WIN_WIDTH / 2.0f) / cam->scale + cam->x + (float)WIN_WIDTH / 2.0f;
}

static float screen_to_world_y(const Camera *cam, float sy) {
    return (sy - (float)WIN_HEIGHT / 2.0f) / cam->scale + cam->y + (float)WIN_HEIGHT / 2.0f;
}

static void usage(void) {
    fprintf(stderr,
            "usage:\n"
            "  ./main [--scenario NAME] [--seed S]\n"
            "  ./main --headless --scenario NAME --seed S --steps N --csv out.csv [--frames dir] [--stride K]\n"
            "  ./main --bench\n"
            "  ./main --record NAME --seed S --out file.mp4\n"
            "  ./main --shot NAME --seed S --out file.ppm\n"
            "scenarios: evac_fis, evac_lanes, evac_react, evac_smoke, evac_terrain,\n"
            "          war_ridge, war_king, war_cannae, war_shukai\n"
            "keys: 1 evac_fis, 2 evac_lanes, 3 evac_react, 4 evac_smoke, 5 evac_terrain,\n"
            "      6 war_ridge, 7 war_king, 8 war_cannae, 9 war_shukai. Tab cycles mobs,\n"
            "      right-click sets the selected mob goal, drag selects, G groups the selection,\n"
            "      space pauses, period steps, F1 debug, WASD pan, -/= zoom, R resets the camera\n");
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
    const char *out;
} Cli;

static int parse_cli(int argc, char **argv, Cli *cli) {
    memset(cli, 0, sizeof(*cli));
    cli->stride = 5;
    cli->seed = 0;
    int seed_set = 0;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--headless") == 0) cli->headless = 1;
        else if (strcmp(argv[i], "--wego") == 0) cli->wego = 1;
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
        else if (strcmp(argv[i], "--help") == 0) {
            usage();
            return 0;
        } else {
            fprintf(stderr, "Unknown argument %s\n", argv[i]);
            usage();
            return 0;
        }
    }
    if (!seed_set) cli->seed = cli->headless ? 1u : 0u;
    if (cli->bench || cli->record || cli->shot) return 1;
    if (cli->headless && (!cli->scenario || !cli->csv || cli->steps <= 0)) {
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
    World *world = world_create(4096, 256);
    if (!world) return 1;
    world_seed(world, cli->seed);
    Scenario *scenario = scenario_begin(world, cli->scenario, cli->seed);
    if (!scenario) {
        world_destroy(world);
        return 1;
    }
    FILE *csv = fopen(cli->csv, "w");
    if (!csv) {
        fprintf(stderr, "Failed to open %s\n", cli->csv);
        scenario_free(scenario);
        world_destroy(world);
        return 1;
    }
    scenario_csv_header(scenario, csv);
    if (cli->frames && cli->frames[0]) {
#ifdef _WIN32
        _mkdir(cli->frames);
#else
        mkdir(cli->frames, 0755);
#endif
    }
    for (int step = 0; step < cli->steps; ++step) {
        world_step(world);
        scenario_after_step(scenario, world, step);
        scenario_csv_row(scenario, world, step, csv);
        if (cli->frames && cli->frames[0] && (step % cli->stride) == 0) {
            char path[512];
            snprintf(path, sizeof(path), "%s/frame_%04d.ppm", cli->frames, step / cli->stride);
            if (!frame_write_ppm(path, world, scenario, step)) fprintf(stderr, "Failed to write %s\n", path);
        }
    }
    scenario_report(scenario, world, stdout);
    scenario_report(scenario, world, csv);
    fclose(csv);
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
    SDL_Texture *disc = ren ? disc_texture_create(ren) : NULL;
    SDL_Texture *bg = NULL;
    Camera cam;
    cam.x = 0.0f;
    cam.y = 0.0f;
    cam.speed = 0.0f;
    cam.scale = 1.0f;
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
            float x = 6.0f + (float)(i % cols) * (788.0f / (float)cols);
            float y = 6.0f + (float)(i / cols) * (588.0f / (float)(rows > 1 ? rows : 1));
            world_place_in_mob(world, id, 2.0f, x, y);
        }
        mob_set_goal(world, id, vec2(400.0f, 300.0f));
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
        if (ren && disc) {
            const int frames = 20;
            t0 = bench_now_ms();
            for (int f = 0; f < frames; ++f) {
                render_world_sdl(ren, &cam, disc, &bg, world, NULL, 0);
                SDL_RenderPresent(ren);
            }
            t1 = bench_now_ms();
            render_ms = (t1 - t0) / (double)frames;
            t0 = bench_now_ms();
            for (int f = 0; f < frames; ++f) {
                world_step(world);
                render_world_sdl(ren, &cam, disc, &bg, world, NULL, 0);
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
    if (bg) SDL_DestroyTexture(bg);
    if (disc) SDL_DestroyTexture(disc);
    if (ren) SDL_DestroyRenderer(ren);
    if (win) SDL_DestroyWindow(win);
    SDL_Quit();
    fclose(fp);
    return 0;
}

static int run_record(const Cli *cli) {
    const char *out = cli->out ? cli->out : "out.mp4";
    World *world = world_create(4096, 256);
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
    World *world = world_create(4096, 256);
    if (!world) return 1;
    world_seed(world, cli->seed);
    Scenario *scenario = scenario_begin(world, cli->scenario ? cli->scenario : "war_shukai", cli->seed);
    if (!scenario) {
        world_destroy(world);
        return 1;
    }
    for (int step = 0; step < 80; ++step) {
        world_step(world);
        scenario_after_step(scenario, world, step);
    }
    const int dw = 1280, dh = 800;
    uint8_t *buf = malloc((size_t)dw * (size_t)dh * 3u);
    int ok = buf && frame_fill(buf, dw, dh, world, scenario, 80, 1);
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

static int ui_in_rect(int mx, int my, int x, int y, int w, int h) {
    return mx >= x && mx < x + w && my >= y && my < y + h;
}

static void ui_button(SDL_Renderer *r, Camera *cam, GlyphAtlas *atlas,
                      int x, int y, int w, int h, const char *label,
                      int active, int primary, int hovered) {
    SDL_Rect rc_box = {x, y, w, h};
    if (primary) {
        SDL_SetRenderDrawColor(r, hovered ? 48 : 34, hovered ? 148 : 122, hovered ? 92 : 74, 240);
    } else if (active) {
        SDL_SetRenderDrawColor(r, hovered ? 64 : 46, hovered ? 104 : 82, hovered ? 168 : 138, 235);
    } else {
        SDL_SetRenderDrawColor(r, hovered ? 48 : 28, hovered ? 54 : 34, hovered ? 68 : 46, 225);
    }
    SDL_RenderFillRect(r, &rc_box);
    if (active || primary || hovered) {
        SDL_SetRenderDrawColor(r, primary ? 110 : 120, primary ? 235 : 175, primary ? 160 : 255, 255);
    } else {
        SDL_SetRenderDrawColor(r, 78, 90, 114, 200);
    }
    SDL_RenderDrawRect(r, &rc_box);
    int tw = (int)strlen(label) * 7;
    int tx = x + (w - tw) / 2;
    if (tx < x + 6) tx = x + 6;
    int ty = y + (h - 14) / 2;
    render_text_colored(r, cam, atlas, label, tx, ty, 238, 244, 255);
}

typedef struct {
    MobId id;
    int count;
    uint8_t faction;
    uint8_t unit_type;
    float mean_stamina;
} UiRosterCard;

static int ui_collect_roster(World *w, uint8_t filter_faction, UiRosterCard *out, int max_cards) {
    int n = 0;
    const Swarm *sw = world_swarm(w);
    if (!sw) return 0;
    for (int m = 0; m < 64 && n < max_cards; ++m) {
        if (!mob_alive(w, m)) continue;
        int cnt = 0;
        uint8_t fac = 0, ut = 0;
        float stam = 0.0f;
        for (size_t i = 0; i < sw->count; ++i) {
            if (world_agent_mob(w, i) == m && sw->state[i] != AGENT_DEAD) {
                if (cnt == 0) {
                    fac = sw->faction[i];
                    ut = sw->unit_type[i];
                }
                stam += sw->stamina[i];
                cnt++;
            }
        }
        if (cnt == 0) continue;
        if (filter_faction != 0 && fac != filter_faction) continue;
        out[n].id = m;
        out[n].count = cnt;
        out[n].faction = fac;
        out[n].unit_type = ut;
        out[n].mean_stamina = stam / (float)cnt;
        n++;
    }
    return n;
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
    TTF_Font *font = NULL;
    Camera *world_camera = NULL;
    Camera *screen_camera = NULL;
    GlyphAtlas *glyphatlas = NULL;
    SDL_Texture *disc_tex = NULL;
    SDL_Texture *bg_tex = NULL;
    World *world = NULL;
    Scenario *scenario = NULL;
    FILE *perf_csv = NULL;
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
    MobId selected = MOB_NONE;
    AgentSet selection;
    selection.agents = NULL;
    selection.count = 0;
    int paused = 0;
    int step_once = 0;
    int dragging = 0;
    float drag_x0 = 0.0f, drag_y0 = 0.0f, drag_x1 = 0.0f, drag_y1 = 0.0f;
    int sim_step = 0;
    float sim_mul = 1.0f;
    int tune = 0;
    int colour_mode = 0;
    int wego_mode = cli.wego;
    int wego_hotseat = 0;
    int wego_ai_vs_ai = 0;
    int wego_auto_advance = 0;
    int wego_turn = 1;
    int wego_steps_left = 0;
    int wego_shape = FORM_LINE;
    int wego_drill = DRILL_ROTATE_RANKS;
    int wego_delay_idx = 0;
    GeneralStyle wego_ai_style = GEN_TACTICIAN;
    int rdragging = 0;
    float rdrag_x0 = 0.0f, rdrag_y0 = 0.0f, rdrag_x1 = 0.0f, rdrag_y1 = 0.0f;
    const float wego_delays[3] = {0.0f, 1.5f, 3.0f};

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
    font = open_ui_font(FONT_SIZE);
    if (!font) {
        SDL_Log("Failed to load font: %s", TTF_GetError());
        goto cleanup;
    }
    window = SDL_CreateWindow(
        "Swarm",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        WIN_WIDTH, WIN_HEIGHT, SDL_WINDOW_SHOWN
    );
    if (!window) {
        SDL_Log("Window creation failed: %s", SDL_GetError());
        goto cleanup;
    }
    Uint32 renderer_flags = SDL_RENDERER_ACCELERATED;
    const char *novsync = getenv("SWARM_NOVSYNC");
    if (!(novsync && novsync[0] == '1')) renderer_flags |= SDL_RENDERER_PRESENTVSYNC;
    renderer = SDL_CreateRenderer(window, -1, renderer_flags);
    if (!renderer) renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
    if (!renderer) {
        SDL_Log("Renderer creation failed: %s", SDL_GetError());
        goto cleanup;
    }

    world_camera = camera_create(0.0f, 0.0f, CAMERA_SPEED, 1.0f);
    screen_camera = camera_create(0.0f, 0.0f, 0.0f, 1.0f);
    glyphatlas = glyphatlas_create(renderer, font, (uint16_t)33, (uint16_t)126);
    disc_tex = disc_texture_create(renderer);
    if (!world_camera || !screen_camera || !glyphatlas) {
        fprintf(stderr, "Failed to create view\n");
        goto cleanup;
    }
    world = world_create(4096, 256);
    if (!world) goto cleanup;
    world_seed(world, cli.seed);
    scenario = scenario_begin(world, scenario_name, cli.seed);
    if (!scenario) goto cleanup;
    for (int i = 0; i < world_mob_slots(); ++i) {
        if (mob_alive(world, i)) {
            selected = i;
            break;
        }
    }
    if (wego_mode) {
        paused = 1;
        world_wego_set_phase(world, WEGO_PLAN_BLUE, wego_turn, 0);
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

    bool running = true;
    SDL_Event event;
    uint32_t last_tick = SDL_GetTicks();
    float accumulator = 0.0f;

    while (running) {
        while (SDL_PollEvent(&event)) {
            switch (event.type) {
                case SDL_QUIT:
                    running = false;
                    break;
                case SDL_KEYDOWN:
                    curr_keys[event.key.keysym.scancode] = true;
                    break;
                case SDL_KEYUP:
                    curr_keys[event.key.keysym.scancode] = false;
                    break;
                case SDL_MOUSEBUTTONDOWN:
                    if (event.button.button == SDL_BUTTON_RIGHT) {
                        int wph = world_wego_phase(world);
                        if (wego_mode && (wph == WEGO_PLAN_BLUE || wph == WEGO_PLAN_RED)) {
                            rdragging = 1;
                            rdrag_x0 = rdrag_x1 = (float)event.button.x;
                            rdrag_y0 = rdrag_y1 = (float)event.button.y;
                        } else {
                            float wx = screen_to_world_x(world_camera, (float)event.button.x);
                            float wy = screen_to_world_y(world_camera, (float)event.button.y);
                            if (mob_alive(world, selected)) mob_set_goal(world, selected, vec2(wx, wy));
                        }
                    } else if (event.button.button == SDL_BUTTON_LEFT) {
                        int mx = event.button.x, my = event.button.y;
                        if (my >= WIN_HEIGHT - 84) {
                            /* Roster cards (x=12..516, 6 cards of 80x68) */
                            UiRosterCard cards[6];
                            int wph = world_wego_phase(world);
                            uint8_t fac_filter = (wego_mode && wph == WEGO_PLAN_RED) ? 2 : (wego_mode ? 1 : 0);
                            int ncards = ui_collect_roster(world, fac_filter, cards, 6);
                            for (int ci = 0; ci < ncards; ++ci) {
                                int cx = 12 + ci * 84;
                                if (ui_in_rect(mx, my, cx, WIN_HEIGHT - 76, 78, 68)) {
                                    selected = cards[ci].id;
                                }
                            }
                            /* Formation / Doctrine / Delay buttons (WEGO 1P/2P) */
                            if (wego_mode && !wego_ai_vs_ai) {
                                if (ui_in_rect(mx, my, 524, WIN_HEIGHT - 76, 126, 30)) wego_shape = (wego_shape + 1) % 5;
                                if (ui_in_rect(mx, my, 524, WIN_HEIGHT - 40, 126, 30)) wego_drill = (wego_drill + 1) % 5;
                                if (ui_in_rect(mx, my, 658, WIN_HEIGHT - 76, 92, 30))  wego_delay_idx = (wego_delay_idx + 1) % 3;
                                if (ui_in_rect(mx, my, 658, WIN_HEIGHT - 40, 92, 30))  {
                                    wego_ai_style = (GeneralStyle)(((int)wego_ai_style + 1) % 3);
                                }
                            } else if (wego_mode && wego_ai_vs_ai) {
                                if (ui_in_rect(mx, my, 524, WIN_HEIGHT - 76, 136, 30)) wego_auto_advance = !wego_auto_advance;
                                if (ui_in_rect(mx, my, 524, WIN_HEIGHT - 40, 136, 30)) {
                                    wego_ai_style = (GeneralStyle)(((int)wego_ai_style + 1) % 3);
                                }
                            }
                            /* Mode & Commit buttons */
                            if (ui_in_rect(mx, my, 924, WIN_HEIGHT - 76, 96, 30)) {
                                wego_mode = !wego_mode;
                                if (wego_mode) {
                                    paused = 1; wego_turn = 1; wego_steps_left = 0;
                                    world_wego_clear_orders(world, 0);
                                    world_wego_set_phase(world, WEGO_PLAN_BLUE, wego_turn, 0);
                                } else {
                                    world_wego_clear_orders(world, 0);
                                    world_wego_set_phase(world, WEGO_OFF, 0, 0);
                                    paused = 0;
                                }
                            }
                            if (wego_mode && ui_in_rect(mx, my, 924, WIN_HEIGHT - 40, 96, 30)) {
                                wego_ai_vs_ai = !wego_ai_vs_ai;
                                if (wego_ai_vs_ai) wego_hotseat = 0;
                            }
                            if (wego_mode && ui_in_rect(mx, my, 1028, WIN_HEIGHT - 76, 236, 66)) {
                                int wph2 = world_wego_phase(world);
                                if (wego_ai_vs_ai && (wph2 == WEGO_PLAN_BLUE || wph2 == WEGO_PLAN_RED)) {
                                    world_wego_clear_orders(world, 0);
                                    world_wego_ai_plan(world, 1, GEN_TACTICIAN, 0.25f);
                                    world_wego_ai_plan(world, 2, wego_ai_style, 0.30f);
                                    world_wego_commit(world);
                                    wego_steps_left = 400;
                                    world_wego_set_phase(world, WEGO_RESOLVE, wego_turn, wego_steps_left);
                                    paused = 0; accumulator = 0.0f;
                                } else if (wph2 == WEGO_PLAN_BLUE && wego_hotseat) {
                                    world_wego_set_phase(world, WEGO_PLAN_RED, wego_turn, 0);
                                } else if (wph2 == WEGO_PLAN_BLUE || wph2 == WEGO_PLAN_RED) {
                                    if (!wego_hotseat && wph2 == WEGO_PLAN_BLUE) {
                                        world_wego_ai_plan(world, 2, wego_ai_style, 0.35f);
                                    }
                                    world_wego_commit(world);
                                    wego_steps_left = 400;
                                    world_wego_set_phase(world, WEGO_RESOLVE, wego_turn, wego_steps_left);
                                    paused = 0; accumulator = 0.0f;
                                }
                            }
                        } else {
                            dragging = 1;
                            drag_x0 = drag_x1 = (float)mx;
                            drag_y0 = drag_y1 = (float)my;
                        }
                    }
                    break;
                case SDL_MOUSEMOTION:
                    if (dragging) {
                        drag_x1 = (float)event.motion.x;
                        drag_y1 = (float)event.motion.y;
                    }
                    if (rdragging) {
                        rdrag_x1 = (float)event.motion.x;
                        rdrag_y1 = (float)event.motion.y;
                    }
                    break;
                case SDL_MOUSEBUTTONUP:
                    if (event.button.button == SDL_BUTTON_RIGHT && rdragging) {
                        rdragging = 0;
                        rdrag_x1 = (float)event.button.x;
                        rdrag_y1 = (float)event.button.y;
                        int wph = world_wego_phase(world);
                        if (mob_alive(world, selected) && (wph == WEGO_PLAN_BLUE || wph == WEGO_PLAN_RED)) {
                            float x0 = screen_to_world_x(world_camera, rdrag_x0);
                            float y0 = screen_to_world_y(world_camera, rdrag_y0);
                            float x1 = screen_to_world_x(world_camera, rdrag_x1);
                            float y1 = screen_to_world_y(world_camera, rdrag_y1);
                            float dx = x1 - x0;
                            float dy = y1 - y0;
                            float d = sqrtf(dx * dx + dy * dy);
                            float S = world_px_per_meter(world);
                            if (S < 1.0f) S = 18.0f;
                            WegoOrder o;
                            memset(&o, 0, sizeof(o));
                            o.active = 1;
                            o.faction = (wph == WEGO_PLAN_BLUE) ? 1 : 2;
                            o.cmd_node = CMD_NONE;
                            o.mob_id = selected;
                            o.anchor = vec2(x0, y0);
                            o.facing_rad = (d > 6.0f) ? atan2f(dy, dx) : (o.faction == 1 ? 0.0f : 3.14159265f);
                            o.frontage_m = (d > 14.0f) ? fminf(24.0f, d / S) : 0.0f;
                            o.target_ranks = 4;
                            o.spacing_m = 0.85f;
                            o.shape = wego_shape;
                            o.doctrine = wego_drill;
                            o.delay_s = wego_delays[wego_delay_idx];
                            world_wego_queue_order(world, &o);
                        }
                    } else if (event.button.button == SDL_BUTTON_LEFT && dragging) {
                        dragging = 0;
                        drag_x1 = (float)event.button.x;
                        drag_y1 = (float)event.button.y;
                        float x0 = screen_to_world_x(world_camera, drag_x0);
                        float y0 = screen_to_world_y(world_camera, drag_y0);
                        float x1 = screen_to_world_x(world_camera, drag_x1);
                        float y1 = screen_to_world_y(world_camera, drag_y1);
                        agentset_free(&selection);
                        if (fabsf(x1 - x0) < 6.0f && fabsf(y1 - y0) < 6.0f) {
                            selection = select_radius(world, 0.5f * (x0 + x1), 0.5f * (y0 + y1), 18.0f);
                        } else {
                            float rx = x0 < x1 ? x0 : x1;
                            float ry = y0 < y1 ? y0 : y1;
                            selection = select_rect(world, region_rect(rx, ry, fabsf(x1 - x0), fabsf(y1 - y0)));
                        }
                        if (selection.count > 0) selected = world_agent_mob(world, selection.agents[0]);
                    }
                    break;
                default:
                    break;
            }
        }

        const char *switch_names[] = {
            "evac_fis", "evac_lanes", "evac_react", "evac_smoke", "evac_terrain",
            "war_ridge", "war_king", "war_cannae", "war_shukai"
        };
        for (int i = 0; i < 9; ++i) {
            SDL_Scancode code = (SDL_Scancode)(SDL_SCANCODE_1 + i);
            if (!(curr_keys[code] && !prev_keys[code])) continue;
            World *rebuilt = world_create(4096, 256);
            if (!rebuilt) break;
            world_seed(rebuilt, cli.seed);
            Scenario *next = scenario_begin(rebuilt, switch_names[i], cli.seed);
            if (!next) {
                world_destroy(rebuilt);
                break;
            }
            scenario_free(scenario);
            world_destroy(world);
            agentset_free(&selection);
            world = rebuilt;
            scenario = next;
            snprintf(scenario_name, sizeof(scenario_name), "%s", switch_names[i]);
            selected = MOB_NONE;
            for (int m = 0; m < world_mob_slots(); ++m) {
                if (mob_alive(world, m)) {
                    selected = m;
                    break;
                }
            }
            accumulator = 0.0f;
            sim_step = 0;
        }
        if (curr_keys[SDL_SCANCODE_TAB] && !prev_keys[SDL_SCANCODE_TAB]) {
            int start = selected;
            for (int k = 0; k < world_mob_slots(); ++k) {
                start++;
                if (start < 0 || start >= world_mob_slots()) start = 0;
                if (mob_alive(world, start)) {
                    selected = start;
                    break;
                }
            }
        }
        if (curr_keys[SDL_SCANCODE_F1] && !prev_keys[SDL_SCANCODE_F1]) show_debug = !show_debug;
        if (curr_keys[SDL_SCANCODE_SPACE] && !prev_keys[SDL_SCANCODE_SPACE]) {
            paused = !paused;
            accumulator = 0.0f;
        }
        if (curr_keys[SDL_SCANCODE_PERIOD] && !prev_keys[SDL_SCANCODE_PERIOD]) step_once = 1;
        if (curr_keys[SDL_SCANCODE_G] && !prev_keys[SDL_SCANCODE_G] && selection.count > 0) {
            MobParams grouped = mob_alive(world, selected) ? mob_params(world, selected)
                                                           : mob_params(world, MOB_NONE);
            if (!mob_alive(world, selected)) {
                grouped.v0 = 50.0f;
                grouped.tau = 0.5f;
                grouped.r_min = 5.0f;
                grouped.r_max = 5.0f;
                grouped.A = 160.0f;
                grouped.B = 2.5f;
                grouped.aggression = 1.0f;
                grouped.colour = 0xFFFFFFu;
            }
            MobId grouped_id = mob_from_selection(world, &selection, grouped);
            if (grouped_id != MOB_NONE) selected = grouped_id;
        }
        if (curr_keys[SDL_SCANCODE_RIGHTBRACKET] && !prev_keys[SDL_SCANCODE_RIGHTBRACKET] && sim_mul < 8.0f) sim_mul *= 2.0f;
        if (curr_keys[SDL_SCANCODE_LEFTBRACKET] && !prev_keys[SDL_SCANCODE_LEFTBRACKET] && sim_mul > 0.25f) sim_mul *= 0.5f;
        if (curr_keys[SDL_SCANCODE_UP] && !prev_keys[SDL_SCANCODE_UP]) tune = (tune + 3) % 4;
        if (curr_keys[SDL_SCANCODE_DOWN] && !prev_keys[SDL_SCANCODE_DOWN]) tune = (tune + 1) % 4;
        if (mob_alive(world, selected) &&
            ((curr_keys[SDL_SCANCODE_RIGHT] && !prev_keys[SDL_SCANCODE_RIGHT]) ||
             (curr_keys[SDL_SCANCODE_LEFT] && !prev_keys[SDL_SCANCODE_LEFT]))) {
            float dir = curr_keys[SDL_SCANCODE_RIGHT] ? 1.0f : -1.0f;
            MobParams cur = mob_params(world, selected);
            if (tune == 0) mob_set_speed(world, selected, cur.v0 + dir * 5.0f);
            else if (tune == 1) mob_set_tau(world, selected, cur.tau + dir * 0.05f);
            else if (tune == 2) mob_set_panic(world, selected, cur.panic + dir * 0.1f);
            else mob_set_keep_right(world, selected, mob_keep_right(world, selected) + dir * 0.05f);
        }
        if (curr_keys[SDL_SCANCODE_C] && !prev_keys[SDL_SCANCODE_C]) colour_mode = (colour_mode + 1) % 3;
        if (mob_alive(world, selected)) {
            int mx = 0, my = 0;
            SDL_GetMouseState(&mx, &my);
            float wx = screen_to_world_x(world_camera, (float)mx);
            float wy = screen_to_world_y(world_camera, (float)my);
            if (curr_keys[SDL_SCANCODE_F] && !prev_keys[SDL_SCANCODE_F]) mob_flee(world, selected, vec2(wx, wy), 160.0f);
            if (curr_keys[SDL_SCANCODE_T] && !prev_keys[SDL_SCANCODE_T]) mob_attract(world, selected, vec2(wx, wy));
            if (curr_keys[SDL_SCANCODE_Y] && !prev_keys[SDL_SCANCODE_Y]) mob_disperse(world, selected, vec2(wx, wy), 80.0f, 2.0f);
            if (curr_keys[SDL_SCANCODE_P] && !prev_keys[SDL_SCANCODE_P]) {
                float p = mob_params(world, selected).panic >= 0.5f ? 0.0f : 1.0f;
                mob_set_panic(world, selected, p);
            }
            if (curr_keys[SDL_SCANCODE_U] && !prev_keys[SDL_SCANCODE_U] && selection.count > 0) {
                mob_follow(world, selected, (int)selection.agents[0]);
            }
        }
        /* Stage 4: WEGO simultaneous turn-based controls */
        if (curr_keys[SDL_SCANCODE_V] && !prev_keys[SDL_SCANCODE_V]) {
            wego_mode = !wego_mode;
            if (wego_mode) {
                paused = 1;
                wego_turn = 1;
                wego_steps_left = 0;
                world_wego_clear_orders(world, 0);
                world_wego_set_phase(world, WEGO_PLAN_BLUE, wego_turn, 0);
            } else {
                world_wego_clear_orders(world, 0);
                world_wego_set_phase(world, WEGO_OFF, 0, 0);
                paused = 0;
            }
        }
        if (wego_mode) {
            if (curr_keys[SDL_SCANCODE_H] && !prev_keys[SDL_SCANCODE_H]) {
                wego_hotseat = !wego_hotseat;
                if (wego_hotseat) wego_ai_vs_ai = 0;
            }
            if (curr_keys[SDL_SCANCODE_B] && !prev_keys[SDL_SCANCODE_B]) {
                wego_ai_vs_ai = !wego_ai_vs_ai;
                if (wego_ai_vs_ai) wego_hotseat = 0;
            }
            if (curr_keys[SDL_SCANCODE_N] && !prev_keys[SDL_SCANCODE_N]) {
                wego_auto_advance = !wego_auto_advance;
            }
            if (curr_keys[SDL_SCANCODE_K] && !prev_keys[SDL_SCANCODE_K]) {
                wego_ai_style = (GeneralStyle)(((int)wego_ai_style + 1) % 3);
            }
            if (curr_keys[SDL_SCANCODE_Q] && !prev_keys[SDL_SCANCODE_Q]) wego_shape = (wego_shape + 1) % 5;
            if (curr_keys[SDL_SCANCODE_E] && !prev_keys[SDL_SCANCODE_E]) wego_drill = (wego_drill + 1) % 5;
            if (curr_keys[SDL_SCANCODE_X] && !prev_keys[SDL_SCANCODE_X]) wego_delay_idx = (wego_delay_idx + 1) % 3;
            if (curr_keys[SDL_SCANCODE_RETURN] && !prev_keys[SDL_SCANCODE_RETURN]) {
                int wph = world_wego_phase(world);
                if (wego_ai_vs_ai && (wph == WEGO_PLAN_BLUE || wph == WEGO_PLAN_RED)) {
                    world_wego_clear_orders(world, 0);
                    world_wego_ai_plan(world, 1, GEN_TACTICIAN, 0.25f);
                    world_wego_ai_plan(world, 2, wego_ai_style, 0.30f);
                    world_wego_commit(world);
                    wego_steps_left = 400; /* 4.0 s simultaneous resolution */
                    world_wego_set_phase(world, WEGO_RESOLVE, wego_turn, wego_steps_left);
                    paused = 0;
                    accumulator = 0.0f;
                } else if (wph == WEGO_PLAN_BLUE && wego_hotseat) {
                    world_wego_set_phase(world, WEGO_PLAN_RED, wego_turn, 0);
                } else if (wph == WEGO_PLAN_BLUE || wph == WEGO_PLAN_RED) {
                    if (!wego_hotseat && wph == WEGO_PLAN_BLUE) {
                        world_wego_ai_plan(world, 2, wego_ai_style, 0.35f);
                    }
                    world_wego_commit(world);
                    wego_steps_left = 400; /* 4.0 s simultaneous resolution */
                    world_wego_set_phase(world, WEGO_RESOLVE, wego_turn, wego_steps_left);
                    paused = 0;
                    accumulator = 0.0f;
                }
            }
        }

        uint32_t this_tick = SDL_GetTicks();
        uint32_t frame_tick = this_tick - last_tick;
        float frame_second = fminf(0.05f, frame_tick / 1000.0f);
        last_tick = this_tick;

        float cam_step = (world_camera->speed / world_camera->scale) * frame_second;
        world_camera->x -= cam_step * curr_keys[SDL_SCANCODE_A];
        world_camera->x += cam_step * curr_keys[SDL_SCANCODE_D];
        world_camera->y -= cam_step * curr_keys[SDL_SCANCODE_W];
        world_camera->y += cam_step * curr_keys[SDL_SCANCODE_S];
        if (world_camera->scale < MAX_SCALE && curr_keys[SDL_SCANCODE_EQUALS] && !prev_keys[SDL_SCANCODE_EQUALS]) world_camera->scale *= ZOOM_SCALE;
        if (world_camera->scale > MIN_SCALE && curr_keys[SDL_SCANCODE_MINUS] && !prev_keys[SDL_SCANCODE_MINUS]) world_camera->scale /= ZOOM_SCALE;
        if (curr_keys[SDL_SCANCODE_R]) {
            world_camera->x = world_camera->y = 0;
            world_camera->scale = 1;
        }

        Swarm *swarm = world_swarm(world);
        uint32_t substeps = 0;
        if (!paused) accumulator += frame_second * PHYSICS_SPEEDUP * sim_mul;
        while (accumulator >= PHYSICS_DT) {
            accumulator -= PHYSICS_DT;
            world_step(world);
            scenario_after_step(scenario, world, sim_step++);
            substeps++;
            swarm = world_swarm(world);
            if (wego_mode && world_wego_phase(world) == WEGO_RESOLVE) {
                wego_steps_left--;
                if (wego_steps_left <= 0) {
                    wego_turn++;
                    world_wego_clear_orders(world, 0);
                    if (wego_ai_vs_ai && wego_auto_advance) {
                        world_wego_ai_plan(world, 1, GEN_TACTICIAN, 0.25f);
                        world_wego_ai_plan(world, 2, wego_ai_style, 0.30f);
                        world_wego_commit(world);
                        wego_steps_left = 400;
                        world_wego_set_phase(world, WEGO_RESOLVE, wego_turn, wego_steps_left);
                    } else {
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
            swarm = world_swarm(world);
        }

        render_world_sdl(renderer, world_camera, disc_tex, &bg_tex, world, scenario, colour_mode);
        for (size_t i = 0; i < selection.count; ++i) {
            size_t a = selection.agents[i];
            if (a >= swarm->count) continue;
            render_ring_sdl(renderer, world_camera, swarm->x[a], swarm->y[a],
                            swarm->r[a] + 2.0f, 1.8f, 255, 255, 255);
        }
        Vec2 goal;
        if (mob_goal_point(world, selected, &goal)) {
            SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255);
            render_segment(renderer, world_camera, goal.x - 10.0f, goal.y, goal.x + 10.0f, goal.y);
            render_segment(renderer, world_camera, goal.x, goal.y - 10.0f, goal.x, goal.y + 10.0f);
        }
        const char *shapes[] = {"LINE", "WEDGE", "RING", "SQUARE", "SKIRMISH"};
        const char *drills[] = {"NONE", "ROTATE", "BRACE", "PUSH", "SKIRMISH"};
        if (rdragging) {
            SDL_SetRenderDrawColor(renderer, 250, 215, 70, 255);
            SDL_RenderDrawLine(renderer, (int)rdrag_x0, (int)rdrag_y0, (int)rdrag_x1, (int)rdrag_y1);
            float dx = rdrag_x1 - rdrag_x0, dy = rdrag_y1 - rdrag_y0;
            float len = sqrtf(dx * dx + dy * dy);
            if (len > 8.0f) {
                float ux = dx / len, uy = dy / len;
                float px = -uy, py = ux;
                SDL_RenderDrawLine(renderer, (int)rdrag_x1, (int)rdrag_y1,
                                   (int)(rdrag_x1 - ux * 12.0f + px * 6.0f), (int)(rdrag_y1 - uy * 12.0f + py * 6.0f));
                SDL_RenderDrawLine(renderer, (int)rdrag_x1, (int)rdrag_y1,
                                   (int)(rdrag_x1 - ux * 12.0f - px * 6.0f), (int)(rdrag_y1 - uy * 12.0f - py * 6.0f));
            }
            char drag_lbl[64];
            snprintf(drag_lbl, sizeof(drag_lbl), "%s | %s | +%.1fs",
                     shapes[wego_shape], drills[wego_drill], wego_delays[wego_delay_idx]);
            render_text_colored(renderer, screen_camera, glyphatlas, drag_lbl,
                                (int)rdrag_x1 + 12, (int)rdrag_y1 - 18, 250, 225, 110);
        }
        if (dragging) {
            int x0 = (int)drag_x0, y0 = (int)drag_y0, x1 = (int)drag_x1, y1 = (int)drag_y1;
            if (x1 < x0) { int t = x0; x0 = x1; x1 = t; }
            if (y1 < y0) { int t = y0; y0 = y1; y1 = t; }
            SDL_Rect box = {x0, y0, x1 - x0, y1 - y0};
            SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255);
            SDL_RenderDrawRect(renderer, &box);
        }

        float fps = frame_tick > 0 ? 1000.0f / (float)frame_tick : 0.0f;
        SceneHud view;
        scenario_hud(scenario, &view);

        int mx_now = 0, my_now = 0;
        SDL_GetMouseState(&mx_now, &my_now);
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);

        /* Top Bar (40px) */
        SDL_Rect top_bar = {0, 0, WIN_WIDTH, 40};
        SDL_SetRenderDrawColor(renderer, 16, 20, 30, 215);
        SDL_RenderFillRect(renderer, &top_bar);
        SDL_SetRenderDrawColor(renderer, 58, 70, 94, 220);
        SDL_RenderDrawLine(renderer, 0, 40, WIN_WIDTH, 40);

        if (view.title[0]) {
            render_text_colored(renderer, screen_camera, glyphatlas, view.title, 16, 12, 232, 238, 248);
        }
        if (wego_mode) {
            int wph = world_wego_phase(world);
            char ph_badge[64];
            if (wph == WEGO_RESOLVE) {
                snprintf(ph_badge, sizeof(ph_badge), "TURN %d  RESOLVING %.1fs", wego_turn, wego_steps_left * 0.01f);
            } else {
                snprintf(ph_badge, sizeof(ph_badge), "TURN %d  %s",
                         wego_turn, (wph == WEGO_PLAN_RED) ? "PLAN RED" : (wego_ai_vs_ai ? "AI VS AI" : "PLAN BLUE"));
            }
            render_text_colored(renderer, screen_camera, glyphatlas, ph_badge, WIN_WIDTH / 2 - 90, 12, 250, 215, 95);
        }
        int ba = 0, br = 0, bd = 0, ra = 0, rr = 0, rd = 0;
        world_faction_stats(world, 1, &ba, &br, &bd);
        world_faction_stats(world, 2, &ra, &rr, &rd);
        if (ba + ra > 0) {
            char army_lbl[64];
            snprintf(army_lbl, sizeof(army_lbl), "BLUE %d  vs  RED %d", ba, ra);
            render_text_colored(renderer, screen_camera, glyphatlas, army_lbl, WIN_WIDTH - 240, 12, 210, 222, 242);
        } else {
            char stat_lbl[64];
            snprintf(stat_lbl, sizeof(stat_lbl), "N %zu  t %.1fs  %.0f fps", swarm->count, sim_step * 0.01f, fps);
            render_text_colored(renderer, screen_camera, glyphatlas, stat_lbl, WIN_WIDTH - 220, 12, 210, 222, 242);
        }

        /* Bottom Command Bar (84px) */
        SDL_Rect bot_bar = {0, WIN_HEIGHT - 84, WIN_WIDTH, 84};
        SDL_SetRenderDrawColor(renderer, 16, 20, 30, 232);
        SDL_RenderFillRect(renderer, &bot_bar);
        SDL_SetRenderDrawColor(renderer, 62, 74, 98, 235);
        SDL_RenderDrawLine(renderer, 0, WIN_HEIGHT - 84, WIN_WIDTH, WIN_HEIGHT - 84);

        /* Unit Roster Cards (up to 6) */
        UiRosterCard cards[6];
        int wph_ui = world_wego_phase(world);
        uint8_t fac_filter = (wego_mode && wph_ui == WEGO_PLAN_RED) ? 2 : (wego_mode ? 1 : 0);
        int ncards = ui_collect_roster(world, fac_filter, cards, 6);
        for (int ci = 0; ci < ncards; ++ci) {
            int cx = 12 + ci * 84;
            int cy = WIN_HEIGHT - 76;
            int is_sel = (cards[ci].id == selected);
            int hov = ui_in_rect(mx_now, my_now, cx, cy, 78, 68);
            SDL_Rect card_rc = {cx, cy, 78, 68};
            SDL_SetRenderDrawColor(renderer, is_sel ? 42 : (hov ? 36 : 24), is_sel ? 68 : (hov ? 44 : 30), is_sel ? 112 : (hov ? 60 : 42), 235);
            SDL_RenderFillRect(renderer, &card_rc);
            SDL_SetRenderDrawColor(renderer, is_sel ? 120 : 72, is_sel ? 185 : 86, is_sel ? 255 : 112, 255);
            SDL_RenderDrawRect(renderer, &card_rc);
            const char *ut_str = (cards[ci].unit_type == UNIT_CAVALRY) ? "CAV" :
                                 (cards[ci].unit_type == UNIT_ARCHER)  ? "ARC" : "INF";
            char c_top[24], c_cnt[16];
            snprintf(c_top, sizeof(c_top), "%s #%d", ut_str, (int)cards[ci].id);
            snprintf(c_cnt, sizeof(c_cnt), "%d", cards[ci].count);
            render_text_colored(renderer, screen_camera, glyphatlas, c_top, cx + 8, cy + 8,
                                cards[ci].faction == 2 ? 245 : 135, 190, cards[ci].faction == 2 ? 135 : 255);
            render_text_colored(renderer, screen_camera, glyphatlas, c_cnt, cx + 8, cy + 28, 240, 244, 252);
            /* Mini stamina bar */
            SDL_Rect stam_bg = {cx + 8, cy + 52, 62, 6};
            SDL_SetRenderDrawColor(renderer, 12, 14, 20, 255);
            SDL_RenderFillRect(renderer, &stam_bg);
            int sw_px = (int)(62.0f * fmaxf(0.0f, fminf(1.0f, cards[ci].mean_stamina)));
            SDL_Rect stam_fg = {cx + 8, cy + 52, sw_px, 6};
            SDL_SetRenderDrawColor(renderer, 95, 210, 130, 255);
            SDL_RenderFillRect(renderer, &stam_fg);
        }

        if (wego_mode && !wego_ai_vs_ai) {
            char b_q[32], b_e[32], b_x[24], b_k[32];
            snprintf(b_q, sizeof(b_q), "[Q] %s", shapes[wego_shape]);
            snprintf(b_e, sizeof(b_e), "[E] %s", drills[wego_drill]);
            snprintf(b_x, sizeof(b_x), "[X] +%.1fs", wego_delays[wego_delay_idx]);
            snprintf(b_k, sizeof(b_k), "[K] %s", ai_general_style_name(wego_ai_style));
            ui_button(renderer, screen_camera, glyphatlas, 524, WIN_HEIGHT - 76, 126, 30, b_q, 0, 0, ui_in_rect(mx_now, my_now, 524, WIN_HEIGHT - 76, 126, 30));
            ui_button(renderer, screen_camera, glyphatlas, 524, WIN_HEIGHT - 40, 126, 30, b_e, 0, 0, ui_in_rect(mx_now, my_now, 524, WIN_HEIGHT - 40, 126, 30));
            ui_button(renderer, screen_camera, glyphatlas, 658, WIN_HEIGHT - 76, 92, 30,  b_x, 0, 0, ui_in_rect(mx_now, my_now, 658, WIN_HEIGHT - 76, 92, 30));
            ui_button(renderer, screen_camera, glyphatlas, 658, WIN_HEIGHT - 40, 92, 30,  b_k, 0, 0, ui_in_rect(mx_now, my_now, 658, WIN_HEIGHT - 40, 92, 30));
            render_text_colored(renderer, screen_camera, glyphatlas, "LeftClick: Select  RightDrag: Order", 762, WIN_HEIGHT - 48, 155, 168, 192);
        } else if (wego_mode && wego_ai_vs_ai) {
            char b_n[32], b_k[32];
            snprintf(b_n, sizeof(b_n), "[N] Auto: %s", wego_auto_advance ? "ON" : "OFF");
            snprintf(b_k, sizeof(b_k), "[K] %s", ai_general_style_name(wego_ai_style));
            ui_button(renderer, screen_camera, glyphatlas, 524, WIN_HEIGHT - 76, 136, 30, b_n, wego_auto_advance, 0, ui_in_rect(mx_now, my_now, 524, WIN_HEIGHT - 76, 136, 30));
            ui_button(renderer, screen_camera, glyphatlas, 524, WIN_HEIGHT - 40, 136, 30, b_k, 0, 0, ui_in_rect(mx_now, my_now, 524, WIN_HEIGHT - 40, 136, 30));
        } else {
            render_text_colored(renderer, screen_camera, glyphatlas, "LeftClick: Select  RightClick: Move  [V] WEGO Mode", 528, WIN_HEIGHT - 48, 155, 168, 192);
        }

        ui_button(renderer, screen_camera, glyphatlas, 924, WIN_HEIGHT - 76, 96, 30,
                  wego_mode ? "[V] WEGO" : "[V] LIVE", wego_mode, 0, ui_in_rect(mx_now, my_now, 924, WIN_HEIGHT - 76, 96, 30));
        if (wego_mode) {
            ui_button(renderer, screen_camera, glyphatlas, 924, WIN_HEIGHT - 40, 96, 30,
                      "[B] AIvAI", wego_ai_vs_ai, 0, ui_in_rect(mx_now, my_now, 924, WIN_HEIGHT - 40, 96, 30));
            ui_button(renderer, screen_camera, glyphatlas, 1028, WIN_HEIGHT - 76, 236, 66,
                      wego_ai_vs_ai ? "[Enter] NEXT TURN" : "[Enter] COMMIT TURN",
                      0, 1, ui_in_rect(mx_now, my_now, 1028, WIN_HEIGHT - 76, 236, 66));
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
        if (run_seconds > 0.0f && elapsed_ms >= (uint32_t)(run_seconds * 1000.0f)) running = false;

        #if DEBUG
        if (show_debug) {
            #if DEBUG_DELTATIME
            char dt_text[32];
            snprintf(dt_text, sizeof(dt_text), "%u ms", frame_tick);
            render_text_colored(renderer, screen_camera, glyphatlas, dt_text, 10, 28, 0, 0, 0);
            #endif
            #if DEBUG_CAMERA_POS
            SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
            SDL_RenderDrawRect(renderer, &(SDL_Rect){
                (float)WIN_WIDTH  * (1 - 1/ZOOM_SCALE)/2.0f,
                (float)WIN_HEIGHT * (1 - 1/ZOOM_SCALE)/2.0f,
                (float)WIN_WIDTH  * 1 / ZOOM_SCALE,
                (float)WIN_HEIGHT * 1 / ZOOM_SCALE
            });
            #endif
            #if DEBUG_SWARM_COORD
            for (size_t i = 0; i < swarm->count; ++i) {
                char coord_text[32];
                snprintf(coord_text, sizeof(coord_text), "(%.0f, %.0f)", swarm->x[i], swarm->y[i]);
                render_text(renderer, screen_camera, glyphatlas, coord_text, swarm->x[i] + 10, swarm->y[i] - 10);
            }
            #endif
        }
        #endif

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
    agentset_free(&selection);
    scenario_free(scenario);
    world_destroy(world);
    if (bg_tex) SDL_DestroyTexture(bg_tex);
    if (disc_tex) SDL_DestroyTexture(disc_tex);
    glyphatlas_destroy(glyphatlas);
    camera_destroy(screen_camera);
    camera_destroy(world_camera);
    if (renderer) SDL_DestroyRenderer(renderer);
    if (window) SDL_DestroyWindow(window);
    if (font) TTF_CloseFont(font);
    TTF_Quit();
    SDL_Quit();
    return rc;
}
