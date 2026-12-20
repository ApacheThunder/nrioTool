# B7 verification and copy indexing

Use `nrioTool.nds` to copy a game to the N-Card. Preserve its save,
matching `.4MB` marker if used, and existing repair files beside it.
Check the transfer summary for **B7 indexed**. Launch with **A**.
Hold **L** when pressing **A** to request a full check.

## Where the verification record lives

| Entry | Record directory | What can be reused |
| --- | --- | --- |
| nrioTool copy from DSi SD | `sd:/_xulub7` | Records observed reads during final verification |
| DSi-mode `xulumenu.dsi` | `sd:/_xulub7` | Eligible copy hints or a previous DSi launch |
| DS-mode `xmenu.dat` | `fat:/dsystem` | Previous launches using the N-Card cache |

The two launch modes use separate volumes. A first DS-mode check after a
verified DSi copy is expected. The DS loader cannot assume access to the
console SD. Keep the full scan on a miss. A future shared index would
need an explicit transfer to the cart and a fresh comparison of the ROM
identity, mapping and repair set before skipping any reads. Never copy a
cache between cartridges as proof of integrity.

## What gets skipped

- FastCopy observes actual checked sector reads during the final copy verification. It writes an optional record to sd:/_xulub7 only after the transfer succeeds. No extra ROM pass is required. It applies to SD to cart NDS copies from 1 MiB to 256 MiB with complete 16 KiB chunks and matching FAT coverage. Some cached filesystem reads may not be observed. The default is to check those chunks in XuluMenu.
- The DSi build can use that record for a new patched banked launch with no repair pool. The header, size, timestamp, first cluster, FAT chain and checksum must match. The launcher rebuilds the physical map. Unobserved, moved, noncontiguous and corrected chunks need a scan. An imported record displays “B7 verified copy”.
- Without a valid record the first launch still reads the entire mapped game. The pure ECC calculation uses ARM instructions. No cartridge command timings changed.
- When creating .FIX or .FX2, the launcher remembers which chunks passed during this launch. It still rebuilds the map and rechecks repairs and moved chunks. It does not deliberately rescan unchanged clean data. Insufficient memory, a missing cache, or changed source metadata can cause a full scan. A manual scan overrides copy hints. Changes in place that preserve file metadata and physical addresses can evade caching. Force a full scan if in doubt.
- Existing bank registration and stock xmenu.dat requirements still apply. Existing .FIX files are preserved. A split or unusable repair candidate is skipped. XuluMenu can add a supplementary .FX2 when needed. Unresolved errors stop launch.

## Validation

The new paths passed software tests. Physical timing and first-launch import on a DSi still require confirmation. Leave working hidden firmware installed.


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
