# Update, format, and set up a cart

[Back to the nrioTool README](../README.md)

Start with [Check Cart](diagnose-and-back-up.md). Back up block 0 and copy
any files you want to keep to separate storage. Hidden uDisk or XuluMenu
firmware and the `xmenu.dat` menu file are different things. If the
firmware works and only the files are missing, skip the firmware install.

Before installing, check **Utility Menu → XuluMenu status**. Preserve
unrelated launchers before moving them. If progress is missing, follow
the [save snapshot guide](../XuluMenu/docs/save-recovery.md) first.

For XuluMenu, choose **Utility Menu → Install XuluMenu (file)** in DSi
mode. It updates `xmenu.dat` and keeps the stock resources in
`DSYSTEM/XMENU.BAK`. Leave working uDisk firmware in place.

## Update or repair hidden firmware

Open **Utility Menu → Advanced NAND tools → uDisk setup**.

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
exact 512-byte backup from the same cart, use **Utility Menu → DLDI Menu →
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
2. Open **uDisk setup**. Choose **Quick Format N-Card** to rebuild FAT and skip known bad blocks or blocks it cannot erase. Choose **Full Format N-Card** if you also want to write-test usable data blocks and record new failures. Full Format takes longer. For diagnosis without erasing files, run the [read-only NAND health scan](diagnose-and-back-up.md#check-nand-health) instead.
3. Read the prompt. Hold **L + R** and press **A** only if you’re ready to erase the files, and leave the console powered until it finishes. If it refuses the layout, keep the Check Cart report. Do not treat format refusal as proof that the cart cannot mount.
4. Run **Set up stock XMenu** after formatting, then boot the cart normally. If setup or boot fails, save a fresh Check Cart report and `nrioFiles/UDISK-FORMAT.TXT` if present.

Quick Format has been tested on physical carts. Full Format has host
regression coverage and still needs hardware verification.

### Experimental 32 KiB format

**Format 32 KiB (experimental)** is a separate Quick Format option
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
