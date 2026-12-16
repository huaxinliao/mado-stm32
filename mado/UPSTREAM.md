# mado upstream

This directory is a fork of [sysprog21/mado](https://github.com/sysprog21/mado)
(MIT license, see the copyright headers in each file), adapted for the
STM32F469I-Discovery board.

## Base

- Imported from upstream commit `ac2e88e` (2025-11-01).
- Later upstream changes ported by hand (2026-10-19): the per-pixel
  division and float removals from `02a92fc` (`poly.c`, `font.c`,
  `twin_fixed_div()` in `twin.h`), the closure tracker and memory changes
  from `62fe56c` (`closure.c`, `twin_private.h`), and the compositing
  helpers in `draw-builtin.c` (`5dd2070`).
- `../apps/`: `calc.c`, `animation.c`, `image.c`, `line.c` and `spline.c`
  are upstream `3718a8a` (2025-10-20), the version that matches this mado
  API; `multi.c` is upstream `b78b340` (2025-07-30) except that its "Blur"
  window depends on `CONFIG_DEMO_MULTI_BLUR` instead of `CONFIG_LOADER_PNG`;
  `clock.c` and `hello.c` carry STM32-specific changes.

## Layout differences from upstream

| Upstream | Here |
|---|---|
| `src/*.c` | `src/*.c` (`lodepng.c` moved to `../third_party/lodepng/`) |
| `include/twin.h`, `src/twin_private.h`, `src/log.h` | `include/` |
| `backend/*` | `backend/`: `backend_stm32.c` (this port) plus the upstream Linux backends (not built) |
| `apps/*` | `../apps/` |

## Build configuration

Options come from `../configs/Kconfig` (based on upstream's, reduced to what
this port can build); `make config` / `make defconfig` at the top of the
repository regenerate `../config.h` with the bundled Kconfiglib
(`../tools/kconfig`).  Differences from upstream:

- `include/twin.h` includes `config.h` itself, because STM32CubeIDE has no
  `-include config.h`; upstream passes it on the command line.
- Every file is compiled; `CONFIG_DEMO_*` only decide which apps
  `init_demo_apps()` starts, and the linker drops the others.
- `src/image.c` defaults the loaders to 0 again (as upstream) so that
  `config.h` alone decides.

## Upstream files kept but not built

- `backend/fbdev.c`, `linux_input.c`, `sdl.c`, `vnc.c` (+ headers): Linux
  framebuffer, input, SDL and VNC backends.
- `src/draw-pixman.c`: pixman renderer (needs libpixman).
- `src/screen-ops.c`: upstream compositing helpers; this port keeps its own
  versions in `screen.c`.
- `src/image-jpeg.c`: JPEG loader (needs libjpeg; see `../third_party/libjpeg/`).

They are excluded in `.cproject` (and `sim/Makefile`).

## Port-specific changes

- `backend/backend_stm32.c`: the STM32F469I-Discovery backend (LTDC
  framebuffer, DMA2D copies and drag acceleration, `_gettimeofday()`).

- `screen.c`: multiple damage rectangles and occlusion culling.
- `pixmap.c`: content-damage hook used by the DMA2D drag acceleration in
  `backend/backend_stm32.c`.
- `window.c`: larger touch areas, `_` toggles, debounce.
- `draw-builtin.c`: `over()` using `UQADD8` on Cortex-M4.
- `twin_private.h`: `TWIN_TITLE_HEIGHT` 28 (upstream 20), sized for touch.
- `image*.c`: file access through FatFs (SD card) instead of stdio.
- `log.h`: `log_impl()` always built, so warnings and errors still print.

## Upstream fixes not ported yet

- `6ac20a6`: closure entries dropped with their last reference (needs
  `timeout.c`, `work.c` and `closure.c` together; see the note in
  `src/closure.c`).
- `f107c07`: transformed RGB16 pixmaps read from the wrong rows
  (`draw-builtin.c`). No RGB16 pixmaps are used by this firmware.
