/****************************************************************************************************
 *  wsnOS - Windows 移植层（MinGW-w64）
 *
 *  File: cpu_init.c
 *
 *  实现说明
 *  --------------------
 *  Linux 的 GCC 模拟层在主线程中使用 SIGALRM 来驱动 SysTick 的“中断”。
 *  在 Windows 上没有等价机制能在主线程中抢占一个 Fiber，而且 Win32 Fibers
 *  与线程绑定（不能跨线程 SwitchToFiber）。
 *
 *  这里采用的策略：
 *
 *    1. 一个 CreateTimerQueueTimer 回调以 1 ms 的节拍在工作线程上运行。
 *       它不直接触碰 wsn 内核状态；只对一个“待处理 tick”计数器做
 *       InterlockedIncrement，并发出一个事件信号。
 *
 *    2. 主线程的空闲任务钩子会取出这些待处理的 tick，并在主线程内调用
 *       等价于 Linux 的 SysTick_Handler()，因为主线程是唯一能在任务之间
 *       执行 SwitchToFiber 的线程。
 *
 *    3. 用“嵌套深度计数器”模拟 SR_save / SR_restore 的“关中断”语义。
 *       不需要 EnterCriticalSection：fiber 之间是协作式的（同一线程），
 *       而 tick 线程只做 InterlockedIncrement 和 SetEvent，从不触碰内核
 *       状态，所以内核数据结构实际上永远只有一个执行上下文。计数器
 *       只用来记录 CPU_ENTER/EXIT_CRITICAL 的配对深度。
 *
 *  限制：本移植层不会抢占纯计算型任务。从不调用阻塞式 wsn API
 *  （wsn_sleep、wsn_sem_pend 等）的任务会让调度器得不到机会，因为
 *  systick 的追补只能从空闲钩子或让出点运行。协作式演示程序
 *  （sleep / sem / mqueue / mutex / timer / signal / cqueue / mem）都能正常工作；
 *  纯轮转调度（wsn_slice_test）是唯一可能因此出问题的演示程序。
 *  参见 README_WIN.md。
 ****************************************************************************************************/

#include "cpu.h"

/* IsThreadAFiber() 要求 _WIN32_WINNT >= 0x0500。必须在引入 <windows.h>
 * 之前定义它（注意：wsn_internal.h 也会包含 <windows.h>，而我们的头文件
 * 会在本定义生效之前先拉入 wsn_internal.h，所以就放在这里做防御性定义，
 * 并通过构建系统保证）。
 */
#ifndef _WIN32_WINNT
#  define _WIN32_WINNT 0x0600   /* Vista 及以上：暴露 IsThreadAFiber 所必需 */
#endif
#include <windows.h>
#include <fibersapi.h>   /* 在 mingw-w64 中 IsThreadAFiber 位于此头文件 */

/* 模拟“关中断”的嵌套深度。只有主线程（及其 fiber）会读写它，
 * 所以不需要原子操作，也不需要一个真正的 Win32 临界区。 */
static volatile LONG    g_irq_nest      = 0;

static HANDLE           g_tick_timer    = NULL;
static HANDLE           g_tick_event    = NULL;   /* 由定时器回调置信号 */
static volatile LONG    g_tick_pending  = 0;

/* 高精度 tick 源：可等待定时器 + 专用线程，见 timer_init()。 */
static HANDLE           g_hres_timer    = NULL;
static HANDLE           g_hres_thread   = NULL;
static volatile LONG    g_hres_run      = 0;

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

static VOID CALLBACK SysTick_TimerCallback(PVOID lpParam,
                                           BOOLEAN TimerOrWaitFired);

/* QueryPerformanceCounter 相关状态。这里 tick_count 由墙上时钟驱动，
 * 而不是统计定时器回调次数 —— 因为无论 timeBeginPeriod(1) 怎么设置，
 * Windows 10/11 都会把后台进程的定时器分辨率限制到一个 ~15.6 ms 的
 * 批次上。用墙上时钟可以让 OS_MSEC_PER_SYSTICK 的语义在所有 Windows
 * 版本上都保持准确（1 个 tick == 1 ms 真实时间）。
 *
 * 批次粒度本身也有代价：wsn_sleep() 以 tick 计，而 tick 只在该批次上
 * 推进，于是任何小于一批的睡眠都会被圆整到 15.6 ms —— LVGL 的 16 ms
 * 刷新/输入周期因此实际落到 ~30 ms，翻页只有 ~30 帧/s。timer_init() 里的
 * 高精度可等待定时器把 tick 真正送到约 1 ms，这一项直接决定 UI 的帧率。 */
static LARGE_INTEGER    g_pc_freq;                /* 每秒计数      */
static LARGE_INTEGER    g_pc_last;                /* 上次取用时间戳 */
static BOOL             g_pc_inited     = FALSE;

/* wsn_get_msec() 的基准：bsp_init() 时读取的 QPC 值。 */
static LARGE_INTEGER    g_msec_base;
static BOOL             g_msec_base_set = FALSE;

/* 前置声明：SysTick_Handler 等价函数所需的内核侧符号。 */
extern WSN_VOID systick_process(WSN_U8 irq_num, WSN_VOID *arg);

/* ------------------------------------------------------------------ */
/* 运行在 TimerQueue 工作线程上的 SysTick 回调。                      */
/* 保持极简 —— 只增加待处理计数器。                                   */
/* ------------------------------------------------------------------ */
/* 高精度 tick 线程：等待那个 1 ms 的可等待定时器，然后走与定时器队列
 * 回调完全相同的信号路径。 */
static DWORD WINAPI hres_tick_thread(LPVOID lpParam)
{
    (void)lpParam;

    while (InterlockedCompareExchange(&g_hres_run, 1, 1) == 1) {
        if (WaitForSingleObject(g_hres_timer, 200) == WAIT_OBJECT_0) {
            SysTick_TimerCallback(NULL, FALSE);
        }
    }
    return 0;
}

static VOID CALLBACK SysTick_TimerCallback(PVOID lpParam, BOOLEAN TimerOrWaitFired)
{
    (void)lpParam;
    (void)TimerOrWaitFired;
    InterlockedIncrement(&g_tick_pending);
    /* 唤醒阻塞在 win32_drain_pending_ticks 里 WaitForSingleObject 上的
     * 主线程（该函数由空闲钩子驱动）。没有这一步，主线程会一直用
     * Sleep(0) 空转，把这个工作线程饿死 —— 定时器回调只会触发一次。 */
    if (g_tick_event != NULL) {
        SetEvent(g_tick_event);
    }
}

/* 在*主*线程中运行等价于 Linux 的 SysTick_Handler 的逻辑。
 * 之所以导出，是为了让 wsn_port.c 的 wsn_idle_task_hook() 能驱动它。
 *
 * 它让主线程阻塞在 g_tick_event 上，直到定时器回调触发
 * （工作线程执行 SetEvent）或 100ms 超时（防御性超时，
 * 让卡住的情况也有机会恢复）。这就是让定时器工作线程真正跑起来的
 * 让出点 —— 早期版本用 Sleep(0)，结果退化成忙等，因为工作线程
 * 大多数时候都不处于“可运行”状态。 */
/* 单次取用最多投递的 tick 数。当定时器工作线程长时间得不到调度时
 * （例如进程被调试器暂停过），用它来限制追补的突发量。
 * 1000 ms 的追补对任何真实演示都绰绰有余，同时也能保护内核，
 * 避免大量唤醒在同一临界区内同时涌向就绪链表。 */
#define WSN_WIN32_MAX_CATCHUP_TICKS  1000

/* ------------------------------------------------------------------ */
/* wsn_get_msec() - 自 bsp_init() 起的墙上时钟毫秒数。                 */
/*                                                                     */
/* 在其他移植层上，内核把 wsn_get_msec() 定义为 TICKS2MSEC(wsn_tick_count)。 */
/* 这里 tick 计数只有在空闲任务取用待处理 tick 时才会前进，也就是说    */
/* 任务自旋时它会停住，因此不能当作单调时钟使用。                      */
/* 读取与 tick 泵相同的 QPC，可以保持 OS_MSEC_PER_SYSTICK == 1 ms     */
/* 的语义。                                                            */
/* ------------------------------------------------------------------ */
WSN_U32 wsn_get_msec(void)
{
    LARGE_INTEGER now;
    LONGLONG ms;

    if (!g_msec_base_set || g_pc_freq.QuadPart < 1000) {
        /* 尚未初始化（或不支持 QPF）：退回到 tick 计数。 */
        return (WSN_U32)TICKS2MSEC(wsn_tick_count);
    }

    QueryPerformanceCounter(&now);
    ms = ((now.QuadPart - g_msec_base.QuadPart) * 1000LL) / g_pc_freq.QuadPart;
    return (WSN_U32)(ms > 0 ? ms : 0);
}

void win32_drain_pending_ticks(void)
{
    /* 让出：在这里阻塞，直到定时器工作线程执行 SetEvent。超时是一个
     * 防御性上限；正常情况事件会按定时器队列的实际速率触发
     * （请求约 1 ms，在受节流的 Win10/11 后台进程中实际约 15.6 ms）。 */
    if (g_tick_event != NULL) {
        WaitForSingleObject(g_tick_event, 100);
    }

    /* 清零待处理计数器 —— 并不用它驱动 tick_count；tick 计数由下面的
     * 墙上时钟驱动，这个计数器只是用来把本线程从等待中唤醒。 */
    LONG raw_pending = InterlockedExchange(&g_tick_pending, 0);
    (void)raw_pending;

    /* 计算距上次取用经过的墙上时钟毫秒数。 */
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (!g_pc_inited) {
        g_pc_last  = now;
        g_pc_inited = TRUE;
        return;  /* 跳过第一次取用 - 还没有可测量的时间差 */
    }

    LONGLONG elapsed_counts = now.QuadPart - g_pc_last.QuadPart;
    LONGLONG ticks_to_fire  = (elapsed_counts * (LONGLONG)1000)
                              / g_pc_freq.QuadPart
                              / (LONGLONG)OS_MSEC_PER_SYSTICK;

    if (ticks_to_fire <= 0) {
        return;  /* 经过时间不足 1 个 tick；等下一次取用 */
    }
    if (ticks_to_fire > WSN_WIN32_MAX_CATCHUP_TICKS) {
        ticks_to_fire = WSN_WIN32_MAX_CATCHUP_TICKS;
    }

    /* 把 g_pc_last 精确推进到即将投递的 tick 数对应的位置，
     * 避免舍入误差随时间累积漂移。 */
    g_pc_last.QuadPart += (ticks_to_fire * (LONGLONG)OS_MSEC_PER_SYSTICK
                           * g_pc_freq.QuadPart) / (LONGLONG)1000;

    while (ticks_to_fire-- > 0) {
        /* 与 port/bsp_linux/cpu_init.c 中的 Linux SysTick_Handler() 保持一致 */
        CPU_SR_ALLOC();
        WSN_ENTER_INTERRUPT();
    #if (CONFIG_IRQ_PATTERN > 0)
        port_irq_process(SYSTICK_IRQ);
    #else
        systick_process(WSN_NULL, (WSN_VOID *)WSN_NULL);
    #endif
        WSN_EXIT_INTERRUPT();
    }
}

static void timer_init(void)
{
    if (g_tick_timer != NULL || g_hres_timer != NULL) {
        return;
    }

    /* 优先用高精度可等待定时器（Windows 10 1803+）：它不受 timeBeginPeriod
     * 和后台进程定时器合并的 15.6 ms 限制，能让 tick 真正按 1 ms 到来。
     * 这直接决定 wsn_sleep() 的分辨率 —— 15.6 ms 的粒度会把 LVGL 的
     * 刷新/输入周期一起量化到 ~30 帧/s。 */
    g_hres_timer = CreateWaitableTimerExW(NULL, NULL,
                                          CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                          TIMER_ALL_ACCESS);
    if (g_hres_timer != NULL) {
        LARGE_INTEGER due;

        due.QuadPart = -(LONGLONG)(OS_MSEC_PER_SYSTICK * 10000UL);   /* 1 ms */
        if (SetWaitableTimer(g_hres_timer, &due,
                             (LONG)OS_MSEC_PER_SYSTICK, NULL, NULL, FALSE)) {
            InterlockedExchange(&g_hres_run, 1);
            g_hres_thread = CreateThread(NULL, 0, hres_tick_thread, NULL, 0,
                                         NULL);
        }
        if (g_hres_thread == NULL) {
            CloseHandle(g_hres_timer);
            g_hres_timer = NULL;
        }
    }

    if (g_hres_timer != NULL) {
        return;
    }

    /* 退回原来的定时器队列：周期 1 ms，语义为触发一次后自动重复。
     * WT_EXECUTEINTIMERTHREAD：回调直接在定时器线程上执行，
     * 而不是被派发到 IO 线程池。这样做是安全的，因为回调极小
     * （原子自增 + SetEvent），并且可以避免使用 WT_EXECUTEDEFAULT 时
     * 观察到的线程池饥饿：只有第一次回调触发，后续回调再也得不到调度。 */
    if (!CreateTimerQueueTimer(&g_tick_timer,
                               NULL,
                               SysTick_TimerCallback,
                               NULL,
                               (DWORD)OS_MSEC_PER_SYSTICK,   /* DueTime  */
                               (DWORD)OS_MSEC_PER_SYSTICK,   /* Period   */
                               WT_EXECUTEINTIMERTHREAD)) {
        cpu_printf("!! CreateTimerQueueTimer failed: 0x%lx\r\n",
                   (unsigned long)GetLastError());
    }
}

static void timer_uninit(void)
{
    if (g_hres_thread != NULL) {
        InterlockedExchange(&g_hres_run, 0);
        if (g_hres_timer != NULL) {
            CancelWaitableTimer(g_hres_timer);  /* 唤醒等待中的线程 */
        }
        WaitForSingleObject(g_hres_thread, 200);
        CloseHandle(g_hres_thread);
        g_hres_thread = NULL;
    }
    if (g_hres_timer != NULL) {
        CloseHandle(g_hres_timer);
        g_hres_timer = NULL;
    }
    if (g_tick_timer != NULL) {
        /* INVALID_HANDLE_VALUE 表示“等待未完成的回调执行完”。这样可以
         * 避免在回调尚未执行完时就把定时器销毁。 */
        DeleteTimerQueueTimer(NULL, g_tick_timer, INVALID_HANDLE_VALUE);
        g_tick_timer = NULL;
    }
    g_tick_pending = 0;
}

/* ------------------------------------------------------------------ */
/* CPU SR 保存/恢复 —— 用嵌套深度模拟“关中断”。                        */
/*                                                                     */
/* fiber 是同一线程内的协作式切换，tick 线程只碰 g_tick_pending 和     */
/* g_tick_event，因此这里没有任何需要真正互斥的内核状态：一次       */
/* EnterCriticalSection 只会给每次临界区进出都加上内核调用开销。       */
/* ------------------------------------------------------------------ */
CPU_SR cpu_sr_save(void)
{
    CPU_SR sr = (g_irq_nest == 0) ? (CPU_SR)1 : (CPU_SR)0;

    ++g_irq_nest;
    return sr; /* 与 Linux 移植层的约定一致：1 表示“原本是开启的” */
}

void cpu_sr_restore(CPU_SR sr)
{
    (void)sr;
    if (g_irq_nest > 0) {
        --g_irq_nest;
    }
}

/* ------------------------------------------------------------------ */
/* 基于 Fibers 的上下文切换                                           */
/* ------------------------------------------------------------------ */
void cpu_first_switch(void)
{
    /* 把调用方（主）线程转换为 Fiber，这样才能使用 SwitchToFiber。
     * 重入时是幂等的（后续调用返回同一个句柄）。 */
    if (!IsThreadAFiber()) {
        ConvertThreadToFiber(NULL);
    }
    /* main() 是在一次 CPU_ENTER_CRITICAL() 里走到这里的，而它离开那次
     * 临界区的那一步永远不会再执行（SwitchToFiber 不再返回主 fiber）。
     * 所以先把深度清零，否则之后所有临界区都会以为中断已经是关着的。 */
    g_irq_nest = 0;
    /* 激活第一个任务。由于 wsn_os_start 会把 wsn_active_tcb 设为空闲 TCB，
     * 这里就是把控制权交给空闲 Fiber。从此以后，主线程再也不会
     * 返回 wsn_os_start。 */
    SwitchToFiber((LPVOID)wsn_active_tcb->p_task_stack);
}

void cpu_context_switch(void)
{
    /* SwitchToFiber 会隐式保存当前 Fiber 的上下文，因此不需要再写回
     * wsn_highest_tcb（与 Linux 的 swapcontext 不同）。 */
    SwitchToFiber((LPVOID)wsn_active_tcb->p_task_stack);
}

void cpu_enable_irqs(void)  { timer_init();   }
void cpu_disable_irqs(void) { timer_uninit(); }

void bsp_init(void)
{
    /* 自动重置、初始无信号的事件。SysTick_TimerCallback 置信号，
     * win32_drain_pending_ticks 等待它。在这里只创建一次。 */
    if (g_tick_event == NULL) {
        g_tick_event = CreateEvent(NULL, FALSE, FALSE, NULL);
        if (g_tick_event == NULL) {
            cpu_printf("!! CreateEvent failed: 0x%lx\r\n",
                       (unsigned long)GetLastError());
        }
    }

    /* QueryPerformanceCounter 是耗时计算的权威来源。在 Windows XP 及以上
     * 系统中，QPF 在整个系统生命周期内保证恒定，因此只需读取一次并缓存。 */
    if (!QueryPerformanceFrequency(&g_pc_freq) || g_pc_freq.QuadPart == 0) {
        cpu_printf("!! QueryPerformanceFrequency unsupported - ticks will not advance\r\n");
        g_pc_freq.QuadPart = 1;  /* 避免取用时除以 0 */
    }
    g_pc_inited = FALSE;  /* 将在第一次取用时初始化 */

    /* wsn_get_msec() 的时间基准点。 */
    if (!g_msec_base_set) {
        QueryPerformanceCounter(&g_msec_base);
        g_msec_base_set = TRUE;
    }

    /* 请求 1 ms 的系统定时器分辨率。Windows 10 1903 及以上版本对非前台
     * 进程可能静默忽略该请求；无论如何，上面基于墙上时钟的取用逻辑都能
     * 补偿。当进程确实处于前台时它仍然有用，因为它能让定时器工作线程
     * 约 1 ms 触发一次，而不是约 15 ms。 */
    timeBeginPeriod(1);
}

void cpu_systick_irq_enable(unsigned char irq_num)
{
    (void)irq_num;
    cpu_printf(" systick interrupt is enable...\r\n");
    timer_init();
}

void cpu_systick_irq_disable(unsigned char irq_num)
{
    (void)irq_num;
    cpu_printf(" systick interrupt is disable...\r\n");
    timer_uninit();
}

#if (CONFIG_IRQ_PATTERN > 0)
void irq_enable(unsigned char irq_num)
{
    /* 除 SYSTICK_IRQ 走 cpu_systick_irq_enable() 之外，
     * Windows 上不模拟任何外设中断。 */
    (void)irq_num;
}

void irq_disable(unsigned char irq_num)
{
    (void)irq_num;
}
#endif

/* 注意：wsn_tick_hook / wsn_idle_task_hook / port_bdd_init 定义在
 * port/wsn_port.c（其 _WIN32 分支）中。它们会调用上面导出的
 * win32_drain_pending_ticks()。把它们留在那里，可以让钩子这一层
 * 集中在一个文件里，与 Linux 移植层共享。 */
