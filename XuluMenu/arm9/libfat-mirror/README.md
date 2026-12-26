# Mirrored FAT support

This directory contains the allocation module and its private headers
from devkitPro libfat v1.1.5, commit fef8efe. Build with that version of
libfat and the legacy libnds toolchain described in the project README.
The module links ahead of the archive so each FAT12/16 allocation, free
and trim uses the same cache for both FATs. A packed FAT12 entry can
cross a sector boundary. Its neighboring nibble comes from the
corresponding copy. Single-table volumes use only their existing table.
FAT32 retains libfat's active-table behavior.

The change keeps future writes synchronized on clean volumes. It cannot
make two separate sector writes atomic on power loss, and never assumes
that an older mismatched copy is expendable. The host test compiles with
`cc -std=c11 tests/fat-mirror.c -o /tmp/fat-check && /tmp/fat-check`.
