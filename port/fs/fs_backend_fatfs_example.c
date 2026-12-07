/**
 * @file fs_backend_fatfs_example.c
 * 裸机后端模板 —— 不参与 PC 构建。
 *
 * 在 MCU 上，“设备文件系统”是一个真正的 FAT 卷（SD 卡、SPI flash、
 * eMMC 等）。在 FatFs 之上实现与 fs_backend_pc.c 相同的 fs_backend_t，
 * JS 演示程序无需其他改动就能从它上面加载应用程序：
 *
 *   1. 把本文件复制到板级移植目录（例如 port/bsp_stm32/fs_fatfs.c），
 *      停止编译 fs_backend_pc.c，改为编译本文件。
 *   2. 链接 FatFs（ff.c），并为长文件名选择 FF_USE_LFN。
 *   3. 在 fs_mount() 中挂载该卷（带驱动器号的 f_mount），
 *      并把 "fs_mount(NULL)" 映射到这个卷。
 *
 * 传入的路径不带前导 '/'，例如 "apps/hello.js"。
 * FatFs 使用 "0:/apps/hello.js" 风格的路径；请相应地加上卷前缀。
 */

#include "fs.h"

/* 本文件是模板而非可用的后端：下面的 fs_backend_get() 只是一个桩。
 * 除非板级移植层用 -DWSN_FS_BACKEND_FATFS=1 主动启用，否则它不会进入
 * 任何构建，这样通配符式构建永远不会链接进两个后端。 */
#if defined(WSN_FS_BACKEND_FATFS) && (WSN_FS_BACKEND_FATFS > 0)

/* #include "ff.h" */

#define FATFS_VOLUME    "0:"
#define FATFS_MAX_READ  (256 * 1024u)   /* 超过此大小的脚本一律拒绝 */

/* 把下面的函数体替换为 FatFs 调用。 */
static const char *fatfs_default_root(void)
{
    return FATFS_VOLUME;
}

static int fatfs_mount(const char *root)
{
    /* static FATFS fs;
     * if (f_mount(&fs, root, 1) != FR_OK) return -1; */
    (void)root;
    return -1;   /* 替换为 f_mount() */
}

static void fatfs_unmount(void)
{
    /* f_mount(NULL, FATFS_VOLUME, 0); */
}

static int fatfs_exists(const char *path)
{
    /* FILINFO info;
     * return f_stat(full_path(path), &info) == FR_OK; */
    (void)path;
    return 0;
}

static int fatfs_read_file(const char *path, char **buffer, size_t *length)
{
    /* FIL f; UINT br;
     *
     * if (f_open(&f, full_path(path), FA_READ) != FR_OK) return -1;
     * if (f_size(&f) > FATFS_MAX_READ) { f_close(&f); return -1; }
     * buf = malloc(f_size(&f) + 1);
     * if (buf == NULL) { f_close(&f); return -1; }
     * f_read(&f, buf, f_size(&f), &br);
     * f_close(&f); buf[br] = '\0';
     * *buffer = buf; *length = br; return 0; */
    (void)path;
    (void)buffer;
    (void)length;
    return -1;
}

static int fatfs_write_file(const char *path, const void *data, size_t length)
{
    /* FIL f; UINT bw;
     * if (f_open(&f, full_path(path), FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return -1;
     * f_write(&f, data, (UINT)length, &bw);
     * f_close(&f);
     * return bw == length ? 0 : -1; */
    (void)path;
    (void)data;
    (void)length;
    return -1;
}

static int fatfs_list(const char *dir, fs_entry_t *entries, int max_entries)
{
    /* DIR d; FILINFO info; int count = 0;
     *
     * if (f_opendir(&d, full_path(dir)) != FR_OK) return -1;
     * while (f_readdir(&d, &info) == FR_OK && info.fname[0] != '\0') {
     *     if (strlen(info.fname) >= FS_MAX_NAME) continue;
     *     if (entries && count < max_entries) {
     *         strcpy(entries[count].name, info.fname);
     *         entries[count].is_dir = (info.fattrib & AM_DIR) ? 1 : 0;
     *         entries[count].size   = info.fsize;
     *     }
     *     count++;
     * }
     * f_closedir(&d);
     * return entries ? (count > max_entries ? max_entries : count) : count; */
    (void)dir;
    (void)entries;
    (void)max_entries;
    return -1;
}

static void fatfs_free_buffer(void *buffer)
{
    free(buffer);   /* 如果从 RTOS 堆分配，则改用 wsn_mem_free() */
}

static const fs_backend_t g_fatfs_backend =
{
    fatfs_default_root,
    fatfs_mount,
    fatfs_unmount,
    fatfs_exists,
    fatfs_read_file,
    fatfs_write_file,
    fatfs_list,
    fatfs_free_buffer
};

const fs_backend_t *fs_backend_get(void)
{
    return &g_fatfs_backend;
}

#endif /* WSN_FS_BACKEND_FATFS */
