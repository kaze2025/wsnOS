# LVGL v9.6.0 (vendored)

This directory contains the **LVGL 9.6.0** graphics library source used by the
wsnOS Windows simulator port.

## Provenance

| Field | Value |
|---|---|
| Project | https://github.com/lvgl/lvgl |
| Version | v9.6.0 |
| Release archive | `lvgl-9.6.0.tar.gz` from the v9.6.0 tag |
| License | MIT — see `LICENCE.txt` |

## What is included

Only the parts needed to build the library are vendored:

```
src/        core, widgets, draw, drivers (including the official Win32 backend)
include/    public headers
lvgl.h      umbrella header
lvgl_private.h
lv_version.h
LICENCE.txt
```

`demos/`, `examples/`, `tests/`, `docs/`, `scripts/` and the various
`env_support/` build helpers from the upstream release are **not** included.
The upstream source files themselves are unmodified.

## wsnOS integration

- Configuration: `third_party/os_port/lvgl/lv_conf.h`
- Display/input port: `third_party/os_port/lvgl/lv_port_display.c` (wsnOS API only)
- wsnOS generic display interface: `port/wsn_gui.h`; Windows BSP backend:
  `port/bsp_win32/win_gui.c`
- Demo application: `app/test/lvgl_demo.c`
- Build switch: `make -f Makefile.mingw LVGL=0|1`
- Documentation: `docs/LVGL_PORT.md`

Do not edit files in this directory unless you are updating the upstream
version; put wsnOS-specific changes in `third_party/os_port/lvgl/` instead.
