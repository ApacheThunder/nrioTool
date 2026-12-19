# XuluMenu RC12 and nrioTool FastCopy

## DSi

Keep existing games, markers, saves, repair files and caches in place. Run XuluMenu-RC12.dsi from the SD. No firmware installation is needed. Use normal A selection. Holding L while pressing A deliberately forces a full scan.

For a future copy, run nrioTool-FastCopy.nds and use File Browser to copy an NDS file from SD to the N-Card. Use the normal folder workflow if there is a matching .4MB marker. Look for “B7 indexed” on the transfer summary, then launch the game from XuluMenu-RC12.dsi. The nrioTool build does not change its bundled launcher.

## What gets skipped

- FastCopy observes actual checked sector reads during the final copy verification. It writes an optional record to sd:/_xulub7 only after the transfer succeeds. No extra ROM pass is required. It applies to SD to cart NDS copies from 1 MiB to 256 MiB with complete 16 KiB chunks and matching FAT coverage. Some cached filesystem reads may not be observed. The default is to check those chunks in XuluMenu.
- The DSi build can use that record for a new patched banked launch with no repair pool. The header, size, timestamp, first cluster, FAT chain and checksum must match. The launcher rebuilds the physical map. Unobserved, moved, noncontiguous and corrected chunks need a scan. An imported record displays “B7 verified copy”.
- Without a valid record the first launch still reads the entire mapped game. The pure ECC calculation uses ARM instructions. No cartridge command timings changed.
- When creating .FIX or .FX2, the launcher remembers which chunks passed during this launch. It still rebuilds the map and rechecks repairs and moved chunks. It does not deliberately rescan unchanged clean data. Insufficient memory, a missing cache, or changed source metadata can cause a full scan. A manual scan overrides copy hints. Changes in place that preserve file metadata and physical addresses can evade caching. Force a full scan if in doubt.
- Existing bank registration and stock xmenu.dat requirements still apply. Existing .FIX files are preserved. A split or unusable repair candidate is skipped. RC12 can add a supplementary .FX2 when needed. Unresolved errors stop launch.

## Validation

The new paths passed software tests. Physical timing and first-launch import on a DSi still require confirmation. The DS uDisk replacement is a separate firmware image. Do not flash it for the DSi test.
