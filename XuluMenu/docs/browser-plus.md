# XuluMenu Plus

## Browser controls

| Control | Action |
| --- | --- |
| Up / Down | Move one row |
| Left / Right | Move a page |
| A / B | Open the selection / return to the parent |
| X | View game information, change launch mode on compatible titles, or choose diagnostics |
| R shoulder | Open save backups for the selected retail game |
| Y | Add or remove a file from Favorites |
| SELECT | Open the library. Left or Right changes tabs, A locates the file, Y removes it, B exits. |
| START | Open Settings. Use Up and Down to select and Left and Right to change a value. START saves and B cancels. |
| L + A | Request a full B7 scan on a banked launch |
| Touch | Tap a row to select it. Tap the same row again to open it. Drag vertically to move the selection. |

### Back up and restore saves

Highlight a retail game in the graphical browser and press the **R shoulder
button**. Check the game code, mode and save filename before choosing an
action. With shared saves, both modes use the DS backup list. Turn on
**Separate saves** and select DSi mode to access the original DSi backup list.

- To back up, select **Create verified backup**, press **A**, then press
  **A** again to confirm. The menu reads the original twice and checks
  the saved copy byte for byte. The list uses the console's local clock.
  A sequence number distinguishes backups made in the same second.
- To restore, use **D-pad Up/Down** to select a time. Press **A** to
  review it, then **B** to cancel or **A** again to confirm. Keep power
  connected. The menu verifies the selected file and makes a separate
  safety backup of any current save before staging its replacement.
  A matching live file needs no write.
- To undo a successful restore, choose the safety backup created at the
  time of the restore. A failed replacement attempts to put the original
  back. If a recovery message appears, keep the live file, its
  `.xulu-old` and `.xulu-new` files and the entire backups folder.
  Copy them to independent storage before attempting recovery.

Backups are plain save files under `fat:/DSYSTEM/BACKUPS` on the N-Card.
They share the cart's failure risk. Keep an independent copy on your PC.
Preserve the original names and folder structure. A folder is tied to the
game header, save path and mode. Renaming or moving a game can change the
list. The browser shows up to 64 newest entries and never prunes older
files. A clock set to an earlier date can change their display order.

The tool handles a nonempty save up to 1 MiB, including any extension
bytes. Banked saves must be exactly 512 KiB. Diamond (ADAE) and SimCity
Creator (YC2P) also receive their existing game-specific checks. For
other games the checks verify file integrity, not in-game validity.
Pending journals or unfinished save swaps block changes. The operation works
on files only. It never writes directly to the SRAM or raw save banks.

**Verbose boot** controls XuluDisk 0.5.3 startup messages. It defaults to
off and does not suppress save errors. Hold X on startup for a single
verbose boot.

### Game information and per-game settings

Highlight a retail game and press **X**. Press **Y** inside Game Info for [Action Replay codes](cheats.md) in DS mode. The heading shows the game code,
revision and platform. The lower rows show the selected save type, file
size, filename, number of 16 KiB chunks needed for the ROM and presence
of FIX or FX2 files. The chunk count comes from file length. The actual
map depends on FAT allocation and is verified during launch. A listed
repair file has not yet been checked against NAND.

Use **D-pad Up/Down** to pick a setting and **D-pad Left/Right** to
change it. **Start** previews this file's defaults. **A** saves changes,
and **B** cancels them. A DS-only game has a fixed launch mode.
**Compact** shows the latest launch step, a percentage during full ROM
checks and a short explanation if a step fails. **Verbose** keeps
scrolling progress, repair counts, physical addresses on verification
errors and the selected B7 slot and entry count.
Verbose output is local to the screen. The separate launch log setting
controls recording to disk. Up to 16 paths can use verbose mode.

The browser warns before launching a title with a NAND save indication.
Press **B** to return without launching. The size limit, DSi-only
restriction and native DSi 4 Mbit limitation are shown separately.
No additional secure-area test is performed.

### Choose DS mode for one game

If a DSi-enhanced game fails the browser's DSi save check but can use
the DS path, the warning offers **A — DS mode once**. **B** goes back.
The choice applies to that launch only and uses `Game.SAV`.
It leaves the stored launch setting unchanged. Normal DS save checks
still apply. The option is unavailable for DSi-only games, unsupported
NAND saves and files over the map limit.

In the DSi browser, highlight a compatible DSi-E retail game and press
**X**. Use **D-pad Left/Right** to preview DS or DSi mode and the save
filename. Press **A** to keep the choice or **B** to cancel. Back in the
browser, the footer shows which mode **A** will launch. Choose **DSi
(default)** to remove the override. Booting the N-Card in DS mode already
uses the DS path.

### Shared saves

Compatible DS-enhanced games, including Black 2 and White 2, use **one
`Game.SAV`** beside the game in both modes by default. Update both launchers.
Finish any pending save first. If progress is missing, take a read-only
snapshot in nrioTool before launching the game again.

On first shared launch, XuluMenu checks for an older `Game.dsi.SAV`.
If both files differ, **Left** chooses the DS file and **Right** chooses the DSi file.
The timestamps are hints only. **A** confirms and **B** cancels. Keep an
independent copy if you are unsure which save to keep. Progress is never merged.

XuluMenu backs up the existing files under `DSYSTEM/BACKUPS`, verifies the
selected `Game.SAV`, then retires the old live `.dsi.SAV`. If only the DSi
file exists, confirm its transfer to `.SAV`. On an error, keep the saves,
backups, journal and any `.xulu-old` or `.xulu-new` files together.

To maintain independent progress, turn **START → Separate saves** on and
press **START** to save. DS uses `Game.SAV`. Native DSi uses `Game.dsi.SAV`,
which may be seeded from `Game.SAV` on first use. DSi-only games keep their
own save path. Homebrew and cartridge NAND saves are unchanged.

Native DSi 4 Mbit saves require a compatible ARM7 save handler and memory layout. If the DS launch reports an
unsupported save layout, press **B** to protect your progress.

The browser stores up to 16 DS overrides by full path as `DSMode` rows
in `DSYSTEM/XULU.LST`. Reset an override before moving the game. Older
menus can drop these rows when updating favorites or recent games.

Brief browser notices replace the controls at the bottom for 150 frames
(about 2.5 seconds). Moving to another entry clears the notice immediately.
A folder that fails to open leaves the current list in place. If the
initial listing failed, press A to retry or B to move up a directory.
Launch errors and recovery prompts remain on screen for inspection.

The library locates a file in its original directory. Press A there to
launch. Favorites and recent launches each hold 16 paths. Remove a
favorite before adding a seventeenth. Recent launches track requests,
including attempts that fail after leaving the browser. The list does
not imply that a game reached its title screen.

The browser remembers selections in up to 12 folders per session. A
separate 12-entry banner cache lasts until the browser closes. With XuluDisk installed,
holding B at startup opens its built-in file browser. **Start at** chooses
between the browser root and highlighting the last requested title. It
does not change firmware boot order or auto-launch a game.

## Text preview

Open **Start → Select** from the browser to preview international text.
Press **B** to return to Settings and **B** again to leave without saving.
The gold filename scrolls when animations are enabled. The paired É and
ガ samples show precomposed and decomposed text. Each pair should look
identical. The preview needs no extra games, font files or network access.

The file menu uses the 8,201 characters mapped by M PLUS Rounded 1c Medium.
It covers extended Latin, Greek, Cyrillic, kana and a subset of CJK
ideographs. The font lacks Hangul and many emoji. Unavailable characters
display as a hollow square. Filename rendering does not rename files.
The browser prefers the English banner, then Japanese, then the first
nonempty remaining title covered by the base DS banner checksum.

## Settings

The N-Card stores settings in `DSYSTEM/XULU.INI` and the library in
`DSYSTEM/XULU.LST`. The menu verifies the temporary file before replacing the original, then
reopens the published file to verify it again. Temporary and backup files
stay alongside the originals. If saving fails, record the step and error
number displayed at the bottom of the screen.
If the main file is missing after an interrupted update, the browser can
read the last backup. Stock `GLOBAL.INI` and the save databases are never
used to store browser preferences.

| Key | Default | Behavior |
| --- | --- | --- |
| Volume | 4 | 0 through 4 in 25% steps |
| Motion | 1 | Selection glow, icon fades, page slides, scrolling filenames and animated banners |
| Clock12 | 0 | 0 for 24-hour time, 1 for AM/PM |
| Touch | 1 | Touch selection and dragging |
| Resume | 1 | Highlight last requested file when opening the browser after reboot |
| Chime | 1 | Startup sound |
| Logging | 0 | Optional launch diagnostics |
| SaveDetails | 0 | Show the retail save profile and on-disk size |
| AutoXMenu | 1 | Try xmenu.dat after the overrides and numbered slots on DS cart boot |
| SeparateDSiSaves | 0 | Use one save for both modes. Set to 1 for independent DSi progress. |
| CheckGameData | 0 | Check game data on banked launches. Off skips the full scan and can miss damaged data. Hold L while launching to check once. |
| Theme | Default, then built-in | Empty selects DSYSTEM, a single dot selects built-in, otherwise the subfolder name |

In nrioTool on DSi, open **Utility Menu → XuluMenu → Settings**.
Press Left or Right to change a value, START to save, or B to cancel.
This edits the N-Card copy and leaves theme selection to XuluMenu.
AutoXMenu applies on the next boot of the updated DS uDisk replacement.
Existing installations need the new DS binary to honor the switch.
The standalone DSi browser and nrioTool's explicit Boot XMenu/XuluMenu action
remain independent of this option.

Place each optional theme in its own folder under `DSYSTEM/THEMES/`.
The selector lists up to 30 custom folders. Choose Theme, press Left or
Right and use A for a full preview. During the preview, use Left or
Right to switch between lower backgrounds and B to leave the preview.
START commits the settings. B in the settings list restores the old theme.
Keep the original C_FILE.BMP, DESKTOP.BMP and GLOBAL.INI filenames.
Add DESKTOP2.BMP beside DESKTOP.BMP for alternating page backgrounds.
The second image is optional. Use an uncompressed 256×192 BMP.

Themes can also include FOLDER.BIN, PLACEHOLDER.BIN and INVALID.BIN.
See the [theme icon guide](xmenu-colors.md#custom-icons) for formats and fallbacks.

The browser, library and settings poll the console for power status every
30 frames. The battery gauge shows the level reported by the console. Green
with a plus indicates external power or charging. On older hardware the
reading can be limited to low or normal and some systems cannot report
charging. The lower screen labels each file NDS, DSi-E (DSi-enhanced) or DSI (DSi-only)
using its header unit code. In the DSi browser a gold **NDS** badge marks
a DSi-enhanced game set to launch in DS mode. Restoring the default
brings back **DSi-E**. Ordinary DS games keep their plain NDS label.
Folders and unrecognized headers have no label.

Save details are off by default, including when reading older settings.
To enable them, press START, pick **Save details**, change it to **On**,
and press START to save. Leave a retail title selected briefly for its save profile and
the size of its on-disk save. The profile uses the launcher's lookup,
including applicable .4MB marker files. It is not a measurement of
physical save capacity. Unsynced SRAM is not included in the file size.

Logging replaces `DSYSTEM/XULU.LOG` with the last launch target and file
size before setup. The most recent 4 KiB of console output are buffered
in RAM and appended only after returning to the browser. A successful
handoff or hard lock can leave only the launch target in the log. Take
a screen photo if a launch stalls. There are no new diagnostic writes
during the live map or save transfers.

## Verification

After building, run `tests/run-browser-tests.sh` with an optional path to
a ROM containing a multi-frame banner. The tests use temporary directories,
simulated input and a host framebuffer. Hardware checks should include
touch calibration, lid sleep, battery and charger changes, quick direction
reversals, a settings save and reboot, and a test save using backed-up data.


### Native DSi banked saves

Launch `xulumenu.dsi` in DSi mode. The N-Card's own DS boot still runs
games in DS mode. Keep the registered pair and original
`DSYSTEM/XMENU.BAK` on that cart. A firmware update is unnecessary.

For games that use **4 Mbit Flash (512 KiB)**, the menu uses the save
database or an empty `.4MB` marker beside the game. On compatible layouts,
press **X** for Game Info, then **Select** and **A** to confirm the override.
Use the same controls to remove it. The override applies to DS and DSi
launches. It never rewrites the shared save database. A matching handler
alone does not mean a game uses 4 Mbit Flash. Keep the default unless
you know the save type and have backed up progress.

- With **Separate saves** on, a valid existing `.dsi.SAV` takes priority. For other titles outside
  the Black and White profiles, first launch copies an existing 512 KiB
  `.SAV` once, or creates an erased 512 KiB image if both files are absent.
  A malformed existing file stops setup. Reopen XuluMenu after saving.
- Supported SDK5 layouts are matched by ARM7 contents, relocation records,
  heap space and the seven save calls. No game-code list is required to
  reach this adapter. The game still needs a complete DSi section and
  a compatible memory-bank configuration. A DS-mode fallback is available
  only for enhanced games that have a DS path.
- DSi-only physical cartridges have an experimental path for this same
  banked layout. A synthetic retail header passed the handoff replay.
  No physical DSi-only game has been verified. DSiWare and cartridge NAND
  saves, including Face Training, are outside this path.
- Black and White keep the trainer and save-counter checks below. The
  header no longer needs an exact release revision or one of two file
  lengths. The game must still fit the 256 MiB map and retain the data
  declared by its DSi header.

#### Black and White save checks

| Revision 0 game | Code | Evidence |
| --- | --- | --- |
| Italian White | IRAI | Hardware saves, reloads and game switching on the original profile |
| English Black | IRBO | Local replay using recorded saves |
| English White | IRAO | Local replay with synthetic saves |
| French White | IRAF | Local replay with synthetic saves |

The ROM filename determines the save filenames. For example, `White.nds`
uses `White.SAV` in both modes by default. Separate saves use `White.dsi.SAV` in native DSi mode.
Keep the same basename for the ROM and its saves. Avoid a sibling named
`White.dsi.nds` because the two games would share a save filename.

1. If you have no `White.SAV`, launch in DS mode, start a game, save after
   naming your trainer, then reopen XuluMenu to finish writeback.
2. Start XuluMenu in DSi mode. Highlight the game and press **X**. Use
   **D-pad Left/Right** on **Launch mode** to choose **DSi (default)**.
   Press **A** to save. A previously stored DS override stays in effect
   until you change it.
3. Launch with **A**. With **Separate saves** on, the first native launch seeds `White.dsi.SAV` from
   `White.SAV`. If the DSi file already exists, the launcher uses it. Keep
   both files together. They must identify the same trainer.
4. Wait for in-game saving to finish before powering off. Reopen this
   version of XuluMenu to write back the pending save before switching
   games or copying files.

Use the **R shoulder button** in the browser to manage backups for the
selected mode. Before restoring a Black or White DSi backup, the browser archives the
current save. A small `.xulu-restore` file links the chosen image to that
archive until the next native launch. If a check fails, keep the save,
journal and backup files and take a read-only snapshot before retrying.
