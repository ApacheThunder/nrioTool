#---------------------------------------------------------------------------------
.SUFFIXES:
#---------------------------------------------------------------------------------
ifeq ($(strip $(DEVKITARM)),)
$(error "Please set DEVKITARM in your environment. export DEVKITARM=<path to>devkitARM")
endif

export TARGET := xBootStrap
export TOPDIR := $(CURDIR)

# GMAE_ICON is the image used to create the game icon, leave blank to use default rule
GAME_ICON :=

# specify a directory which contains the nitro filesystem
# this is relative to the Makefile
NITRO_FILES :=

# These set the information text in the nds file
#GAME_TITLE     := My Wonderful Homebrew
#GAME_SUBTITLE1 := built with devkitARM
#GAME_SUBTITLE2 := http://devitpro.org

include $(DEVKITARM)/ds_rules

.PHONY: data bootloader clean autoboot-arm9

#---------------------------------------------------------------------------------
# main targets
#---------------------------------------------------------------------------------
all: $(TARGET).nds

ifneq ($(wildcard nrio-banner.bin),)
XULU_BANNER = -t nrio-banner.bin
else
# Older source snapshots omitted the banner binary.
XULU_BANNER = -b ../icon.bmp "XuluMenu;N-Card;By Apache Thunder"
endif

#---------------------------------------------------------------------------------
checkarm7:
	$(MAKE) -C arm7

#---------------------------------------------------------------------------------
checkarm9:
	$(MAKE) -C arm9

#---------------------------------------------------------------------------------
$(TARGET).nds : $(NITRO_FILES) arm7/$(TARGET).elf arm9/$(TARGET).elf
	@ndstool	-c $@ -7 arm7/$(TARGET).elf -9 arm9/$(TARGET).elf \
	-h 0x200 $(XULU_BANNER)
	@dlditool ../nrio.dldi $@

# Reuse the same loader as the normal browser, with a separate ARM9 build.
# The forwarder uses the portable 16 KiB driver for modern homebrew slots.
autoboot-arm9: $(TARGET).nds
	$(MAKE) -C arm9 TARGET=nrio-autoboot BUILD=build-autoboot EXTRA_CFLAGS=-DNRIO_AUTOBOOT

nrio-autoboot.nds: autoboot-arm9 nrio-autoboot.dldi
	@ndstool -c $@ -7 arm7/$(TARGET).elf -9 arm9/nrio-autoboot.elf \
		-h 0x200 -b ../icon.bmp "N-Card Autoboot;Loads boot.nds;Hold B for XMenu" \
		-g NRAB 00 NRIOAUTOBOOT
	@dlditool nrio-autoboot.dldi $@

data:
	@mkdir -p data

bootloader: data
	$(MAKE) -C bootloader LOADBIN=$(TOPDIR)/data/load.bin

#---------------------------------------------------------------------------------
arm7/$(TARGET).elf:
	$(MAKE) -C arm7

#---------------------------------------------------------------------------------
arm9/$(TARGET).elf: bootloader
	$(MAKE) -C arm9

#---------------------------------------------------------------------------------
clean:
	$(MAKE) -C arm9 clean
	$(MAKE) -C arm9 TARGET=nrio-autoboot BUILD=build-autoboot clean
	$(MAKE) -C arm7 clean
	$(MAKE) -C bootloader clean
	rm -rf data
	rm -f $(TARGET).nds nrio-autoboot.nds
