/* Scripted test: taps and drags like a finger would, checks the result,
 * and writes screenshots (BMP) you can open in Preview. */
#include <stdio.h>
#include <stdlib.h>
#include "sim_common.h"

static twin_context_t *tx;
static int fails;

#define CHECK(cond, msg)                                              \
    do {                                                              \
        printf("  [%s] %s\n", (cond) ? "PASS" : "FAIL", msg);         \
        if (!(cond))                                                  \
            fails++;                                                  \
    } while (0)

static twin_pixmap_t *find(const char *name)
{
    for (twin_pixmap_t *p = tx->screen->bottom; p; p = p->up)
        if (p->window && p->window->name && !strcmp(p->window->name, name))
            return p;
    return NULL;
}

static void print_stack(void)
{
    printf("  windows bottom->top:");
    for (twin_pixmap_t *p = tx->screen->bottom; p; p = p->up)
        printf(" %s%s", p->window ? p->window->name : "?",
               p->up ? "," : "  <- top\n");
}

/* A point on p's title bar that is not covered by any window above it. */
static int title_point(twin_pixmap_t *p, int *px, int *py)
{
    int y = p->y + 8;
    if (y < 0 || y >= SIM_H)
        return 0;
    /* stay on the left part of the title (menu icon and name): the right
     * part holds the '_' / restore buttons and their enlarged touch areas */
    for (int x = p->x + 20; x < p->x + 70; x += 4) {
        if (x < 0 || x >= SIM_W)
            continue;
        twin_pixmap_t *hit = NULL;
        for (twin_pixmap_t *q = tx->screen->top; q; q = q->down)
            if (q->window && twin_window_valid_range(q->window, x, y)) {
                hit = q;
                break;
            }
        if (hit == p) {
            *px = x;
            *py = y;
            return 1;
        }
    }
    return 0;
}

static void tap(int x, int y)
{
    sim_touch_down = 1; sim_touch_x = x; sim_touch_y = y;
    sim_step(tx, 3);
    sim_touch_down = 0;
    sim_step(tx, 5);
}

static void drag(int x0, int y0, int x1, int y1, int steps)
{
    sim_touch_down = 1; sim_touch_x = x0; sim_touch_y = y0;
    sim_step(tx, 3);
    for (int i = 1; i <= steps; i++) {
        sim_touch_x = x0 + (x1 - x0) * i / steps;
        sim_touch_y = y0 + (y1 - y0) * i / steps;
        sim_step(tx, 2);
    }
    sim_touch_down = 0;
    sim_step(tx, 5);
}

static uint32_t region_hash(int x, int y, int w, int h)
{
    uint32_t hsh = 2166136261u;
    const uint32_t *disp = sim_display();
    for (int j = y; j < y + h; j++)
        for (int i = x; i < x + w; i++)
            hsh = (hsh ^ disp[j * SIM_W + i]) * 16777619u;
    return hsh;
}

int main(void)
{
    tx = sim_boot();
    sim_step(tx, 20);
    sim_save_bmp("0_start.bmp");

    printf("\n[0] boot\n");
    print_stack();
    CHECK(find("Clock") && find("Calculator") && find("Hello, World"),
          "all demo windows created");
    CHECK(region_hash(0, 0, SIM_W, SIM_H) != region_hash(0, 0, 1, 1),
          "something was drawn into the LCD framebuffer");

    printf("\n[1] tap a window -> it comes to the front\n");
    twin_pixmap_t *flower = find("Flower");
    tap(700, 400);
    print_stack();
    CHECK(tx->screen->top == flower, "tapped window (Flower) is now on top");
    CHECK(flower->window->active, "tapped window is active (blue title)");
    sim_save_bmp("1_tap.bmp");

    printf("\n[2] drag Clock by its title bar (80,28) -> (480,148)\n");
    twin_pixmap_t *clk = find("Clock");
    int cx = clk->x, cy = clk->y;
    uint32_t old_area = region_hash(cx, cy + 60, 100, 100);
    /* grab the name, not the end of the title: the right part of the title
     * bar is the (enlarged) touch area of the '_' button */
    drag(80, 28, 480, 148, 20);
    printf("  Clock moved from (%d,%d) to (%d,%d)\n", cx, cy, clk->x, clk->y);
    CHECK(clk->x == cx + 400 && clk->y == cy + 120,
          "Clock followed the finger exactly (+400,+120)");
    CHECK(tx->screen->top == clk, "dragged window is on top");
    CHECK(region_hash(cx, cy + 60, 100, 100) != old_area,
          "old Clock position was repainted (no ghost)");
    sim_save_bmp("2_drag.bmp");

    printf("\n[3] drag inside a window body must NOT move it\n");
    twin_pixmap_t *calc = find("Calculator");
    int kx = calc->x, ky = calc->y;
    drag(85, 330, 185, 330, 10); /* starts on the '7' key */
    CHECK(calc->x == kx && calc->y == ky, "Calculator stayed in place");

    printf("\n[4] calculator buttons: CLR, 7 + 2 =\n");
    tap(135, 457); /* CLR */
    uint32_t zero = region_hash(70, 245, 180, 50);
    tap(85, 330);  /* 7 */
    tap(235, 330); /* + */
    tap(135, 415); /* 2 */
    tap(185, 457); /* = */
    sim_save_bmp("3_calc.bmp");
    CHECK(region_hash(70, 245, 180, 50) != zero, "display changed (shows 9)");
    tap(135, 457); /* CLR */
    CHECK(region_hash(70, 245, 180, 50) == zero, "CLR brings display back to 0");

    printf("\n[5] clock keeps time (timeouts run)\n");
    uint32_t face = region_hash(clk->x, clk->y + 30, clk->width, clk->height - 30);
    sim_step(tx, 400); /* 2 s */
    CHECK(region_hash(clk->x, clk->y + 30, clk->width, clk->height - 30) != face,
          "second hand moved after 2 s");

    printf("\n[6] fast drag path (DMA2D): same picture as the CPU path\n");
    {
        extern int twin_stm32_drag_accel;
        extern unsigned long twin_stm32_drag_frames;
        static uint32_t fast[SIM_W * SIM_H];
        struct { const char *win; int dx, dy, hold; const char *what; } cs[] = {
            {"Hello, World", 300, 0, 300, "drag Hello while Clock ticks next to it"},
            {"Calculator", 150, -60, 0,   "drag Calculator"},
            {"Clock",      -90, 40, 300,  "drag Clock while it ticks (1.5 s)"},
            {"Calculator", -200, 0, 0,    "drag Calculator past the left edge"},
            {"Clock",      500, 230, 0,   "drag Clock past right/bottom edges"},
        };
        for (unsigned k = 0; k < sizeof cs / sizeof cs[0]; k++) {
            twin_pixmap_t *p = find(cs[k].win);
            if (!p) { CHECK(0, "window exists"); continue; }
            int x0, y0;
            if (!title_point(p, &x0, &y0)) {
                CHECK(0, "  ...found a visible spot on the title bar");
                continue;
            }
            unsigned long f0 = twin_stm32_drag_frames;
            sim_touch_down = 1; sim_touch_x = x0; sim_touch_y = y0;
            sim_step(tx, 3);
            for (int i = 1; i <= 10; i++) {
                sim_touch_x = x0 + cs[k].dx * i / 10;
                sim_touch_y = y0 + cs[k].dy * i / 10;
                if (sim_touch_x < 0) sim_touch_x = 0;
                if (sim_touch_y < 0) sim_touch_y = 0;
                if (sim_touch_x >= SIM_W) sim_touch_x = SIM_W - 1;
                if (sim_touch_y >= SIM_H) sim_touch_y = SIM_H - 1;
                sim_step(tx, 1);
            }
            sim_step(tx, cs[k].hold); /* finger still down */
            /* other windows' repaints (clock, Hello) are spread over a few
             * frames by the backend: let them finish, finger resting */
            sim_step(tx, 12);
            unsigned long used = twin_stm32_drag_frames - f0;
            memcpy(fast, sim_display(), sizeof fast);
            /* same moment, rendered exactly by mado on the CPU */
            int accel = twin_stm32_drag_accel;
            twin_stm32_drag_accel = 0;
            sim_step(tx, 1);
            twin_stm32_drag_accel = accel;
            const uint32_t *disp = sim_display();
            int maxd = 0; long ndiff = 0, outside = 0;
            for (int i = 0; i < SIM_W * SIM_H; i++) {
                if (fast[i] == disp[i]) continue;
                ndiff++;
                int x = i % SIM_W, y = i / SIM_W;
                if (x < p->x || x >= p->x + p->width || y < p->y || y >= p->y + p->height)
                    outside++;
                for (int sh = 0; sh < 24; sh += 8) {
                    int d = (int) ((fast[i] >> sh) & 0xff) - (int) ((disp[i] >> sh) & 0xff);
                    if (d < 0) d = -d;
                    if (d > maxd) maxd = d;
                }
            }
            printf("  %-44s %3lu fast frames, %6ld px differ (max %d levels)\n",
                   cs[k].what, used, ndiff, maxd);
            CHECK(used >= 9, "  ...drag used the fast path");
            CHECK(outside == 0, "  ...outside the window: identical");
            CHECK(maxd <= 3, "  ...inside the window: within 3 colour levels");
            sim_touch_down = 0;
            sim_step(tx, 3);
        }
        /* after release: the LCD equals a full exact redraw */
        memcpy(fast, sim_fb, sizeof fast);
        twin_screen_damage(tx->screen, 0, 0, SIM_W, SIM_H);
        sim_step(tx, 1);
        CHECK(!memcmp(fast, sim_fb, sizeof fast),
              "after release: LCD identical to a full exact redraw");
        sim_save_bmp("4_after_drags.bmp");
    }

    printf("\n[7] touch controller returns TS_ERROR while the finger moves\n"
           "    (unknown gesture code; coordinates are still valid)\n");
    {
        twin_pixmap_t *p = find("Calculator");
        int x0, y0, followed = 1;
        if (!p || !title_point(p, &x0, &y0)) {
            CHECK(0, "found Calculator title bar");
        } else {
            int px = p->x, py = p->y;
            sim_ts_status_when_down = TS_ERROR;
            sim_touch_down = 1; sim_touch_x = x0; sim_touch_y = y0;
            sim_step(tx, 3);
            for (int i = 1; i <= 10; i++) {
                sim_touch_x = x0 + 6 * i;
                sim_touch_y = y0 + 3 * i;
                sim_step(tx, 1);
                if (p->x != px + 6 * i || p->y != py + 3 * i)
                    followed = 0;
            }
            printf("  window moved from (%d,%d) to (%d,%d), finger moved by (+60,+30)\n",
                   px, py, p->x, p->y);
            CHECK(followed, "window follows the finger on every step");
            sim_touch_down = 0;
            sim_step(tx, 3);
            sim_ts_status_when_down = TS_OK;
        }
    }

    printf("\n[8] collapse a window with '_', drag it, expand it again\n");
    {
        twin_pixmap_t *p = find("Calculator");
        twin_window_t *w = p ? p->window : NULL;
        if (!w) {
            CHECK(0, "found Calculator");
        } else {
            /* icon positions, same formula as twin_window_frame() */
            twin_fixed_t bw = twin_int_to_fixed((w->client.top + 11) / 12);
            twin_fixed_t t_h = twin_int_to_fixed(w->client.top) - bw;
            twin_fixed_t t_arc_2 = t_h * 2 / 3;
            twin_fixed_t c_right = twin_int_to_fixed(w->client.right) - bw / 2;
            twin_fixed_t name_h = t_h - bw - bw / 2;
            twin_fixed_t icon = name_h * 8 / 10;
            twin_path_t *path = twin_path_create();
            twin_path_set_font_size(path, name_h);
            twin_path_set_font_style(path, TwinStyleOblique | TwinStyleUnhinted);
            twin_fixed_t tw = twin_width_utf8(path, w->name);
            twin_path_destroy(path);
            twin_fixed_t right = t_arc_2 + icon + bw + tw + bw + icon + bw +
                                 icon + bw + icon + t_arc_2;
            if (right < c_right)
                c_right = right;
            twin_fixed_t close_x = c_right - t_arc_2 - icon;
            twin_fixed_t restore_x = close_x - bw - icon;
            twin_fixed_t iconify_x = restore_x - bw - icon;
            int ty = w->client.top / 2;
            /* '_' tapped 1/3 of an icon LEFT of the drawn icon (finger slightly off) */
            int ix_off = twin_fixed_to_int(iconify_x - icon / 3);
            int ix = twin_fixed_to_int(iconify_x + icon / 2);
            int rx = twin_fixed_to_int(restore_x + icon / 2);
            printf("  title %d px, '_' icon %d px; '_' touch area %d x %d px\n",
                   w->client.top, twin_fixed_to_int(icon),
                   twin_fixed_to_int(restore_x - bw / 2) -
                       twin_fixed_to_int(iconify_x - icon / 2),
                   w->client.top);

            tap(p->x + ix_off, p->y + ty);
            CHECK(w->iconify, "tap slightly left of '_' collapses the window");
            sim_step(tx, 80); /* > 300 ms debounce */

            /* drag the collapsed window.  Note: the DMA2D drag path blends the
             * whole window pixmap, so the body of a collapsed window shows
             * while it is dragged; it is correct again after release. */
            int x0 = p->x + 40, y0 = p->y + ty;
            int px = p->x, py = p->y;
            sim_touch_down = 1; sim_touch_x = x0; sim_touch_y = y0;
            sim_step(tx, 3);
            for (int i = 1; i <= 10; i++) {
                sim_touch_x = x0 + 15 * i;
                sim_touch_y = y0 - 5 * i;
                sim_step(tx, 1);
            }
            CHECK(p->x == px + 150 && p->y == py - 50,
                  "the collapsed window follows the finger");
            sim_touch_down = 0;
            sim_step(tx, 80);

            tap(p->x + ix, p->y + ty);
            CHECK(!w->iconify, "tap on '_' again expands it (toggle)");
            sim_step(tx, 80);
            tap(p->x + ix, p->y + ty);
            CHECK(w->iconify, "and collapses it again");
            sim_step(tx, 80);
            tap(p->x + rx, p->y + ty);
            CHECK(!w->iconify, "tap on the restore icon expands it");

            /* a touch dropout (finger 'lifted' for 10 ms) must not undo it */
            sim_step(tx, 80);
            sim_touch_down = 1; sim_touch_x = p->x + ix; sim_touch_y = p->y + ty;
            sim_step(tx, 3);
            sim_touch_down = 0; sim_step(tx, 2);
            sim_touch_down = 1; sim_step(tx, 3);
            sim_touch_down = 0; sim_step(tx, 5);
            CHECK(w->iconify, "a touch dropout during the tap does not toggle twice");
            sim_step(tx, 80);
            tap(p->x + rx, p->y + ty);
        }
    }

    printf("\n%s  (%d failure%s)\nscreenshots: 0_start.bmp 1_tap.bmp 2_drag.bmp 3_calc.bmp 4_after_drags.bmp\n",
           fails ? "SOME TESTS FAILED" : "ALL TESTS PASSED", fails, fails == 1 ? "" : "s");
    return fails ? 1 : 0;
}
