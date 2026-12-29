#pragma once

extern "C" {
#include "recovery/region-recovery.h"
}

namespace guided {
inline const char *backupText(nrio_setup_target target, bool mounted, bool manual) {
    if (manual) return
        "!Check Cart needs attention\n"
        "Check the report for errors\n"
        "or startup overrides first.\n"
        "Copy readable files to SD.\n"
        "Keep a save snapshot and\n"
        "a recovery bundle.\n"
        "Next: manual setup.";
    if (mounted) return
        "#Compatible filesystem\n"
        "Keep the current firmware.\n"
        "No format needed.\n"
        "Copy games and saves to SD.\n"
        "Review pending saves next.\n"
        "#Next\nCheck game maps and menu.";
    if (target==NRIO_SETUP_UNKNOWN) return
        "!Unverified layout\n"
        "A missing map can mean\n"
        "damage or older firmware.\n"
        "Copy readable files to SD.\n"
        "Keep a save snapshot and\n"
        "a recovery bundle.\n"
        "Next: manual setup.";
    return
        "#No compatible FAT map\n"
        "Copy games and saves to SD.\n"
        "Take a save snapshot and\n"
        "export a recovery bundle.\n"
        "Verify the backups on PC.\n"
        "!Formatting erases cart data.\n"
        "Exit to check your copies.";
}

constexpr const char *manualText =
    "#Manual setup\n"
    "Use recovery for boot damage.\n"
    "Review the firmware area\n"
    "before installing XuluDisk.\n"
    "Each tool checks the cart.\n"
    "!Format erases files and saves.\n"
    "Never format to test a mount.";
constexpr const char *manualDiskText =
    "#Manual XuluDisk install\n"
    "Replaces hidden firmware.\n"
    "Compatibility is unproven.\n"
    "Verify backups on a PC first.\n"
    "Keep power connected.\n"
    "The installer saves each block\n"
    "before asking you to write.";

inline const char *stepText(nrio_setup_target target) {
    switch (target) {
    case NRIO_SETUP_PATCH: return
        "#Older firmware\n"
        "Stock safe mode detected.\n"
        "Review the DSi patch first.\n"
        "This rewrites block 0.\n"
        "Keep power connected.\n"
        "Setup rechecks the cart\n"
        "after a verified patch.";
    case NRIO_SETUP_LINKER: return
        "#Legacy DS-Linker\n"
        "Review XuluDisk support.\n"
        "It replaces hidden firmware.\n"
        "It leaves legacy FAT in place.\n"
        "Format after installation.\n"
        "!Format erases files and saves.";
    case NRIO_SETUP_STOCK: return
        "#Older uDisk detected\n"
        "Review the uDisk 1.45 update.\n"
        "The installer verifies support\n"
        "before offering a write.\n"
        "Format old FAT after install.\n"
        "!Format erases files and saves.";
    case NRIO_SETUP_FORMAT: return
        "#Firmware ready\n"
        "No compatible map found.\n"
        "Only format a known legacy\n"
        "or empty filesystem.\n"
        "!Format erases files and saves.\n"
        "If files went missing, exit\n"
        "and recover them first.";
    default: return "Stop and run Check Cart.";
    }
}
constexpr const char *mapText =
    "#Old data in game map space\n"
    "Games need room for maps.\n"
    "Back up old blocks to SD,\n"
    "then review before clearing.\n"
    "Current games and saves stay.\n"
    "No format needed.";
constexpr const char *installText =
    "#Filesystem ready\n"
    "Install or update xmenu.dat.\n"
    "Keep the current firmware.\n"
    "The installer checks saves\n"
    "and backs up stock XMenu.\n"
    "After verification, restore\n"
    "files from SD if needed.";
constexpr const char *deferredText =
    "#Menu and game maps ready\n"
    "!Game save still pending\n"
    "Keep the save and its backup.\n"
    "Do not overwrite save files.\n"
    "Recover the pending save\n"
    "before playing another game.";
constexpr const char *restoreText =
    "#Menu and game maps ready\n"
    "Use L/R to switch drives.\n"
    "Copy games and saves from SD.\n"
    "Keep the new xmenu.dat.\n"
    "Skip old updaters and launch\n"
    "overrides. Then power off\n"
    "and test a normal boot.";
}
