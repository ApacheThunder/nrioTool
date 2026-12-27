# XuluMenu

This directory builds the `xmenu.dat` and `xulumenu.dsi` files bundled
with nrioTool. See the [installation guide](../docs/update-and-format.md)
and [read-only save guide](docs/save-recovery.md). Run test commands
that refer to `tests/` from the standalone XuluMenu checkout.

## N-Card launch indicator

The XMenu-style dots in the lower-right corner advance with loader progress.
A blocked operation leaves it still even while display interrupts continue.
The animation can pause during a long individual operation. It stops at CPU
handoff, when the game takes control. A pause alone cannot confirm a hang.
If a launch stalls, record the last step and any displayed counts.

## Install

Use **Utility Menu → XuluMenu → Install XuluMenu (file)** in nrioTool. Leave working
hidden firmware alone. Check for a root boot override before playing.
The [browser settings](docs/browser-plus.md) live on the cart.

## Saves and compatibility

- The browser checks pending writeback on entry. If progress is missing,
  preserve the journal and capture a snapshot before another launch.
- The DS route runs DS and compatible enhanced titles in DS mode.
  A single table covers 256 MiB. See [experimental dual maps](docs/dual-map.md)
  for selected Black 2 and White 2 revisions up to 512 MiB. DSi-exclusive and NAND-save titles remain unsupported.
  [Experimental selector-4 support](BANKED-SAVES.md) requires existing stock
  bank metadata and a matching DS-mode ARM7 layout. GodMode9Nrio goes through
  the standard homebrew loader. Other TWL-only headers show a warning and offer
  the standard loader without touching retail saves. This does not enable
  DSi-exclusive features in DS mode.
- Use a uDisk-compatible FAT layout. If the launcher reports an unaligned
  chunk, a normal filesystem mount alone does not mean the cart can map the
  ROM in its required 16 KiB units.

## Homebrew

The DSi browser launches DS-compatible homebrew in **DS mode** from the
N-Card. Use the `.nds` release of GodMode9i. Ordinary DS and extended
unit-02 homebrew both use their ARM9 and ARM7 pair, with NRIO DLDI and
the file path passed in argv. This route skips ARM9i and ARM7i. It does
not enable DSi-only functions or provide direct access to the console SD.
Use a DSi homebrew launcher for the DSi-only release.


Press **A** in the browser to launch homebrew. On compatible DS-mode
N-Card files, XuluMenu also prepares a B7 map so programs can read data
bundled in their own ROM. The standard loader still passes arguments and
applies DLDI where appropriate. XuluMenu writes back a pending retail
save before switching to a B7-mapped program, but does not create a save
or journal entry for homebrew.

If a compatible image cannot be mapped, the browser offers a standard
launch without B7. Programs that depend on raw B7 reads need the mapped
route. Small homebrew with no complete B7-readable sector and programs
on other devices keep the standard loader. Startup overrides and stock
numbered autoruns keep their existing paths.

## Build

Use the [nrioTool build instructions](../README.md). The default menu
outputs are `xmenu.dat` and `xulumenu.dsi`. See the
[retail launch notes](docs/native-retail.md) for test context.

## Developer note

This project was developed with assistance from AI language models. Some source
code was generated or refined using AI, then reviewed, modified and integrated
by the project author where appropriate.

Thanks to Apache Thunder for XuluMenu, hardware verification and the original
stock launch and cartridge timing findings.

### License

Major portions of this code are licensed under GPL-2.0-or-later (particularly, nds-bootloader and nds_loader_arm9.)
```
	Copyright (C) 2005 - 2010
		Michael "Chishm" Chisholm
		Dave "WinterMute" Murphy

	This program is free software; you can redistribute it and/or
	modify it under the terms of the GNU General Public License
	as published by the Free Software Foundation; either version 2
	of the License, or (at your option) any later version.

	This program is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with this program; if not, write to the Free Software
	Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
```

All other source code files are licensed under the 0BSD license.

## XMenu-style browser

[Controls, settings, library, diagnostics and hardware tests](docs/browser-plus.md)

Press START for settings, SELECT for the library and Y to star a file.
The browser remembers the last launch request by default. Its optional
theme selector reads subdirectories of `fat:/DSYSTEM/THEMES` without
overwriting XMenu's own theme files. With no saved theme, the browser tries
`DSYSTEM/THEMES/Default/` and falls back to built-in artwork. Choose
**DSYSTEM** in Settings to use the stock root skin.

Up and Down select files. Left and Right move by four entries. A opens the
selection and B moves up one directory. The upper screen doubles the
selected 32×32 icon to 64×64. The lower screen shows up to four banners.
Palette index zero reveals the skin or the highlighted row. Other palette
entries keep their colors, including white and black. Animated icons advance once per VBlank
without rereading the ROM. Titles prefer the English entry and fall back
to the first entry. The browser, splash screen, launch steps, error messages and
recovery prompts share [M PLUS Rounded 1c Medium](assets/fonts/OFL.txt).
The built-in 13 px font uses proportional advances, antialiasing and 16 px
line spacing. The offline subset includes printable ASCII, Latin-1 and a
few punctuation marks. Unsupported characters use a question mark.
The standalone repository includes the master font. No installation is needed.

The scrollbar track stays visible even in an empty folder. The thumb
appears above four entries and shows the proportion visible, with a
five-pixel minimum. Its position follows the selected file. The outline and
thumb ease into place over three display frames. D-pad movement waits for
the current slide to finish, retaining only the latest direction. Touch and
action buttons also finish the landing frame before acting. Turning off
motion removes the wait. The built-in title panel fits the filename and
nonempty banner lines, with six pixels of padding above and below.

File rows identify NDS, DSi-E (DSi-enhanced) and DSI (DSi-only) titles from the
header unit code. Save details are opt-in under START → Save details.
This display setting has no effect on game save handling.

The header shows battery status, the date and either 12- or 24-hour time. The footer shows the
selected file's actual length on disk and space available on the N-Card.
Sizes use bytes below 1 KiB and binary units above that. Directories are
labeled separately. Free space refreshes on entering the browser, including
after pending save handling. A missing reading displays as `--`.

### XMenu skins

See the [GLOBAL.INI color guide](docs/xmenu-colors.md) for worked examples.

The browser reads these optional files from the N-Card in `fat:/DSYSTEM/`
on entry. A missing or damaged image falls back independently. Keep the
other files in that directory, including the save databases. The theme
loader opens its files read-only.

| File | Use |
| --- | --- |
| `C_FILE.BMP` | Upper background |
| `DESKTOP.BMP` | Lower touchscreen background |
| `DESKTOP2.BMP` | Optional alternate lower background for XuluMenu |
| `FOLDER.BIN` | Raw banner for directories |
| `PLACEHOLDER.BIN` | Raw banner for missing or damaged icons |
| `INVALID.BIN` | Optional separate raw banner for damaged icons |
| `GLOBAL.INI` | Visual settings, including the loading dots |

Each folder starts with the primary background. Crossing a page boundary
switches the lower image, including reverse moves and wraparound. With
motion disabled the switch is immediate. The optional bitmap is cached
in 96 KiB of RAM only when present. If it is missing, invalid or cannot
be allocated, the primary image remains in use. No INI flag is required.

Use 256×192 uncompressed 8-bit indexed or 24-bit BMPs for stock compatibility.
XuluMenu also accepts uncompressed RGB555 and BGRX files. The stock decoder
carries leftover RGB bits into the next pixel in screen order. Larger BMPs
are cropped to the upper left. The browser keeps its own four-row layout,
rounded font, animated icons and transparent banner pixels. Artwork designed
around the exact stock row positions can therefore line up differently.

The INI reader uses separate R, G and B lines from 0 through 31.
`MSGCOLOR` supplies the foreground. The header subtracts `HEADCOLOR2`
from the backdrop and adds `HEADCOLOR1`, clamping each step. The footer
uses the corresponding `BOTTCOLOR2` and `BOTTCOLOR1` pair. `BOXCOLOR`
brightens the selection outline. The starter XMenu writes `SCROCOLOR1`,
`SCROCOLOR2` and `SCROCOLOR3` into the same scrollbar color in that order.
The last specified value per channel wins. The other two colors remain at
their built-in values. `WAITICO` accepts R1–R9, G1–G9 and B1–B9. Color 9
is the fixed center. The menu ignores nonvisual INI options, custom font
files and `wait.bmp`. The original loading dots are drawn procedurally.

For a comparison with the starter ARM9 routines, run
`python3 tests/xmenu-skin.py /path/to/nrioTool/assets/starter.zip`
with Unicorn and a host C++17 compiler. This checks the three-file skin,
the embedded BMPs and INI, and a mixed custom fixture against the original
decoder and color operations. It also checks malformed and partial themes.

To test the renderer on a host, compile
`g++ -std=c++17 tests/browser-art.cpp -o /tmp/browser-art` and run
`/tmp/browser-art`. Optionally pass a ROM with a multi-frame banner to
compare both icon sizes over 600 ticks. The animation format follows
[GBATEK's DS Cartridge Icon/Title description](https://mgba-emu.github.io/gbatek/#ds-cartridge-icontitle).

## Browser rendering

By default, an amber warning cartridge identifies a truncated, unsupported or CRC-invalid
DS banner. A missing banner keeps its document icon. If only the DSi animation
is damaged, the valid static icon remains. These checks only affect browsing.

The browser composes both screens in RAM before starting display transfers at
vertical blank. The offscreen buffers and banner cache are released before launching a file. The
clock and animated banners refresh only the affected strips. Idle frames do
not copy either display. Build `tests/browser-frame.cpp` with a C++17 host
compiler to check page changes and optional animated-banner input.

Both builds play the stock XMenu first-selection sound on browser startup.
The audio bank holds a losslessly compressed copy of the original 44.1 kHz
8-bit mono PCM. The ARM7 plays whole words, so the 0x5ebf-byte request
plays 24,252 bytes. No external audio file is needed on the cart.

Select, back, launch and error are the existing HBMenu Deluxe samples
(ntr-hb-menu deluxe, dcca7c9, arm9/audio). These use 24 kHz ADPCM in the
DS build and 24 kHz ADPCM in the DSi build. To regenerate both banks run
`python3 tools/pack-menu-audio.py /path/to/HBMenuDeluxe/arm9/audio /path/to/xmenu.dat`
with FFmpeg and Python audioop available. Normal builds use the prebuilt
banks. To check the initial selection and linked audio playback routines,
run `python3 tests/menu-audio.py /path/to/xmenu.dat` with Unicorn installed.
