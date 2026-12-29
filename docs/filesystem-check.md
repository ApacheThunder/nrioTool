# Check the N-Card filesystem

On a DSi, launch nrioTool from SD with the N-Card inserted. Open **Check Cart** and press **START** on the report. The same checker is available in **Guided Setup → Back up first → Check filesystem** and **Utility Menu → Diagnostics → Check filesystem**.

The first pass reads the cart and saves `REPORT.TXT` in a new `sd:/nrioFiles/FATnnn` folder. **B** returns without modifying the cart. Keep this folder if you need help with a damaged filesystem.

| Button | When available | What happens |
| --- | --- | --- |
| A | After the first pass | Scan allocated file data too. This can take a while. Hold B to stop the scan. |
| Y | Recoverable orphan clusters | Copy unowned chains to the SD report folder as `.CHK` fragments. |
| X | Unambiguous missing links | Back up the boot sector and both FATs, then review a proposed repair. A recognized partial repair reuses the original backup. |
| R | A matching undo file exists | Review a return to the previous FAT contents. |
| B | At a review | Cancel without changing the cart. The SD backup remains available. |

## Reading the results

The checker reads FAT12, FAT16 and FAT32 volumes starting at logical sector zero with 512-byte sectors. It checks directory entries, long filename sequences, file sizes, cluster chains, duplicate ownership and loops. On mirrored volumes it compares entries in both tables. When one copy has a missing link, the scan follows the other copy in memory. Two different nonzero pointers are an unresolved conflict. When FAT32 mirroring is disabled, the selected FAT is used for inspection only.

A lost cluster is allocated without a directory entry that reaches it. A recovered fragment may include unused bytes at the end of a cluster. Its filename identifies the first cluster in hexadecimal. Keep fragments private and inspect copies on a PC. The checker leaves the originals in place. It skips disputed links and never attaches recovered data to a game or save automatically.

The modern NRIO driver checks the physical translation and error correction codes (ECC) for the sectors read. Corrected reads, retries and failures are reported. The deeper scan checks allocated file data for read errors. It cannot tell whether a game is a complete dump or a save contains valid progress. **Check Cart → Y** is still the separate NAND health scan.

On supported older NRIO carts, the checker uses the read-only legacy browser map and repeated reads. It never writes to that layout. A clipped volume means the boot sector advertises more clusters than the table can address. The scan stays within the available entries. Unreadable maps, unsupported layouts or insufficient memory can stop a scan. A failed scan is never a reason to format.

## Rebuild a conflicted FAT16 image on a PC

When the checker shows **PC rebuild**, read the report first. The on-cart repair option remains limited to unambiguous missing links. The desktop tool works on a copy and never writes to a cartridge.

1. Make a **logical** image with **Utility Menu → More tools → DLDI Menu → Dump FAT image** in DSi mode. Keep `sd:/nrioFiles/nrio_fatimage_dump.bin`. In the EeviCart kit, close the emulator and run **Export-Dumps.cmd**. A raw NAND dump uses a different layout.
2. Run `fat-rebuild.exe nrio_fatimage_dump.bin` for a preview. To save a recovery, run `fat-rebuild.exe nrio_fatimage_dump.bin Recovered` with a new folder name. Allow space for another volume and any fragments.
3. Use `Recovered/rebuilt.img` to extract files. Keep the original and all `cluster-N.chk` files private. Each fragment contains one unreferenced cluster, including possible slack. Its number identifies the original cluster. Check recovered saves and files against independent backups before using them. Never flash a logical FAT image as raw NAND.

The solver reserves directory chains and file heads, then uses exact file lengths, observed end markers and exclusive cluster ownership to eliminate impossible links. If both choices remain plausible, directory chains disagree, or the work limit is reached, it declines to produce a candidate. Bad clusters and clipped volumes are excluded. The tool rebuilds both tables in the copy, saves unowned allocations separately before freeing them, and clears an unmatched stock `FLASHFORMAT` boot label. It compares the output to the expected bytes and rescans it before renaming `rebuilt.part`. A valid chain cannot prove that the original file contents are correct.

Build on Linux with `tools/build-fat-rebuild.sh` and run `python3 tests/fat-rebuild.py`. For Windows x64 cross-compilation, set `CC=x86_64-w64-mingw32-gcc-posix` and `CXX=x86_64-w64-mingw32-g++-posix` and pass `-static -s` to the build script.

## Keeping FAT16 copies aligned

On a mounted N-Card with two FAT12 or FAT16 tables, nrioTool mirrors the allocation entries changed by file operations, including save writeback. It leaves unrelated differences alone and stops on a competing nonzero value in an entry it needs to change. On FAT12 it checks whole paired sectors to preserve packed entries. Raw backup, repair and undo still address each table separately.

When installing XuluMenu, nrioTool combines repeated changes to one allocation sector while copying the temporary menu file. It skips unchanged neighboring sectors and flushes the pending links before writing the root entry or completing the staged copy. The normal file verification and backup checks still run before replacement. Power loss between writes can leave copies out of sync. Recheck after an interruption.

## Repair and undo

Back up important files and saves independently. Only use a repair on a cart whose files you can afford to recover from backup. A repair changes allocation metadata, which can affect access to many files.

X is offered only for a mirrored, modern layout where missing links have one unambiguous value and the combined chains pass the structural checks. Conflicting links, orphaned data, cross-links, bad clusters, directory issues or unreliable reads prevent automatic repair. The checker never guesses which file owns a shared cluster or truncates files.

Review the differences in `REPORT.TXT`. Before confirmation, nrioTool creates and verifies `UNDO.BIN` on SD and checks that saves are idle. **Hold L + R and press A** to confirm. Keep power connected. The checker reopens the cart, checks the source again, writes only affected FAT sectors, reads each back and reopens the filesystem for final verification.

Check **Before** and **After** on the upper screen after verification. A successful repair should show zero differences after reopening. Keep `REPORT.TXT` and `UNDO.BIN` together. Power off, boot nrioTool from SD again and repeat the scan. **Previous repair matches** means both FAT copies still match the repaired sectors in the backup plan. File changes can make the backup inapplicable.

A failed write triggers a rollback attempt where the sector contents are still recognizable. If verification fails or power is lost, keep the SD folder and avoid launching games or changing files. Run the read-only scan again. **R** is offered only when the most recent undo file matches the layout and directory checks and each sector matches an expected state. If a scan identifies a partial repair, **X** reviews the remaining sectors and **R** reviews returning the changed sectors to their original contents. Both operations require confirmation. Undo deliberately restores the previous inconsistencies. A damaged sector or changed cart can prevent rollback. The backup is not a complete filesystem image.

## Test status

Software tests include simulated write failures, interruptions, mismatched backups, pending saves and cart changes. On disposable FAT12, FAT16 and FAT32 images, the repaired images matched the original bytes and passed fsck.fat. A read-only replay of a DS-Linker 1.23O capture found 351 files, 30 directories including the root, and 15 FAT differences. A disposable N-Card in melonDS also passed the on-device repair flow, cold restart and undo. The repair changed only the two bytes of the missing FAT16 link. The restored logical volume matched the original byte-for-byte. Physical repair and undo still need hardware verification.

### Installation regression check

Use a disposable image with an older `xmenu.dat` and a verified stock backup. Keep the NAND base, starting journal, geometry, menu and key sequence identical for both runs. Start nrioTool in DSi mode, select **Install XuluMenu**, wait for verification, close the emulator and compare the N-Card program and erase counters. Export each journal, compare `xmenu.dat` and `DSYSTEM/XMENU.BAK` against their sources and run `fsck.fat -n`. A repeat install on the updated journal should make zero cartridge writes.

The development emulator measured these counts with 128 pages per erase block and 64 KiB clusters. The old FAT12 run left unequal FAT copies. The new runs passed filesystem and file checks. Counts depend on fragmentation, previous contents and layout.

| Virtual cartridge | Page programs before / after | Block erases before / after |
| --- | ---: | ---: |
| 128 MiB FAT12 | 4,258 / 1,591 | 75 / 23 |
| 2 GiB FAT16 | 17,411 / 1,879 | 281 / 27 |
