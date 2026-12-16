/**
  ******************************************************************************
  * @file    firmware/Core/Src/main.c
  * @author  MCD Application Team
  * @brief   mado (twin) window system demo on the STM32F469I-Discovery
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2017 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "main.h"
#include "stm32469i_discovery_sdram.h"
#include <twin.h>
#include "ff.h"
#include "ff_gen_drv.h"
#include "sd_diskio.h"
#include <string.h>

/* Variables -----------------------------------------------------------------*/
FATFS SDFatFs;
char SDPath[4];
/* Only read by the ST BSP demos sd.c and touchscreen.c in st_bsp_demo/
 * (not part of this build) */
volatile uint8_t exti2_received = 0;
volatile uint8_t exti5_received = 0;

/* LTDC framebuffer size for the mado backend (backend_stm32.c) */
extern int twin_framebuffer_width;
extern int twin_framebuffer_height;

/* Function prototypes -------------------------------------------------------*/
static void SystemClock_Config(void);
static void OnError_Handler(uint32_t condition);

extern void enable_sdram_heap(void);                  /* sysmem.c */
extern bool twin_dispatch_once(twin_context_t *ctx);  /* mado/src/dispatch.c */

/* sim/Makefile copies load_background(), the prototype block below and
 * init_demo_apps() .. touch_poll() into the simulator: keep these markers. */
/* mado demo apps (see apps/), started according to config.h (make config) */
void apps_clock_start(twin_screen_t *screen, const char *name, int x, int y, int w, int h);
void apps_calc_start(twin_screen_t *screen, const char *name, int x, int y, int w, int h);
void apps_hello_start(twin_screen_t *screen, const char *name, int x, int y, int w, int h);
void apps_multi_start(twin_screen_t *screen, const char *name, int x, int y, int w, int h);
void apps_line_start(twin_screen_t *screen, const char *name, int x, int y, int w, int h);
void apps_spline_start(twin_screen_t *screen, const char *name, int x, int y, int w, int h);
void apps_animation_start(twin_screen_t *screen, const char *name, const char *path, int x, int y);
void apps_image_start(twin_screen_t *screen, const char *name, int x, int y);

/* Light LED3 and halt if @condition is true. */
static void OnError_Handler(uint32_t condition)
{
  if(condition)
  {
    BSP_LED_On(LED3);
    while(1) { ; } /* Blocking on error */
  }
}

/*
 * Load the background pixmap from storage.
 * Return a default pattern if the load of @path or image loader fails.
 */
static twin_pixmap_t *load_background(twin_screen_t *screen, const char *path)
{
    twin_pixmap_t *raw_background = twin_pixmap_from_file(path, TWIN_ARGB32);
    if (!raw_background) /* Fallback to a default pattern */
        return twin_make_pattern();

    if (screen->height == raw_background->height &&
        screen->width == raw_background->width)
        return raw_background;

    /* Scale as needed. */
    twin_pixmap_t *scaled_background =
        twin_pixmap_create(TWIN_ARGB32, screen->width, screen->height);
    if (!scaled_background) {
        twin_pixmap_destroy(raw_background);
        return twin_make_pattern();
    }
    twin_fixed_t sx, sy;
    sx = twin_fixed_div(twin_int_to_fixed(raw_background->width),
                        twin_int_to_fixed(screen->width));
    sy = twin_fixed_div(twin_int_to_fixed(raw_background->height),
                        twin_int_to_fixed(screen->height));

    twin_matrix_scale(&raw_background->transform, sx, sy);
    twin_operand_t srcop = {
        .source_kind = TWIN_PIXMAP,
        .u.pixmap = raw_background,
    };
    twin_composite(scaled_background, 0, 0, &srcop, 0, 0, NULL, 0, 0,
                   TWIN_SOURCE, screen->width, screen->height);

    twin_pixmap_destroy(raw_background);

    return scaled_background;
}

void SD_Init(void)
{
    FATFS_LinkDriver(&SD_Driver, SDPath);
    HAL_Delay(50);
    /* Initialize the SD card */
    if (BSP_SD_Init() != MSD_OK) {
        BSP_LED_On(LED3);
        printf("SD init failed!\n");
        return;
    }
    if (BSP_SD_IsDetected() != SD_PRESENT) {
        printf("No SD card detected!\n");
    }
    /* Mount the FatFs volume */
    if (f_mount(&SDFatFs, SDPath, 1) != FR_OK) {
        BSP_LED_On(LED3);
        printf("Mount failed!\n");
        return;
    }
}

static void init_demo_apps(twin_context_t *ctx)
{
    twin_screen_t *screen = ctx->screen;

    /* Later windows open on top.  Images come from the SD card (assets/). */
#if defined(CONFIG_DEMO_LINE)
    apps_line_start(screen, "Line", 500, 30, 280, 280);
#endif
#if defined(CONFIG_DEMO_SPLINE)
    apps_spline_start(screen, "Spline", 40, 40, 400, 400);
#endif
#if defined(CONFIG_DEMO_IMAGE)
    apps_image_start(screen, "Viewer", 120, 30);
#endif
#if defined(CONFIG_DEMO_ANIMATION)
    apps_animation_start(screen, "Animation", "assets/nyancat.gif", 300, 60);
#endif
#if defined(CONFIG_DEMO_MULTI)
    apps_multi_start(screen, "Demo", 380, 40, 400, 400);
#endif
#if defined(CONFIG_DEMO_HELLO)
    apps_hello_start(screen, "Hello, World", 250, 252, 200, 200);
#endif
#if defined(CONFIG_DEMO_CLOCK)
    apps_clock_start(screen, "Clock", 20, 20, 220, 220);
#endif
#if defined(CONFIG_DEMO_CALCULATOR)
    apps_calc_start(screen, "Calculator", 60, 212, 200, 240);
#endif

    if (screen->top)
        twin_screen_set_active(screen, screen->top);
}

/* Number of BSP_TS_GetState() calls that returned TS_ERROR (gesture code
 * unknown to the BSP). Watch it in STM32CubeIDE Live Expressions. */
volatile uint32_t ts_gesture_errors = 0;

/* Measurement only (does not change behaviour).
 * Add `ui_stats` to STM32CubeIDE Live Expressions, drag a window for a few
 * seconds and read the numbers.  Times are in units of 0.1 ms.
 * Set ui_stats.reset = 1 in the debugger to clear them. */
typedef struct {
    uint32_t reset;            /* write 1 to clear */
    uint32_t loops;            /* main-loop iterations while finger is down */
    uint32_t loop_avg;         /* average loop time while finger is down */
    uint32_t loop_max;         /* longest loop iteration */
    uint32_t touch_max;        /* longest BSP_TS_GetState() */
    uint32_t dispatch_max;     /* longest twin_dispatch_once() (redraw) */
    uint32_t moves;            /* pointer moves sent to mado */
    uint32_t presses;          /* finger down events */
    uint32_t touch_dropouts;   /* finger "lifted" < 100 ms, then down again */
    uint64_t loop_sum;         /* internal: for loop_avg */
} ui_stats_t;
volatile ui_stats_t ui_stats;

/* CPU cycle counter (DWT) -> units of 0.1 ms */
static inline uint32_t ui_now(void)
{
#if defined(DWT)
    return DWT->CYCCNT;
#else
    return HAL_GetTick() * 18000u; /* simulator: 1 ms resolution */
#endif
}
static inline uint32_t ui_ticks_to_01ms(uint32_t cycles)
{
#if defined(DWT)
    return cycles / (SystemCoreClock / 10000u);
#else
    return cycles / 18000u * 10u;
#endif
}

/* Feed FT6x06 touch into twin as a 1-button pointer.
 * Returns 1 while a finger is on the panel. */
static uint8_t touch_poll(twin_context_t *tx)
{
    static uint8_t was_down = 0;
    static twin_coord_t last_x = -1, last_y = -1;
    TS_StateTypeDef ts;
    twin_event_t ev;

    static uint32_t up_tick = 0;
    memset(&ts, 0, sizeof(ts));
    uint32_t t_ts = ui_now();
    /* With TS_MULTI_TOUCH_SUPPORTED the BSP returns TS_ERROR whenever the
     * FT6x06 gesture register holds a code it does not know - but the
     * touch count and coordinates were read fine.  Do NOT drop the reading
     * (that made dragged windows freeze until the finger stopped). */
    if (BSP_TS_GetState(&ts) != TS_OK)
        ts_gesture_errors++;
    t_ts = ui_ticks_to_01ms(ui_now() - t_ts);
    if (t_ts > ui_stats.touch_max)
        ui_stats.touch_max = t_ts;

    uint8_t down = (ts.touchDetected > 0 && ts.touchDetected <= 2) ? 1 : 0;
    twin_coord_t x = last_x, y = last_y;

    if (down) {
        x = (twin_coord_t) ts.touchX[0];
        y = (twin_coord_t) ts.touchY[0];
        if (x >= tx->screen->width)  x = tx->screen->width - 1;
        if (y >= tx->screen->height) y = tx->screen->height - 1;
    }

    if (down && !was_down) {
        ui_stats.presses++;
        if (up_tick && HAL_GetTick() - up_tick < 100)
            ui_stats.touch_dropouts++;
        /* finger landed: move pointer there first, then press */
        memset(&ev, 0, sizeof(ev));
        ev.kind = TwinEventMotion;
        ev.u.pointer.screen_x = x;
        ev.u.pointer.screen_y = y;
        twin_screen_dispatch(tx->screen, &ev);

        memset(&ev, 0, sizeof(ev));
        ev.kind = TwinEventButtonDown;
        ev.u.pointer.screen_x = x;
        ev.u.pointer.screen_y = y;
        ev.u.pointer.button = 1;
        twin_screen_dispatch(tx->screen, &ev);
    } else if (down && (x != last_x || y != last_y)) {
        ui_stats.moves++;
        /* finger moved: drag */
        memset(&ev, 0, sizeof(ev));
        ev.kind = TwinEventMotion;
        ev.u.pointer.screen_x = x;
        ev.u.pointer.screen_y = y;
        ev.u.pointer.button = 1;
        twin_screen_dispatch(tx->screen, &ev);
    } else if (!down && was_down) {
        up_tick = HAL_GetTick();
        memset(&ev, 0, sizeof(ev));
        ev.kind = TwinEventButtonUp;
        ev.u.pointer.screen_x = last_x;
        ev.u.pointer.screen_y = last_y;
        ev.u.pointer.button = 1;
        twin_screen_dispatch(tx->screen, &ev);
    }

    was_down = down;
    if (down) {
        last_x = x;
        last_y = y;
    }
    return down;
}

int main(void)
{
  uint8_t  lcd_status = LCD_OK;
  uint8_t  ts_status = TS_OK;

  HAL_Init();
  SystemClock_Config();

  BSP_SDRAM_Init();
  enable_sdram_heap();  /* Switch malloc() to allocate from SDRAM */
  BSP_LED_Init(LED1);
  BSP_LED_Init(LED3);

  lcd_status = BSP_LCD_Init();
  OnError_Handler(lcd_status != LCD_OK);

  BSP_LCD_LayerDefaultInit(0, LAYER0_ADDRESS);
  BSP_LCD_SelectLayer(0);
  SD_Init();

  /* Tell the backend the LTDC framebuffer size (it draws to LAYER0_ADDRESS) */
  twin_framebuffer_width = BSP_LCD_GetXSize();
  twin_framebuffer_height = BSP_LCD_GetYSize();

  ts_status = BSP_TS_Init(BSP_LCD_GetXSize(), BSP_LCD_GetYSize());
  OnError_Handler(ts_status != TS_OK);

  static twin_context_t *tx = NULL;
  tx = twin_create(BSP_LCD_GetXSize(), BSP_LCD_GetYSize());
  OnError_Handler(tx == NULL);

  twin_screen_set_background(tx->screen, load_background(tx->screen,"assets/tux.png"));

  /* Initialize apps directly. twin_run() would block and prevent our custom loop. */
  init_demo_apps(tx);

#if defined(DWT)
  /* enable the CPU cycle counter (used only for ui_stats) */
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  DWT->CYCCNT = 0;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
#endif

  while (1)
  {
    uint32_t t0 = ui_now();
    uint8_t touching = touch_poll(tx); /* touch -> twin events */
    uint32_t t1 = ui_now();
    twin_dispatch_once(tx); /* timeouts + work (repaint/flush) */
    uint32_t t2 = ui_now();

    if (ui_stats.reset) {
      memset((void *) &ui_stats, 0, sizeof(ui_stats));
    } else if (touching) {
      uint32_t loop = ui_ticks_to_01ms(t2 - t0);
      uint32_t disp = ui_ticks_to_01ms(t2 - t1);
      ui_stats.loops++;
      ui_stats.loop_sum += loop;
      ui_stats.loop_avg = (uint32_t) (ui_stats.loop_sum / ui_stats.loops);
      if (loop > ui_stats.loop_max)
        ui_stats.loop_max = loop;
      if (disp > ui_stats.dispatch_max)
        ui_stats.dispatch_max = disp;
    }

    /* Idle: save power. While dragging, redraw as fast as possible. */
    if (!touching)
      HAL_Delay(5);
  }
}

/**
  * @brief  System clock: 180 MHz SYSCLK from PLL (HSE), over-drive on,
  *         AHB /1, APB1 /4 (45 MHz), APB2 /2 (90 MHz), flash latency 5 WS.
  */
static void SystemClock_Config(void)
{
  RCC_ClkInitTypeDef RCC_ClkInitStruct;
  RCC_OscInitTypeDef RCC_OscInitStruct;
  HAL_StatusTypeDef  hal_status = HAL_OK;

  /* Enable Power Control clock */
  __HAL_RCC_PWR_CLK_ENABLE();

  /* Scale 1 is required to run at 180 MHz */
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

  /* Enable HSE Oscillator and activate PLL with HSE as source */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState       = RCC_HSE_ON;
  RCC_OscInitStruct.PLL.PLLState   = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource  = RCC_PLLSOURCE_HSE;
#if defined(USE_STM32469I_DISCO_REVA)
  RCC_OscInitStruct.PLL.PLLM = 25;
#else
  RCC_OscInitStruct.PLL.PLLM = 8;
#endif /* USE_STM32469I_DISCO_REVA */
  RCC_OscInitStruct.PLL.PLLN       = 360;
  RCC_OscInitStruct.PLL.PLLP       = RCC_PLLP_DIV2; /* to have ck_pll = 360 MHz / 2 = 180 MHz */
  RCC_OscInitStruct.PLL.PLLQ       = 7;
  RCC_OscInitStruct.PLL.PLLR       = 6; /* to have ck_plllcd = 60 MHz : replace DPHY PLL clock when this PLL is Off in ULPM mode */
  hal_status = HAL_RCC_OscConfig(&RCC_OscInitStruct);
  BSP_TEST_APPLI_ASSERT(hal_status != HAL_OK);

  /* Activate the Over-Drive mode */
  hal_status = HAL_PWREx_EnableOverDrive();
  BSP_TEST_APPLI_ASSERT(hal_status != HAL_OK);

  /* Select PLL as system clock source and configure the HCLK, PCLK1 and PCLK2
     clocks dividers */
  RCC_ClkInitStruct.ClockType =  (RCC_CLOCKTYPE_SYSCLK |
                                 RCC_CLOCKTYPE_HCLK   |
                                 RCC_CLOCKTYPE_PCLK1  |
                                 RCC_CLOCKTYPE_PCLK2);

  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;

  /* Set nominal timing configurations for STM32F469xx */
  RCC_ClkInitStruct.AHBCLKDivider  = RCC_SYSCLK_DIV1; /* f(hclk) = 180 MHz / 1 = 180 MHz        */
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV4;   /* f(pclk1) = f(hclk)/4  = 180/4 = 45 MHz */
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV2;   /* f(pclk2) = f(hclk)/2  = 90 MHz         */

  /* Set Flash latency parameters (wait states) depending on CPU clock = ck_sys = 180 MHz */
  hal_status = HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_5);
  BSP_TEST_APPLI_ASSERT(hal_status != HAL_OK);
}

#ifdef USE_FULL_ASSERT
/* Called by assert_param() when USE_FULL_ASSERT is defined. */
void assert_failed(uint8_t* file, uint32_t line)
{
  while (1)
  {
  }
}
#endif /* USE_FULL_ASSERT */
