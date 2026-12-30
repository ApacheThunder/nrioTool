# nrioTool

*A tool for dumping hidden SRL ROM sections from N-Card and its clones.*

Inspect the cart, back up your saves, install XuluMenu, or recover a cart that boots to a white screen. Runs on Nintendo DS, DS Lite and DSi.

[Download the latest nrioTool release](https://github.com/ApacheThunder/nrioTool/releases/latest) — choose **nrioTool.zip**. See the [full manual](MANUAL.md) for the current source build.

## List of Known Carts

<p align="center">
  <img src="carts.jpg" alt="NinjaPass Junior 512M, DS Fire Link, Sunny Flash, F-Card, ExpressCard, DS-Linker and N-Card">
</p>

Tested carts include **DS Fire Link** and **DS-Linker** (8 and 16 Gbit), and **ExpressCard** (16 Gbit). Other known clones include F-Card and NeoFlash MK5. Available write operations depend on the cart and its boot layout.

## Usage

- **DSi** — Copy `nrioTool.nds` and the `nrioFiles` folder to the SD card root. Keep any existing backups. Launch with SD access, for example from Unlaunch.
- **DS or DS Lite** — Run `nrioTool.nds` from a homebrew launcher. Use separate writable Slot-2 DLDI storage for advanced recovery or formatting.

Press **↑ / ↓** to select, **A** to open and **B** to go back. On the touchscreen, tap once to select and again to open.

**On DSi, start with Check Cart → A Next.** [Guided Setup](docs/update-and-format.md#guided-setup) offers backups first, then the steps your cart needs. For an unfamiliar N-Card, choose [Manual setup / recovery](docs/update-and-format.md#manual-setup-and-recovery) after backing up. Press **B** to leave the report. Hold **L** during startup for recovery if the cart prevents normal startup.

## Features

| Menu | What you can do |
| --- | --- |
| **Dump Cart Data** | [Dump the main, safe-mode, bootleg or uDisk SRL](MANUAL.md#dump-srls), export the banner or capture raw NAND. |
| **File Browser** | Browse volumes, copy folders and [resume interrupted copies](MANUAL.md#retrying-interrupted-browser-copies). |
| **Saves** | Take [read-only snapshots](#read-only-save-snapshots), check SRAM retention and [inspect 4 Mbit save banks](docs/save-banks.md). |
| **Diagnostics** | [Check the filesystem](docs/filesystem-check.md), [check NAND health](docs/diagnose-and-back-up.md), review the boot layout and export a [library report](docs/library-checks.md). |
| **Recovery** | [Convert a direct-boot cart](docs/safe-mode.md#convert-a-direct-boot-cart), [export a recovery bundle](docs/diagnose-and-back-up.md#export-a-recovery-bundle) or [restore an unbootable cart](docs/recover-a-bricked-cart.md). |

### Install XuluMenu and XuluDisk

**Both use the uDisk 1.45 filesystem layout.** On a compatible cart, **Install XuluMenu** updates `xmenu.dat` and backs up stock XMenu. XuluDisk is optional.

**Older cart?** [Back up files and saves to SD](docs/diagnose-and-back-up.md#back-up-older-n-cards) and check the copies. Guided Setup can offer stock **uDisk 1.45** or **XuluDisk**, depending on the layout. If legacy FAT remains, format after the upgrade, install XuluMenu, then restore your files. **Formatting erases cart files and saves.**

### Read-only save snapshots

If progress is missing, launch nrioTool from DSi SD before booting the cart menu again. Choose **Utility Menu → Saves → Save snapshot (read only)**. [Snapshot and comparison instructions](MANUAL.md#read-only-save-snapshots)

### Mount the N-Card over USB

With a supported Slot-2 writer connected, hold **X** at startup or choose **Mount USB drive** in the Utility Menu. Cancel any computer format or repair prompts and eject before disconnecting. [USB setup](MANUAL.md#mount-the-n-card-over-usb)

## Build

Run `make` with devkitARM, legacy libnds and libfat, nds-zlib and Python 3. See [build instructions](MANUAL.md#build) and [bundling XuluDisk](MANUAL.md#standalone-xuludisk-manager-build).

## Credits

- **Apache Thunder** for nrioTool and N-Card hardware testing.
- **lifehackerhansol** for improvements to file read logic.
- **SylverReZ** for troubleshooting bugs.

[Developer note](MANUAL.md#developer-note) · [Font license](XuluMenu/assets/fonts/OFL.txt) · [USB notices](USB-MOUNT-LICENSES.txt) · [License](LICENSE)
