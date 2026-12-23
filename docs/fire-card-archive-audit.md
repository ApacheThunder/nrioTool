# Fire Card archive audit

The audit covers the [final archived tree](https://github.com/m4x10187/fire-card-archive/tree/fefbab9379cea9f12159efa934173d63e7647324).
It inventoried and hashed all 125 tracked files across eight cart families,
listed members of 75 packages, then extracted and fingerprinted relevant
firmware and NAND samples. The firmware pass extracted 89 occurrences of
58 unique candidate binaries. Desktop tools were not executed. This is
an archive inventory and targeted firmware analysis, not a decompilation
of every utility or proof of hardware compatibility.

| Family | Finding |
| --- | --- |
| DS Fire Link | The 1.22c package has two distinct early uDisk wrappers. The 4 Gbit capture's unusually large safe-mode header has a stale CRC16 and advertises 8.5 MiB. Its archived stage2 file actually ends at `0xCEC40` and includes an exact copy of the separate uDisk image from relative `0x60000` through that end. Those are **file offsets**, not separately verified physical NAND mappings. The 8 and 16 Gbit physical captures still reproduce the known distinct secondary-map fingerprints. |
| DS Linker | The 1.39 packages paired with XMenu 2.39 and 2.42 carry byte-identical `udisk.nds`. The distinct 1.39 runtime shares its first sector with 1.40/1.41 and needs a second fingerprint. |
| ExpressCard | `udisk.nds` holds an early wrapper and its embedded ROM at `0x8000`. The separate `udisk2.nds` is byte-for-byte that embedded range. The original disk image is logical FAT, not raw boot NAND. |
| N-Card | The 1.42 archive has a distinct runtime sample. Recovery `update.nds` and packaged 1.45 are different artifacts. The v24 and v25 packages have byte-identical `udisk.nds`. |
| NeoFlash MK5 and MK5 DX | The 1.22f package has two wrapper fingerprints for its 8G and 16G variants. The two board dumps have different safe-mode ARM9 programs despite the same header. MK5 DX's archived uDisk is byte-identical to the Fire Link 16 Gbit archived uDisk. This does not establish matching boot maps or compatible writes. |
| Ultra FlashPass EX | The 1.23A bundle also contains a nested FAT source archive. Both DSFlash2 downloads are RAR4 containers, even the one named .zip. Normalizing just their optional extended-time metadata in scratch copies let bsdtar extract all 11 members with intact data CRCs. The 0.2Z executable, save database and EnumDll match Apache’s `dsgb.zip` byte-for-byte. The 0.3Z executable matches the one used in the earlier NOR writer replay. |
| Ultra N-Card | The archived 1.23o Windows updater supplies `NAND_ENG_123o.nds`. Its header and logical `0x8000` sector fingerprints both match the existing Fire Link 1.23o entry. That supports a shared diagnostic label, not a new board or write profile. |
| Single-game bootlegs | Layton's raw dump routes the primary table to `0x40000`, where this release has the documented repeated `<<GAME>>` placeholder in place of the retail ROM. This reproduces the existing direct-boot marker check. Brain Age supplies a raw main capture and a separate logical FAT sector. Neither is a verified block-0 spare source. |

## What the source releases establish

- MK5, DS Linker and Ultra FlashPass EX all contain early NRIO FAT/DLDI
  sources. The Linker and UFPEX C entry points match byte-for-byte. The
  MK5 and Linker packages even contain byte-identical `nrio.dldi` and
  `nrio.elf` files despite their source differences. Use the embedded
  binaries as separate evidence, not as proof that each was built from the
  adjacent source.
- The MK5 source reads a logical map at B7 address `0x02000000`, with one
  little-endian pointer per 16 KiB. It adds the within-chunk offset, then
  reads the physical data via D2 in 2 KiB pages. The distributed sources
  here stub out writes. They explain an older read path, not the later
  writable driver, NAND ECC generation, or factory provisioning.
- The early 4 Gbit Fire Link safe mode exposes `6666:5679` in one device
  descriptor at file offset `0x12710`. The sampled ExpressCard, 8/16 Gbit
  Fire Link, and MK5/MK5 DX builds have two descriptors at `0x137E8` and
  `0x137FA`. These are descriptor starts, not PID offsets. The old USB
  writer still has a different endpoint layout and protocol.

## What nrioTool uses

Check Cart and SRL dumping now recognize the six new uDisk fingerprints.
Check Cart labels six archived safe-mode ARM9 matches, including a
diagnostic-only match for the exact old 4 Gbit Fire Link header. The match
identifies firmware bytes, not the board. Those diagnostic labels do not authorize a write. The FAT images
provide logical sectors, not the raw spare records needed for a reliable
donorless block-0 restore.

Run `tests/archived-firmware.sh /path/to/fire-card-archive` with a C compiler
and bsdtar. The test puts the original firmware in deliberately non-contiguous
mock NAND maps, checks both table positions, checks damage rejection, and
verifies the new archive entries contain no write-eligible image hashes.


## Identity follow-up

- The exact same safe-mode ARM9 checksum, `DCA3E6FC`, occurs in the
  archived 4 Gbit Fire Link and Apache Thunder's patched FPGA DS Linker
  sample. The match is now labeled for both. Their surrounding ROM
  headers are not interchangeable. The increased-limit safe-mode
  sample has a distinct ARM9 checksum of `C31CB9F8`.
- The normal setup word `10830000` occurs with both erase geometries in
  Apache's captures. The Layton archive has setup word `10430000` and
  raw prefix pair `6B 20` with trailer `4F`. Its different save pair
  from Brain Age, despite the same nominal capacity, is another reason
  not to use these bytes as a geometry fallback.
- The ExpressCard file named `nrio_data.bin` starts with a compact
  safe-mode header. From file offset `0x80000`, all 35 complete
  128 KiB chunks are byte-identical. The DS Linker `nrio_test.bin`
  begins with erased bytes and repeats early headers throughout, not
  just near the start. Treat both as captures of an uncertain read
  view, not as evidence that those physical NAND ranges should be
  rewritten or that the sampling stride matches an erase block.

## Compatibility follow-up

The 0.5.1 manager preserves inactive table bytes on supported alternative
maps. The exact Fire Link 16 Gbit padding variant is eligible only with a
verified primary path, supported geometry and a complete backup. Host
replays combine archived secondary data with a separate known primary
fixture. They do not prove a physical boot on either Fire Link.

Set `NRIO_ARCHIVE` to the extracted archive root for `tests/file-menu.sh`
and `tests/xuludisk-recovery.sh`. The former checks four archived menus
through install, backup conflict, damage, restore and rollback. The latter
exercises 24 layout cases per console mode. These cover short revision
2 and 3 maps, extended revision 1 maps, changed inactive bytes, broken
active entries and changes after confirmation. With the Sunny Flash
fixtures, the suite also installs XuluDisk and returns to stock using
a simulated unknown ID, 64-page geometry and reordered primary chunks.
Those tests supply geometry explicitly. They cannot validate detection
of a new NAND chip on hardware.

The 8 Gbit Fire Link image differs from the verified stock 1.45 payload
at relative offsets `0x4AA9D` and `0x580F2`. Both fall inside the ARM9
section. The manager accepts the map structure and leaves this unidentified
executable read-only. The 16 Gbit capture differs in padding at `0xBFFFC`.

The MK5 GIGA and ExpressCard
short FAT16 layout is accepted by both chain readers only within the
addressable cluster range and only with agreeing mirrored FAT sectors.
