/* Host simulator for the STM32469I-Discovery mado port.
 *
 * Linked together with the REAL project sources:
 *   ../mado/src/*.c                 (all but image-jpeg.c, draw-pixman.c and
 *                                    screen-ops.c;
 *                                    includes the PNG/GIF/TVG loaders and lodepng)
 *   ../apps/*.c                     (started according to ../config.h)
 *   ../mado/backend/backend_stm32.c
 *   load_background(), touch_poll(), init_demo_apps() cut out of ../firmware/Core/Src/main.c
 *   ff_shim.c: FatFs calls served from ../assets/ (= SD card)
 * Only the hardware (LTDC, DMA2D, FT6x06, SysTick) is faked (fake/main.h).
 */
#include <stdio.h>
#include <stdlib.h>
#include <sys/time.h>
#include "sim_common.h"

uint32_t sim_fb[SIM_W * SIM_H];
uint32_t sim_tick;
int sim_touch_down, sim_touch_x, sim_touch_y;
int sim_ts_status_when_down = TS_OK;

/* DMA2D: Start()/BlendingStart() fail on purpose (see fake/main.h), so the
 * backend takes its CPU fallback */
int HAL_DMA2D_Init(DMA2D_HandleTypeDef *h) { (void) h; return HAL_OK; }
int HAL_DMA2D_ConfigLayer(DMA2D_HandleTypeDef *h, uint32_t l) { (void) h; (void) l; return HAL_OK; }
int HAL_DMA2D_Start(DMA2D_HandleTypeDef *h, uint32_t s, uint32_t d, uint32_t w, uint32_t hh)
{ (void) h; (void) s; (void) d; (void) w; (void) hh; return 1; /* -> CPU fallback */ }
int HAL_DMA2D_PollForTransfer(DMA2D_HandleTypeDef *h, uint32_t t) { (void) h; (void) t; return HAL_OK; }
int HAL_DMA2D_BlendingStart(DMA2D_HandleTypeDef *h, uint32_t f, uint32_t b, uint32_t d, uint32_t w, uint32_t hh)
{ (void) h; (void) f; (void) b; (void) d; (void) w; (void) hh; return 1; /* -> CPU fallback */ }

/* What the panel shows: the backend draws everything into the LTDC
 * framebuffer (also while dragging, via DMA2D or its CPU fallback). */
const uint32_t *sim_display(void)
{
    return sim_fb;
}

uint8_t BSP_TS_GetState(TS_StateTypeDef *ts)
{
    memset(ts, 0, sizeof(*ts));
    ts->touchDetected = sim_touch_down ? 1 : 0;
    ts->touchX[0] = (uint16_t) sim_touch_x;
    ts->touchY[0] = (uint16_t) sim_touch_y;
    return sim_touch_down ? (uint8_t) sim_ts_status_when_down : TS_OK;
}

/* Image files come from ff_shim.c, which serves assets/ the way
 * the SD card does on the board. */

/* board time source: backend_stm32.c's _gettimeofday() on top of HAL_GetTick */
extern int _gettimeofday(struct timeval *tv, void *tz);
int sim_gettimeofday(struct timeval *tv, void *tz) { return _gettimeofday(tv, tz); }

extern bool twin_dispatch_once(twin_context_t *ctx);
extern int twin_framebuffer_width, twin_framebuffer_height;

/* ---- code extracted verbatim from ../firmware/Core/Src/main.c ---- */
#include "extracted_main.inc"
/* ---------------------------------------------------- */

twin_context_t *sim_boot(void)
{
    twin_framebuffer_width = SIM_W;
    twin_framebuffer_height = SIM_H;

    twin_context_t *tx = twin_create(SIM_W, SIM_H);
    if (!tx) {
        fprintf(stderr, "twin_create failed\n");
        exit(1);
    }
    /* same as firmware/Core/Src/main.c: background from the SD card (assets/tux.png) */
    twin_screen_set_background(tx->screen,
                               load_background(tx->screen, "assets/tux.png"));
    init_demo_apps(tx);
    return tx;
}

/* one iteration == the while(1) body in main() */
void sim_step(twin_context_t *tx, int n)
{
    for (int i = 0; i < n; i++) {
        touch_poll(tx);
        twin_dispatch_once(tx);
        sim_tick += 5; /* HAL_Delay(5) */
    }
}

int sim_save_bmp(const char *path)
{
    FILE *f = fopen(path, "wb");
    if (!f)
        return -1;
    uint32_t data = SIM_W * SIM_H * 4, size = 54 + data;
    uint8_t h[54] = {'B', 'M'};
    memcpy(h + 2, &size, 4);
    h[10] = 54;
    h[14] = 40;
    int32_t w = SIM_W, hh = -SIM_H; /* top-down */
    memcpy(h + 18, &w, 4);
    memcpy(h + 22, &hh, 4);
    h[26] = 1;
    h[28] = 32;
    memcpy(h + 34, &data, 4);
    fwrite(h, 1, 54, f);
    const uint32_t *disp = sim_display();
    for (int i = 0; i < SIM_W * SIM_H; i++) {
        uint32_t p = disp[i] | 0xff000000u; /* BGRA little-endian */
        fwrite(&p, 4, 1, f);
    }
    fclose(f);
    return 0;
}
