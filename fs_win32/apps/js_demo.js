/*
 * wsnOS JavaScript demo script.
 *
 * Run with:  wsnOS.exe js
 *
 * This file is loaded from scripts/js_demo.js (or js_demo.js next to the
 * executable). If neither exists, the demo falls back to an embedded script.
 *
 * Available bindings:
 *   console.log(...)   print values
 *   os.uptime()        milliseconds since boot
 *   os.sleep(ms)       sleep (yields to other wsnOS tasks)
 *   os.engine()        engine name/version
 */

console.log("hello from " + os.engine() + " on wsnOS");

var start = os.uptime();

/* Blink five times, 200 ms apart. Each os.sleep() yields the CPU. */
for (var i = 1; i <= 5; i++) {
    console.log("tick " + i + "  uptime=" + (os.uptime() - start) + " ms");
    os.sleep(200);
}

console.log("script done after " + (os.uptime() - start) + " ms");

/* Ordinary ES5.1 / ES2025 JavaScript is available. */
function fib(n) {
    return n < 2 ? n : fib(n - 1) + fib(n - 2);
}
console.log("fib(15) = " + fib(15));

var names = ["wsnOS", "JerryScript", "LVGL"];
console.log("joined:", names.join(" + "));

var info = { board: "PC simulator", memory: "512 KB heap", ok: true };
console.log("object:", JSON.stringify(info));

var when = new Date();
console.log("date:", when.toString());

/* Error handling inside the script is plain JavaScript. */
try {
    null.boom();
} catch (e) {
    console.log("caught:", e.name + ": " + e.message);
}

/*
 * The engine has a 5 s watchdog (JS_TIMEOUT_MS in app/js_demo.c).
 * Uncomment the line below to prove it works - the demo prints
 * "[js] watchdog: script timed out" and keeps running.
 */
// while (true) {}
