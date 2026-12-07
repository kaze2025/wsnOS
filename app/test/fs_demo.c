/**
 * @file fs_demo.c
 * 文件系统演示：`wsnOS.exe fs`。
 *
 * 展示 JavaScript 演示所用的设备存储模型：
 *
 *   fs_mount(NULL)   -> 挂载默认卷（PC 上为 fs_win32/）
 *   fs_list("/")     -> 根目录
 *   fs_list("/apps") -> JavaScript 应用所在目录
 *   fs_read_file()   -> 按 js_app.c 加载应用的方式加载文件
 *   fs_write_file()  -> 验证该卷可写
 *
 * 在 MCU 上，同样的调用访问的是 FatFs（见 fs.h）。
 */

#include "wsn_api.h"
#include "wsn_test.h"

#if (CONFIG_FS > 0)

#include "fs.h"

#include <string.h>

#define FS_TASK_STACK_SIZE  (4 * 1024u)
#define FS_LIST_MAX         32

static WSN_TASK_TCB g_fs_tcb;
static PORT_STACK   g_fs_stack[FS_TASK_STACK_SIZE];

static WSN_VOID print_dir(const char *dir)
{
    fs_entry_t entries[FS_LIST_MAX];
    int count = fs_list(dir, entries, FS_LIST_MAX);
    int i;

    if (count < 0)
    {
        wsn_printf("  %s: <cannot open>\r\n", dir);
        return;
    }

    wsn_printf("  %s (%d %s)\r\n", dir, count, count == 1 ? "entry" : "entries");
    for (i = 0; i < count; i++)
    {
        wsn_printf("    %c %-24s %7u bytes\r\n",
                   entries[i].is_dir ? 'd' : '-',
                   entries[i].name,
                   (unsigned)entries[i].size);
    }
}

static WSN_VOID fs_task(WSN_VOID)
{
    static const char probe[] = "written by `wsnOS.exe fs`\n";
    char *data = NULL;
    size_t length = 0;
    int ok;

    wsn_printf("[fs] mounting device filesystem\r\n");
    if (fs_mount(NULL) != 0)
    {
        wsn_printf("[fs] mount failed (is the fs_win32/ directory present?)\r\n");
        while (1)
        {
            wsn_sleep(SEC2TICKS(1));
        }
    }
    wsn_printf("[fs] root: %s\r\n", fs_root());

    print_dir("/");
    print_dir("/apps");

    /* 读取演示应用，与 js_app.c 的做法相同。 */
    if (fs_read_file("apps/hello.js", &data, &length) == 0)
    {
        wsn_printf("[fs] apps/hello.js: %u bytes\r\n", (unsigned)length);
        wsn_printf("----\r\n%s----\r\n", data);
        fs_free(data);
        data = NULL;
    }
    else
    {
        wsn_printf("[fs] apps/hello.js: <not found>\r\n");
    }

    /* 写入/读取往返测试，证明该卷不是只读的。 */
    ok = fs_write_file("selftest.txt", probe, sizeof(probe) - 1) == 0;
    if (ok)
    {
        ok = fs_read_file("selftest.txt", &data, &length) == 0;
    }
    if (ok && length == sizeof(probe) - 1 &&
        memcmp(data, probe, length) == 0)
    {
        wsn_printf("[fs] write/read round trip: OK (%u bytes)\r\n",
                   (unsigned)length);
    }
    else
    {
        wsn_printf("[fs] write/read round trip: FAILED\r\n");
    }
    if (data != NULL)
    {
        fs_free(data);
    }

    wsn_printf("[fs] done - volume stays mounted\r\n");

    while (1)
    {
        wsn_sleep(SEC2TICKS(1));
    }
}

WSN_VOID wsn_fs_test(void)
{
    wsn_task_create(&g_fs_tcb, (WSN_U8 *)"fs",
                    fs_task, 5,
                    g_fs_stack, FS_TASK_STACK_SIZE, WSN_NULL);
}

#endif /* CONFIG_FS */
