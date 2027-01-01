# N-Card 4 Mbit save banks

Select **Utility Menu → Saves → 4 Mbit save banks** in nrioTool on the DSi SD.
Inspection starts read-only. If one registered bank can be recovered,
nrioTool offers **X → Review repair**. **B** cancels before writing.
This experimental repair affects every 4 Mbit game on the cart. The
XuluMenu installer, snapshot tool and firmware actions remain separate.

## Read the result

- **Registered. Both reads match.** The two distinct addresses came from
  this cart's SAVETYPE.SDB. Both 256 KiB regions passed the menu's page
  metadata and ECC checks. No setup is needed.
- **Empty banks. No move needed.** After a format, a restored database
  can point to two empty banks. Verify your .SAV backups and launch the
  game in the updated XuluMenu. It can initialize the registered banks
  from your save or start fresh if no file exists. If a save is pending,
  preserve SRAM and the journal first.
- **Registered. One bank erased.** The missing half may be live in SRAM.
  Preserve the cart and take a [read-only snapshot](../README.md#read-only-save-snapshots).
- **Bank records conflict** or **Registered pair needs review.** Keep
  the database and existing backups. Never delete a registration to make
  the tool try another pair.
- **Two empty areas found.** No pair is registered and two erased regions
  qualified for review. The physical programming tests have yet to run.
  Back out with B unless this is an unregistered cart you intend to set up.
- **Possible old save** shows the address of the first area with save-like
  metadata but no registration. Keep the original files and any backups of
  this cart’s SAVETYPE.SDB. The marker alone cannot identify the game.
- **Old filesystem data found** offers a separate review on 128-page
  carts when there are no blank banks. Two nearly zero areas with uniform
  legacy allocation tags can be reused. This erases both old areas.
  Press **B** if you still need to recover files from the old layout.
  Keep the entire SD backup. For a single changing data bit on an old
  page outside the proposed banks, nrioTool retries up to 12 times.
  Two consecutive reads must match the original page exactly. The selected
  banks and all spare bytes must match on the first check. Stop if the
  screen reports a read mismatch.
- **No empty bank areas** or **Only one empty bank area** means fewer than
  two complete regions are erased. Freeing space in the file browser will
  not free reserved save banks. This screen does not offer reuse.

The registration keys are FEEFAB01 and FEEFAB02. They belong to the whole
cart. Do not import another cartridge's addresses. An existing pair is
checked before any proposal for new space, including when a save is pending.

## Experimental setup path

The regular build offers first-time setup only on eligible unregistered
carts with a mounted DSi SD. The scan is read-only. Setup is experimental
and writes the two selected NAND regions after confirmation. Back up the
cart first. Do not test on your only working cart.

1. Install the menu files first. nrioTool reads the bank test pattern from its
   verified internal bundle. Missing SAVETYPE.SDB
   can be initialized from the bundled starter. An empty or malformed file
   stops setup. Any live journal, overlay or interrupted setup also blocks it.
2. The planner verifies a recognized 64- or 128-page erase geometry and the
   filesystem mapping table. It reads the reserved 4–6 MiB window twice
   and prefers two fully erased 256 KiB areas, including spare bytes.
   Legacy reuse requires matching reads of all pages and their spare bytes,
   no detected save markers and a verified backup before erasure.
   A legacy candidate can have at most two set bits in its 256 KiB data
   area. This conservative limit comes from a DS-Linker capture.
3. Review the proposed addresses. **B** cancels. Press **X** to review,
   release the buttons, then hold **L + R + A** for three seconds to approve. Keep the console powered throughout the operation.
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

Run `python3 tests/bank-setup-controls.py` in a regular ARM build directory
to replay setup and migration controls, including missing SD, cancellation,
backup failure, address limits and read-only remount. For separate developer
builds, `BANK_WRITE=1` selects only provisioning, `BANK_REPLACE=1` selects
only migration, and `BANK_REPLACE=0` excludes both writers.

### When a registered bank fails validation

Open **Utility Menu → Saves → 4 Mbit save banks**. Keep both registered
addresses and the existing save. If validation fails, nrioTool rereads
the affected bank twice per page, including the 64 spare bytes. It stops
on a read failure or inconsistent reads. A stable scan reports the first
page with invalid metadata or ECC, the number of failed and fully erased
pages, or a mix of erased and populated pages. Page and sector numbers
start at zero within the bank and page respectively.

The ECC count describes the first affected sector. For example, 2/3 means
that two stored copies match the ECC calculated from the sector data.
Matching repeat reads show consistency only. nrioTool still reports a
degraded copy. XuluMenu's Bank retry build can use a stable populated
bank when two complete copies per sector match the data on reread.
Newly programmed banks must pass all three checks. The initial review makes
no changes. A separate confirmation is required to move a bank.

## Replace a damaged registered bank (experimental)

The regular nrioTool build includes migration under **Utility Menu →
Saves → 4 Mbit save banks**. No separate download or firmware update
is needed. A failed repair never authorizes new allocation. Automatic diagnostics
remain read-only. Build with `BANK_REPLACE=0` to omit migration entirely.
Never delete a registration or clear a pending save to force a replacement.

Use an independent SD with at least 4 MiB free, back up the cart files
and keep power connected. The initial inspection reads the registration,
journal and reserved window. It only offers a move when both raw scans
agree, one populated bank is healthy, the other has recoverable ECC
errors and a different slot is erased throughout its main and spare data.
It rejects missing pages, bad markers, ambiguous sectors and inconsistent
reads. An erased bank might have its current contents in SRAM.

1. Check the proposed bank number and addresses. **B** leaves without
   writing. **X** opens the confirmation. Release the buttons first.
2. Hold **L + R + A** together for three seconds only if you intend to
   program the spare. **B** cancels before writing. Do not remove the
   cart or interrupt power once the operation starts.
3. The tool writes a new SD folder named `BANKnnn` with the original
   database, full raw window, proposed plan, recovered 256 KiB half
   and any recognized overlay. It reads the backup back before programming.
4. Only the selected spare receives pattern, inverse and recovered data.
   Each pass is verified twice. The tool compares all seven other slots
   to the raw backup before publishing a single changed registration.
5. A verified old overlay is parked as `DSYSTEM/BANKSYS.BAK` so the
   launcher can generate a new one with the new addresses. The previous
   database is kept as `DSYSTEM/BANKOLD.BAK`. A read-only remount must
   confirm the new database and pair before the tool reports success.
6. After **New bank verified**, keep the backup folder and retry the game
   in XuluMenu. If the check cannot verify the data, keep both original
   banks and all saves. Formatting the cart will not recover them.

This changes the cart-wide pair for every 4 Mbit game. It does not repair
a corrupt save file or recreate missing data. Two matching ECC copies can
confirm existing sector data. A single-bit data correction requires three
identical stored codes and a matching recalculation after correction.
Keep the original files and SD backup. The old physical bank is left in place.

A power cut during the database rename can leave `SAVETYPE.SDB` missing.
If the operation stops, preserve `BANKNEW.TMP`, `BANKOLD.BAK`,
`BANKSYS.BAK`, the current database and the SD backup. Do not format,
start another game or retry blindly. Interrupted writes do not resume
automatically. Physical operation has not been verified.

Run `sh tests/bank-replace.sh` with optional 512 KiB sample data for
the disposable host replay. Run `python3 tests/bank-setup-controls.py`
in the ARM build directory with Unicorn available to replay the buttons
and the writer address bounds.
