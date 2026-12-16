/* Minimal FatFs stand-in: f_open/f_read/f_lseek/f_close with the real ff.h
 * types, serving the files from ../assets/ as "assets/<name>"
 * (what the SD card holds on the board).  Files are read with stdio on first
 * use and kept in memory. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ff.h"

typedef struct { const char *name; const unsigned char *data; unsigned len; } sim_file_t;

#ifndef SIM_ASSET_DIR
#define SIM_ASSET_DIR "../assets/"
#endif
static sim_file_t sim_files[16];
static const sim_file_t *load_host(const char *name)
{
    for (int i = 0; i < 16; i++)
        if (sim_files[i].name && !strcmp(sim_files[i].name, name))
            return &sim_files[i];
    const char *base = strrchr(name, '/') ? strrchr(name, '/') + 1 : name;
    char path[512];
    snprintf(path, sizeof path, SIM_ASSET_DIR "%s", base);
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char *buf = malloc(n ? n : 1);
    if (fread(buf, 1, n, f) != (size_t) n) n = 0;
    fclose(f);
    for (int i = 0; i < 16; i++)
        if (!sim_files[i].name) {
            sim_files[i] = (sim_file_t){strdup(name), buf, (unsigned) n};
            return &sim_files[i];
        }
    return NULL;
}

static const sim_file_t *lookup(const char *path)
{
    while (*path == '/' || (path[0] && path[1] == ':')) path += (*path == '/') ? 1 : 2;
    return load_host(path);
}

FRESULT f_open(FIL *fp, const TCHAR *path, BYTE mode)
{
    (void) mode;
    memset(fp, 0, sizeof(*fp));
    const sim_file_t *f = lookup(path);
    if (!f) return FR_NO_FILE;
    fp->obj.objsize = f->len;
    fp->fptr = 0;
    fp->cltbl = (DWORD *) (void *) f; /* stash */
    return FR_OK;
}
FRESULT f_read(FIL *fp, void *buff, UINT btr, UINT *br)
{
    const sim_file_t *f = (const sim_file_t *) (void *) fp->cltbl;
    UINT left = f->len - fp->fptr, n = btr < left ? btr : left;
    memcpy(buff, f->data + fp->fptr, n);
    fp->fptr += n;
    *br = n;
    return FR_OK;
}
FRESULT f_lseek(FIL *fp, FSIZE_t ofs)
{
    fp->fptr = ofs > fp->obj.objsize ? fp->obj.objsize : ofs;
    return FR_OK;
}
FRESULT f_close(FIL *fp) { (void) fp; return FR_OK; }
