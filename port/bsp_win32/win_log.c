/**
 * @file win_log.c
 * Windows 模拟器的屏幕日志窗口。
 *
 * 设计
 * ------
 * wsnOS 调度器把所有权任务都作为 Fibers 运行在进程主线程上。
 * 日志窗口不能打扰这个协作式调度器，因此它运行在自己的原生线程上：
 *
 *   - 生产者（任意 wsnOS 任务，也就是主线程）只把完整的行追加到一个
 *     受锁保护的小环形缓冲区，然后 SetEvent() 通知 UI 线程。
 *     wsnOS 任务中从不调用 user32 的函数。
 *   - UI 线程阻塞在 MsgWaitForMultipleObjects() 上（否则会白白消耗
 *     毫秒级的 CPU），把环形缓冲区里的内容取进行历史，
 *     再把新文本追加到只读 edit 控件中。
 *
 * 由于实际上只有一个生产者线程，行拼装的开销一直很低：
 * 一个每线程的部分行缓冲区，由同一把锁保护。
 *
 * 输出仍然由 win_log_printf() 同步到 stdout，因此控制台和
 * test_windows.bat 的抓取行为与以前完全一致。
 */

#include "wsn_config.h"
#include "wsn_platform.h"

#if (GCC_EMULATE > 0) && WSN_PLATFORM_WINDOWS

#include "win_log.h"

#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>        /* 保存对话框所需的 OPENFILENAMEW */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <wchar.h>
#include <wctype.h>         /* 不区分大小写查找所需的 towlower */

/*----------------------------------------------------------------------------
 * 配置
 *--------------------------------------------------------------------------*/
#define WIN_LOG_CLASS_WND       L"wsnOS_Log_Window"
#define WIN_LOG_TITLE           L"wsnOS 日志"
#define WIN_LOG_W               1000
#define WIN_LOG_H               600

#define WIN_LOG_BAR_H           36          /* 工具栏高度（像素）         */

#define WIN_LOG_RING_CAP        16384       /* 可缓冲的行数               */
#define WIN_LOG_BATCH           2048        /* 每次唤醒取用的行数         */
#define WIN_LOG_PARTIAL         (4 * 1024)  /* 部分行拼装缓冲区           */
#define WIN_LOG_MAX_LINES       100000      /* 历史上限                   */
#define WIN_LOG_MAX_BYTES       (16u * 1024u * 1024u)

#define WIN_LOG_DARK_BG         RGB(30, 30, 34)
#define WIN_LOG_DARK_FG         RGB(214, 214, 214)

#define IDC_BTN_PAUSE           2001
#define IDC_BTN_CLEAR           2002
#define IDC_BTN_SAVE            2003
#define IDC_EDIT_FIND           2004
#define IDC_BTN_FINDNEXT        2005
#define IDC_BTN_FINDPREV        2006
#define IDC_CHK_CASE            2007
#define IDC_CHK_FILTER          2008
#define IDC_CHK_AUTOSCROLL      2009
#define IDC_EDIT_LOG            2010

/*----------------------------------------------------------------------------
 * 共享状态（环形缓冲区：生产者线程 <-> UI 线程）
 *--------------------------------------------------------------------------*/
typedef struct
{
    char *text;                 /* malloc 分配、以 NUL 结尾、不含换行 */
} win_log_item_t;

static CRITICAL_SECTION    g_ring_cs;
static int                 g_ring_cs_init;
static HANDLE              g_log_event;
static volatile LONG       g_closed;      /* UI 已销毁 / 已禁用 */
static int                 g_inited;

static win_log_item_t      g_ring[WIN_LOG_RING_CAP];
static LONG                g_ring_head;   /* 写入索引  */
static LONG                g_ring_tail;   /* 读取索引  */

static char                g_partial[WIN_LOG_PARTIAL];
static size_t              g_partial_len;

/*----------------------------------------------------------------------------
 * 仅 UI 线程使用的状态
 *--------------------------------------------------------------------------*/
static HWND        g_log_hwnd;
static HWND        g_edit_log;
static HWND        g_edit_find;
static HWND        g_btn_pause;
static HWND        g_btn_clear;
static HWND        g_btn_save;
static HWND        g_btn_next;
static HWND        g_btn_prev;
static HWND        g_lbl_find;
static HWND        g_chk_case;
static HWND        g_chk_filter;
static HWND        g_chk_auto;

static HFONT       g_font_log;
static int         g_font_log_owned;
static HBRUSH      g_brush_log;

static int         g_paused;
static int         g_filter_on;
static int         g_match_case;
static int         g_auto_scroll = 1;

static WNDPROC     g_find_orig_proc;

/* 行历史（过滤重建 / 保存时的数据来源）。 */
static char      **g_hist_lines;
static size_t      g_hist_count;
static size_t      g_hist_cap;
static size_t      g_hist_bytes;

/* 当前的查找 / 过滤文本。 */
static wchar_t     g_find_w[256];
static char        g_find_utf8[1024];
static int         g_find_has;

static void view_drop_head(int nlines);

/*----------------------------------------------------------------------------
 * 小型辅助函数
 *--------------------------------------------------------------------------*/
static void make_stamp(char *dst, size_t cap)
{
    SYSTEMTIME st;

    GetLocalTime(&st);
    snprintf(dst, cap, "[%02u:%02u:%02u.%03u] ",
             (unsigned)st.wHour, (unsigned)st.wMinute,
             (unsigned)st.wSecond, (unsigned)st.wMilliseconds);
}

/* 把字节转换为 UTF-16。日志输出预期为 UTF-8（源文件和 JerryScript 字符串
 * 都是 UTF-8）；若转换失败，则退回当前 ANSI 代码页，
 * 这样遗留的 GBK 输出仍然可读。 */
static wchar_t *bytes_to_wide(const char *s, int len, int *out_len)
{
    UINT cp = CP_UTF8;
    DWORD flags = MB_ERR_INVALID_CHARS;
    int n;
    wchar_t *w;

    n = MultiByteToWideChar(cp, flags, s, len, NULL, 0);
    if (n <= 0)
    {
        cp = CP_ACP;
        flags = 0;
        n = MultiByteToWideChar(cp, flags, s, len, NULL, 0);
    }
    if (n <= 0)
    {
        return NULL;
    }
    w = (wchar_t *)malloc(((size_t)n + 1) * sizeof(wchar_t));
    if (w == NULL)
    {
        return NULL;
    }
    MultiByteToWideChar(cp, flags, s, len, w, n);
    w[n] = L'\0';
    *out_len = n;
    return w;
}

static char ascii_lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

static int line_matches(const char *line)
{
    const char *p;

    if (!g_filter_on || g_find_utf8[0] == '\0')
    {
        return 1;
    }
    if (g_match_case)
    {
        return strstr(line, g_find_utf8) != NULL;
    }
    for (p = line; *p != '\0'; p++)
    {
        const char *a = p;
        const char *b = g_find_utf8;

        while (*a != '\0' && *b != '\0' &&
               ascii_lower(*a) == ascii_lower(*b))
        {
            a++;
            b++;
        }
        if (*b == '\0')
        {
            return 1;
        }
    }
    return 0;
}

/*----------------------------------------------------------------------------
 * 生产者一侧：行拼装 + 入环形缓冲区
 *--------------------------------------------------------------------------*/
static void push_line_locked(const char *text, size_t len)
{
    char stamp[32];
    size_t stamp_len;
    char *line;
    LONG next;

    make_stamp(stamp, sizeof(stamp));
    stamp_len = strlen(stamp);

    line = (char *)malloc(stamp_len + len + 1);
    if (line == NULL)
    {
        return;
    }
    memcpy(line, stamp, stamp_len);
    memcpy(line + stamp_len, text, len);
    line[stamp_len + len] = '\0';

    next = (g_ring_head + 1) % WIN_LOG_RING_CAP;
    if (next == g_ring_tail)
    {
        /* 环形缓冲区已满：丢弃最旧的记录，保证日志永不阻塞。 */
        free(g_ring[g_ring_tail].text);
        g_ring[g_ring_tail].text = NULL;
        g_ring_tail = (g_ring_tail + 1) % WIN_LOG_RING_CAP;
    }
    g_ring[g_ring_head].text = line;
    g_ring_head = next;
}

void win_log_write(const char *data, int len)
{
    int i;

    if (data == NULL || len <= 0 || g_closed || !g_ring_cs_init)
    {
        return;
    }

    EnterCriticalSection(&g_ring_cs);
    for (i = 0; i < len; i++)
    {
        char c = data[i];

        if (c == '\n')
        {
            size_t n = g_partial_len;

            while (n > 0 && g_partial[n - 1] == '\r')
            {
                n--;
            }
            push_line_locked(g_partial, n);
            g_partial_len = 0;
        }
        else
        {
            if (g_partial_len >= sizeof(g_partial) - 1)
            {
                /* 病态的超长行且没有换行：把它作为一条记录输出，
                 * 而不是丢弃字节。 */
                push_line_locked(g_partial, g_partial_len);
                g_partial_len = 0;
            }
            g_partial[g_partial_len++] = c;
        }
    }
    LeaveCriticalSection(&g_ring_cs);

    if (g_log_event != NULL)
    {
        SetEvent(g_log_event);
    }
}

int win_log_printf(const char *fmt, ...)
{
    char stackbuf[2048];
    char *buf = stackbuf;
    va_list ap;
    int n;

    if (fmt == NULL)
    {
        return 0;
    }

    va_start(ap, fmt);
    n = vsnprintf(stackbuf, sizeof(stackbuf), fmt, ap);
    va_end(ap);

    if (n < 0)
    {
        return 0;
    }
    if ((size_t)n >= sizeof(stackbuf))
    {
        buf = (char *)malloc((size_t)n + 1);
        if (buf == NULL)
        {
            /* 退回到截断内容：至少还能显示一些东西。 */
            buf = stackbuf;
            n = (int)sizeof(stackbuf) - 1;
        }
        else
        {
            va_start(ap, fmt);
            vsnprintf(buf, (size_t)n + 1, fmt, ap);
            va_end(ap);
        }
    }

    /* 保持控制台输出与普通 printf 逐字节一致。 */
    (void)fwrite(buf, 1, (size_t)n, stdout);
    (void)fflush(stdout);

    win_log_write(buf, n);

    if (buf != stackbuf)
    {
        free(buf);
    }
    return n;
}

static void ring_clear(void)
{
    if (!g_ring_cs_init)
    {
        return;
    }
    EnterCriticalSection(&g_ring_cs);
    while (g_ring_tail != g_ring_head)
    {
        free(g_ring[g_ring_tail].text);
        g_ring[g_ring_tail].text = NULL;
        g_ring_tail = (g_ring_tail + 1) % WIN_LOG_RING_CAP;
    }
    LeaveCriticalSection(&g_ring_cs);
}

/*----------------------------------------------------------------------------
 * 历史记录（UI 线程）
 *--------------------------------------------------------------------------*/
static void hist_add(char *line)
{
    char **p;
    size_t cap;

    if (line == NULL)
    {
        return;
    }
    if (g_hist_count == g_hist_cap)
    {
        cap = g_hist_cap ? g_hist_cap * 2 : 1024;
        p = (char **)realloc(g_hist_lines, cap * sizeof(char *));
        if (p == NULL)
        {
            free(line);
            return;
        }
        g_hist_lines = p;
        g_hist_cap = cap;
    }
    g_hist_lines[g_hist_count++] = line;
    g_hist_bytes += strlen(line) + 1;
}

static void hist_trim(void)
{
    while (g_hist_count > 0 &&
           (g_hist_count > WIN_LOG_MAX_LINES || g_hist_bytes > WIN_LOG_MAX_BYTES))
    {
        size_t drop = g_hist_count / 8 + 1;
        size_t i;

        if (drop > g_hist_count)
        {
            drop = g_hist_count;
        }
        for (i = 0; i < drop; i++)
        {
            g_hist_bytes -= strlen(g_hist_lines[i]) + 1;
            free(g_hist_lines[i]);
        }
        memmove(g_hist_lines, g_hist_lines + drop,
                (g_hist_count - drop) * sizeof(char *));
        g_hist_count -= drop;

        /* 同时也要限制可见文本的长度。暂停时视图是陈旧的，恢复时会重新
         * 构建，所以这只是一项优化。 */
        if (!g_filter_on)
        {
            view_drop_head((int)drop);
        }
    }
}

static void hist_clear(void)
{
    size_t i;

    for (i = 0; i < g_hist_count; i++)
    {
        free(g_hist_lines[i]);
    }
    free(g_hist_lines);
    g_hist_lines = NULL;
    g_hist_count = 0;
    g_hist_cap = 0;
    g_hist_bytes = 0;
}

/*----------------------------------------------------------------------------
 * 视图（edit 控件）辅助函数 - 仅 UI 线程
 *--------------------------------------------------------------------------*/
static void view_clear(void)
{
    if (g_edit_log == NULL)
    {
        return;
    }
    SendMessageW(g_edit_log, EM_SETREADONLY, FALSE, 0);
    SendMessageW(g_edit_log, EM_SETSEL, 0, (LPARAM)-1);
    SendMessageW(g_edit_log, EM_REPLACESEL, FALSE, (LPARAM)L"");
    SendMessageW(g_edit_log, EM_SETREADONLY, TRUE, 0);
}

static void view_append_w(const wchar_t *text, int len)
{
    DWORD sel_start = 0;
    DWORD sel_end = 0;
    int first;
    int keep_sel = 0;

    if (g_edit_log == NULL || text == NULL || len <= 0)
    {
        return;
    }

    /* 追加文本时保留任何非空选择区：用户可能正在复制文本，或者该选择区
     * 是一次查找命中的结果，而焦点却在工具栏上而不在日志视图里。 */
    SendMessageW(g_edit_log, EM_GETSEL, (WPARAM)&sel_start, (LPARAM)&sel_end);
    if (sel_end > sel_start)
    {
        keep_sel = 1;
    }
    first = (int)SendMessageW(g_edit_log, EM_GETFIRSTVISIBLELINE, 0, 0);

    /* 只读 edit 控件会忽略 EM_REPLACESEL，因此在追加前后临时取消 / 恢复
     * 只读标志。这一操作发生在 UI 线程上，只需微秒级时间。 */
    SendMessageW(g_edit_log, EM_SETREADONLY, FALSE, 0);
    SendMessageW(g_edit_log, EM_SETSEL, (WPARAM)0x7FFFFFFF, (LPARAM)0x7FFFFFFF);
    SendMessageW(g_edit_log, EM_REPLACESEL, FALSE, (LPARAM)text);
    SendMessageW(g_edit_log, EM_SETREADONLY, TRUE, 0);

    if (keep_sel)
    {
        SendMessageW(g_edit_log, EM_SETSEL, (WPARAM)sel_start, (LPARAM)sel_end);
    }

    if (!keep_sel && g_auto_scroll)
    {
        SendMessageW(g_edit_log, EM_SCROLLCARET, 0, 0);
    }
    else
    {
        /* 恢复原来的首个可见行，这样在用户阅读 / 向上滚动时，
         * 新行不会把视图拽走。 */
        int now = (int)SendMessageW(g_edit_log, EM_GETFIRSTVISIBLELINE, 0, 0);
        SendMessageW(g_edit_log, EM_LINESCROLL, 0, (LPARAM)(first - now));
    }
}

static void view_append_utf8(const char *utf8, int len)
{
    wchar_t *w;
    int wlen = 0;

    if (len <= 0)
    {
        return;
    }
    w = bytes_to_wide(utf8, len, &wlen);
    if (w == NULL)
    {
        return;
    }
    view_append_w(w, wlen);
    free(w);
}

static void view_append_items(char **items, int count)
{
    char *buf;
    size_t bytes = 0;
    size_t off = 0;
    int i;

    for (i = 0; i < count; i++)
    {
        if (line_matches(items[i]))
        {
            bytes += strlen(items[i]) + 2;      /* 一行 + CRLF */
        }
    }
    if (bytes == 0)
    {
        return;
    }

    buf = (char *)malloc(bytes + 1);
    if (buf == NULL)
    {
        return;
    }
    for (i = 0; i < count; i++)
    {
        size_t l;

        if (!line_matches(items[i]))
        {
            continue;
        }
        l = strlen(items[i]);
        memcpy(buf + off, items[i], l);
        off += l;
        buf[off++] = '\r';
        buf[off++] = '\n';
    }
    buf[off] = '\0';

    view_append_utf8(buf, (int)off);
    free(buf);
}

static void view_append_range(char **lines, size_t count)
{
    view_append_items(lines, (int)count);
}

static void view_rebuild(void)
{
    size_t i = 0;

    if (g_edit_log == NULL)
    {
        return;
    }
    view_clear();

    while (i < g_hist_count)
    {
        size_t start = i;
        size_t bytes = 0;

        while (i < g_hist_count)
        {
            size_t l = strlen(g_hist_lines[i]) + 2;

            if (i > start && bytes + l > 65536)
            {
                break;
            }
            bytes += l;
            i++;
        }
        view_append_range(&g_hist_lines[start], i - start);
    }

    if (g_auto_scroll)
    {
        SendMessageW(g_edit_log, EM_SETSEL, (WPARAM)0x7FFFFFFF, (LPARAM)0x7FFFFFFF);
        SendMessageW(g_edit_log, EM_SCROLLCARET, 0, 0);
    }
}

static void view_drop_head(int nlines)
{
    LRESULT pos;

    if (g_edit_log == NULL || nlines <= 0)
    {
        return;
    }
    pos = SendMessageW(g_edit_log, EM_LINEINDEX, (WPARAM)nlines, 0);
    if (pos < 0)
    {
        /* 视图中的行数比历史记录少（已暂停、已过滤或已裁剪过）；
         * 没有可以合理丢弃的内容。 */
        return;
    }
    SendMessageW(g_edit_log, EM_SETREADONLY, FALSE, 0);
    SendMessageW(g_edit_log, EM_SETSEL, 0, (LPARAM)pos);
    SendMessageW(g_edit_log, EM_REPLACESEL, FALSE, (LPARAM)L"");
    SendMessageW(g_edit_log, EM_SETREADONLY, TRUE, 0);
}

/*----------------------------------------------------------------------------
 * 取用环形缓冲区 -> 历史 -> 视图（UI 线程）
 *--------------------------------------------------------------------------*/
static void drain_ring(void)
{
    char *items[WIN_LOG_BATCH];
    int n = 0;
    int more = 0;
    int i;

    if (g_closed || !g_ring_cs_init)
    {
        return;
    }

    EnterCriticalSection(&g_ring_cs);
    while (g_ring_tail != g_ring_head && n < WIN_LOG_BATCH)
    {
        items[n++] = g_ring[g_ring_tail].text;
        g_ring[g_ring_tail].text = NULL;
        g_ring_tail = (g_ring_tail + 1) % WIN_LOG_RING_CAP;
    }
    more = (g_ring_tail != g_ring_head) ? 1 : 0;
    LeaveCriticalSection(&g_ring_cs);

    if (n == 0)
    {
        return;
    }

    if (!g_paused)
    {
        view_append_items(items, n);
    }

    for (i = 0; i < n; i++)
    {
        hist_add(items[i]);
    }
    hist_trim();

    if (more && g_log_event != NULL)
    {
        SetEvent(g_log_event);      /* 继续取用，不必等待 */
    }
}

/*----------------------------------------------------------------------------
 * 查找 / 保存
 *--------------------------------------------------------------------------*/
static void update_find_text(void)
{
    int n;

    if (g_edit_find == NULL)
    {
        return;
    }
    n = GetWindowTextW(g_edit_find, g_find_w,
                       (int)(sizeof(g_find_w) / sizeof(g_find_w[0])));
    if (n < 0)
    {
        n = 0;
    }
    g_find_w[n] = L'\0';
    g_find_has = (n > 0);
    g_find_utf8[0] = '\0';
    if (n > 0)
    {
        int m = WideCharToMultiByte(CP_UTF8, 0, g_find_w, n, g_find_utf8,
                                    (int)sizeof(g_find_utf8) - 1, NULL, NULL);
        if (m < 0)
        {
            m = 0;
        }
        g_find_utf8[m] = '\0';
    }
}

static int char_eq(wchar_t a, wchar_t b, int ignore_case)
{
    if (a == b)
    {
        return 1;
    }
    if (!ignore_case)
    {
        return 0;
    }
    return towlower((wint_t)a) == towlower((wint_t)b);
}

/* 普通 EDIT 控件并不实现 EM_FINDTEXTEX（该消息属于 RichEdit），
 * 因此查找需要自己遍历控件文本。 */
static int find_in_text(const wchar_t *text, int len, const wchar_t *needle,
                        int from, int dir, int ignore_case)
{
    int nlen = (int)wcslen(needle);
    int i;
    int j;

    if (nlen <= 0 || len < nlen)
    {
        return -1;
    }
    if (from > len - nlen)
    {
        from = len - nlen;
    }
    if (from < 0)
    {
        from = 0;
    }

    if (dir > 0)
    {
        for (i = from; i + nlen <= len; i++)
        {
            for (j = 0; j < nlen; j++)
            {
                if (!char_eq(text[i + j], needle[j], ignore_case))
                {
                    break;
                }
            }
            if (j == nlen)
            {
                return i;
            }
        }
    }
    else
    {
        for (i = from; i >= 0; i--)
        {
            for (j = 0; j < nlen; j++)
            {
                if (!char_eq(text[i + j], needle[j], ignore_case))
                {
                    break;
                }
            }
            if (j == nlen)
            {
                return i;
            }
        }
    }
    return -1;
}

static void find_next(int direction)
{
    DWORD sel_start = 0;
    DWORD sel_end = 0;
    LONG text_len;
    wchar_t *text;
    int pos;

    if (g_edit_log == NULL)
    {
        return;
    }
    update_find_text();
    if (!g_find_has)
    {
        SetFocus(g_edit_find);
        return;
    }

    SendMessageW(g_edit_log, EM_GETSEL, (WPARAM)&sel_start, (LPARAM)&sel_end);
    text_len = (LONG)SendMessageW(g_edit_log, WM_GETTEXTLENGTH, 0, 0);
    if (text_len <= 0)
    {
        MessageBeep(MB_ICONASTERISK);
        return;
    }

    text = (wchar_t *)malloc(((size_t)text_len + 1) * sizeof(wchar_t));
    if (text == NULL)
    {
        MessageBeep(MB_ICONASTERISK);
        return;
    }
    SendMessageW(g_edit_log, WM_GETTEXT, (WPARAM)(text_len + 1), (LPARAM)text);
    text[text_len] = L'\0';

    if (direction > 0)
    {
        pos = find_in_text(text, (int)text_len, g_find_w, (int)sel_end, 1,
                           !g_match_case);
    }
    else
    {
        pos = find_in_text(text, (int)text_len, g_find_w, (int)sel_start - 1, -1,
                           !g_match_case);
    }
    if (pos < 0)
    {
        /* 回绕到另一端继续查找。 */
        pos = find_in_text(text, (int)text_len, g_find_w,
                           (direction > 0) ? 0 : (int)text_len,
                           direction, !g_match_case);
    }
    free(text);

    if (pos < 0)
    {
        MessageBeep(MB_ICONASTERISK);
        return;
    }
    SendMessageW(g_edit_log, EM_SETSEL, (WPARAM)pos,
                 (LPARAM)(pos + (int)wcslen(g_find_w)));
    SendMessageW(g_edit_log, EM_SCROLLCARET, 0, 0);
}

static void save_log(HWND hwnd)
{
    OPENFILENAMEW ofn;
    wchar_t path[MAX_PATH];
    wchar_t name[96];
    SYSTEMTIME st;
    int len;
    wchar_t *wbuf;
    int n;
    char *ubuf = NULL;
    FILE *fp;
    int ok = 0;

    GetLocalTime(&st);
    swprintf(name, sizeof(name) / sizeof(name[0]),
             L"wsnOS_%04u%02u%02u_%02u%02u%02u.log",
             (unsigned)st.wYear, (unsigned)st.wMonth, (unsigned)st.wDay,
             (unsigned)st.wHour, (unsigned)st.wMinute, (unsigned)st.wSecond);
    wcscpy(path, name);

    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner   = hwnd;
    ofn.lpstrFilter = L"Log files (*.log)\0*.log\0All files (*.*)\0*.*\0\0";
    ofn.lpstrFile   = path;
    ofn.nMaxFile    = MAX_PATH;
    ofn.lpstrDefExt = L"log";
    ofn.Flags       = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

    if (!GetSaveFileNameW(&ofn))
    {
        return;
    }

    if (g_edit_log == NULL)
    {
        return;
    }
    len = GetWindowTextLengthW(g_edit_log);
    if (len < 0)
    {
        len = 0;
    }
    wbuf = (wchar_t *)malloc(((size_t)len + 1) * sizeof(wchar_t));
    if (wbuf == NULL)
    {
        MessageBoxW(hwnd, L"内存不足，无法保存日志。", L"保存日志", MB_OK | MB_ICONERROR);
        return;
    }
    GetWindowTextW(g_edit_log, wbuf, len + 1);

    n = WideCharToMultiByte(CP_UTF8, 0, wbuf, len, NULL, 0, NULL, NULL);
    if (n > 0)
    {
        ubuf = (char *)malloc((size_t)n);
        if (ubuf != NULL)
        {
            WideCharToMultiByte(CP_UTF8, 0, wbuf, len, ubuf, n, NULL, NULL);
        }
    }
    free(wbuf);

    fp = _wfopen(path, L"wb");
    if (fp != NULL)
    {
        static const unsigned char bom[3] = { 0xEF, 0xBB, 0xBF };

        (void)fwrite(bom, 1, sizeof(bom), fp);
        if (ubuf != NULL && n > 0)
        {
            (void)fwrite(ubuf, 1, (size_t)n, fp);
        }
        ok = (fclose(fp) == 0);
    }
    free(ubuf);

    if (!ok)
    {
        MessageBoxW(hwnd, L"日志文件写入失败。", L"保存日志", MB_OK | MB_ICONERROR);
    }
}

/*----------------------------------------------------------------------------
 * 窗口控件
 *--------------------------------------------------------------------------*/
static HWND mk_button(HWND hwnd, HINSTANCE hi, int id, const wchar_t *text,
                      int x, int y, int w, int h)
{
    HWND hw = CreateWindowExW(0, L"BUTTON", text,
                              WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | WS_TABSTOP,
                              x, y, w, h, hwnd, (HMENU)(INT_PTR)id, hi, NULL);
    if (hw != NULL)
    {
        SendMessageW(hw, WM_SETFONT, (WPARAM)GetStockObject(DEFAULT_GUI_FONT), TRUE);
    }
    return hw;
}

static HWND mk_check(HWND hwnd, HINSTANCE hi, int id, const wchar_t *text,
                     int x, int y, int w, int h, int checked)
{
    HWND hw = CreateWindowExW(0, L"BUTTON", text,
                              WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | WS_TABSTOP,
                              x, y, w, h, hwnd, (HMENU)(INT_PTR)id, hi, NULL);
    if (hw != NULL)
    {
        SendMessageW(hw, WM_SETFONT, (WPARAM)GetStockObject(DEFAULT_GUI_FONT), TRUE);
        SendMessageW(hw, BM_SETCHECK, checked ? BST_CHECKED : BST_UNCHECKED, 0);
    }
    return hw;
}

static LRESULT CALLBACK find_edit_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_KEYDOWN && wp == VK_RETURN)
    {
        int back = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        find_next(back ? -1 : 1);
        return 0;
    }
    if (msg == WM_CHAR && wp == L'\r')
    {
        return 0;                   /* 吞掉回车带来的提示音 */
    }
    if (msg == WM_KEYDOWN && wp == VK_ESCAPE)
    {
        SetFocus(g_edit_log);
        return 0;
    }
    return CallWindowProcW(g_find_orig_proc, hwnd, msg, wp, lp);
}

static void layout_controls(HWND hwnd);

/* 该窗口是按进程 DPI 感知的，因此每个像素尺寸都是物理像素，
 * 必须以 96 dpi 的设计值为基准进行缩放。 */
static int win_dpi(HWND hwnd)
{
    /* GetDpiForWindow（Win10 1607+）报告窗口实际渲染所用的 DPI。
     * 窗口 DC 往往只报告固定的 96，这会让工具栏在 150% 的显示器上
     * 缩放不足。这里动态解析该入口点，使二进制在更老的 Windows
     * 上依然能启动。 */
    static int (WINAPI *pGetDpiForWindow)(HWND);
    static int resolved;
    HDC dc;
    int dpi = 0;

    if (resolved == 0)
    {
        HMODULE user32 = GetModuleHandleW(L"user32.dll");

        if (user32 != NULL)
        {
            pGetDpiForWindow = (int (WINAPI *)(HWND))(void *)GetProcAddress(
                user32, "GetDpiForWindow");
        }
        resolved = 1;
    }
    if (pGetDpiForWindow != NULL && hwnd != NULL)
    {
        dpi = pGetDpiForWindow(hwnd);
    }
    if (dpi <= 0)
    {
        dc = GetDC(hwnd);
        if (dc != NULL)
        {
            dpi = GetDeviceCaps(dc, LOGPIXELSY);
            ReleaseDC(hwnd, dc);
        }
    }
    return (dpi > 0) ? dpi : 96;
}

static int text_cx(HWND hwnd, const wchar_t *text)
{
    HDC dc;
    HFONT old;
    SIZE sz;
    size_t n = wcslen(text);

    dc = GetDC(hwnd);
    if (dc == NULL)
    {
        return 0;
    }
    old = (HFONT)SelectObject(dc, GetStockObject(DEFAULT_GUI_FONT));
    sz.cx = 0;
    sz.cy = 0;
    if (n > 0)
    {
        GetTextExtentPoint32W(dc, text, (int)n, &sz);
    }
    SelectObject(dc, old);
    ReleaseDC(hwnd, dc);
    return (int)sz.cx;
}

static int btn_width(HWND hwnd, const wchar_t *text, int dpi)
{
    int w = text_cx(hwnd, text) + MulDiv(24, dpi, 96);
    int minw = MulDiv(56, dpi, 96);

    return (w < minw) ? minw : w;
}

static int chk_width(HWND hwnd, const wchar_t *text, int dpi)
{
    return text_cx(hwnd, text) + MulDiv(30, dpi, 96);
}

static void create_controls(HWND hwnd)
{
    HINSTANCE hi = (HINSTANCE)GetWindowLongPtrW(hwnd, GWLP_HINSTANCE);
    int dpi = win_dpi(hwnd);

    /* 等宽日志字体，按当前显示器的 DPI 设定字号。 */
    g_font_log = CreateFontW(-MulDiv(15, dpi, 96), 0, 0, 0, FW_NORMAL,
                             FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                             CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN,
                             L"Consolas");
    g_font_log_owned = (g_font_log != NULL);
    if (g_font_log == NULL)
    {
        g_font_log = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    }

    g_btn_pause = mk_button(hwnd, hi, IDC_BTN_PAUSE, L"暂停", 8, 6, 64, 24);
    g_btn_clear = mk_button(hwnd, hi, IDC_BTN_CLEAR, L"清空", 8, 6, 60, 24);
    g_btn_save  = mk_button(hwnd, hi, IDC_BTN_SAVE, L"保存...", 8, 6, 80, 24);

    g_lbl_find = CreateWindowExW(0, L"STATIC", L"查找:",
                                 WS_CHILD | WS_VISIBLE | SS_LEFT | SS_CENTERIMAGE,
                                 8, 6, 40, 24, hwnd, NULL, hi, NULL);
    SendMessageW(g_lbl_find, WM_SETFONT,
                 (WPARAM)GetStockObject(DEFAULT_GUI_FONT), TRUE);

    g_edit_find = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                  WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | WS_TABSTOP,
                                  8, 6, 180, 24, hwnd,
                                  (HMENU)(INT_PTR)IDC_EDIT_FIND, hi, NULL);
    SendMessageW(g_edit_find, WM_SETFONT,
                 (WPARAM)GetStockObject(DEFAULT_GUI_FONT), TRUE);
    SendMessageW(g_edit_find, EM_SETLIMITTEXT, (WPARAM)255, 0);
    g_find_orig_proc = (WNDPROC)SetWindowLongPtrW(g_edit_find, GWLP_WNDPROC,
                                                  (LONG_PTR)find_edit_proc);

    g_btn_next = mk_button(hwnd, hi, IDC_BTN_FINDNEXT, L"下一个", 8, 6, 64, 24);
    g_btn_prev = mk_button(hwnd, hi, IDC_BTN_FINDPREV, L"上一个", 8, 6, 64, 24);

    g_chk_case   = mk_check(hwnd, hi, IDC_CHK_CASE, L"区分大小写",
                            8, 6, 104, 24, 0);
    g_chk_filter = mk_check(hwnd, hi, IDC_CHK_FILTER, L"过滤显示",
                            8, 6, 90, 24, 0);
    g_chk_auto   = mk_check(hwnd, hi, IDC_CHK_AUTOSCROLL, L"自动滚动",
                            8, 6, 96, 24, 1);

    g_edit_log = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                 WS_CHILD | WS_VISIBLE | WS_VSCROLL |
                                 ES_MULTILINE | ES_AUTOVSCROLL | ES_NOHIDESEL |
                                 ES_READONLY | WS_TABSTOP,
                                 8, 40, 800, 400, hwnd,
                                 (HMENU)(INT_PTR)IDC_EDIT_LOG, hi, NULL);
    if (g_edit_log != NULL)
    {
        SendMessageW(g_edit_log, WM_SETFONT, (WPARAM)g_font_log, TRUE);
        SendMessageW(g_edit_log, EM_SETLIMITTEXT, (WPARAM)0x7FFFFFFE, 0);
    }

    layout_controls(hwnd);
}

static void layout_controls(HWND hwnd)
{
    RECT rc;
    int dpi;
    int bar;
    int ch;
    int y;
    int gap;
    int x;
    int avail;
    int pause_w;
    int clear_w;
    int save_w;
    int label_w;
    int next_w;
    int prev_w;
    int case_w;
    int filter_w;
    int auto_w;
    int fixed_w;
    int find_w;
    int log_w;
    int log_h;
    wchar_t pause_text[16];

    if (g_edit_log == NULL || g_btn_pause == NULL)
    {
        return;
    }

    GetClientRect(hwnd, &rc);
    dpi = win_dpi(hwnd);
    ch  = MulDiv(24, dpi, 96);
    bar = MulDiv(WIN_LOG_BAR_H, dpi, 96);
    if (bar < ch + MulDiv(10, dpi, 96))
    {
        bar = ch + MulDiv(10, dpi, 96);
    }
    y = (bar - ch) / 2;
    gap = MulDiv(6, dpi, 96);

    GetWindowTextW(g_btn_pause, pause_text,
                   (int)(sizeof(pause_text) / sizeof(pause_text[0])));
    pause_w  = btn_width(hwnd, pause_text, dpi);
    clear_w  = btn_width(hwnd, L"清空", dpi);
    save_w   = btn_width(hwnd, L"保存...", dpi);
    next_w   = btn_width(hwnd, L"下一个", dpi);
    prev_w   = btn_width(hwnd, L"上一个", dpi);
    label_w  = text_cx(hwnd, L"查找:") + MulDiv(10, dpi, 96);
    case_w   = chk_width(hwnd, L"区分大小写", dpi);
    filter_w = chk_width(hwnd, L"过滤显示", dpi);
    auto_w   = chk_width(hwnd, L"自动滚动", dpi);

    fixed_w = pause_w + clear_w + save_w + label_w + next_w + prev_w +
              case_w + filter_w + auto_w + gap * 9;
    avail = (int)(rc.right - rc.left) - 16;
    find_w = avail - fixed_w;
    if (find_w > MulDiv(360, dpi, 96))
    {
        find_w = MulDiv(360, dpi, 96);      /* 保持工具栏紧凑 */
    }
    if (find_w < MulDiv(110, dpi, 96))
    {
        find_w = MulDiv(110, dpi, 96);
    }

    x = 8;
    MoveWindow(g_btn_pause, x, y, pause_w, ch, TRUE);
    x += pause_w + gap;
    MoveWindow(g_btn_clear, x, y, clear_w, ch, TRUE);
    x += clear_w + gap;
    MoveWindow(g_btn_save, x, y, save_w, ch, TRUE);
    x += save_w + gap;
    MoveWindow(g_lbl_find, x, y, label_w, ch, TRUE);
    x += label_w + gap;
    MoveWindow(g_edit_find, x, y, find_w, ch, TRUE);
    x += find_w + gap;
    MoveWindow(g_btn_next, x, y, next_w, ch, TRUE);
    x += next_w + gap;
    MoveWindow(g_btn_prev, x, y, prev_w, ch, TRUE);
    x += prev_w + gap;
    MoveWindow(g_chk_case, x, y, case_w, ch, TRUE);
    x += case_w + gap;
    MoveWindow(g_chk_filter, x, y, filter_w, ch, TRUE);
    x += filter_w + gap;
    MoveWindow(g_chk_auto, x, y, auto_w, ch, TRUE);

    log_w = avail;
    log_h = (int)(rc.bottom - rc.top) - (bar + 2) - 8;
    if (log_w < 0)
    {
        log_w = 0;
    }
    if (log_h < 0)
    {
        log_h = 0;
    }
    MoveWindow(g_edit_log, 8, bar + 2, log_w, log_h, TRUE);
}

static void handle_command(HWND hwnd, int id)
{
    switch (id)
    {
        case IDC_BTN_PAUSE:
            g_paused = !g_paused;
            if (g_btn_pause != NULL)
            {
                SetWindowTextW(g_btn_pause, g_paused ? L"继续" : L"暂停");
            }
            SetWindowTextW(hwnd, g_paused ? L"wsnOS 日志 [已暂停]"
                                          : L"wsnOS 日志");
            if (!g_paused)
            {
                view_rebuild();
            }
            break;

        case IDC_BTN_CLEAR:
            ring_clear();
            hist_clear();
            view_clear();
            break;

        case IDC_BTN_SAVE:
            save_log(hwnd);
            break;

        case IDC_BTN_FINDNEXT:
            update_find_text();
            find_next(+1);
            break;

        case IDC_BTN_FINDPREV:
            update_find_text();
            find_next(-1);
            break;

        case IDC_CHK_FILTER:
            g_filter_on = (SendMessageW(g_chk_filter, BM_GETCHECK, 0, 0)
                           == BST_CHECKED) ? 1 : 0;
            update_find_text();
            view_rebuild();
            break;

        case IDC_CHK_CASE:
            g_match_case = (SendMessageW(g_chk_case, BM_GETCHECK, 0, 0)
                            == BST_CHECKED) ? 1 : 0;
            if (g_filter_on)
            {
                update_find_text();
                view_rebuild();
            }
            break;

        case IDC_CHK_AUTOSCROLL:
            g_auto_scroll = (SendMessageW(g_chk_auto, BM_GETCHECK, 0, 0)
                             == BST_CHECKED) ? 1 : 0;
            if (g_auto_scroll && g_edit_log != NULL)
            {
                SendMessageW(g_edit_log, EM_SETSEL, (WPARAM)0x7FFFFFFF, (LPARAM)0x7FFFFFFF);
                SendMessageW(g_edit_log, EM_SCROLLCARET, 0, 0);
            }
            break;

        default:
            break;
    }
}

static LRESULT CALLBACK log_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
        case WM_CREATE:
            create_controls(hwnd);
            return 0;

        case WM_SIZE:
            layout_controls(hwnd);
            return 0;

        case WM_GETMINMAXINFO:
        {
            MINMAXINFO *mmi = (MINMAXINFO *)lp;
            int dpi = win_dpi(hwnd);

            mmi->ptMinTrackSize.x = MulDiv(940, dpi, 96);
            mmi->ptMinTrackSize.y = MulDiv(320, dpi, 96);
            return 0;
        }

        case WM_CTLCOLORSTATIC:
            if ((HWND)lp == g_edit_log)
            {
                SetTextColor((HDC)wp, WIN_LOG_DARK_FG);
                SetBkColor((HDC)wp, WIN_LOG_DARK_BG);
                return (LRESULT)g_brush_log;
            }
            /* 让工具栏标签与按钮表面的背景色融为一体。 */
            SetBkMode((HDC)wp, TRANSPARENT);
            return (LRESULT)(HBRUSH)(COLOR_BTNFACE + 1);

        case WM_CTLCOLOREDIT:
            if ((HWND)lp == g_edit_log)
            {
                SetTextColor((HDC)wp, WIN_LOG_DARK_FG);
                SetBkColor((HDC)wp, WIN_LOG_DARK_BG);
                return (LRESULT)g_brush_log;
            }
            break;

        case WM_COMMAND:
            handle_command(hwnd, LOWORD(wp));
            return 0;

        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            InterlockedExchange(&g_closed, 1L);
            g_edit_log    = NULL;
            g_edit_find   = NULL;
            g_btn_pause   = NULL;
            g_btn_clear   = NULL;
            g_btn_save    = NULL;
            g_btn_next    = NULL;
            g_btn_prev    = NULL;
            g_lbl_find    = NULL;
            g_chk_case    = NULL;
            g_chk_filter  = NULL;
            g_chk_auto    = NULL;
            g_log_hwnd    = NULL;
            PostQuitMessage(0);
            return 0;

        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

/*----------------------------------------------------------------------------
 * 窗口线程
 *--------------------------------------------------------------------------*/
static DWORD WINAPI log_thread_proc(LPVOID param)
{
    WNDCLASSEXW wc;
    MSG msg;
    HANDLE ev;
    char header[96];
    SYSTEMTIME st;

    (void)param;

    /* 在高 DPI 显示器上保持像素 1:1（进程级设置，幂等）。 */
    SetProcessDPIAware();

    g_brush_log = CreateSolidBrush(WIN_LOG_DARK_BG);

    memset(&wc, 0, sizeof(wc));
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = log_wnd_proc;
    wc.hInstance     = GetModuleHandleW(NULL);
    /* IDC_ARROW / IDI_APPLICATION 随 UNICODE 宏展开成 A/W 两个版本；不管
     * 哪一种，这里都要的是宽字符指针。 */
    wc.hCursor       = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.hIcon         = LoadIconW(NULL, (LPCWSTR)IDI_APPLICATION);
    wc.hIconSm       = LoadIconW(NULL, (LPCWSTR)IDI_APPLICATION);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = WIN_LOG_CLASS_WND;

    if (RegisterClassExW(&wc) == 0)
    {
        InterlockedExchange(&g_closed, 1L);
        goto cleanup;
    }

    g_log_hwnd = CreateWindowExW(0, WIN_LOG_CLASS_WND, WIN_LOG_TITLE,
                                 WS_OVERLAPPEDWINDOW,
                                 CW_USEDEFAULT, CW_USEDEFAULT,
                                 MulDiv(WIN_LOG_W, win_dpi(NULL), 96),
                                 MulDiv(WIN_LOG_H, win_dpi(NULL), 96),
                                 NULL, NULL, wc.hInstance, NULL);
    if (g_log_hwnd == NULL)
    {
        InterlockedExchange(&g_closed, 1L);
        goto cleanup;
    }

    /* 显式放置窗口：SW_SHOWNORMAL 不遵循 CreateProcess 的 STARTUPINFO
     * 显示状态，因此以最小化 / 最大化方式启动本程序的调用者
     * 也不会把日志窗口推到屏幕之外。 */
    {
        RECT wa;
        RECT wr;
        int dpi = win_dpi(g_log_hwnd);
        int w = MulDiv(WIN_LOG_W, dpi, 96);
        int h = MulDiv(WIN_LOG_H, dpi, 96);
        int x = 0;
        int y = 0;

        wr.left = 0;
        wr.top = 0;
        wr.right = w;
        wr.bottom = h;
        AdjustWindowRectEx(&wr,
                           (DWORD)GetWindowLongPtrW(g_log_hwnd, GWL_STYLE),
                           FALSE,
                           (DWORD)GetWindowLongPtrW(g_log_hwnd, GWL_EXSTYLE));
        w = wr.right - wr.left;
        h = wr.bottom - wr.top;

        if (SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0))
        {
            int maxw = (wa.right - wa.left) * 9 / 10;
            int maxh = (wa.bottom - wa.top) * 9 / 10;

            if (w > maxw)
            {
                w = maxw;
            }
            if (h > maxh)
            {
                h = maxh;
            }
            x = wa.left + ((wa.right - wa.left) - w) / 2;
            y = wa.top + ((wa.bottom - wa.top) - h) / 2;
        }
        SetWindowPos(g_log_hwnd, NULL, x, y, w, h,
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    }

    ShowWindow(g_log_hwnd, SW_SHOWNORMAL);
    UpdateWindow(g_log_hwnd);

    GetLocalTime(&st);
    snprintf(header, sizeof(header),
             "===== wsnOS log window - %04u-%02u-%02u %02u:%02u:%02u =====\n",
             (unsigned)st.wYear, (unsigned)st.wMonth, (unsigned)st.wDay,
             (unsigned)st.wHour, (unsigned)st.wMinute, (unsigned)st.wSecond);
    win_log_write(header, (int)strlen(header));

    ev = g_log_event;
    for (;;)
    {
        /* 唤醒条件：新的日志数据（事件）、窗口消息，或 250 ms 的
         * 安全超时。空闲时本线程不消耗 CPU。 */
        (void)MsgWaitForMultipleObjects(1, &ev, FALSE, 250, QS_ALLINPUT);

        drain_ring();

        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE))
        {
            if (msg.message == WM_QUIT)
            {
                goto cleanup;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        if (InterlockedCompareExchange(&g_closed, 0, 0) != 0)
        {
            break;
        }
    }

cleanup:
    /* 窗口（及其子控件）已消失；释放历史记录和 GDI 状态。
     * 临界区和事件是故意泄漏的：此刻可能仍有 wsnOS 任务处于
     * win_log_write() 内部，而且进程本来也正在退出。 */
    hist_clear();
    if (g_font_log_owned)
    {
        DeleteObject(g_font_log);
    }
    g_font_log = NULL;
    if (g_brush_log != NULL)
    {
        DeleteObject(g_brush_log);
        g_brush_log = NULL;
    }
    return 0;
}

/*----------------------------------------------------------------------------
 * 对外 API
 *--------------------------------------------------------------------------*/
int win_log_window_init(void)
{
    const char *env;
    HANDLE th;
    DWORD tid;

    if (g_inited)
    {
        return g_closed ? -1 : 0;
    }
    g_inited = 1;

    /* 为自动化运行 / 无头环境预留的开关。 */
    env = getenv("WSN_LOGWIN");
    if (env != NULL && env[0] != '\0' &&
        (env[0] == '0' || env[0] == 'n' || env[0] == 'N'))
    {
        return -1;
    }
    env = getenv("WSN_NO_LOGWIN");
    if (env != NULL && env[0] != '\0' && env[0] != '0')
    {
        return -1;
    }

    InitializeCriticalSection(&g_ring_cs);
    g_log_event = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (g_log_event == NULL)
    {
        DeleteCriticalSection(&g_ring_cs);
        return -1;
    }
    g_ring_cs_init = 1;

    th = CreateThread(NULL, 0, log_thread_proc, NULL, 0, &tid);
    if (th == NULL)
    {
        g_ring_cs_init = 0;
        CloseHandle(g_log_event);
        g_log_event = NULL;
        DeleteCriticalSection(&g_ring_cs);
        return -1;
    }
    CloseHandle(th);
    return 0;
}

void win_log_window_shutdown(void)
{
    HWND hwnd = g_log_hwnd;

    if (hwnd != NULL)
    {
        PostMessageW(hwnd, WM_CLOSE, 0, 0);
    }
}

int win_log_window_is_open(void)
{
    return (g_log_hwnd != NULL && g_closed == 0) ? 1 : 0;
}

#endif /* GCC_EMULATE && WSN_PLATFORM_WINDOWS */
