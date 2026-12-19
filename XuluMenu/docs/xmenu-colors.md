# XMenu theme colors in XuluMenu

## Try a theme without replacing the original

Create `DSYSTEM/THEMES/Blue/` on the N-Card. Put `GLOBAL.INI` in that
folder. Add `C_FILE.BMP` for the upper screen and `DESKTOP.BMP` for the
touchscreen if desired. Use 256 × 192 uncompressed 8-bit indexed or
24-bit BMPs for stock compatibility. Missing images use built-in artwork.

Press START, highlight **Theme**, choose **Blue** with Left or Right and
press A for a preview. Press a key to leave the preview. START saves the
selection in `DSYSTEM/XULU.INI`. B in Settings cancels changes.
Without a saved Theme key, XuluMenu tries `DSYSTEM/THEMES/Default/` first.
If no assets load, the browser uses **Built-in**. An explicit empty
`Theme=` keeps the legacy **DSYSTEM** selection.
The **DSYSTEM** option loads the files directly under `DSYSTEM/`.
**Built-in** ignores external skin files.

## Custom icons

Put any of these optional XuluMenu extensions beside the theme's GLOBAL.INI.
They also work in a theme folder on their own. The DSYSTEM option reads
them directly from DSYSTEM. Built-in ignores them.

| File | Used for | If missing or invalid |
| --- | --- | --- |
| `FOLDER.BIN` | Directories | Gold folder |
| `PLACEHOLDER.BIN` | Files with no banner | Document |
| `INVALID.BIN` | Damaged or unsupported banners | PLACEHOLDER.BIN, then the warning cartridge |

Use a raw DS or DSi banner starting at byte zero, including its version
and checksums. A standalone bitmap or a complete ROM will fail validation.
A version 1 banner is 2,112 bytes. An animated version 0x0103 banner is
9,152 bytes. Palette index zero is transparent. The browser takes only
the artwork and keeps the original filename, type and status.

The list uses the 32×32 icon and the top preview doubles it to 64×64.
A broken animation falls back to the valid static image. Turn off
Animations to keep the first frame still. All folders share one animation.
Reopen the browser after editing a theme to reload its icons.

## Alternating touchscreen backgrounds

For XuluMenu, put `DESKTOP2.BMP` next to `DESKTOP.BMP` in the same theme
folder. No INI setting is needed. Use the same 256×192 uncompressed bitmap
format for both files. In Settings, preview the theme with A, then use
Left or Right to compare the two backgrounds. B leaves the preview.

The browser starts each folder with the primary image and switches on
each page turn in either direction. The list slides with its background
while the header, footer and scrollbar stay in place. Both images use
the same color settings. Original XMenu does not require this extra file.

## Why some bars look transparent

XMenu uses the pixels already in the wallpaper. There is no separate
alpha percentage in these INI fields. For each red, green and blue
channel, subtract color 2, clamp to zero, then add color 1 and clamp to 31.

    output = min(31, max(0, background - color2) + color1)

For example, on a pixel with RGB (12, 20, 28), the starter header
subtracts (25, 25, 0) and adds (0, 0, 15). The result is (0, 0, 31).
That part of the bar is solid blue. To reveal the original background,
set both colors to (0, 0, 0). To darken the wallpaper without forcing
a specific hue, try color 1 at (0, 0, 0) and color 2 at (5, 5, 5).

The built-in XuluMenu theme has separate styling. Its upper bars and
title panel blend the tint with the background. The title panel has
six pixels of padding at each end vertically and grows from 28 to 76
pixels in 16-pixel increments. Imported themes keep their own upper
artwork behind the title. A rectangle painted into a BMP stays visible.

## Section reference

Use plain text with one decimal channel per line, from 0 to 31. Each
section uses R, G and B unless otherwise shown. Use a semicolon for
comments. Avoid duplicate keys. XuluMenu keeps the first valid value.

| Section | Starter file RGB | Effect |
| --- | --- | --- |
| MSGCOLOR | 31, 31, 31 | Browser text and launch messages |
| HEADCOLOR1 | 0, 0, 15 | Header addition |
| HEADCOLOR2 | 25, 25, 0 | Header subtraction |
| BOTTCOLOR1 | 0, 0, 15 | Footer addition |
| BOTTCOLOR2 | 25, 25, 0 | Footer subtraction |
| BOXCOLOR | 16, 16, 16 | Brightness added to the selection outline |
| SCROCOLOR1 | 0, 8, 0 | First scrollbar addition setting |
| SCROCOLOR2 | 8, 0, 8 | Second setting for the same slot |
| SCROCOLOR3 | 25, 0, 0 | Third setting for the same slot |
| WAITICO | See below | Eight cycling dots and a fixed center |

The starter XMenu reads the three SCROCOLOR sections in numeric order
into the same RGB slot. The last supplied value for each channel wins.
For predictable results set all three to the same triplet. The track
subtracts (8, 0, 8) then adds the resulting slot. The thumb adds
(25, 0, 0) to the track. The brief moving highlight is a XuluMenu effect.

WAITICO uses R1, G1, B1 through R9, G9, B9. The outer positions start
at the top left and run clockwise. The ninth is the center. The starter
uses 0, 3, 6, 9, 12, 15, 18, 21 for both red and green on the outer dots,
with blue fixed at 31. The center is (6, 6, 31).

## Example GLOBAL.INI

This example uses white text and slightly darker bars. The header example
leaves more of the wallpaper visible than the stock blue setting.

```ini
[MSGCOLOR]
R=31
G=31
B=31

[HEADCOLOR1]
R=0
G=0
B=0

[HEADCOLOR2]
R=5
G=5
B=5

[BOTTCOLOR1]
R=0
G=0
B=0

[BOTTCOLOR2]
R=7
G=7
B=7

[BOXCOLOR]
R=6
G=18
B=20

[WAITICO]
; Change the center dot to white
R9=31
G9=31
B9=31
```

## Test the example

Save the INI block above as plain text in `DSYSTEM/THEMES/Slate/GLOBAL.INI`.
Use copies of the starter C_FILE.BMP and DESKTOP.BMP. A wallpaper pixel
with channels (12, 20, 28) becomes (7, 15, 23) in the header and
(5, 13, 21) in the footer. The center loading dot should be white.
In XuluMenu, add a different DESKTOP2.BMP to exercise page changes.
Leave the original skin untouched and use **B** to cancel the preview.

The comparison test reads this page's INI block directly. It checks the
18 color values, both decoded images and three shaded panels against
the stock ARM9 routines. Run the browser tests as well for transparent
icons, corrupt banner fallbacks and animated folder art.

## Verification

The comparison uses the stock xmenu.dat shipped with the nrioTool
starter archive. Run `python3 tests/xmenu-skin.py /path/to/nrioTool/assets/starter.zip`
to compare the starter files, embedded BMPs and a custom color fixture with
the original ARM9 routines. Other revisions may differ. Nonvisual INI keys,
external fonts and wait.bmp are outside XuluMenu's theme parser.
