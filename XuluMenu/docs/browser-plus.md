# XuluMenu Plus

## Browser controls

| Control | Action |
| --- | --- |
| Up / Down | Move one row |
| Left / Right | Move a page |
| A / B | Open the selection / return to the parent |
| Y | Add or remove a file from Favorites |
| SELECT | Open the library. Left or Right changes tabs, A locates the file, Y removes it, B exits. |
| START | Open Settings. Use Up and Down to select and Left and Right to change a value. START saves and B cancels. |
| L + A | Request a full B7 scan on a banked launch |
| Touch | Tap a row to select it. Tap the same row again to open it. Drag vertically to move the selection. |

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
separate 12-entry banner cache lasts until the browser closes. Holding
B at cart startup still bypasses stock autorun. **Start at** chooses
between the browser root and highlighting the last requested title. It
does not change firmware boot order or auto-launch a game.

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
| Theme | Default, then built-in | Empty selects DSYSTEM, a single dot selects built-in, otherwise the subfolder name |

In nrioTool on DSi, open **Utility Menu → XuluMenu settings**.
Press Left or Right to change a value, START to save, or B to cancel.
This edits the N-Card copy and leaves theme selection to XuluMenu.
AutoXMenu applies on the next boot of the updated DS uDisk replacement.
Existing installations need the new DS binary to honor the switch.
The standalone DSi browser and nrioTool's explicit Boot XMenu action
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
using its header unit code. This describes the title, not the mode chosen
by the loader. Folders and unrecognized headers have no label.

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
