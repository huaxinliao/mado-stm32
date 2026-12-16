/*
 * Twin - A Tiny Window System
 * Copyright (c) 2004 Keith Packard <keithp@keithp.com>
 * All rights reserved.
 */

#include <stdbool.h>
#include <string.h>
#include <time.h>

#include "apps_hello.h"
#include "twin_private.h"

#define maybe_unused __attribute__((unused))

#define APPS_HELLO_TIME_FG 0xff008000
#define APPS_HELLO_TIME_SIZE twin_int_to_fixed(12)
#define APPS_HELLO_TIME_STYLE TwinStyleOblique
#define APPS_HELLO_MAX_TEXT 48

/* STM32 port: when only digits of the time change, redraw just those
 * characters instead of the whole translucent label (pixel-identical). */
typedef struct {
    twin_label_t *label;
    bool valid;
    char shown[APPS_HELLO_MAX_TEXT];
    int len;
    twin_spoint_t pos[APPS_HELLO_MAX_TEXT + 1]; /* glyph origins */
    twin_rect_t extents;
    twin_pixmap_t *pixmap;
} apps_hello_time_t;

static apps_hello_time_t apps_hello_time;

/* Same text origin as _twin_label_paint() */
static void _apps_hello_text_origin(twin_label_t *label,
                                    twin_path_t *path,
                                    twin_fixed_t *x,
                                    twin_fixed_t *y)
{
    twin_text_metrics_t m;
    twin_fixed_t wf = twin_int_to_fixed(_twin_widget_width(label));
    twin_fixed_t hf = twin_int_to_fixed(_twin_widget_height(label));

    twin_text_metrics_utf8(path, label->label, &m);
    *y = (hf - (m.ascent + m.descent)) / 2 + m.ascent + label->offset.y;
    switch (label->align) {
    case TwinAlignLeft:
        *x = label->font_size / 2;
        break;
    case TwinAlignCenter:
    default:
        *x = (wf - m.width) / 2;
        break;
    case TwinAlignRight:
        *x = wf - label->font_size / 2 - m.width;
        break;
    }
    *x += label->offset.x;
}

static twin_path_t *_apps_hello_path(twin_label_t *label)
{
    twin_path_t *path = twin_path_create();
    if (path) {
        twin_path_set_font_size(path, label->font_size);
        twin_path_set_font_style(path, label->font_style);
    }
    return path;
}

static bool _apps_hello_take_positions(apps_hello_time_t *ht)
{
    twin_label_t *label = ht->label;
    int len = label->label ? (int) strlen(label->label) : 0;
    if (!label->widget.window || len <= 0 || len >= APPS_HELLO_MAX_TEXT)
        return false;
    twin_path_t *path = _apps_hello_path(label);
    if (!path)
        return false;

    twin_fixed_t x, y;
    _apps_hello_text_origin(label, path, &x, &y);
    twin_path_move(path, x, y);
    for (int i = 0; i < len; i++) {
        ht->pos[i] = _twin_path_current_spoint(path);
        twin_path_ucs4(path, (unsigned char) label->label[i]);
    }
    ht->pos[len] = _twin_path_current_spoint(path);
    twin_path_destroy(path);

    memcpy(ht->shown, label->label, (size_t) len + 1);
    ht->len = len;
    ht->extents = label->widget.extents;
    ht->pixmap = label->widget.window->pixmap;
    ht->valid = true;
    return true;
}

static bool _apps_hello_is_digit(char c)
{
    return c >= '0' && c <= '9';
}

/* Returns false when a full label repaint is needed */
static bool _apps_hello_update_digits(apps_hello_time_t *ht, const char *t)
{
    twin_label_t *label = ht->label;
    twin_widget_t *widget = &label->widget;

    if (widget->paint || widget->layout || !widget->window ||
        !widget->window->pixmap || label->foreground != APPS_HELLO_TIME_FG ||
        label->font_size != APPS_HELLO_TIME_SIZE ||
        label->font_style != APPS_HELLO_TIME_STYLE ||
        widget->shape != TwinShapeRectangle)
        return false;
    if (!ht->valid || ht->pixmap != widget->window->pixmap ||
        memcmp(&ht->extents, &widget->extents, sizeof(ht->extents)) ||
        !label->label || strcmp(label->label, ht->shown)) {
        if (!_apps_hello_take_positions(ht))
            return false;
    }

    int len = (int) strlen(t);
    if (len != ht->len)
        return false;

    /* digits share one advance, so no glyph moves */
    int first = -1, last = -1;
    for (int i = 0; i < len; i++) {
        if (t[i] == ht->shown[i])
            continue;
        if (!_apps_hello_is_digit(t[i]) || !_apps_hello_is_digit(ht->shown[i]))
            return false;
        if (first < 0)
            first = i;
        last = i;
    }
    if (first < 0)
        return true;

    /* italic glyphs lean into neighbouring cells: redraw neighbours up to a
     * font size away so the clip gets exactly what a full repaint draws */
    twin_coord_t w = _twin_widget_width(label), h = _twin_widget_height(label);
    twin_coord_t fs = twin_fixed_to_int(label->font_size);
    twin_coord_t margin = fs / 4;
    twin_sfixed_t reach = twin_int_to_sfixed(fs);
    int a = first, b = last;
    while (a > 0 && ht->pos[first].x - ht->pos[a].x < reach)
        a--;
    while (b + 1 < len && ht->pos[b + 1].x - ht->pos[last + 1].x < reach)
        b++;
    twin_coord_t cx1 = twin_sfixed_trunc(ht->pos[first].x) - margin;
    twin_coord_t cx2 = twin_sfixed_trunc(ht->pos[last + 1].x) + 1 + margin;
    twin_coord_t base = twin_sfixed_trunc(ht->pos[0].y);
    twin_coord_t cy1 = base - fs - 2, cy2 = base + fs / 2 + 2;
    if (cx1 < 0)
        cx1 = 0;
    if (cy1 < 0)
        cy1 = 0;
    if (cx2 > w)
        cx2 = w;
    if (cy2 > h)
        cy2 = h;
    if (cx1 >= cx2 || cy1 >= cy2)
        return false;

    twin_path_t *path = _apps_hello_path(label);
    if (!path)
        return false;

    twin_pixmap_t *pix = widget->window->pixmap;
    twin_coord_t lx = widget->window->client.left + widget->extents.left;
    twin_coord_t ly = widget->window->client.top + widget->extents.top;
    twin_rect_t clip = twin_pixmap_save_clip(pix);
    twin_coord_t ox, oy;
    twin_pixmap_get_origin(pix, &ox, &oy);
    twin_pixmap_reset_clip(pix);
    twin_pixmap_set_origin(pix, 0, 0);
    twin_pixmap_clip(pix, lx + cx1, ly + cy1, lx + cx2, ly + cy2);
    twin_pixmap_set_origin(pix, lx, ly);

    twin_fill(pix, widget->background, TWIN_SOURCE, cx1, cy1, cx2, cy2);
    _twin_path_smove(path, ht->pos[a].x, ht->pos[a].y);
    for (int i = a; i <= b; i++)
        twin_path_ucs4(path, (unsigned char) t[i]);
    twin_paint_path(pix, label->foreground, path);
    twin_path_destroy(path);

    twin_pixmap_restore_clip(pix, clip);
    twin_pixmap_set_origin(pix, ox, oy);

    /* keep the label text for later full repaints */
    memcpy(label->label, t, (size_t) len + 1);
    memcpy(ht->shown, t, (size_t) len + 1);
    return true;
}

static twin_time_t _apps_hello_timeout(twin_time_t maybe_unused now,
                                       void *closure)
{
    apps_hello_time_t *ht = closure;
    twin_label_t *labelb = ht->label;
    time_t secs = time(0);
    char *t = ctime(&secs);

    *strchr(t, '\n') = '\0';
    if (!_apps_hello_update_digits(ht, t)) {
        ht->valid = false;
        twin_label_set(labelb, t, APPS_HELLO_TIME_FG, APPS_HELLO_TIME_SIZE,
                       APPS_HELLO_TIME_STYLE);
    }
    return 1000;
}

void apps_hello_start(twin_screen_t *screen,
                      const char *name,
                      int x,
                      int y,
                      int w,
                      int h)
{
    twin_toplevel_t *top = twin_toplevel_create(
        screen, TWIN_ARGB32, TwinWindowApplication, x, y, w, h, name);
    twin_label_t *labela = twin_label_create(
        &top->box, name, 0xff000080, twin_int_to_fixed(12), TwinStyleRoman);
    twin_widget_t *widget =
        twin_widget_create(&top->box, 0xff800000, 1, 2, 0, 0);
    twin_label_t *labelb =
        twin_label_create(&top->box, name, APPS_HELLO_TIME_FG,
                          APPS_HELLO_TIME_SIZE, APPS_HELLO_TIME_STYLE);
    twin_button_t *button = twin_button_create(
        &top->box, "Button", 0xff800000, twin_int_to_fixed(18),
        TwinStyleBold | TwinStyleOblique);
    twin_widget_set(&labela->widget, 0xc0c0c0c0);
    (void) widget;
    twin_widget_set(&labelb->widget, 0xc0c0c0c0);
    twin_widget_set(&button->label.widget, 0xc0808080);
    twin_toplevel_show(top);
    apps_hello_time.label = labelb;
    apps_hello_time.valid = false;
    twin_set_timeout(_apps_hello_timeout, 1000, &apps_hello_time);
}
