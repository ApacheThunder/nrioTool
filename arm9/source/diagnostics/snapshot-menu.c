#include <nds.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include "save-snapshot.h"
#include "legacy-browser.h"
#include "file-browser/folder-copy.h"
#include "bank-setup.h"
#include "cart/slot1-watch.h"
#include "cart/cart-probe.h"
#include "udisk/menu/udisk-setup.h"
#include "ui/ui.h"
#include "../../nrio-driver/card/bus.h"
#include "../../nrio-driver/ftl/state.h"
#include "../../nrio-driver/nand/page.h"

bool nrio_bank_page(uint32_t address, uint8_t *data, uint8_t *spare)
{
    if (!nrio_slot1_allowed() || nrio_bus_fault)
        return false;
    nrio_cached_logical_page = UINT32_MAX;
    nrio_set_nand_address(address);
    nrio_read_nand_spare((u32 *)spare);
    for (unsigned i = 0; i < 4 && !nrio_bus_fault && nrio_slot1_allowed(); ++i)
        nrio_read_nand_sector((u32 *)data + 128 * i, i);
    return !nrio_bus_fault && nrio_slot1_allowed();
}

static unsigned key(unsigned mask)
{
    while (nrio_slot1_allowed()) {
        swiWaitForVBlank();
        scanKeys();
        unsigned pressed = (keysDown() | (keysDownRepeat() & (KEY_UP | KEY_DOWN))) & mask;
        if (pressed)
            return pressed;
    }
    return KEY_B;
}

enum { ROWS = 7 };
struct entry {
    char name[XULU_SAVE_PATH_BYTES];
    bool dir;
};

// Browse only the existing read-only mount. Never switch into the writable file browser.
static bool pick_save(char *path)
{
    static struct entry rows[ROWS];
    char full[2 * XULU_SAVE_PATH_BYTES + 8];
    strcpy(path, "/");
    unsigned first = 0, cursor = 0;
    while (nrio_slot1_allowed()) {
        unsigned count = 0, seen = 0;
        snprintf(full, sizeof full, "cart:%s", path);
        DIR *dir = opendir(full);
        bool opened = dir != NULL;
        if (opened) {
            struct dirent *item;
            while (nrio_slot1_allowed() && (item = readdir(dir))) {
                const char *name = item->d_name;
                size_t len = strlen(name);
                if (name[0] == '.' || strlen(path) + len + 1 >= XULU_SAVE_PATH_BYTES)
                    continue;
                struct stat st;
                snprintf(full, sizeof full, "cart:%s%s", path, name);
                if (stat(full, &st))
                    continue;
                bool folder = S_ISDIR(st.st_mode);
                if (!folder && (len < 5 || strcasecmp(name + len - 4, ".sav")))
                    continue;
                if (seen++ < first || count == ROWS)
                    continue;
                strcpy(rows[count].name, name);
                rows[count++].dir = folder;
            }
            closedir(dir);
        }
        if (cursor >= count)
            cursor = count ? count - 1 : 0;
        consoleClear();
        printf("Compare with a save\n%.30s\n\n", path);
        for (unsigned i = 0; i < count; ++i)
            printf("%c %c %.26s\n", i == cursor ? '>' : ' ', rows[i].dir ? '/' : ' ', rows[i].name);
        if (!count)
            puts(opened ? "No saves here." : "Cannot read folder.");
        puts("\nD-pad Up/Down  Select\nL/R shoulders  Page\nA Choose    B Back\nX Raw only");
        unsigned k = key(KEY_A | KEY_B | KEY_X | KEY_UP | KEY_DOWN | KEY_L | KEY_R);
        if (k & KEY_X)
            return false;
        if (k & KEY_B) {
            if (strlen(path) == 1)
                return false;
            path[strlen(path) - 1] = 0;
            strrchr(path, '/')[1] = 0;
            first = cursor = 0;
        } else if (count && (k & KEY_A)) {
            strcat(path, rows[cursor].name);
            if (!rows[cursor].dir)
                return true;
            strcat(path, "/");
            first = cursor = 0;
        } else if ((k & KEY_UP) && cursor)
            --cursor;
        else if ((k & KEY_DOWN) && cursor + 1 < count)
            ++cursor;
        else if ((k & (KEY_UP | KEY_L)) && first) {
            first -= ROWS;
            cursor = ROWS - 1;
        } else if ((k & (KEY_DOWN | KEY_R)) && first + count < seen) {
            first += ROWS;
            cursor = 0;
        }
    }
    return false;
}

static void show_stamp(const char *name, struct save_stamp s)
{
    unsigned t = s.seconds;
    printf("%s %02u:%02u:%02u  #%lu\n", name, t / 3600, (t / 60) % 60, t % 60,
           (unsigned long)s.sequence);
}

static void show_progress(const struct save_review *r)
{
    puts(nrio_review_label(r->state));
    if (r->diamond) {
        puts("Trainer IDs match");
        show_stamp("Disk", r->disk);
        show_stamp("SRAM", r->ram);
    }
}

// Only enumerate the known DiaSnap and nrioTool folders on the console SD.
static void review_sd(void)
{
    static bool found[1100];
    memset(found, 0, sizeof found);
    DIR *dir = opendir("sd:/");
    struct dirent *e;
    int index = -1;
    while (dir && (e = readdir(dir))) {
        const char *s = e->d_name;
        bool dia = !strncmp(s, "DIA", 3) && strlen(s) == 5;
        if (!dia && (strncmp(s, "SNAP", 4) || strlen(s) != 7))
            continue;
        s += dia ? 3 : 4;
        if (strspn(s, "0123456789") != strlen(s))
            continue;
        int id = atoi(s) + (dia ? 0 : 100);
        found[id] = true;
        if (id > index)
            index = id;
    }
    if (dir)
        closedir(dir);
    if (index < 0) {
        consoleClear();
        puts("No SD captures found.\nA or B Back");
        key(KEY_A | KEY_B);
        return;
    }
    while (nrio_slot1_allowed()) {
        char path[48];
        if (index < 100)
            snprintf(path, sizeof path, "sd:/DIA%02d", index);
        else
            snprintf(path, sizeof path, "sd:/SNAP%03d", index - 100);
        consoleClear();
        printf("Review  %s\nChecking SD copies...\n", path);
        struct save_review r;
        uint8_t *copy = nrio_review_folder(path, &r);
        consoleClear();
        printf("Review  %s\n\n", path);
        show_progress(&r);
        if (r.diamond)
            puts(r.pending ? "Journal matches save path" : "Owner unconfirmed");
        if (r.exported)
            puts("EXPORT.SAV matches candidate");
        else if (copy)
            puts("X  Review separate SD copy");
        else
            puts("No recovery copy offered.");
        puts("\nD-pad Left/Right  Change file\nB  Back");
        unsigned action = key(KEY_LEFT | KEY_RIGHT | KEY_B | (copy ? KEY_X : 0));
        if (copy && (action & KEY_X) && !(action & KEY_B)) {
            consoleClear();
            printf("Copy from %s?\n\n", path);
            show_progress(&r);
            printf("SRAM replaces %s half\nin a NEW SD file only.\n", r.target ? "high" : "low");
            if (!r.pending)
                puts("No verified journal owner.");
            puts("Keep the original captures.\nTest before using this copy.\n\nA  Create copy    B "
                 " Cancel");
            if (!(key(KEY_A | KEY_B) & KEY_B)) {
                char folder[48];
                consoleClear();
                if (nrio_save_candidate(&r, copy, folder))
                    printf("Verified SD copy\n%s/COPY.SAV\n", folder);
                else
                    puts("Copy failed. Check SD.");
                puts("Cart unchanged.\nA or B Back");
                key(KEY_A | KEY_B);
            }
        }
        free(copy);
        if (action & KEY_B)
            return;
        if (action & (KEY_LEFT | KEY_RIGHT)) {
            do {
                index = (index + ((action & KEY_LEFT) ? 1099 : 1)) % 1100;
            } while (!found[index]);
        }
    }
}

static bool backup_continue(void *context)
{
    (void)context;
    scanKeys();
    return nrio_slot1_allowed() && !(keysHeld() & KEY_B);
}

static void capture_raw_sram(bool include_files)
{
    consoleClear();
    puts("Reading SRAM twice to SD...");
    struct snapshot_result raw = {0};
    bool ok = nrio_slot1_allowed() && nrio_snapshot_sram(&raw);
    if (!nrio_slot1_allowed()) return;
    if (*raw.folder) printf("%s\n", raw.folder);
    if (!ok)
        printf("Incomplete. Verified %u/2.\nCheck cart and SD.\n", raw.files);
    else
        puts(raw.stable_sram ? "SRAM reads match. SD verified." :
                               "Reads differ. Both saved.");
    if (!include_files || !*raw.folder) {
        puts("SRAM only. No cart writes.");
        return;
    }
    puts("Checking legacy SAV folder...");
    swiWaitForVBlank();
    const char *label=nrio_legacy_mount();
    if (!label) {
        puts("Legacy files unavailable.");
        return;
    }
    char dest[64];
    snprintf(dest,sizeof dest,"%s/SAV",raw.folder);
    struct nrio_folder_stats stats;
    puts("Copying SAV. Hold B to stop.");
    swiWaitForVBlank();
    enum nrio_folder_result result=nrio_folder_copy("legacy:/SAV",dest,&stats,
                                                   backup_continue,NULL,NULL,NULL);
    bool candidate=nrio_legacy_used_one_fat();
    nrio_legacy_unmount();
    printf("%s SAV copies %u\n",label,stats.copied);
    if (result!=NRIO_FOLDER_OK || stats.skipped) puts("SAV missing or incomplete.");
    if (candidate) puts("One FAT copy only. Check saves.");
    snprintf(dest,sizeof dest,"%s/LEGACY.TXT",raw.folder);
    FILE *log=fopen(dest,"w");
    if (log) {
        int n=fprintf(log,"Source %s\nVerified files %u\nSkipped %u\nComplete %u\nSingle FAT candidate %u\n",
            label,stats.copied,stats.skipped,result==NRIO_FOLDER_OK && !stats.skipped,candidate);
        if (fclose(log) || n<0) puts("Legacy report failed.");
    } else puts("Legacy report failed.");
    puts("No cart writes.");
}

void nrio_raw_sram_menu(void)
{
    SelectBotConsole();
    consoleClear();
    puts("Back up SRAM (read only)\n\nReads 256 KiB twice.\nSaves both reads to SD.\nSkips FAT and NAND save banks.\n\nA  Capture   B  Cancel");
    if (key(KEY_A | KEY_B) != KEY_A) return;
    capture_raw_sram(false);
    puts("\nA or B Back");
    key(KEY_A | KEY_B);
}

void nrio_snapshot_menu(void)
{
    SelectBotConsole();
    consoleClear();
    puts(
        "Save snapshot / read only\n\nWrites a new folder to SD.\nNo N-Card changes.\n\nA  Capture "
        "pending save\nX  Select comparison .SAV\nY  Review SD captures\nB  Cancel\n\nWithout a "
        "pending record,\nA "
        "captures raw memory only.\nA pending record takes priority\nover a comparison file.\nOn old carts A also tries SAV.");
    unsigned k = key(KEY_A | KEY_B | KEY_X | KEY_Y);
    if (k & KEY_Y) {
        review_sd();
        return;
    }
    if (k & KEY_B)
        return;
    consoleClear();
    puts("Checking N-Card...");
    enum nrio_cart_filesystem fs = nrioTool_check_cart_filesystem();
    if (fs == NRIO_CART_FS_NO_MAP && (k & KEY_A)) {
        capture_raw_sram(true);
    } else if (fs != NRIO_CART_FS_READY || !nrioTool_mount_report_cart()) {
        puts(fs == NRIO_CART_FS_NO_MAP ? "No FAT map. Use A for SRAM." : "Cannot mount N-Card.");
    } else {
        char path[XULU_SAVE_PATH_BYTES];
        bool selected = (k & KEY_X) && pick_save(path);
        consoleClear();
        puts("Save snapshot / read only\nReading memory twice...\nVerifying SD files...");
        struct bank_device dev = {.pages = nrio_pages_per_block,
                                  .data_base = nrio_nand_data_base,
                                  .table = nrio_block_table_address,
                                  .read = nrio_bank_page};
        struct snapshot_result result = {0};
        bool ok = nrio_slot1_allowed() && nrio_snapshot(&result, &dev, selected ? path : NULL);
        nrioTool_unmount_setup_cart();
        if (!nrio_slot1_allowed())
            return;
        consoleClear();
        puts(ok ? "Snapshot finished" : "Incomplete. Check SD space.");
        if (result.folder[0]) {
            printf("%s\nFiles %u   Warnings %u\n", result.folder, result.files, result.warnings);
            if (*result.owner)
                printf("Pending %.22s\n", strrchr(result.owner, '/') + 1);
            else
                puts("No verified pending record.");
            const char *state[] = {"unknown", "erased", "data"};
            printf("Low %s   High %s\n", state[result.banks[0]], state[result.banks[1]]);
            puts(result.stable_sram ? "SRAM reads match." : "SRAM missing or unstable.");
            if (result.exported)
                puts(result.matched_disk ? "Disk and banks match." : "Combined SRAM and NAND.");
            puts(result.exported ? "512 KiB copy: EXPORT.SAV" : "Raw files only.");
            if (result.review.state != REVIEW_UNKNOWN)
                show_progress(&result.review);
            puts("See REPORT.TXT on SD.");
        }
    }
    puts("\nA or B Back");
    key(KEY_A | KEY_B);
}

void nrio_retention_menu(void)
{
    const char *title = "SRAM battery check";
    TopDebugOverlayBegin();
    OperationPage(true, title, "Reads 256 KiB twice.\nNo cart writes.\n#Between checks\nPower off. Remove cart.\nWait, then reinsert.\nStart nrioTool from SD.\nUse the same cart.\nDo not start a game.", "", NULL);
    OperationPage(false, title, "A  Save new baseline to SD\nX  Compare latest baseline\n!Other use may change SRAM.", "A Save   X Compare   B Back", NULL);
    unsigned k = key(KEY_A | KEY_X | KEY_B);
    if (k == KEY_A || k == KEY_X) {
        OperationPage(false, title, "Reading SRAM twice...\nChecking SD files...", "Please wait", NULL);
        char folder[48] = {0};
        enum retention_result result = RETAIN_ERROR;
        struct retention_report report={0};
        // Read the save window directly. A bad FAT must not block the test.
        if (nrio_slot1_allowed() && !nrio_slot1_changed() && !nrio_cart_probe_is_foreign())
            result = nrio_retention(k == KEY_A, folder, &report);
        const char *text;
        switch (result) {
        case RETAIN_CAPTURED: text = "Baseline verified.\nPower off, wait, then compare."; break;
        case RETAIN_SAME: text = "All 256 KiB match.\nOnly tests the time elapsed."; break;
        case RETAIN_CHANGED: text = report.uniform_now ? "!Now all one value." : "!SRAM changed."; break;
        case RETAIN_UNIFORM: text = "!All bytes identical.\nNo useful baseline."; break;
        case RETAIN_UNSTABLE: text = "!SRAM reads disagree.\nResult inconclusive."; break;
        default: text = "!Check cart, SD and baseline.\nNo reliable result."; break;
        }
        char body[192];
        if (result==RETAIN_CHANGED) {
            snprintf(body,sizeof body,"%s\n%s\nBytes %u, bits %u\nFirst offset 0x%05X\nOther use can change saves.\nBattery loss is possible.",
                     folder,text,report.changed_bytes,report.changed_bits,report.first_byte);
        } else
            snprintf(body, sizeof body, "%s\n%s", folder, text);
        OperationPage(false, title, body, "A or B Back", NULL);
        key(KEY_A | KEY_B);
    }
    WorkspaceEnd();
    TopDebugOverlayEnd();
}
