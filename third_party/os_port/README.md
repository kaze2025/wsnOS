# third_party/os_port — wsnOS ports of vendored libraries

This directory holds the **wsnOS-side integration code** for the third-party
libraries vendored under `third_party/`:

```
os_port/
  lvgl/    LVGL 9.6   adapter: tick/delay/memory wiring + wsnOS display & input
  js/      JerryScript 3.0.0 adapter: HAL, engine lifecycle, bindings, app loader
```

## Layering rule

Code in `os_port/` is **platform-neutral**. It may call only wsnOS generic
interfaces:

| Kind | wsnOS interface |
|---|---|
| time | `wsn_get_msec()`, `wsn_sleep()`, `MSEC2TICKS()` |
| memory | `wsn_mem_alloc()`, `wsn_mem_free()` |
| console / wall clock / exit | `port/wsn_services.h` (`wsn_console_write`, `wsn_get_unix_msec`, `wsn_get_tz_offset_min`, `wsn_system_exit`) |
| display + input | BDD devices `/vbus/lcd` (`bdd_lcd_open`/`init`/`fb`/`flush`, frame buffer in the panel's PSRAM) and `/vbus/touch` (`bdd_touch_read`, ...) |
| files | `port/fs` (`fs_read_file`, `fs_list`, `fs_free`, ...) |
| tasks | `wsn_task_create()`, `wsn_printf()` |

**No `<windows.h>`, no host I/O, no board register access, no libc `malloc`
in this directory.** Everything platform-specific lives in:

- the BDD drivers (`bdd/bdd_lcd/`, `bdd/bdd_touch/` on the
  Windows simulator; an LCD + touch driver on a board) — provide `/vbus/lcd`
  and `/vbus/touch`;
- the BSP (`port/bsp_win32/` on the Windows simulator, `port/bsp_stm32/` on a
  board) — provides the strong `wsn_services_*` symbols;
- the filesystem port backend (`port/fs/fs_backend_pc.c`,
  `port/fs/fs_backend_fatfs_example.c`) — the only place that touches host
  files or flash.

## Porting to a board

Normally **nothing in `os_port/` changes**:

1. register the board's LCD as `/vbus/lcd` and its touch/keys as
   `/vbus/touch` (a driver per device, like the Windows simulator's
   `bdd_lcd` / `bdd_touch`);
2. implement (or accept the weak defaults of) the `wsn_services_*` functions;
3. provide a filesystem backend;
4. swap the JS HAL implementation (`os_port/js/js_hal_pc.c` ->
   `js_hal_mcu_example.c`-style board file).

If a port forces an edit inside `os_port/`, the missing piece is missing from
one of the BDD device headers (`bdd/bdd_lcd/`) or from
`port/wsn_services.h` — add it there and implement it in the driver, rather
than leaking platform code into this directory.
