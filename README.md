# mado-stm32

A port of [sysprog21/mado](https://github.com/sysprog21/mado) — a lightweight, compositing window system — to the STM32F469I-Discovery board. Features a DMA2D-accelerated backend, multi-window touch UI.

## Features

- **DMA2D acceleration**: fast window drag with CPU fallback
- **Touch input**: FT6x06 capacitive panel with single-touch
- **Asset pipeline**: PNG / GIF / TVG loaders from SD card (FatFs)
- **Configurable**: `make config` to enable/disable apps and features

## Quick Start

**Requirements:**
- STM32CubeIDE 1.19.0
- STM32F469I-Discovery board + USB cable
- SD card with `assets/` files (see below)

### Prepare the SD Card

Copy the asset files to the SD card root and insert the SD card into the board before power-on.

### Build and Flash

```bash
cd mado-stm32
make config
make
```

Open the project in STM32CubeIDE, then:
1. Connect the USB cable to the board
2. Click **Run** to flash to the board

## Project Structure

```
STM_mado/
├── firmware/          STM32CubeIDE project
│   ├── Core/          main.c, startup, system init
│   └── fatfs/         FatFs config
├── mado/              Ported mado source
│   ├── src/           twin core, rendering, input dispatch
│   ├── backend/       backend_stm32.c (LTDC + DMA2D), Linux backends
│   └── include/       twin.h, config.h
├── apps/              Demo applications (Clock, Calculator, etc.)
├── third_party/       STM32CubeF4, lodepng
├── assets/            tux.png, nyancat.gif, *.tvg (on SD card)
├── sim/               Host simulator
├── configs/Kconfig    Feature options
└── Makefile           Top-level build + config management
```

## License

MIT. See [LICENSE](LICENSE) and [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## References

- [STM32F469I-Discovery](https://www.st.com/en/evaluation-tools/32f469idiscovery.html)
- [STM32CubeF4 HAL](https://github.com/STMicroelectronics/STM32CubeF4)
