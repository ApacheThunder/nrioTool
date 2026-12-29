#pragma once
#include "../diagnostics/disk-save.h"
#include "ui.h"
#include "layout-help.h"

namespace diskview {
inline void layout() {
    OperationPage(true,"XuluMenu and XuluDisk",NRIO_LAYOUT_HELP,
                  "Run Check Cart before updating",nullptr);
}

inline void pending(bool canBoot, bool stock) {
    OperationPage(true,"Finish the pending save",
                  "!Save pending on the N-Card\n"
                  "Open XMenu/XuluMenu.\n"
                  "Wait for saving to finish and\n"
                  "the game list to appear.\n"
                  "Do not start another game.\n"
                  "If saving succeeds, reboot.",
                  "No firmware changes",nullptr);
    const char *steps=stock ?
        "#After reboot\nReopen nrioTool.\nUtility Menu > XuluDisk Manager\nChoose Return to stock uDisk.\nThe save will be checked again." :
        "#After reboot\nReopen nrioTool.\nMain Menu > Install XuluDisk.\nThe save will be checked again.";
    OperationPage(false,canBoot?"Boot XMenu/XuluMenu":"Boot the N-Card normally",
                  steps,canBoot?"A  Boot cart menu":"B  Back, then boot the N-Card",canBoot?"B  Back":nullptr);
}

inline void blocked(DiskSave state) {
    if (state==DiskSave::NoMap) {
        layout();
        OperationPage(false,"No usable FAT map",
                      "Cannot verify cart saves.\nRun Check Cart first.\nNo firmware changes.",
                      "A or B  Back",nullptr);
        return;
    }
    const char *issue=state==DiskSave::MountError ? "Cannot mount the N-Card." :
        state==DiskSave::Interrupted ? "Unfinished save file swap." :
        state==DiskSave::Unknown ? "Unrecognized save record." : "Cannot verify the save record.";
    OperationPage(true,"Save check stopped",issue,"No firmware changes",nullptr);
    OperationPage(false,"Check the cart first",
                  "Open Main Menu > Check Cart.\n"
                  "Keep the save files intact.\n"
                  "Do not format or start a game.\n"
                  "Retry only after the save\n"
                  "status reads Idle.",
                  "A or B  Back",nullptr);
}

inline void boot() {
    OperationPage(true,"Boot XMenu/XuluMenu",
                  "#N-Card menu\ncart:/xmenu.dat\nXuluMenu loads from the file.\nStock XMenu uses its ROM map.",
                  "No firmware changes",nullptr);
    OperationPage(false,"Launch cart menu","Open the menu installed on\nthe N-Card?",
                  "A  Launch","B  Back");
}
}
