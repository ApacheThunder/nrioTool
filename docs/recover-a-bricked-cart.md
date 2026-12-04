# Recover a cart that won’t boot

[Back to the nrioTool README](../README.md)

Start nrioTool from the DSi SD card or writable Slot-2 storage. Hold **L** if the target prevents normal startup. Run [Check Cart](diagnose-and-back-up.md) and keep the latest report. Before choosing a repair, [export a recovery bundle](diagnose-and-back-up.md#export-a-recovery-bundle) to save the report and back up whatever block-0 data is still readable. The ROM dump is optional. Skip it if the cart can’t start a ROM session.

## Recover an unbootable cart from DSi SD

1. Launch nrioTool from DSi SD. At the empty-slot startup screen, press **Y** to go straight to recovery. You can also press **B**, then open **Utility Menu → Recover unbootable cart**.
2. If the cart is already inserted when you open recovery, remove it first. Wait for the insert prompt, insert the target, then press **A** at **Cart detected** to check the NAND.
3. Read the detailed NAND checks on the top screen or open `sd:/nrioFiles/COLD-NAND.TXT`. The test tries raw NAND before the ROM handshake. If that fails, it retries once with stock timings. It checks for matching NAND IDs and compares two reads of all block-0 main and spare bytes.

4. If it reports **NAND access verified**, press **A** to open Force Restore without resetting the cart. Use the image files described under [Force restore block 0](#force-restore-block-0). Press **B** if you only want the diagnostic.
5. Review which parts the tool will replace. Hold **L + R** and press **A** to confirm. The tool rechecks the NAND ID and geometry in the same session, then writes and verifies only block 0. Reboot only after the result appears.

This needs DSi mode with unlocked Slot-1 controls. It does not need USB or
another working flashcart. A failed access check does not enable restore.
You still need a suitable block-0 image. The tool does not generate it.

Apache Thunder tested this route on a DSi with a cart whose boot spare data
was erased. The cart booted after he restored its original spare data from SD.
If you copy a replacement image over FTP, check that the SD has the new file
before confirming. The first attempt in this test read back the erased image
that the failed FTP replacement had left on SD.

## Pick the repair that matches the damage

- **The cart white-screened just after changing its banner.** Try [Restore banner ARM7](#recover-after-a-banner-write) if the report or history points to the old banner writer.
- **Block 0 was damaged and you have a pre-fault backup from this cart.** Use [Restore block 0](#restore-block-0-from-a-backup).
- **Block 0 is damaged and you have a raw image, but the normal restore cannot validate the cart.** Use [Force restore block 0](#force-restore-block-0) only if you know the image is suitable.
- **Safe mode starts but its next boot step fails, or the same cart boots on DS Lite but not on DSi.** Check the [safe-mode and uDisk routes](safe-mode.md) before restoring block 0 or formatting.
- **The filesystem mounts but the menu is missing.** [Set up the menu files](update-and-format.md#fix-missing-menu-files). A boot-block restore won’t install them.

## Restore block 0 from a backup

1. Put the original `block0-NNN` folder, with `main.bin`, `spare.bin`, and `backup.info`, under `nrioFiles` on your separate storage. Backups from older builds without `backup.info` are not selectable here. Don’t substitute a dump from a different cart.
2. Choose **Utility Menu → Advanced NAND tools → Restore block 0**. Use **Left/Right** to pick the backup and **A** to inspect it. The app checks sizes, CRCs, NAND geometry, and the saved anchor sectors at `0x40000` and `0x80000`. Both anchors must match the live cart. If it rejects the backup, recheck the backup and report before considering a force restore.
3. The app saves the current block in a separate folder. To proceed, hold **L + R** and press **A**. Use **B** to cancel before the write. Keep power on until the tool finishes.
4. Wait for **Block-0 restore verified**, then rerun Check Cart and test a normal boot. This restores block 0 only. Damage in hidden uDisk or in the filesystem needs its own repair.

If a program or verification step fails after a write begins, keep the console powered until it reports the result. Keep the snapshot and exact error. Don’t keep retrying writes to the same block. This complete restore path still needs physical DSi verification.

## Force restore block 0

Use this when the normal restore cannot proceed and you have a suitable raw block-0 image. The app must still detect the NAND chip. It does not check the image against the cart's boot layout, anchors, or a backup manifest. A wrong image can leave the cart unbootable.

1. On DSi SD or writable Slot-2 storage, put the raw image in `nrioFiles/force-block0/`. Name the main NAND image `main.bin` and the spare image `spare.bin`. Include only the files you intend to replace. No `backup.info` is needed.
2. Open **Utility Menu → Advanced NAND Tools → Force restore block 0**. The app checks exact file sizes against the detected geometry. A 64-page block takes a 128 KiB main image and a 4 KiB spare image. A 128-page block takes 256 KiB and 8 KiB.
3. Check that the screen lists the intended replacement. Hold **L + R** and press **A** to write, or press **B** to cancel. If you supply both files, the app does not read the old block before erasing it. If you supply one file, the other area must be readable so it can be preserved. The tool does not regenerate spare data or ECC.
4. Wait for **Block 0 verified** before restarting. The app reads back the entire block, including spare bytes. This confirms what was written, not whether the cart can boot.

Normal ROM initialization times out on a stalled Slot-1 transfer so the recovery menus remain reachable. If the direct NAND probe times out or returns an unrecognized ID, Force Restore retries from a fresh card session. On DSi it resets Slot-1 and reads only the base ROM header, stopping before KEY1/KEY2 and the secure-area read. A CRC-valid `DSGB` header supplies the NAND setup word. An unreadable or invalid header does not prevent a raw NAND attempt. A CRC-valid header with a different game code is treated as a different type of cart. If that still cannot establish a supported geometry and the base header is valid, the tool tries the full card handshake once with stock N-Card ROMCTRL timings in RAM. Neither probe writes to NAND. When recovery setup is needed, Force Restore requires two matching supported NAND ID and geometry results before offering to write.

If Check Cart shows changing NAND ID replies and no physical sectors can
be read, Force Restore cannot repair the cart in that session. A backup
can identify the expected geometry, but it cannot make the cart accept
NAND commands. For a header-only brick, try holding **L** while launching
from independent storage to skip normal ROM initialization. If the DS
Lite and Slot-2 raw USB tool still read the same cart, that setup is a
separate recovery route. Verify that it can read the target region before
restoring the same cart's known-good block-0 backup.

This can't generate a recovery image for a wiped cart. It doesn't repair later blocks.

## Recover after a banner write

**Advanced NAND tools → Restore banner ARM7** checks for one specific failure from the old banner writer. If the intact ARM7 spare copies from pages 1 and 5 agree and page 4 matches the old ECC damage pattern, the tool can reconstruct page 4’s spare record without a donor cart or a prior backup. It saves the current block before asking for confirmation and preserves the visible banner. Apache Thunder confirmed that this repair restored boot on an ExpressCard.

For a new banner, use **Install custom banner** with `nrioFiles/banner.bin`. Supply a v1 banner of `0x800` bytes, or `0x840` bytes with a zero-filled final `0x40` bytes. The current installer updates both copies and preserves recognized ARM7 boot records. It regenerates ECC only where it recognizes the original spare record as ECC.

## If no pre-fault backup exists

Fully erased block 0 cannot be reconstructed by this tool without verified original boot data. The targeted banner repair is an exception only if the other copies survive. Keep the current block dump and report for diagnosis. Formatting does not recreate boot data, and matching the cart label or capacity is not enough to pick a donor image.

The [N-Card block-0 archive](https://github.com/nextcode4u/DLDI-REA-Decomp/tree/main/n-card/recovery/block0-archive)
lists reference images with their source cart, NAND geometry, boot layout, and
restore test results. Compare the layout and any readable anchor sectors before
considering a donor image. A shared NAND ID does not make two images
interchangeable, and a reference capture is not necessarily a tested restore.

**Patch main ARM9 marker** is not a general unbrick option. It reproduces a specific duplicate-marker edit on a verified ExpressCard layout, saves block 0 first, and preserves all spare records. Check Cart can identify whether the live pattern is supported without staging a write.
