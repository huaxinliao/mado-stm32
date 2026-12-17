# Mado on STM32469I-Discovery — Host Simulator

Validate your code on Mac/Linux without the development board. The simulator directly compiles **the source code**:

| Code Used | Source |
|---|---|
| mado core (including PNG/GIF/TVG loaders and lodepng) | `../mado/src/*.c` and `../third_party/lodepng/` |
| Demo applications | `../apps/*.c` (determined by `../config.h`) |
| STM32 backend | `../mado/backend/backend_stm32.c` |
| Background loading, touch handling, and window initialization | `load_background()`, `touch_poll()`, `init_demo_apps()`, extracted directly from `../firmware/Core/Src/main.c` by the Makefile |

## 1. Automated Tests

```sh
cd STM_mado/sim
make test
```

The tests simulate touch interactions and report PASS/FAIL for each item:

0. After startup, all demo windows are created and their contents are rendered.
1. Tap a window → it moves to the top and becomes active (title bar turns blue).
2. Drag the Clock title bar → the window accurately follows the finger (+400, +120), the original area is redrawn, and no ghosting remains.
3. Drag inside a window's content area → the window **does not** move.
4. Press 7 + 2 = on the calculator → the display updates; press CLR → it resets to 0.
5. After 2 seconds, the clock's second hand moves (verifies `_gettimeofday` / twin timeout).
6. Compare the fast drag path (DMA2D) against a full CPU redraw: areas outside the window must be identical, while differences inside the window must be within 3 color levels. After releasing the window, the screen must match a full redraw.
7. When the touch controller returns `TS_ERROR` (an unrecognized gesture code) during movement, the window must still follow the finger at every step.
8. Collapse a window using `_`, drag the collapsed window, and expand it again. Brief touch interruptions must not trigger repeated toggles.

## 2. Interactive Simulation

```sh
brew install sdl2
cd STM_mado/sim
make run
```

An 800×480 window opens, representing the board's display:

- Press and drag a title bar → move the window.
- Click a window → bring it to the top.
- Click calculator buttons → perform calculations.
- Click the button on the right side of the title bar → minimize or restore the window.
- `S` → save a screenshot, `Esc` or `Q` → quit.

## What the Simulator Cannot Verify

- **DMA2D hardware**: The simulator uses the CPU fallback path. The copied rectangle regions and blending formulas are identical, but hardware rounding may differ by 1–2 color levels.
- **FT6x06 coordinate orientation and noise**: ST's BSP automatically transforms coordinates in landscape mode.
- **Performance**: A laptop is significantly faster than the 180 MHz Cortex-M4.
