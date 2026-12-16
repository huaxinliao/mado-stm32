/* Host-side stand-in for Inc/main.h: fakes only the HAL / BSP pieces that
 * backend_stm32.c and main.c's touch_poll()/init_demo_apps() use. */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#define SIM_W 800
#define SIM_H 480
extern uint32_t sim_fb[SIM_W * SIM_H]; /* plays the LTDC framebuffer */
extern uint32_t sim_tick;              /* plays SysTick (ms)         */

#define LCD_FB_START_ADDRESS ((uintptr_t) sim_fb)
#define LAYER0_ADDRESS (LCD_FB_START_ADDRESS)

/* HAL tick */
static inline uint32_t HAL_GetTick(void) { return sim_tick; }

/* DMA2D: host pointers are 64-bit, so the fake Start()/BlendingStart() fail on
 * purpose and backend_stm32.c takes its CPU fallback, which implements the
 * same copy / F4 DMA2D blend formula. */
typedef int HAL_StatusTypeDef;
#define HAL_OK 0
typedef struct { uint32_t InputOffset, InputColorMode, AlphaMode, InputAlpha; } sim_dma2d_layer;
typedef struct {
    void *Instance;
    struct { uint32_t Mode, ColorMode, OutputOffset; } Init;
    sim_dma2d_layer LayerCfg[2];
} DMA2D_HandleTypeDef;
#define DMA2D ((void *) 1)
#define DMA2D_M2M 0
#define DMA2D_M2M_BLEND 0x20000
#define DMA2D_ARGB8888 0
#define DMA2D_INPUT_ARGB8888 0
#define DMA2D_NO_MODIF_ALPHA 0
int HAL_DMA2D_Init(DMA2D_HandleTypeDef *h);
int HAL_DMA2D_ConfigLayer(DMA2D_HandleTypeDef *h, uint32_t layer);
int HAL_DMA2D_Start(DMA2D_HandleTypeDef *h, uint32_t s, uint32_t d, uint32_t w, uint32_t hgt);
int HAL_DMA2D_BlendingStart(DMA2D_HandleTypeDef *h, uint32_t fg, uint32_t bg, uint32_t dst, uint32_t w, uint32_t hgt);
int HAL_DMA2D_PollForTransfer(DMA2D_HandleTypeDef *h, uint32_t timeout);

/* Touch panel (FT6x06 via BSP) */
#define TS_OK 0
#define TS_ERROR 1
typedef struct {
    uint8_t touchDetected;
    uint16_t touchX[5];
    uint16_t touchY[5];
} TS_StateTypeDef;
uint8_t BSP_TS_GetState(TS_StateTypeDef *ts);
