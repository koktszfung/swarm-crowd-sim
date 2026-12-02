#define SDL_MAIN_HANDLED
#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "common.h"
#include "utils.h"
#include "swarm.h"
#include "hashgrid.h"
#include "render.h"
#include "walls.h"

// Windows path first so the MSYS2 build keeps using Arial. Later entries cover other hosts.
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

static void rebuild_hashgrid(HashGrid *hashgrid, Swarm *swarm) {
    hashgrid_clear(hashgrid);
    for (size_t i = 0; i < swarm->count; ++i) {
        hashgrid_add(hashgrid, swarm->x[i], swarm->y[i], i);
    }
}

// Inner surface of the pour. Extra copies are offset outward so a soft contact
// and a discrete step cannot walk through the shell.
static const float MOUTH_X0 = 28.0f;
static const float MOUTH_X1 = 772.0f;
static const float MOUTH_Y = 158.0f;
static const float THROAT_X0 = 368.0f;
static const float THROAT_X1 = 432.0f;
static const float THROAT_Y = 392.0f;
static const float NECK_Y = 468.0f;
static const float CUP_X0 = 160.0f;
static const float CUP_X1 = 640.0f;
static const float CUP_Y0 = 430.0f;
static const float CUP_Y1 = 520.0f;
static const int SIDE_LAYERS = 16;
static const int FLOOR_LAYERS = 48;
static const float LAYER_GAP = 1.0f;
static const float LAYER_EXTEND = 10.0f;
static const float SPAWN_X0 = 64.0f;
static const float SPAWN_X1 = 736.0f;
static const float SPAWN_Y0 = 32.0f;
static const float SPAWN_Y1 = 150.0f;

static void add_layers(Walls *walls, float x1, float y1, float x2, float y2,
                       float ix, float iy, int layers, float spacing, float extend) {
    float dx = x2 - x1;
    float dy = y2 - y1;
    float len = sqrtf(dx * dx + dy * dy);
    if (len < 1e-3f) return;
    float ux = dx / len;
    float uy = dy / len;
    x1 -= ux * extend;
    y1 -= uy * extend;
    x2 += ux * extend;
    y2 += uy * extend;
    float nx = -uy;
    float ny = ux;
    float mx = 0.5f * (x1 + x2);
    float my = 0.5f * (y1 + y2);
    if (nx * (ix - mx) + ny * (iy - my) > 0.0f) {
        nx = -nx;
        ny = -ny;
    }
    for (int i = 0; i < layers; i++) {
        float o = (float)i * spacing;
        walls_add(walls, x1 + nx * o, y1 + ny * o, x2 + nx * o, y2 + ny * o);
    }
}

static void build_funnel(Walls *walls) {
    const float ix = 400.0f;
    const float iy = 470.0f;
    add_layers(walls, MOUTH_X0, MOUTH_Y, THROAT_X0, THROAT_Y, ix, iy, SIDE_LAYERS, LAYER_GAP, LAYER_EXTEND);
    add_layers(walls, MOUTH_X1, MOUTH_Y, THROAT_X1, THROAT_Y, ix, iy, SIDE_LAYERS, LAYER_GAP, LAYER_EXTEND);
    add_layers(walls, THROAT_X0, THROAT_Y, THROAT_X0, NECK_Y, ix, iy, SIDE_LAYERS, LAYER_GAP, LAYER_EXTEND);
    add_layers(walls, THROAT_X1, THROAT_Y, THROAT_X1, NECK_Y, ix, iy, SIDE_LAYERS, LAYER_GAP, LAYER_EXTEND);
    add_layers(walls, CUP_X0, CUP_Y0, CUP_X0, CUP_Y1 + 70.0f, ix, iy, SIDE_LAYERS, LAYER_GAP, LAYER_EXTEND);
    add_layers(walls, CUP_X1, CUP_Y0, CUP_X1, CUP_Y1 + 70.0f, ix, iy, SIDE_LAYERS, LAYER_GAP, LAYER_EXTEND);
    add_layers(walls, 8.0f, CUP_Y1, 792.0f, CUP_Y1, ix, iy, FLOOR_LAYERS, LAYER_GAP, 0.0f);
}

static const size_t POUR_AGENTS = 2400;

static size_t spawn_pour(Swarm *swarm, float radius, size_t limit) {
    float min_gap = radius * 2.0f + 0.6f;
    float width = SPAWN_X1 - SPAWN_X0;
    float height = SPAWN_Y1 - SPAWN_Y0;
    int max_cols = (int)(width / min_gap);
    int max_rows = (int)(height / min_gap);
    if (max_cols < 1) max_cols = 1;
    if (max_rows < 1) max_rows = 1;
    size_t fit = (size_t)max_cols * (size_t)max_rows;
    if (limit == 0 || limit > fit) limit = fit;

    float aspect = width / height;
    int rows = (int)sqrtf((float)limit / aspect);
    if (rows < 1) rows = 1;
    if (rows > max_rows) rows = max_rows;
    int cols = (int)((limit + (size_t)rows - 1) / (size_t)rows);
    if (cols > max_cols) cols = max_cols;
    float step_x = width / (float)cols;
    float step_y = height / (float)rows;
    if (step_x < min_gap || step_y < min_gap) {
        cols = max_cols;
        rows = max_rows;
        step_x = width / (float)cols;
        step_y = height / (float)rows;
    }

    size_t n = 0;
    for (int row = 0; row < rows && n < limit; row++) {
        for (int col = 0; col < cols && n < limit; col++) {
            float x = SPAWN_X0 + ((float)col + 0.5f) * step_x + randf_range(-0.15f, 0.15f);
            float y = SPAWN_Y0 + ((float)row + 0.5f) * step_y + randf_range(-0.15f, 0.15f);
            swarm_add(swarm, radius, x, y, 0.0f, 0.0f, 0.0f, 0.0f);
            n++;
        }
    }
    return n;
}

int main(void) {
    SDL_Window *window = NULL;
    SDL_Renderer *renderer = NULL;
    TTF_Font *font = NULL;
    Camera *world_camera = NULL;
    Camera *screen_camera = NULL;
    GlyphAtlas *glyphatlas = NULL;
    CircleAtlas *circleatlas = NULL;
    HashGrid *hashgrid = NULL;
    Swarm *swarm = NULL;
    Walls *walls = NULL;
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
    renderer = SDL_CreateRenderer(
        window, -1,
        renderer_flags
        // SDL_RENDERER_SOFTWARE
    );
    if (!renderer) {
        SDL_Log("Renderer creation failed: %s", SDL_GetError());
        goto cleanup;
    }

    // Create
    srand(0);
    world_camera = camera_create(0.0f, 0.0f, CAMERA_SPEED, 1.0f);
    screen_camera = camera_create(0.0f, 0.0f, 0.0f, 1.0f);
    glyphatlas = glyphatlas_create(renderer, font, (uint16_t)33, (uint16_t)126);
    circleatlas = circleatlas_create(renderer, 254);
    hashgrid = hashgrid_create(16384, 256, CELL_DIM);
    walls = walls_create(256);
    if (!world_camera || !screen_camera || !glyphatlas || !circleatlas || !hashgrid || !walls) {
        fprintf(stderr, "Failed to create model\n");
        goto cleanup;
    }
    build_funnel(walls);

    size_t pour_limit = POUR_AGENTS;
    const char *count_env = getenv("SWARM_COUNT");
    if (count_env && count_env[0]) pour_limit = (size_t)strtoul(count_env, NULL, 10);
    swarm = swarm_create(pour_limit);
    if (!swarm) {
        fprintf(stderr, "Failed to create model\n");
        goto cleanup;
    }
    spawn_pour(swarm, AGENT_RADIUS_MAX, pour_limit);

    for (size_t i = 0; i < swarm->count; ++i) {
        if (swarm->r[i] * 2.0f > CELL_DIM) {
            fprintf(stderr, "Agent %zu has radius %.1f; two of them (%.1f) exceed CELL_DIM %.1f\n",
                    i, swarm->r[i], swarm->r[i] * 2.0f, (double)CELL_DIM);
            goto cleanup;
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

    // Helbing social force model (contact forces).
    // Cutoff is the cell size, which is at least the widest pair, so a 3x3 query cannot miss an overlap.
    const float cutoff = CELL_DIM;
    const float k = 5.0f; // body force (N/m)
    const float c = 7.5f; // damping (N·s/m)
    const float mu = 0.1f; // sliding coefficient

    bool running = true;
    SDL_Event event;

    uint32_t last_tick = SDL_GetTicks();
    float accumulator = 0.0f;

    while (running) {
        while (SDL_PollEvent(&event)) {
            switch (event.type) {
                case SDL_QUIT:
                    running = false;  // exit if the window is closed
                    break;
                case SDL_KEYDOWN:
                    curr_keys[event.key.keysym.scancode] = true;
                    break;
                case SDL_KEYUP:
                    curr_keys[event.key.keysym.scancode] = false;
                    break;
                default:
                    break;
            }
        }

        uint32_t this_tick = SDL_GetTicks();
        uint32_t frame_tick = this_tick - last_tick;
        float frame_second = fminf(0.05f, frame_tick / 1000.0f);
        last_tick = this_tick;

        // Camera speed is in world units per second, independent of the frame rate.
        float cam_step = (world_camera->speed / world_camera->scale) * frame_second;
        world_camera->x -= cam_step * curr_keys[SDL_SCANCODE_A];
        world_camera->x += cam_step * curr_keys[SDL_SCANCODE_D];
        world_camera->y -= cam_step * curr_keys[SDL_SCANCODE_W];
        world_camera->y += cam_step * curr_keys[SDL_SCANCODE_S];
        if (world_camera->scale < MAX_SCALE && curr_keys[SDL_SCANCODE_EQUALS] && !prev_keys[SDL_SCANCODE_EQUALS]) world_camera->scale *= ZOOM_SCALE;
        if (world_camera->scale > MIN_SCALE && curr_keys[SDL_SCANCODE_MINUS]  && !prev_keys[SDL_SCANCODE_MINUS])  world_camera->scale /= ZOOM_SCALE;
        if (curr_keys[SDL_SCANCODE_TAB] && !prev_keys[SDL_SCANCODE_TAB]) show_debug = !show_debug;
        if (curr_keys[SDL_SCANCODE_R]) {
            world_camera->x = world_camera->y = 0;
            world_camera->scale = 1;
        }

        // Membership has to match the positions this substep reads. Rebuild again after integrating.
        accumulator += frame_second * PHYSICS_SPEEDUP;
        rebuild_hashgrid(hashgrid, swarm);
        uint32_t substeps = 0;
        while (accumulator >= PHYSICS_DT) {
            accumulator -= PHYSICS_DT;
            substeps++;
            for (size_t a = 0; a < swarm->count; ++a) {
                int32_t cx = cell_coord(hashgrid->cell_dim, swarm->x[a]);
                int32_t cy = cell_coord(hashgrid->cell_dim, swarm->y[a]);
                for (int8_t i = -1; i <= 1; ++i) {
                    for (int8_t j = -1; j <= 1; ++j) {
                        HashCell *adj_cell = hashgrid_find(hashgrid, cx + i, cy + j);
                        if (!adj_cell) continue;
                        for (size_t n = 0; n < adj_cell->count; ++n) {
                            repel(swarm, a, adj_cell->indices[n], k, c, mu, cutoff);
                        }
                    }
                }
                for (size_t w = 0; w < walls->count; ++w) {
                    repel_wall(swarm, a,
                               walls->x1[w], walls->y1[w], walls->x2[w], walls->y2[w],
                               k, c, mu);
                }
            }

            for (size_t a = 0; a < swarm->count; ++a) {
                swarm->ay[a] += GRAVITY;
                swarm->vx[a] += swarm->ax[a] * PHYSICS_DT;
                swarm->vy[a] += swarm->ay[a] * PHYSICS_DT;
                swarm->x[a]  += swarm->vx[a] * PHYSICS_DT;
                swarm->y[a]  += swarm->vy[a] * PHYSICS_DT;
                swarm->ax[a] = 0.0f;
                swarm->ay[a] = 0.0f;
                
                // Boundary condition
                if (swarm->x[a] - swarm->r[a] < 0 || swarm->x[a] + swarm->r[a] > WIN_WIDTH) {
                    swarm->x[a] -= swarm->vx[a] * PHYSICS_DT * 2;
                    swarm->vx[a] *= -1.0f;
                }
                if (swarm->y[a] - swarm->r[a] < 0 || swarm->y[a] + swarm->r[a] > WIN_HEIGHT) {
                    swarm->y[a] -= swarm->vy[a] * PHYSICS_DT * 2;
                    swarm->vy[a] *= -1.0f;
                }
            }

            rebuild_hashgrid(hashgrid, swarm);
        }

        // Clear background
        SDL_SetRenderDrawColor(renderer, 50, 150, 255, 255);
        SDL_RenderClear(renderer);

        // Render stuff
        for (size_t i = 0; i < swarm->count; ++i) {
            render_circle_float(renderer, world_camera, circleatlas, swarm->r[i], swarm->x[i], swarm->y[i]);
        }
        SDL_SetRenderDrawColor(renderer, 12, 16, 28, 255);
        for (size_t i = 0; i < walls->count; ++i) {
            render_segment(renderer, world_camera, walls->x1[i], walls->y1[i], walls->x2[i], walls->y2[i]);
        }
        float fps = frame_tick > 0 ? 1000.0f / (float)frame_tick : 0.0f;
        char hud[64];
        snprintf(hud, sizeof(hud), "agents %zu   %.0f fps", swarm->count, fps);
        render_text_colored(renderer, screen_camera, glyphatlas, hud, 8, 6, 255, 255, 255);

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

        // Debug
        #if DEBUG
        if (show_debug) {
            #if DEBUG_DELTATIME
            char dt_text[32];
            snprintf(dt_text, sizeof(dt_text), "%u ms", frame_tick);
            render_text_colored(renderer, screen_camera, glyphatlas, dt_text, 10, 10, 0, 0, 0);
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
            #endif  // DEBUG_TEXTURE
            #if DEBUG_HASHCELL_RECT
            SDL_SetRenderDrawColor(renderer, 50, 255, 50, 255);
            HashCell *cell, *tmp;
            HASH_ITER(hh, hashgrid->hashtable, cell, tmp) {
                int32_t cx = cell_key_cx(cell->key);
                int32_t cy = cell_key_cy(cell->key);
                render_hashcell(renderer, world_camera, CELL_DIM, cx, cy);
            }
            #endif  // DEBUG_HASHCELL_RECT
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
            #endif  // DEBUG_HASHCELL_COORD
            #if DEBUG_SWARM_COORD
            for (size_t i = 0; i < swarm->count; ++i) {
                char coord_text[32];
                snprintf(coord_text, sizeof(coord_text), "(%.0f, %.0f)", swarm->x[i], swarm->y[i]);
                render_text(renderer, screen_camera, glyphatlas, coord_text, swarm->x[i] + 10, swarm->y[i] - 10);
            }
            #endif  // DEBUG_SWARM_COORD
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
                            float adj_x = swarm->x[adj_a];
                            float adj_y = swarm->y[adj_a];
                            SDL_RenderDrawLine(renderer, x, y, adj_x, adj_y);
                        }
                    }
                }   
            }
            SDL_SetTextureColorMod(glyphatlas->texture, 255, 255, 255);
            #endif  // DEBUG_SWARM_NEIGHBOUR
            #if DEBUG_WALLS
            SDL_SetRenderDrawColor(renderer, 0, 255, 0, 255);
            for (size_t i = 0; i < walls->count; i++) {
                int32_t cx1 = floorf(walls->x1[i] / hashgrid->cell_dim);
                int32_t cy1 = floorf(walls->y1[i] / hashgrid->cell_dim);
                int32_t cx2 = floorf(walls->x2[i] / hashgrid->cell_dim);
                int32_t cy2 = floorf(walls->y2[i] / hashgrid->cell_dim);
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
                    if (vx == 0) {
                        render_hashcell(renderer, world_camera, CELL_DIM, cx +  1, cy + vy);
                        render_hashcell(renderer, world_camera, CELL_DIM, cx + -1, cy + vy);
                    } else if (vy == 0) {
                        render_hashcell(renderer, world_camera, CELL_DIM, cx + vx, cy +  1);
                        render_hashcell(renderer, world_camera, CELL_DIM, cx + vx, cy + -1);
                    } else {
                        render_hashcell(renderer, world_camera, CELL_DIM, cx +  0, cy + vy);
                        render_hashcell(renderer, world_camera, CELL_DIM, cx + vx, cy +  0);
                        render_hashcell(renderer, world_camera, CELL_DIM, cx +-vx, cy + vy);
                        render_hashcell(renderer, world_camera, CELL_DIM, cx + vx, cy +-vy);
                    }
                }
            }
            #endif  // DEBUG_WALLS
        }
        #endif  // DEBUG
        
        memcpy(prev_keys, curr_keys, sizeof(curr_keys));
        SDL_RenderPresent(renderer);
    }

    rc = 0;
cleanup:
    if (perf_frames > 0 && swarm) {
        size_t in_cup = 0, below = 0, above = 0, elsewhere = 0;
        float bed = CUP_Y1 + (float)(FLOOR_LAYERS - 1) * LAYER_GAP;
        float side = (float)(SIDE_LAYERS - 1) * LAYER_GAP + 8.0f;
        for (size_t i = 0; i < swarm->count; ++i) {
            float x = swarm->x[i];
            float y = swarm->y[i];
            if (y > bed + 4.0f) below++;
            else if (x > CUP_X0 - side && x < CUP_X1 + side && y >= THROAT_Y - 8.0f && y <= bed + 2.0f) in_cup++;
            else if (y < MOUTH_Y) above++;
            else elsewhere++;
        }
        float mean_fps = perf_stat_frames ? (float)(perf_sum_fps / (double)perf_stat_frames) : 0.0f;
        float mean_dt = perf_stat_frames ? (float)(perf_sum_dt_ms / (double)perf_stat_frames) : 0.0f;
        float mean_sub = perf_stat_frames ? (float)(perf_sum_substeps / (double)perf_stat_frames) : 0.0f;
        float min_fps = perf_stat_frames ? perf_min_fps : 0.0f;
        int held_60 = perf_stat_frames && min_fps >= 60.0f;
        FILE *summary = NULL;
        const char *summary_path = getenv("SWARM_SUMMARY");
        if (summary_path && summary_path[0]) summary = fopen(summary_path, "w");
        FILE *outs[2] = {stderr, summary};
        int nout = summary ? 2 : 1;
        for (int i = 0; i < nout; i++) {
            fprintf(outs[i],
                "agents=%zu\n"
                "radius=%.2f\n"
                "gravity=%.2f\n"
                "physics_dt=%.4f\n"
                "physics_speedup=%.2f\n"
                "vsync=%s\n"
                "cell_dim=%.2f\n"
                "walls=%zu\n"
                "side_layers=%d\n"
                "floor_layers=%d\n"
                "layer_gap=%.2f\n"
                "mouth_y=%.1f\n"
                "throat_x0=%.1f\n"
                "throat_x1=%.1f\n"
                "throat_y=%.1f\n"
                "neck_y=%.1f\n"
                "cup_x0=%.1f\n"
                "cup_x1=%.1f\n"
                "cup_y0=%.1f\n"
                "cup_y1=%.1f\n"
                "frames=%u\n"
                "warmup_ms=500\n"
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
                "census_elsewhere=%zu\n"
                "held_60=%s\n",
                swarm->count,
                (double)AGENT_RADIUS_MAX,
                (double)GRAVITY,
                (double)PHYSICS_DT,
                (double)PHYSICS_SPEEDUP,
                (getenv("SWARM_NOVSYNC") && getenv("SWARM_NOVSYNC")[0] == '1') ? "off" : "on",
                (double)CELL_DIM,
                walls ? walls->count : 0,
                SIDE_LAYERS,
                FLOOR_LAYERS,
                (double)LAYER_GAP,
                (double)MOUTH_Y,
                (double)THROAT_X0,
                (double)THROAT_X1,
                (double)THROAT_Y,
                (double)NECK_Y,
                (double)CUP_X0,
                (double)CUP_X1,
                (double)CUP_Y0,
                (double)CUP_Y1,
                perf_frames,
                perf_stat_frames,
                mean_fps,
                min_fps,
                mean_dt,
                perf_max_frame_ms,
                mean_sub,
                perf_max_substeps,
                in_cup,
                below,
                above,
                elsewhere,
                held_60 ? "yes" : "no");
        }
        if (summary) fclose(summary);
    }
    if (perf_csv) fclose(perf_csv);
    walls_destroy(walls);
    swarm_destroy(swarm);
    hashgrid_destroy(hashgrid);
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
