/**
 * @file sys_deck_math.h
 * 一级界面分页器里**不依赖 LVGL** 的那部分算术：环形槽位换算和松手落点。
 *
 * 抽出来的原因很简单 —— 这两块最容易算错，又最好测（没有对象、没有状态）。
 * 分页器（sys_pager.c）用它们，`wsnOS.exe selftest` 也直接测它们
 * （app/test/sys_logic_test.c），所以改错了会当场红。
 *
 * 全部是纯函数：不读全局、不碰 LVGL、不写日志。
 */

#ifndef SYS_DECK_MATH_H_
#define SYS_DECK_MATH_H_

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** 环形分页器：物理槽位 @p slot 上摆的是第几页。@p cnt 页、旋转量 @p off。 */
static inline int deck_slot_to_page(int slot, int off, int cnt)
{
    if (cnt <= 0)
    {
        return 0;
    }
    return (((slot + off) % cnt) + cnt) % cnt;
}

/** 反过来：第 @p idx 页摆在哪个槽位上。 */
static inline int deck_page_to_slot(int idx, int off, int cnt)
{
    if (cnt <= 0)
    {
        return 0;
    }
    return (((idx - off) % cnt) + cnt) % cnt;
}

/**
 * 松手后落在哪个槽位。
 *
 * 规则（和 `pager_drag_end()` 完全一致）：
 *
 *   - 手指从 @p x0 拖了 @p dx 像素：偏移量是 `x0 - dx`，夹在这两端的槽位之间；
 *   - 取**最近**的槽位；
 *   - 但甩得够快（≥ @p fling_px_s）且位移超过 1/8 屏时，在**起手槽位**上
 *     再往手指方向多走一格 —— 短距离快甩也算翻页。
 *
 * @param x0        按下时的偏移（像素）
 * @param dx        手指水平位移（正 = 向右）
 * @param held_ms   按住时长，<= 0 时不做速度判断
 * @param width     一屏宽（一个槽位的像素数）
 * @param slots     槽位总数（= 页数）
 * @param fling_px_s 甩动阈值（像素/秒）
 * @return 目标槽位，[0, slots-1]
 */
static inline int pager_landing_slot(int32_t x0, int32_t dx, uint32_t held_ms,
                                     int32_t width, int slots, int fling_px_s)
{
    int32_t want;
    int32_t hi;
    int     t;

    if (slots <= 0 || width <= 0)
    {
        return 0;
    }
    hi = (int32_t)(slots - 1) * width;

    want = x0 - dx;
    if (want < 0)
    {
        want = 0;
    }
    if (want > hi)
    {
        want = hi;
    }
    t = (int)((want + width / 2) / width);

    if (held_ms > 0)
    {
        int32_t absdx = (dx < 0) ? -dx : dx;
        int32_t speed = (int32_t)(absdx * 1000 / (int32_t)held_ms);

        if (speed >= fling_px_s && absdx > width / 8)
        {
            t = (int)((x0 + width / 2) / width) + ((dx < 0) ? 1 : -1);
        }
    }

    if (t < 0)
    {
        t = 0;
    }
    if (t >= slots)
    {
        t = slots - 1;
    }
    return t;
}

#ifdef __cplusplus
}
#endif

#endif /* SYS_DECK_MATH_H_ */
