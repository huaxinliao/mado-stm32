/*
 * Twin - A Tiny Window System
 * Copyright (c) 2004 Keith Packard <keithp@keithp.com>
 * Copyright (c) 2024-2025 National Cheng Kung University, Taiwan
 * All rights reserved.
 */

#include <stdlib.h>

#include "twin_private.h"

twin_screen_t *twin_screen_create(twin_coord_t width,
                                  twin_coord_t height,
                                  twin_put_begin_t put_begin,
                                  twin_put_span_t put_span,
                                  void *closure)
{
    static bool closure_tracker_initialized = false;
    twin_screen_t *screen = calloc(1, sizeof(twin_screen_t));
    if (!screen)
        return NULL;

    /* Initialize closure tracking system on first screen creation */
    if (!closure_tracker_initialized) {
        _twin_closure_tracker_init();
        closure_tracker_initialized = true;
    }

    screen->top = 0;
    screen->bottom = 0;
    screen->width = width;
    screen->height = height;
    screen->damage.left = screen->damage.right = 0;
    screen->damage.top = screen->damage.bottom = 0;
    screen->n_damage_rects = 0;
    screen->damaged = NULL;
    screen->damaged_closure = NULL;
    screen->disable = 0;
    screen->background = 0;
    screen->put_begin = put_begin;
    screen->put_span = put_span;
    screen->closure = closure;

    screen->button_x = screen->button_y = -1;
    screen->span_cache = NULL;
    screen->span_cache_width = 0;
    return screen;
}

void twin_screen_destroy(twin_screen_t *screen)
{
    while (screen->bottom)
        twin_pixmap_hide(screen->bottom);
    free(screen->span_cache); /* Free span buffer cache */
    free(screen);
}

void twin_screen_register_damaged(twin_screen_t *screen,
                                  void (*damaged)(void *),
                                  void *closure)
{
    screen->damaged = damaged;
    screen->damaged_closure = closure;
}

void twin_screen_enable_update(twin_screen_t *screen)
{
    if (--screen->disable == 0) {
        if (screen->damage.left < screen->damage.right &&
            screen->damage.top < screen->damage.bottom) {
            if (screen->damaged)
                (*screen->damaged)(screen->damaged_closure);
        }
    }
}

void twin_screen_disable_update(twin_screen_t *screen)
{
    screen->disable++;
}

static inline twin_area_t _rect_area(const twin_rect_t *r)
{
    return (twin_area_t) (r->right - r->left) * (r->bottom - r->top);
}

static inline twin_rect_t _rect_union(const twin_rect_t *a,
                                      const twin_rect_t *b)
{
    twin_rect_t u = {
        .left = min(a->left, b->left),
        .right = max(a->right, b->right),
        .top = min(a->top, b->top),
        .bottom = max(a->bottom, b->bottom),
    };
    return u;
}

static inline bool _rect_contains(const twin_rect_t *outer,
                                  const twin_rect_t *inner)
{
    return outer->left <= inner->left && inner->right <= outer->right &&
           outer->top <= inner->top && inner->bottom <= outer->bottom;
}

void _twin_rect_list_add(twin_rect_t *list, int *n, int max, twin_rect_t r)
{
    for (;;) {
        bool merged = false;
        for (int i = 0; i < *n; i++) {
            twin_rect_t *d = &list[i];
            if (_rect_contains(d, &r))
                return;
            twin_rect_t u = _rect_union(d, &r);
            if (_rect_area(&u) <= _rect_area(d) + _rect_area(&r)) {
                /* Merged: re-insert so it can absorb further neighbors */
                r = u;
                list[i] = list[--*n];
                merged = true;
                break;
            }
        }
        if (merged)
            continue;
        if (*n < max) {
            list[(*n)++] = r;
            return;
        }
        int best = 0;
        twin_area_t best_cost = 0;
        for (int i = 0; i < *n; i++) {
            twin_rect_t u = _rect_union(&list[i], &r);
            twin_area_t cost = _rect_area(&u) - _rect_area(&list[i]);
            if (i == 0 || cost < best_cost) {
                best = i;
                best_cost = cost;
            }
        }
        r = _rect_union(&list[best], &r);
        list[best] = list[--*n];
    }
}

void twin_screen_damage(twin_screen_t *screen,
                        twin_coord_t left,
                        twin_coord_t top,
                        twin_coord_t right,
                        twin_coord_t bottom)
{
    if (left < 0)
        left = 0;
    if (top < 0)
        top = 0;
    if (right > screen->width)
        right = screen->width;
    if (bottom > screen->height)
        bottom = screen->height;

    if (screen->damage.left == screen->damage.right) {
        screen->damage.left = left;
        screen->damage.right = right;
        screen->damage.top = top;
        screen->damage.bottom = bottom;
        screen->n_damage_rects = 0; /* list starts again with the bbox */
    } else {
        if (left < screen->damage.left)
            screen->damage.left = left;
        if (top < screen->damage.top)
            screen->damage.top = top;
        if (screen->damage.right < right)
            screen->damage.right = right;
        if (screen->damage.bottom < bottom)
            screen->damage.bottom = bottom;
    }
    if (left < right && top < bottom)
        _twin_rect_list_add(screen->damage_rects, &screen->n_damage_rects,
                            TWIN_SCREEN_DAMAGE_RECTS,
                            (twin_rect_t){.left = left,
                                          .right = right,
                                          .top = top,
                                          .bottom = bottom});
    if (screen->damaged && !screen->disable)
        (*screen->damaged)(screen->damaged_closure);
}

void twin_screen_resize(twin_screen_t *screen,
                        twin_coord_t width,
                        twin_coord_t height)
{
    screen->width = width;
    screen->height = height;
    twin_screen_damage(screen, 0, 0, screen->width, screen->height);
}

bool twin_screen_damaged(twin_screen_t *screen)
{
    return (screen->damage.left < screen->damage.right &&
            screen->damage.top < screen->damage.bottom);
}

static void twin_screen_span_pixmap(twin_screen_t maybe_unused *screen,
                                    twin_argb32_t *span,
                                    twin_pixmap_t *p,
                                    twin_coord_t y,
                                    twin_coord_t left,
                                    twin_coord_t right,
                                    twin_src_op op16,
                                    twin_src_op op32)
{
    twin_pointer_t dst;
    twin_source_u src;
    twin_coord_t p_left, p_right;

    /* bounds check in y */
    if (y < p->y)
        return;
    if (p->y + p->height <= y)
        return;

    /* bounds check in x */
    p_left = left;
    if (p_left < p->x)
        p_left = p->x;
    p_right = right;
    if (p_right > p->x + p->width)
        p_right = p->x + p->width;
    if (p_left >= p_right)
        return;
    dst.argb32 = span + (p_left - left);
    src.p = twin_pixmap_pointer(p, p_left - p->x, y - p->y);
    if (p->format == TWIN_RGB16)
        op16(dst, src, p_right - p_left);
    else
        op32(dst, src, p_right - p_left);
}

/* Fill span positions [a, b) (screen x; span starts at screen x `left`)
 * with the background, exactly like the original full-row code. */
static void twin_screen_span_background(twin_screen_t *screen,
                                        twin_argb32_t *span,
                                        twin_coord_t y,
                                        twin_coord_t left,
                                        twin_coord_t a,
                                        twin_coord_t b,
                                        twin_src_op bop32)
{
    if (screen->background) {
        twin_pointer_t dst;
        twin_source_u src;
        twin_coord_t p_left, m_left, p_this;
        twin_coord_t p_width = screen->background->width;
        twin_coord_t p_y = y % screen->background->height;

        for (p_left = a; p_left < b; p_left += p_this) {
            dst.argb32 = span + (p_left - left);
            m_left = p_left % p_width;
            p_this = p_width - m_left;
            if (p_left + p_this > b)
                p_this = b - p_left;
            src.p = twin_pixmap_pointer(screen->background, m_left, p_y);
            bop32(dst, src, p_this);
        }
    } else
        memset(span + (a - left), 0xff, (b - a) * sizeof(twin_argb32_t));
}

/* True if pixmap p is fully opaque on row y for screen x in [a, b).
 * (RGB16 pixmaps are composited with a SOURCE operator, i.e. opaque.) */
static bool twin_pixmap_span_opaque(twin_pixmap_t *p,
                                    twin_coord_t y,
                                    twin_coord_t a,
                                    twin_coord_t b)
{
    if (p->format == TWIN_RGB16)
        return true;
    if (p->format != TWIN_ARGB32)
        return false;
    const twin_argb32_t *s = twin_pixmap_pointer(p, a - p->x, y - p->y).argb32;
    twin_coord_t n = b - a;
    while (n >= 8) {
        if ((s[0] & s[1] & s[2] & s[3] & s[4] & s[5] & s[6] & s[7]) <
            0xff000000u)
            return false;
        s += 8;
        n -= 8;
    }
    while (n--)
        if (*s++ < 0xff000000u)
            return false;
    return true;
}

/* Occlusion culling (STM32 port):
 * Each scanline is cut at every window edge, so on each segment a window
 * either covers it completely or not at all.  For each segment we look for
 * the topmost window that is fully opaque there; the background and every
 * window below it are hidden, so compositing starts from that window.
 * Result is bit-identical to compositing everything (an opaque pixel OVER
 * anything is the pixel itself), but stacked opaque windows are no longer
 * blended again and again. */
#define TWIN_SCREEN_MAX_ROW_PIXMAPS 32

/* Re-composite one rectangle and hand it to put_begin / put_span. */
static void twin_screen_update_rect(twin_screen_t *screen,
                                    twin_coord_t left,
                                    twin_coord_t top,
                                    twin_coord_t right,
                                    twin_coord_t bottom)
{
    twin_src_op pop16, pop32, bop32;

    pop16 = _twin_rgb16_source_argb32;
    pop32 = _twin_argb32_over_argb32;
    bop32 = _twin_argb32_source_argb32;

    if (right > screen->width)
        right = screen->width;
    if (bottom > screen->height)
        bottom = screen->height;

    if (left < right && top < bottom) {
        twin_argb32_t *span;
        twin_pixmap_t *p;
        twin_coord_t y;
        twin_coord_t width = right - left;

        /* Reuse cached span buffer if large enough */
        if (screen->span_cache && screen->span_cache_width >= width) {
            span = screen->span_cache;
        } else {
            /* Need larger cache - reallocate */
            twin_argb32_t *new_cache =
                realloc(screen->span_cache, width * sizeof(twin_argb32_t));
            if (!new_cache)
                return;
            screen->span_cache = new_cache;
            screen->span_cache_width = width;
            span = new_cache;
        }

        if (screen->put_begin)
            (*screen->put_begin)(left, top, right, bottom, screen->closure);
        for (y = top; y < bottom; y++) {
            twin_pixmap_t *row_p[TWIN_SCREEN_MAX_ROW_PIXMAPS];
            int n = 0;
            bool culled = true;

            /* pixmaps that touch this row inside [left, right) */
            for (p = screen->bottom; p; p = p->up) {
                if (twin_pixmap_is_iconified(p, y))
                    continue;
                if (y < p->y || y >= p->y + p->height)
                    continue;
                if (p->x >= right || p->x + p->width <= left)
                    continue;
                if (n == TWIN_SCREEN_MAX_ROW_PIXMAPS) {
                    culled = false; /* too many: use the plain path */
                    break;
                }
                row_p[n++] = p;
            }

            if (culled) {
                /* segment boundaries: left, right and every window edge */
                twin_coord_t cut[2 * TWIN_SCREEN_MAX_ROW_PIXMAPS + 2];
                int nc = 0, i, j, k;
                cut[nc++] = left;
                cut[nc++] = right;
                for (i = 0; i < n; i++) {
                    twin_coord_t e[2] = {row_p[i]->x,
                                         row_p[i]->x + row_p[i]->width};
                    for (j = 0; j < 2; j++)
                        if (e[j] > left && e[j] < right)
                            cut[nc++] = e[j];
                }
                for (i = 1; i < nc; i++) { /* insertion sort (small) */
                    twin_coord_t v = cut[i];
                    for (j = i - 1; j >= 0 && cut[j] > v; j--)
                        cut[j + 1] = cut[j];
                    cut[j + 1] = v;
                }

                for (i = 0; i + 1 < nc; i++) {
                    twin_coord_t sa = cut[i], sb = cut[i + 1];
                    int start = -1;
                    if (sa >= sb)
                        continue;
                    for (k = n - 1; k >= 0; k--) {
                        p = row_p[k];
                        if (p->x <= sa && sb <= p->x + p->width &&
                            twin_pixmap_span_opaque(p, y, sa, sb)) {
                            start = k;
                            break;
                        }
                    }
                    if (start < 0)
                        twin_screen_span_background(screen, span, y, left, sa,
                                                    sb, bop32);
                    for (k = start < 0 ? 0 : start; k < n; k++) {
                        p = row_p[k];
                        if (p->x <= sa && sb <= p->x + p->width)
                            twin_screen_span_pixmap(
                                screen, span + (sa - left), p, y, sa, sb,
                                pop16, k == start ? bop32 : pop32);
                    }
                }
            } else {
                twin_screen_span_background(screen, span, y, left, left,
                                            right, bop32);
                for (p = screen->bottom; p; p = p->up) {
                    /* Skip drawing the region of the iconified pixmap. */
                    if (!twin_pixmap_is_iconified(p, y))
                        twin_screen_span_pixmap(screen, span, p, y, left,
                                                right, pop16, pop32);
                }
            }

#if defined(CONFIG_CURSOR)
            if (screen->cursor)
                twin_screen_span_pixmap(screen, span, screen->cursor, y, left,
                                        right, pop16, pop32);
#endif

            (*screen->put_span)(left, y, right, span, screen->closure);
        }
        /* Span buffer is now cached - don't free */
    }
}

void twin_screen_update(twin_screen_t *screen)
{
    twin_rect_t bbox = screen->damage;
    twin_rect_t rects[TWIN_SCREEN_DAMAGE_RECTS];
    int n = screen->n_damage_rects;

    if (screen->disable || bbox.left >= bbox.right || bbox.top >= bbox.bottom)
        return;

    if (n > 1 && n <= TWIN_SCREEN_DAMAGE_RECTS) {
        twin_area_t sum = 0;
        for (int i = 0; i < n; i++) {
            rects[i] = screen->damage_rects[i];
            if (!_rect_contains(&bbox, &rects[i])) {
                n = 0;
                break;
            }
            sum += _rect_area(&rects[i]);
        }
        if (n && sum * 4 > _rect_area(&bbox) * 3)
            n = 0; /* rectangles cover most of the bbox anyway */
    } else
        n = 0;
    if (!n) {
        rects[0] = bbox;
        n = 1;
    }

    /* clear before drawing: drawing code may damage the screen again */
    screen->damage.left = screen->damage.right = 0;
    screen->damage.top = screen->damage.bottom = 0;
    screen->n_damage_rects = 0;

    for (int i = 0; i < n; i++)
        twin_screen_update_rect(screen, rects[i].left, rects[i].top,
                                rects[i].right, rects[i].bottom);
}

void twin_screen_set_active(twin_screen_t *screen, twin_pixmap_t *pixmap)
{
    twin_event_t ev;
    twin_pixmap_t *old = screen->active;
    screen->active = pixmap;
    if (old) {
        ev.kind = TwinEventDeactivate;
        twin_pixmap_dispatch(old, &ev);
    }
    if (pixmap) {
        ev.kind = TwinEventActivate;
        twin_pixmap_dispatch(pixmap, &ev);
    }
}

twin_pixmap_t *twin_screen_get_active(twin_screen_t *screen)
{
    return screen->active;
}

void twin_screen_set_background(twin_screen_t *screen, twin_pixmap_t *pixmap)
{
    if (screen->background)
        twin_pixmap_destroy(screen->background);
    screen->background = pixmap;
    twin_screen_damage(screen, 0, 0, screen->width, screen->height);
}

twin_pixmap_t *twin_screen_get_background(twin_screen_t *screen)
{
    return screen->background;
}

#if defined(CONFIG_CURSOR)
static void twin_screen_damage_cursor(twin_screen_t *screen)
{
    twin_screen_damage(screen, screen->cursor->x, screen->cursor->y,
                       screen->cursor->x + screen->cursor->width,
                       screen->cursor->y + screen->cursor->height);
}

void twin_screen_set_cursor(twin_screen_t *screen,
                            twin_pixmap_t *pixmap,
                            twin_fixed_t hotspot_x,
                            twin_fixed_t hotspot_y)
{
    twin_screen_disable_update(screen);

    if (screen->cursor)
        twin_screen_damage_cursor(screen);

    screen->cursor = pixmap;
    screen->curs_hx = hotspot_x;
    screen->curs_hy = hotspot_y;
    if (pixmap) {
        pixmap->x = screen->curs_x - hotspot_x;
        pixmap->y = screen->curs_y - hotspot_y;
        twin_screen_damage_cursor(screen);
    }

    twin_screen_enable_update(screen);
}

static void twin_screen_update_cursor(twin_screen_t *screen,
                                      twin_coord_t x,
                                      twin_coord_t y)
{
    twin_screen_disable_update(screen);

    if (screen->cursor)
        twin_screen_damage_cursor(screen);

    screen->curs_x = x;
    screen->curs_y = y;

    if (screen->cursor) {
        screen->cursor->x = screen->curs_x - screen->curs_hx;
        screen->cursor->y = screen->curs_y - screen->curs_hy;
        twin_screen_damage_cursor(screen);
    }

    twin_screen_enable_update(screen);
}
#endif /* CONFIG_CURSOR */

static void _twin_adj_mouse_evt(twin_event_t *event,
                                const twin_pixmap_t *pixmap)
{
    event->u.pointer.x = event->u.pointer.screen_x - pixmap->x;
    event->u.pointer.y = event->u.pointer.screen_y - pixmap->y;
}

bool twin_screen_dispatch(twin_screen_t *screen, twin_event_t *event)
{
    twin_pixmap_t *pixmap, *ntarget;

    if (screen->event_filter && screen->event_filter(screen, event))
        return true;

    switch (event->kind) {
    case TwinEventMotion:
    case TwinEventButtonDown:
    case TwinEventButtonUp:
#if defined(CONFIG_CURSOR)
        /* update mouse cursor */
        twin_screen_update_cursor(screen, event->u.pointer.screen_x,
                                  event->u.pointer.screen_y);
#endif

        /* if target is tracking the mouse, check for mouse up, if not,
         * just pass the event along
         */
        pixmap = screen->target;
        if (screen->clicklock && event->kind != TwinEventButtonUp)
            goto mouse_passup;

        /* if event is mouse up, stop tracking if any */
        if (event->kind == TwinEventButtonUp)
            screen->clicklock = 0;

        /* check who the mouse is over now */
        for (ntarget = screen->top; ntarget; ntarget = ntarget->down)
            if (twin_window_valid_range(ntarget->window,
                                        event->u.pointer.screen_x,
                                        event->u.pointer.screen_y))
                break;

        /* ah, somebody new ... send leave/enter events and set new target */
        if (pixmap != ntarget) {
            twin_event_t evt;

            if (pixmap) {
                evt = *event;
                evt.kind = TwinEventLeave;
                _twin_adj_mouse_evt(&evt, pixmap);
                twin_pixmap_dispatch(pixmap, &evt);
            }

            pixmap = screen->target = ntarget;

            if (pixmap) {
                evt = *event;
                _twin_adj_mouse_evt(&evt, pixmap);
                evt.kind = TwinEventEnter;
                twin_pixmap_dispatch(pixmap, &evt);
            }
        }

        /* check for new click locking */
        if (pixmap && event->kind == TwinEventButtonDown)
            screen->clicklock = 1;

    mouse_passup:
        /* adjust event to pixmap coordinates before passing up */
        if (pixmap)
            _twin_adj_mouse_evt(event, pixmap);
        break;

    case TwinEventKeyDown:
    case TwinEventKeyUp:
    case TwinEventUcs4:
        pixmap = screen->active;
        break;

    default:
        pixmap = NULL;
        break;
    }
    if (pixmap)
        return twin_pixmap_dispatch(pixmap, event);
    return false;
}
