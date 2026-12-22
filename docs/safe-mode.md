# Patch, replace, or bypass safe mode

[Back to the nrioTool README](../README.md)

Start with [Check Cart and a block-0 backup](diagnose-and-back-up.md). A
typical layout uses the primary boot table at `0x8000` for safe mode and
the secondary table at `0x40000` for uDisk or XuluMenu. A customized cart
may point straight at that firmware instead. Check what the tables
actually load before picking a repair.

## Fix a stock safe-mode ROM for DSi

1. If the cart white-screens only when launched by another homebrew app, try launching the cart directly from the DSi System Menu first. These are different boot paths.
2. In Check Cart, look at **Boot tables**. If the primary shows **Stock safe mode**, choose **Utility Menu → Recovery → Advanced NAND tools → Patch safe mode for DSi**. The tool can prepare the patch from the cart’s own recognized ROM. You don’t need to supply a file.
3. If you supply an optional `nrioFiles/safe-mode.nds`, it must match the live ROM outside the header and ARM7 sectors and carry a recognized relocation patch. The targeted patch requires the header and ARM7 sector to be in block 0.
4. After the backup and preflight, hold **L + R** and press **A**. Wait for verification, then test direct boot from the DSi System Menu.

**Patched safe mode** means the tool recognizes the ARM7 patch, not that
the rest of the boot works. If it still white-screens, check the secondary
firmware and menu files before applying the same patch again.

## Replace or reinstall safe mode

1. Prefer a ROM known to work on this exact cart revision. Use **Dump Cart Data → Dump Safe Mode SRL** to keep a copy if the current ROM is readable. Put the intended replacement at `nrioFiles/safe-replacement.nds` on independent storage.
2. Select **Advanced NAND tools → Install/replace safe-mode ROM**. The tool uses the ROM on the cart as its reference where one is present. A stale `safe-original.nds` on the SD is not required and does not decide what matches the cart.
3. Review the plan before confirming with **L + R + A**. On a direct-boot cart, the tool can install missing safe mode if it can verify a suitable area and boot route. **Secondary firmware is kept** means the existing secondary route is retained. If it warns that there is no secondary route, normal boot may not work until you set up uDisk. Cancel if you don’t have a plan for that.
4. Wait for the verification screen, rerun Check Cart, then test normal boot through to uDisk or XuluMenu.

A successful write does not make a newer ROM compatible with older
hardware. Apache Thunder verified reinstalling safe mode and booting
through to uDisk/XuluMenu on an FPGA DS Linker with the ROM that matched
that cart. A newer DS Linker ROM could show a safe-mode screen on the
FPGA cart and still fail to start uDisk.

## Convert a direct-boot cart

**Preview cart conversion** runs the same read-only checks and shows the
planned physical ranges. It saves `nrioFiles/CONVERSION-PREVIEW.TXT` on
independent storage. It does not write to NAND.

Use **Advanced NAND tools → Convert direct-boot cart** for a recognized
N-Card layout whose primary table boots a ROM at `0x40000`. Put a
revision-compatible compact `safe-replacement.nds` in `nrioFiles/` on DSi
SD or writable Slot-2 storage. Use a patched safe-mode ROM on DSi. A stale
header CRC is fixed in the staged copy without altering your file.

The tool checks that the safe-mode ARM7 handoff matches the cart's boot
spare records. It builds a fresh primary table at `0x8000` for the new
safe-mode ROM at `0x20000` and a secondary table at `0x40000` for bundled
stock uDisk 1.45 at `0x80000`. Both tables use the stock 64 KiB layout
and dummy-entry pattern. The safe-mode map covers one full 128 KiB
allocation, so the first unused row starts with `0xFFFFFFFF`. No donor
tables are needed. It backs up
every affected erase block before asking you to hold **L + R** and
press **A**. It writes and verifies the firmware before publishing
the new primary table. Unmapped main data in the secondary-table write
range (`0x40000–0x5FFFF`) and the stock uDisk write range
(`0x80000–0x13FFFF`) is reported before confirmation and replaced only
if you proceed. Unexpected spare data and occupied safe-mode space still
stop the conversion.

This replaces the old direct-boot ROM route and can overwrite parts of its
ROM. It does not format the filesystem. Power loss before completion can
still interrupt the conversion, so keep the backup on independent storage.
After verifying normal boot, choose **Utility Menu → XuluMenu → Install XuluMenu (file)**
to install the file menu while keeping the working firmware.

Apache Thunder reported four successful direct-boot bootleg conversions.
On the Layton cart, safe mode and stock uDisk both booted without a
padding repair. The Pokémon cart needed a separate repair before
conversion. Its post-conversion dump has eight primary entries and 48
secondary entries, both unused table tails match the stock pattern, and
uDisk 1.45 matches the bundled payload byte for byte. These are results
for the carts tested, not a compatibility guarantee for every clone.

## Undo a saved conversion

**Advanced NAND tools → Restore saved conversion** lists new conversion
sessions that have both the original `blocks.bin` and an undo manifest.
Keep these together in their original `nrioFiles/region-NNN/` directory.
Review the selected session, then hold **L + R** and press **A** to
restore the original boot-region blocks. The primary table is restored
last. This does not restore files deleted by a later format.

nrioTool checks the NAND ID and geometry, confirms every saved block's
CRC, and verifies that the live blocks match their recorded before or
after state. Unchanged blocks are skipped. A completed block from an
interrupted conversion can be restored, but a partially programmed
block with unknown contents causes the tool to stop before writing.
Older backups without `undo.bin` cannot use this option. Keep the
original backup even after a successful undo. The new undo option has
passed offline replay and still needs a hardware test.

## Bypass safe mode or undo a bypass

**Advanced NAND tools → Bypass safe mode** redirects boot to a verified
existing stock uDisk 1.45 or hidden XuluMenu layout. It does not erase the
safe-mode ROM and does not install or repair uDisk. Back up block 0
before bypassing. To undo it, use a matching pre-bypass block-0 backup
if it still describes the cart’s layout, or reinstall the compatible
safe-mode ROM on a supported layout. [Block-0 restore instructions](recover-a-bricked-cart.md#restore-block-0-from-a-backup)

## Repair unstable boot padding

If preflight reports that the main bytes of page `0xF` changed between reads, try
**Advanced NAND tools → Repair boot padding** before retrying the original
operation. This works on the recognized DSGBA layout with a readable
direct-boot or safe-mode route. It checks that the target spare bytes
are blank on repeated reads, verifies the rest of block 0 against the
original snapshot again after confirmation, and
requires a verified backup on SD or Slot-2 storage before confirming.

This erases and rewrites physical block 0, leaving only the main bytes at
`0x7800–0x7FFF` erased. It does not clear the rest of the padding region
or change the banner, boot tables, or spare bytes. All pages must pass
readback, including the erased page. Use the regular recovery options if
another page is unstable or the layout is not recognized.

## If the write check stops

- **Safe area contains other data** means the tool could not verify a usable layout for the requested ROM. Don’t force it or intentionally brick the cart. Keep the report, exact message, and backup.
- A narrow page-`0xE` exception may be offered during replacement if the spare data and main-page pattern match otherwise erased padding with a few cleared bits. It is not a general “ignore read errors” option. The backup retains the original read. Use **B** if you’re unsure. Accepting the exception still requires the normal write confirmation.
- During that Pokémon cart's first conversion attempt, a readback
  mismatch at page `0xF` (`0x7800`) stopped the read-only check. Apache
  separately restored the padding and reported successful boot after
  conversion. The later main dump reads all `FF` from
  `0x3000–0x7FFF`. This is a hardware finding for that layout, not a
  general rule that this range can be erased on every cart.
- Replacement diagnostics go to `nrioFiles/ADVANCED.TXT`. Staged writes keep `region-NNN/blocks.bin` and `region-NNN/SESSION.TXT` with the original main and spare bytes. Keep those if verification fails. The region extractor can verify the snapshot and export its individual blocks. [Region extractor](https://github.com/nextcode4u/DLDI-REA-Decomp/blob/main/n-card/nrioTool/unpack_region.py)

### Sunny Flash boot review

On the captured 8 Gbit Sunny Flash, the primary ROM has a full ARM7
program and the secondary map continues past the six uDisk allocations.
The standard DSi safe-mode patch and managed map checks do not apply.

Use **Utility Menu → XuluDisk Manager → Review / verify (read only)**.
The diagnostic fallback compares the primary map sector, padded safe ROM and secondary
map with the capture, then checks each 128 KiB allocation against stock
uDisk 1.45. Each sector is read twice. A difference identifies the start
of an allocation, not a failing page. Even 6/6 does not verify spare bytes
or establish that the cart boots. Keep the original backup after a failed
write. Safe-mode replacement remains blocked. For the single recognized
interrupted uDisk image see [Sunny Flash recovery](update-and-format.md#interrupted-sunny-flash-installation-experimental).
That path retains the existing safe-mode program and both maps.

For host replay, set `NRIO_SUNNY_MAIN` to the locally extracted main-area
dump when running `tests/xuludisk-recovery.sh`. Set `NRIO_SUNNY_CAPTURE`
to a directory containing `nrio_data.bin`, `block0-000.zip` and the original
`blocks.bin` to exercise the interrupted installation. No cart dump is distributed.
