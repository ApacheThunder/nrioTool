# Action Replay codes in XuluMenu

Action Replay support is experimental. **Back up your save before turning on a code.** Codes can change progress permanently, even if you later switch them off. Use codes for your exact game, region and revision. Test one at a time, offline.

## Set up the game

1. Update XuluMenu using the file installer in nrioTool. An XuluDisk firmware update is optional.
2. For DS mode, put an unpacked R4 `usrcheat.dat` in `DSYSTEM` on the N-Card, or put a plain-text `.cht` beside the game. For example, `Games/Racing.nds` uses `Games/Racing.cht`. The text file takes priority. Remove or rename it to use the database again.
3. Highlight the game, press **X** for Game Info, then **Y** for AR codes. Pressing Y directly in the browser still toggles a favorite.
4. Use D-pad Up/Down to move and Left/Right to page. Press **A** to toggle a code and **Start** to save. **B** cancels unsaved changes. **Select** clears the list of enabled codes. Press **Start** to keep that change.
5. Keep DS and DSi lists separate. Choose a launch mode in Game Info and press **A** to save it before editing that mode’s codes.

## Native DSi mode

Launch `xulumenu.dsi` in DSi mode. For a compatible DSi-enhanced retail game with the SDK5 4 Mbit save adapter, place a plain-text `.dsi.cht` file next to the game. For example, `Games/Racing.nds` uses `Games/Racing.dsi.cht`. Press **X → Y** and confirm the picker says **DSi codes**. Toggle with **A** and save with **Start**. Use **Select → Start** to clear the DSi list.

Use codes verified for the exact DSi memory layout. Addresses can change between modes. DS text files, `usrcheat.dat` and saved DS selections never enable DSi codes. The DSi path has its own `AT*.CFG` selection files and still uses `.dsi.SAV`. Do not force the 4 Mbit setting just to obtain cheat support.

A code marked **N/A** uses an unsupported operation or exceeds a limit. All codes start off. In a single-choice folder, turning on a second item clears the previous one. The counter includes one reset line per selected item.

## Paste your own codes

Save as plain text. A leading UTF-8 byte order mark is accepted. Start each code with a name in square brackets. Put two eight-digit hexadecimal words on each following line. Blank lines and comments starting with `#`, `;` or `//` are allowed. The sample is a register reset for testing the picker. It does not change game memory.

```text
[Picker test - no game effect]
D2000000 00000000
```

XuluMenu leaves the database and ROM alone. It stores selections in an `AR*.CFG` file in `DSYSTEM`, keyed to the game code, header checksum and code list. If a list changes, review and save your choices again. If the game fails to launch, disable codes with **X → Y → Select → Start**. If you cannot open that list, temporarily move the corresponding AR settings file out of DSYSTEM, keeping a backup.

## Compatibility and limits

- DS retail games and compatible DSi-enhanced games. The loader checks two ARM7 startup patterns and the game's relocation ranges. Unrecognized layouts stay on the standard launch path. Homebrew and DSi-exclusive titles have no AR handler.
- The ARM7 handler runs on enabled VBlank interrupts. Games that replace the handler, use a different interrupt scheme, or rely on ARM9-cached data may ignore codes. Never assume that a parsed code works in every game.
- The supported subset includes 8/16/32-bit writes, comparisons, masked button tests, pointer and offset operations, one loop level, data-register operations and bounded block transfers. Runtime writes are confined to `0x02000000–0x0237FFFF`. Arbitrary assembly, C-type extensions, direct hardware writes, encrypted lists and master-code hooks are unsupported.
- A selection has room for 128 lines including separators. The catalog is limited to 1,024 items and 8,192 raw lines per game, with a 512 KiB database record limit. Use a smaller text list if a record is too large.
- DS mode uses the main-memory interval `0x023FB000–0x023FBFFF`. This is separate from the save worker and handoff area. Compatibility with games that reuse this memory needs hardware testing.

## Local checks

Run `sh tests/cheats.sh` for parser and selection checks. Optional arguments are local game files for read-only startup inspection. After a split build, run `python3 tests/cheat-stage.py`, `python3 tests/cheat-boot.py` and `python3 tests/cheat-runtime.py` with Unicorn available. The tests simulate ARM9 selection, both DS handoffs, VBlank, button activation, memory operations and return to the original handler. They do not certify gameplay on a console.

Format references include the [ARDS code type reference](https://doc.kodewerx.org/hacking_nds.html) and [R4 database reader](https://github.com/DS-Homebrew/TWiLightMenu/blob/master/romsel_dsimenutheme/arm9/source/cheat.cpp).

## Virtual cartridge verification

The N-Card emulator's `tools/ncard/ar-test.sh` exercises the picker and
stores on a disposable Diamond cartridge. Run it with a new output folder,
xmenu.dat, xulumenu.dsi, stock XMENU.BAK, an ADAE game and a 512 KiB save,
in that order. Check the enabled and disabled screenshots and the ARM7 trace.
If saving the selection fails, A returns to the edited list and B cancels.


## Native verification

The SDK5 heap initializer clears high RAM during startup. The ARM7 adapter reserves one additional 4 KiB page at `0x02FD6000` and installs the engine after that clear. It keeps the original handler until the staged list and copied engine pass the integrity check. The save worker retains its existing allocation. The runtime uses enabled VBlank interrupts only.

Run `python3 tests/cheat-runtime.py --dsi` for the native interpreter checks. The bank replay exercises heap reservation, missing VRAM, damaged payload rejection and save operations. Regenerate the small ARM7 trampoline with `python3 cheats/generate-reserve.py` after editing its assembly.

For an emulator replay use a separate virtual cart, your own compatible game
and a backup of its save. The linked native test used the Italian White
revision with a matching 512 KiB DS save and DSi save. In this test the
emulator needed the console's system files. The built-in BIOS run stalled
before the main menu with codes enabled and disabled.

Run `python3 tests/fresh-native.py STOCK_MENU GAME DS_SAVE DSI_SAVE` to
check the initial overlay case with your own matching files. The host test
operates in a temporary directory. The menu permits a missing SYSTEM.SDB
for this case only after it verifies both registered banks are initialized
and empty. It still checks trainer ownership and both complete saves before
writing the overlay or restoring the banks.
