#pragma once
#include <initializer_list>
#include "save-library.h"

namespace saves {
// A migration can only select one complete file. Backups retain the original
// mode and identity, so the save library can still find both histories.
enum class Pick { Cancel, DS, DSi };
using Decide = Pick (*)(const char *rom, const struct stat *ds, const struct stat &dsi, bool equal);

inline const char *share(const char *rom,const uint8_t *header,unsigned type,
                         Decide decide,time_t now,bool &cancelled) {
    cancelled=false;
    if (header[18]!=2 || header[0x96] || header[0x97] || !type || type>4)
        return "Unsupported shared save";
    Library ds{},dsi{};
    if (!ds.init(rom,header,false,type) || !dsi.init(rom,header,true,type))
        return "Check game and save paths";
    if (!ds.clean() || !dsi.clean() || !absent(dsi.restoreNote))
        return "Finish pending save or restore";
    // A ROM called Game.dsi.nds could otherwise claim Game.nds's old
    // separate save. Check for the reverse alias even on the first launch.
    const size_t length=strlen(ds.live);
    if (length>8 && !strcasecmp(ds.live+length-8,".dsi.SAV")) {
        char sibling[sizeof ds.live];
        memcpy(sibling,ds.live,length-8);
        strcpy(sibling+length-8,".nds");
        if (!absent(sibling)) return "Ambiguous DSi save owner";
    }
    struct stat a,b;
    if (stat(dsi.live,&b)) return errno==ENOENT?nullptr:"Cannot check DSi save";
    // Another game called Name.dsi.nds could own Name.dsi.SAV.
    char alias[sizeof dsi.live];
    strcpy(alias,dsi.live);
    for (auto ext : {".nds",".srl",".app",".dsi"}) {
        strcpy(alias+strlen(alias)-4,ext);
        if (!absent(alias)) return "Ambiguous DSi save owner";
    }
    bool have=!stat(ds.live,&a);
    if (!have && errno!=ENOENT) return "Cannot check DS save";
    Image old,other;
    if (!other.load(dsi.live) || (have && !old.load(ds.live))) return "Cannot read both saves";
    bool equal=have && old.size==other.size && !memcmp(old.data,other.data,old.size);
    Pick choice=decide(rom,have?&a:nullptr,b,equal);
    if (choice==Pick::Cancel) { cancelled=true; return nullptr; }
    if ((!have && choice==Pick::DS) || !absent(ds.restoreNote)) return "Check save and restore files";
    const Image &selected=choice==Pick::DS?old:other;
    if (!dsi.acceptable(selected) || !ds.acceptable(selected)) return "Selected save failed checks";
    if (dsi.nativeBW && have && old.size==BW_SIZE && bw_named_save(old.data,header+12) &&
        !irai_same_trainer(old.data,selected.data)) return "Different trainers. Keep split";
    auto unchanged=[&]() {
        return ds.clean() && dsi.clean() && other.matches(dsi.live) &&
               (have?old.matches(ds.live):absent(ds.live));
    };
    if (!unchanged()) return "Save changed. Try again";
    WriteScope writes;
    char kept[144]={},keptDSi[144]={};
    if ((have && !ds.archive(old,now,kept)) || !dsi.archive(other,now,keptDSi) ||
        (have && !old.matches(kept)) || !other.matches(keptDSi) || !unchanged())
        return "Backup failed. Originals kept";
    if (choice==Pick::DSi && !equal) {
        if (!other.create(ds.stage)) return "Cannot stage shared save";
        if (!idle() || !absent(ds.old) || !other.matches(dsi.live) ||
            (have ? !old.matches(ds.live) : !absent(ds.live))) return "Check saves and .xulu-new";
        if (have && rename(ds.live,ds.old)) { unlink(ds.stage); return "Original save kept"; }
        if (!absent(ds.live) || rename(ds.stage,ds.live)) {
            if (have && absent(ds.live) && !rename(ds.old,ds.live) && old.matches(ds.live))
                unlink(ds.stage);
            return "Check original and backups";
        }
        if (!other.matches(ds.live)) return "Check .xulu-old and backups";
        if (have && (!old.matches(ds.old) || !old.matches(kept) || unlink(ds.old)))
            return "Check .xulu-old and backups";
    }
    // Retire the old live name only after both the selected save and the
    // independent archived DSi copy verify. A retry cannot overwrite a backup.
    if (!idle() || !selected.matches(ds.live) || !other.matches(keptDSi) ||
        !other.matches(dsi.live) || unlink(dsi.live) || !absent(dsi.live))
        return "Check shared save and backups";
    return nullptr;
}
}
