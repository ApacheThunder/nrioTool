# Native retail launch

The direct launcher follows the stock XMenu 2.56 sequence. It builds a
table from the ROM's FAT chain and the linked NRIO driver's physical translation,
prepares the save through the ordinary stock SRAM window, and activates the
verified table on ARM9. The ARM7 loader reloads the table from physical NAND
and reads the header and executables through it. The running game uses B7 at
the same `0xB11802FE` timing used by stock XMenu.

## Launching from DSi mode

Run `make dsi` to build `xulumenu.dsi`, then start it from Unlaunch on
the DSi SD card with the N-Card inserted. Select a DS or DSi-enhanced
game on the N-Card and press **A**. Saves use the stock SRAM window and
write back to the N-Card when the DSi browser next opens. The DS path
loads both executables from mapped NAND on ARM7. DSi-enhanced games
use four staged binaries and a B7 sample check.

The DSi build needs a DSi-mode entry and a compatible memory-bank
layout for DSi-enhanced games. The installed uDisk build still starts
through the cart's DS boot path. DSi-exclusive games and DSiWare are
outside this launch path.

## NAND map publication

Stock tries eight 128 KiB slots in the 1 MiB window at
`0x300000–0x3FFFFF`. It compares the 2 KiB page-rounded table first, then
erases and writes on mismatch and verifies the new contents. On 256 KiB
NAND an erase covers two adjacent slots. XuluMenu does not wipe the
window. It validates capacity and separation from the FTL. If a marker
byte is set, the launcher only reclaims a block whose entire contents
match stock map slots or erased pages. A lone marker byte still prevents
erase. After reclaiming a block, it verifies the entire erase and writes
the replacement with explicit `FF` spare data.

## Verification

The hardware-tested development build launched retail games directly on
the project carts. The release candidate keeps that path while restoring
all three bundled recovery payloads and removing the temporary handoff
and probe menus. Retest the final candidate on hardware before publishing it
as a stable release.

The commands below assume a completed build, Python with Unicorn installed,
and local reference ROMs. The ROMs are only read.

```sh
sh tests/run-host-tests.sh
python3 tests/boot-routing.py arm9/xulumenu.elf xulumenu.nds
python3 tests/boot-routing.py arm9/xulumenu-twl.elf xulumenu.dsi
python3 tests/twl-packaging.py xulumenu.dsi arm9/xulumenu-twl.elf arm7/xulumenu-twl.elf
python3 tests/native-twl-handoff.py bootloader/load.elf data/load.bin enhanced-game.nds
python3 tests/native-browser-init.py arm9/xulumenu.elf xulumenu.nds
python3 tests/native-save-stripe.py arm9/xulumenu.elf xulumenu.nds
python3 tests/recovery-payloads.py arm9/xulumenu.elf xulumenu.nds
python3 tests/native-map-program-bus.py stock-xmenu.dat arm9/xulumenu.elf xulumenu.nds
python3 tests/native-retail-boot.py bootloader/load.elf data/load.bin game.nds stock-xmenu.dat
```

- The stock comparison checks the exact erase and program transfers, and
  compares all 1,152 ARM7 table-read frames and timing values. The ARM7 test
  also injects a single-bit error and verifies the final executable bytes.
- The recovery test stages each original payload from the built application
  and checks that a malformed compressed stream stops before reset.
- On hardware, test an existing save and a fresh save by switching between
  two games and rebooting. Verify one homebrew launch, the built-in uDisk
  recovery prompt, and USB if the writer is available. Try native launch
  with `xmenu.dat` renamed and no root autoboot override to rule out a
  stock handoff. There is no need to format or recopy a working ROM.
