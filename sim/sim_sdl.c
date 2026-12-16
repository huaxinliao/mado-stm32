/* Interactive simulator: mouse = finger on the 800x480 DSI panel.
 * Left button down/drag/up -> BSP_TS_GetState() -> main.c touch_poll(). */
#include <SDL.h>
#include <stdio.h>
#include "sim_common.h"

int main(int argc, char **argv)
{
    (void) argc; (void) argv;
    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    SDL_Window *win = SDL_CreateWindow("STM32469I-Discovery (mado sim)",
                                       SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                       SIM_W, SIM_H, 0);
    SDL_Renderer *ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_PRESENTVSYNC);
    SDL_Texture *tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888,
                                         SDL_TEXTUREACCESS_STREAMING, SIM_W, SIM_H);
    SDL_RenderSetLogicalSize(ren, SIM_W, SIM_H);

    twin_context_t *tx = sim_boot();
    uint32_t t0 = SDL_GetTicks();
    int running = 1, shot = 0;

    printf("Mouse = finger. Drag title bars, tap windows, press calculator keys.\n"
           "S = save screenshot, Esc/Q = quit\n");

    while (running) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            switch (e.type) {
            case SDL_QUIT: running = 0; break;
            case SDL_KEYDOWN:
                if (e.key.keysym.sym == SDLK_ESCAPE || e.key.keysym.sym == SDLK_q)
                    running = 0;
                if (e.key.keysym.sym == SDLK_s) {
                    char n[32];
                    snprintf(n, sizeof n, "shot_%d.bmp", shot++);
                    sim_save_bmp(n);
                    printf("saved %s\n", n);
                }
                break;
            case SDL_MOUSEBUTTONDOWN:
                if (e.button.button == SDL_BUTTON_LEFT) {
                    sim_touch_down = 1; sim_touch_x = e.button.x; sim_touch_y = e.button.y;
                }
                break;
            case SDL_MOUSEBUTTONUP:
                if (e.button.button == SDL_BUTTON_LEFT) sim_touch_down = 0;
                break;
            case SDL_MOUSEMOTION:
                if (sim_touch_down) { sim_touch_x = e.motion.x; sim_touch_y = e.motion.y; }
                break;
            }
        }
        if (sim_touch_x < 0) sim_touch_x = 0;
        if (sim_touch_y < 0) sim_touch_y = 0;
        if (sim_touch_x >= SIM_W) sim_touch_x = SIM_W - 1;
        if (sim_touch_y >= SIM_H) sim_touch_y = SIM_H - 1;

        sim_tick = SDL_GetTicks() - t0; /* real time drives SysTick */
        sim_step(tx, 1);
        sim_tick = SDL_GetTicks() - t0;

        SDL_UpdateTexture(tex, NULL, sim_display(), SIM_W * 4);
        SDL_RenderClear(ren);
        SDL_RenderCopy(ren, tex, NULL, NULL);
        SDL_RenderPresent(ren);
    }
    SDL_Quit();
    return 0;
}
