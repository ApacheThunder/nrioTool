#pragma once
#include "xulu-file-install.h"

namespace filemenu
{
constexpr const char *restoreNew = "cart:/STOCK.NEW";
constexpr const char *restoreTemp = "cart:/STOCK.TMP";
constexpr const char *restoreOld = "cart:/XULU.RBK";
constexpr const char *rollbackTemp = "sd:/nrioFiles/XRB.TMP";

struct RestorePlan {
    nrio_file_id stockId, menuId;
    const char *from;
    char rollback[48];
    bool resume;
    bool finishOnly;
};

inline bool saveIdle()
{
    constexpr const char *record = "cart:/DSYSTEM/LASTSAVE.SDB";
    if (present("cart:/DSYSTEM/LASTSAVE.SDB.xulu-new") ||
        present("cart:/DSYSTEM/LASTSAVE.SDB.xulu-old"))
        return false;
    const int found = present(record);
    if (found != 1)
        return found == 0;
    // Stock may leave an empty file or precisely one zero sector on completion.
    FILE *f = fopen(record, "rb");
    if (!f)
        return false;
    unsigned n = 0;
    int ch;
    while (n <= 512 && (ch = fgetc(f)) == 0)
        ++n;
    bool ok = (n == 0 || n == 512) && feof(f) && !ferror(f);
    return !fclose(f) && ok;
}

inline bool otherTransaction()
{
    return present(previous) || present(staged) || present("cart:/XULU.TMP") ||
           present("cart:/DSYSTEM/BANKNEW.TMP");
}

// Match complete images, including the boot code outside the three
// resources used for bank support. Never infer the version from a name.
inline bool identifyStock(const char *path, nrio_file_id bundled, nrio_file_id &found)
{
    nrio_file_id actual{};
    if (!nrio_file_identify(path, limit, &actual)) return false;
    if (!same(actual, bundled)) {
        const bool archived =
            (actual.bytes == 0x140000 && (actual.crc == 0x1dc78c29 || actual.crc == 0xeb9a248c)) ||
            (actual.bytes == 0x100000 && (actual.crc == 0xb20bc417 || actual.crc == 0x721c4854));
        if (!archived || !stock(path)) return false;
    }
    found = actual;
    return true;
}

// No changes during review. Only accept a backup matching the complete
// supported stock build. The resource signature alone does not cover boot code.
inline const char *reviewRestore(RestorePlan &plan)
{
    plan = {};
    if (!nrio_asset_info(NRIO_ASSET_XMENU, &plan.stockId.bytes, &plan.stockId.crc))
        return "Stock reference unavailable.";
    const int found = present(live);
    if (found < 0)
        return "Cannot read xmenu.dat.";
    // Power can fail after publication but before the final remount.
    // Only offer cleanup for a verified pair of rollback copies.
    const nrio_file_id bundled = plan.stockId;
    plan.finishOnly = found && identifyStock(live, bundled, plan.stockId);
    if (plan.finishOnly && present(restoreOld) == 0)
        return "Stock XMenu already installed.";
    if (!saveIdle())
        return "Pending save or journal error.\nFinish save in XuluMenu first.";
    if (otherTransaction())
        return "Other update files found.\nKeep files and check cart.";
    const int cart = present(backup), sd = present(sdBackup);
    if (cart < 0 || sd < 0)
        return "Cannot check XMENU.BAK.";
    if (!cart && !sd)
        return "No stock XMENU.BAK found.";
    plan.from = cart ? backup : sdBackup;
    nrio_file_id sourceId{};
    if (!identifyStock(plan.from, bundled, sourceId) ||
        (plan.finishOnly && !same(sourceId, plan.stockId)) ||
        (cart && sd && !nrio_file_matches(sdBackup, sourceId)))
        return "Stock backup mismatch.\nKeep both copies.";
    plan.stockId = sourceId;

    int old = present(restoreOld), next = present(restoreNew);
    if (old < 0 || next < 0 || present(restoreTemp))
        return "Check STOCK.TMP / XULU.RBK.";
    if (next && !nrio_file_matches(restoreNew, plan.stockId))
        return "Unknown STOCK.NEW kept.";
    if (!found && !(old && next))
        return "Missing xmenu.dat.\nNo verified swap to resume.";
    if (plan.finishOnly && (!old || next))
        return "Check STOCK.NEW / XULU.RBK.";
    if (found && old && !plan.finishOnly)
        return "Existing XULU.RBK kept.\nCheck interrupted restore.";
    plan.resume = !found;
    const char *installed = plan.resume || plan.finishOnly ? restoreOld : live;
    if (!nrio_file_identify(installed, limit, &plan.menuId) || !xulu(installed, plan.menuId.bytes))
        return "Unknown menu kept.";
    snprintf(plan.rollback, sizeof plan.rollback, "sd:/nrioFiles/%08lX.XUL",
             (unsigned long)plan.menuId.crc);
    int saved = present(plan.rollback);
    if (saved < 0 || (saved && !nrio_file_matches(plan.rollback, plan.menuId)) ||
        ((plan.resume || plan.finishOnly) && !saved) || present(rollbackTemp))
        return "Check SD rollback files.";
    return nullptr;
}

inline const char *undoRestore(const RestorePlan &plan, bool published)
{
    // Never move a published file aside before finding a verified way back.
    if (!nrio_file_matches(restoreOld, plan.menuId))
        return "Check xmenu.dat and XULU.RBK.";
    if (published && (present(restoreNew) != 0 || rename(live, restoreNew)))
        return "Check xmenu.dat and XULU.RBK.";
    if (present(live) != 0 || rename(restoreOld, live) || !nrio_file_matches(live, plan.menuId))
        return "Keep XULU.RBK and SD backup.\nDo not boot the cart.";
    return "Restore failed.\nXuluMenu reinstated.";
}

// Called only after confirmation and a fresh mount. No changes to the
// firmware, database, save journal, settings, or autoboot overrides.
inline const char *restoreStock(const RestorePlan &approved)
{
    RestorePlan plan{};
    if (auto stop = reviewRestore(plan))
        return stop;
    if (!same(approved.menuId, plan.menuId) || !same(approved.stockId, plan.stockId) ||
        approved.resume != plan.resume || approved.finishOnly != plan.finishOnly ||
        approved.from != plan.from)
        return "Menu or backup changed.";
    if (plan.finishOnly) return nullptr;
    if (!plan.resume) {
        showStep("Preserving XuluMenu on SD...");
        if (!directory("sd:/nrioFiles") ||
            (!present(plan.rollback) &&
             nrio_copy_new_file(live, plan.rollback, rollbackTemp, plan.menuId) != NRIO_FILE_OK) ||
            !nrio_file_matches(plan.rollback, plan.menuId))
            return "Cannot verify SD rollback.";
        showStep("Staging stock XMenu...");
        if (!present(restoreNew) &&
            nrio_copy_new_file(plan.from, restoreNew, restoreTemp, plan.stockId) != NRIO_FILE_OK)
            return "Cannot stage stock menu.";
        if (!nrio_file_matches(restoreNew, plan.stockId) || !nrio_file_matches(live, plan.menuId) ||
            !saveIdle() || otherTransaction() || present(restoreOld) || rename(live, restoreOld))
            return "Swap stopped. Check cart.";
    }
    showStep("Publishing stock XMenu...");
    // The rollback and staged image can change during the swap. Check
    // them before publication, including when resuming an earlier attempt.
    if (present(live) != 0 || !nrio_file_matches(restoreOld, plan.menuId) ||
        !nrio_file_matches(plan.rollback, plan.menuId) || !nrio_file_matches(restoreNew, plan.stockId) ||
        otherTransaction() || !saveIdle() || rename(restoreNew, live))
        return undoRestore(plan, false);
    if (!nrio_file_matches(live, plan.stockId) || !nrio_file_matches(plan.from, plan.stockId) ||
        !nrio_file_matches(plan.rollback, plan.menuId))
        return undoRestore(plan, true);
    return nullptr;
}

// Retire the temporary cart copy only after a fresh mount verifies both
// the published stock file and the independent SD rollback.
inline const char *finishRestore(const RestorePlan &plan)
{
    RestorePlan checked{};
    if (reviewRestore(checked) || !checked.finishOnly || checked.from != plan.from ||
        !same(checked.stockId, plan.stockId) || !same(checked.menuId, plan.menuId) ||
        strcmp(checked.rollback, plan.rollback))
        return "Recheck failed. Keep XULU.RBK.";
    if (unlink(restoreOld))
        return "Stock verified. XULU.RBK kept.";
    return "Stock XMenu restored. Verified.";
}
} // namespace filemenu
