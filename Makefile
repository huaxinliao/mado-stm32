# Configuration for the mado STM32F469I-Discovery port.
#
# The firmware itself is built by STM32CubeIDE (import this folder as a
# project).  This Makefile only regenerates config.h from configs/Kconfig,
# like upstream mado's "make config" / "make defconfig".  Needs Python 3;
# the Kconfiglib scripts are in tools/kconfig.
#
#   make defconfig      load configs/defconfig -> .config, config.h
#   make config         interactive menu (terminal) -> .config, config.h
#   make savedefconfig  write the current .config back to configs/defconfig
#
# Rebuild in STM32CubeIDE (Project > Clean, then Build) after changing it.

PYTHON  ?= python3
KCONFIG := configs/Kconfig
KTOOLS  := tools/kconfig

.PHONY: defconfig config savedefconfig help
help:
	@sed -n '/^#   make/s/^#   //p' $(firstword $(MAKEFILE_LIST))

defconfig:
	@$(PYTHON) $(KTOOLS)/defconfig.py --kconfig $(KCONFIG) configs/defconfig
	@$(PYTHON) $(KTOOLS)/genconfig.py $(KCONFIG)
	@echo "config.h updated"

config:
	@$(PYTHON) $(KTOOLS)/menuconfig.py $(KCONFIG)
	@$(PYTHON) $(KTOOLS)/genconfig.py $(KCONFIG)
	@echo "config.h updated"

savedefconfig:
	@$(PYTHON) $(KTOOLS)/savedefconfig.py --kconfig $(KCONFIG) --out configs/defconfig
	@echo "configs/defconfig updated"
