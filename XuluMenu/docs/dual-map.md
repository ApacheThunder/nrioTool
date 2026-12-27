# Experimental dual maps for large DS games

A normal N-Card game table covers 256 MiB. This build supports selected Black 2 and White 2 images up to 512 MiB by switching between two normal tables. It uses DS mode on both launcher routes. The feature does not require a firmware update.

## Before testing

1. Back up saves and finish any pending writeback with your current menu. Keep your working launcher available. Use a backed-up test card. This build can erase and republish game tables and write saves.
2. Use a copy that retains all required data. The loader checks the header, ARM9 revision, ARM7 layout and tail before preparing this game's save. Game Info shows the candidate route. Final validation happens at launch.
3. Use Flash 4 Mbit and retain the stock resources in DSYSTEM/XMENU.BAK. A standalone launch still uses the N-Card for game and save storage.
4. Try the game first with cheats off. Save, let the write finish, restart the same menu, then verify Continue loads the same place. Keep power connected during mapping and save writes.
5. For codes, use DSYSTEM/usercheat.dat or DSYSTEM/usrcheat.dat. Highlight the game, press X then Y, toggle one DS code with A and press Start. Existing per-game DS selections apply. No .cht files are required.

If mapping fails, preserve the game and save, photograph the message and power off. Do not format the card or erase map blocks manually. Never force a launch after a bank verification error.

## Coverage

The six revision-zero game IDs are IREO, IRDO, IREF, IRDF, IREI and IRDI. Six additional header and ARM9 combinations share these layouts. A matching ID alone does not qualify a file. NAND-save games, native DSi play for dual maps and unknown large layouts are outside this feature.

English Black 2 saved and reloaded in the N-Card emulator with an instrumented Action Replay test. It also reloaded through the DS menu with just one usable 256 KiB map block. English White 2 and trimmed French Black 2 and Italian White 2 reached the introduction. These are early-game tests. The other layouts passed file checks only.

A physical N-Card passed switching, armed DMA and interrupt testing. MapProbe11 reported a pass on all four high entries with the two tables in the same erase block. The game itself, simultaneous ARM7 save traffic and individual cheat codes still need physical validation. Additional game read sites were observed outside the common SDK handler.

## Implementation and testing

The ARM9 mapper uses retired startup code. The ARM7 cheat engine reserves a separate page before the SDK clears its heap. The interpreter rejects direct and computed writes into mapper state, the command hook and runtime. A failed in-game switch can still stop execution.

The launcher prefers distinct map blocks. When just one validated 256 KiB block is available, both tables use its standard slots 128 KiB apart. It reads back both before handoff. An interrupted publication can require rebuilding the map. It is not atomic.

The first 32 KiB of the upper bank uses the last two entries of its window. Full images require three identical final chunks. Shorter images must leave at least three full unused chunks and pass the shared padding checks. Seven mapped reads check both tables against the actual NAND data before starting the game.
