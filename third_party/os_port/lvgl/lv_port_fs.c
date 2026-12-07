/**
 * @file lv_port_fs.c
 * Bridge between LVGL's lv_fs and the wsnOS port/fs API.
 *
 * LVGL expects a byte-addressable, seekable file interface (it walks the
 * chunks of a PNG and occasionally rewinds), while port/fs deliberately only
 * offers "read this whole file" - that is all a flash-backed device FS wants
 * to expose and all the mini-program loader needs.  The bridge therefore
 * reads the file into memory on open, serves read/seek/tell from that buffer
 * and releases it on close.  App artwork is a few tens of kilobytes, so the
 * copy is cheap next to decoding the image.
 *
 * The drive letter is 'A', and paths are relative to the mounted filesystem
 * root exactly like every other wsnOS fs_*() user:
 *
 *     A:watch/apps/music/img/cover.png  ->  fs_win32/watch/apps/music/img/cover.png
 *
 * On a board the same path resolves through the FatFs backend, so a port
 * only has to provide port/fs - nothing here is PC specific.
 */

#include "lv_port.h"

#include "fs.h"
#include "lvgl.h"

#include <string.h>

#define LV_PORT_FS_LETTER   'A'

typedef struct
{
    char    *data;      /* whole file, owned by the fs backend allocator */
    uint32_t size;
    uint32_t pos;
} port_file_t;

static bool port_fs_ready(lv_fs_drv_t *drv)
{
    (void)drv;
    return fs_is_mounted() != 0;
}

static void *port_fs_open(lv_fs_drv_t *drv, const char *path, lv_fs_mode_t mode)
{
    port_file_t *f;
    char        *buf = NULL;
    size_t       len = 0;

    (void)drv;

    if ((mode & LV_FS_MODE_WR) != 0 || fs_is_mounted() == 0)
    {
        return NULL;    /* read-only volume */
    }
    if (fs_read_file(path, &buf, &len) != 0 || buf == NULL)
    {
        return NULL;
    }

    f = (port_file_t *)lv_malloc(sizeof(*f));
    if (f == NULL)
    {
        fs_free(buf);
        return NULL;
    }
    f->data = buf;
    f->size = (uint32_t)len;
    f->pos  = 0;
    return f;
}

static lv_fs_res_t port_fs_close(lv_fs_drv_t *drv, void *file_p)
{
    port_file_t *f = (port_file_t *)file_p;

    (void)drv;

    if (f != NULL)
    {
        fs_free(f->data);
        lv_free(f);
    }
    return LV_FS_RES_OK;
}

static lv_fs_res_t port_fs_read(lv_fs_drv_t *drv, void *file_p, void *buf,
                                uint32_t btr, uint32_t *br)
{
    port_file_t *f = (port_file_t *)file_p;

    (void)drv;

    if (f == NULL || buf == NULL || br == NULL)
    {
        return LV_FS_RES_INV_PARAM;
    }

    *br = 0;
    if (f->pos >= f->size)
    {
        return LV_FS_RES_OK;    /* end of file */
    }
    if (btr > f->size - f->pos)
    {
        btr = f->size - f->pos;
    }
    memcpy(buf, f->data + f->pos, btr);
    f->pos += btr;
    *br = btr;
    return LV_FS_RES_OK;
}

static lv_fs_res_t port_fs_seek(lv_fs_drv_t *drv, void *file_p, uint32_t pos,
                                lv_fs_whence_t whence)
{
    port_file_t *f = (port_file_t *)file_p;

    (void)drv;

    if (f == NULL)
    {
        return LV_FS_RES_INV_PARAM;
    }
    switch (whence)
    {
        case LV_FS_SEEK_SET: break;
        case LV_FS_SEEK_CUR: pos = f->pos + pos; break;
        case LV_FS_SEEK_END: pos = f->size + pos; break;
        default: return LV_FS_RES_INV_PARAM;
    }
    if (pos > f->size)
    {
        return LV_FS_RES_INV_PARAM; /* seeking past EOF is a decoder bug */
    }
    f->pos = pos;
    return LV_FS_RES_OK;
}

static lv_fs_res_t port_fs_tell(lv_fs_drv_t *drv, void *file_p, uint32_t *pos_p)
{
    port_file_t *f = (port_file_t *)file_p;

    (void)drv;

    if (f == NULL || pos_p == NULL)
    {
        return LV_FS_RES_INV_PARAM;
    }
    *pos_p = f->pos;
    return LV_FS_RES_OK;
}

int lv_port_fs_init(void)
{
    static lv_fs_drv_t drv;
    static int         done;

    if (done)
    {
        return 0;
    }
    if (lv_fs_get_drv(LV_PORT_FS_LETTER) != NULL)
    {
        done = 1;
        return 0;
    }

    lv_fs_drv_init(&drv);
    drv.letter   = LV_PORT_FS_LETTER;
    drv.ready_cb = port_fs_ready;
    drv.open_cb  = port_fs_open;
    drv.close_cb = port_fs_close;
    drv.read_cb  = port_fs_read;
    drv.seek_cb  = port_fs_seek;
    drv.tell_cb  = port_fs_tell;
    /* cache_size stays 0: the whole file already sits in RAM, a second
     * LVGL-side read cache would only duplicate it. */
    lv_fs_drv_register(&drv);

    done = 1;
    return 0;
}
