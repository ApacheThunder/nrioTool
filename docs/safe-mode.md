# Patch, replace, or bypass safe mode

[Back to the nrioTool README](../README.md)

Start with [Check Cart and a block-0 backup](diagnose-and-back-up.md). A
typical layout uses the primary boot table at `0x8000` for safe mode and
the secondary table at `0x40000` for uDisk or XuluMenu. A customized cart
may point straight at that firmware instead. Check what the tables
actually load before picking a repair.

## Fix a stock safe-mode ROM for DSi

A white screen during startup can happen when the stock safe-mode loader
tries to load ARM7 code directly into private RAM. **Patch safe mode for
DSi** stages that code in shared RAM so ARM7 can copy it into place. It
preserves the cart’s own handoff and ARM9 code. Installing uDisk 1.45
alone does not apply this patch. A white screen can also have other causes.

1. If the cart white-screens only when launched by another homebrew app, try launching the cart directly from the DSi System Menu first. These are different boot paths.
2. In Check Cart, look at **Boot tables**. If the primary shows **Stock safe mode**, choose **Utility Menu → Recovery → Advanced NAND tools → Patch safe mode for DSi**. The tool can prepare the patch from the cart’s own recognized ROM. You don’t need to supply a file.
3. If you supply an optional `nrioFiles/safe-mode.nds`, it must match the live ROM outside the header and ARM7 sectors and carry a recognized relocation patch. The targeted patch requires the header and ARM7 sector to be in block 0.
4. After the backup and preflight, hold **L + R** and press **A**. Wait for verification, then test direct boot from the DSi System Menu.

**Patched safe mode** means the tool recognizes the ARM7 patch, not that
the rest of the boot works. If it still white-screens, check the secondary
firmware and menu files before applying the same patch again.

## Replace or reinstall safe mode

1. Keep a verified **Dump block 0** backup on separate storage. Also use **Dump Cart Data → Dump Safe Mode SRL** if the current ROM is readable. For the bundled universal image, leave `nrioFiles/safe-replacement.nds` absent. To use a specific compatible ROM, place it there. An unreadable or invalid override stops installation.
2. Select **Advanced NAND tools → Install/replace safe-mode ROM**. The tool uses the ROM on the cart as its reference where one is present. A stale `safe-original.nds` on the SD is not required and does not decide what matches the cart.
3. Review the plan before confirming with **L + R + A**. On a direct-boot cart, the tool can install missing safe mode if it can verify a suitable area and boot route. **Secondary firmware is kept** means the existing secondary route is retained. If it warns that there is no secondary route, normal boot may not work until you set up uDisk. Cancel if you don’t have a plan for that.
4. Wait for the verification screen, rerun Check Cart, then test normal boot through to uDisk or XuluMenu.

**Uses six mapped chunks** means the replacement extends into a 16 KiB chunk already mapped after the installed ROM. nrioTool checks the extra bytes and both boot routes before writing. Cancel if your existing safe mode already boots correctly. On the 8 Gbit FPGA DS-Linker, restoring the cart’s own patched block 0 worked on hardware. The universal replacement on this layout has only been tested in emulation.

### Header checksum after an ARM7 patch

The compact header CRC covers bytes `0x000–0x15D`. It includes the banner
offset and excludes the banner artwork. If a known ARM7 relocation keeps
the old checksum, nrioTool verifies the relocation stub and handoff, then
reconstructs the three original ARM7 fields in memory. Only if the
original header matches the stored CRC does it recalculate the two CRC
bytes for installation. It checks the resulting ROM layout and records
the correction in `ADVANCED.TXT`. The SD file stays unchanged. An
unexplained mismatch still stops replacement.

Apache Thunder reported a successful safe-mode replacement on his
8 Gbit Sunny Flash using the updated installer. The supplied ROM had
a valid custom banner and a stale header CRC after ARM7 relocation.
This result covers that cart and replacement combination.

For the host replay, set `NRIO_SUNNY_REPLACEMENT` to the external
replacement file alongside the Sunny Flash capture variables. Keep the
normal reference ROM as the first argument to the test script. This keeps
the replacement separate from the simulated installed firmware.

A successful write does not make a newer ROM compatible with older
hardware. Apache Thunder verified reinstalling safe mode and booting
through to uDisk/XuluMenu on an FPGA DS Linker with the ROM that matched
that cart. A newer DS Linker ROM could show a safe-mode screen on the
FPGA cart and still fail to start uDisk.

## Convert a direct-boot cart

**Preview cart conversion** runs the same read-only checks and shows the
planned physical ranges. It saves `nrioFiles/CONVERSION-PREVIEW.TXT` on
independent storage. It does not write to NAND.

For a recognized direct-boot game at `0x40000`, launch this build of
`nrioTool.nds` from the DSi SD root. Back up the game and SRAM before
conversion. A full NAND dump is optional.

1. In **Check Cart**, press **A** when offered **Review cart conversion**.
   Review the read-only preview. Check that it says **Source: universal safe mode**.
2. Press **A** to review installation. nrioTool rechecks the cart and
   backs up the affected blocks. Hold **L + R** and press **A** only if
   the plan looks right. Keep power connected until verification finishes.
3. Press **A** for setup. Keep an existing filesystem. If there is no map
   and the scan is clean, you can choose **Review Quick Format**.
   Pick the recommended 64 KiB layout unless testing an alternative. Formatting erases cart files. Choose **XuluMenu and restore files**
   to install the menu and open the file browser.

New direct-boot conversions use one **universal safe-mode image** with the DSi relocation and a wait loop that accepts either
`1918027E` or `1118027E`. The cart must still have three matching, recognized
ARM7 boot records. Check Cart shows **Universal ARM7 (11 and 19)** under
**Boot tables** after conversion. The original records remain visible under
**Boot spare check**.

A 16 Gbit DS-Linker with XuluDisk cold-booted into XuluMenu on a DSi after
**Install/replace safe mode**. Two EeviCart reads matched the published
83,456-byte image. All 163 sectors matched through the startup map as well.
This DS-Linker used the `1918027E` route.

An ExpressCard owner also reported that universal safe mode worked on
their cart. The ARM7 boot signal for that unit is unconfirmed.

The `1118027E` route has passed emulator tests. Physical confirmation of
that route, USB recovery and single-game cart conversion is still pending.
Version 2.3 does not recognize this image.

Keep working safe mode in place. The DS-Linker test preserved the original
spare records, including a pre-existing difference on page 5. A successful
boot does not establish that other conflicting records are safe to convert.
After testing, remove the override from the SD to use the bundled image for
future conversions.

**Advanced override:** An existing `nrioFiles/safe-replacement.nds` takes
priority. It must match the cart and already be patched for DSi when
running in DSi mode. Invalid replacements stop conversion. Move the file
out of that folder to use the bundled image. Release 2.3 still requires
the external file. In current builds, **Install/replace safe mode** also uses the bundled image when no override exists. Look for **Install universal safe mode** on the confirmation screen. This action preserves the spare records. For an existing mapped safe ROM, two complete matching copies and the live program can corroborate a single incorrect signal bit in the third copy. New conversions still require three matching records.

### What conversion changes

nrioTool checks that the safe-mode ARM7 handoff matches the cart's boot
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

### Compact safe-mode ROMs, including Sunny Flash

Use **Utility Menu → Recovery → Advanced NAND tools → Install/replace safe mode**.
Put a compatible compact ROM at `nrioFiles/safe-replacement.nds` on independent
storage. **B** cancels at the write prompt. Keep the backup even after a
successful verification.

The tool checks the live maps without requiring a brand, a particular ARM7
stub or stock uDisk. All active primary chunks must be unique and within
`0x20000–0x3FFFF`. The secondary firmware must have a readable compact
header and a separate map. The replacement must fit the existing primary
chunks and cannot overwrite unrelated padding. The installer rechecks
the maps and secondary header after confirmation. It preserves their bytes.

On the archived Sunny Flash the primary uses six 16 KiB chunks (96 KiB).
The safe ROM shares the first erase block with the primary map. An interruption
during that write can leave the cart unable to boot. Verification tests
the stored bytes only. A ROM for another revision may fail to start uDisk.
Keep power connected. Do not restore stock uDisk just to change safe mode.

Host tests cover the captured primary with stock uDisk and XuluDisk 0.5.1,
plus a simulated 64-page cart with a different ID and reordered primary
chunks. They do not establish compatibility with every ROM or physical cart.

For an independent firmware check use **Utility Menu → XuluDisk Manager →
Review / verify (read only)**. See [Sunny Flash recovery](update-and-format.md#interrupted-sunny-flash-installation-experimental)
for the recognized interrupted installation. This operation preserves both
maps and the existing safe-mode program.

For host replay, set `NRIO_SUNNY_MAIN` to the locally extracted main-area
dump when running `tests/xuludisk-recovery.sh`. Set `NRIO_SUNNY_CAPTURE`
to a directory containing `nrio_data.bin`, `block0-000.zip` and the original
`blocks.bin` to exercise the interrupted installation. No cart dump is distributed.
