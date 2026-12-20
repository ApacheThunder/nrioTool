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

## Which mode can run this title?

| Header | DS boot from the N-Card | DSi browser with the N-Card inserted |
| --- | --- | --- |
| NDS (0) | DS | DS |
| DSi-E (2) | DS | DSi by default, or DS via **X** for compatible games |
| DSI (3) | Unsupported for retail games | Unsupported for retail games |

The native enhanced path requires a DSi-mode host with extended RAM
available to ARM7 and a compatible memory-bank configuration. XuluMenu
checks the ARM9 and ARM7 bank registers against the title's header.
The loader stages ARM9, ARM7, ARM9i and ARM7i in a fixed RAM window.
A DSi console booted through the N-Card's DS entry still uses the DS
column. The same applies to a DS or DS Lite.

A DSi-exclusive retail game needs a DSi-capable system running in DSi
mode. Current XuluMenu retail routing accepts only unit codes 0 and 2.
Even with four valid segments, unit 3 cannot use the enhanced loader
or the forced DS setting. The DS browser's standard loader prompt is
for possible DS-compatible homebrew. DSiWare is outside this retail path.

## Retail ROM size limit

The current limit is **256 MiB (268,435,456 bytes)**. The launcher uses
the actual file length and checks the FAT chain. A file that fits can
still fail if its chain extends beyond the table. The DSi browser stops
oversized retail launches before preparing that game's save, reading
its executable segments or publishing a map. Earlier pending saves
can still be written back when the browser starts.

The 64 KiB table holds 16,384 four-byte addresses. Each address covers
16 KiB of game data. A 512 MiB file would require twice the entries.
The 128 KiB distance between slots does not establish support for a
larger table. The slot validator rejects data past the first 64 KiB,
and the DS ARM7 loader reads exactly 64 KiB into VRAM with a separate
stack reservation. Increasing the ARM9 array alone would leave both
constraints in place. Larger maps would also require evidence that the
cart can address later chunks during gameplay.

## NAND map publication

The 1 MiB map window at `0x300000–0x3FFFFF` has eight slots spaced
128 KiB apart. XuluMenu checks for a matching page-rounded map before
erasing anything. Every address and the last page's zero padding must
match. A changed physical address can require a new map even for the
same title.

On a miss the launcher prefers a separate blank erase block. It checks
every main and spare page before preferring that block. With 256 KiB
blocks two slots share each erase, so only four independent blocks are
available. The original slot order is the fallback when no blank block
remains. Reuse does not require a persistent usage counter. Read errors
during selection stop publication.

For writes, the existing publisher checks capacity and separation from
the FTL and retains its erase, program and readback checks. A marked
block is eligible for reclamation only if it passes the old map layout
checks. A lone bad-block marker still prevents erasure.

## Verification

The hardware-tested development build launched retail games directly on
the project carts. Only XuluDisk includes the three recovery payloads. Retest the final candidate on hardware before publishing it
as a stable release.

The commands below assume a completed `make split` build, Python with Unicorn installed,
and local reference ROMs. The ROMs are only read.

```sh
sh tests/run-host-tests.sh
python3 tests/boot-routing.py --split
python3 tests/twl-packaging.py xulumenu.dsi arm9/xulumenu-twl.elf arm7/xulumenu-twl.elf
python3 tests/native-twl-handoff.py bootloader/load.elf data/load.bin enhanced-game.nds
python3 tests/native-browser-init.py arm9/xulumenu-twl.elf xmenu.dat
python3 tests/native-save-stripe.py arm9/xulumenu-twl.elf xmenu.dat
python3 tests/recovery-payloads.py arm9/xulu-bridge.elf XuluDisk.nds
python3 tests/native-map-program-bus.py stock-xmenu.dat arm9/xulumenu-twl.elf xmenu.dat
python3 tests/native-retail-boot.py bootloader/load.elf data/load.bin game.nds stock-xmenu.dat
```

- The stock comparison checks the exact erase and program transfers, and
  compares all 1,152 ARM7 table-read frames and timing values. The ARM7 test
  also injects a single-bit error and verifies the final executable bytes.
- The recovery test stages each original payload from the built application
  and checks that a malformed compressed stream stops before reset.
- On hardware, test an existing save and a fresh save by switching between
  two games and rebooting. Verify one homebrew launch. Test recovery and USB only on XuluDisk. For a normal cart test, keep `xmenu.dat`
  in place and check that no higher-priority test override is active. There is no need to format or recopy a working ROM.
