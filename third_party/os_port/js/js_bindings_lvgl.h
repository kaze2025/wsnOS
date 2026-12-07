/**
 * @file js_bindings_lvgl.h
 * `lv` object for JavaScript: create widgets, update them and pump LVGL.
 *
 * Only compiled into the build (CONFIG_LVGL > 0); when LVGL is disabled the
 * implementation is empty and the engine never calls into it.
 *
 * The whole LVGL session belongs to the JavaScript task: lv.init() brings up
 * the display, lv.update() runs lv_timer_handler() and dispatches widget
 * events back into JavaScript. No other task may touch LVGL.
 */

#ifndef JS_BINDINGS_LVGL_H_
#define JS_BINDINGS_LVGL_H_

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Avoid pulling lvgl.h into every file that includes this header: lv_obj_t
 * is `struct _lv_obj_t`, so the tag is enough for a pointer parameter. */
struct _lv_obj_t;
struct _lv_font_t;

/* 一层触摸回调的判定结果（js_bindings_lvgl_touch 的返回值，框架也用它）。
 *
 * 和 C 的真值语义一致 —— **0 = false，非 0 = true**：
 *
 *      return false;   →  JS_TOUCH_CONSUMED (0)   归我，外层不用再处理
 *      return true;    →  JS_TOUCH_PASS     (1)   交给外层（父控件 → 页面 → 框架）
 *      没有注册        →  JS_TOUCH_NONE    (-1)   跳过这一层
 *
 * 所以 walk 代码可以直接写 `if (!r) 截住; else if (r > 0) 放行;`，和 C 回调
 * （返回 0 = 消费、非 0 = 交还）、sys_page_t.touch（同样的约定）完全对齐。 */
#define JS_TOUCH_NONE      (-1)     /**< 这个控件没有注册该事件的回调   */
#define JS_TOUCH_CONSUMED  0        /**< 脚本返回 false：归它，到此为止  */
#define JS_TOUCH_PASS      1        /**< 脚本返回 true ：交给外层        */

/** 把一次触摸交给**一个控件**的脚本回调（`lv.on(h, "press"|"move"|
 *  "release", fn)`）。
 *
 *  宿主（框架）从按下点所在的控件开始，沿父链一层层往上调用本函数：
 *  里层返回 JS_TOUCH_CONSUMED（脚本写了 false）就停在那里，返回
 *  JS_TOUCH_PASS（脚本写了 true）就继续问外层。
 *
 *  **规范**：注册了 press / move / release 的回调必须返回 true 或 false ——
 *  true = 交给外层继续，false = 归我、到此为止。不返回的回调按 false 处理
 *  （并打一条提醒），因为"不表态"让框架和应用同时处理同一下，错误更难查。
 *
 *  @param code LV_EVENT_PRESSED / LV_EVENT_PRESSING / LV_EVENT_RELEASED
 *  @return JS_TOUCH_NONE / JS_TOUCH_CONSUMED / JS_TOUCH_PASS（见上）。 */
int  js_bindings_lvgl_touch(struct _lv_obj_t *obj, int code,
                            int32_t x, int32_t y);

/** Initialize LVGL and the Win32 display if that has not happened yet.
 *  Called by the jsui demo before the script runs, so scripts can use LVGL
 *  immediately (and `lv.init()` is then a no-op).
 *  @return 0 on success, -1 if the display could not be created. */
int js_bindings_lvgl_setup(void);

/** Non-zero once js_bindings_lvgl_setup() succeeded. */
int js_bindings_lvgl_ready(void);

/** Register the `lv` object on the current realm.
 *  Must be called after jerry_init() and js_bindings_lvgl_setup().
 *  @return 0 on success, -1 on failure. */
int js_bindings_lvgl_init(void);

/** Drop JS event callbacks held by the bindings (engine teardown).
 *  Widgets stay alive so the window keeps rendering. */
void js_bindings_lvgl_deinit(void);

/** Set the object scripts create widgets on.  NULL (the default) means "the
 *  active screen", which is what the stand-alone demos want.  A host that
 *  keeps several pages alive at once (the smartwatch puts the dial on a
 *  scrolling pager) passes its own container so a script's widgets land on
 *  its page and lv.clear() only touches them. */
void js_bindings_lvgl_set_parent(struct _lv_obj_t *parent);

/** Forget every widget handle registered by scripts.
 *
 *  Call after js_bindings_lvgl_deinit() when the C side is about to delete
 *  the widgets itself (lv_obj_clean() of the screen a script drew on, as the
 *  smartwatch host does when a mini-program exits).  Without this the
 *  bindings would keep dangling pointers to freed objects. */
void js_bindings_lvgl_forget_all(void);

/* --- per-script surface (background service) -----------------------------
 *
 * Widgets, callbacks and parent/screen settings are tagged with the owner
 * reported by js_engine_owner(): 0 is the system context (watch faces, the
 * shell), 1..N are the applications.  These calls adjust one owner's record,
 * so ending or backgrounding one application never disturbs another. */

/** Clear parent/new_parent/screen and re-enable UI writes for @p owner. */
void js_bindings_lvgl_app_reset(int owner);

/** Make @p screen the container and the answer of lv.screen() for
 *  @p owner.  Widgets the script creates land on it. */
void js_bindings_lvgl_app_set_screen(int owner, struct _lv_obj_t *screen);

/** Background (live = 0) or foreground (live != 0) UI for @p owner.  A
 *  backgrounded script keeps every widget and all of its state; mutating
 *  lv.* calls are dropped instead of being painted. */
void js_bindings_lvgl_app_set_ui_live(int owner, int live);

/** Drop only the JS event callbacks of @p owner. */
void js_bindings_lvgl_deinit_app(int owner);

/** Drop the callbacks, canvas buffers and handles of @p owner.  Call when the
 *  C side is about to delete that application's widgets. */
void js_bindings_lvgl_forget_app(int owner);

/** Pixels of an lv.canvas(h, ...) widget, for code that draws into it from C
 *  (the os.video binding blits decoded video frames straight into the canvas
 *  buffer).
 *
 *  The buffer is RGB565 and owned by the binding: it lives exactly as long as
 *  the widget, so the returned pointer must not be kept after lv.del(),
 *  lv.clear() or the script ending.
 *
 *  @param handle  the value lv.canvas() returned
 *  @param w,h     out: canvas size in pixels (optional)
 *  @param stride  out: bytes between two rows; rows are padded, so a row
 *                 holds w * 2 meaningful bytes
 *  @return the first pixel, or NULL when the handle is not a canvas. */
void *js_bindings_lvgl_canvas_data(int handle, int *w, int *h, int *stride);

/** Mark a canvas as needing a repaint after C code wrote into its buffer. */
void js_bindings_lvgl_canvas_refresh(int handle);

/** Register a font scripts can select by name: lv.set_font(h, "cjk22").
 *
 *  Numeric sizes pick LVGL's bundled Montserrat (Latin only); anything else
 *  has to be registered here.  The name string must stay valid for the life
 *  of the program - pass a literal.  Registering the same name twice
 *  replaces the font.  The smartwatch host registers its generated Chinese
 *  subset fonts so mini-programs can draw titles in them.
 *
 *  @return 0 on success, -1 when the table is full. */
int js_bindings_lvgl_register_font(const char *name,
                                   const struct _lv_font_t *font);

#ifdef __cplusplus
}
#endif

#endif /* JS_BINDINGS_LVGL_H_ */
