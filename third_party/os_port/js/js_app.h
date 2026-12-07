/**
 * @file js_app.h
 * Load a JavaScript application from the mounted filesystem.
 *
 * Both demos (`js`, `jsui`) use this so applications live on the simulated
 * device filesystem instead of hard-coded host paths:
 *
 *   fs_win32/apps/js_demo.js     -> wsnOS.exe js
 *   fs_win32/apps/ui.js          -> wsnOS.exe jsui
 *   wsnOS.exe js apps/hello.js   -> run a specific app
 *
 * Lookup order in js_app_load():
 *
 *   1. the path given on the command line (also tried as "apps/<name>")
 *   2. @p fs_default inside the mounted filesystem
 *   3. the first "*.js" found in "apps/" (alphabetical)
 *   4. @p flat_fallback inside the same mounted filesystem
 *   5. caller's embedded script (js_app_load() returns -1)
 *
 * Every file is read with the wsnOS fs_*() API; the JS layer never opens
 * host files itself.
 */

#ifndef JS_APP_H_
#define JS_APP_H_

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct js_app_s
{
    char  *data;       /**< NUL-terminated source; free with js_app_free() */
    size_t length;     /**< source length in bytes (without the NUL) */
    char   path[128];  /**< path the application was found at */
    int    from_fs;    /**< 1 = allocated by the FS backend (fs_free()) */
} js_app_t;

/** Mount the filesystem (if needed) and locate an application.
 *
 *  @param app           Filled on success.
 *  @param arg           Path from the command line, or NULL.
 *  @param fs_default    Default path inside the filesystem, e.g. "apps/ui.js".
 *  @param flat_fallback Fallback path inside the mounted volume
 *                       (e.g. "ui.js"), or NULL to skip.
 *  @return 0 on success, -1 when no application was found.
 */
int js_app_load(js_app_t *app, const char *arg,
                const char *fs_default, const char *flat_fallback);

/** Release the source buffer. */
void js_app_free(js_app_t *app);

#ifdef __cplusplus
}
#endif

#endif /* JS_APP_H_ */
