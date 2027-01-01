# Update, format, and set up a cart

[Back to the nrioTool README](../README.md)

Start with [Check Cart](diagnose-and-back-up.md). Back up block 0 and copy
any files you want to keep to separate storage. Hidden uDisk or XuluMenu
firmware and the `xmenu.dat` menu file are different things. If the
firmware works and only the files are missing, skip the firmware install.

## Guided Setup

Start nrioTool from the DSi SD. Choose **Check Cart** and press **A Next** on the summary when offered. The report is read-only. **B** exits the report. Direct-boot conversions and boot padding repairs keep their separate reviews.

### Back up first

Choose any backup option and return to the guide afterward.

| Option | What to keep |
| --- | --- |
| **Check filesystem** | [Scan the FAT](filesystem-check.md) and recover unowned chains to SD before deciding whether to format. |
| **Copy files to SD** | The cart opens read-only. Use **X → Copy** or **Copy folder**, switch to SD with **L/R**, then **X → Paste here**. Press **Y** to return. |
| **Save snapshot** | Keep the entire `SNAPnnn` folder, including both SRAM reads and any [legacy saves](diagnose-and-back-up.md#back-up-older-n-cards). |
| **Export recovery bundle** | Keep the boot data and report. This does not include the complete game library. |
| **Full NAND dump to SD** | Optional raw archive. Let the dump finish if you need a complete image. |

Verify the copies on a PC. You can exit and run **Check Cart** again after checking them. **Continue after backup** is your decision. nrioTool cannot verify that you copied everything you need.

### Follow the detected route

- **Compatible filesystem** — Keep the firmware and skip formatting. Follow [Game launch setup](#game-launch-setup), then select **Install XuluMenu** if offered.
- **Supported older firmware** — Review the DSi safe-mode patch if offered. Then review the recommended **stock uDisk 1.45** update or **XuluDisk** installation. XuluDisk has a separate read-only review before the installer. Keep power connected. Press **A** after a verified step to continue. The guide rechecks the layout.
- **Firmware ready, no compatible FAT map** — **Review Quick Format** is for confirmed legacy or empty filesystems only. **Formatting erases all cart files and saves.** Missing files or a mount error alone do not mean it is safe to format. After a successful format, follow the game map and XuluMenu checks.
- **Unfamiliar layout or startup override** — Select **Manual setup / recovery** on the backup screen. Check the report before choosing the next step. If reads failed, reseat the cart and recheck it.

Firmware writes and formatting retain their own **L + R + A** confirmations. Cancelling a review stops that step. During game launch setup or manual XuluDisk review, use **Finish pending save** if offered. Other firmware actions may still direct you to the cart menu.

After XuluMenu verifies, choose **Restore with File Browser** to copy games and saves from SD to the cart. Keep the new `xmenu.dat`. Do not restore old firmware updaters or launcher overrides. Power off, boot normally, then test a game and save retention.

### Game launch setup

If XuluMenu says **No usable game map slot**, run **Check Cart → A Next → Continue after backup**. Do not format again. The launcher stores game maps separately from the filesystem. Old data can remain there after a successful format.

After a format or on a mounted cart, Guided Setup checks the space for game maps. If prompted, choose **Prepare game maps**. On a migrated cart with verified 128-page legacy blocks, nrioTool verifies the boot routes, checks saves and copies up to two complete legacy blocks to a new `sd:/nrioFiles/MAPSnnn` folder. Each file is named by its NAND byte address and includes spare bytes. Keep that backup.

When a game save is pending, nrioTool reads SRAM twice and tries to verify a backup in a new `sd:/SNAPnnn` folder. Check the save name and press **A** on **Finish pending save** to write it back. The normal path verifies the save and checks that the pending record has cleared.

If you need to proceed without finishing the save, press **X** on **Finish pending save**, **Save backup failed** or **Save not verified**. Press **A** to confirm or **B** to stop. This choice applies only to the current setup operation. It leaves a pending record in place and does not mark the save as verified. An interrupted file swap, changed save state or cartridge removal still stops setup.

**Unsaved progress may be lost.** Keep any SD snapshot and the cart's save files. Do not delete `LASTSAVE.SDB`, format, overwrite saves or start another game until you have recovered the pending save.

Press **B** to cancel or **L + R + A** to clear the reviewed legacy blocks. nrioTool rechecks the backup and cart before erasing, verifies the erased blocks and scans the map space again. Unrecognized blocks stay untouched. If the menu already matches, continue to **Setup complete** or **Save still pending**. Otherwise follow **Install XuluMenu**. Use **Restore with File Browser** to copy games or **Finish setup** if they are already on the cart.

### Manual setup and recovery

On DSi with SD access, choose **Check Cart → A Next → Manual setup / recovery**. You can use this route even when nrioTool has no firmware recommendation. Start with the backup options. The cart model does not have to be in the known-carts list.

| What you need | Choose |
| --- | --- |
| A cart that no longer boots | **Recover unbootable cart** when available, or **Advanced NAND tools** for safe mode, boot-region backups and restore. Use a verified backup from this cart. |
| A recognized firmware update | **XuluDisk Manager** for the standard installer or **uDisk setup / format** for stock uDisk 1.45 and custom uDisk. |
| An unfamiliar firmware version | **Manual XuluDisk review**. This also appears in **XuluDisk Manager**. Review is read-only. |
| A new filesystem after upgrading a confirmed old layout | **uDisk setup / format → Quick Format**. Formatting erases files and saves. Never use it to test a failed mount. |
| A working compatible filesystem | **Install XuluMenu**, then **Restore with File Browser** to copy your files from SD. |
| New readings after recovery | **Recheck cart** to update the recommendations. |

**Manual XuluDisk review** checks the NAND geometry, N-Card header, primary boot area and secondary firmware map. It can replace an unlisted firmware image when the map identifies a separate, contiguous 768 KiB target at `0x80000`. It leaves both boot maps intact. A passing review establishes where the firmware fits. Boot compatibility on a new board still needs testing.

Check the block count and the map and firmware CRCs. Choose **Prepare XuluDisk install** to back up the affected blocks to SD. If the modern filesystem is absent, the save journal may be unavailable. Verify your file and SRAM backups before confirming with **L + R + A**. A changed cart, failed backup or changed firmware stops the operation. After verification, Check Cart runs again.

If a tool cannot establish the geometry or locate its target, use the recovery tools to inspect or restore the boot layout and recheck. Do not guess the block size or flash another cart's backup. A failed read does not mean a block is empty.

## Older carts

XuluMenu and XuluDisk target the filesystem layout used by **uDisk 1.45**. A working 1.45 layout needs no format for a menu update. A missing map alone can also indicate damaged data or a read error.

1. Run **Check Cart**. On a DSi, [copy the old files and take a save snapshot](diagnose-and-back-up.md#back-up-older-n-cards). Verify the SD copies on a PC. A firmware backup alone does not include your games and saves.
2. Open **Utility Menu → Recovery → Advanced NAND tools → uDisk setup → Install stock uDisk 1.45** if your layout supports the stock upgrade. Alternatively, use **Utility Menu → XuluDisk Manager → Review / verify (read only)** to check for a supported direct XuluDisk installation. Keep power connected through verification. For an unfamiliar layout, see [Manual setup and recovery](#manual-setup-and-recovery). Stop on read errors and recheck the cart.
3. Run **Check Cart** again. Firmware installation does not convert a legacy filesystem. If you upgraded from a confirmed legacy layout and still need a new filesystem, return to **uDisk setup → Quick Format**. **Formatting erases all cart files and saves.** Only proceed after verifying the backups. If the compatible filesystem already mounts, skip formatting.
4. Choose **Install XuluMenu** and restore your games and saves. Keep the new `xmenu.dat` and avoid copying old firmware updaters or launch overrides back onto the cart.

## XuluDisk Manager

Use independent storage for backups. A standalone build with XuluDisk
included needs only `nrioTool.nds` on the SD, plus any required backup
files. The manager uses the built-in image first, even if an old copy
remains on the SD. Builds without that image read `nrioFiles/XuluDisk.nds` from SD. Keep the DSi preview separate.
Open **Utility Menu → XuluDisk Manager → Review / verify (read only)**.
The review checks the installed image, safe-mode route, secondary map and
six padded allocations. On matching installations it stops after checking
the live image. Otherwise it checks the candidate and simulates the block plan.
A review creates no backup and makes no changes to NAND.

The manager accepts the reviewed XuluDisk v0.6.3 release (SHA-256 prefix
`cc2e50b2d88c`) and [local builds](../MANUAL.md#standalone-xuludisk-manager-build)
with the versioned XULUDISK marker. The first line of review and write confirmation shows **Target CRC**.
Check that the two values match. **Installed CRC** in manual review refers to the old firmware. Rebuild older development files with the current Makefile.
Only install trusted files. The marker and checksum do not prove who built them.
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

### Older hidden XuluMenu installations

Some hidden menus use seven or eight consecutive 128 KiB allocations.
The manager checks the menu signature across the mapped ROM, including
the part beyond XuluDisk’s six allocations. It keeps both boot tables
and leaves the extra allocations unchanged. On the 8 Gbit FPGA DS-Linker
capture, the review lists three 256 KiB firmware blocks. Keep your
working patched safe mode. There is no need to replace block 0 or format
a working filesystem for this update.

### DS-Linker 1.23O with a missing FAT map

For the tested dump layout, the manager can review a 72-entry revision-3
table even when the outer ROM size is zero. It checks the NAND geometry,
patched safe mode, safe-mode ARM9, table and all three firmware blocks.
The check accepts the original DS-Linker route or the verified universal
replacement. It uses the detected capacity and erase size across supported
NAND manufacturers. A matching NAND ID alone cannot establish compatibility.
The expected review shows **DS-Linker 1.23O** and **3 blocks**. On one 2 GiB DS-Linker (NAND ID `2555D5EC`), the owner verified XuluDisk
installation, an update before formatting, recovery access and normal boot.
Quick Format verified 64 KiB clusters and skipped 43 blocks on this cart.
Guided Setup finished a pending save and prepared game maps. Mario Kart DS
then launched and retained progress after reboot. The skipped block count
is specific to this cart. Other layouts still need separate verification.

Back up SRAM separately before installing. When the map is missing the
save journal cannot be checked. On this layout, **Install / update XuluDisk** also works if you already
installed XuluDisk and have yet to format the cart. The installer verifies
the existing XuluDisk image, the original DS-Linker map and the patched
safe mode. A missing map must be confirmed without read errors or rejected
markers. Verify file and SRAM backups before confirming the update. A mount failure on a detected filesystem
still stops installation. The update leaves both maps and the last 24
chunks intact. It does not restore the filesystem or install XMenu files.
Keep the original dump and the region backup. Do not format to test a mount.

On a 2 GiB DS-Linker, all four modern map locations can still hold old
filesystem data. Quick Format checks every legacy tag in that area before
erasing data and checks the destination again before writing the map.
It skips data blocks with unrecognized tags. A preflight stop means no
NAND writes occurred. The displayed page is the physical block being checked.
Keep the report and backups if the check fails. Full Format is not a workaround.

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
1 GiB capacity, 128-page blocks, complete raw boot and map blocks, and two matching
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

Use this checklist on a cart with a working uDisk 1.45 layout. For legacy filesystems, follow [Older carts](#older-carts) first. If recent progress is missing,
start with [save recovery](../XuluMenu/docs/save-recovery.md) before
booting the cart again.

1. **Preserve the cart.** Launch `nrioTool.nds` from the DSi SD in DSi
   mode. Run **Utility Menu → Check Cart**. Use [manual setup](#manual-setup-and-recovery) for an unfamiliar layout. Stop on read errors. [Back up block 0](diagnose-and-back-up.md#make-a-recovery-backup)
   and copy the files and saves you want to keep off the cart separately.
2. **Check the starting state.** In **Utility Menu → Diagnostics → Run checks (read only)**,
   note the boot files and save state. A first install may have no
   backups or registered banks. Resolve a pending save or unreadable journal before proceeding. If the cart already matches the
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
   check Auto XMenu on replacement firmware. Keep working uDisk 1.45 firmware in place.

### Menu backups

- If `DSYSTEM/XMENU.BAK` is missing, nrioTool copies a recognized stock `xmenu.dat` there before installing XuluMenu. If XuluMenu is already running on the cart, an update saves that version under `sd:/nrioFiles/PREVIOUS/` and uses the bundled stock menu for `XMENU.BAK`.
- If the backup is unfamiliar or differs from the stock menu being replaced, nrioTool keeps it, shows a warning and puts the verified stock copy in `cart:/DSYSTEM/MENUS/`. A different SD backup is also preserved, with the new copy under `sd:/nrioFiles/MENUS/`.
- This version includes the 4 Mbit save resources. An unrecognized `XMENU.BAK` can still prevent stock restoration. Keep a copy of that file before replacing it with a verified stock menu. Check **XuluMenu → Status** for **Resources OK**.

### Retry an interrupted menu copy

Keep `xmenu.dat` in place. Reopen nrioTool and choose **Install XuluMenu** again.
An update clears empty installer staging files and reuses a complete
`XULU.TMP` or `XULU.NEW` only if it matches the bundled menu. If nrioTool
reports an unfamiliar temporary file, preserve it on SD before retrying.
Leave `XULU.OLD` in place if a previous swap was interrupted.

If the cart reports no space despite free bytes, check for a full root
directory on FAT12 or FAT16. For a write, FAT sync or verification error,
reopen nrioTool and run **Check Cart** before retrying.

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
   (`721C4854`). The bundled layout also accepts custom banner artwork with a valid
   banner checksum and in-place skin bitmap changes. The program code,
   filesystem tables, bitmap headers, settings and save database must still
   match. The three-resource check alone cannot authorize a restore.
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
Link / Ultra N-Card 1.23o recognition alone does not qualify for the stock upgrade. XuluDisk Manager checks the specific DS-Linker layout separately. See the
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
map read errors or rejected markers. After formatting, choose XuluMenu on DSi or review stock XMenu setup. Each operation has its own confirmation.

Quick Format can create a filesystem even if FAT and its NAND map are
missing. Launch nrioTool from independent storage. A fresh direct-boot
cart still needs a supported boot layout first. If it boots straight into
a game, see [Convert a direct-boot cart](safe-mode.md#convert-a-direct-boot-cart).

All format options **erase the cart’s files** and preserve the boot
firmware. They do not fix an erased block 0. Copy readable files off the
cart first if you want to keep them.

1. Launch with mounted internal SD in DSi mode. An installed DSi System Menu title works with mounted SD even without a launcher path. On DS or DS Lite, use separate writable Slot-2 DLDI storage. Formatting from a DS-mode Slot-1 launch is blocked.
2. Open **uDisk setup**. Choose **Quick Format** to rebuild FAT and skip known bad blocks or blocks it cannot erase. Choose **Full Format** if you also want to write-test usable data blocks and record new failures. Full Format takes longer. For diagnosis without erasing files, run the [read-only NAND health scan](diagnose-and-back-up.md#check-nand-health) instead.
3. Choose the filesystem and cluster size. Read the prompt. Hold **L + R** and press **A** only if you’re ready to erase the files, and leave the console powered until it finishes. If it refuses the layout, keep the Check Cart report. Do not treat format refusal as proof that the cart cannot mount.
4. Wait for the requested cluster size to be verified.
   After the physical writes, nrioTool opens the cart driver read-only and
   compares logical sector zero with the requested FAT boot sector. A read
   error or mismatch stops automatic menu setup. Check the cart and keep
   `nrioFiles/UDISK-FORMAT.TXT` if present. Do not repeat the format.
5. Run **Set up stock XMenu** after successful verification, then boot the cart normally. If setup or boot fails, save a fresh Check Cart report and `nrioFiles/UDISK-FORMAT.TXT` if present.

Quick Format has been tested on physical carts. Full Format has host
regression coverage and still needs hardware verification.

### Filesystem and cluster size

Quick and Full format use the same options. Pick one row in nrioTool,
or press Left or Right in XuluDisk. The stock 64 KiB layout is marked
**(recommended)**. Formatting erases games, menu files and saves.

| Cart | Recommended | Other options |
| --- | --- | --- |
| 128 MiB | FAT12 64 KiB | FAT16 16 KiB |
| 256 MiB | FAT12 64 KiB | FAT16 32 or 16 KiB |
| 512 MiB or 1 GiB | FAT16 64 KiB | FAT16 32 or 16 KiB |
| 2 GiB | FAT16 64 KiB | FAT16 32 KiB or FAT32 16 KiB |

XuluMenu maps 16 KiB chunks. The formatter aligns the data area to those
chunks. The number of clusters determines the FAT type, so the format
screen lists only compatible combinations. The 2 GiB FAT32 layout uses
two FATs and a backup boot record. It passed emulator checks with uDisk
1.45. Physical boot and USB compatibility remain experimental.

A full 512 MiB file needs a 1 GiB or larger cart with enough free space.
The reserved NAND regions leave less than 512 MiB on a 512 MiB cart.
Game compatibility also depends on the dual-map support in XuluMenu.

### Check Cart and lab builds

Check Cart recognizes the historical XuluDisk lab image with SHA-256 prefix
`76d7c34a` by two sample sectors. This only affects diagnostics. It does
not qualify the image for installation or authorize a NAND write. Use the
verified release image from the installer for real carts.
