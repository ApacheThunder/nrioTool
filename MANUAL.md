# nrioTool

Inspect, back up, and repair N-Card and compatible clones on a Nintendo DS,
DS Lite, or DSi. You can also dump hidden SRLs, manage files, and mount a
working cart filesystem over USB with a Slot-2 writer.

[Download nrioTool 2.0](https://github.com/ApacheThunder/nrioTool/releases/tag/2.0) and choose `nrioTool.zip`.

## First setup on DSi

Put `nrioTool.nds` at the root of the DSi SD and open **Check Cart**. On the summary, press **A Next** for [Guided Setup](docs/update-and-format.md#guided-setup) when offered. **START** opens the [filesystem checker](docs/filesystem-check.md) on DSi. **B** leaves the report.

1. Copy files to SD, take a save snapshot and export a recovery bundle. Check the copies on a PC before choosing **Continue after backup**.
2. Follow the recommendation for the detected layout. A compatible filesystem goes straight to XuluMenu. On a supported older layout the guide offers a firmware review first. If your cart is unfamiliar, choose [Manual setup / recovery](docs/update-and-format.md#manual-setup-and-recovery) to review boot repair, firmware, formatting and menu installation options.
3. **Formatting erases the cart’s files and saves.** Review Quick Format only for a confirmed legacy or empty filesystem after verifying backups. Keep power connected until verification finishes.
4. Choose **Install XuluMenu**, then **Restore with File Browser** if needed. Copy games and saves from SD. Power off and test a normal boot.

If a save is pending, use **Finish pending save**. If verification fails, **X** then **A** lets you [continue setup without finishing the save](docs/update-and-format.md#game-launch-setup). Recover the pending save before starting another game. The separate **Utility Menu → XuluDisk Manager** remains available for optional firmware updates.

For the experimental [dual-map game launcher](XuluMenu/docs/dual-map.md), update XuluMenu only. No XuluDisk installation is needed.

## List of Known Carts

<p align="center">
  <img src="https://github.com/ApacheThunder/nrioTool/raw/main/carts.jpg" alt="NinjaPass Junior 512M, DS Fire Link, Sunny Flash, F-Card, ExpressCard, DS-Linker, N-Card.">
</p>

Tested carts include

- DS Fire Link (8 Gbit and 16 Gbit).
- DS-Linker (8 Gbit and 16 Gbit).
- ExpressCard (16 Gbit).

A cart being listed or identified by Check Cart does not mean every write
operation supports its hardware or current boot layout.

## Standalone XuluDisk Manager build

To reproduce the reviewed firmware, run `make release-firmware` and
`python3 tests/release-firmware.py` in a full XuluMenu Git checkout.
Use `data/release/XuluDisk.nds` for that release.

For your own build, run `make XuluDisk.nds` in the latest XuluMenu checkout.
The Makefile adds a versioned XULUDISK marker and a checksum after DLDI patching.
Rebuild older development images to include the marker. Only use firmware
you built or trust. A checksum detects damage but cannot identify the author.

- For a standalone build, run `make clean` in nrioTool, then
  `make NRIO_XULUDISK_FILE=/absolute/path/to/XuluDisk.nds`.
- To test different builds from SD, build nrioTool without an embedded image
  using `make clean` and `make NRIO_XULUDISK_FILE=`. Place your build at
  `nrioFiles/XuluDisk.nds` on SD. An embedded image takes priority.

Keep cart backups out of the source `nrioFiles` folder.
Run `python3 tests/xuludisk-marker.py /path/to/XuluDisk.nds` to check a local build.

See [the read-only review and recovery steps](docs/update-and-format.md#xuludisk-manager).
Installing nrioTool on SD does not install firmware on the cart.

## Start here

If you’re not sure what went wrong, open **Utility Menu → Check Cart** first.
It checks the NAND, boot spare records, boot tables, and filesystem without writing to the cart.

| What you want to do | Guide |
| --- | --- |
| Find out why the cart won’t boot, check NAND health, or make a backup | [Diagnose and back up a cart](docs/diagnose-and-back-up.md) |
| Save a ROM dump, block-0 backup, and diagnostics together | [Export a recovery bundle](docs/diagnose-and-back-up.md#export-a-recovery-bundle) |
| Recover a white-screening or bricked cart, with or without a backup | [Recover a cart that won’t boot](docs/recover-a-bricked-cart.md) |
| Fix safe mode for DSi, replace a safe-mode ROM, or undo a bypass | [Patch, replace, or bypass safe mode](docs/safe-mode.md) |
| Update stock uDisk, install XuluMenu, or rebuild the filesystem | [Update, format, and set up a cart](docs/update-and-format.md) |

## Action Replay codes

The bundled XuluMenu supports an experimental DS-mode [cheat picker](XuluMenu/docs/cheats.md).
Install the XuluMenu file, highlight a retail game, press X, then Y.
No firmware change or game transfer is required. Supply your own matching
`.cht` beside the game or `DSYSTEM/usrcheat.dat` on the N-Card.

## Check 4 Mbit save banks

Use **Utility Menu → Saves → 4 Mbit save banks** to check registration and ECC
without changing the cartridge. See [bank results and setup limits](docs/save-banks.md).
If both banks are unregistered and the scan finds two verified blank areas,
the page offers experimental first-time setup. If one registered bank has recoverable errors and a spare is available,
the same screen offers **X → Review repair**. The repair is experimental
and affects all 4 Mbit games. Back up your files first. Press **B** to
leave without writing. Automatic diagnostics never start a migration.

## Inspect a cart before updating

Choose **Utility Menu → XuluMenu → Status** on DSi. The report reads the
cart without installing anything. Both this screen and **Run checks (read only)**
show the menu version and CRC32 for recognized builds. For example,
`1.5.1-8` means eight commits after the XuluMenu 1.5.1 tag. The number
identifies a development build. The comparison is against the bundled
file only, with no online lookup.

| Build label | Menu CRC32 | Change |
| --- | --- | --- |
| 3d606f6 | C8806839 | Shared SDK5 menu |
| HB-save | A71B9D02 | 2 Mbit homebrew save support |
| DB+288 | E1B99490 | Adds 288 fallback save types |
| Power | 79837DC6 | Charging indicator and power sampling |
| Startup | DF458925 | Use the selected theme during save writeback |
| Bank check | 4D59E05B | Identify which 4 Mbit launch check failed |
| Bank retry | 4F4E9A16 | Retry stable 4 Mbit data with redundant ECC |
| Legacy FAT | F2D937F7 | Read bounded stock ExpressCard and MK5 GIGA file chains |
| Mirrored | D4363CD8 | Recognize the same mirrored FAT16 geometry across brands |
| Split map | B2E68D39 | Discover split ROM chunks on the first mapping pass |
| Split reuse | 460665C0 | Reuse verified physical ranges |
| DS once | 1D23D963 | Temporary DS launch choice |
| Quiet boot | DCED8E53 | Verbose boot preference |
| Trimmed ROM | 52CA5FC9 | Bound final chunk repairs to the file length |
| Shared pad | C0A3C3A3 | Map trimmed cartridge space to a shared verified FF block |
| AR codes | 3784ECAD | Optional DS-mode Action Replay codes |
| DSi banks | AC7869EF | Layout-based native 4 Mbit saves and per-game override |
| Lab 18 | 987C7630 | Large-cart test builds |
| Lab 19 | EA45A229 | Dual-map boot and save defaults |
| Lab 20 | 3E328E36 | Native DSi dual maps |
| Lab 21 | 0A85BC88 | Data overlays |
| Auto XOV | 2B4D5072 | Automatic overlay cache |
| Shared XOV | 10E157E2 | DS shared chunks and VLIP / VT3V save defaults |
| Packed map | EBA435A5 | Smaller ARM7 map workspace |

The labels identify exact menu images. A rebuild with a different checksum
may show as unknown even if it includes the same features.

- **Matches bundle** means the file size and checksum match.
- **Update available** means the bundle is newer than the installed build.
- **Cart newer than bundle** means installing the bundle would downgrade the menu.
- **Different build, order unknown** means at least one build is outside
  the verified list. Keep the CRC32 for identification.

These messages are advisory. Installation remains a separate action. The backup
check verifies stock patch resources. Keep an independent full backup.

The two boot rows show the first file for each firmware family. Stock
tries numbered autoruns 1–3 before xmenu.dat. Xulu replacements check
boot.nds and udisk.nds first. The Xulu row shows file priority assuming
the menu is enabled. Check Auto XMenu separately on older replacements.
These rows do not identify the hidden firmware or account for held keys.

The last File Browser session counts checked NRIO sector reads, corrected
data, ECC-bit events, extra reads and checks that exhausted all attempts.
These are events, not unique bad blocks or lifetime wear. A copy retry can
span many sectors. Reopening File Browser or changing carts resets the
counts. For a physical sample, open **Check Cart → Y**. The
[health scan](docs/diagnose-and-back-up.md#check-nand-health) reads
block zero and samples other blocks without programming NAND.

## Menu audio

A two-note chime plays when the main menu opens. Moving the selection
with **D-pad Up/Down** or touch plays a short click. The clips are
generated in memory. No audio files are needed on the SD.

nrioTool keeps the cartridge header in a private buffer. During DSi
startup, libnds on ARM7 still consults the running application's header
to choose the touchscreen and audio codec interface. Keeping that header
intact preserved sound through cartridge setup, XuluMenu and Pokémon
Diamond on the test DSi.

## Usage

1. On DSi, put `nrioTool.nds` and a folder named `nrioFiles` on the SD card. Launch with DSi SD access, for example from Unlaunch. Recovery inputs and backups go in `sd:/nrioFiles`.
2. On DS or DS Lite, launch `nrioTool.nds` from a homebrew launcher. For advanced recovery or formatting, use separate writable Slot-2 DLDI storage and put `nrioFiles` at its root. Standard dumps use `fat:/nrioFiles`.
3. Use **Up/Down** to highlight a row, **A** to select, and **B** to go back. Options depend on the cart, console mode, and available storage. If normal startup is blocked by a bad cart, hold **L** while starting nrioTool from separate storage to go straight to recovery.

The 2.0 ZIP also includes `nrioTool.cia` for 3DS and a `title` folder for a
HiyaCFW System Menu install. Neither is needed when launching `nrioTool.nds`
directly. Copy or merge the included `nrioFiles` folder without replacing your
existing backups.

## Features

* **Main Menu** also offers **Utility Menu**, **Dump Cart Data** and **File Browser**. The dump menu groups the ROM, banner, SRL, and raw NAND exports available for the cart. Use **D-pad Up/Down** and **A**, or tap a menu item to highlight it and tap the highlighted row to open it. Use **D-pad Left/Right** to page through long menus. **B** goes back.
* **Utility Menu → Recovery → Recover unbootable cart** runs a raw NAND check and can restore block 0 from DSi SD. [Recovery guide](docs/recover-a-bricked-cart.md#recover-an-unbootable-cart-from-dsi-sd)
* **Utility Menu** opens **Check Cart** and **XuluDisk Manager** directly. A detected Slot-2 writer adds **Mount USB drive**. The available groups depend on the console, cart and storage.
  * **XuluMenu** contains the bundled browser, settings, version checks and file installation or restoration.
  * **Saves** contains snapshots, an SRAM battery check and 4 Mbit bank checks.
  * **Diagnostics** contains combined checks, B7 review, support reports and advanced tests.
  * **Recovery** contains the recovery bundle, unbootable cart support and advanced NAND tools.
  * **More tools** contains GodMode9Nrio, the update file builder and DLDI operations.
* **Convert direct-boot cart** installs safe mode and stock uDisk for recognized layouts. Use **Check Cart → Review cart conversion** to preview the bundled universal safe mode and stock uDisk 1.45 before confirming. No external ROM is needed for matching boot records. [Conversion and recovery guide](docs/safe-mode.md#convert-a-direct-boot-cart)
* **File Browser** switches between available volumes and supports whole-folder copy, batch file copy and cut, paste previews, filename conflict choices, rename, confirmed folder deletion, and a touch keyboard. Tap a drive tab to switch, or use **L/R**. Tap a row to select it and tap the selected row to open it. **Y** or **Exit** leaves from any folder. Physical controls and the selected name are on the top screen. Long selected names scroll in place. A long folder path scrolls when the selected name fits. Tap **Paste** after copying or cutting, or use **X → Paste here**. The keyboard has touch **Shift**, **Sym**, **Space**, and **Del**, plus **L/R** to move the filename cursor and **START** to save. GodMode9Nrio remains available.
* **DLDI Menu** is available in DSi mode. It keeps the FAT-image dump and can dump or restore logical FAT sector 0 without mounting the cart filesystem. Restore requires an exact 512-byte FAT boot sector or FAT MBR, saves the existing sector, and verifies the write after restarting the driver. **Dump FAT image** reads the logical sector count from the cart driver and saves
  `sd:/nrioFiles/nrio_fatimage_dump.bin`. The cart stays read-only during the
  dump. Press **B** to cancel. The tool writes a new `.part` file, checks the
  final size after closing, then rereads the entire SD file and checks its
  CRC32 against the source stream before renaming it. Move any previous dump or
  leftover partial before trying again. Return to the other tools without
  rebooting. This logical image excludes hidden firmware and spare bytes.

**Build Update File** converts a raw firmware image at `nrioFiles/update.bin`
to `nrioFiles/update_converted.bin`, with the three ECC bytes the stock
uDisk 1.45 BIOS updater expects after each 512-byte sector. It pads the
decoded image with `FF` to a 128 KiB boundary and does not install firmware.
The converted file replaces the `udisk_eng.nds` NitroFS payload when
rebuilding that stock updater. Renaming the converted file to `.nds` does not
make it bootable. Use the file installer for XuluMenu.
In DSi mode, **Boot GodMode9Nrio** uses an existing
`sd:/nrioFiles/GM9Nrio.nds` or extracts the bundled copy if needed.

**Utility Menu → XuluMenu → Open file browser** starts the included retail
launcher in DSi mode. Run `sd:/nrioTool.nds` with an N-Card inserted,
then press **A** on a DS or DSi-enhanced game. Holding **B** while starting
nrioTool opens the same browser. Standard DS saves use `.SAV` and DSi-enhanced
games use `.dsi.SAV`. Reopen the browser after playing to write back SRAM.
Native DSi 4 Mbit saves use [verified SDK5 layouts](XuluMenu/docs/browser-plus.md#native-dsi-banked-saves).
For a known 512 KiB Flash title, use **X → Select** to review a per-game override.
Black and White retain additional trainer checks. No firmware change is required.

### Install or update the file menu

For a first installation, follow the [setup and cold-boot checklist](docs/update-and-format.md#first-xulumenu-setup).

Use the N-Card's root `xmenu.dat` for XuluMenu. Keep working uDisk 1.45 firmware in place. For older layouts, [back up before upgrading and formatting](docs/update-and-format.md#older-carts). Check for a [legacy boot override](docs/update-and-format.md#boot-a-launcher-automatically)
if Pokémon Diamond loads older progress.

Run `sd:/nrioTool.nds` in DSi mode with the N-Card inserted. Choose
**Utility Menu → XuluMenu → Install XuluMenu (file)** once. The bundled menu installs
immediately. Keep power connected until the result appears. This operation
uses the N-Card filesystem and SD only. It leaves hidden uDisk, save banks,
save files and pending save records untouched.

- The installer verifies the embedded menu and stock 4 Mbit resources.
  It keeps the original as `DSYSTEM/XMENU.BAK` on the cart and
  `nrioFiles/XMENU.BAK` on the SD. If no original exists on the cart, it
  uses the bundled stock resource file. If the SD already holds another
  verified stock release, nrioTool keeps it and saves this cart's verified
  release in `nrioFiles/MENUS/<CRC32>.BAK`. Unrecognized root menus and
  conflicting cart backups stop installation.
- The installer rechecks both stock backups before replacing `xmenu.dat`
  and again before removing `XULU.OLD`. If a backup fails the last check,
  the installer keeps any previous menu and leaves settings and overrides
  alone. If the installed size and CRC match the bundle, a repeat install
  makes no changes and reports any remaining `XULU.OLD`. Updating a
  different XuluMenu build requires a valid stock `DSYSTEM/XMENU.BAK`.
  A successful installation enables Auto XMenu if needed and parks a matching test `boot.nds` as `XULU.BOT` if free.
  Other overrides keep their priority. Check the name shown in the result.
- After a power interruption run the installer again. A complete matching
  `XULU.NEW` can resume. Preserve any `XULU.OLD` until you have verified
  the working menu.

To return to stock, select **Utility Menu → XuluMenu → Restore stock XMenu**.
The first screen is read-only. **B** cancels. **A** confirms the swap or
finishes verification if stock XMenu was already restored before an interruption.
Read the [backup requirements and interruption instructions](docs/update-and-format.md#restore-stock-xmenu)
before confirming.

**Utility Menu → XuluMenu → Settings** on DSi edits the N-Card's
`DSYSTEM/XULU.INI`. Use **D-pad Up/Down** to select an option, **D-pad Left/Right**
to change it, START to save and B to cancel. Saving verifies a temporary
copy, rotates the previous settings to `XULU.CBK` and checks the final file.

**Separate saves** defaults to Off. Updated XuluMenu builds use `Game.SAV` in both launch modes for compatible enhanced games. Turn this on to retain an independent `.dsi.SAV`. Resolve conflicts in XuluMenu.

**Check game data** defaults to Off unless you previously saved a setting. Off skips the full scan on banked game launches. This can miss damaged data. Hold L while launching with A to check once. Install the updated XuluMenu for this setting to take effect.
Choose the theme in XuluMenu. The editor preserves the theme and unknown keys.

**Auto XMenu** defaults to On. The updated DS uDisk replacement checks
`boot.nds`, `udisk.nds` and numbered autoruns 1 through 3 first. If none
exists, On tries `xmenu.dat` through stock uDisk and Off opens the browser.
Holding B at cart boot skips normal autoboot. Editing the setting does
not install firmware or change nrioTool's separate Boot XMenu/XuluMenu action.

XuluMenu installation is file-only. The separate **Install custom uDisk**
tool still accepts an external firmware image for advanced maintenance.

**Main Menu → Boot XMenu/XuluMenu** opens the cart’s `xmenu.dat` from nrioTool in DSi
mode. Launch nrioTool from DSi SD with the N-Card inserted. Both paths
initialize Slot-1.

* **XuluMenu** loads the installed file directly from a read-only mount.
  nrioTool checks the four executable sections, size and CRC32, verifies
  a second read, then hands the image to ARM7 in DSi RAM. The bundled
  file-menu build and versions 3d606f6, HB-save, DB+288 and Power are
  supported. A damaged or unrecognized XUFM image stops the launch.
  This path skips the stock ROM map and autorun dispatcher. Numbered
  autorun files remain in place and still affect normal cart boot.
* **Stock XMenu** still requires the existing ROM map and stops if a
  numbered autorun takes priority. The map check
  supports FAT12, FAT16 and FAT32 with clusters of at least 16 KiB.
  If a FAT16 formatter rounded each table down by less than one sector,
  the read-only map check can use links inside both tables when the two
  copies agree. Links beyond the available entries still fail.
  If it fails, see **Utility Menu → Diagnostics → Advanced diagnostics
  → Compare XMenu map**. Back out if uDisk shows a format prompt.

The launcher does not install firmware. Once the menu starts, normal
pending-save writeback can occur. Let it finish before restarting.

For a partly replaced NAND block, the read-only lookup follows the same
page boundary as normal file reads. Each used sector of a 16 KiB menu
chunk must be contiguous. A chunk spanning two separate runs or a stale
on-cart ROM map stops the launch. Keep the reported FAT LBA and entry
number. No map is rewritten. To use the included launcher independently,
choose **Utility Menu → XuluMenu → Open file browser**.

After building, run `python3 tests/menu-map-replay.py` with Unicorn and
`arm-none-eabi-nm` available. The stock test uses a simulated FAT16 volume
starting the menu at LBA 0x4600. It runs the linked lookup through the
map comparison and stops before staging the launch. It never accesses
a physical N-Card. Use `--legacy` in an older build directory to check
the original entry-zero failure. Both this test and
`tests/xulu-retail.py` also accept additional archived XuluMenu file
images as positional arguments to exercise the cart RAM path.

**Advanced diagnostics → Dump uDisk map area** remains available for a
read-only capture of NAND `0x200000–0x2FFFFF`.

**Main Menu → Dump Cart Data → Dump cartridge ROM** saves the Slot-1 ROM view to a new
`nrioFiles/cart-rom-NNN.nds` on DSi SD or separate writable Slot-2
storage. This is different from the 22-sector raw `stage1.bin` below.

To collect both views, use **Utility Menu → Recovery → Export recovery bundle**.
It can save a block-0 backup and Check Cart report even if the ROM
cannot be read. [Recovery bundle instructions](docs/diagnose-and-back-up.md#export-a-recovery-bundle)

## Dump SRLs

The Main Menu probes Slot-1 with the read-only NAND backend. **Dump Cart Data** lists the SRL dumps available for the detected layout. **Dump main SRL** saves the original 22-sector main area as `stage1.bin`. **Dump Safe Mode SRL**, **Dump bootleg SRL**, and **Dump uDisk SRL** follow their NAND block tables into `safe-original.nds`, `bootleg.nds`, or `udisk.nds`. The table reader recognizes a primary table redirected to uDisk and skips tables marked `QAFE`. Mapped dumps use 16 KiB blocks and retain the last block's padding. A credible ROM size limits the dump. For these bounded images, the dumper follows table order even if the physical chunks are reordered. Duplicate and out-of-range addresses stop the dump. Otherwise, the reader uses the valid prefix of the block table.

**Dump banner** saves the first 2 KiB banner at NAND offset `0x2000` as `banner.bin`. It appends `0x40` zero bytes to produce a standard `0x840`-byte v1 banner that **Install custom banner** also accepts.

The SRL and banner dumps save to the current storage's `nrioFiles` directory. They publish the finished file after a successful read and close. Press **B** during a dump to cancel. Safe-mode dumps get numbered filenames when a previous dump exists. Move other existing outputs before repeating a dump.

**Dump Cart Data → Dump block 0** saves the first erase block with its spare bytes and boot references. Use Left/Right to see additional pages. Depending on the cart and available storage, the menu also offers SRAM backups, save snapshots, the uDisk map, FAT sector 0, the FAT image and a recovery bundle. Block 0 restore remains under **Advanced NAND tools**.

The quick and full NAND dumps read the main NAND area without spare bytes.
**Quick NAND sample (3300)** saves 3,300 sectors to `nrioFiles/nrio_data.bin`.
**Full NAND dump to DSi SD** saves the main area of every sector on a
recognized chip to `sd:/nrioFiles/nrio-full.bin`. A single image must fit
below the FAT file size limit of 4 GiB.

**To pause a full dump**, press **B** and wait for the pause screen before
powering off. Keep the `.part` data and matching `.rsm` checkpoint together
in `sd:/nrioFiles`. Open **Full NAND dump** again with the same unchanged
cart and SD. Press **A** to resume, **X** to start a separate dump, or **B**
to go back. Do not install firmware, format the cart or play games between
sessions. The sampled cart data cannot distinguish every possible change.

nrioTool saves progress every 4 MiB and on pause. After an unexpected
interruption it can rewrite the unfinished tail from the last intact
checkpoint. It checks the saved prefix on SD and compares the last saved
chunk against the cart before continuing. A mismatch stops the resume.
Only the finished, size-checked file becomes a `.bin`. Keep earlier dumps
until you have verified the backup.

Old partial dumps without a matching checkpoint stay untouched. A new
dump uses a free numbered name when necessary. Quick samples and uDisk
map dumps still use **B** to cancel and do not resume.

## Mount the N-Card over USB

Use a DS or DS Lite with the N-Card in Slot-1 and an N-Card USB writer in Slot-2. With the USB-enabled build of nrioTool and a detected USB writer, hold **X** at startup or select **Mount USB drive** in the DS Utility Menu. Connect the writer to your computer. The cart's existing FAT volume appears as a removable drive, ready for copying ROMs and other files in either direction.

Eject on the computer before disconnecting the writer. The integrated
app exits after ejection. START is available while disconnected. Cancel
any format or repair prompts. The new shared build has been tested with
simulated hardware. Physical USB tests of earlier builds do not establish
that this version works with every adapter.

The standard build embeds `data/usb_mount.bin`, the same 73,280-byte
N-Card image used by XuluDisk 0.6.3. It uses the integrated NRIO driver
and checks the FAT extent, the last sector and the driver's capacity
before exposing the volume. The pinned USB SHA-256 is
`57a2798a477be8631dd6dc4dbb2147891d6c71ef968bb1e856932ffc09937975`.
Use the updated [nrio-usb-disk](https://github.com/ApacheThunder/nrio-usb-disk)
source with the integrated driver changes, run `make nrio`, then
`python3 tools/sync-usb.py /path/to/XuluMenu /path/to/nrioTool` there.
From a built nrioTool tree, run `python3 tests/usb-handoff.py` with
Unicorn installed to test RAM staging and the adapter checks.
[USB payload notices](USB-MOUNT-LICENSES.txt)

## Build

For a clean candidate on Linux or in the devkitPro MSYS2 shell, set `DEVKITPRO` and `DEVKITARM`, then run this from the nrioTool repository. Use a new output path without spaces, with Git, Make, Python 3 and the legacy libraries available.

```sh
bash tools/build-candidate.sh ../XuluMenu /path/to/legacy-libnds ../candidate
```

The script checks out both committed HEAD revisions in new folders. It ignores local changes and previous build outputs, builds the current XuluDisk and embeds that same file in nrioTool. It checks the SD archive before listing hashes in `candidate.txt`. The support report build time uses the last ARM9 source commit in UTC for reproducibility. This creates a development kit. Keep the historical firmware separate. Only distribute the tested SD archive and its matching release information.

Run `sh tests/cart-replay.sh` on Linux after building. Pass an absolute path to a private DS-Linker main-data capture for legacy browser testing. The separate formatter test accepts interleaved main and spare pages. Both tests simulate writes locally.

Set `DEVKITPRO` and `DEVKITARM` for devkitARM and add the devkitPro tools to `PATH`. The asset packer uses Python 3 with its standard `zlib` module, and the ARM9 build needs devkitPro’s `nds-zlib` package. The tested build uses libnds 1.8.3 and libfat-nds 1.1.5 in a shared legacy SDK directory. Run this from the repository root.

```sh
make LIBNDS=/path/to/legacy-sdk/opt/devkitpro/libnds
```

If the ARM9 compiler can’t find `zlib.h` or the linker can’t find
`-lz`, install `nds-zlib` via devkitPro pacman (`pacman -S nds-zlib`
in the devkitPro MSYS2 shell, or `dkp-pacman -S nds-zlib` on Linux).
An HTTP 403 from the package server is separate from the Python asset
packer error. [devkitPro portlibs](https://github.com/devkitPro/pacman-packages)

The Makefile builds `nrioTool.nds` and embeds the starter bundle. nrioTool’s private `cart:/` filesystem mount uses a directly linked ARM9 NRIO driver in ITCM and DTCM. Both XuluMenu images include an NRIO DLDI. The ROM loaders reserve 16 KiB for DLDI. The USB app includes its own linked NRIO driver. The build generates `data/nrio_bundle.bin` from `assets/starter.zip` and the sizes and CRCs of both XuluMenu builds. The launch images live in NitroFS. You don’t need to supply `data/udisk_145.bin`. Menu setup does not depend on a NitroFS FAT image. Keep the external `nrioFiles` directory for optional inputs, logs and backups. [In-app driver notes](arm9/nrio-driver/README.md) · [Integration notes and host tests](https://github.com/nextcode4u/DLDI-REA-Decomp/tree/main/n-card/recovery/nrioTool)

## Developer note

The recovery features were developed with assistance from AI language models. Some source code was generated or refined using AI, then reviewed, modified and integrated where appropriate.

## Credits

The menu, browser and touch controls share XuluMenu’s offline M PLUS Rounded 1c Medium atlas. See the [SIL Open Font License](XuluMenu/assets/fonts/OFL.txt). Technical reports retain the fixed-width console so addresses and checksums line up.

- lifehackerhansol for improvements to file read logic.
- SylverReZ for troubleshooting bugs.

### Retrying interrupted browser copies

When copying from the DSi SD to the mounted N-Card, paste the same files
or folder into the same destination again. The browser keeps a .PRT data
file and .RSM ownership record for transfers from 1 MiB through 2 GiB
minus one byte. Leave both files together. The browser checks retained
data against the source before reusing it. Folder paste skips files
already present under their final names. Use individual Copy and Replace
to recheck a specific existing file. A partial from an older build without
a matching record cannot be resumed.

The browser shows the speed and estimated time left for the current file’s
active step. Resume checks retained bytes, Copy writes the rest, and Verify
checks the finished file. Each estimate starts at `--:--` until about a
second of progress is available. Longer estimates include hours.

Reads and writes use 32 KiB chunks with up to three retries. Large SD to
cart copies sync at 1 MiB intervals. A separate verification pass compares
the closed and reopened file against the source. A persistent mismatch
can be rewritten after checking that the source is stable. Any repairs
during verification trigger another read-only pass. A move keeps the
source until publication succeeds.

The browser checks spare ECC on the linked N-Card driver. Corrected reads
do not scrub NAND or guarantee clean raw B7 access. A latched bus failure
still stops the transfer. Remount before retrying. Run
`sh tests/copy-retry.sh` for the host regressions.

## Read-only save snapshots

Launch nrioTool directly from the DSi SD with the N-Card inserted, before
booting the cart's menu. Choose **Utility Menu → Saves → Save snapshot (read only)**.
Use **A** to capture the pending save. If the journal is missing, use **X**
to choose a comparison `.SAV` or **A** to capture raw memory alone. A valid
pending record takes precedence over the comparison file.

When the modern FAT map is missing, **A** captures SRAM and tries to copy the legacy `SAV` folder to the same snapshot directory. You can also [back up SRAM directly](docs/recover-a-bricked-cart.md#preserve-save-memory-before-repair) from **Utility Menu → Recovery** without scanning for FAT.

Each run creates a new `sd:/SNAP000`, `SNAP001`, etc. Keep the entire folder.
`REPORT.TXT` describes the capture. `SAVE00.BIN` and `SAVE01.BIN` are copies
of the existing save and 4 Mbit backup when present. `LOW`, `HIGH` and
`SRAM` files preserve the repeated reads. Invalid or unavailable banks
may have no capture. An incomplete run can leave partial files on SD.

`EXPORT.SAV` is a separate 512 KiB candidate. It requires a verified banked
journal, matching overlay and stable memory reads. With one erased bank,
the export combines SRAM with the populated bank. With two populated
banks, the export is an exact disk copy only if both banks together match
the disk and SRAM matches one of them. Verification checks the copied bytes, not game-specific
progress. A raw-only result can still contain newer progress. Do not
replace the cart save based on file size alone. This action never commits
a pending save or restores data to the N-Card.

### Compare captured saves on the DSi

In **Save snapshot (read only)** press **Y** for saved captures. The
reviewer reads the SD directly. **D-pad Left/Right** cycles through `DIA00` to
`DIA99` and `SNAP000` to `SNAP999`. It starts at the highest numbered
SNAP folder. **B** returns without creating a file.

Diamond comparisons use trainer data, general record checksums, counters
and play time. A newer SRAM record can be a normal pending save. When
the existing export already matches, keep it. Other games may show only
a byte match or no supported comparison.

For an eligible Diamond snapshot with a blank disk half, **X** opens a
second review. **A** creates a verified `sd:/RECnnn/COPY.SAV` in a new
folder. **B** cancels. A missing journal leaves ownership unconfirmed.
Keep the original capture and test a duplicate before relying on the copy.
The reviewer does not install saves or change the N-Card.

### Combined checks

On a DSi with SD access and an unlocked N-Card, choose **Utility Menu → Diagnostics → Run checks (read only)**. This checks the menu build, boot file priority, Auto XMenu, stock backups, save journal, restore readiness, bank registration and read errors in one session. It uses a read-only cart mount and saves a new verified report on the SD starting at `sd:/QA000.TXT`.

Use **D-pad Left/Right** to switch between the menu and save summary and the bank and read statistics. Switching pages reuses the same scan. Press **A** or **B** to return. A recognized pending journal shows the save filename, with its full path in the SD report. An unfinished swap, an unrecognized record and a read failure are reported separately.

A pending save can block a restore. Leave the journal and backups in place. The review never starts a restore. Read counters cover this session only and do not represent a full surface scan.


### Pending save during a firmware update

If XuluDisk Manager shows **Finish the pending save**, choose **A — Boot
cart menu**. Wait for saving to finish at the game list. Reboot, reopen
nrioTool and return to **Utility Menu → XuluDisk Manager** to retry.
See [pending saves and read errors](docs/update-and-format.md#if-the-manager-stops-for-a-save).

### Check SRAM retention

Open **Utility Menu → Saves → SRAM battery check** from the DSi SD.
Press **A** to read the active 256 KiB window twice and save two verified
copies to a new `sd:/BATTnnn` folder. These files can contain private save
data. Uniform data and unstable reads cannot establish a baseline.

Power off, remove the cartridge, and record the time. Reinsert it after the interval you want to test. Start nrioTool
directly from SD with the same N-Card. Avoid launching a game or another
menu that restores SRAM. Press **X** here to compare against the highest
numbered folder. The tool cannot identify the physical cart or measure
the time spent powered off. A match covers only this interval. A change
can also mean another program wrote SRAM. Neither action writes the cart.
The check uses the raw save window and does not require a working FAT mount.
On a mismatch it reports the number of changed bytes and bits and the first
changed offset. If all current bytes are identical, the result calls this
out separately. Keep a verified baseline for an overnight or multi-day
recheck. A pass does not measure battery voltage or predict remaining life.

### Review a region install offline

Run `python3 tools/region_report.py /path/to/region-004` with the original
`SESSION.TXT` and `blocks.bin` together. It checks the record sizes, NAND
ID, addresses and checksums against the session. Keep the original folder
intact. A valid pre-write backup tells you nothing about bytes read back
after programming.

For a managed six-allocation uDisk session, add
`--previous-udisk /path/to/previous/XuluDisk.nds` to compare with a
trusted copy of the firmware that was on the cart **before** the update.
For an upgrade from v0.6.2 to v0.6.3, supply v0.6.2. The tool checks the
secondary map, reconstructs the payload in memory by physical address,
and compares all 768 KiB including the erased tail. It reports the first
mismatch without extracting or writing an image. Use the basic check
alone for custom layouts or when the previous file is unavailable.

If the manager preserved the entire table and backed up only firmware
blocks, use `--previous-payload /path/to/previous/XuluDisk.nds`. This
mode checks all six allocations, rejects extra or missing blocks and
explicitly reports that the backup contains no map evidence.

The report counts completed block checks in backup order. For uDisk
updates, even 4/4 or 7/7 can be followed by an interruption before the
final boot-route and payload checks. Look for the separate final result.
A missing result leaves the outcome uncertain. Keep the entire session
directory and avoid retrying a write based on this report alone.

The local XuluDisk recovery suite runs the writer against simulated NAND.
It exits a child process immediately after erase, partway through programming
a page, or just before final verification. The parent checks the original
backup including spare bytes and runs the offline report. This tests
process interruption with host filesystems. Real power loss can also
affect the SD controller, pending writes and physical NAND.

### Export a library report

In **Utility Menu → Diagnostics → Run checks (read only)**, press **X**
on page 1. The scan checks retail DS and DS-enhanced .nds headers in
the N-Card filesystem. A fresh **B** press cancels without exporting.
If a scan stops on an error, note the reason and error code on the upper
screen. When the SD is writable, a separate `LIBnnn.ERR` records the
incomplete rows, failed step and read counters. An error code of zero
means no filesystem error number was available. Use only the new
`sd:/LIBnnn.CSV` identified by **Report verified**. An interrupted SD
write may leave a partial file. Older reports are kept.

Each row lists the game code, revision, unit code, header CRC16, first
valid cart database selector (or a dash) and presence of an empty .4MB
override. The report omits filenames, bank addresses and save contents.
Game codes can still identify games. Each header read requests at most one
512-byte sector. If the read is short or returns EIO, the scanner reopens
the file once while the cart is still responsive. A second failure marks
the report incomplete and scanning continues with other files. The lower
screen shows the first unreadable filename. The ERR report includes its
cluster number and the counts of recovered and unreadable files.

A bus fault, uncorrectable sector, unsafe directory traversal, more than
512 matching files or more than 16 nested directories stops the scan.
Invalid headers and homebrew are skipped. Nothing is launched or installed.

## Check the development builds together

From the nrioTool root with devkitARM and the test dependencies installed,
run `python3 tools/verify-stack.py ../XuluMenu --emulator ../Melon-DS-N-card-DEV-EMU --build`.
This checks the shared driver and formatter, builds local DS binaries,
compares the embedded files and runs disposable tests. It never publishes
files or opens a physical reader. Omit `--emulator` for the DS projects alone.

The default **development** selection checks the marker and checksum in
`../XuluMenu/XuluDisk.nds`. For the reviewed **historical** image, add
`--firmware historical` to the verification command. With `--build` it
runs `make release-firmware` and bundles `data/release/XuluDisk.nds`.
The historical image must match the pinned SHA-256. Use the same
`--firmware` selection with `tools/package-xulu.py`. Both tools compare
the embedded firmware byte for byte against the selected file.

Use `--sources-only` for a quick comparison. If the formatter changed,
run `python3 tools/sync-disk-format.py ../nrioTool` from XuluMenu first.
Add `--sync` to the verification command to update the listed common sources
in nrioTool and the emulator from XuluMenu. It refuses to overwrite local
edits. Review the diff before committing. Platform-specific loader files
remain separate.
