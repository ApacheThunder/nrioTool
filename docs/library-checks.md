# Library checks

Open Check Cart and press X on the first page to export the library.
The scan opens the N-Card read-only. Press B to cancel. A verified
LIBnnn.CSV on SD contains IDs and technical fields without paths or
save contents. An ERR report means the scan did not complete. The limit
is 512 entries per cart report.

The summary counts incomplete DSi images and save conflicts. ARM9i and
ARM7i are checked separately for missing ranges, blank data and repeating
4 KiB pages. An animated banner does not prove those programs are present.
Use File Browser, select an NDS file and choose Check ROM launch to see both
results. Missing DSi data stops the full scan early. NTR means the DS
segments fit and the header permits a DS route. This does not verify
physical mapping or the large-game profile. DSi-only games have no fallback.

A conflicting database contains different valid selectors for one ID.
The first valid entry wins unless an empty .4MB marker overrides it.
Nonempty markers are flagged and ignored. A marker can affect another
game with the same basename. Do not change a save type without a backup.

Use XuluMenu's tools/library_review.py for either the old or new CSV.
Use tools/library_matrix.py for a read-only desktop library scan. The
desktop report distinguishes raw file checks, actual compiled selector
tests, database evidence and previous gameplay results. It does not run
a game or test its persistence.
