#define SDL_MAIN_HANDLED
#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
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

int frame_write_ppm(const char *path, World *world, const Scenario *scenario, int step);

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

static int agent_selected(const AgentSet *set, size_t agent) {
    for (size_t i = 0; i < set->count; ++i) {
        if (set->agents[i] == agent) return 1;
    }
    return 0;
}

static void usage(void) {
    fprintf(stderr,
            "usage:\n"
            "  ./main [--scenario NAME] [--seed S]\n"
            "  ./main --headless --scenario NAME --seed S --steps N --csv out.csv [--frames dir] [--stride K]\n"
            "scenarios: funnel, door, settle, lanes, compress, circle_pit, two_doors,\n"
            "          make_way, phantom_jam, desire_paths, herd, sandbox, hardcase\n"
            "keys: 0 funnel, 1 door, 2 settle, 3 lanes, 4 circle pit, 5 two doors,\n"
            "      6 make way, 7 phantom jam, 8 desire paths, 9 herd. Tab cycles mobs,\n"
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
} Cli;

static int parse_cli(int argc, char **argv, Cli *cli) {
    memset(cli, 0, sizeof(*cli));
    cli->stride = 5;
    cli->seed = 0;
    int seed_set = 0;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--headless") == 0) cli->headless = 1;
        else if (strcmp(argv[i], "--scenario") == 0 && i + 1 < argc) cli->scenario = argv[++i];
        else if (strcmp(argv[i], "--seed") == 0 && i + 1 < argc) {
            cli->seed = (uint32_t)strtoul(argv[++i], NULL, 10);
            seed_set = 1;
        } else if (strcmp(argv[i], "--steps") == 0 && i + 1 < argc) cli->steps = atoi(argv[++i]);
        else if (strcmp(argv[i], "--csv") == 0 && i + 1 < argc) cli->csv = argv[++i];
        else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) cli->frames = argv[++i];
        else if (strcmp(argv[i], "--stride") == 0 && i + 1 < argc) cli->stride = atoi(argv[++i]);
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
    if (cli->headless && (!cli->scenario || !cli->csv || cli->steps <= 0)) {
        usage();
        return 0;
    }
    if (cli->stride < 1) cli->stride = 1;
    return 1;
}

static const char *default_scenario(const Cli *cli) {
    if (cli->scenario && cli->scenario[0]) return cli->scenario;
    const char *hard = getenv("SWARM_HARDCASE");
    if (hard && hard[0] == '1') return "hardcase";
    return "funnel";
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

int main(int argc, char **argv) {
    Cli cli;
    if (!parse_cli(argc, argv, &cli)) return argc > 1 ? 1 : 0;
    if (cli.headless) return run_headless(&cli);

    SDL_Window *window = NULL;
    SDL_Renderer *renderer = NULL;
    TTF_Font *font = NULL;
    Camera *world_camera = NULL;
    Camera *screen_camera = NULL;
    GlyphAtlas *glyphatlas = NULL;
    CircleAtlas *circleatlas = NULL;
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
    if (!renderer) {
        SDL_Log("Renderer creation failed: %s", SDL_GetError());
        goto cleanup;
    }

    world_camera = camera_create(0.0f, 0.0f, CAMERA_SPEED, 1.0f);
    screen_camera = camera_create(0.0f, 0.0f, 0.0f, 1.0f);
    glyphatlas = glyphatlas_create(renderer, font, (uint16_t)33, (uint16_t)126);
    circleatlas = circleatlas_create(renderer, 254);
    if (!world_camera || !screen_camera || !glyphatlas || !circleatlas) {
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
                        float wx = screen_to_world_x(world_camera, (float)event.button.x);
                        float wy = screen_to_world_y(world_camera, (float)event.button.y);
                        if (mob_alive(world, selected)) mob_set_goal(world, selected, vec2(wx, wy));
                    } else if (event.button.button == SDL_BUTTON_LEFT) {
                        dragging = 1;
                        drag_x0 = drag_x1 = (float)event.button.x;
                        drag_y0 = drag_y1 = (float)event.button.y;
                    }
                    break;
                case SDL_MOUSEMOTION:
                    if (dragging) {
                        drag_x1 = (float)event.motion.x;
                        drag_y1 = (float)event.motion.y;
                    }
                    break;
                case SDL_MOUSEBUTTONUP:
                    if (event.button.button == SDL_BUTTON_LEFT && dragging) {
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
            "funnel", "door", "settle", "lanes",
            "circle_pit", "two_doors", "make_way", "phantom_jam",
            "desire_paths", "herd"
        };
        for (int i = 0; i < 10; ++i) {
            SDL_Scancode code = (i == 0) ? SDL_SCANCODE_0 : (SDL_Scancode)(SDL_SCANCODE_1 + (i - 1));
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
        Walls *walls = world_walls(world);
        HashGrid *hashgrid = world_hashgrid(world);
        uint32_t substeps = 0;
        if (!paused) accumulator += frame_second * PHYSICS_SPEEDUP;
        while (accumulator >= PHYSICS_DT) {
            accumulator -= PHYSICS_DT;
            world_step(world);
            scenario_after_step(scenario, world, sim_step++);
            substeps++;
            swarm = world_swarm(world);
            walls = world_walls(world);
            hashgrid = world_hashgrid(world);
        }
        if (step_once) {
            world_step(world);
            scenario_after_step(scenario, world, sim_step++);
            step_once = 0;
            substeps++;
            swarm = world_swarm(world);
            walls = world_walls(world);
            hashgrid = world_hashgrid(world);
        }
        UNUSED(hashgrid);

        int crowd_scene = strcmp(scenario_name, "funnel") != 0 && strcmp(scenario_name, "hardcase") != 0;
        if (crowd_scene) SDL_SetRenderDrawColor(renderer, 238, 234, 226, 255);
        else SDL_SetRenderDrawColor(renderer, 50, 150, 255, 255);
        SDL_RenderClear(renderer);
        for (size_t i = 0; i < swarm->count; ++i) {
            uint8_t cr = 43, cg = 58, cb = 103;
            MobId mob = world_agent_mob(world, i);
            if (mob_alive(world, mob)) mob_rgb(world, mob, &cr, &cg, &cb);
            else if (!crowd_scene) { cr = 255; cg = 255; cb = 255; }
            if (agent_selected(&selection, i)) {
                render_circle_float_colored(renderer, world_camera, circleatlas, swarm->r[i] + 2.0f,
                                            swarm->x[i], swarm->y[i], 255, 255, 255);
            }
            render_circle_float_colored(renderer, world_camera, circleatlas, swarm->r[i],
                                        swarm->x[i], swarm->y[i], cr, cg, cb);
        }
        if (crowd_scene) SDL_SetRenderDrawColor(renderer, 27, 36, 68, 255);
        else SDL_SetRenderDrawColor(renderer, 12, 16, 28, 255);
        for (size_t i = 0; i < walls->count; ++i) {
            render_segment(renderer, world_camera, walls->x1[i], walls->y1[i], walls->x2[i], walls->y2[i]);
        }
        Vec2 goal;
        if (mob_goal_point(world, selected, &goal)) {
            SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255);
            render_segment(renderer, world_camera, goal.x - 10.0f, goal.y, goal.x + 10.0f, goal.y);
            render_segment(renderer, world_camera, goal.x, goal.y - 10.0f, goal.x, goal.y + 10.0f);
        }
        if (dragging) {
            int x0 = (int)drag_x0;
            int y0 = (int)drag_y0;
            int x1 = (int)drag_x1;
            int y1 = (int)drag_y1;
            if (x1 < x0) { int t = x0; x0 = x1; x1 = t; }
            if (y1 < y0) { int t = y0; y0 = y1; y1 = t; }
            SDL_Rect box;
            box.x = x0;
            box.y = y0;
            box.w = x1 - x0;
            box.h = y1 - y0;
            SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255);
            SDL_RenderDrawRect(renderer, &box);
        }

        float fps = frame_tick > 0 ? 1000.0f / (float)frame_tick : 0.0f;
        SceneHud view;
        scenario_hud(scenario, &view);
        if (crowd_scene && view.title[0]) {
            render_text_colored(renderer, screen_camera, glyphatlas, view.title, 24, 18, 27, 36, 68);
            char line[96];
            snprintf(line, sizeof(line), "%s %.1f   %s %.1f", view.a_label, view.a, view.b_label, view.b);
            render_text_colored(renderer, screen_camera, glyphatlas, line, WIN_WIDTH - 280, 18, 27, 36, 68);
            render_text_colored(renderer, screen_camera, glyphatlas, view.caption, 48, WIN_HEIGHT - 36, 27, 36, 68);
        } else {
            char hud[160];
            snprintf(hud, sizeof(hud), "%s  mob %d  agents %zu  %s  %.0f fps",
                     scenario_name, (int)selected, swarm->count, paused ? "pause" : "run", fps);
            render_text_colored(renderer, screen_camera, glyphatlas, hud, 8, 6, 255, 255, 255);
        }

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
            #if DEBUG_TEXTURE
            SDL_Rect src = {0, 0, circleatlas->total_width, circleatlas->total_height};
            SDL_Rect dst = {10, 10, circleatlas->total_width, circleatlas->total_height};
            SDL_RenderCopy(renderer, circleatlas->texture, &src, &dst);
            #endif
            #if DEBUG_HASHCELL_RECT
            SDL_SetRenderDrawColor(renderer, 50, 255, 50, 255);
            HashCell *cell, *tmp;
            HASH_ITER(hh, hashgrid->hashtable, cell, tmp) {
                int32_t cx = cell_key_cx(cell->key);
                int32_t cy = cell_key_cy(cell->key);
                render_hashcell(renderer, world_camera, CELL_DIM, cx, cy);
            }
            #endif
            #if DEBUG_HASHCELL_COORD
            SDL_SetRenderDrawColor(renderer, 50, 255, 50, 255);
            HashCell *cell, *tmp;
            HASH_ITER(hh, hashgrid->hashtable, cell, tmp) {
                int32_t cx = cell_key_cx(cell->key);
                int32_t cy = cell_key_cy(cell->key);
                int x = cx * hashgrid->cell_dim;
                int y = cy * hashgrid->cell_dim;
                char coord_text[32];
                snprintf(coord_text, sizeof(coord_text), "(%d, %d)", x, y);
                render_text_colored(renderer, screen_camera, glyphatlas, coord_text, x + 10, y + 10, 50, 255, 50);
            }
            #endif
            #if DEBUG_SWARM_COORD
            for (size_t i = 0; i < swarm->count; ++i) {
                char coord_text[32];
                snprintf(coord_text, sizeof(coord_text), "(%.0f, %.0f)", swarm->x[i], swarm->y[i]);
                render_text(renderer, screen_camera, glyphatlas, coord_text, swarm->x[i] + 10, swarm->y[i] - 10);
            }
            #endif
            #if DEBUG_SWARM_NEIGHBOUR
            SDL_SetRenderDrawColor(renderer, 255, 50, 50, 255);
            for (size_t a = 0; a < swarm->count; ++a) {
                float x = swarm->x[a];
                float y = swarm->y[a];
                int32_t cx = cell_coord(hashgrid->cell_dim, x);
                int32_t cy = cell_coord(hashgrid->cell_dim, y);
                for (int8_t i = -1; i <= 1; ++i) {
                    for (int8_t j = -1; j <= 1; ++j) {
                        HashCell *adj_cell = hashgrid_find(hashgrid, cx + i, cy + j);
                        if (!adj_cell) continue;
                        for (size_t n = 0; n < adj_cell->count; ++n) {
                            size_t adj_a = adj_cell->indices[n];
                            if (a == adj_a) continue;
                            SDL_RenderDrawLine(renderer, x, y, swarm->x[adj_a], swarm->y[adj_a]);
                        }
                    }
                }
            }
            #endif
            #if DEBUG_WALLS
            SDL_SetRenderDrawColor(renderer, 0, 255, 0, 255);
            for (size_t wi = 0; wi < walls->count; wi++) {
                int32_t cx1 = (int32_t)floorf(walls->x1[wi] / hashgrid->cell_dim);
                int32_t cy1 = (int32_t)floorf(walls->y1[wi] / hashgrid->cell_dim);
                int32_t cx2 = (int32_t)floorf(walls->x2[wi] / hashgrid->cell_dim);
                int32_t cy2 = (int32_t)floorf(walls->y2[wi] / hashgrid->cell_dim);
                int32_t dx = abs(cx2 - cx1);
                int32_t dy = abs(cy2 - cy1);
                int32_t sx = cx1 < cx2 ? 1 : -1;
                int32_t sy = cy1 < cy2 ? 1 : -1;
                int32_t err = dx - dy;
                int32_t cx = cx1, cy = cy1;
                for (int i = -1; i <= 1; i++) {
                    for (int j = -1; j <= 1; j++) {
                        render_hashcell(renderer, world_camera, CELL_DIM, cx + j, cy + i);
                    }
                }
                while (cx != cx2 || cy != cy2) {
                    int32_t vx = 0, vy = 0;
                    int32_t err2 = 2 * err;
                    if (err2 > -dy) {
                        err -= dy;
                        vx += sx;
                    }
                    if (err2 < dx) {
                        err += dx;
                        vy += sy;
                    }
                    cx += vx;
                    cy += vy;
                    render_hashcell(renderer, world_camera, CELL_DIM, cx + vx, cy + vy);
                }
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
        Census census = scenario_funnel_census(world);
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
                "max_substeps=%u\n"
                "census_in_beaker=%zu\n"
                "census_below_floor=%zu\n"
                "census_above_mouth=%zu\n"
                "census_elsewhere=%zu\n",
                scenario_name,
                swarm->count,
                perf_frames,
                perf_stat_frames,
                mean_fps,
                min_fps,
                mean_dt,
                perf_max_frame_ms,
                mean_sub,
                perf_max_substeps,
                census.in_beaker,
                census.below_floor,
                census.above_mouth,
                census.elsewhere);
        }
        if (summary) fclose(summary);
    }
    if (perf_csv) fclose(perf_csv);
    agentset_free(&selection);
    scenario_free(scenario);
    world_destroy(world);
    circleatlas_destroy(circleatlas);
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
