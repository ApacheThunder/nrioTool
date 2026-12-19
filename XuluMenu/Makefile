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
all: $(TARGET).nds

#---------------------------------------------------------------------------------
checkarm7:
	$(MAKE) -C arm7

#---------------------------------------------------------------------------------
checkarm9:
	$(MAKE) -C arm9

#---------------------------------------------------------------------------------
$(TARGET).nds : arm7/$(TARGET).elf arm9/$(TARGET).elf nrio.dldi nrio-banner.bin Makefile
	@ndstool	-c $@ -7 arm7/$(TARGET).elf -9 arm9/$(TARGET).elf \
	-h 0x200 -t nrio-banner.bin
	@dlditool nrio.dldi $@

# The DSi build uses a standard ARM9 entry and includes both TWL segments.
dsi: xulumenu.dsi

xulumenu.dsi: arm7/xulumenu-twl.elf arm9/xulumenu-twl.elf nrio.dldi nrio-banner.bin Makefile
	@ndstool -c $@ -7 arm7/xulumenu-twl.elf -9 arm9/xulumenu-twl.elf \
		-t nrio-banner.bin -g XUTW 01 XULUMENU \
		-u 00030004 -z 80040000 -a 00000138 -p 0001
	@dlditool nrio.dldi $@

data:
	@mkdir -p data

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
arm9/$(TARGET).elf: bootloader udiskloader $(RECOVERY_BIN)
	$(MAKE) -C arm9

arm9/xulumenu-twl.elf: bootloader udiskloader $(RECOVERY_BIN)
	$(MAKE) -C arm9 TARGET=xulumenu-twl BUILD=build-twl TWL_BUILD=1

#---------------------------------------------------------------------------------
# The file menu has a DS-compatible entry and separate DSi segments.
# Keep the existing all/dsi outputs available for installed carts.
.PHONY: split
split: xmenu.dat udisk-bridge.nds

xmenu.dat: arm9/xulu-menu.elf arm7/xulumenu-twl.elf nrio.dldi nrio-banner.bin Makefile
	@ndstool -c $@ -7 arm7/xulumenu-twl.elf -9 arm9/xulu-menu.elf \
		-t nrio-banner.bin -g XUFM 01 XULUMENU \
		-u 00030000 -z 80040000 -a 00000138 -p 0001
	@dlditool nrio.dldi $@

udisk-bridge.nds: arm9/xulu-bridge.elf arm7/xulumenu.elf nrio.dldi nrio-banner.bin Makefile
	@ndstool -c $@ -7 arm7/xulumenu.elf -9 arm9/xulu-bridge.elf -h 0x200 -t nrio-banner.bin
	@dlditool nrio.dldi $@

arm9/xulu-menu.elf: bootloader udiskloader $(RECOVERY_BIN)
	$(MAKE) -C arm9 TARGET=xulu-menu BUILD=build-menu TWL_BUILD=1 ROLE=MENU

arm9/xulu-bridge.elf: bootloader udiskloader $(RECOVERY_BIN)
	$(MAKE) -C arm9 TARGET=xulu-bridge BUILD=build-bridge ROLE=BRIDGE

clean:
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
