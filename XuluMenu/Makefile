#---------------------------------------------------------------------------------
.SUFFIXES:
#---------------------------------------------------------------------------------
ifeq ($(strip $(DEVKITARM)),)
$(error "Please set DEVKITARM in your environment. export DEVKITARM=<path to>devkitARM")
endif

export TARGET := xulumenu
export TOPDIR := $(CURDIR)
PYTHON ?= python3
RECOVERY_BIN := $(addprefix data/recovery_,$(addsuffix .bin,udisk stage2 nriousb))

include $(DEVKITARM)/ds_rules

.PHONY: data bootloader udiskloader clean dsi

#---------------------------------------------------------------------------------
# main targets
#---------------------------------------------------------------------------------
all: xmenu.dat xulumenu.dsi

#---------------------------------------------------------------------------------
checkarm7:
	$(MAKE) -C arm7

#---------------------------------------------------------------------------------
checkarm9: arm9/xulumenu-twl.elf

#---------------------------------------------------------------------------------
# The DSi build uses a standard ARM9 entry and includes both TWL segments.
dsi: xulumenu.dsi

xulumenu.dsi: arm7/xulumenu-twl.elf arm9/xulumenu-twl.elf nrio.dldi data/xulumenu-banner.bin Makefile
	@ndstool -c $@ -7 arm7/xulumenu-twl.elf -9 arm9/xulumenu-twl.elf \
		-t data/xulumenu-banner.bin -g XUTW 01 XULUMENU \
		-u 00030004 -z 80040000 -a 00000138 -p 0001
	@dlditool nrio.dldi $@

data:
	@mkdir -p data

data/xulumenu-banner.bin: arm9/source/xulumenu-icon.inc tools/build-banner.py | data
	$(PYTHON) tools/build-banner.py XuluMenu "$<" "$@"

data/recovery_%.bin: arm9/binaries/%.srl tools/pack-recovery.py | data
	$(PYTHON) tools/pack-recovery.py "$<" "$@"

bootloader: data
	$(MAKE) -C bootloader LOADBIN=$(TOPDIR)/data/load.bin

udiskloader: data
	$(MAKE) -C udiskloader LOADBIN=$(TOPDIR)/data/udiskloader.bin

#---------------------------------------------------------------------------------
arm7/$(TARGET).elf: arm7/Makefile $(wildcard arm7/source/* arm7/include/* common/*.h)
	$(MAKE) -C arm7

arm7/xulumenu-twl.elf: arm7/Makefile $(wildcard arm7/source/* arm7/include/* arm9/source/slot1/* common/*.h)
	$(MAKE) -C arm7 TARGET=xulumenu-twl BUILD=build-twl TWL_BUILD=1

#---------------------------------------------------------------------------------
# Both launchers use the same browser. Only the optional bridge embeds recovery.
.PHONY: apfix
apfix: | data
	$(PYTHON) tools/build-apfix.py

arm9/xulumenu-twl.elf: bootloader data/dual.bin apfix
	$(MAKE) -C arm9 TARGET=xulumenu-twl BUILD=build-menu TWL_BUILD=1 ROLE=MENU

.PHONY: split
split: all udisk-bridge.nds

xmenu.dat: arm9/xulumenu-twl.elf arm7/xulumenu-twl.elf nrio.dldi data/xulumenu-banner.bin Makefile
	@ndstool -c $@ -7 arm7/xulumenu-twl.elf -9 arm9/xulumenu-twl.elf \
		-t data/xulumenu-banner.bin -g XUFM 01 XULUMENU \
		-u 00030000 -z 80040000 -a 00000138 -p 0001
	@dlditool nrio.dldi $@

udisk-bridge.nds: arm9/xulu-bridge.elf arm7/xulumenu.elf nrio.dldi data/xulumenu-banner.bin Makefile
	@ndstool -c $@ -7 arm7/xulumenu.elf -9 arm9/xulu-bridge.elf -h 0x200 -t data/xulumenu-banner.bin
	@dlditool nrio.dldi $@

arm9/xulu-bridge.elf: bootloader udiskloader $(RECOVERY_BIN)
	$(MAKE) -C arm9 TARGET=xulu-bridge BUILD=build-bridge ROLE=BRIDGE

clean:
	@rm -rf bootloader/build-ar data/arload.bin data/arengine.bin data/arengine.elf
	rm -f xmenu.dat udisk-bridge.nds
	$(MAKE) -C arm9 TARGET=xulu-menu BUILD=build-menu clean
	$(MAKE) -C arm9 TARGET=xulu-bridge BUILD=build-bridge clean
	$(MAKE) -C arm9 clean
	$(MAKE) -C arm9 TARGET=xulumenu-twl BUILD=build-twl TWL_BUILD=1 clean
	$(MAKE) -C arm7 clean
	$(MAKE) -C arm7 TARGET=xulumenu-twl BUILD=build-twl TWL_BUILD=1 clean
	$(MAKE) -C bootloader clean
	$(MAKE) -C udiskloader clean
	rm -rf data
	rm -f $(TARGET).nds xulumenu.dsi

include cheats/build.mk
data/dual.bin: dual/engine.s dual/runtime.c dual/link.ld | data
	$(DEVKITARM)/bin/arm-none-eabi-gcc -mcpu=arm946e-s -marm -Os -ffreestanding -nostdlib -Wl,-T,dual/link.ld dual/engine.s dual/runtime.c -o data/dual.elf
	$(DEVKITARM)/bin/arm-none-eabi-nm data/dual.elf | grep '^023fa06c .* target$$'
	$(DEVKITARM)/bin/arm-none-eabi-objcopy -O binary data/dual.elf $@
