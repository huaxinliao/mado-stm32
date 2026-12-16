/*
 * Twin - A Tiny Window System
 * Copyright (c) 2004 Keith Packard <keithp@keithp.com>
 * All rights reserved.
 */

#include <stdio.h>
#include <sys/time.h>
#include <time.h>

#include <twin.h>
#include "twin_private.h" /* twin_fill_path, twin_path_convolve */

#include "apps_clock.h"

#define D(x) twin_double_to_fixed(x)

#define APPS_CLOCK_BACKGROUND 0xff3b80ae
#define APPS_CLOCK_HOUR 0x80808080
#define APPS_CLOCK_HOUR_OUT 0x30000000
#define APPS_CLOCK_MINUTE 0x80808080
#define APPS_CLOCK_MINUTE_OUT 0x30000000
#define APPS_CLOCK_SECOND 0x80808080
#define APPS_CLOCK_SECOND_OUT 0x30000000
#define APPS_CLOCK_TIC 0xffbababa
#define APPS_CLOCK_NUMBERS 0xffdedede
#define APPS_CLOCK_WATER 0x60200000
#define APPS_CLOCK_WATER_OUT 0x40404040
#define APPS_CLOCK_WATER_UNDER 0x60400000
#define APPS_CLOCK_BORDER 0xffbababa
#define APPS_CLOCK_BORDER_WIDTH D(0.01)

/* Side of the client-area corner restored every second: covers the window
 * frame's TWIN_TITLE_HEIGHT x TWIN_TITLE_HEIGHT resize mark with a margin */
#define APPS_CLOCK_RESIZE_CORNER 40

static inline twin_pixmap_t *_apps_clock_pixmap(twin_custom_widget_t *clock)
{
    return twin_custom_widget_pixmap(clock);
}

typedef struct {
    twin_timeout_t *timeout;
    /* Face cache: the dial, tics, numbers and date never change within a
     * day, but drawing them costs ~70 ms on the STM32.  Draw them once,
     * keep a copy, and only draw the three hands every second. */
    twin_pixmap_t *face;
    twin_coord_t face_w, face_h;
    int face_year, face_yday;

    /* Minute cache: dial + date + hour and minute hands.  The hour and minute
     * hands move once per minute (step), so this changes once a minute. */
    twin_pixmap_t *base;
    twin_coord_t base_w, base_h;
    long base_key; /* year/day/hour/minute it was drawn for */

    /* Second hand: only 60 positions.  The anti-aliased coverage masks of
     * its two strokes (fill + outline) are made once per position, exactly
     * as twin_paint_stroke() makes them, and reused every minute after. */
    struct {
        twin_pixmap_t *mask[2];
        twin_rect_t bounds[2];
        bool made;
    } sec[60];
    twin_coord_t sec_w, sec_h;

    int shown_sec; /* second hand currently in the window pixmap, -1: none */
} apps_clock_data_t;

static void apps_clock_set_transform(twin_custom_widget_t *clock,
                                     twin_path_t *path)
{
    twin_fixed_t scale;

    scale = (TWIN_FIXED_ONE - APPS_CLOCK_BORDER_WIDTH * 3) / 2;
    twin_path_scale(path, twin_custom_widget_width(clock) * scale,
                    twin_custom_widget_height(clock) * scale);

    twin_path_translate(path, TWIN_FIXED_ONE + APPS_CLOCK_BORDER_WIDTH * 3,
                        TWIN_FIXED_ONE + APPS_CLOCK_BORDER_WIDTH * 3);

    twin_path_rotate(path, -TWIN_ANGLE_90);
}

static void apps_clock_hand(twin_custom_widget_t *clock,
                            twin_angle_t angle,
                            twin_fixed_t len,
                            twin_fixed_t fill_width,
                            twin_fixed_t out_width,
                            twin_argb32_t fill_pixel,
                            twin_argb32_t out_pixel)
{
    twin_path_t *stroke = twin_path_create();

    apps_clock_set_transform(clock, stroke);

    twin_path_rotate(stroke, angle);
    twin_path_move(stroke, D(0), D(0));
    twin_path_draw(stroke, len, D(0));

    /* Draw the filled part of the hand */
    if (fill_width > 0)
        twin_paint_stroke(_apps_clock_pixmap(clock), fill_pixel, stroke,
                          fill_width * 2);

    /* Draw the outline if needed */
    if (out_width > 0 && out_pixel != fill_pixel)
        twin_paint_stroke(_apps_clock_pixmap(clock), out_pixel, stroke,
                          (fill_width + out_width) * 2);

    twin_path_destroy(stroke);
}

static void _apps_clock_date(twin_custom_widget_t *clock, struct tm *t)
{
    char text[7];
    twin_text_metrics_t metrics;
    twin_fixed_t height, width;

    strftime(text, sizeof(text), "%b %d", t);

    twin_path_t *path = twin_path_create();
    if (!path)
        return;

    apps_clock_set_transform(clock, path);
    twin_path_rotate(path, TWIN_ANGLE_90);
    twin_path_translate(path, D(0.8), 0);
    twin_path_set_font_size(path, D(0.25));
    twin_path_set_font_style(path, TwinStyleUnhinted);
    twin_text_metrics_utf8(path, text, &metrics);
    height = metrics.ascent + metrics.descent;
    width = metrics.right_side_bearing - metrics.left_side_bearing;
    twin_path_move(path, -width, metrics.ascent - height / 2);
    twin_path_utf8(path, text);
    twin_paint_path(_apps_clock_pixmap(clock), APPS_CLOCK_WATER, path);
    twin_path_destroy(path);
}

static twin_angle_t apps_clock_minute_angle(int min)
{
    return min * TWIN_ANGLE_360 / 60;
}

static void _apps_clock_face(twin_custom_widget_t *clock)
{
    twin_path_t *path = twin_path_create();
    int m;

    apps_clock_set_transform(clock, path);

    twin_path_circle(path, 0, 0, TWIN_FIXED_ONE);

    twin_paint_path(_apps_clock_pixmap(clock), APPS_CLOCK_BACKGROUND, path);

    twin_paint_stroke(_apps_clock_pixmap(clock), APPS_CLOCK_BORDER, path,
                      APPS_CLOCK_BORDER_WIDTH);

    twin_path_set_font_size(path, D(0.2));
    twin_path_set_font_style(path, TwinStyleUnhinted);

    for (m = 1; m <= 60; m++) {
        twin_state_t state = twin_path_save(path);
        twin_path_rotate(path, apps_clock_minute_angle(m) + TWIN_ANGLE_90);
        twin_path_empty(path);
        if (m % 5 != 0) {
            twin_path_move(path, 0, -TWIN_FIXED_ONE);
            twin_path_draw(path, 0, -D(0.9));
            twin_paint_stroke(_apps_clock_pixmap(clock), APPS_CLOCK_TIC, path,
                              D(0.01));
        } else {
            char hour[3];
            twin_text_metrics_t metrics;
            twin_fixed_t width;
            twin_fixed_t left;

            sprintf(hour, "%d", m / 5);
            twin_text_metrics_utf8(path, hour, &metrics);
            width = metrics.right_side_bearing - metrics.left_side_bearing;
            left = -width / 2 - metrics.left_side_bearing;
            twin_path_move(path, left, -D(0.98) + metrics.ascent);
            twin_path_utf8(path, hour);
            twin_paint_path(_apps_clock_pixmap(clock), APPS_CLOCK_NUMBERS,
                            path);
        }
        twin_path_restore(path, &state);
    }

    twin_path_destroy(path);
}

static twin_time_t _apps_clock_interval(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);

    return 1000 - (tv.tv_usec / 1000);
}

static long _apps_clock_minute_key(const struct tm *t)
{
    return (((long) t->tm_year * 400 + t->tm_yday) * 24 + t->tm_hour) * 60 +
           t->tm_min;
}

/* angle of the second hand at a whole second (the minute hand steps once a
 * minute, the second hand once a second) */
static twin_angle_t _apps_clock_second_angle(int sec)
{
    return ((sec * 100) * TWIN_ANGLE_360) / 6000;
}

static int _apps_clock_sec_index(const struct tm *t)
{
    return t->tm_sec > 59 ? 59 : (t->tm_sec < 0 ? 0 : t->tm_sec);
}

static void _apps_clock_free_sec(apps_clock_data_t *data)
{
    for (int i = 0; i < 60; i++) {
        for (int k = 0; k < 2; k++) {
            if (data->sec[i].mask[k])
                twin_pixmap_destroy(data->sec[i].mask[k]);
            data->sec[i].mask[k] = NULL;
        }
        data->sec[i].made = false;
    }
}

/* Build the coverage masks of the second hand at position idx: the same
 * path, pen and fill as twin_paint_stroke() -> twin_composite_stroke() ->
 * twin_composite_path(), but the A8 mask is kept instead of freed. */
static void _apps_clock_make_sec(twin_custom_widget_t *clock,
                                 apps_clock_data_t *data,
                                 int idx)
{
    static const twin_fixed_t widths[2] = {
        D(0.01) * 2,            /* fill: fill_width * 2 */
        (D(0.01) + D(0.01)) * 2 /* outline: (fill_width + out_width) * 2 */
    };
    twin_path_t *stroke = twin_path_create();
    if (!stroke)
        return;
    apps_clock_set_transform(clock, stroke);
    twin_path_rotate(stroke, _apps_clock_second_angle(idx));
    twin_path_move(stroke, D(0), D(0));
    twin_path_draw(stroke, D(0.9), D(0));

    for (int k = 0; k < 2; k++) {
        twin_path_t *pen = twin_path_create();
        twin_path_t *path = twin_path_create();
        if (!pen || !path) {
            if (pen)
                twin_path_destroy(pen);
            if (path)
                twin_path_destroy(path);
            continue;
        }
        twin_matrix_t m = twin_path_current_matrix(stroke);
        m.m[2][0] = 0;
        m.m[2][1] = 0;
        twin_path_set_matrix(pen, m);
        twin_path_set_cap_style(path, twin_path_current_cap_style(stroke));
        twin_path_circle(pen, 0, 0, widths[k] / 2);
        twin_path_convolve(path, stroke, pen);

        twin_rect_t b;
        twin_path_bounds(path, &b);
        data->sec[idx].bounds[k] = b;
        if (b.left < b.right && b.top < b.bottom) {
            twin_pixmap_t *mask =
                twin_pixmap_create(TWIN_A8, b.right - b.left, b.bottom - b.top);
            if (mask)
                twin_fill_path(mask, path, -b.left, -b.top);
            data->sec[idx].mask[k] = mask;
        }
        twin_path_destroy(path);
        twin_path_destroy(pen);
    }
    twin_path_destroy(stroke);
    data->sec[idx].made = true;
}

/* Draw the second hand at position idx (fill, then outline), exactly what
 * apps_clock_hand(..., APPS_CLOCK_SECOND, APPS_CLOCK_SECOND_OUT) paints. */
static void _apps_clock_draw_sec(twin_custom_widget_t *clock,
                                 apps_clock_data_t *data,
                                 int idx)
{
    static const twin_argb32_t colors[2] = {APPS_CLOCK_SECOND,
                                            APPS_CLOCK_SECOND_OUT};
    twin_pixmap_t *pix = _apps_clock_pixmap(clock);
    if (!data->sec[idx].made)
        _apps_clock_make_sec(clock, data, idx);
    for (int k = 0; k < 2; k++) {
        twin_pixmap_t *mask = data->sec[idx].mask[k];
        if (!mask)
            continue;
        twin_rect_t b = data->sec[idx].bounds[k];
        twin_operand_t src = {.source_kind = TWIN_SOLID};
        src.u.argb = colors[k];
        twin_operand_t msk = {.source_kind = TWIN_PIXMAP};
        msk.u.pixmap = mask;
        twin_composite(pix, b.left, b.top, &src, b.left, b.top, &msk, 0, 0,
                       TWIN_OVER, b.right - b.left, b.bottom - b.top);
    }
}

/* Put back the minute cache where the second hand at idx was. */
static void _apps_clock_erase_sec(twin_custom_widget_t *clock,
                                  apps_clock_data_t *data,
                                  int idx)
{
    twin_pixmap_t *pix = _apps_clock_pixmap(clock);
    twin_rect_t r = {0, 0, 0, 0};
    for (int k = 0; k < 2; k++) {
        twin_rect_t b = data->sec[idx].bounds[k];
        if (b.left >= b.right || b.top >= b.bottom)
            continue;
        if (r.left >= r.right) {
            r = b;
        } else {
            if (b.left < r.left)
                r.left = b.left;
            if (b.top < r.top)
                r.top = b.top;
            if (b.right > r.right)
                r.right = b.right;
            if (b.bottom > r.bottom)
                r.bottom = b.bottom;
        }
    }
    if (r.left < 0)
        r.left = 0;
    if (r.top < 0)
        r.top = 0;
    if (r.right > data->base_w)
        r.right = data->base_w;
    if (r.bottom > data->base_h)
        r.bottom = data->base_h;
    if (r.left >= r.right || r.top >= r.bottom)
        return;
    twin_operand_t src = {.source_kind = TWIN_PIXMAP};
    src.u.pixmap = data->base;
    twin_composite(pix, r.left, r.top, &src, r.left, r.top, NULL, 0, 0,
                   TWIN_SOURCE, r.right - r.left, r.bottom - r.top);
}

static void _apps_clock_paint(twin_custom_widget_t *clock)
{
    struct timeval tv;
    twin_angle_t minute_angle, hour_angle;
    struct tm t;

    gettimeofday(&tv, NULL);

    localtime_r(&tv.tv_sec, &t);

    apps_clock_data_t *data =
        (apps_clock_data_t *) twin_custom_widget_data(clock);
    twin_pixmap_t *pix = _apps_clock_pixmap(clock);
    twin_coord_t w = (twin_coord_t) twin_custom_widget_width(clock);
    twin_coord_t h = (twin_coord_t) twin_custom_widget_height(clock);
    long key = _apps_clock_minute_key(&t);

    if (data && data->base && data->base_w == w && data->base_h == h &&
        data->base_key == key) {
        /* Same minute: dial + hour/minute hands from the minute cache */
        twin_operand_t src = {.source_kind = TWIN_PIXMAP};
        src.u.pixmap = data->base;
        twin_composite(pix, 0, 0, &src, 0, 0, NULL, 0, 0, TWIN_SOURCE, w, h);
    } else {
        if (data && data->face && data->face_w == w && data->face_h == h &&
            data->face_year == t.tm_year && data->face_yday == t.tm_yday) {
            /* restore the cached dial (same pixels as redrawing it) */
            twin_operand_t src = {.source_kind = TWIN_PIXMAP};
            src.u.pixmap = data->face;
            twin_composite(pix, 0, 0, &src, 0, 0, NULL, 0, 0, TWIN_SOURCE, w,
                           h);
        } else {
            _apps_clock_face(clock);
            _apps_clock_date(clock, &t);

            /* Save the result (widget area of the window pixmap) */
            if (data && w > 0 && h > 0) {
                if (data->face &&
                    (data->face_w != w || data->face_h != h)) {
                    twin_pixmap_destroy(data->face);
                    data->face = NULL;
                }
                if (!data->face)
                    data->face = twin_pixmap_create(TWIN_ARGB32, w, h);
                if (data->face) {
                    twin_operand_t src = {.source_kind = TWIN_PIXMAP};
                    src.u.pixmap = pix;
                    twin_composite(data->face, 0, 0, &src, 0, 0, NULL, 0, 0,
                                   TWIN_SOURCE, w, h);
                    data->face_w = w;
                    data->face_h = h;
                    data->face_year = t.tm_year;
                    data->face_yday = t.tm_yday;
                }
            }
        }

        /* hour and minute hands step once a minute */
        minute_angle = apps_clock_minute_angle(t.tm_min);
        hour_angle = (t.tm_hour * TWIN_ANGLE_360 + minute_angle) / 12;
        apps_clock_hand(clock, hour_angle, D(0.4), D(0.07), D(0.01),
                        APPS_CLOCK_HOUR, APPS_CLOCK_HOUR_OUT);
        apps_clock_hand(clock, minute_angle, D(0.8), D(0.05), D(0.01),
                        APPS_CLOCK_MINUTE, APPS_CLOCK_MINUTE_OUT);

        /* Save as the minute cache */
        if (data && w > 0 && h > 0) {
            if (data->base && (data->base_w != w || data->base_h != h)) {
                twin_pixmap_destroy(data->base);
                data->base = NULL;
            }
            if (!data->base)
                data->base = twin_pixmap_create(TWIN_ARGB32, w, h);
            if (data->base) {
                twin_operand_t src = {.source_kind = TWIN_PIXMAP};
                src.u.pixmap = pix;
                twin_composite(data->base, 0, 0, &src, 0, 0, NULL, 0, 0,
                               TWIN_SOURCE, w, h);
                data->base_w = w;
                data->base_h = h;
                data->base_key = key;
            }
        }
    }

    if (!data) {
        apps_clock_hand(clock, _apps_clock_second_angle(t.tm_sec), D(0.9),
                        D(0.01), D(0.01), APPS_CLOCK_SECOND,
                        APPS_CLOCK_SECOND_OUT);
        return;
    }
    if (data->sec_w != w || data->sec_h != h) {
        _apps_clock_free_sec(data); /* masks depend on the widget size */
        data->sec_w = w;
        data->sec_h = h;
    }
    int idx = _apps_clock_sec_index(&t);
    _apps_clock_draw_sec(clock, data, idx);
    data->shown_sec = data->base ? idx : -1;
}

/* Every second: if only the second hand moved, erase it and draw it at its
 * new place directly in the window pixmap (two small areas, < 1 ms), instead
 * of repainting the whole clock.  Anything else -> normal full repaint. */
static void _apps_clock_tick(twin_custom_widget_t *clock)
{
    apps_clock_data_t *data =
        (apps_clock_data_t *) twin_custom_widget_data(clock);
    twin_widget_t *widget = twin_custom_widget_base(clock);
    twin_pixmap_t *pix = _apps_clock_pixmap(clock);
    if (!data || !widget || !pix || !widget->window) {
        twin_custom_widget_queue_paint(clock);
        return;
    }

    struct timeval tv;
    struct tm t;
    gettimeofday(&tv, NULL);
    localtime_r(&tv.tv_sec, &t);

    twin_coord_t w = (twin_coord_t) twin_custom_widget_width(clock);
    twin_coord_t h = (twin_coord_t) twin_custom_widget_height(clock);
    if (widget->paint || data->shown_sec < 0 || !data->base ||
        data->base_w != w || data->base_h != h || data->sec_w != w ||
        data->sec_h != h || data->base_key != _apps_clock_minute_key(&t)) {
        twin_custom_widget_queue_paint(clock); /* new minute etc. */
        return;
    }
    int idx = _apps_clock_sec_index(&t);
    if (idx == data->shown_sec)
        return;

    /* draw in the widget's coordinates, like a paint event does */
    twin_rect_t clip = twin_pixmap_save_clip(pix);
    twin_coord_t ox, oy;
    twin_pixmap_get_origin(pix, &ox, &oy);
    twin_pixmap_reset_clip(pix);
    twin_pixmap_set_origin(pix, 0, 0);
    twin_pixmap_clip(pix, widget->window->client.left + widget->extents.left,
                     widget->window->client.top + widget->extents.top,
                     widget->window->client.left + widget->extents.right,
                     widget->window->client.top + widget->extents.bottom);
    twin_pixmap_origin_to_clip(pix);

    _apps_clock_erase_sec(clock, data, data->shown_sec);

    /* The window frame draws its resize mark over the bottom-right corner of
     * the client area whenever the window is (de)activated; a full repaint
     * covered it up again every second.  Do the same for that corner (it is
     * outside the dial, the hands never reach it). */
    {
        twin_coord_t cs = APPS_CLOCK_RESIZE_CORNER;
        twin_coord_t cx = w > cs ? w - cs : 0, cy = h > cs ? h - cs : 0;
        twin_operand_t src = {.source_kind = TWIN_PIXMAP};
        src.u.pixmap = data->base;
        twin_composite(pix, cx, cy, &src, cx, cy, NULL, 0, 0, TWIN_SOURCE,
                       w - cx, h - cy);
    }

    _apps_clock_draw_sec(clock, data, idx);
    data->shown_sec = idx;

    twin_pixmap_restore_clip(pix, clip);
    twin_pixmap_set_origin(pix, ox, oy);
}

static twin_time_t _apps_clock_timeout(twin_time_t now, void *closure)
{
    (void) now; /* unused parameter */
    twin_custom_widget_t *clock = closure;
    _apps_clock_tick(clock);
    return _apps_clock_interval();
}

static twin_dispatch_result_t _apps_clock_dispatch(twin_widget_t *widget,
                                                   twin_event_t *event,
                                                   void *closure)
{
    (void) closure;
    twin_custom_widget_t *custom = twin_widget_get_custom(widget);
    if (!custom)
        return TwinDispatchContinue;

    switch (event->kind) {
    case TwinEventPaint:
        _apps_clock_paint(custom);
        break;
    case TwinEventDestroy: {
        apps_clock_data_t *data =
            (apps_clock_data_t *) twin_custom_widget_data(custom);
        if (data) {
            if (data->face)
                twin_pixmap_destroy(data->face);
            data->face = NULL;
            if (data->base)
                twin_pixmap_destroy(data->base);
            data->base = NULL;
            _apps_clock_free_sec(data);
            data->shown_sec = -1;
        }
        break;
    }
    default:
        break;
    }
    return TwinDispatchContinue;
}

static twin_custom_widget_t *_apps_clock_init(twin_box_t *parent)
{
    twin_custom_widget_t *custom = twin_custom_widget_create(
        parent, 0, 0, 0, 1, 1, _apps_clock_dispatch, sizeof(apps_clock_data_t));
    if (!custom)
        return NULL;

    apps_clock_data_t *data =
        (apps_clock_data_t *) twin_custom_widget_data(custom);
    data->shown_sec = -1;
    data->timeout =
        twin_set_timeout(_apps_clock_timeout, _apps_clock_interval(), custom);

    return custom;
}

static twin_custom_widget_t *apps_clock_create(twin_box_t *parent)
{
    return _apps_clock_init(parent);
}

void apps_clock_start(twin_screen_t *screen,
                      const char *name,
                      int x,
                      int y,
                      int w,
                      int h)
{
    twin_toplevel_t *toplevel = twin_toplevel_create(
        screen, TWIN_ARGB32, TwinWindowApplication, x, y, w, h, name);
    twin_custom_widget_t *clock = apps_clock_create(&toplevel->box);
    (void) clock;
    twin_toplevel_show(toplevel);
}
