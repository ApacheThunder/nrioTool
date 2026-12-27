# Action Replay codes in XuluMenu

Action Replay support is experimental. **Back up your save before turning on a code.** Codes can change progress permanently, even if you later switch them off. Use codes for your exact game, region and revision. Test one at a time, offline.

[Dual-map games](dual-map.md) use the DS selection even when launched from the DSi SD. Test with codes disabled first.

## Set up the game

1. Update XuluMenu using the file installer in nrioTool. An XuluDisk firmware update is optional.
2. Put one unpacked R4 database at `DSYSTEM/usercheat.dat` on the N-Card. The standard spelling `DSYSTEM/usrcheat.dat` also works. If both files exist, XuluMenu reads `usercheat.dat` first. No files are needed beside the games.
3. Highlight a game, press **X** for Game Info, then **Y** for Action Replay. Check the DS or DSi heading. XuluMenu matches the game code and header checksum to find the correct revision.
4. Use Up/Down to move and Left/Right to page. Press **A** to toggle a code and **Start** to remember your selections. **B** cancels changes. **Select** clears the list. Press **Start** to save that change.

**X** opens the folder list. Choose a database folder, all codes, available codes, enabled codes or ungrouped codes. Opening a folder clears the search. In a filtered view, **B** returns to the full list before leaving the picker. Changes stay in memory until you press **Start**.

**Y** opens a D-pad keyboard. Use **A** to type, **B** to erase, **Select** to clear, **X** to cancel and **Start** to search. The underscore key enters a space. Search checks names, folders and notes across the whole title, ignoring ASCII case. Pressing **Select** in the code list clears selections across the entire title, including hidden rows.

Unsupported codes appear as **N/A**. Highlight one to see why, or choose **X → Available codes** to hide them. In a single-choice folder, selecting another item clears the previous one. The counter includes one reset line per selected item.

## Where selections are stored

XuluMenu keeps the database and game files unchanged. It saves on/off choices under `DSYSTEM` in `AR*.CFG` for DS mode and `AT*.CFG` for native DSi mode. Two copies of the same game with the same header share selections in a given mode. If the matching list changes, review your choices and save again. If a game will not launch, use **X → Y → Select → Start** to disable its codes.

## Native DSi mode

Launch `xulumenu.dsi` in DSi mode. Compatible DSi-enhanced titles with the SDK5 4 Mbit save adapter can use the same database. DS selections never carry over automatically. The R4 database matches the title, but cannot establish whether a code uses the correct DSi memory addresses. Only enable codes verified for the selected mode. Do not force a different save type to enable cheats.

## Compatibility and limits

- DS retail games and compatible DSi-enhanced games. The loader checks two ARM7 startup patterns and the game's relocation ranges. Unrecognized layouts stay on the standard launch path. Homebrew and DSi-exclusive titles have no AR handler.
- The ARM7 handler runs on enabled VBlank interrupts. Games that replace the handler, use a different interrupt scheme, or rely on ARM9-cached data may ignore codes. Never assume that a parsed code works in every game.
- The supported subset includes 8/16/32-bit writes, comparisons, masked button tests, pointer and offset operations, one loop level, data-register operations and bounded block transfers. Runtime writes are confined to `0x02000000–0x0237FFFF`. Arbitrary assembly, C-type extensions, direct hardware writes, encrypted lists and master-code hooks are unsupported.
- A selection has room for 128 lines including separators. The catalog is limited to 1,024 items and 8,192 raw lines per game, with a 512 KiB database record limit. Use a database with fewer codes for that title if its record is too large.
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
