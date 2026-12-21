# Missing progress or a pending save

Wait for any in-game write to finish. Power off. Leave the N-Card inserted
and launch nrioTool directly from the DSi SD. Booting the cart menu can
process the pending record before you inspect it.

1. In a build with **Utility Menu → Saves → Save snapshot (read only)**, press **A**
   for the pending title. If there is no pending record, press **X** to
   select a known comparison save. Selecting a file does not prove it
   owns the SRAM window.
2. Wait for completion. Keep the entire new SD folder, including
   `REPORT.TXT`, and copy it to a computer. Leave earlier folders intact.
3. Compare `SAVE00.BIN` (disk), `SAVE01.BIN` (previous backup when present)
   and `EXPORT.SAV` (optional candidate). Keep the original files unchanged.
   The 512 KiB export may be an exact disk copy or a combination of
   stable SRAM and a NAND bank. Check the report before using it.

| Result | Next step |
| --- | --- |
| Save still pending or writeback failed | Preserve LASTSAVE.SDB, SAVETYPE.SDB, SYSTEM.SDB and the raw files. Avoid switching games. |
| No verified pending record | Keep the SRAM reads even when the game loads an older save. Ownership needs separate evidence. |
| Raw files only | Check the report for missing files, unequal reads, layout or overlay problems. Avoid guessing which half to replace. |
| Incomplete capture | Keep the partial folder. Check SD space and repeat into a new folder. |
| Export verified | Test a duplicate in an emulator. Compare location, inventory and elapsed time. Keep the on-cart original until the candidate is confirmed. |

## Offline inspection

From the XuluMenu checkout, use Python 3 with a local copy of the folder.

```sh
python3 tools/snapshot_audit.py SNAP001 --game diamond
python3 tools/snapshot_audit.py SNAP002 --game city
```

The tool reads files only. It compares repeated reads, checks known
Diamond block footers and CRCs, and reports possible newer progress only
when trainer identity, generation and elapsed time support that conclusion.
Counter wrap, different trainers and missing evidence require manual review.
SimCity checks cover the profile and active Freeplay slots. Challenge data
remains unverified. No command here restores or deletes a save.

## Interrupted writeback

XuluMenu checks the pending record length and the bytes used by the save
decoder again before clearing ownership. An incomplete header, changed
record or competing old journal can stop launch. Keep the journal and
any sibling files ending in `.xulu-old` or `.xulu-new` together. A failed
rename can leave the earlier save under the old name. Do not delete
those files to silence an error. Capture the memory first and preserve
copies of all the files separately before retrying.

Run `sh tests/save-interruption.sh` from the standalone XuluMenu checkout
to simulate failed writes, syncs, renames and removals. These host tests
do not simulate physical NAND damage or a torn FAT update.

## Game-specific checks for 512 KiB saves

The launch check reads the game code from the ROM. During pending
writeback, keep the ROM beside its save. The menu looks for a matching
stem with an NDS, DSI, APP or SRL extension in that order. Keep only one
game per stem. If the ROM has been removed, only the original test paths
`/BANKTEST/BADAE.SAV` and `/BANKTEST/BYC2P.SAV` retain a fallback check.

- **Diamond (ADAE)** checks the size, type, signature and CRC of populated
  general and storage records. The newest general and storage blocks
  can be in different halves. A completely erased first save is allowed.
  A trainer mismatch, older counter or conflicting data with the same
  counter stops automatic replacement. This protects the disk even when
  an older candidate still passes its CRC. Deliberate resets or edited
  saves can trigger the same stop. Extra records outside the two core
  blocks are not validated.
- **SimCity Creator (YC2P)** checks the profile and active Freeplay slots.
  A changed image identical to the previous backup stops for review.
  There is no general age comparison for this game. A deliberate return
  to the previous state may trigger the same warning. Challenge progress
  in the tail is outside these checks.

A launch check failure occurs before restoring the save to the banks.
On a writeback conflict, preserve the original, backup, pending record
and raw captures. Do not remove the journal or use an older menu to force
a retry. If testing, record the exact message and stop.

Run `python3 tests/save-integrity.py` in the standalone XuluMenu checkout
for the simulated writeback checks. They use temporary files only.
