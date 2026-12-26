# This second loader is used only for an explicitly enabled cheat list.
.PHONY: arloader
arloader: bootloader
	$(MAKE) -C bootloader BUILD=build-ar TARGET=arload EXTRA_CFLAGS=-DXULU_AR_LOADER LOADBIN=$(TOPDIR)/data/arload.bin
	$(DEVKITARM)/bin/arm-none-eabi-gcc -mcpu=arm7tdmi -mthumb -mthumb-interwork -Os -ffreestanding -fno-jump-tables -nostdlib -Wl,-T,cheats/runtime.ld cheats/entry.s cheats/runtime.c -o data/arengine.elf
	$(DEVKITARM)/bin/arm-none-eabi-objcopy -O binary data/arengine.elf data/arengine.bin
	$(DEVKITARM)/bin/arm-none-eabi-gcc -mcpu=arm7tdmi -mthumb -mthumb-interwork -Os -ffreestanding -fno-jump-tables -nostdlib -Wa,--defsym,TWL_ENGINE=1 -Wl,--defsym,twl_engine=1,-T,cheats/runtime.ld cheats/entry.s cheats/runtime.c -o data/twlarengine.elf
	$(DEVKITARM)/bin/arm-none-eabi-objcopy -O binary data/twlarengine.elf data/twlarengine.bin
arm9/xulumenu-twl.elf: arloader
arm9/irai-preview.elf arm9/irai-write.elf: arloader
