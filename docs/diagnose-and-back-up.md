# Diagnose and back up a cart

[Back to the nrioTool README](../README.md)

## Share a report without dumping the cart

**Utility Menu → Diagnostics → Export support reports** saves a new
`nrioFiles/capture-NNN/` folder with `CHECK-CART.TXT`, a build stamp
and, when available, the latest region session log recorded for the
same NAND ID. A matching NAND ID does not identify a unique cart. No
ROM, block-0 image, or raw NAND data is included.

## Start with Check Cart

For **No usable game map slot**, follow [Game launch setup](update-and-format.md#game-launch-setup). A second format will not clear those slots.

1. Launch nrioTool from the DSi SD card in DSi mode, or use writable Slot-2 storage on a DS or DS Lite if you need backups or recovery writes. A Slot-2 N-Card USB writer is not the same thing as writable Slot-2 launch storage.
2. If normal startup hangs or stops at cart initialization, relaunch from that separate storage while holding **L**. This opens recovery before normal Slot-1 initialization. The target still has to answer the NAND probe.
3. Open **Utility Menu → Check Cart**. Use **Left/Right** to change pages, **Up/Down** to scroll, **L** for help, and **R** to retry. With independent storage, the app appends each report to `nrioFiles/CHECK-CART.TXT`. Use the latest report for the cart you just tested.

| What the report shows | What to try |
| --- | --- |
| NAND probe failed or geometry could not be determined | Reseat the cart and try **R** or the **L** startup path. If it still fails, save the exact error. A failed probe alone doesn’t prove the NAND is dead, and a restore can’t run without a working probe. |
| Primary safe mode is stock or the ARM7 patch is recognized | This identifies the ROM, not whether it will boot on your console. For a DSi white screen, see [Safe mode](safe-mode.md). |
| Primary table maps to a ROM at `0x40000` | This can be a direct-boot ROM or firmware rather than a separate secondary table. Don’t treat an absent secondary table as damage just because another cart has one. |
| FAT mounts, but `xmenu.dat` or `DSYSTEM` is missing | [Set up menu files](update-and-format.md#fix-missing-menu-files) before trying a format or firmware install. |
| Read errors, unstable pages, or FAT won’t mount | Copy any accessible files, then run a [read-only health scan](#check-nand-health). Don’t format a cart whose files you still want to recover. |
| Early boot or block 0 looks erased or corrupt | See [Recover a cart that won’t boot](recover-a-bricked-cart.md). |

**NAND and early boot** separates the last logical ROM initialization from
the raw NAND result. The last ROM result is historical. In the L-start
recovery path it may not have been attempted. If NAND probing fails, **NAND and early boot** shows the last ROM, ASIC setup, and NAND ID steps for each attempted route. This does not write any NAND data. Check Cart also reports whether the main ARM9 marker is supported, already patched, unknown, or unreadable. Neither this check nor the boot spare check stages a repair. Check Cart recognizes some archived DS Linker, DS Fire Link, Ultra FlashPass EX, and stock uDisk versions from two sectors of the mapped ROM. That identification alone does not authorize writes or add support for a new NAND geometry.

If the direct NAND ID probe times out or returns an unrecognized ID, the read-only recovery
path tries the existing cart setup sequence once without launching the
cart ROM. Two reads of the first sector must agree before it uses that
retry for diagnostics or backups. The report tells you whether the retry
worked, returned no ID, or returned an ID but could not read reliably.
This does not bypass any restore checks, and the retry still needs a
test on physically bricked hardware.

On the summary, press **A Next** for [Guided Setup](update-and-format.md#guided-setup) when offered. On DSi with SD access, the guide starts with backup options. Choose [Manual setup / recovery](update-and-format.md#manual-setup-and-recovery) for unfamiliar N-Cards. Boot padding and direct-boot conversions have separate review screens. The report never writes to the cart. Read errors or rejected map markers are reasons to save the report and investigate, never a reason to format.

## Compare the final C1 command

Use **Utility Menu → Diagnostics → Advanced diagnostics → Compare C1 NAND reads** on a working cart from DSi
SD or separate writable Slot-2 storage. Keep the same cart in all three
passes. On DS, reinsert it when asked. A recognized DSGB ROM supplies its
actual setup word. This test does not guess a word for an unreadable ROM.

Choose a known-good block-0 backup from that same cart if you have one.
The test checks the backup's CRCs, geometry and anchors before comparing
sampled pages. The test runs full init, resets and omits the last C1, then
resets and repeats full init. It samples six main and spare pages twice
per pass and records NAND ID, read stability, CRCs, and exact comparisons
in `nrioFiles/C1-READ-TEST.TXT`. If its full baseline does not verify, it
will not run the omitted-command pass. Without a separate reference, a
stable full baseline is only a control, not proof the bytes are correct.
If normal setup cannot be confirmed afterward, nrioTool exits rather
than allowing another operation in an uncertain state.

This tests Apache Thunder's observation that skipping the final C1 may
break reads even if the NAND ID still comes back. It does not program or
erase NAND or test whether writes would be affected.

## Check the boot spare records

On the **Boot spare check** page, nrioTool reads each of the first six
spare records twice. These are 64-byte records, separate from each page's
main data. The same results are saved in `CHECK-CART.TXT`.

- **Page 0** is reported as populated or all `FF`. Both are seen on working carts.
- **ARM7 p1, p4 and p5** show whether each copy matches a known stock fingerprint and whether the three copies agree. Apache Thunder's eight bootleg dumps match the `1918027E` variant. An older 8 Gbit DS Linker capture matches `1118027E`.
- **Table p2 and p3** show stock fingerprint matches and whether the overlapping 56 bytes agree. Agreement alone does not verify the unique eight bytes in either record.
- **Read failed** or **unstable** means nrioTool could not verify that record. It is not treated as erased or as evidence of a stock match.

This is useful even if the main boot header is missing, as long as the
NAND probe works. A match identifies known spare data, not a compatible
recovery image or a guarantee the cart boots. This check does not write
the NAND or reconstruct an erased block 0.

## Make a recovery backup

1. Open **Utility Menu → Recovery → Advanced NAND tools → Dump block 0**.
2. Keep `main.bin`, `spare.bin`, and `backup.info` together in their new `nrioFiles/block0-NNN` folder. Label your off-device copy with the exact cart and date. Even identically branded carts can have different layouts.
3. In **Check Cart**, press **X** if the backup option is shown, choose the folder, and inspect the result. nrioTool reopens new backups to check sizes and CRCs before calling them saved. It can also compare saved anchors against the current cart.

A block-0 backup holds the first physical erase block and its spare records. It does **not** back up all hidden firmware or any files outside that block. Copy files separately and dump any available safe-mode/uDisk SRLs before changing their boot routes. SRL dumps are useful references, not substitutes for the matching main-and-spare backup.

## Export a recovery bundle

1. Launch from DSi SD or separate writable Slot-2 storage. If normal startup fails, hold **L** when launching.
2. Open **Utility Menu → Recovery → Export recovery bundle**. Press **A** to save Check Cart and, if readable, the block-0 backup in a new `nrioFiles/capture-NNN` folder. You can use **B** to skip the ROM and still keep those files.
3. To include the ROM, choose **Add ROM dump**. If the DS prompts you to reinsert the cart, use the same one. A failed or cancelled ROM read does not delete the earlier raw backup or report.

The folder contains `CAPTURE.TXT` with the outcome of each step.
If the early FireLine table sectors can be read twice, the capture includes
`OS-MAP.BIN` and `DIR-MAP.BIN`. It also includes the first sectors at valid
mapped destinations as `OS-HEAD.BIN` and `DIR-HEAD.BIN`. The report
records which files were saved and which signatures matched.
`block0-000` inside it is the usual restore backup. Keep its three files
together. To make it selectable by **Restore block 0**, copy that whole
folder under `nrioFiles`, with a free `block0-NNN` name.

The optional `cart-rom.nds` is the logical ROM that the cart presents
to Slot-1, not a raw NAND image and not the hidden uDisk dump. The dumper
accepts DS-mode ROMs and reads the first 4 KiB twice without replacing
the header padding. It zero-fills `0x1000–0x3FFF` and uses the usual
decoded form for the secure area. The log shows both the stored
secure-area CRC and the CRC of the exported bytes. A difference alone
doesn't establish damage, because they may describe different forms.
The dumper saves the plausible used size when
present, or the capacity from the header otherwise.

When the raw backup and live checks agree, the log compares the 64
bytes at ROM offset `0x400` with spare page 0. The log also compares ROM
`0xC00–0xFFF` with raw main NAND `0x000–0x3FF`, and counts consecutive
copies of the ROM record at `0x80`-byte intervals. Apache Thunder's
DS Linker and both ExpressCard captures matched both windows exactly.
The log also checks the masked spare copies in ROM `0x800–0xBFF` and
compares a 64-byte ROM ARM7 payload with the saved spare copies. It tries
direct `B7` reads at the two early offsets separately from the header
read. A failed early `B7` probe does not invalidate the saved ROM.
These are comparisons, not a full logical-to-physical map. [First-stage ROM notes](main-rom-notes.md) A match does not make the
dump a safe source to program into NAND. The new ROM path still needs
physical-cart testing.

For a recognized main header, **NAND and early boot** shows the ASIC
setup word. It is not used to infer the save type or erase geometry.

### Preview ARM7 spare recovery

A complete bundle checks the logical ROM's 64-byte ARM7 against packed
spare pages 1, 4, and 5. The read-only preview can name one candidate
page if the ROM header matches the raw header, all three spare reads
are stable and agree with the saved capture, and two copies match a
known ARM7 variant byte for byte. An alternate known variant is a
conflict, not an instruction to overwrite it. A preview never stages a
write or touches spare page 0.

## Identify older XuluMenu firmware

**Check Cart** can label 11 older compact XuluMenu builds on the primary
or secondary boot map. For example, **XuluMenu Autoboot Compact** identifies
the hidden launcher independently of the current `xmenu.dat` file. Use
**D-pad Left/Right** to find the **Boot tables** page.

The diagnostic compares the declared size and two stable samples, the first
16 KiB and the first mapped ARM7 sector. **XuluMenu sample match only**
means the full payload has not been verified. This label does not enable
any firmware upgrade, restore or format operation. An unrecognized build
alone is no reason to reflash a working cart.

## Check a ROM file before launching elsewhere

Select a `.nds` file in **File Browser**, then **X → Check ROM launch**.
It checks DS and DSi-enhanced headers, file length and readability in
16 KiB chunks. One table holds 16,384 entries (256 MiB). Selected revision-zero
enhanced titles up to 512 MiB appear as dual-map candidates. XuluMenu must
still verify the game layout, padding and both maps at launch. For a supported FAT16 or
FAT32 N-Card volume it also checks the file's logical FAT chain and
reports contiguous runs. The mounted DLDI interface does not expose
physical NAND addresses. This is not a physical map preview, a
compatibility guarantee, or a launcher.

## Check the filesystem

On a DSi with SD access, press **START** in Check Cart for a [read-only filesystem scan, orphan export and FAT repair review](filesystem-check.md). Keep the report and any backups on SD. Press **B** before confirming if you only want a report.

## Check NAND health

Press **Y** in Check Cart when the scan is available. It does not erase or program NAND. On independent storage it can save `NAND-HEALTH.TXT`. Marked blocks or repeat read errors help narrow down the issue. A clean read-only scan does not prove that a block will accept writes, and the scan does not remap anything.

### Compare repeated reads

Use one cart per set of reports. A NAND ID identifies a chip model, so
two cards of the same size can share an ID. Keep their logs separate.
The default scan samples the first and last pages of each data block.
A clean sample can miss an issue in the middle.

On a computer, run the following with copies of that cart's health log,
optional paired game reports and B7 caches.

```sh
python3 tools/nand_history.py NAND-HEALTH.TXT PAIR*/REPORT.TXT _xulub7/*.B74 --watch NAND-WATCH.TXT
```

Omit missing inputs. Omit `--watch NAND-WATCH.TXT` to print results only.
The new file lists up to 32 data blocks. Select fewer caches if necessary.
Cache addresses may have moved. Split mappings, missing observations and
duplicate game reports do not count as evidence of a damaged block.

Put the watch file beside `NAND-HEALTH.TXT` in `nrioFiles`. Run **Check Cart**
and press **Y**, then **A**. The scan reads each eligible watched block twice.
**Watch** counts completed blocks and **Repeat** counts those with the same
flag on the same page on both passes. A bitmap-listed block or an unreadable
bitmap can prevent a targeted read. **B** stops the scan. The SD log records
each completed watch result. A repeated ECC mismatch alone does not prove
permanent damage. Removing the watch file restores the usual sampling scope.

The results count blocks. **Correctable** means a proposed data-bit
correction in RAM reproduced the stored ECC. **ECC bit** means the codes
differed by a single bit. **Uncorrectable** means the mismatch did not
pass either check. One block can have multiple kinds of error. A successful
NAND read alone does not establish correct data. The scan never writes
corrections to NAND.

Wait for **Report saved** on the results screen before powering off if
you need the log. The report closes before this message appears.

### Address probe

**SELECT** opens the read-only address probe. Select the NAND's main page
size, then press **A** for the 4 GiB probe or **X** to compare raw reads
128 and 256 MiB apart. The alias check saves `NAND-ALIAS.TXT` on independent
storage. Uniform, unstable, or failed upper reads are inconclusive. Matching
structured reads suggest a possible alias, which can also occur when the chip
is smaller than the tested address range. Neither option tests USB writes.

## Identify and dump the early FireLine OS

**Check Cart → Boot Tables** checks the older FireLine OS and directory
maps at `0x80000` and `0x84000`. A match uses the archived `os.nds`
fingerprint, the directory signature, and a valid OS block map.
With independent storage available, **Dump FireLine OS** in the main
menu saves the mapped image with its padding as `nrioFiles/fireline-os.nds`.
This check does not enable legacy formatting or installation.

## Copy a folder between SD and N-Card

In **File Browser**, highlight the folder and press **X → Copy folder**.
Press **L/R** to switch drives if needed, open the destination folder,
then press **Y** and confirm with **A**. The named folder is created in
the destination, including its subfolders. If it already exists, the
copy merges folders and skips existing files. Use the regular file
actions if you want to replace an individual file.

**B** stops the copy. Completed files stay in the destination and the
original folder stays untouched. Cut is only available for files.

## Swap carts on DSi

When nrioTool is running in DSi mode with access to the Slot-1 status
register, it detects removal and insertion without rebooting. If the
slot is empty at startup, insert a cart to continue automatically or
press **B** to use the menus without one. Swap carts while idle. nrioTool
clears the old cart's state and probes the new one without remounting DSi
SD. Reopen File Browser to mount the new cart. DS mode and launchers that
lock the status register do not use automatic detection.

Removing a cart during a confirmation cancels the pending write. Never
intentionally remove it while formatting or writing. If a write is
interrupted, the old cart may still need repair. nrioTool does not resume
an interrupted cart operation on the replacement.

## Archived firmware matches

Check Cart can name older uDisk builds and compare the safe-mode ARM9
against archived samples. A match identifies firmware, not the cart
model, and does not make an installer available. See the
[Fire Card archive audit](fire-card-archive-audit.md) for the tested inputs.


**NAND and early boot** shows the save-byte pair and trailer from a
recognized raw `gao` prefix. The pair labels come from the traced
Windows writer. They do not establish what save mode the ASIC is
actually using, and the trailer is not a capacity or erase-size check.

**Boot Tables** reports USB device descriptor IDs found inside the
mapped safe-mode ARM9 executable. This is a static ROM read. It does
not test whether the cart enumerates on a PC. If one of two matching
descriptor copies has a different PID, the report prints both IDs.

A validated DS-style ROM at or above NAND `0x80000` follows the existing
**Dump bootleg SRL** path instead of being labeled uDisk from its
address alone. The dumper still validates the full declared block map.

## Review B7 files

On DSi with an SD card, open **Utility Menu → Diagnostics → Review B7 files**. The
initial scan mounts the N-Card read-only. Press **B** to stop or exit.
Use **D-pad Up/Down** to review each entry and **D-pad Left/Right** to
page through long paths. The preview counts file entries, so one game
can have both a FIX and an FX2 entry.

- **Repair beside game** means the same folder contains a matching ROM
  stem. Keep both files, even if a matching B7 cache is missing.
- **No sibling game** identifies a possible orphan. A moved or renamed
  game may still need the repair. This screen never removes repairs.
- **FX2 without FIX** and unknown formats stay untouched.
- **Matching game** means a header fingerprint, length and first FAT
  cluster matched. XuluMenu still checks the chain, repair pool and
  metadata at launch. This preview cannot certify that a cache will hit.
- **ROM size or cluster changed** means every header match differs on at
  least one of those fields. **Game missing from cart** applies only to
  cart caches on a nonempty library. An unmatched SD record may belong
  to a different cartridge and is left alone.

Only recognized, checksum-valid `.B74` files under `DSYSTEM` on the
cart and `_xulub7` on SD can be parked. Older `.B7C` files are ignored.
Press **X** on a stale entry to review the rename, then **B** to cancel
or a fresh **A** to confirm. The program scans again, checks that the
entry is unchanged, and requires an idle save journal for cart writes.
An incomplete scan blocks the operation. Limits are 512 ROMs, 512 review
entries, 16 nested folder levels and a 512-byte path buffer.

Parking changes one extension to `.B7K` in the same folder and checks
its contents. No space is reclaimed. A later launch can recreate the
cache. To undo, use the file browser to rename the backup to `.B74`
only if the original name is free. Never overwrite a newer cache.

## Back up older N-Cards

Open **File Browser** on DSi. When the modern filesystem map is missing, nrioTool tries the older NRIO map and then known cached maps. The legacy tab is read-only. **Legacy** uses the live B7 mapping. **Snapshot** and **Older copy** use verified cached tables from the tested DS-Linker 1.23O layout. The browser checks the map contents and volume bounds on each cart, regardless of the NAND manufacturer. These tables can show older file versions. The original cart may have different contents from a later recovery overlay.

If those maps fail, **Search for old file maps** scans the cart without writing.
Hold **B** to stop. At a verified candidate use **A** to open it, **X** to
continue searching or **B** to cancel. The **Partial** view uses one
self-referencing table covering the first 64 MiB of the old logical volume.
Files outside that range may appear in the directory but cannot be copied
through that table. Preserve each snapshot separately. A later physical
address does not prove a file is newer.


- **Files and folders** — Select an item, choose **X → Copy** or **Copy folder**, switch to **SD Card** with **L/R**, then choose **X → Paste here**. Use **Select** to mark several files. Unsupported long names fall back to short aliases.
- **Saves** — Choose **Utility Menu → Saves → Save snapshot (read only) → A**. If no modern map is present, nrioTool reads SRAM twice and tries to copy the old cart’s `SAV` directory to the same new `sd:/SNAPnnn` folder. Check `LEGACY.TXT` and `REPORT.TXT`. Use File Browser for saves stored elsewhere. **Recovery → Back up SRAM** remains independent of the filesystem.

A single-FAT warning means only one allocation table supplied a complete file chain and the other marked that chain free. Treat the result as a recovery candidate. Conflicting allocations, loops, short chains, unmapped chunks or unstable reads stop a copy. Keep the originals until you have checked your backups.
