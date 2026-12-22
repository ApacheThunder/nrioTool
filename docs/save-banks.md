# N-Card 4 Mbit save banks

Select **Utility Menu → Saves → 4 Mbit save banks** in nrioTool on the DSi SD.
The standard build only inspects the cart on this page. The original
XuluMenu installer, snapshot tool and firmware actions remain separate.

## Read the result

- **Registered. Both reads match.** The two distinct addresses came from
  this cart's SAVETYPE.SDB. Both 256 KiB regions passed the menu's page
  metadata and ECC checks. No setup is needed.
- **Registered. One bank erased.** The missing half may be live in SRAM.
  Preserve the cart and take a [read-only snapshot](../README.md#read-only-save-snapshots).
- **Bank records conflict** or **Registered pair needs review.** Keep
  the database and existing backups. Never delete a registration to make
  the tool try another pair.
- **Unregistered. Preview only.** Two erased regions qualified for review.
  This does not mean they have passed physical programming tests.
- **No safe pair.** There is insufficient blank space or possible evidence
  of an existing save. No occupied area is reclaimed.

The registration keys are FEEFAB01 and FEEFAB02. They belong to the whole
cart. Do not import another cartridge's addresses. An existing pair is
checked before any proposal for new space, including when a save is pending.

## Experimental setup path

Provisioning is disabled by default. A developer build with `BANK_WRITE=1`
adds a separate confirmation to this page on eligible unregistered carts.
The feature has been simulated. Do not use a working cart for provisioning tests.

1. Install the menu files first. A matching stock XMENU.BAK or original
   stock xmenu.dat provides the qualification pattern. Missing SAVETYPE.SDB
   can be initialized from the bundled starter. An empty or malformed file
   stops setup. Any live journal, overlay or interrupted setup also blocks it.
2. The planner verifies a recognized 64- or 128-page erase geometry and the
   filesystem mapping table. It reads the reserved 4–6 MiB window twice
   and chooses the first two fully erased 256 KiB areas, including spare bytes.
3. Review the proposed addresses. **B** cancels. Only the experimental build
   offers **X** to review, then both **L/R shoulder buttons + A** held for
   three seconds to approve. Keep the console powered throughout the operation.
4. A new SD BANKnnn folder holds WINDOW.BIN (raw pages and spare), ORIGINAL.SDB
   or STARTER.SDB, and PLAN.BIN. The installer checks the backup and live
   contents again, then stages the registration as DSYSTEM/BANKNEW.TMP.
5. The selected banks undergo erase, pattern, inverse and blank ECC tests.
   The full window is compared again before publication. The original database
   is retained as BANKOLD.BAK if it existed. Before publishing the new
   database, setup checks that the live path is still empty, the original
   and staged bytes are intact, and no save operation has started.
6. Setup checks the full database, including ordinary game entries, and
   the preserved original. It verifies both bank addresses, reads each
   bank twice, checks ECC and compares the SD backup with the original
   capture. It repeats those checks after a fresh read-only cart mount.

An error after confirmation can leave partially programmed candidates or
a staged database. Preserve the entire BANKnnn folder, BANKNEW.TMP,
BANKOLD.BAK and SAVETYPE.SDB. Do not format, clear files or attempt a
second allocation. If publication fails, setup attempts to reinstate the
original only when its bytes still match and the live path remains empty.
A damaged original or a file that appeared at the live path is left for
manual recovery. The tool does not automatically restore raw NAND after
an error.

Run `sh tests/bank-setup.sh` for the disposable simulated cart tests.
Set `BANK_ALL_FAULTS=1` to inject a failure at each individual erase and
program operation on both simulated layouts.

For the ARM9 control replay, build with `BANK_WRITE=1` in a disposable
build directory and run `python3 tests/bank-setup-controls.py` there.
It mocks all storage access and checks the confirmation, backup, writer
scope and read-only remount. The normal `tests/xulu-settings-entry.py`
replay checks that the standard build omits the writer and stays
read-only even if an unregistered cart would qualify.
