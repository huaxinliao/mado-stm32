#pragma once
#include "main.h"
#include <twin.h>
#include "twin_private.h"

/* the fake finger: set these, then call sim_step() */
extern int sim_touch_down, sim_touch_x, sim_touch_y;
/* what BSP_TS_GetState() returns while a finger is down. The real FT6x06 +
 * BSP returns TS_ERROR when the gesture register holds a code the BSP does
 * not know, even though the coordinates were read fine. */
extern int sim_ts_status_when_down;

twin_context_t *sim_boot(void);           /* same init order as main() */
void sim_step(twin_context_t *tx, int n); /* n iterations of the main loop */
int sim_save_bmp(const char *path);       /* dump the "LCD" */
/* what the panel shows (the LTDC framebuffer) */
const uint32_t *sim_display(void);
