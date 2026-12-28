# Update, format, and set up a cart

[Back to the nrioTool README](../README.md)

Start with [Check Cart](diagnose-and-back-up.md). Back up block 0 and copy
any files you want to keep to separate storage. Hidden uDisk or XuluMenu
firmware and the `xmenu.dat` menu file are different things. If the
firmware works and only the files are missing, skip the firmware install.

## XuluDisk Manager

Use independent storage for backups. A standalone build with XuluDisk
included needs only `nrioTool.nds` on the SD, plus any required backup
files. The manager uses the built-in image first, even if an old copy
remains on the SD. Builds without that image need the matching release
at `nrioFiles/XuluDisk.nds`. Keep the DSi preview separate.
Open **Utility Menu → XuluDisk Manager → Review / verify (read only)**.
The review checks the installed image, safe-mode route, secondary map and
six padded allocations. On matching installations it stops after checking
the live image. Otherwise it checks the candidate and simulates the block plan.
A review creates no backup and makes no changes to NAND.

The manager targets XuluDisk v0.6.3, SHA-256 prefix `cc2e50b2d88c`.
The review screen shows the selected source. The same source is reopened
and verified after confirmation. A mismatch stops the install.
The previous v0.6.2 build `38eff86923e5`, v0.6.1 build `ba1cd599742f`, v0.6 build `00aa2a77ebe5`, v0.5.5 build `cc1e3ba849dc`, v0.5.4 build `ad830c8b4195`, v0.5.3 build `c0555480eeae`, v0.5.2 build `035e6b582fe3`, v0.5.1 build `4b4ef64b65fb`, v0.5 build `702f59554020`, v0.4.1 build `5b38b2cee6d2` and v0.4 build `e935e9752c88` are supported upgrade sources.
An older manager can still report that v0.4 is already installed because
it compares against its own target before reading the SD candidate.
The manager recognizes Autoboot Compact, stock 1.45, supported XuluDisk
builds and older compact XuluMenu installations on a separate uDisk route.
Keep the original firmware backup. A self-built target may differ from the
reviewed image.

The separate **Install / update XuluDisk** action checks the save journal,
backs up affected erase blocks under a new `region-NNN` directory and
requests confirmation. After confirmation it reopens the SD candidate,
checks its length and verifies all six allocations before the first erase.
Each block is checked again as it is written. Leave the storage inserted
and power connected until verification finishes. A failure after the
first erase can still leave a partially written image.

### DS-Linker 1.23O with a missing FAT map

For the tested dump layout, the manager can review a 72-entry revision-3
table even when the outer ROM size is zero. It checks the NAND geometry,
patched safe mode, safe-mode ARM9, table and all three firmware blocks.
The expected review shows **DS-Linker 1.23O** and **3 blocks**. Only a
software replay has been tested. A different fingerprint needs investigation.

Back up SRAM separately before installing. When the map is missing the
save journal cannot be checked. Only this specific layout can proceed
after a clean missing-map check. A mount failure on a detected filesystem
still stops installation. The update leaves both maps and the last 24
chunks intact. It does not restore the filesystem or install XMenu files.
Keep the original dump and the region backup. Do not format to test a mount.

### Older XuluMenu in the uDisk area

Use **Install XuluDisk** directly. There is no intermediate stock flash or
format step. **Install XuluMenu** updates the separate file menu on the
cart. Use that action as well if the root xmenu.dat is still stock.

An older ExpressCard layout maps four 128 KiB allocations (32 entries).
The installer checks the compact header, XuluMenu identification in the
declared ARM9 image, the separate safe-mode route and the contiguous
secondary table. The installer reads the current map twice and checks
the additional space against known data or the live filesystem allocation
table. It does not assume that the two extra allocations are empty.

For that layout on a 128-page cart the backup covers four erase blocks.
The installer stages the extra space first, verifies the remainder of the
firmware, then extends the active table to 48 entries and its terminator.
It preserves the primary boot area and secondary footer. The final check
compares the whole table with the predicted result. A repeat install of
the same verified firmware leaves the cart alone.

The read-only review is optional. A replay of the ExpressCard main-area
dump used simulated spare data and filesystem reservation checks. If the
live check stops, keep the message and backup. Do not format the cart.

### Unfamiliar carts and boot tables

Review can identify the secondary table and uDisk CRCs even when the
primary route is unfamiliar. An unverified route stays read-only. If a
DSi reports stock safe mode, firmware identification alone does not
establish that it can boot a replacement.

For a full-size map, the manager checks all 48 contiguous
16 KiB entries and reads every map sector twice. Revision 2 and 3 tables may
differ after the terminator if the footer is intact. Extended revision 1
tables can have additional consecutive, in-range entries before their
terminator. The manager reads through the terminator and requires a stable
map including the inactive portion. The manager preserves
these tables, compares the entire map again before and after programming,
and backs up only the firmware blocks that it targets. A different
executable, map entry, or inconsistent read stops the operation.
Compact primary ROMs can use a different ARM7 program. For a known
intact firmware image, the installer verifies their executable sections,
unique 16 KiB chunks within the dedicated safe area and stable boot
blocks including spare data. It rechecks those blocks after confirmation
and after writing. This path leaves both boot maps untouched. It also
supports returning a recognized XuluDisk release to stock 1.45.
An interrupted image still requires the matching recovery layout.

The archived Fire Link 16 Gbit stock image with a single padding bit
changed is recognized by its full CRC. The 8 Gbit capture with two
changed executable bytes remains read-only.

### Interrupted Sunny Flash installation (experimental)

One archived 8 Gbit Sunny Flash had a replacement header over the remaining
stock firmware. The original session failed verification at NAND page
`0x130`. Select **Install XuluDisk** from the main menu. No previous
backup or specific folder is required. Keep any existing stock backup
separately. The installer identifies this interrupted update from the
live NAND ID, geometry, complete raw boot and map blocks, and two matching
reads of all six firmware allocations. Unrecognized layouts remain read-only.

The optional **XuluDisk Manager → Review / verify** shows **Sunny Flash
recovery**, **Interrupted uDisk found** and **Blocks checked 3**.

The separate install action creates a fresh three-block backup, checks it
and rechecks the source before erasing. It writes `0xC0000`, `0x100000`
and finally `0x80000`. Neither boot map nor the safe-mode ROM is a target.
The fresh backup contains the interrupted image. The original four-block archive
holds the stock bytes. Neither a successful preview nor a
simulated restore proves a working cold boot. A failed write can leave a
different partial state that this exact-match recovery will refuse.
Preserve the logs and both backups. There is no automatic rollback.

### If the manager stops for a save

**Finish the pending save** means the cart has a recognized save record.

1. Press **A — Boot cart menu** to open the N-Card's XMenu or XuluMenu.
   **B** returns without launching. If the shortcut is unavailable or
   the ROM map check fails, back out and start the N-Card normally.
2. Wait for the save to finish and the game list to appear. Do not start
   another game. If the menu reports a save error, stop and keep your
   backups.
3. After a successful save, reboot and reopen nrioTool from SD. Return to
   **Utility Menu → XuluDisk Manager** and select **Install / update
   XuluDisk** or the stock return action you originally chose. The
   manager checks the save again. Booting the cart never schedules an
   automatic installation.

**Save check stopped** means the cart could not be mounted or the record
was unreadable, incomplete or unrecognized. Run **Utility Menu → Check
Cart** and inspect the save status under **Diagnostics → Run checks
(read only)**. Keep the journal intact and avoid formatting. Retry the
firmware operation only after the journal shows **Idle**.

### Final verification

A managed install or return from XuluDisk to stock checks the boot routes
and rereads the full firmware before reporting success. If the final check
fails, keep the entire session directory, including `blocks.bin` and
`SESSION.TXT`. Use **Check Cart** before considering further writes.
A complete count of individual blocks alone does not verify the boot route.

Keep the main and spare block backups, block 0
and a separate copy of cart files. A failed write can prevent booting.
**Return to stock uDisk 1.45** installs stock firmware. It does not restore
a previous custom build. Both operations still need physical validation.

## First XuluMenu setup

Use this checklist on a working N-Card. If recent progress is missing,
start with [save recovery](../XuluMenu/docs/save-recovery.md) before
booting the cart again.

1. **Preserve the cart.** Launch `nrioTool.nds` from the DSi SD in DSi
   mode. Run **Utility Menu → Check Cart**. Stop on an unsupported layout
   or read errors. [Back up block 0](diagnose-and-back-up.md#make-a-recovery-backup)
   and copy the files and saves you want to keep off the cart separately.
2. **Check the starting state.** In **Utility Menu → Diagnostics → Run checks (read only)**,
   note the boot files and save state. A first install may have no
   backups or registered banks. Resolve a pending save, unreadable journal
   or backup mismatch before proceeding. If the cart already matches the
   verified bundle, skip installation.
3. **Install once.** Keep power connected. Choose **Utility Menu → XuluMenu → Install XuluMenu (file)**. This starts immediately. Wait for the
   verified result. If the tool reports an override, preserve that file and
   [review the boot order](#boot-a-launcher-automatically) before moving it.
4. **Verify the result.** Run the read-only checks again. Look for
   **Matches bundle**, both backups verified and zero failed reads.
   A different stock revision can require manual review. Keep both backup
   copies if verification fails. The reports on SD are numbered from
   `QA000.TXT`. The stock restore review is informational.
5. **Test a cold boot.** Power off fully and start the N-Card normally.
   Confirm XuluMenu opens without launching nrioTool. If another program
   opens, compare the first file for your firmware with `xmenu.dat` and
   check Auto XMenu on replacement firmware. Leave working uDisk in place.

### If a backup check fails during a menu update

- **Stock backup changed** means the installer stopped before replacing
  the root file. Keep the current menu and the staged `XULU.NEW`.
- **Cart XMENU.BAK recheck failed** or **SD XMENU.BAK recheck failed**
  means the new menu passed its own readback but a backup failed its
  final check. Keep the other backup and `cart:/XULU.OLD`. The old menu
  can be another XuluMenu release, so do not substitute it for a stock backup.
- Use **Diagnostics → Run checks (read only)** to compare the installed
  menu and inspect both backups. Repeating an installation with the same
  menu leaves the rollback file in place. It cannot repair missing backups.

## Restore stock XMenu

Use **Utility Menu → XuluMenu → Restore stock XMenu** to return the N-Card's
root `xmenu.dat` to stock. This leaves the hidden uDisk, settings, save
files and boot overrides in place. If you have pending progress, complete
writeback in your working XuluMenu first. Never clear a pending journal
to get past a warning.

1. Review the source, build IDs, SD rollback name and boot order. Only
   a recognized XuluMenu installation can be replaced. The tool checks
   `cart:/DSYSTEM/XMENU.BAK` first, then `sd:/nrioFiles/XMENU.BAK` if the
   cart backup is absent and the SD has no shared backup folder.
   When two supported stock versions share an SD, the installer keeps
   the first file and stores the second in `nrioFiles/MENUS/<CRC32>.BAK`.
   Restore checks the cart copy against its matching SD file. With multiple
   versions and no cart copy, the tool cannot select a version safely. Besides bundled stock,
   the verified archives include MK5 2.56 (`1DC78C29`), DS Fire Link 2.55
   (`EB9A248C`), DS Linker 2.55 (`B20BC417`) and N-Card 2.55 v27
   (`721C4854`). Custom builds can pass the
   three-resource check and still fail this stricter check.
2. Press **B** to cancel without writing. To proceed, keep power connected,
   release the selection button and press **A** again. The tool verifies
   a copy of the installed XuluMenu at `sd:/nrioFiles/XXXXXXXX.XUL`,
   where XXXXXXXX is its CRC32. It never overwrites a conflicting file.
3. Wait for **Stock XMenu restored. Verified.** The tool reopens the cart
   and checks the new root menu, stock source and rollback copies before
   removing the temporary `XULU.RBK`. Repeating the action with stock
   already installed makes no changes. Earlier boot overrides may still
   take priority. Use **XuluMenu → Status** to check the route.

If interrupted, keep the SD rollback and the cart's `STOCK.NEW`,
`STOCK.TMP`, `XULU.RBK` and `xmenu.dat` if present. Reopen the restore
action from SD. It can resume a missing root menu when both staged files
and the SD rollback verify.

While `XULU.RBK` is present the file installer blocks a new installation.
Use the restore review to inspect the unfinished operation. Keep both
backup copies and avoid manually deleting the rollback file.

If stock XMenu already replaced the root menu but the last check was
interrupted, the review offers **A Finish**. This checks the installed
stock file, backups and rollback copies again after remounting. It removes
only the verified temporary `cart:/XULU.RBK` and keeps the SD rollback
file. **B** leaves all files in place. Stop on any conflict and preserve
all copies.
A failed swap attempts to reinstate the verified XuluMenu file.

Use **Install XuluMenu (file)** to return to the bundled menu. Keep the
SD rollback if you need the exact previous version instead.

## Update or repair hidden firmware

Open **Utility Menu → Recovery → Advanced NAND tools → uDisk setup**.

| Option | When to use it |
| --- | --- |
| **Install stock uDisk 1.45** | Upgrade a supported older version or return to stock on a supported layout. The installer can report **No upgrade needed** if it already recognizes 1.45. It does not format the cart. |
| **Install custom uDisk** | Advanced option for a compatible compact, unpacked NRIO ROM up to 1 MiB. Put it at `nrioFiles/udisk-replacement.nds`. Read the confirmation to see whether it will use the secondary table or change the primary boot route on a verified direct-boot cart. |

When replacing firmware through an existing secondary table, **Install custom uDisk** updates the ROM entries and keeps the rest of the table and its footer. The block backup and readback checks still apply.

A smaller install can leave bytes from a previous larger uDisk beyond its
active map. On a verified safe-mode and contiguous secondary uDisk layout,
the installer can reuse those bytes within the six stock runtime allocations
when they match the replacement or the bundled stock uDisk. For a different
build, the tool can verify the live FTL table to establish that the expansion
is outside filesystem data. It backs up the full main and spare contents,
shows that it will reuse the extra blocks, and stages complete expansion
blocks before changing the current payload. The boot table is updated last.

If the FTL cannot be verified, an exact copy of the previously installed
larger ROM at `nrioFiles/udisk-previous.nds` can still establish ownership
by matching the leftover bytes. The new build goes at
`nrioFiles/udisk-replacement.nds`. Unrecognized spare data still stops the
install before any NAND is erased. `SESSION.TXT` records the decision.

Stock install needs a recognized safe-mode route. If it says the cart
boots firmware directly, [restore the compatible safe-mode route](safe-mode.md)
first. On DSi, the stock updater also requires the recognized DSi
safe-mode patch before it upgrades. An archived version appearing in
Check Cart does not guarantee it can be upgraded. For example, DS Fire
Link / Ultra N-Card 1.23o recognition is read-only. See the
[Fire Card archive audit](fire-card-archive-audit.md) for the sampled builds.

**uDisk setup → Repair stock uDisk** is separate from **Install stock uDisk 1.45**.
Use it for supported layouts with damaged stock firmware, not as
a first step if only menu files are missing. It restores the bundled
1.45 payload and its secondary map, and leaves block 0 alone. This repair
still needs physical-cart verification.

**Experimental rollback.** The nrioTool stock installer can recognize
XuluDisk v0.6.3 (`cc2e50b2d88c`), v0.6.2 (`38eff86923e5`), v0.6.1 (`ba1cd599742f`), v0.6 (`00aa2a77ebe5`), v0.5.5 (`cc1e3ba849dc`), v0.5.4 (`ad830c8b4195`), v0.5.3 (`c0555480eeae`), v0.5.2 (`035e6b582fe3`), v0.5.1 (`4b4ef64b65fb`), v0.5 (`702f59554020`), v0.4.1 (`5b38b2cee6d2`), v0.4 (`e935e9752c88`, `6a9f7d797d57` and `1fbff4c00e8f`) and two v0.3 builds (`755b432b2978` and
`8d9c0fa251fc`) by their fingerprints on a verified secondary map. The
identifiers shown here are SHA-256 prefixes. **Install stock uDisk 1.45** requires separate
backup storage, a recognized safe-mode route and a match for all six
allocations, including padding. A version label alone cannot qualify a build.
The installer rechecks the primary route, source and backup after confirmation.
**Repair stock uDisk** still refuses this firmware.

Only simulated carts have passed this rollback test. Keep working carts
on their current firmware. **Boot stock uDisk** in XuluDisk recovery runs
the embedded copy for one session and leaves installed firmware in place.

Review the backup and target shown on screen before holding **L + R**
and pressing **A** for a NAND write. Wait for verification, run Check
Cart again, and test a normal boot. Don’t format just because you updated
if the cart boots and the filesystem works.

## Fix missing menu files

If FAT mounts, choose **uDisk setup → Set up stock XMenu**. nrioTool
contains the stock `xmenu.dat` and `DSYSTEM` starter files. It streams
them to the cart without needing a separate download or NitroFS access.
It leaves a custom menu alone except for the recognized old file-based
XuluMenu wrapper, which it backs up as `xulu-old.nds` before replacement.
Use **Copy stock/custom XMenu** when supplying your own menu files.

**Delete old uDisk installer** only removes a recognized leftover
`autorun1.nds` from the cart’s filesystem. It does not uninstall uDisk
or change the boot tables.

## Boot a launcher automatically

For XuluMenu itself, use the file installer and boot `xmenu.dat`. On one
N-Card with an older XuluMenu uDisk replacement, Pokémon Diamond lost
progress when launched through a test `boot.nds`. The pending record
disappeared during startup without updating the save file. In the matching Autoboot Compact firmware replay,
the old homebrew launcher moved the banked record into
`DSYSTEM/xulu-recovery-NNN/` with a 256 KiB SRAM copy. Preserve any such
folders. The SRAM copy alone is incomplete for 4 Mbit saves. With the override removed, `xmenu.dat` kept
progress across both a cold boot and a switch to Zelda and back.

After verification, check the **N-Card root** for overrides. The installer
can park a matching test launcher as `XULU.BOT` if that name is free.
An already-installed result leaves overrides untouched. Back up and move
aside any remaining test launcher, then check **Auto XMenu** on the older
replacement. Leave the DSi SD's boot files alone.

For other DS launchers with hidden XuluMenu installed, put the launcher at
`boot.nds` in the **N-Card root**. No installer or numbered forwarder is
needed. Hold **B** at startup to open XuluMenu's browser instead.

Unmodified stock uDisk 1.45 does not look for `boot.nds`. It tries the
first present `autorun1.nds`, `autorun2.nds`, or `autorun3.nds` before
`xmenu.dat`. If an older nrioTool installed its boot.nds forwarder,
updating nrioTool does not remove it. Move that `autorun1.nds` aside
only if you know it is the old forwarder and no longer need it.

## Restore a backed-up FAT sector 0

If you know the logical FAT boot sector or MBR was damaged and have its
exact 512-byte backup from the same cart, use **Utility Menu → More tools → DLDI Menu →
Restore FAT sector 0** in DSi mode. Put the backup at
`sd:/nrioFiles/nrio_fatsector0.bin`. The tool can restore it without
mounting the filesystem, saves the current sector before confirmation,
and verifies the write. This restores only that sector, not a whole FAT
image or physical NAND block 0.

## Rebuild the filesystem

After a verified direct-boot conversion, **A** opens setup options. If
nrioTool finds an existing FAT map, it offers to keep the files. It only
offers Quick Format in this guided flow when it found no map and had no
map read errors or rejected markers. Formatting and XMenu file setup each
still ask for their own confirmation.

Quick Format can create a filesystem even if FAT and its NAND map are
missing. Launch nrioTool from independent storage. A fresh direct-boot
cart still needs a supported boot layout first. If it boots straight into
a game, see [Convert a direct-boot cart](safe-mode.md#convert-a-direct-boot-cart).

All format options **erase the cart’s files** and preserve the boot
firmware. They do not fix an erased block 0. Copy readable files off the
cart first if you want to keep them.

1. Launch with mounted internal SD in DSi mode. An installed DSi System Menu title works with mounted SD even without a launcher path. On DS or DS Lite, use separate writable Slot-2 DLDI storage. Formatting from a DS-mode Slot-1 launch is blocked.
2. Open **uDisk setup**. Choose **Quick Format 64 KiB** to rebuild FAT and skip known bad blocks or blocks it cannot erase. Choose **Full Format 64 KiB** if you also want to write-test usable data blocks and record new failures. Full Format takes longer. For diagnosis without erasing files, run the [read-only NAND health scan](diagnose-and-back-up.md#check-nand-health) instead.
3. Read the prompt. Hold **L + R** and press **A** only if you’re ready to erase the files, and leave the console powered until it finishes. If it refuses the layout, keep the Check Cart report. Do not treat format refusal as proof that the cart cannot mount.
4. Wait for **Verified 32 KiB clusters** or **Verified 64 KiB clusters**.
   After the physical writes, nrioTool opens the cart driver read-only and
   compares logical sector zero with the requested FAT boot sector. A read
   error or mismatch stops automatic menu setup. Check the cart and keep
   `nrioFiles/UDISK-FORMAT.TXT` if present. Do not repeat the format.
5. Run **Set up stock XMenu** after successful verification, then boot the cart normally. If setup or boot fails, save a fresh Check Cart report and `nrioFiles/UDISK-FORMAT.TXT` if present.

Quick Format has been tested on physical carts. Full Format has host
regression coverage and still needs hardware verification.

### Experimental 32 KiB format

**Quick Format 32 KiB (test)** is a separate Quick Format option
in **uDisk setup**. It uses 32 KiB clusters and aligns the filesystem
data to 16 KiB boundaries for the cart’s ROM mapping. It also checks
for a supported direct-boot layout where XuluMenu occupies the
secondary table location. It does not change the standard Quick or
Full Format defaults.

The formatter picks FAT12 or FAT16 from the final data-cluster count and
reports the type on screen and in `UDISK-FORMAT.TXT`. FAT16 needs at least
4,085 data clusters. The 128 MiB NSMB cart is too small for FAT16 at 32 KiB
per cluster once the reserved NAND area is excluded. Larger volumes use
FAT16 automatically when they meet that threshold.

Apache Thunder reported a successful hardware test. Compatibility
across cart revisions and with stock uDisk is not established, so use
standard Quick Format if you do not need 32 KiB clusters.

### Check Cart and lab builds

Check Cart recognizes the historical XuluDisk lab image with SHA-256 prefix
`76d7c34a` by two sample sectors. This only affects diagnostics. It does
not qualify the image for installation or authorize a NAND write. Use the
verified release image from the installer for real carts.
