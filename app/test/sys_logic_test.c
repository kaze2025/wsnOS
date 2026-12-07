/**
 * @file sys_logic_test.c
 * 框架里**纯算术**的自检：环形槽位换算、松手落点。
 *
 * 这两块最容易算错，而且错了是静默的（页面翻错一格、收面板落到别的页），
 * 端到端手势测试不一定每次都踩到。它们已经被抽进 sys_deck_math.h —— 不依赖
 * LVGL、不碰任何全局状态，所以可以在这里直接断言。
 *
 *   wsnOS.exe selftest        （失败时返回码 1）
 *   make -f Makefile.mingw test
 *
 * 只在模拟器上编（需要 printf 与进程退出码）。
 */

#include "wsn_config.h"

#if (GCC_EMULATE > 0)

#include "wsn_api.h"

#include "sys_deck_math.h"

#include <stdio.h>

static int g_fail;

static void check(int ok, const char *what, int a, int b)
{
    if (ok)
    {
        printf("  ok    %s\n", what);
    }
    else
    {
        printf("  FAIL  %s  (got %d, want %d)\n", what, a, b);
        g_fail++;
    }
}

/* 环形换算：对任意页数、任意旋转量，两个方向必须互逆。 */
static void test_ring(void)
{
    int cnt;
    int off;
    int i;

    printf("[selftest] deck ring\n");

    for (cnt = 1; cnt <= 8; cnt++)
    {
        for (off = 0; off < cnt; off++)
        {
            for (i = 0; i < cnt; i++)
            {
                int slot = deck_page_to_slot(i, off, cnt);
                int back = deck_slot_to_page(slot, off, cnt);

                if (back != i)
                {
                    check(0, "deck ring round-trip", back, i);
                    return;
                }
                if (slot < 0 || slot >= cnt)
                {
                    check(0, "deck ring slot in range", slot, cnt - 1);
                    return;
                }
            }
        }
    }
    check(1, "deck ring round-trip (cnt 1..8, every rotation)", 0, 0);

    /* 旋转量 1、4 页：槽位 0 上是第 3 页（(0+1)%4） */
    check(deck_slot_to_page(0, 1, 4) == 1, "slot 0 + off 1 of 4 -> page 1", 0, 0);
    check(deck_page_to_slot(0, 1, 4) == 3, "page 0 with off 1 of 4 -> slot 3", 0, 0);
}

/* 松手落点：位移过半翻页、快甩不足半页也翻、两端夹住。 */
static void test_landing(void)
{
    const int W = 466;              /* 和面板一致 */
    const int N = 4;
    int t;

    printf("[selftest] pager landing\n");

    /* 没动：停在原槽位 */
    t = pager_landing_slot(466, 0, 200, W, N, 1000);
    check(t == 1, "no movement stays", t, 1);

    /* 慢速拖过半屏（左）：下一格 */
    t = pager_landing_slot(466, -300, 800, W, N, 1000);
    check(t == 2, "slow half-page drag turns", t, 2);

    /* 慢速拖不到半屏：不翻 */
    t = pager_landing_slot(466, -100, 800, W, N, 1000);
    check(t == 1, "slow short drag stays", t, 1);

    /* 快速短甩（100 px / 40 ms = 2500 px/s > 1000，且超过 1/8 屏）：翻一页 */
    t = pager_landing_slot(466, -100, 40, W, N, 1000);
    check(t == 2, "fast flick turns with less than half a page", t, 2);

    /* 同样位移、同样速度，但只 30 px（< 1/8 屏 = 58 px）：不翻 */
    t = pager_landing_slot(466, -30, 10, W, N, 1000);
    check(t == 1, "tiny flick keeps the page", t, 1);

    /* 右拖到头：夹在最后一格 */
    t = pager_landing_slot(0, 300, 200, W, N, 1000);
    check(t == 0, "drag right at the first slot clamps", t, 0);

    /* 左拖超过尾格：夹在最后一格 */
    t = pager_landing_slot(3 * W, -300, 800, W, N, 1000);
    check(t == 3, "drag left at the last slot clamps", t, 3);

    /* 一段连续拖动（跟手时的每帧）不会越界 */
    {
        int32_t x0 = 2 * W;
        int32_t dx;

        for (dx = -2 * W; dx <= 2 * W; dx += 37)
        {
            t = pager_landing_slot(x0, dx, 300, W, N, 1000);
            if (t < 0 || t >= N)
            {
                check(0, "landing in range for every dx", t, N - 1);
                return;
            }
        }
        check(1, "landing in range for every dx", 0, 0);
    }
}

void wsn_logic_test(void)
{
    g_fail = 0;

    printf("\n[selftest] shell pure-logic checks\n\n");
    test_ring();
    test_landing();

    if (g_fail == 0)
    {
        printf("\n[selftest] PASS\n");
        exit(0);
    }
    printf("\n[selftest] FAIL (%d check(s))\n", g_fail);
    exit(1);
}

#else /* !GCC_EMULATE */

void wsn_logic_test(void) { }

#endif
