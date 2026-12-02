# Stock uDisk boot.nds forwarder

The normal build is still the file browser. The `nrio-autoboot.nds`
target reuses its ARM7 loader but adds a root boot.nds then xmenu.dat
launch path. The NRAB header ID prevents a renamed copy from launching
itself. nrioTool bundles the result and installs it as autorun1.nds.

The forwarder alone uses `nrio-autoboot.dldi` so it can pass a driver to
a homebrew target with a 16 KiB DLDI reservation. It was built with plain
`make` in the BlocksDS folder at revision
`a72ea450509a95191202c1621a12a4b9c65ebf85` of
[DLDI REA Decomp](https://github.com/nextcode4u/DLDI-REA-Decomp/tree/a72ea450509a95191202c1621a12a4b9c65ebf85/n-card/blocksds).
The existing browser and nrioTool drivers are unchanged.
