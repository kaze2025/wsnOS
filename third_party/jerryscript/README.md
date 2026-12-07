# JerryScript v3.0.0 (amalgamated)

Vendored copy of the [JerryScript](https://github.com/jerryscript-project/jerryscript)
JavaScript engine, release **v3.0.0** (2024-12-18), Apache-2.0.

This directory contains the **amalgamated** build produced by JerryScript's own
`tools/amalgam.py`:

| File | Contents |
|---|---|
| `jerryscript.c` | The whole engine (parser, VM, builtins, API) as one translation unit |
| `jerryscript.h` | Public API (`jerry_init`, `jerry_parse`, `jerry_function_external`, ...) |
| `jerryscript-config.h` | Compile-time defaults; every macro is `#ifndef`-guarded, so the build can override them with `-D` |
| `LICENSE` | Apache License 2.0 |

Upstream file layout (`jerry-core/`, `jerry-port/`, `jerry-ext/`) is *not* copied.
The amalgamation is the supported single-file distribution and keeps the
wsnOS tree small.

## How wsnOS builds it

`Makefile.mingw` (when `JS=1`) adds `jerryscript.c` to the object list and
defines:

| Macro | Value | Why |
|---|---|---|
| `JERRY_GLOBAL_HEAP_SIZE` | 512 | Fixed engine heap in KB (the PC and MCU builds use the same model) |
| `JERRY_MODULE_SYSTEM` | 0 | ES modules are not wired to a filesystem in this port |
| `JERRY_VM_HALT` | 1 | Enables `jerry_halt_handler`, used to abort runaway scripts |
| `JERRY_ERROR_MESSAGES` | 1 | Human-readable messages on exceptions |
| `JERRY_NDEBUG` | 1 | Release build: no engine assertions |

For a bare-metal target see [../../docs/JS_PORT.md](../../docs/JS_PORT.md) -
lower `JERRY_GLOBAL_HEAP_SIZE` to fit the board's RAM and trim
`JERRY_BUILTIN_*` if flash is tight.

## Updating

```bash
git clone https://github.com/jerryscript-project/jerryscript
cd jerryscript && git checkout v3.x.y
python3 tools/amalgam.py --output-dir /tmp/jerry-amalgam jerry-core jerry-ext
cp /tmp/jerry-amalgam/jerryscript.c \
   /tmp/jerry-amalgam/jerryscript.h \
   /tmp/jerry-amalgam/jerryscript-config.h ./
```

Then re-check the port layer in `third_party/os_port/js/` against the new
`jerryscript-port.h` (port API has changed several times across major
versions) and rebuild with `JS=1`.

Do not edit the files in this directory; keep local changes in `third_party/os_port/js/`.
