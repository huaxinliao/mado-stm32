/*
 * STM32F469I-Discovery backend for mado (twin)
 *
 * Rendering path:
 *   twin_screen_update() composites background + every window, one scanline
 *   at a time, and hands each finished scanline to stm32_put_span().
 *   put_span copies that scanline into a full-screen shadow buffer
 *   (800x480 ARGB8888, allocated from the SDRAM heap).  When the update is
 *   finished, only the damaged rectangle is pushed to the LTDC framebuffer
 *   with DMA2D, so the panel never shows a half-drawn frame.
 *   mado keeps up to TWIN_SCREEN_DAMAGE_RECTS separate damage rectangles
 *   (e.g. the clock's second hand and the Hello text), so small changes far
 *   apart are composited and copied separately instead of as one big box.
 *
 *   If the shadow buffer cannot be allocated we fall back to writing the
 *   scanlines straight into the LTDC framebuffer.
 *
 * Window drag acceleration (DMA2D):
 *   While a window is being dragged, re-compositing it on the CPU every step
 *   is the bottleneck (it is mostly semi-transparent, ~50k blends per step).
 *   Instead, during a drag:
 *     - the shadow buffer holds the screen WITHOUT the dragged window
 *       ("under" image); only regions whose content really changes (e.g. the
 *       clock ticking in another window) are re-composited by the CPU;
 *     - the dragged window is converted once to straight (non-premultiplied)
 *       alpha, because the F4 DMA2D blender expects straight alpha;
 *     - each step, DMA2D copies "under" to the LCD where the window was, and
 *       blends the window over "under" directly into the LCD at its new
 *       position.  The CPU does almost nothing.
 *   When the finger is lifted the window area is re-composited by mado
 *   exactly as before, so the final image is pixel-identical to the normal
 *   path.  (While moving, DMA2D rounding may differ by 1-2 levels.)
 *   Set twin_stm32_drag_accel = 0 to disable it.
 *
 * Time:
 *   mado (timeout.c, clock / hello apps) uses gettimeofday()/time().
 *   With --specs=nosys.specs newlib's _gettimeofday is a stub that returns -1
 *   and leaves the struct uninitialised, so all twin timeouts were random.
 *   _gettimeofday() below is backed by HAL_GetTick().
 */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

#include <twin.h>
#include "main.h"
#include "twin_private.h"

#define PRIV(x) ((twin_stm32_priv_t *) ((twin_context_t *) (x))->priv)

/* LTDC framebuffer size, set by main.c before twin_create().  0 = use the
 * size passed to twin_create().  The pixels always go to LAYER0_ADDRESS. */
int twin_framebuffer_width = 0;
int twin_framebuffer_height = 0;

/* Rectangle [x1,x2) x [y1,y2); empty when x1 >= x2 || y1 >= y2. */
typedef struct {
    int x1, y1, x2, y2;
} stm32_rect_t;

typedef struct {
    bool first_run;
    uint32_t *shadow; /* full-screen ARGB8888 shadow buffer, may be NULL */
    int fb_width;     /* LTDC line pitch in pixels */
    int fb_height;
    int dirty_x1, dirty_y1, dirty_x2, dirty_y2;
    bool flush_rects; /* normal frame: copy each finished rect to the LCD */

    /* --- DMA2D drag acceleration --- */
    bool drag;                 /* fast path active */
    twin_pixmap_t *drag_pix;   /* window being dragged (always screen->top) */
    uint32_t *straight;        /* drag_pix in straight alpha (SDRAM heap) */
    int straight_w, straight_h;
    stm32_rect_t shown;        /* where drag_pix is on the LCD (screen) */
    stm32_rect_t under_dirty;  /* other pixmaps' content changes (screen) */
    stm32_rect_t drag_dirty;   /* drag_pix content changes (pixmap coords) */
    twin_pixmap_t *last_top;   /* top pixmap at the last normal frame */
    stm32_rect_t last_top_rect;
} twin_stm32_priv_t;

/* 1 = accelerate window dragging with DMA2D (default), 0 = CPU only. */
int twin_stm32_drag_accel = 1;
/* statistics: frames drawn by the DMA2D drag path (handy in a debugger) */
unsigned long twin_stm32_drag_frames = 0;

static twin_stm32_priv_t *g_priv; /* for the pixmap damage hook */

static DMA2D_HandleTypeDef hdma2d_twin;

/* Scanline buffer used by twin_screen_update() for compositing.
 * Every window pixel is blended into this line, so it is the most
 * accessed memory while dragging.  Put it in the 64 KB CCM RAM
 * (zero wait-state, CPU-only, not shared with LTDC/DMA2D) instead of
 * letting mado realloc() it from the SDRAM heap. */
#define TWIN_SPAN_MAX 800
#if defined(__arm__)
static twin_argb32_t span_buf[TWIN_SPAN_MAX]
    __attribute__((section(".ccmram"), aligned(4)));
#else
static twin_argb32_t span_buf[TWIN_SPAN_MAX];
#endif

/* ------------------------------------------------------------------------ */
/* Time source for newlib (gettimeofday / time / localtime)                 */
/* ------------------------------------------------------------------------ */

static time_t boot_epoch = 0;

static int month_from_str(const char *m)
{
    static const char names[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    for (int i = 0; i < 12; i++)
        if (!strncmp(m, names + i * 3, 3))
            return i;
    return 0;
}

/* Use the firmware build time as "now" at boot so the clock shows something
 * sensible without an RTC. */
static void init_boot_epoch(void)
{
    const char *d = __DATE__; /* "Sep 30 2026" */
    const char *t = __TIME__; /* "23:30:00" */
    struct tm tm;
    memset(&tm, 0, sizeof(tm));
    tm.tm_mon = month_from_str(d);
    tm.tm_mday = atoi(d + 4);
    tm.tm_year = atoi(d + 7) - 1900;
    tm.tm_hour = atoi(t);
    tm.tm_min = atoi(t + 3);
    tm.tm_sec = atoi(t + 6);
    boot_epoch = mktime(&tm);
    if (boot_epoch == (time_t) -1)
        boot_epoch = 0;
}

int _gettimeofday(struct timeval *tv, void *tz)
{
    (void) tz;
    if (!tv)
        return 0;
    uint32_t ms = HAL_GetTick();
    tv->tv_sec = boot_epoch + (time_t) (ms / 1000U);
    tv->tv_usec = (suseconds_t) ((ms % 1000U) * 1000U);
    return 0;
}

/* ------------------------------------------------------------------------ */
/* DMA2D helpers (each falls back to the CPU if DMA2D reports an error)     */
/* ------------------------------------------------------------------------ */

#define ADDR(p) ((uint32_t) (uintptr_t) (p))

/* Copy a w x h block. Pointers are at the block's top-left pixel; pitches in
 * pixels. */
static void dma2d_copy(const uint32_t *src,
                       int src_pitch,
                       uint32_t *dst,
                       int dst_pitch,
                       int w,
                       int h)
{
    if (w <= 0 || h <= 0)
        return;

    hdma2d_twin.Instance = DMA2D;
    hdma2d_twin.Init.Mode = DMA2D_M2M;
    hdma2d_twin.Init.ColorMode = DMA2D_ARGB8888;
    hdma2d_twin.Init.OutputOffset = dst_pitch - w;
    hdma2d_twin.LayerCfg[1].InputOffset = src_pitch - w;
    hdma2d_twin.LayerCfg[1].InputColorMode = DMA2D_INPUT_ARGB8888;
    hdma2d_twin.LayerCfg[1].AlphaMode = DMA2D_NO_MODIF_ALPHA;
    hdma2d_twin.LayerCfg[1].InputAlpha = 0xFF;

    if (HAL_DMA2D_Init(&hdma2d_twin) == HAL_OK &&
        HAL_DMA2D_ConfigLayer(&hdma2d_twin, 1) == HAL_OK &&
        HAL_DMA2D_Start(&hdma2d_twin, ADDR(src), ADDR(dst), w, h) == HAL_OK) {
        /* A full 800x480 copy takes a few ms; give it plenty of time so we
         * never re-init DMA2D while a transfer is still running. */
        HAL_DMA2D_PollForTransfer(&hdma2d_twin, 200);
        return;
    }

    /* DMA2D failed: CPU copy fallback */
    for (int row = 0; row < h; row++)
        memcpy(dst + row * dst_pitch, src + row * src_pitch, (size_t) w * 4U);
}

/* dst = fg OVER bg, with fg in STRAIGHT (non-premultiplied) alpha, which is
 * what the STM32F4 DMA2D blender implements:
 *   a_mult = a_fg * a_bg / 255
 *   a_out  = a_fg + a_bg - a_mult
 *   c_out  = (c_fg * a_fg + c_bg * a_bg - c_bg * a_mult) / a_out
 */
static void dma2d_blend(const uint32_t *fg,
                        int fg_pitch,
                        const uint32_t *bg,
                        int bg_pitch,
                        uint32_t *dst,
                        int dst_pitch,
                        int w,
                        int h)
{
    if (w <= 0 || h <= 0)
        return;

    hdma2d_twin.Instance = DMA2D;
    hdma2d_twin.Init.Mode = DMA2D_M2M_BLEND;
    hdma2d_twin.Init.ColorMode = DMA2D_ARGB8888;
    hdma2d_twin.Init.OutputOffset = dst_pitch - w;
    /* layer 1 = foreground (the dragged window) */
    hdma2d_twin.LayerCfg[1].InputOffset = fg_pitch - w;
    hdma2d_twin.LayerCfg[1].InputColorMode = DMA2D_INPUT_ARGB8888;
    hdma2d_twin.LayerCfg[1].AlphaMode = DMA2D_NO_MODIF_ALPHA;
    hdma2d_twin.LayerCfg[1].InputAlpha = 0xFF;
    /* layer 0 = background (screen without the dragged window) */
    hdma2d_twin.LayerCfg[0].InputOffset = bg_pitch - w;
    hdma2d_twin.LayerCfg[0].InputColorMode = DMA2D_INPUT_ARGB8888;
    hdma2d_twin.LayerCfg[0].AlphaMode = DMA2D_NO_MODIF_ALPHA;
    hdma2d_twin.LayerCfg[0].InputAlpha = 0xFF;

    if (HAL_DMA2D_Init(&hdma2d_twin) == HAL_OK &&
        HAL_DMA2D_ConfigLayer(&hdma2d_twin, 0) == HAL_OK &&
        HAL_DMA2D_ConfigLayer(&hdma2d_twin, 1) == HAL_OK &&
        HAL_DMA2D_BlendingStart(&hdma2d_twin, ADDR(fg), ADDR(bg), ADDR(dst), w,
                                h) == HAL_OK) {
        HAL_DMA2D_PollForTransfer(&hdma2d_twin, 200);
        return;
    }

    /* DMA2D failed: same formula on the CPU */
    for (int row = 0; row < h; row++) {
        const uint32_t *f = fg + row * fg_pitch;
        const uint32_t *b = bg + row * bg_pitch;
        uint32_t *d = dst + row * dst_pitch;
        for (int x = 0; x < w; x++) {
            uint32_t fp = f[x], bp = b[x];
            uint32_t fa = fp >> 24, ba = bp >> 24;
            uint32_t am = (fa * ba + 127) / 255;
            uint32_t ao = fa + ba - am;
            uint32_t out = ao << 24;
            if (ao) {
                for (int sh = 0; sh < 24; sh += 8) {
                    uint32_t fc = (fp >> sh) & 0xff, bc = (bp >> sh) & 0xff;
                    uint32_t c = (fc * fa + bc * ba - bc * am + ao / 2) / ao;
                    out |= (c > 255 ? 255 : c) << sh;
                }
            }
            d[x] = out;
        }
    }
}

/* ------------------------------------------------------------------------ */
/* rectangles                                                               */
/* ------------------------------------------------------------------------ */

static const stm32_rect_t RECT_EMPTY = {0, 0, 0, 0};

static inline bool r_empty(stm32_rect_t r)
{
    return r.x1 >= r.x2 || r.y1 >= r.y2;
}
static inline int imin(int a, int b)
{
    return a < b ? a : b;
}
static inline int imax(int a, int b)
{
    return a > b ? a : b;
}
static stm32_rect_t r_union(stm32_rect_t a, stm32_rect_t b)
{
    if (r_empty(a))
        return b;
    if (r_empty(b))
        return a;
    return (stm32_rect_t){imin(a.x1, b.x1), imin(a.y1, b.y1),
                          imax(a.x2, b.x2), imax(a.y2, b.y2)};
}
static stm32_rect_t r_isect(stm32_rect_t a, stm32_rect_t b)
{
    stm32_rect_t r = {imax(a.x1, b.x1), imax(a.y1, b.y1), imin(a.x2, b.x2),
                      imin(a.y2, b.y2)};
    return r_empty(r) ? RECT_EMPTY : r;
}
static bool r_contains(stm32_rect_t outer, stm32_rect_t inner)
{
    return r_empty(inner) ||
           (inner.x1 >= outer.x1 && inner.y1 >= outer.y1 &&
            inner.x2 <= outer.x2 && inner.y2 <= outer.y2);
}
static bool r_equal(stm32_rect_t a, stm32_rect_t b)
{
    return a.x1 == b.x1 && a.y1 == b.y1 && a.x2 == b.x2 && a.y2 == b.y2;
}
static stm32_rect_t r_of_pixmap(const twin_pixmap_t *p)
{
    return (stm32_rect_t){p->x, p->y, p->x + p->width, p->y + p->height};
}

/* ------------------------------------------------------------------------ */
/* drag acceleration                                                        */
/* ------------------------------------------------------------------------ */

/* Called by mado (pixmap.c) whenever a pixmap's content is damaged. */
static void stm32_pixmap_damaged(twin_pixmap_t *pix,
                                 twin_coord_t left,
                                 twin_coord_t top,
                                 twin_coord_t right,
                                 twin_coord_t bottom)
{
    twin_stm32_priv_t *priv = g_priv;
    if (!priv)
        return;
    stm32_rect_t r = {left, top, right, bottom};
    if (pix == priv->drag_pix)
        priv->drag_dirty = r_union(priv->drag_dirty, r);
    else
        priv->under_dirty =
            r_union(priv->under_dirty, (stm32_rect_t){left + pix->x,
                                                      top + pix->y,
                                                      right + pix->x,
                                                      bottom + pix->y});
}

/* 65536 * 255 / a, for premultiplied -> straight conversion */
static uint32_t unpremul_tab[256];

static void unpremul_init(void)
{
    if (unpremul_tab[1])
        return;
    for (int a = 1; a < 256; a++)
        unpremul_tab[a] = (255u * 65536u + a / 2) / a;
}

/* Convert rectangle r (pixmap coordinates) of pix into priv->straight. */
static void drag_convert(twin_stm32_priv_t *priv, stm32_rect_t r)
{
    twin_pixmap_t *pix = priv->drag_pix;
    r = r_isect(r, (stm32_rect_t){0, 0, pix->width, pix->height});
    for (int y = r.y1; y < r.y2; y++) {
        const uint32_t *s =
            (const uint32_t *) (pix->p.b + (size_t) y * pix->stride);
        uint32_t *d = priv->straight + (size_t) y * priv->straight_w;
        for (int x = r.x1; x < r.x2; x++) {
            uint32_t px = s[x];
            uint32_t a = px >> 24;
            if (a == 255 || a == 0) {
                d[x] = a ? px : 0;
            } else {
                uint32_t f = unpremul_tab[a];
                uint32_t rr = (((px >> 16) & 0xff) * f + 0x8000) >> 16;
                uint32_t gg = (((px >> 8) & 0xff) * f + 0x8000) >> 16;
                uint32_t bb = ((px & 0xff) * f + 0x8000) >> 16;
                if (rr > 255)
                    rr = 255;
                if (gg > 255)
                    gg = 255;
                if (bb > 255)
                    bb = 255;
                d[x] = (a << 24) | (rr << 16) | (gg << 8) | bb;
            }
        }
    }
}

/* Re-composite rectangle r (screen coords) into the shadow buffer with every
 * pixmap except the dragged one (which is screen->top). */
static void drag_render_under(twin_context_t *ctx, stm32_rect_t r)
{
    twin_screen_t *screen = ctx->screen;
    twin_pixmap_t *pix = PRIV(ctx)->drag_pix;
    twin_pixmap_t *below = pix->down;

    if (r_empty(r))
        return;

    /* temporarily take the dragged window off the top of the stack */
    screen->top = below;
    if (below)
        below->up = NULL;
    else
        screen->bottom = NULL;

    twin_rect_t saved = screen->damage;
    int saved_n = screen->n_damage_rects;
    twin_rect_t saved_rects[TWIN_SCREEN_DAMAGE_RECTS];
    memcpy(saved_rects, screen->damage_rects, sizeof(saved_rects));
    screen->damage.left = r.x1;
    screen->damage.top = r.y1;
    screen->damage.right = r.x2;
    screen->damage.bottom = r.y2;
    screen->n_damage_rects = 0; /* draw exactly r */
    twin_screen_update(screen); /* -> stm32_put_span -> shadow */
    screen->damage = saved;
    screen->n_damage_rects = saved_n;
    memcpy(screen->damage_rects, saved_rects, sizeof(saved_rects));

    if (below)
        below->up = pix;
    else
        screen->bottom = pix;
    screen->top = pix;
}

static void drag_stop(twin_context_t *ctx)
{
    twin_stm32_priv_t *priv = PRIV(ctx);
    if (!priv->drag)
        return;
    /* LCD shows the DMA2D-blended window at `shown`, and the shadow does
     * not contain it at all: let mado re-composite that area exactly. */
    if (!r_empty(priv->shown))
        twin_screen_damage(ctx->screen, priv->shown.x1, priv->shown.y1,
                           priv->shown.x2, priv->shown.y2);
    free(priv->straight);
    priv->straight = NULL;
    priv->drag = false;
    priv->drag_pix = NULL;
    priv->drag_dirty = RECT_EMPTY;
    /* under_dirty is kept: it is part of screen->damage anyway */
}

/* Is a window being dragged right now, in a state the fast path supports? */
static bool drag_possible(twin_context_t *ctx)
{
    twin_stm32_priv_t *priv = PRIV(ctx);
    twin_screen_t *screen = ctx->screen;
    twin_pixmap_t *pix = screen->top;
    return twin_stm32_drag_accel && priv->shadow && screen->button_x >= 0 &&
           pix && pix == screen->target && pix->window &&
           pix->format == TWIN_ARGB32 && !screen->disable &&
           screen->width == priv->fb_width &&
           screen->height == priv->fb_height;
}

/* Try to handle this frame with the DMA2D drag path.
 * Returns false if the normal path must be used. */
static bool drag_frame(twin_context_t *ctx)
{
    twin_stm32_priv_t *priv = PRIV(ctx);
    twin_screen_t *screen = ctx->screen;
    twin_pixmap_t *pix = screen->top;
    const stm32_rect_t scr = {0, 0, priv->fb_width, priv->fb_height};

    if (!drag_possible(ctx) || (priv->drag && pix != priv->drag_pix)) {
        drag_stop(ctx);
        return false;
    }

    stm32_rect_t now = r_of_pixmap(pix);

    if (!priv->drag) {
        /* start only once the window has actually moved away from where the
         * last normal frame drew it */
        if (priv->last_top != pix || r_equal(priv->last_top_rect, now))
            return false;
        priv->straight = malloc((size_t) pix->width * pix->height * 4U);
        if (!priv->straight)
            return false;
        unpremul_init();
        priv->straight_w = pix->width;
        priv->straight_h = pix->height;
        priv->drag_pix = pix;
        priv->drag = true;
        priv->shown = priv->last_top_rect;
        /* the shadow still contains the window at its old place */
        priv->under_dirty = r_union(priv->under_dirty, priv->last_top_rect);
        priv->drag_dirty = (stm32_rect_t){0, 0, pix->width, pix->height};
    }

    /* Every bit of screen damage must be explained by the move or by content
     * changes we were told about; otherwise use the normal path. */
    stm32_rect_t dd_screen = priv->drag_dirty;
    if (!r_empty(dd_screen)) {
        dd_screen.x1 += now.x1;
        dd_screen.x2 += now.x1;
        dd_screen.y1 += now.y1;
        dd_screen.y2 += now.y1;
    }
    stm32_rect_t known = r_union(r_union(priv->shown, now),
                                 r_union(priv->under_dirty, dd_screen));
    stm32_rect_t dmg = {screen->damage.left, screen->damage.top,
                        screen->damage.right, screen->damage.bottom};
    if (!r_contains(known, dmg) || pix->width != priv->straight_w ||
        pix->height != priv->straight_h) {
        drag_stop(ctx);
        return false;
    }

    /* 1. CPU: re-composite "under" only where other windows changed */
    stm32_rect_t ud = r_isect(priv->under_dirty, scr);
    drag_render_under(ctx, ud);

    /* 2. CPU: refresh the straight-alpha copy where the window changed */
    if (!r_empty(priv->drag_dirty))
        drag_convert(priv, priv->drag_dirty);

    /* 3. DMA2D: restore "under" where the window was (and where under
     *    changed), outside of the window's new rectangle */
    uint32_t *fb = (uint32_t *) LAYER0_ADDRESS;
    const int pitch = priv->fb_width;
    stm32_rect_t n = r_isect(now, scr);
    stm32_rect_t u = r_isect(r_union(priv->shown, ud), scr);
    if (!r_empty(u)) {
        stm32_rect_t band[4];
        if (r_empty(n)) {
            band[0] = u;
            band[1] = band[2] = band[3] = RECT_EMPTY;
        } else {
            band[0] = (stm32_rect_t){u.x1, u.y1, u.x2, imin(u.y2, n.y1)};
            band[1] = (stm32_rect_t){u.x1, imax(u.y1, n.y2), u.x2, u.y2};
            int my1 = imax(u.y1, n.y1), my2 = imin(u.y2, n.y2);
            band[2] = (stm32_rect_t){u.x1, my1, imin(u.x2, n.x1), my2};
            band[3] = (stm32_rect_t){imax(u.x1, n.x2), my1, u.x2, my2};
        }
        for (int i = 0; i < 4; i++) {
            stm32_rect_t b = band[i];
            if (r_empty(b))
                continue;
            size_t off = (size_t) b.y1 * pitch + b.x1;
            dma2d_copy(priv->shadow + off, pitch, fb + off, pitch, b.x2 - b.x1,
                       b.y2 - b.y1);
        }
    }

    /* 4. DMA2D: window OVER under -> LCD, at the new position */
    if (!r_empty(n)) {
        size_t off = (size_t) n.y1 * pitch + n.x1;
        const uint32_t *fg = priv->straight +
                             (size_t) (n.y1 - now.y1) * priv->straight_w +
                             (n.x1 - now.x1);
        dma2d_blend(fg, priv->straight_w, priv->shadow + off, pitch, fb + off,
                    pitch, n.x2 - n.x1, n.y2 - n.y1);
    }

    priv->shown = now;
    priv->under_dirty = RECT_EMPTY;
    priv->drag_dirty = RECT_EMPTY;
    twin_stm32_drag_frames++;
    screen->damage.left = screen->damage.right = 0;
    screen->damage.top = screen->damage.bottom = 0;
    screen->n_damage_rects = 0;
    return true;
}

/* ------------------------------------------------------------------------ */
/* twin screen callbacks                                                    */
/* ------------------------------------------------------------------------ */

/* Copy the finished dirty rectangle from the shadow buffer to the LCD. */
static void stm32_flush_dirty(twin_stm32_priv_t *priv)
{
    if (!priv->shadow)
        return;
    int x1 = priv->dirty_x1 < 0 ? 0 : priv->dirty_x1;
    int y1 = priv->dirty_y1 < 0 ? 0 : priv->dirty_y1;
    int x2 = priv->dirty_x2 > priv->fb_width ? priv->fb_width : priv->dirty_x2;
    int y2 =
        priv->dirty_y2 > priv->fb_height ? priv->fb_height : priv->dirty_y2;
    if (x2 > x1 && y2 > y1) {
        size_t off = (size_t) y1 * priv->fb_width + x1;
        dma2d_copy(priv->shadow + off, priv->fb_width,
                   (uint32_t *) LAYER0_ADDRESS + off, priv->fb_width, x2 - x1,
                   y2 - y1);
    }
    priv->dirty_x2 = priv->dirty_y2 = 0;
    priv->dirty_x1 = priv->dirty_y1 = 0;
}

/* twin_screen_update() calls this once per damage rectangle. */
static void stm32_put_begin(twin_coord_t left,
                            twin_coord_t top,
                            twin_coord_t right,
                            twin_coord_t bottom,
                            void *closure)
{
    twin_stm32_priv_t *priv = PRIV(closure);
    if (priv->flush_rects)
        stm32_flush_dirty(priv); /* previous rectangle is finished */
    priv->dirty_x1 = left;
    priv->dirty_y1 = top;
    priv->dirty_x2 = right;
    priv->dirty_y2 = bottom;
}

/* One composited scanline [left, right) at row `top`.
 * NOTE: `right` is exclusive (see twin_screen_update: width = right - left). */
static void stm32_put_span(twin_coord_t left,
                           twin_coord_t top,
                           twin_coord_t right,
                           twin_argb32_t *pixels,
                           void *closure)
{
    twin_stm32_priv_t *priv = PRIV(closure);

    if (top < 0 || top >= priv->fb_height)
        return;
    if (left < 0) {
        pixels += -left;
        left = 0;
    }
    if (right > priv->fb_width)
        right = priv->fb_width;
    if (right <= left)
        return;

    uint32_t *base = priv->shadow ? priv->shadow : (uint32_t *) LAYER0_ADDRESS;
    memcpy(base + (uint32_t) top * priv->fb_width + left, pixels,
           (size_t) (right - left) * sizeof(uint32_t));
}

static bool twin_stm32_work(void *closure)
{
    twin_context_t *ctx = (twin_context_t *) closure;
    twin_stm32_priv_t *priv = PRIV(ctx);
    twin_screen_t *screen = ctx->screen;

    if (priv->first_run) {
        priv->first_run = false;
        twin_screen_damage(screen, 0, 0, screen->width, screen->height);
    }

    /* Finger lifted (or acceleration switched off) without any other change:
     * finish the drag, which re-composites the window area exactly. */
    if (priv->drag &&
        (!drag_possible(ctx) || screen->top != priv->drag_pix))
        drag_stop(ctx);

    if (!twin_screen_damaged(screen))
        return true;

    if (drag_frame(ctx))
        return true;

    priv->dirty_x2 = priv->dirty_y2 = 0;
    priv->dirty_x1 = priv->dirty_y1 = 0;

    /* mado may composite several separate damage rectangles; each one is
     * copied to the LCD as soon as it is finished (synchronous DMA2D). */
    priv->flush_rects = true;
    twin_screen_update(screen);
    stm32_flush_dirty(priv);
    priv->flush_rects = false;

    /* remember what is on top, so a drag can start from here */
    priv->last_top = screen->top;
    priv->last_top_rect = screen->top ? r_of_pixmap(screen->top) : RECT_EMPTY;
    priv->under_dirty = RECT_EMPTY;
    priv->drag_dirty = RECT_EMPTY;
    return true;
}

/* ------------------------------------------------------------------------ */
/* backend entry points                                                     */
/* ------------------------------------------------------------------------ */

static twin_context_t *stm32_init(int width, int height)
{
    if (!boot_epoch)
        init_boot_epoch();

    twin_context_t *ctx = calloc(1, sizeof(*ctx));
    if (!ctx)
        return NULL;
    ctx->priv = calloc(1, sizeof(twin_stm32_priv_t));
    if (!ctx->priv) {
        free(ctx);
        return NULL;
    }

    twin_stm32_priv_t *priv = PRIV(ctx);
    priv->first_run = true;
    priv->fb_width = twin_framebuffer_width ? twin_framebuffer_width : width;
    priv->fb_height = twin_framebuffer_height ? twin_framebuffer_height
                                              : height;

    /* 800*480*4 = 1.5 MB, comes from the SDRAM heap (enable_sdram_heap()). */
    priv->shadow =
        malloc((size_t) priv->fb_width * priv->fb_height * sizeof(uint32_t));
    if (priv->shadow)
        memset(priv->shadow, 0, (size_t) priv->fb_width * priv->fb_height * 4U);

    ctx->screen = twin_screen_create(width, height, stm32_put_begin,
                                     stm32_put_span, ctx);
    if (!ctx->screen) {
        free(priv->shadow);
        free(ctx->priv);
        free(ctx);
        return NULL;
    }
    if (width <= TWIN_SPAN_MAX) {
        ctx->screen->span_cache = span_buf;
        ctx->screen->span_cache_width = TWIN_SPAN_MAX;
    }
    g_priv = priv;
    _twin_pixmap_damage_hook = stm32_pixmap_damaged;
    twin_set_work(twin_stm32_work, TWIN_WORK_REDISPLAY, ctx);
    return ctx;
}

static void stm32_configure(twin_context_t *ctx)
{
    (void) ctx;
}

/* Input is fed from main.c (touch polling), so poll just keeps running. */
static bool stm32_poll(twin_context_t *ctx)
{
    (void) ctx;
    return true;
}

static void stm32_start(twin_context_t *ctx,
                        void (*init_callback)(twin_context_t *))
{
    if (init_callback)
        init_callback(ctx);
}

static void stm32_exit(twin_context_t *ctx)
{
    if (!ctx)
        return;
    if (ctx->screen) {
        if (ctx->screen->span_cache == span_buf)
            ctx->screen->span_cache = NULL; /* static, not malloc'd */
        twin_screen_destroy(ctx->screen);
    }
    if (g_priv == PRIV(ctx)) {
        _twin_pixmap_damage_hook = NULL;
        g_priv = NULL;
    }
    if (ctx->priv) {
        free(PRIV(ctx)->shadow);
        free(PRIV(ctx)->straight);
    }
    free(ctx->priv);
    free(ctx);
}

const twin_backend_t g_twin_backend = {
    .init = stm32_init,
    .configure = stm32_configure,
    .poll = stm32_poll,
    .start = stm32_start,
    .exit = stm32_exit,
};
