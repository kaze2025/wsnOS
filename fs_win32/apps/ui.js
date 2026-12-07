/*
 * wsnOS demo: a JavaScript "app" driving the LVGL UI.
 *
 * Run with:  wsnOS.exe jsui
 *
 * The script owns the UI loop: it builds widgets, then every frame it
 * updates them, calls lv.update() (one lv_timer_handler pass) and yields with
 * os.sleep().  Widget events (e.g. button clicks) call back into JavaScript
 * from inside lv.update().
 *
 * Bindings (see port/js/js_bindings_lvgl.c):
 *   lv.init()                     LVGL + window (already done by the demo)
 *   lv.update()                   pump LVGL once, returns ms until next pass
 *   lv.clear()                    delete everything this script created
 *   lv.label(text, x, y)          -> handle
 *   lv.button(text, x, y)         -> handle
 *   lv.set_text(h, text)
 *   lv.set_pos(h, x, y)
 *   lv.set_size(h, w, h)
 *   lv.set_color(h, 0xRRGGBB)     background
 *   lv.set_text_color(h, 0xRRGGBB)
 *   lv.on(h, "click", fn)         also "press", "release", "long", "change"
 *   lv.del(h)
 */

console.log("jsui: building UI with " + os.engine());

lv.init();      /* no-op: app/js_ui_demo.c already brought LVGL up */
lv.clear();

/* ---- header --------------------------------------------------------- */
var title = lv.label("JavaScript + LVGL", 40, 26);
lv.set_text_color(title, 0x0891b2);

var sub = lv.label("wsnOS | JerryScript 3.0.0 | LVGL 9.6", 40, 66);
lv.set_text_color(sub, 0x475569);

/* ---- button --------------------------------------------------------- */
var clicks = 0;
var btn = lv.button("Click me", 40, 130);
lv.set_color(btn, 0x6366f1);

lv.on(btn, "click", function () {
    clicks++;
    lv.set_text(btn, "Clicks: " + clicks);
    console.log("button clicked:", clicks);
});

/* ---- status line ---------------------------------------------------- */
var status = lv.label("", 40, 210);
lv.set_text_color(status, 0x1e293b);

/* ---- animated marker ------------------------------------------------ */
var dot = lv.label("*", 40, 270);
lv.set_text_color(dot, 0x16a34a);

var start = os.uptime();

while (true) {
    var t = os.uptime() - start;

    lv.set_text(status, "uptime " + t + " ms   clicks " + clicks);

    /* sin() makes the marker sweep left and right; JS maths drives LVGL. */
    var x = 360 + Math.round(Math.sin(t / 400) * 220);
    lv.set_pos(dot, x, 270);

    lv.update();    /* also re-arms the watchdog, so this loop may run forever */
    os.sleep(16);
}
