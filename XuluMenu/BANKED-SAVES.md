# Experimental 4 Mbit saves

This build targets DS-mode retail launches with the stock N-Card 512 KiB
save format. It uses two existing 256 KiB NAND backing areas and one
battery-backed SRAM window. No new area is allocated. Do not edit the
addresses in SAVETYPE.SDB or copy those records from another cart.

For the regular menu see [integration and first run](docs/banked-ecc.md).

## Optional read-only checker

1. Copy only `Xulu-4M-Check.dsi` to the console SD card. Keep your usual
   launcher and cart software in place.
2. Start it as DSi homebrew with the N-Card inserted. Choose an N-Card
   ROM with A. The checker examines its ARM7 layout in RAM. It does not
   launch a ROM, commit pending saves or erase/program the backing areas.
3. Photograph the results. B goes back. Do not flash the checker.

The checker shows the database/default profile before any .4MB override. A match tests the ARM7
layout independently of that profile. A result of 4 alone does not mean
the game can use the patch. Unit 00 is DS. For an enhanced title (02)
the patch applies only to the DS-mode cart route. Native enhanced
execution is unsupported for selector 4.

The file menu checks `DSYSTEM/XMENU.BAK` first. If it is missing,
the original stock `xmenu.dat` at the N-Card root can supply the resources. It reads
the signature table, save shim and worker from that file and checks the
three ranges against the traced XMenu revision. Reference file SHA-256
`e6570e7fe26bebb924993853980c5061cdab4b6cc9eb66027324631e53c270a1`.
The worker is not bundled in the new launcher.

For the write-enabled launch to work, the cart must already have two
distinct stock addresses registered in `DSYSTEM/SAVETYPE.SDB` and valid backing data.
An existing overlay must verify before replacement. A pending SRAM
half also requires a matching worker in `DSYSTEM/SYSTEM.SDB`. The
checker reports whether these agree, and checks the data and ECC in
each half. One erased half can be normal when it is in SRAM. Two erased
halves, mixed markers, failed transfers or bad ECC are ambiguous.
If you see an unverified layout or a pending 4 Mbit save, keep the
original files and SRAM intact and stop after the check.

## Testing a game save

Use the [file menu](../docs/update-and-format.md) for DS-mode testing. Keep verified
copies of the stock menu, save files and DSYSTEM. A normal file copy
alone cannot preserve uncommitted SRAM. The DSi launcher can run ordinary
DS titles, but native enhanced execution cannot use this banked path.

Record a visible change, save and wait for confirmation. Cold boot through
the same route. The browser checks the pending record on entry. Verify
progress, then repeat with a second game in between. If a save is missing,
stop and follow the [snapshot guide](docs/save-recovery.md).

For Diamond and SimCity Creator, see [game-specific validation and stop
conditions](docs/save-recovery.md#game-specific-checks-for-512-kib-saves).

## How it works

- A validated leading backslash in the stock pending record marks a
  two-bank save. A valid ordinary slash still uses the existing path.
- Both banks are read twice for writeback. One fully erased area allows
  the corresponding half to come from stable, nonblank SRAM. The current
  disk save is kept as `.xulu-4m-bak` before replacing different data.
  The pending record stays live if reconstruction or verification fails.
- On launch the patcher recognizes a bounded subset of stock ARM and
  Thumb wrapper layouts. The original ROM stays untouched. XuluMenu
  builds and verifies a replacement SYSTEM.SDB and combines its header
  and ARM7 window with the ROM's B7 map. Only changed chunks are redirected.
  When the ARM7 layout is unsupported, the menu pauses before preparing
  this title's banks or creating its pending record. Release the selection
  button. Press **B** to go directly back to the browser or **A** to launch
  without the save patch. Progress may be lost if you proceed. Pressing
  both buttons together cancels. This choice applies to one launch.
  The menu still processes any previous game's pending save first.
  Missing bank records, patch errors and native enhanced 4 Mbit launches
  remain blocked.
- The raw bank restore can erase and program only the validated stock
  pair, below the physical table and filesystem. The corrected ARM7 worker
  performs its own bank switches during gameplay. A power failure,
  unsupported NAND behavior or an exhausted battery can still lose data.
- Existing save files must be exactly 512 KiB. Missing saves start
  erased. An existing 256 KiB save is not automatically expanded.
  This does not recover old unmatched-save folders or manufacture a
  missing SAVETYPE database.

## Build and replay

Use the legacy devkitARM configuration in README.md. Start with a clean
build when changing BANK_CHECK. Copy the resulting checker aside before
building the normal targets.

```sh
make clean
make BANK_CHECK=1 dsi
cp xulumenu.dsi Xulu-4M-Check.dsi
make clean
make all dsi
sh tests/run-host-tests.sh
```

The two new Python tests need Unicorn 2.x, a host C compiler and the
selector-4 replay modules from DLDI-REA-Decomp commit 331373d under
`n-card/research/main-rom/tests`. Put that directory on PYTHONPATH.
Supply your own stock file.

```sh
python3 tests/banked-replay.py /path/to/xmenu.dat
python3 tests/bank-arm9.py /path/to/xmenu.dat
```

The tests compare six synthetic overlays against the original XMenu,
allow the native IRQ and SRAM end fixes, exercise the worker using mocked storage and check the
XuluMenu writeback for both active halves and both block geometries.
They do not establish retail title compatibility, real NAND timing,
physical low-offset B7 reads or power-loss behavior.
