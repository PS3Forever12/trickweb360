// SPDX-License-Identifier: GPL-2.0-only
#include <SDL.h>
#include <stdio.h>
#include "cpu_frame.h"

bool netsurf_cpu_sdl(plutovg_surface_t *surface, void *context,
                     bool (*scroll)(void *context, int dy))
{
    if (SDL_InitSubSystem(SDL_INIT_VIDEO) != 0)
        return false;
    const int width = plutovg_surface_get_width(surface);
    const int height = plutovg_surface_get_height(surface);
    SDL_Window *window = SDL_CreateWindow("TrickWeb360 NetSurf", SDL_WINDOWPOS_CENTERED,
        SDL_WINDOWPOS_CENTERED, width, height, 0);
    SDL_Surface *frame = SDL_CreateRGBSurfaceWithFormatFrom(plutovg_surface_get_data(surface),
        width, height, 32, plutovg_surface_get_stride(surface), SDL_PIXELFORMAT_ARGB8888);
    bool ok = window && frame;
    bool refresh = true;
    Uint64 previous = 0;
    double previous_log = 0.0;
    const Uint64 frequency = SDL_GetPerformanceFrequency();
    while (ok) {
        if (refresh) {
            const Uint64 now = SDL_GetPerformanceCounter();
            const double period = previous ? 1000.0 * (now - previous) / frequency : -1.0;
            previous = now;
            SDL_Surface *screen = SDL_GetWindowSurface(window);
            if (!screen || SDL_BlitSurface(frame, NULL, screen, NULL) != 0 ||
                SDL_UpdateWindowSurface(window) != 0) {
                ok = false;
                break;
            }
            const double draw = 1000.0 * (SDL_GetPerformanceCounter() - now) / frequency;
            const Uint64 log_start = SDL_GetPerformanceCounter();
            printf("perf: period=%.3f flips=-1 vb=-1 draw=%.3f resolve=-1 swap=-1 waits=-1 missed=-1 late=-1 lw_us=-1 in=-1 sc=-1 cpu=-1 gpu=-1 log=%.3f\n",
                   period, draw, previous_log);
            previous_log = 1000.0 * (SDL_GetPerformanceCounter() - log_start) / frequency;
        }
        SDL_Event event;
        if (!SDL_WaitEvent(&event)) {
            ok = false;
            break;
        }
        if (event.type == SDL_QUIT || (event.type == SDL_KEYDOWN && event.key.keysym.sym == SDLK_ESCAPE))
            break;
        refresh = event.type == SDL_WINDOWEVENT && event.window.event == SDL_WINDOWEVENT_EXPOSED;
        if (event.type == SDL_MOUSEWHEEL) {
            int steps = event.wheel.y;
            steps = steps > 20 ? 20 : steps < -20 ? -20 : steps;
            if (event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED)
                steps = -steps;
            refresh = scroll(context, -steps * 80);
        }
    }
    SDL_FreeSurface(frame);
    SDL_DestroyWindow(window);
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    return ok;
}
