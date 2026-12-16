/*
 * Twin - A Tiny Window System
 * Copyright (c) 2024 National Cheng Kung University, Taiwan
 * All rights reserved.
 */

#include <stdio.h>
#include <stdlib.h>
#include <twin.h>

#include "ff.h"
#include "lodepng.h"

/*
 * Load a PNG from the SD card (FatFs) into a twin pixmap.
 *
 * Only TWIN_ARGB32 is supported.  The whole file is read into memory and
 * decoded with lodepng; the pixels are copied into a pixmap of the image's
 * size with premultiplied colours, which is what twin's ARGB32 expects.
 * Both temporary buffers are freed before returning.
 */
twin_pixmap_t *_twin_png_to_pixmap(const char *filepath, twin_format_t fmt)
{
    FIL file;
    UINT bytesread = 0;
    uint8_t *png = NULL, *rgba = NULL;
    unsigned width = 0, height = 0;
    twin_pixmap_t *pix = NULL;

    if (fmt != TWIN_ARGB32)
        return NULL;

    if (f_open(&file, filepath, FA_READ) != FR_OK) {
        printf("PNG: open %s failed\n", filepath);
        return NULL;
    }
    DWORD filesize = f_size(&file);
    png = malloc(filesize ? filesize : 1);
    if (!png) {
        printf("PNG: malloc(%lu) failed\n", (unsigned long) filesize);
        f_close(&file);
        return NULL;
    }
    FRESULT res = f_read(&file, png, filesize, &bytesread);
    f_close(&file);
    if (res != FR_OK || bytesread != filesize) {
        printf("PNG: read failed (%d)\n", res);
        free(png);
        return NULL;
    }

    unsigned err = lodepng_decode32(&rgba, &width, &height, png, filesize);
    free(png); /* compressed data no longer needed */
    if (err) {
        printf("PNG decode error %u: %s\n", err, lodepng_error_text(err));
        free(rgba);
        return NULL;
    }

    pix = twin_pixmap_create(TWIN_ARGB32, width, height);
    if (!pix) {
        printf("PNG: no memory for %ux%u pixmap\n", width, height);
        free(rgba);
        return NULL;
    }

    /* RGBA bytes -> premultiplied ARGB32 */
    const uint8_t *s = rgba;
    for (unsigned y = 0; y < height; y++) {
        uint32_t *d = (uint32_t *) (pix->p.b + (size_t) y * pix->stride);
        for (unsigned x = 0; x < width; x++, s += 4) {
            uint32_t a = s[3];
            uint32_t r = s[0], g = s[1], b = s[2];
            if (a != 255) {
                r = (r * a + 127) / 255;
                g = (g * a + 127) / 255;
                b = (b * a + 127) / 255;
            }
            d[x] = (a << 24) | (r << 16) | (g << 8) | b;
        }
    }
    free(rgba);
    return pix;
}
