# Starter files

`starter.zip` contains the stock uDisk 1.45 payload, `xmenu.dat`, and four
`DSYSTEM` defaults extracted unchanged from the original nrioTool
`nrio_basicimage_1995712_16g.img` at upstream commit
`4cf70ae13f908e2391cd608f833699d711a7d92a`. Its source image had SHA-256
`c3ad059df41a548ced4ad58623e7eb7f3aa78bd0ab3b17be26c1006aeda44497`.

This is a build input only. The build compresses the separate files into
the existing RAM-resident asset bundle alongside the XuluMenu
size and CRC manifest. Both XuluMenu images are stored in NitroFS. No sector image or separate ZIP is needed
when running nrioTool, including on DS Lite.

The build also expands the tracked XuluMenu `arm9/binaries/stage2.srl`
(LZ10) into a separate resident asset for direct-boot conversion. The
packer checks the compressed SHA-256 and expanded CRC32. The converter
removes the reference to the omitted banner, checks the three original ARM7 records,
then prepares the dual-signal wait loop and DSi relocation in RAM. No cartridge
dump or user-supplied firmware is added to the build.

After building, run `NRIO_TEST_DSI=1 sh tests/xuludisk-recovery.sh --bundled nrioTool.nds`
from the repository root to test the embedded firmware on disposable images.
