# In-app NRIO filesystem driver

This is the portable C NRIO filesystem driver from [DLDI REA Decomp at `a72ea45`](https://github.com/nextcode4u/DLDI-REA-Decomp/tree/a72ea45/n-card/blocksds/source), linked into nrioTool for the explicit `cart:/` mount and its sector tools. It does not replace the DLDI slot used by launchers, and it does not handle physical NAND recovery.

The driver snapshot needs no external checkout. It omits the standalone DLDI binary header and division shim because devkitARM supplies the runtime. Driver code is built into `*.itcm.o` objects so the standard ARM9 linker puts it in ITCM. State lives in zero-initialized DTCM via `DTCM_BSS`. The linker checks that at least 4 KiB remains below the system stack pointer. Only ARM9 accesses this workspace.

The adapter in `../source/cart/cart-dldi.c` owns the single driver instance. It blocks I/O after a detected cart removal, and a diagnostic mount cannot write. Shutdown invalidates the live map without touching NAND. Startup rebuilds the map on the next mount.

The earlier linked-driver benchmark showed its clearest improvement on 512-byte sequential writes. That result does not measure nrioTool's file browser or USB throughput.

## Shared code

The common headers and ECC utilities include the corresponding files
under XuluMenu/arm9/nrio-driver. The remaining common C sources keep
local includes for the instrumented bus, state and timing code. All 19
pairs in tools/shared-driver.txt are checked by tools/package-xulu.py.
Run python3 tests/shared-driver.py to check drift before packaging.
