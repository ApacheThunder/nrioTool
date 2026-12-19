# RC5 • 4 Mbit hardware test

Use the DSi build. Keep RC4 and back up saves. The two personal ROMs are separate from the software package. Copy BANKTEST as a new folder to the cart with nrioTool. Each NDS file needs its matching zero-byte .4MB file. Leave Zelda's files and the stock bank configuration in place. Stop on patch warnings, copy errors or verification failures.

- BADAE.NDS is Pokémon Diamond, ADAE. The generated overlay matches the stock replay with native IRQ vectors and the SRAM fix. Try a new trainer name and save when movement is enabled. After reboot, check Continue, move and save again.
- BYC2P.NDS is SimCity Creator, YC2P. Start Freeplay and save a short road. Reopen the same city, extend the road and save again. Verify both changes on the next launch.

Use RC5 for every relaunch so it can finish pending writeback. Switch between the games after the individual checks. Never overwrite existing saves to run these tests.

The ARM7 layouts are guarded by title code, WRAM size, CRC and branch targets. Stock rejected the YC2P layout in replay. RC5 handles the separate sector and block erase calls using their byte-count argument. Other SDK commands such as status register access remain unchanged. Both titles need real hardware confirmation. The automated checks ran the generated save routines with simulated storage and replayed the loader up to game entry. They did not play the games.

With the replay environment in docs/banked-ecc.md and your own files, run
python3 tests/bank-retail.py xmenu.dat BADAE.NDS BYC2P.NDS
