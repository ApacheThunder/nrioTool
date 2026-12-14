# Linked NRIO driver

This snapshot of the portable C NRIO driver was adapted from
[DLDI REA Decomp at `a72ea45`](https://github.com/nextcode4u/DLDI-REA-Decomp/tree/a72ea45/n-card/blocksds/source)
for nrioTool and reused here. It has no external checkout dependency. The
standalone DLDI header and division shim are omitted because this code is
linked directly into ARM9 and devkitARM supplies the runtime.

The file browser and generic homebrew loader still use the normal DLDI.
Native retail launch uses this linked instance on ARM9 to resolve FAT
sectors to physical NAND and publish the retail redirect table. The slot
and bounds checks live in `arm9/source/native/`. This driver instance
does not replace the FAT mount or the external DLDI binary. Its state
uses zero-initialized DTCM, and the link checks the stack margin.
