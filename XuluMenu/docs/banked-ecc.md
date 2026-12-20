# B7 verification and copy indexing

Use `nrioTool.nds` to copy a game to the N-Card. Preserve its save,
matching `.4MB` marker if used, and existing repair files beside it.
Launch with **A**.
Hold **L** when pressing **A** to request a full check.

## Split chunks without a banked save

If a normal launch finds a 16 KiB chunk split across physical NAND
locations, it rebuilds the map and checks only the split chunks. It can
reuse or create a verified `.FIX` or `.FX2` beside the ROM. Leave these
files in place. A repair write triggers another map read before launch.
This check does not create or refresh a full B7 verification record.

## Where the verification record lives

Both DS and DSi launches use the N-Card's `fat:/dsystem/*.B74` records.
This includes a DS-mode game launched from the DSi browser. No console SD
mount is needed for verification. The first banked launch may read the full
game. A missing or invalid record triggers a full check. If a record cannot
be saved, the launcher rechecks the mapping before proceeding.

Older records and nrioTool copy hints in `sd:/_xulub7` are left untouched.
They are not required or read by the launcher. Never copy a record between
cartridges as proof of integrity.

## What gets skipped

- A compatible N-Card record must match the header, file size, timestamp, first cluster, FAT chain and checksum. The launcher rebuilds the physical map and checks moved, unobserved and previously corrected chunks.
- Without a valid record the first launch still reads the entire mapped game. The pure ECC calculation uses ARM instructions. No cartridge command timings changed.
- When creating .FIX or .FX2, the launcher remembers which chunks passed during this launch. It still rebuilds the map and rechecks repairs and moved chunks. It does not deliberately rescan unchanged clean data. Insufficient memory, a missing cache, or changed source metadata can cause a full scan. A manual scan overrides copy hints. Changes in place that preserve file metadata and physical addresses can evade caching. Force a full scan if in doubt.
- Existing bank registration and stock xmenu.dat requirements still apply. Existing .FIX files are preserved. A split or unusable repair candidate is skipped. XuluMenu can add a supplementary .FX2 when needed. Unresolved errors stop launch.

## Validation

The new paths passed software tests. Physical timing and cross-mode reuse still require confirmation. Leave working hidden firmware installed.


## Measuring first-launch verification

The menu ARM9 ECC helper now accumulates four row masks while reading
the same 128 words per sector. It folds each mask once at the end. The
ARM7 loader and XuluDisk retain their previous helper. Cartridge timing,
ECC voting, repairs and cache eligibility are unchanged.

Run `python3 tests/ecc-perf.py old.elf old.dsi new.elf new.dsi --old-arm`
with matched ARM9 ELF and launcher pairs built with devkitARM and Unicorn
available to the test environment. Omit the final flag for a Thumb baseline.
The test counts executed instructions and compares each ECC byte across
all 4,096 single-bit inputs, uniform sectors, a byte pattern and random data.

In ARM9 replay the XuluWear baseline used 767 instructions per sector
and the optimized build used 546. This excludes NAND transfer latency,
screen updates, error correction and all other launch work. End-to-end
timings require the same cart, title and mode with a forced full check
on each build.
