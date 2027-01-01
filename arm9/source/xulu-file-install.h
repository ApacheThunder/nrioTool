#pragma once
#include "xulu-config.h"
#include "common/assets/bundle-assets.h"
extern "C" {
#include "udisk/menu/udisk-setup-io.h"
uint32_t nrio_update_crc32(uint32_t, const uint8_t *, size_t);
}

// Filesystem operations only. Never call the NAND installer or format paths.
namespace filemenu {
#ifdef ARM9
void showStep(const char *message);
#else
inline void showStep(const char *message) { puts(message); }
#endif
constexpr const char *live="cart:/xmenu.dat", *backup="cart:/DSYSTEM/XMENU.BAK";
constexpr const char *source="nitro:/xmenu.dat", *staged="cart:/XULU.NEW";
constexpr const char *previous="cart:/XULU.OLD", *sdBackup="sd:/nrioFiles/XMENU.BAK";
constexpr const char *testBoot="cart:/boot.nds", *parked="cart:/XULU.BOT";
constexpr size_t limit=0x200000;

inline int present(const char *path) {
    struct stat st;
    if (stat(path,&st)) return errno==ENOENT ? 0 : -1;
    return S_ISREG(st.st_mode) ? 1 : -1;
}
constexpr const char *overrides[]={testBoot,"cart:/udisk.nds","cart:/autorun1.nds",
                                   "cart:/autorun2.nds","cart:/autorun3.nds"};
// These describe file priority, not which hidden firmware the cart runs.
inline const char *firstBootFile(bool stockFirmware) {
    for (unsigned i=stockFirmware ? 2 : 0; i<sizeof(overrides)/sizeof(*overrides); ++i) {
        int found=present(overrides[i]);
        if (found<0) return "check failed";
        if (found) return overrides[i]+6;
    }
    int found=present(live);
    return found<0 ? "check failed" : found ? "xmenu.dat" : "none";
}
inline bool same(nrio_file_id a,nrio_file_id b) {
    return a.bytes==b.bytes && a.crc==b.crc;
}
inline bool directory(const char *path) {
    if (!mkdir(path,0777)) return true;
    struct stat st;
    return errno==EEXIST && !stat(path,&st) && S_ISDIR(st.st_mode);
}

// Match the three resources required by bank_try_patch, even on a
// differently skinned stock menu. Never treat an arbitrary .dat as stock.
inline bool stock(const char *path) {
    static const struct Part { long offset; size_t bytes; uint32_t crc; } parts[]={
        {0x4559c,0x314,0x39f3fd0c}, {0x88e50,0x1f4,0xa6926f0e}, {0x891d8,0x1960,0x8c36de51}
    };
    FILE *f=fopen(path,"rb");
    if (!f) return false;
    uint8_t buf[256];
    // Reject XuluMenu before checking resources, even if a future build
    // happens to include identical stock data at those offsets.
    if (fread(buf,1,16,f)!=16 || !memcmp(buf,"XULUMENU",8) ||
        !memcmp(buf+12,"XUFM",4) || !memcmp(buf+12,"XUTW",4)) {
        fclose(f);
        return false;
    }
    bool ok=true;
    for (const auto &part:parts) {
        if (fseek(f,part.offset,SEEK_SET)) { ok=false; break; }
        uint32_t crc=UINT32_MAX;
        for (size_t left=part.bytes;left;) {
            size_t n=left<sizeof(buf)?left:sizeof(buf);
            if (fread(buf,1,n,f)!=n) { ok=false; break; }
            crc=nrio_update_crc32(crc,buf,n);
            left-=n;
        }
        if (!ok || (crc^UINT32_MAX)!=part.crc) { ok=false; break; }
    }
    return !fclose(f) && ok;
}
// Stock 2.56 permits in-place artwork changes. Pin the entire executable,
// header, NitroFS tables, BMP headers, settings, database and padding.
// Only the checksummed v1 banner and bitmap pixels/palette may vary.
inline bool stockSkin(const char *path, size_t bytes) {
    if (bytes!=0x140000) return false;
    static constexpr struct Range { unsigned begin, end; uint32_t crc; } fixed[]={
        {0,0xd7c00,0x711832c7}, {0xd7c04,0xd7c20,0x807077e9},
        {0xd8440,0xd8636,0x52fee757}, {0xfc636,0xfc836,0xc6e01807},
        {0x120836,0x123236,0x920ab706}, {0x124636,0x140000,0x5ed9e901}
    };
    FILE *f=fopen(path,"rb");
    if (!f) return false;
    static uint8_t buf[2048];
    bool ok=true;
    for (const auto &range:fixed) {
        if (fseek(f,range.begin,SEEK_SET)) { ok=false; break; }
        uint32_t crc=UINT32_MAX;
        for (unsigned left=range.end-range.begin;left;) {
            unsigned n=left<sizeof(buf)?left:sizeof(buf);
            if (fread(buf,1,n,f)!=n) { ok=false; break; }
            crc=nrio_update_crc32(crc,buf,n);
            left-=n;
        }
        if (!ok || (crc^UINT32_MAX)!=range.crc) { ok=false; break; }
    }
    if (ok) {
        ok=!fseek(f,0xd7c00,SEEK_SET) && fread(buf,1,32,f)==32 && buf[0]==1 && !buf[1];
        unsigned expected=buf[2]|(buf[3]<<8), crc=0xffff;
        for (unsigned left=0x820;ok && left;) {
            unsigned n=left<sizeof(buf)?left:sizeof(buf);
            if (fread(buf,1,n,f)!=n) { ok=false; break; }
            for (unsigned i=0;i<n;i++) {
                crc^=buf[i];
                for (unsigned j=0;j<8;j++) crc=(crc>>1)^((crc&1)?0xa001:0);
            }
            left-=n;
        }
        ok=ok && crc==expected;
    }
    return !fclose(f) && ok;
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
        if (archived ? !stock(path) : !stockSkin(path,actual.bytes)) return false;
    }
    found = actual;
    return true;
}

constexpr const char *stockFolder = "sd:/nrioFiles/MENUS";
inline const char *stockPath(nrio_file_id id, char (&path)[48]) {
    snprintf(path,sizeof path,"%s/%08lX.BAK",stockFolder,(unsigned long)id.crc);
    return path;
}

inline bool xulu(const char *path,size_t bytes) {
    FILE *f=fopen(path,"rb");
    if (!f) return false;
    uint32_t h[0x214/4];
    bool ok=fread(h,1,sizeof(h),f)==sizeof(h);
    if (fclose(f) || !ok || memcmp(h,"XULUMENU\0\0\0\0XUFM01\2",19) || h[0x210/4]!=bytes)
        return false;
    const unsigned fields[]={0x20,0x30,0x1c0,0x1d0};
    size_t end=0x4000;
    for (unsigned offset:fields) {
        auto part=h+offset/4;
        if (part[0]<end || part[0]>=bytes || !part[3] || part[3]>bytes-part[0]) return false;
        end=part[0]+part[3];
    }
    return true;
}
inline bool bundled(void *,FILE *out) { return nrio_asset_stream(NRIO_ASSET_XMENU,out); }

// Oldest first. These are verified XuluMenu builds, not an
// ordering of CRC values. Never use the display catalog to authorize writes.
struct MenuBuild { nrio_file_id id; const char *version; };
inline constexpr MenuBuild builds[] = {
    {{407040,0x0F7D8CB5},"1.5.1-5"}, // 678c170
    {{407040,0xE0A7F85D},"1.5.1-6"}, // b64dd68
    {{407552,0x7371A45F},"1.5.1-7"}, // db8d6d7
    {{409600,0xEB7A55FA},"1.5.1-8"}, // e20c28e
    {{410624,0x8CB8B57E},"DS-mode"}, // per-title DS mode test build
    {{967680,0xC8806839},"3d606f6"}, // first verified release of the shared SDK5 menu image
    {{968704,0xA71B9D02},"HB-save"}, // 2 Mbit homebrew save support
    {{970240,0xE1B99490},"DB+288"}, // adds 288 save-type fallbacks
    {{970752,0x79837DC6},"Power"}, // stabilized charger indicator
    {{970752,0xDF458925},"Startup"}, // themed startup and save writeback
    {{971264,0x4D59E05B},"Bank check"}, // specific 4 Mbit launch failures
    {{971776,0x4F4E9A16},"Bank retry"}, // stable redundant ECC recovery
    {{971776,0xF2D937F7},"Legacy FAT"}, // bounded DSGBAFLS chains
    {{971776,0xD4363CD8},"Mirrored"}, // match stock table layout across brands
    {{972288,0xB2E68D39},"Split map"}, // first-pass NAND split handling
    {{972288,0x460665C0},"Split reuse"}, // checked physical runs and trimmed ROMs
    {{973824,0x1D23D963},"DS once"}, // temporary DS launch choice and compact diagnostics
    {{974336,0xDCED8E53},"Quiet boot"},
    {{974336,0x52CA5FC9},"Trimmed ROM"},
    {{974848,0xC0A3C3A3},"Shared pad"},
    {{1008640,0x3784ECAD},"AR codes"},
    {{1012224,0xAC7869EF},"DSi banks"},
    {{1029120,0x987C7630},"Lab 18"},
    {{1039360,0xEA45A229},"Lab 19"},
    {{1042432,0x3E328E36},"Lab 20"},
    {{1042944,0x0A85BC88},"Lab 21"},
    {{1030144,0x2B4D5072},"Auto XOV"},
    {{1030656,0x10E157E2},"Shared XOV"},
    {{1030656,0xEBA435A5},"Packed map"},
};
inline const MenuBuild *lookupBuild(nrio_file_id id) {
    for (const auto &build:builds) if (same(id,build.id)) return &build;
    return nullptr;
}
inline const char *versionLabel(nrio_file_id id) {
    auto b=lookupBuild(id);
    return b ? b->version : id.bytes ? "unknown" : "-";
}
inline const char *updateStatus(nrio_file_id menu,nrio_file_id installed) {
    auto available=lookupBuild(menu), current=lookupBuild(installed);
    if (!available || !current) return "Different build, order unknown";
    return current<available ? "Update available" :
           current>available ? "Cart newer than bundle" : "Matches bundle";
}

inline const char *menuStatus(nrio_file_id menu, nrio_file_id &installed) {
    installed={};
    int found=present(live);
    if (!found) return "No xmenu.dat";
    if (found<0 || !nrio_file_identify(live,limit,&installed)) return "Cannot read xmenu.dat";
    if (same(menu,installed)) return "Matches bundle";
    if (xulu(live,installed.bytes)) return updateStatus(menu,installed);
    return stock(live) ? "Stock XMenu" : "Unknown menu";
}

// Only installer staging names may be reclaimed. Never unlink the live
// menu, rollback or a nonempty file on the strength of its name alone.
inline int stagingFile(const char *path) {
    struct stat st;
    if (stat(path,&st)) return errno==ENOENT ? 0 : -1;
    if (!S_ISREG(st.st_mode)) return -1;
    if (st.st_size!=0) return 1;
    if (unlink(path) || present(path)!=0) return -1;
    showStep("Cleared empty staging file.");
    return 0;
}

inline const char *stageMenu(nrio_file_id menu) {
    constexpr const char *temp="cart:/XULU.TMP";
    const int ready=stagingFile(staged);
    if (ready<0) return "Cannot check XULU.NEW.\nRun Check Cart.";
    if (ready && !nrio_file_matches(staged,menu)) return "Check XULU.NEW on cart.";
    const int pending=stagingFile(temp);
    if (pending<0) return "Cannot check XULU.TMP.\nRun Check Cart.";
    if (pending) {
        if (ready || !nrio_file_matches(temp,menu))
            return "XULU.TMP kept on cart.\nMove it to SD, then retry.\nKeep xmenu.dat.";
        if (present(staged)!=0 || rename(temp,staged))
            return "Cannot rename XULU.TMP.\nKeep xmenu.dat and retry.";
        showStep("Resuming verified XULU.TMP.");
    } else if (!ready) {
        switch (nrio_copy_new_file(source,staged,temp,menu)) {
        case NRIO_FILE_OK: break;
        case NRIO_FILE_NO_SPACE:
            return "Cart reports no space.\nCheck free space and root\ndirectory slots. Keep xmenu.dat.";
        case NRIO_FILE_FLUSH_FAILED:
            return "Cart write or FAT sync failed.\nReopen and run Check Cart.\nKeep xmenu.dat.";
        case NRIO_FILE_VERIFY_FAILED:
            return "Menu copy failed readback.\nRun Check Cart. Keep xmenu.dat.";
        case NRIO_FILE_RENAME_FAILED:
            return "Cannot stage XULU.NEW.\nCheck the cart root directory.\nKeep xmenu.dat.";
        default:
            return "Menu copy failed.\nCheck SD and cart access.\nKeep xmenu.dat.";
        }
    }
    return ready || nrio_file_matches(staged,menu) ? nullptr : "Check XULU.NEW on cart.";
}

// Only retry creation of a missing file. Never overwrite an existing
// backup. A transient read immediately after rename needs no second write.
inline const char *ensureStockCopy(const char *path,nrio_file_id expected,bool fromStock) {
    const char *tmp="cart:/DSYSTEM/XMB.TMP";
    for (unsigned attempt=0;attempt<2;++attempt) {
        const int found=present(path);
        if (found<0) return "Cannot check stock backup.\nRun Check Cart.";
        if (!found) {
            if (stagingFile(tmp)) return "Check cart DSYSTEM/XMB.TMP.";
            if (fromStock && !nrio_file_matches(live,expected))
                return "Stock menu changed.\nKeep xmenu.dat.";
            const auto result=fromStock ? nrio_copy_new_file(live,path,tmp,expected) :
                nrio_write_new_file(path,tmp,expected,bundled,nullptr);
            if (result==NRIO_FILE_NO_SPACE) return "Cart reports no space.\nCannot save stock backup.";
            if (result==NRIO_FILE_FLUSH_FAILED) return "Stock backup sync failed.\nRun Check Cart.";
            if (result!=NRIO_FILE_OK && attempt) {
                if (result==NRIO_FILE_VERIFY_FAILED) return "Stock copy readback failed.\nKeep xmenu.dat. Run Check Cart.";
                if (result==NRIO_FILE_RENAME_FAILED) return "Stock copy rename failed.\nCheck cart DSYSTEM/XMB.TMP.";
                return "Cannot write stock backup.\nKeep xmenu.dat. Run Check Cart.";
            }
        }
        if (nrio_file_matches(path,expected) && stock(path)) return nullptr;
        if (!attempt) showStep("Rechecking stock backup...");
    }
    return "Stock backup mismatch.\nExisting files kept.\nCheck DSYSTEM and SD.";
}

inline const char *install(nrio_file_id menu, bool *verified=nullptr) {
    if (verified) *verified=false;
    static XuluConfig config{};
    if (!nrio_file_matches(source,menu) || !xulu(source,menu.bytes)) return "Cannot verify bundled menu.\nCopy nrioTool.nds to the SD\nroot again and relaunch.";
    const int exists=present(live);
    nrio_file_id old={}, original={};
    if (exists<0 || (exists && !nrio_file_identify(live,limit,&old)))
        return "Cannot read menu files.";
    // A repeat selection ends here, before any backup, directory, setting
    // or override changes. Check the card every time, including after swaps.
    if (exists && same(old,menu)) {
        const int retained=present(previous);
        if (retained<0) return "Cannot check XULU.OLD.";
        if (retained) return "Menu installed. XULU.OLD kept.\nCheck both stock backups.";
        if (verified) *verified=true;
        return "XuluMenu already installed.";
    }
    // The cart rollback is retained across publication until a fresh
    // mount verifies the restored menu and both rollback copies.
    if (present("cart:/STOCK.NEW") || present("cart:/STOCK.TMP") || present("cart:/XULU.RBK"))
        return "Check interrupted stock restore.";
    const bool updating=exists && xulu(live,old.bytes);
    const bool fromStock=exists && !updating && stock(live);
    if (exists && !updating && !fromStock) return "Unrecognized menu on cart.\nxmenu.dat was kept.\nCheck Utility Menu > XuluMenu\n> Status before replacing it.";
    const int saved=present(backup);
    if (saved<0) return "Cannot read XMENU.BAK.";
    if (updating) showStep("Existing XuluMenu detected.");
    if (!config.load()) return "Check XULU.INI or XULU.CBK.";
    // A readable, unfamiliar backup belongs to the user. Leave it in place.
    // A genuine I/O failure is different: the cart may have disconnected.
    bool unrecognized=false;
    if (saved) {
        struct stat st;
        if (stat(backup,&st) || !S_ISREG(st.st_mode)) return "Cannot read XMENU.BAK.";
        unrecognized=st.st_size==0 || (uintmax_t)st.st_size>limit;
        if (!unrecognized) {
            if (!nrio_file_identify(backup,limit,&original)) return "Cannot read XMENU.BAK.";
            unrecognized=!stock(backup);
        }
    }
    const bool conflict=saved && fromStock && !unrecognized && !same(original,old);
    const bool alternateCart=unrecognized || conflict;
    const bool needStock=!saved || alternateCart;
    if (needStock) {
        if (fromStock) original=old;
        else if (!nrio_asset_info(NRIO_ASSET_XMENU,&original.bytes,&original.crc))
            return "No stock resources available.";
    }
    if (!directory("cart:/DSYSTEM") || !directory("sd:/nrioFiles")) return "Cannot open backup folders.\nCheck space and write access\non the cart and SD card.";
    // XuluMenu is a rollback image, never a source of stock bank code.
    char rollback[48]={};
    if (updating && needStock) {
        snprintf(rollback,sizeof rollback,"sd:/nrioFiles/PREVIOUS/%08lX.DAT",(unsigned long)old.crc);
        if (!directory("sd:/nrioFiles/PREVIOUS") ||
            (!present(rollback) && (stagingFile("sd:/nrioFiles/XPR.TMP") ||
             nrio_copy_new_file(live,rollback,"sd:/nrioFiles/XPR.TMP",old)!=NRIO_FILE_OK)) ||
            !nrio_file_matches(rollback,old))
            return "Cannot back up old XuluMenu.\nCheck nrioFiles/PREVIOUS.\nCurrent menu unchanged.";
        showStep("Previous XuluMenu saved to SD.");
    }

    showStep("Verifying stock backups...");
    char cartAlt[48];
    const char *cartPath=backup;
    if (alternateCart) {
        showStep("Warning: XMENU.BAK kept.");
        if (!directory("cart:/DSYSTEM/MENUS")) return "Cannot open DSYSTEM/MENUS.";
        snprintf(cartAlt,sizeof cartAlt,"cart:/DSYSTEM/MENUS/%08lX.BAK",(unsigned long)original.crc);
        cartPath=cartAlt;
    }
    if (needStock) {
        if (const char *error=ensureStockCopy(cartPath,original,fromStock)) return error;
    }
    // Never replace a different SD backup, even when its version is unknown.
    char alternate[48];
    const char *sdPath=sdBackup;
    if (present(sdBackup)==1 && !nrio_file_matches(sdBackup,original)) {
        if (!directory(stockFolder)) return "Cannot create SD backup folder.\nCheck nrioFiles/MENUS.";
        sdPath=stockPath(original,alternate);
    }
    const bool createSD=present(sdPath)==0;
    if (createSD) {
        const char *temp="sd:/nrioFiles/XMB.TMP";
        if (stagingFile(temp)) return "Check SD nrioFiles/XMB.TMP.";
        const auto result=nrio_copy_new_file(cartPath,sdPath,temp,original);
        if (result==NRIO_FILE_NO_SPACE) return "SD reports no space.\nKeep xmenu.dat and retry.";
        if (result!=NRIO_FILE_OK) return "SD stock backup failed.\nCheck SD and cart access.";
    }
    if (!nrio_file_matches(sdPath,original))
        return "SD backup conflict or error.\nKeep both files. No menu swap.";

    showStep(alternateCart ? cartPath+6 : saved ? "Cart XMENU.BAK verified." :
             fromStock ? "Original XMenu backed up." : "Bundled stock XMenu saved.");
    if (sdPath!=sdBackup) showStep(sdPath+4);
    else showStep(createSD ? "SD XMENU.BAK created." : "SD XMENU.BAK verified.");
    showStep(updating ? "Updating xmenu.dat..." : "Installing xmenu.dat...");
    // Resume a verified staged image after an interrupted rename.
    if (exists && present(previous)!=0) return "Check XULU.OLD on cart.";
    if (const char *error=stageMenu(menu)) return error;
    // Copying the new menu may take long enough for storage to change.
    if (!nrio_file_matches(cartPath,original) || !nrio_file_matches(sdPath,original))
        return "Stock backup changed.\nMenu not replaced.";
    if (*rollback && !nrio_file_matches(rollback,old))
        return "Previous menu backup changed.\nMenu not replaced.";
    if (exists && (!nrio_file_matches(live,old) || rename(live,previous)))
        return "Cannot preserve old menu.";
    if (present(live)!=0 || rename(staged,live)) {
        if (exists && (present(live)!=0 || rename(previous,live))) return "Recover cart:/XULU.OLD.";
        return "Could not publish menu.";
    }
    if (!nrio_file_matches(live,menu)) {
        if (rename(live,staged) || (exists && rename(previous,live))) return "Check XULU.OLD and XULU.NEW.";
        return "Menu verification failed.";
    }
    // Keep the rollback until both copies still match after publication.
    if (!nrio_file_matches(cartPath,original))
        return !exists ? "Cart backup check failed.\nKeep the SD backup." :
               "Cart XMENU.BAK recheck failed.\nKeep SD backup and XULU.OLD.";
    if (!nrio_file_matches(sdPath,original))
        return !exists ? "SD backup check failed.\nKeep the cart backup." :
               "SD XMENU.BAK recheck failed.\nKeep cart backup and XULU.OLD.";
    if (*rollback && !nrio_file_matches(rollback,old))
        return "Check SD backup. Keep XULU.OLD.";
    if (exists && (!nrio_file_matches(previous,old) || unlink(previous)))
        return "Installed. Check XULU.OLD.";
    if (!config.prefs.value[browser::AutoXMenu]) {
        config.prefs.value[browser::AutoXMenu]=1;
        if (config.save()) return "Installed. Enable Auto XMenu.";
    }
    // Only park a byte-matched test launcher. Preserve all unrelated overrides.
    if (present(testBoot) && nrio_file_matches(testBoot,menu) && !present(parked)) {
        if (rename(testBoot,parked)) return "Installed. Check boot.nds.";
    }
    if (alternateCart) showStep("Warning: XMENU.BAK kept.");
    else showStep(saved ? "Cart XMENU.BAK unchanged." : "Cart XMENU.BAK rechecked.");

    for (auto path:overrides) if (present(path)) {
        char notice[48];
        snprintf(notice,sizeof notice,"Higher priority: %s",path+6);
        showStep(notice);
        return updating ? "Menu updated. Override kept." : "Menu installed. Override kept.";
    }
    if (verified) *verified=true;
    if (unrecognized)
        return "XuluMenu verified. Warning:\nUnknown XMENU.BAK kept.\nCheck before stock restore.\nStock copy in DSYSTEM/MENUS.";
    if (conflict)
        return "XuluMenu verified. Warning:\nDifferent XMENU.BAK kept.\nOld stock in DSYSTEM/MENUS.";
    return updating ? "XuluMenu updated and verified." : "XuluMenu installed and verified.";
}
}
