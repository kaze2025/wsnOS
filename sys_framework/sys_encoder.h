/**
 * @file sys_encoder.h
 * 框架的旋转编码器（表冠）输入。
 *
 * 设备本身在 BDD 总线上（bdd/bdd_encoder/）：转动、按键，以及归纳好的
 * 单击 / 连击 / 长按。框架主循环每圈把它读到的事件交给登记的处理者；
 * 处理者（sys_framework.c 的 encoder_event()）再按触摸同样的规矩冒泡：
 * 屏幕上那个小程序 → 当前页面 → 框架（转动 = 左右切换一级界面）。
 *
 * 转动在这里做**反向防抖**：产品通过 sys_framework_config_t.encoder_debounce_ms
 * 给一个窗口（毫秒）。顺着转时蹦出来的一格反方向（往下滚突然识别到一次
 * 往上回滚）是编码器的噪声，窗口内直接丢掉；隔了窗口的反向才算用户真的
 * 要反向。按键事件不经过防抖，立刻走。
 *
 * 设备码 ↔ 框架码
 * ----------------
 * 设备的事件码是 bdd_encoder.h 的 BDD_ENCODER_*，框架给页面和脚本的是
 * sys_interface.h 的 SYS_ENCODER_*。两边各自定义、**互不依赖数值** ——
 * 本模块是唯一的翻译点（framework_code()）。设备将来多一个事件，这里不认识
 * 就丢掉，不会悄悄变成别的事件。
 *
 * 本模块自己不认识 LVGL，也不认识 JS；它只负责五件事：
 *
 *   - 打开 /vbus/encoder（没有这个设备的平台上一句话之后就什么也不做）；
 *   - 把设备事件码翻译成 SYS_ENCODER_*；
 *   - 转动的防抖（窗口由 sys_encoder_set_debounce() 设置）；
 *   - 换屏幕时把上一屏没消费的事件丢掉（context 变了就 drain）；
 *   - 把事件交给 sys_encoder_set_handler() 登记的函数。
 *
 * 只有框架任务调用它，所以没有锁。
 */

#ifndef SYS_ENCODER_H_
#define SYS_ENCODER_H_

#include "sys_interface.h"      /* SYS_ENCODER_*：框架自己的事件码 */

#ifdef __cplusplus
extern "C" {
#endif

/** 一个编码器事件，@p type 已经是框架的 SYS_ENCODER_*。
 *
 *  @param delta    转动：格数，正 = 顺时针 / 向前（其它事件为 0）
 *  @param held_ms  长按：已经按住的毫秒数（其它事件为 0）
 *
 *  注意别和公开的 sys_encoder_fn（页面的回调，返回"消费 / 交还"）混淆：
 *  这里是框架自己的一级处理函数，没有返回值。 */
typedef void (*sys_encoder_handler_t)(int type, int32_t delta,
                                      uint32_t held_ms);

/** 打开 /vbus/encoder。可在主循环之前调用任意次；设备不存在时只记一次
 *  日志，之后 poll() 为空操作。 */
void sys_encoder_init(void);

/** 登记事件处理者（NULL 注销）。 */
void sys_encoder_set_handler(sys_encoder_handler_t fn);

/** 设置**转动反向防抖**的窗口（毫秒）。0 = 用
 *  SYS_ENCODER_DEBOUNCE_DEFAULT_MS。
 *
 *  与上一次接受的转动反方向、且距它不足窗口的一格，当成噪声丢掉（就是
 *  "往下滚时突然蹦出一次往上回滚"那种）；隔了窗口才反向的照常放行。
 *  窗口越大越不被反跳干扰，真实反向也等得越久；1 基本等于不防抖。
 *  按键 / 单击 / 长按不经过它。产品通过
 *  sys_framework_config_t.encoder_debounce_ms 配置，框架在启动时调用这里；
 *  也可以在运行时调（例如设置页）。 */
void sys_encoder_set_debounce(uint32_t ms);

/** 取出所有已到达的编码器事件并交给处理者。
 *
 *  @param context  当前屏幕的身份（框架传 js_bg_owner_foreground()）。它
 *                  变了说明用户换了界面：上一屏排着队的事件属于上一屏，
 *                  这里会先 drain 掉，再开始读新的。0 是"没有应用"。
 *
 *  必须**每个主循环周期**调用：长按的每秒报告和单击的延迟报告是在读取
 *  时按时钟算出来的（见 bdd_encoder.h）。 */
void sys_encoder_poll(int context);

#ifdef __cplusplus
}
#endif

#endif /* SYS_ENCODER_H_ */
