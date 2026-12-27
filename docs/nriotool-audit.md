# nrioTool interface and compatibility audit

## Installation and boot

The normal DSi setup path is **Check Cart → Install XuluMenu → Install XuluDisk**.
An existing, working installation does not need a firmware rewrite to use
the newer SD tool. Check Cart compares the installed menu with the embedded
manifest. “XuluMenu matches this build” means the size and CRC match.
A valid header alone cannot establish a version or a successful boot.

| Area | Finding | Current behavior |
| --- | --- | --- |
| Startup | A dormant probe printed register values and waited for a key. | Removed the probe display and unused header copies. Initialization failures point to Check Cart. |
| Cart menu | Numbered autoruns prevented even a direct XuluMenu launch. | Direct launch reads the verified cart file into RAM. Stock XMenu still checks autoruns because stock uDisk can run them instead. |
| FAT16 | The stock map comparison relied on one exact ExpressCard and MK5 volume size. | nrioTool accepts two mirrored FAT16 tables rounded down by less than one sector. It checks each used sector against its mirror and limits links to addressable clusters. |
| Backup | The old image command estimated sector count from mounted filesystem blocks, added 16 sectors and ignored write errors. | Dump FAT image uses the read-only driver capacity. It checks free space and each write, closes the partial file, checks its size and compares the full SD readback CRC32 against the source stream before publication. |
| Controls | FAT image mode forced a reboot before other sector operations. | The cart driver closes on return. B backs out of the menu normally. |
| Tools | A dead save-tester launcher, an interrupt-driven console progress display and duplicate startup probes remained. | Removed those paths. SRAM battery check remains under Saves. Update conversion, image backup, SRL dumps, tool extraction and common errors use the shared panels. |

## What still stops an operation

- Check Cart retains raw addresses, CRCs and probe results on diagnostic pages
  and in the support report. These help distinguish changed data from a failed read.
- Unknown chip geometry, unstable reads, overlapping mappings and conflicting
  save ownership still stop affected writes. The diagnostics can identify
  more layouts than the firmware installer can safely change.
- A known intact runtime and compatible live map are required for a managed
  firmware update. An incomplete runtime needs a verified recovery route.
  See [supported layouts](update-and-format.md#unfamiliar-carts-and-boot-tables).
- The broader FAT16 rule applies to nrioTool's read-only chain check.
  It changes neither the on-cart filesystem nor the bundled XuluMenu or
  XuluDisk binaries. The separate game launcher has its own chain reader.

## Verification

The linked ARM9 replay in `tests/fat-image-replay.py` covers complete output,
a short last chunk, cancellation, removal, insufficient space, existing
files, read and write failure, close failure, incorrect size and rename
failure. It uses a simulated SD and cart. It cannot verify physical SD
throughput or actual cart behavior.

To check the backup path on a DSi, use **Utility Menu → More tools →
DLDI Menu → Dump FAT image** with room for the entire logical volume.
Press B during progress and confirm that no completed file appears.
A successful run should produce `sd:/nrioFiles/nrio_fatimage_dump.bin`
with exactly the displayed sector count times 512 bytes. Keep previous
backups elsewhere before starting. No firmware installation is needed.

## Follow-up on interrupted operations

- Quick NAND samples previously opened the final filename for writing
  before any sectors were copied. Quick, full and map dumps now choose
  an unused pair of filenames, create the partial exclusively and check
  its length after close. The tool checks the destination again before
  renaming. The length check cannot detect a same-size data error.
- The linked dump replay exercises 34 NAND cases across quick, full and
  map modes in addition to 17 FAT image cases. It checks stale filenames,
  cancellation, removal, read and write failures, close errors, incorrect
  output lengths and a destination appearing before publication.
- ROM dumps with a bounded length follow the supplied logical chunk order.
  A read-only test covers a reordered table, a repeated chunk and an
  address outside physical NAND. Unknown-length dumps retain the existing
  ascending-prefix rule. Formatting and firmware writes use separate checks.
- The browser and update builder show the actual retained backup filename
  after a failed replacement or cleanup. The transfer summary omits internal
  B7 cache statistics. Copy verification and cache creation still run.

## Copy verification and paired builds

After verifying an eligible copy to the cart, nrioTool can create a new
`cart:/DSYSTEM/<header hash>.B74` hint for up to 32,768 chunks. It skips
existing files. Partial, unobserved, mismatched and suspect reads require
another check. XuluMenu resolves the map again and checks the metadata,
chain, checksum and tags before reusing verification work. Missing hints
cost time on first launch. They do not invalidate a successful file copy.

Run `python3 tools/package-xulu.py ../XuluMenu new.zip` after building both
projects. The script checks the shared menu driver, runtime and cache sources,
compares both embedded launchers to the standalone build, checks XuluDisk
0.6.3 and GM9Nrio, and reads back the new archive. It leaves existing output
files alone. The diagnostic driver in nrioTool has separate instrumentation.
