# MenuRun

Run `MenuRun.nds` from Gloam in DSi mode. Press A once. B cancels before
the test starts. A successful run ends with **PASS 3/3**. The report has
its own status. If you see STOP, capture the volume, step and line number.
If a report cannot be saved, the result stays on screen.

The program mounts three temporary RAM disks in sequence. Each holds a
synthetic cart root, bundled menu and backup directory on one filesystem.
A 6 MiB pool backs the used pages. No Slot-1 driver is required. Only after
closing the last RAM disk does the program mount the DSi SD to create
`MR000/REPORT.TXT` in the first unused numbered directory. It verifies
length and CRC32 on reopening. Existing report directories are skipped.

Each disk runs the following checks.

1. Mount the empty filesystem.
2. Install and repeat from an empty root on FAT12 or a stock fixture on FAT16 and FAT32.
3. Reject a restore with a pending save and verify the journal and menu.
4. Fail the upgrade rename and verify the original menu after reopening.
5. Retry and verify the new menu.
6. Fail both restore publication and immediate rollback.
7. Block an unrelated install, resume the restore and finish after reopening.
8. Reinstall and check both stock backups, rollback file, two save markers, database and journal.

## Local checks

From the nrioTool tree with dosfstools, GCC and Python 3 installed, run

```sh
tests/menu-run/build.sh --host
unshare -m --propagation private bash tests/menu-run/build.sh --fat
tests/menu-run/build.sh /tmp/MenuRun.nds
```

The first command runs the transaction sequence under ASan and UBSan on
ordinary directories and exports the empty sector seeds for fsck.fat.
The second requires Linux loop mount privileges. It additionally repeats
the sequence on the three mounted disposable images and checks each with
fsck.fat after unmount. The last command also needs devkitARM, legacy libnds,
libfat and ndstool. It checks the ARM9 symbols for unexpected storage drivers.

The build redirects filesystem prefixes in temporary copies of the production
headers. It uses synthetic, nonbootable menus with the three stock resource
ranges that the production recognizer checks. Failures are simulated at the
rename boundary. Only the DSi run exercises libfat remounts between phases.
These tests do not establish cold-boot behavior, physical power-loss recovery,
independent media failures or compatibility with a particular NAND geometry.
