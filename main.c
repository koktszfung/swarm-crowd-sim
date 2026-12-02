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
    bool curr_keys[SDL_NUM_SCANCODES] = {0};
    bool prev_keys[SDL_NUM_SCANCODES] = {0};
    bool show_debug = false || DEBUG;
    int rc = 1;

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

    renderer = SDL_CreateRenderer(
        window, -1,
        SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC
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
    swarm = swarm_create(16);
    walls = walls_create(64);
    if (!world_camera || !screen_camera || !glyphatlas || !circleatlas || !hashgrid || !swarm || !walls) {
        fprintf(stderr, "Failed to create model\n");
        goto cleanup;
    }

    // Initialize
    for (size_t i = 0; i < swarm->capacity; ++i) {
        swarm_add(
            swarm,
            i < (int)(swarm->capacity * 0.9) ? randf_range(1.0f, 5.0f) : randf_range(5.0f, AGENT_RADIUS_MAX),  // r
            randf_range(10, WIN_WIDTH-10),
            randf_range(10, WIN_HEIGHT-10),
            randf_range(-80.0f, 80.0f),  // vx
            randf_range(-80.0f, 80.0f),  // vy
            0,  // ax
            0   // ay
        );
    }

    for (size_t i = 0; i < swarm->count; ++i) {
        if (swarm->r[i] * 2.0f > CELL_DIM) {
            fprintf(stderr, "Agent %zu has radius %.1f; two of them (%.1f) exceed CELL_DIM %.1f\n",
                    i, swarm->r[i], swarm->r[i] * 2.0f, (double)CELL_DIM);
            goto cleanup;
        }
    }

    walls_add(walls, 100, 200, 50, 50);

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
        while (accumulator >= PHYSICS_DT) {
            accumulator -= PHYSICS_DT;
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
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        for (size_t i = 0; i < walls->count; ++i) {
            render_segment(renderer, world_camera, walls->x1[i], walls->y1[i], walls->x2[i], walls->y2[i]);
        }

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
