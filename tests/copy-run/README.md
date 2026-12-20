# CopyRun

From the nrioTool project root run `bash tests/copy-run/build.sh --host`
to exercise the copier in a temporary folder. With devkitARM, libnds,
libfat and ndstool installed, omit `--host` to build CopyRun.nds as well.
On Linux with mount privileges, `unshare -m --propagation private bash tests/copy-run/fat.sh`
runs two trials on a disposable FAT32 volume and checks both copies after remounting.

Start CopyRun.nds in DSi mode from the SD. Press **A** to run or **B** to
cancel before starting. Keep power connected and leave the card inserted
until the result screen. The program simulates interruptions internally.
It allocates the first unused folder from `sd:/COPY000` to `sd:/COPY999`.
It needs about 4 MiB free during the test. The source, destination and
per-stage report remain in that folder on success.

The test runs the browser transfer implementation with a generated
1,114,159-byte source. It redirects the cart destination into the new SD
folder. It tests cancellation at 1 MiB, resuming after reopening the
filesystem on DSi, transient errors and short writes, bounded retry
failure, repair with a second verification pass, canceled verification
and failed replacement with rollback. The report records the last
transfer in each stage. Write counts include full-size chunks only.

This exercises SD file operations and simulated failures. It does not
access Slot-1, test physical power loss, exercise the cart's B7 observer
or measure N-Card NAND reliability.
