#pragma once
#include "../xulu-file-install.h"
#include "disk-save.h"
extern "C" {
#include "../../../XuluMenu/arm9/source/native/save-record.h"
}

namespace filemenu {
// Descriptive only. The independent saveIdle check still guards writes.
inline DiskSave journalState(char (&owner)[XULU_SAVE_PATH_BYTES]) {
    owner[0]=0;
    const char *sidecars[]={"cart:/DSYSTEM/LASTSAVE.SDB.xulu-new",
                            "cart:/DSYSTEM/LASTSAVE.SDB.xulu-old"};
    for (const auto path:sidecars) {
        int state=present(path);
        if (state) return state<0 ? DiskSave::ReadError : DiskSave::Interrupted;
    }
    const char *path="cart:/DSYSTEM/LASTSAVE.SDB";
    int state=present(path);
    if (!state) return DiskSave::Idle;
    if (state<0) return DiskSave::ReadError;
    FILE *file=fopen(path,"rb");
    if (!file) return DiskSave::ReadError;
    static uint8_t data[XULU_SAVE_RECORD_BYTES];
    size_t n=fread(data,1,sizeof data,file);
    bool ok=!ferror(file);
    if (fclose(file) || !ok) return DiskSave::ReadError;
    if (n==0 || n==512) {
        size_t i=0;
        while (i<n && !data[i]) ++i;
        if (i==n) return DiskSave::Idle;
    }
    bool banked=false;
    if (!xulu_parse_record(data,n,owner,&banked)) return DiskSave::Unknown;
    return banked?DiskSave::Banked:DiskSave::Pending;
}

inline const char *journalStatus(char (&owner)[XULU_SAVE_PATH_BYTES]) {
    switch (journalState(owner)) {
    case DiskSave::Idle: return "Idle";
    case DiskSave::Pending: return "Pending";
    case DiskSave::Banked: return "Banked pending";
    case DiskSave::Interrupted: return "Unfinished swap";
    case DiskSave::Unknown: return "Unrecognized";
    default: return "Read error";
    }
}
}
