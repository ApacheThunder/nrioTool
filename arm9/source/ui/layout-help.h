#pragma once

/* Seven rows fit on each operation panel. A missing map by itself is not
   evidence that the cart has a legacy filesystem. */
#define NRIO_LAYOUT_HELP \
    "Use the uDisk 1.45 layout.\n" \
    "#Older carts\n" \
    "Back up files and saves to SD.\n" \
    "Upgrade to uDisk 1.45 or\n" \
    "install XuluDisk if supported.\n" \
    "Then format if old FAT remains.\n" \
    "!Format erases files and saves."

#define NRIO_MENU_NO_MAP \
    "No usable FAT map.\n" \
    "Run Check Cart first.\n" \
    "Back up files and saves to SD.\n" \
    "Older carts need uDisk 1.45\n" \
    "or XuluDisk, then a format\n" \
    "if the old layout remains.\n" \
    "!Format erases files and saves."

#define NRIO_DISK_NO_MAP \
    "Cannot verify cart saves.\n" \
    "Back up files and saves to SD.\n" \
    "For an unfamiliar layout, try\n" \
    "XuluDisk Manager >\n" \
    "Manual XuluDisk review.\n" \
    "Requires uDisk 1.45 layout.\n" \
    "!Format erases files and saves."

// Keep the target in the first of the seven visible rows on both pages.
#define NRIO_TARGET_ROW "Target CRC\t%08lX\n"

#define NRIO_LEGACY_CONFIRM \
    NRIO_TARGET_ROW \
    "Save status unknown.\n" \
    "Verify files and saves on SD.\n" \
    "Format old FAT after install.\n" \
    "!Format erases files and saves.\n" \
    "#Firmware backup\n%s"

#define NRIO_LEGACY_DONE \
    "XuluDisk verified.\n" \
    "Legacy FAT needs formatting.\n" \
    "Verify files and saves on SD.\n" \
    "!Format erases files and saves.\n" \
    "uDisk setup > Quick Format\n" \
    "Then install XuluMenu and\n" \
    "restore games and saves."

#define NRIO_LEGACY_REVIEW \
    NRIO_TARGET_ROW "DS-Linker 1.23O\n" \
    "Blocks checked\t%lu\n" \
    "Needs uDisk 1.45 layout.\n" \
    "Back up files and saves first.\n" \
    "Format old FAT after install.\n" \
    "!Format erases files and saves."

#define NRIO_DISK_INSTALLED \
    NRIO_XULUDISK_LABEL "\n" \
    "Already installed and verified.\n" \
    "Run Check Cart. If old FAT\n" \
    "remains, verify your backups\n" \
    "before Quick Format 64 KiB.\n" \
    "!Format erases files and saves.\n" \
    "Skip if uDisk 1.45 FAT works."
