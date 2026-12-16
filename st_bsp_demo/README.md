# ST BSP demo (not built)

The original STM32CubeF4 `Projects/STM32469I-Discovery/Examples/BSP`
example this port started from: its demo sources (`Src/`), their image
headers (`Inc/`, `Inc/elements/`), the IAR (`EWARM/`) and Keil
(`MDK-ARM/`) projects, the audio sample (`Binary/`) and ST's `readme.txt`.

These files are kept for reference only. They are **not** part of the
mado firmware build, and the IAR/Keil projects build the original demo,
not this firmware. Building them also needs the STM32CubeF4 audio, QSPI
and EEPROM drivers, which are not included in `../third_party/`.

Licensed by STMicroelectronics; see the headers of each file.
