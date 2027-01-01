#include <nds.h>
#include <nds/arm9/dldi.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include "ui/button-legend.h"
#include "cart/cart-dldi.h"
#include "dump-cart/cart-rom.h"
#include "diagnostics/rom-content.h"
#include "cart/launch-check.h"
#include "b7-cache.h"
#include "../../../XuluMenu/dual/profiles.h"
#include "file-browser.h"
#include "diagnostics/legacy-browser.h"
#include "file-transfer.h"
#include "transfer-eta.h"
#include "../../nrio-driver/ftl/state.h"
#include "save-export.h"
#include "folder-copy.h"
#include "folder-delete.h"
#include "name-editor.h"
#include "udisk/menu/udisk-setup.h"
#include "ui/ui.h"
#include "ui/browser-view.h"
#include "cart/slot1-watch.h"

enum { PATH_BYTES = 1024, LIST_ROWS = BROWSER_ROWS, MAX_ENTRIES = 2048 };
struct volume { const char *root, *label; };
struct entry { char *name; bool dir; };
struct listing { struct entry *items; unsigned size; bool incomplete; };

static uint32_t input(void)
{
    for (;;) {
        swiWaitForVBlank();
        if (nrio_slot1_changed()) return KEY_B;
        scanKeys();
        if (keysDown()) return keysDown();
    }
}

/* The console interprets escape characters. Print only display-safe bytes. */
static const char *display(const char *name, unsigned width)
{
    static char text[33];
    size_t n = strlen(name);
    for (unsigned i = 0; i < width && i < n; ++i) {
        unsigned char c = name[i];
        text[i] = c >= 32 && c < 127 ? c : '?';
    }
    text[n < width ? n : width] = 0;
    if (n > width && width) text[width - 1] = '~';
    return text;
}

struct marquee {
    const char *text;
    unsigned x, y, width, background;
    bool queued;
};

/* Main-list navigation can repeat. Confirmations still require a fresh press. */
static uint32_t list_input(const struct marquee *line)
{
    // VBlank ticks keep the text motion independent of input and FAT I/O.
    // Only repaint the active text cells, leaving the row and toolbar still.
    enum { START_PAUSE = 48, END_PAUSE = 36, STEP = 2 };
    const size_t length = line->text ? WorkspaceTextWidth(line->text) : 0;
    size_t offset = 0;
    unsigned next = START_PAUSE;
    unsigned frames = 0;
    unsigned direction = 0;
    for (;;) {
        swiWaitForVBlank();
        if (nrio_slot1_changed()) return KEY_B;
        scanKeys();
        const unsigned held = keysHeld() & (KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT);
        if (keysDown()) return keysDown();
        if (held != direction) { direction = held; frames = 0; }
        if (held && ++frames >= 15) return held;
        if (length > line->width && --next == 0) {
            if (++offset > length - line->width) offset = 0;
            WorkspaceLabel(line->x,line->y,line->width,line->text,line->background,line->queued,offset);
            next = !offset ? START_PAUSE : offset == length - line->width ? END_PAUSE : STEP;
        }
    }
}

static bool path_join(char dest[PATH_BYTES], const char *dir, const char *name)
{
    size_t n = strlen(dir);
    int count = snprintf(dest, PATH_BYTES, "%s%s%s", dir,
                         n && dir[n - 1] != '/' ? "/" : "", name);
    return count >= 0 && count < PATH_BYTES;
}

static void message(const char *s)
{
    BrowserHelp("File Browser","A / B   Back",NULL,NULL,"Operation result",NULL);
    BrowserDialog("File Browser",s,"A / B   Back",-1,-1);
    while (!(input() & (KEY_A | KEY_B))) {}
}

static bool confirm(const char *question, const char *name)
{
    BrowserHelp("Confirm action","A   Confirm","B   Cancel",NULL,"Selected item",name);
    BrowserDialog("Confirm action",question,"A   Confirm       B   Cancel",-1,-1);
    for (;;) {
        unsigned key = input();
        if (key & KEY_B) return false;
        if (key & KEY_A) return true;
    }
}

static int by_name(const void *x, const void *y)
{
    const struct entry *a = x, *b = y;
    return a->dir != b->dir ? (a->dir ? -1 : 1) : strcasecmp(a->name, b->name);
}

static void release(struct listing *list)
{
    for (unsigned i = 0; i < list->size; ++i) free(list->items[i].name);
    free(list->items);
    *list = (struct listing){0};
}

static bool read_dir(const char *dir, struct listing *list)
{
    release(list);
    DIR *dp = opendir(dir);
    if (!dp) return false;
    unsigned capacity = 0;
    for (;;) {
        errno = 0;
        struct dirent *it = readdir(dp);
        if (!it) {
            if (errno) list->incomplete = true;
            break;
        }
        if (!strcmp(it->d_name, ".") || !strcmp(it->d_name, "..")) continue;
        if (strlen(it->d_name) >= 256) { list->incomplete = true; continue; }
        if (list->size == MAX_ENTRIES) { list->incomplete = true; break; }
        if (list->size == capacity) {
            unsigned next = capacity ? capacity * 2 : 32;
            void *items = realloc(list->items, next * sizeof(*list->items));
            if (!items) { list->incomplete = true; break; }
            list->items = items;
            capacity = next;
        }
        bool dir_entry = it->d_type == DT_DIR;
        if (!dir_entry && it->d_type != DT_REG) {
            char full[PATH_BYTES];
            struct stat st;
            if (!path_join(full, dir, it->d_name)) { list->incomplete = true; continue; }
            if (stat(full, &st) || (!S_ISDIR(st.st_mode) && !S_ISREG(st.st_mode))) continue;
            dir_entry = S_ISDIR(st.st_mode);
        }
        char *name = strdup(it->d_name);
        if (!name) { list->incomplete = true; break; }
        list->items[list->size++] = (struct entry){name, dir_entry};
    }
    closedir(dp);
    if (list->size > 1) qsort(list->items, list->size, sizeof(*list->items), by_name);
    return true;
}

static uint64_t free_bytes(const char *path, bool *valid)
{
    struct statvfs st;
    *valid = statvfs(path, &st) == 0;
    if (!*valid) return 0;
    return (uint64_t)st.f_bavail * (st.f_frsize ? st.f_frsize : st.f_bsize);
}

static void size_label(char out[32], uint64_t bytes)
{
    unsigned shift=bytes>=(1u<<20) ? 20 : bytes>=1024 ? 10 : 0;
    snprintf(out,32,"%lu %s",(unsigned long)(bytes>>shift),shift==20?"MiB":shift==10?"KiB":"B");
}

enum { MAX_PICK = 32 };
enum queue_mode { PICKING, COPYING, CUTTING, PENDING_SAVE };
struct clipboard { char *paths[MAX_PICK]; unsigned count; enum queue_mode mode; bool folder; };

static const char *basename_of(const char *path) { return strrchr(path, '/') + 1; }

static int find_pick(const struct clipboard *clip, const char *path)
{
    for (unsigned i = 0; i < clip->count; ++i)
        if (!strcasecmp(path, clip->paths[i])) return i;
    return -1;
}

static void drop_pick(struct clipboard *clip, unsigned i)
{
    free(clip->paths[i]);
    --clip->count;
    memmove(clip->paths + i, clip->paths + i + 1, (clip->count - i) * sizeof(clip->paths[0]));
    if (!clip->count) {
        clip->mode = PICKING;
        clip->folder = false;
    }
}

static void clear_picks(struct clipboard *clip)
{
    while (clip->count) drop_pick(clip, clip->count - 1);
}

static bool add_pick(struct clipboard *clip, const char *path)
{
    if (clip->count == MAX_PICK) { message("Up to 32 files per batch."); return false; }
    char *copy = strdup(path);
    if (!copy) { message("Not enough memory to mark file."); return false; }
    clip->paths[clip->count++] = copy;
    return true;
}

static void update_picks(struct clipboard *clip, const char *old_path, const char *new_path)
{
    size_t prefix = strlen(old_path);
    for (unsigned i = 0; i < clip->count;) {
        const char *path = clip->paths[i];
        if (!strncasecmp(path, old_path, prefix) && (!path[prefix] || path[prefix] == '/')) {
            if (!new_path) { drop_pick(clip, i); continue; }
            char next[PATH_BYTES];
            int n = snprintf(next, sizeof(next), "%s%s", new_path, path + prefix);
            char *copy = n >= 0 && n < PATH_BYTES ? strdup(next) : NULL;
            if (!copy) { drop_pick(clip, i); continue; }
            free(clip->paths[i]);
            clip->paths[i] = copy;
        }
        ++i;
    }
}

static bool nds_name(const char *name)
{
    const size_t n = strlen(name);
    return n > 4 && !strcasecmp(name + n - 4, ".nds");
}

static bool check_sector(void *context, uint32_t sector, uint8_t bytes[512])
{
    const DISC_INTERFACE *io = context;
    return io->readSectors(sector, 1, bytes);
}

static bool check_continue(void *unused)
{
    (void)unused;
    scanKeys();
    return !(keysDown() & KEY_B);
}

static void check_rom_file(const char *path, const struct volume *volume)
{
    BrowserHelp("Check ROM launch", "A        Scan file", "B        Back / cancel", NULL,
                "Selected file", basename_of(path));
    enum { HEADER_SIZE = 512 };
    FILE *f = fopen(path, "rb");
    struct stat st;
    static uint8_t chunk[NRIO_LAUNCH_CHUNK] __attribute__((aligned(4)));
    if (!f || fstat(fileno(f), &st) || st.st_size < HEADER_SIZE ||
        (uint64_t)st.st_size > UINT32_MAX || fread(chunk, 1, HEADER_SIZE, f) != HEADER_SIZE) {
        if (f) fclose(f);
        message("Could not read ROM header.");
        return;
    }
    const uint32_t bytes = st.st_size;
    const uint32_t chunks = (bytes - 1) / NRIO_LAUNCH_CHUNK + 1;
    struct nrio_cart_rom_plan plan;
    bool valid=swiCRC16(0xffff,chunk,0x15e)==(chunk[0x15e] | (uint16_t)chunk[0x15f]<<8);
    const unsigned unit=chunk[18];
    if (valid && (unit==2 || unit==3)) {
        // Run before rejecting a short file. The NTR pair may still fit.
        struct dsi_review r=dsi_review_file(path);
        if (unit==3 || r.arm9i || r.arm7i) {
            char details[144];
            snprintf(details,sizeof details,"%s\nARM9i  %s\nARM7i  %s\nFull scan skipped.",
                     nrio_content_action(&r,unit),nrio_part_label(r.arm9i),nrio_part_label(r.arm7i));
            fclose(f);
            message(details);
            return;
        }
    }
    if (!valid || !nrio_plan_file_rom(chunk,&plan)) {
        fclose(f);
        message("DS ROM header is not valid\nor is not supported here.");
        return;
    }
    if (bytes < plan.minimum_bytes || (plan.uses_declared_size && bytes < plan.bytes)) {
        fclose(f);
        message("File is shorter than ROM\nheader's used size.");
        return;
    }
    const bool dual=chunks>NRIO_LAUNCH_MAX;
    uint32_t game;
    memcpy(&game,chunk+12,4);
    if (bytes>B7_MAX_BYTES || (dual && bytes>plan.capacity)) {
        fclose(f);
        message("File exceeds ROM capacity.");
        return;
    }
    if (dual && (chunk[18]!=2 || chunk[30] || !dual_lookup(game))) {
        fclose(f);
        message("No dual map for this ROM.");
        return;
    }
    char scan[64];
    snprintf(scan,sizeof scan,"%lu chunks, %s",(unsigned long)chunks,dual?"dual map candidate":"single map");
    BrowserDialog("Check ROM launch",scan,"A   Scan file       B   Back",-1,-1);
    if (!(input() & KEY_A)) { fclose(f); return; }
    uint32_t done = 0;
    bool ok = fseek(f, 0, SEEK_SET) == 0;
    while (ok && done < chunks) {
        if (!check_continue(NULL)) { fclose(f); message("ROM check cancelled."); return; }
        if (!(done % 64)) {
            snprintf(scan,sizeof scan,"Chunk %lu / %lu",(unsigned long)done,(unsigned long)chunks);
            BrowserDialog("Checking ROM",scan,"B   Cancel",done*100/chunks,-1);
        }
        const uint32_t left = bytes - done * NRIO_LAUNCH_CHUNK;
        const unsigned n = left < sizeof(chunk) ? left : sizeof(chunk);
        ok = fread(chunk, 1, n, f) == n;
        if (ok) ++done;
    }
    if (fclose(f)) ok = false;
    if (!ok) {
        char error[80];
        snprintf(error, sizeof(error), "ROM read failed at chunk %lu.", (unsigned long)done);
        message(error);
        return;
    }

    const DISC_INTERFACE *io = NULL;
    if (!strcmp(volume->root, "cart:/")) io = nrioTool_mounted_cart_sectors();
    else if (!strcmp(volume->label, "N-Card")) io = dldiGetInternal();
    char report[160];
    const char *chain_state = "FAT chain not checked here.";
    char runs[48];
    struct nrio_launch_chain chain;
    if (io) {
        enum nrio_launch_chain_result state = nrio_check_launch_chain(check_sector, check_continue,
            (void *)io, st.st_ino, bytes, &chain);
        if (state == NRIO_LAUNCH_CHAIN_CANCELLED) { message("ROM check cancelled."); return; }
        chain_state = state == NRIO_LAUNCH_CHAIN_OK ? "Logical FAT chain checks out." :
                      state == NRIO_LAUNCH_CHAIN_IO ? "FAT sector read failed." :
                      state == NRIO_LAUNCH_CHAIN_INVALID ? "FAT chain length is invalid." :
                      "FAT layout not supported.";
        if (state == NRIO_LAUNCH_CHAIN_OK) {
            snprintf(runs, sizeof(runs), "Logical FAT chain OK, %lu runs.", (unsigned long)chain.runs);
            chain_state = runs;
        }
    }
    snprintf(report, sizeof(report), "ROM file read OK (%lu chunks).\n%s\n\n%s\nNothing launched or written.",
             (unsigned long)chunks, chain_state,dual?"XuluMenu must verify both maps.":unit==2?"ARM9i and ARM7i data present.":"Physical map not checked.");
    message(report);
}

enum action { CANCEL, COPY, COPY_FOLDER, CUT, PASTE, CLEAR_CLIPBOARD, RENAME, DELETE, CHECK_LAUNCH, COPY_PENDING };

static enum action item_menu(const struct BrowserView *view, const struct entry *item,
                             const struct clipboard *clip, bool cart, bool backup)
{
    struct action_item { enum action value; const char *label; } actions[ACTION_ROWS];
    unsigned count = 0, selected = 0;
    bool can_cut = !backup && !view->readOnly;
    for (unsigned i=0; i<clip->count; ++i)
        if (!strncmp(clip->paths[i], "legacy:/", 8)) can_cut=false;
    bool marked = clip->count && clip->mode == PICKING;
    bool queued = clip->count && clip->mode != PICKING;
    if (marked || (!queued && item && !item->dir)) {
        actions[count++] = (struct action_item){COPY, marked ? "Copy marked files" : "Copy"};
        if (can_cut) actions[count++] = (struct action_item){CUT, marked ? "Cut marked files" : "Cut"};
    }
    if (!clip->count && item && item->dir)
        actions[count++] = (struct action_item){COPY_FOLDER, "Copy folder"};
    if (queued && view->opened && !view->readOnly) actions[count++] = (struct action_item){PASTE, "Paste here"};
    if (clip->count) actions[count++] = (struct action_item){CLEAR_CLIPBOARD,
                            queued ? "Cancel clipboard" : "Clear marks"};
    if (cart && !clip->count)
        actions[count++] = (struct action_item){COPY_PENDING, "Copy pending save"};
    if (!view->readOnly && item && !item->dir && nds_name(item->name))
        actions[count++] = (struct action_item){CHECK_LAUNCH, "Check ROM launch"};
    if (item && !view->readOnly) {
        actions[count++] = (struct action_item){RENAME, "Rename"};
        actions[count++] = (struct action_item){DELETE, "Delete"};
    }
    if (!count) {
        message("No file or clipboard item.");
        return CANCEL;
    }
    struct BrowserActions menu = {.count=count};
    for (unsigned i=0; i<count; ++i) menu.labels[i]=actions[i].label;
    enum action result = CANCEL;
    for (;;) {
        menu.selected=selected;
        DrawBrowser(view,&menu);
        unsigned key=input();
        if (key & KEY_B) break;
        if (key & KEY_A) { result=actions[selected].value; break; }
        if (key & KEY_TOUCH) {
            touchPosition touch;
            touchRead(&touch);
            if (action_back(touch.px,touch.py)) break;
            unsigned hit=action_hit(touch.px,touch.py,count);
            if (hit<count) { result=actions[hit].value; break; }
        }
        if (key & KEY_UP) selected=selected ? selected-1 : count-1;
        else if (key & KEY_DOWN) selected=(selected+1)%count;
    }
    // On cancel, the list redraws both screens without a flash of bare artwork.
    if (result!=CANCEL) WorkspaceEnd();
    return result;
}

struct transfer_status {
    unsigned file, count, last_frame, phase;
    const char *name;
    struct transfer_eta eta;
};

static bool progress(void *context, bool verify, uint64_t done, uint64_t total)
{
    struct transfer_status *p = context;
    const bool resuming = !verify && done < nrio_transfer.resume_bytes;
    enum transfer_phase phase = verify ? ETA_VERIFY : resuming ? ETA_RESUME : ETA_COPY;
    const bool changed = !done || (unsigned)phase != p->phase;
    uint32_t now = MenuFrameCount();
    uint64_t limit = resuming ? nrio_transfer.resume_bytes : total;
    unsigned percent = limit ? (unsigned)(done * 100 / limit) : 100;
    bool sample = eta_sample(&p->eta,phase,done,now);
    if (changed) {
        BrowserHelp(verify?"Verifying files":resuming?"Checking partial copy":"Copying files",
                    "Hold B   Stop batch",NULL,NULL,"Current file",p->name);
    }
    // Throttle drawing only. Check cancellation on every transfer callback.
    if (changed || sample || done==total || now-p->last_frame>=12) {
        p->last_frame=now;
        p->phase=phase;
        char eta[31], file[48], amount[32], size[32];
        static char body[256];
        eta_text(eta,&p->eta,limit>done?limit-done:0);
        size_label(amount,done);
        size_label(size,limit);
        snprintf(file,sizeof file,"File %u of %u",p->file,p->count);
        int n=snprintf(body,sizeof body,"%s of %s\n%s",amount,size,eta);
        if (nrio_transfer.resumed)
            n+=snprintf(body+n,sizeof body-n,"\nReused %lu KiB",(unsigned long)(nrio_transfer.resumed/1024));
        if (nrio_transfer.retries || nrio_reads.corrected)
            snprintf(body+n,sizeof body-n,"\nRetries %u    ECC %lu",nrio_transfer.retries,
                     (unsigned long)nrio_reads.corrected);
        BrowserDialog(file,body,"Hold B to stop the batch",percent,-1);
    }
    scanKeys();
    return !(keysHeld() & KEY_B);
}

static void transfer_failure(bool cancelled, const char *name)
{
    char detail[192];
    snprintf(detail, sizeof(detail),
             "%s\n%.30s\n%s at %lu KiB\nRetries %u   ECC %lu\n\n%s",
             cancelled ? "Transfer stopped" : "Transfer failed", display(name,30),
             nrio_transfer.phase ? nrio_transfer.phase : "Copy",
             (unsigned long)(nrio_transfer.offset / 1024), nrio_transfer.retries,
             (unsigned long)nrio_reads.corrected,
             nrio_transfer.retained ? "Partial kept. Paste the same\nitem here again to resume."
                                     : "Source kept.");
    message(detail);
}

// Keep the final directory visible on deep paths.
static const char *path_tail(const char *path)
{
    size_t n=strlen(path);
    if (n<=28) return path;
    const char *tail=path+n-28;
    while (((unsigned char)*tail&0xc0)==0x80) ++tail;
    return tail;
}

static bool confirm_paste(const char *dir, const struct clipboard *clip, const struct volume *volumes,
                          unsigned count, const char *dest_label)
{
    uint64_t total = 0;
    bool all_sizes = true, one_folder = true;
    const char *first = clip->paths[0];
    size_t parent_len = basename_of(first) - first;
    for (unsigned i = 0; i < clip->count; ++i) {
        const char *path = clip->paths[i];
        struct stat st;
        if (stat(path, &st) || !S_ISREG(st.st_mode) || st.st_size < 0) all_sizes = false;
        else total += st.st_size;
        if ((size_t)(basename_of(path) - path) != parent_len ||
            strncasecmp(first, path, parent_len)) one_folder = false;
    }
    bool known;
    uint64_t free = free_bytes(dir, &known);
    const char *source_label = "Source";
    for (unsigned i = 0; i < count; ++i)
        if (!strncasecmp(first, volumes[i].root, strlen(volumes[i].root)))
            source_label = volumes[i].label;
    static char source[PATH_BYTES], body[384];
    char title[48], bytes[32]="Unknown size", space[32]="";
    snprintf(title,sizeof title,"%s %u file%s",clip->mode==CUTTING?"Move":"Copy",
             clip->count,clip->count==1?"":"s");
    if (all_sizes) size_label(bytes,total);
    if (known) size_label(space,free);
    memcpy(source,first,parent_len);
    source[parent_len]=0;
    BrowserHelp("Paste preview","A   Paste","B   Cancel",NULL,
                clip->count==1?"Selected file":"Selection",clip->count==1?basename_of(first):title);
    snprintf(body,sizeof body,"%s total\nFrom %s\n%s\nTo %s\n%s\n%s%s",
             bytes,one_folder?source_label:"multiple folders",one_folder?path_tail(source):"",
             dest_label,path_tail(dir),space,known?" free":"");
    BrowserDialog(title,body,"A   Paste       B   Cancel",-1,-1);
    for (;;) {
        unsigned key = input();
        if (key & KEY_B) return false;
        if (key & KEY_A) return true;
    }
}

enum conflict { STOP, SKIP, KEEP_BOTH, REPLACE };
static enum conflict conflict_menu(const char *name, bool replace_ok)
{
    BrowserHelp("File conflict","D-pad   Move","A   Select","B   Stop batch","Destination exists",name);
    unsigned pos = 0, count = replace_ok ? 3 : 2;
    for (;;) {
        BrowserDialog("Destination exists",replace_ok?"Skip\nKeep both\nReplace":"Skip\nKeep both",
                      "A   Select       B   Stop batch",-1,pos);
        unsigned key = input();
        if (key & KEY_B) return STOP;
        if (key & KEY_A) return (enum conflict)(pos + 1);
        if (key & KEY_UP) pos = (pos + count - 1) % count;
        else if (key & KEY_DOWN) pos = (pos + 1) % count;
    }
}

static bool unique_path(char dest[PATH_BYTES], const char *dir, const char *name)
{
    const char *ext = strrchr(name, '.');
    if (!ext || ext == name) ext = name + strlen(name);
    for (unsigned i = 2; i < 1000; ++i) {
        char suffix[8], candidate[256];
        snprintf(suffix, sizeof(suffix), " (%u)", i);
        size_t space = sizeof(candidate) - 1 - strlen(suffix), ext_size = strlen(ext);
        if (ext_size >= space) return false;
        size_t stem = ext - name;
        if (stem > space - ext_size) stem = space - ext_size;
        while (stem && ((unsigned char)name[stem] & 0xc0) == 0x80) --stem;
        snprintf(candidate, sizeof(candidate), "%.*s%s%s", (int)stem, name, suffix, ext);
        if (!path_join(dest, dir, candidate)) return false;
        struct stat st;
        if (stat(dest, &st)) return errno == ENOENT;
    }
    return false;
}

static void transfer_summary(const char *summary, char done[][32], unsigned count)
{
    BrowserHelp("Transfer results","A / B   Back",count?"X   Toggle file list":NULL,
                count?"D-pad   Scroll file list":NULL,"Batch summary",NULL);
    bool show_files = false;
    unsigned first = 0;
    for (;;) {
        if (show_files) {
            static char names[7*33+1];
            names[0]=0;
            for (unsigned i=first; i<count && i<first+7; ++i) {
                strcat(names,done[i]);
                strcat(names,"\n");
            }
            BrowserDialog("Completed files",names,"D-pad  Scroll   X  Summary   B  Back",-1,-1);
        } else {
            BrowserDialog("Transfer results",summary,count?"X   Completed files     B   Back":"A / B   Back",-1,-1);
        }
        unsigned key = input();
        if (key & (KEY_A | KEY_B)) return;
        if ((key & KEY_X) && count) show_files = !show_files;
        else if (show_files && (key & KEY_UP) && first) --first;
        else if (show_files && (key & KEY_DOWN) && first + 7 < count) ++first;
    }
}

static bool paste(const struct volume *volumes, unsigned count, unsigned volume,
                  const char *dir, struct clipboard *clip)
{
    if (clip->mode == PENDING_SAVE) {
        char owner[NRIO_SAVE_NAME];
        if (strncmp(dir, "sd:/", 4)) {
            message("Paste the pending save on SD.");
            return false;
        }
        if (!nrio_pending_save(owner) || strcasecmp(clip->paths[0] + 5, owner)) {
            message("Pending save changed.\nSelect it again.");
            clear_picks(clip);
            return false;
        }
    }
    if (!confirm_paste(dir, clip, volumes, count, volumes[volume].label)) return false;
    unsigned total = clip->count, i = 0, completed = 0, skipped = 0, failed = 0, warnings = 0;
    bool stopped = false;
    // Paste runs synchronously. Keep large UI buffers out of the DTCM stack.
    static char done_names[MAX_PICK][32];
    static char dest[PATH_BYTES];
    while (completed + skipped + failed < total) {
        const char *source = clip->paths[i];
        const char *name = basename_of(source);
        struct stat st;
        if (!path_join(dest, dir, name)) { ++failed; ++i; continue; }
        bool replace = false;
        bool same_file = !strcasecmp(dest, source);
        bool exists = stat(dest, &st) == 0;
        if (same_file && clip->mode == CUTTING) { ++skipped; ++i; continue; }
        if (exists || same_file) {
            bool other_source = find_pick(clip, dest) >= 0;
            enum conflict choice = conflict_menu(name, exists && S_ISREG(st.st_mode) && !other_source);
            if (choice == STOP) { stopped = true; break; }
            if (choice == SKIP) { ++skipped; ++i; continue; }
            if (choice == KEEP_BOTH && !unique_path(dest, dir, name)) { ++failed; ++i; continue; }
            replace = choice == REPLACE;
        } else if (errno != ENOENT) { ++failed; ++i; continue; }
        struct transfer_status status = {completed + skipped + failed + 1, total, 0, 0, name, {0}};
        nrio_transfer = (struct nrio_transfer_info){0};
        scanKeys();
        if (keysHeld() & KEY_B) { stopped = true; break; }
        BrowserHelp("Preparing transfer","Hold B   Stop batch",NULL,NULL,"Current file",name);
        BrowserDialog("Preparing transfer","Opening files...","Hold B to stop the batch",0,-1);
        enum nrio_file_result result = nrio_file_transfer(source, dest, clip->mode == CUTTING,
                                                         replace, progress, &status);
        if (result == NRIO_FILE_FAILED || (result == NRIO_FILE_CANCELLED && nrio_transfer.retained))
            transfer_failure(result == NRIO_FILE_CANCELLED, name);
        if (result == NRIO_FILE_CANCELLED) { stopped = true; break; }
        if (result == NRIO_FILE_OK || result == NRIO_FILE_SOURCE_KEPT || result == NRIO_FILE_OLD_KEPT) {
            if (result == NRIO_FILE_SOURCE_KEPT) {
                ++warnings;
                message("Copy verified. Could not\nremove the source.");
            } else if (result == NRIO_FILE_OLD_KEPT) {
                ++warnings;
                char notice[96];
                snprintf(notice,sizeof notice,"Copy verified. Old file kept\nas %s in the\ndestination folder.",nrio_transfer.backup_name);
                message(notice);
            }
            strcpy(done_names[completed], display(basename_of(dest), 31));
            ++completed;
            drop_pick(clip, i);
        } else {
            ++failed;
            ++i;
            if (result == NRIO_FILE_BLANK_SAVE)
                message("Save is empty or all FF.\nDestination kept intact.");
            if (result == NRIO_FILE_PENDING_FAILED)
                message("Could not verify live SRAM.\nDestination kept intact.");
            if (result == NRIO_FILE_PENDING_MOVE)
                message("Pending save. Use Copy.");
            if (result == NRIO_FILE_RESTORE_FAILED) {
                char notice[128];
                snprintf(notice,sizeof notice,"Replacement stopped.\nOld file in destination folder\n%s\nSource file kept.",nrio_transfer.backup_name);
                message(notice);
                stopped = true;
                break;
            }
        }
    }
    char summary[160];
    snprintf(summary, sizeof(summary),
             "%s\n\nCompleted: %u of %u\nSkipped:   %u\nFailed:    %u\nWarnings:  %u\nStill queued: %u",
             stopped ? "Transfer stopped" : "Transfer finished", completed, total,
             skipped, failed, warnings, clip->count);
    transfer_summary(summary, done_names, completed);
    return true;
}

static bool folder_poll(void *unused)
{
    (void)unused;
    scanKeys();
    return !nrio_slot1_changed() && !(keysHeld() & KEY_B);
}

static void folder_next_file(void *context, const char *name, unsigned index)
{
    struct transfer_status *status = context;
    // The folder walk frees its path storage before the result dialog.
    static char current[256];
    snprintf(current,sizeof(current),"%s",name);
    status->name = current;
    status->file = index;
}

static bool folder_progress(void *context, bool verify, uint64_t done, uint64_t total)
{
    return folder_poll(NULL) && progress(context, verify, done, total);
}

static bool paste_folder(const char *dir, const char *label, struct clipboard *clip)
{
    const char *source = clip->paths[0];
    const char *name = basename_of(source);
    static char dest[PATH_BYTES];
    if (!path_join(dest, dir, name)) {
        message("Folder path is too long.");
        return false;
    }
    struct nrio_folder_stats stats;
    BrowserHelp("Scanning folder", "B        Cancel", NULL, NULL, "Selected folder", name);
    BrowserDialog("Scanning folder","Counting files and folders...","B   Cancel",-1,-1);
    enum nrio_folder_result result = nrio_folder_copy(source, NULL, &stats,
                                                       folder_poll, NULL, NULL, NULL);
    if (result != NRIO_FOLDER_OK) {
        if (result != NRIO_FOLDER_CANCELLED) message("Could not scan the folder.");
        return false;
    }
    bool known;
    uint64_t free = free_bytes(dir, &known);
    char amount[32],space[32]="";
    static char body[320];
    size_label(amount,stats.bytes);
    if (known) size_label(space,free);
    BrowserHelp("Paste preview","A   Paste","B   Cancel",NULL,"Selected folder",name);
    snprintf(body,sizeof body,"%u files    %s\nFrom\n%s\nTo %s\n%s\n%s%s\nExisting files are kept.",
             stats.files,amount,path_tail(source),label,path_tail(dest),space,known?" free":"");
    BrowserDialog("Copy folder",body,"A   Paste       B   Cancel",-1,-1);
    for (;;) {
        unsigned key = input();
        if (key & KEY_B) return false;
        if (key & KEY_A) break;
    }

    struct transfer_status status = {0, stats.files, 0, 0, name, {0}};
    nrio_transfer = (struct nrio_transfer_info){0};
    result = nrio_folder_copy(source, dest, &stats, folder_poll,
                              folder_next_file, folder_progress, &status);
    if (result == NRIO_FOLDER_OVERLAP) {
        message("Can't copy a folder onto\nitself or into its own tree.");
        return false;
    }
    if (nrio_transfer.retained && result != NRIO_FOLDER_OK)
        transfer_failure(result == NRIO_FOLDER_CANCELLED, status.name);
    char summary[128];
    snprintf(summary, sizeof(summary), "%s\n\nCopied:  %u\nSkipped: %u\nSource kept.",
             result == NRIO_FOLDER_OK ? "Folder copy finished." :
             result == NRIO_FOLDER_CANCELLED ? "Folder copy stopped." :
             "Folder copy failed.", stats.copied, stats.skipped);
    if (result == NRIO_FOLDER_OK) clear_picks(clip);
    message(summary);
    return true;
}

static bool paste_items(const struct volume *volumes, unsigned count, unsigned vol,
                        const char *dir, struct clipboard *clip)
{
    if (!strncmp(dir,"legacy:/",8)) return false;
    nrio_indexed_chunks = 0;
    return clip->folder ? paste_folder(dir, volumes[vol].label, clip) :
                          paste(volumes, count, vol, dir, clip);
}

static bool folder_delete_continue(void)
{
    if (nrio_slot1_changed()) return false;
    scanKeys();
    return !(keysHeld() & KEY_B);
}

static bool delete_folder(const char *path, const char *name, struct clipboard *clip)
{
    if (!confirm("Delete folder?", name)) return false;
    static struct nrio_delete_result result;
    bool ok = nrio_delete_folder(path, false, folder_delete_continue, &result);
    bool recursive = false;
    if (!ok && (result.error == ENOTEMPTY || result.error == EEXIST)) {
        if (!confirm("Delete folder and everything\ninside?", name)) return false;
        recursive = true;
        BrowserHelp("Deleting folder","B   Stop",NULL,NULL,"Selected folder",name);
        BrowserDialog("Deleting folder","Removing folder contents...","B   Stop",-1,-1);
        swiWaitForVBlank();
        ok = nrio_delete_folder(path, true, folder_delete_continue, &result);
    }
    if (ok || recursive) update_picks(clip, path, NULL);
    if (!ok) {
        char report[160];
        snprintf(report,sizeof report,"Removed %u files, %u folders.\nStopped at\n%s",
                 result.files,result.folders,path_tail(*result.failed_path ? result.failed_path : path));
        if (result.error!=ECANCELED)
            snprintf(report+strlen(report),sizeof report-strlen(report),"\nError %d",result.error);
        BrowserDialog(result.error==ECANCELED?"Delete stopped":"Delete failed",report,"A / B   Back",-1,-1);
        while (!(input() & (KEY_A | KEY_B))) {}
    }
    return true; // Refresh even if a failed delete changed some entries.
}

static void parent(char *dir)
{
    char *slash = strrchr(dir, '/');
    if (!slash || !slash[1]) return;
    if (slash > dir && slash[-1] == ':') slash[1] = 0;
    else *slash = 0;
}

static int scan_legacy(uint32_t sector,uint32_t capacity,bool found)
{
    if (nrio_slot1_changed()) return -1;
    char text[128];
    if (!found) {
        scanKeys();
        if (keysHeld() & KEY_B) return -1;
        snprintf(text,sizeof text,"Reading old map locations...\n%lu of %lu MiB",
                 (unsigned long)(sector/2048),(unsigned long)(capacity/2048));
        BrowserDialog("Legacy recovery",text,"Hold B to cancel",sector*100/capacity,-1);
        return 1;
    }
    snprintf(text,sizeof text,"Map at %08lX\nPartial view, first 64 MiB.\nFiles may be older copies.\nCopy to SD only.",
             (unsigned long)sector*512);
    BrowserDialog("Legacy recovery",text,"A Open   X Next   B Cancel",-1,-1);
    for (;;) {
        unsigned k=input();
        if (k&KEY_B) return -1;
        if (k&KEY_X) return 0;
        if (k&KEY_A) return 1;
    }
}

static const char *try_mount_cart(struct volume *target, bool allow_legacy, bool backup)
{
    BrowserHelp("File Browser", "Please wait", NULL, NULL, "Checking N-Card", NULL);
    BrowserDialog("File Browser","Checking N-Card filesystem...","Please wait",0,-1);
    switch (nrioTool_check_cart_filesystem()) {
        case NRIO_CART_FS_PROBE_FAILED: return "N-Card NAND did not respond.";
        case NRIO_CART_FS_NO_MAP:
            if (allow_legacy) {
                BrowserDialog("File Browser","Checking legacy NRIO map...","Please wait",0,-1);
                const char *label=nrio_legacy_mount();
                if (!label && !nrio_slot1_changed() &&
                    confirm("Search for old file maps?\nRead only. May take minutes.","Legacy recovery"))
                    label=nrio_legacy_find(scan_legacy);
                if (label) {
                    *target=(struct volume){"legacy:/",label};
                    return NULL;
                }
            }
            return "No usable N-Card FAT map.";
        default: break;
    }
    *target=(struct volume){"cart:/","N-Card"};
    bool ok=backup ? nrioTool_mount_report_cart() : nrioTool_mount_setup_cart();
    return ok ? NULL : "N-Card FAT mount failed.";
}

static bool toolbar_hit(enum browser_button id, unsigned x, unsigned y)
{
    return y >= BAR_Y && y < BAR_Y + BAR_H &&
           x >= toolbar[id].x && x < toolbar[id].x + toolbar[id].w;
}

static void browse(struct volume *volumes, unsigned count, const char *cart_problem,
                   bool *mounted_here, bool backup)
{
    struct listing list = {0};
    /* Browser paths are only used on the main thread and can share scratch. */
    struct clipboard clip = {0};
    static char dirs[3][PATH_BYTES], path[PATH_BYTES], renamed[PATH_BYTES];
    char names[3][256] = {{0}};
    unsigned cursors[3] = {0};
    for (unsigned i = 0; i < count; ++i) strcpy(dirs[i], volumes[i].root);
    struct stat st;
    if (path_join(path, volumes[0].root, "nrioFiles") &&
        stat(path, &st) == 0 && S_ISDIR(st.st_mode))
        strcpy(dirs[0], path);
    unsigned vol = count>1 && (backup || !strcmp(volumes[1].root,"legacy:/")) ? 1 : 0, selected = 0;
    bool reload = true, opened = false, space_ok = false;
    uint64_t free = 0;
    for (;;) {
        char *dir = dirs[vol];
        const bool legacy=!strcmp(volumes[vol].root,"legacy:/");
        const bool read_only=legacy || (backup && !strcmp(volumes[vol].root,"cart:/"));
        if (reload) {
            opened = read_dir(dir, &list);
            space_ok = false;
            free = read_only ? 0 : free_bytes(volumes[vol].root, &space_ok);
            if (names[vol][0]) {
                for (unsigned i = 0; i < list.size; ++i)
                    if (!strcasecmp(list.items[i].name, names[vol])) { selected = i; break; }
            }
            if (selected >= list.size) selected = list.size ? list.size - 1 : 0;
            reload = false;
        }
        const unsigned start = (selected / LIST_ROWS) * LIST_ROWS;
        const bool queued = clip.count && clip.mode != PICKING;
        const unsigned tabs = count + (cart_problem ? 1 : 0);
        const bool paste_available = queued && opened && !read_only;
        const bool at_root = !strcmp(dir, volumes[vol].root);
        static char status[320];
        if (clip.count == 1) {
            const char *verb = clip.mode == CUTTING ? "Cut" : queued ? "Copy" : "Marked";
            snprintf(status,sizeof status,"%s  %s",verb,basename_of(clip.paths[0]));
        } else if (clip.count) {
            snprintf(status,sizeof status,"%u files %s",clip.count,
                     clip.mode == CUTTING ? "queued to move" : queued ? "queued to copy" : "marked");
        } else if (cart_problem) strcpy(status,"N-Card offline    L/R to retry");
        else if (legacy && nrio_legacy_used_one_fat()) strcpy(status,"Single FAT copy   Verify backup");
        else if (read_only) snprintf(status,sizeof status,"Read only    %u / %u", list.size ? selected+1 : 0,list.size);
        else if (list.incomplete) strcpy(status,"Listing limited");
        else {
            char space[48] = "";
            if (space_ok) {
                unsigned shift = free >= (1u<<20) ? 20 : free >= 1024 ? 10 : 0;
                snprintf(space,sizeof space,"     %lu %s free",(unsigned long)(free>>shift),
                         shift==20 ? "MiB" : shift==10 ? "KiB" : "B");
            }
            snprintf(status,sizeof status,"%u / %u%s",list.size ? selected+1 : 0,list.size,space);
        }
        struct BrowserView view = {
            .path=dir, .status=status, .tab=vol, .tabCount=tabs, .total=list.size,
            .selected=selected, .retry=cart_problem!=NULL, .opened=opened, .atRoot=at_root,
            .queued=queued, .actions=list.size || clip.count, .readOnly=read_only
        };
        for (unsigned i=0;i<tabs;++i)
            view.tabs[i]=i==count ? "N-Card !" : volumes[i].label;
        struct marquee line = {0};
        for (unsigned i=0;i<LIST_ROWS && start+i<list.size;++i) {
            const struct entry *entry=&list.items[start+i];
            bool marked=clip.count && path_join(path,dir,entry->name) && find_pick(&clip,path)>=0;
            view.rows[i]=(struct BrowserRow){entry->name,entry->dir,marked};
            if (start+i==selected)
                line=(struct marquee){entry->name,34,ROW_Y+i*ROW_H+1,browser_width(list.size)-34,WORK_FOCUS,false};
        }
        if ((!line.text || WorkspaceTextWidth(line.text)<=line.width) && WorkspaceTextWidth(dir)>232)
            line=(struct marquee){dir,12,PATH_Y,232,WORK_PANEL,false};
        DrawBrowser(&view,NULL);

        unsigned key = list_input(&line);
        unsigned target = tabs;
        bool touch_paste = false;
        if (key & KEY_TOUCH) {
            touchPosition touch;
            touchRead(&touch);
            unsigned x = touch.px, y = touch.py;
            key = 0;
            for (unsigned tab=0;tab<tabs;++tab)
                if (tab!=vol && browser_tab_hit(x,y,tabs,tab)) target=tab;
            unsigned row=browser_row_hit(x,y,list.size);
            if (row<LIST_ROWS && start+row<list.size) {
                if (start+row==selected) key=KEY_A;
                else selected=start+row;
            } else if (list.size>LIST_ROWS) {
                if (start && browser_page_hit(x,y,false)) key=KEY_LEFT;
                if (start+LIST_ROWS<list.size && browser_page_hit(x,y,true)) key=KEY_RIGHT;
            }
            if (!at_root && toolbar_hit(BROWSE_UP, x, y)) key = KEY_B;
            if (view.actions && toolbar_hit(BROWSE_ACTIONS, x, y)) key = KEY_X;
            if (opened && !read_only && toolbar_hit(BROWSE_NEW_PASTE, x, y)) {
                if (paste_available) touch_paste = true;
                else key = KEY_START;
            }
            if (toolbar_hit(BROWSE_EXIT, x, y)) key = KEY_Y;
        }
        if (nrio_slot1_changed() || (key & KEY_Y)) break;
        if (touch_paste) {
            WorkspaceEnd();
            reload = paste_items(volumes, count, vol, dir, &clip);
        } else if (key & KEY_B) {
            if (!strcmp(dir, volumes[vol].root)) break;
            // Re-select the folder we just left, including on later pages.
            const char *leaf=basename_of(dir);
            if (strlen(leaf)<sizeof names[vol]) strcpy(names[vol],leaf);
            else names[vol][0]=0;
            parent(dir);
            selected = 0;
            reload = true;
        } else if ((key & (KEY_L | KEY_R)) || target < tabs) {
            cursors[vol] = selected;
            if (list.size) strcpy(names[vol], list.items[selected].name);
            else names[vol][0] = 0;
            if (cart_problem && (target == count || target == tabs)) {
                WorkspaceEnd();
                cart_problem = try_mount_cart(&volumes[count],!strcmp(volumes[0].root,"sd:/"),backup);
                if (cart_problem) {
                    message(cart_problem);
                    continue;
                }
                *mounted_here = true;
                strcpy(dirs[count], volumes[count].root);
                vol = count++;
            } else if (count > 1) {
                vol = target < count ? target : (vol + count + (key & KEY_L ? count - 1 : 1)) % count;
            } else continue;
            selected = cursors[vol];
            reload = true;
        } else if (key & KEY_SELECT && list.size && !list.items[selected].dir) {
            if (queued) { WorkspaceEnd(); message("Paste or cancel the queue first."); continue; }
            if (path_join(path, dir, list.items[selected].name)) {
                int mark = find_pick(&clip, path);
                if (mark >= 0) drop_pick(&clip, (unsigned)mark);
                else add_pick(&clip, path);
            }
        } else if (key & KEY_START && opened && !read_only) {
            char name[256] = "";
            if (nrio_edit_name("New folder", name)) {
                bool valid = path_join(path, dir, name);
                if (!valid || mkdir(path, 0777)) message("Could not create folder.");
                reload = true;
            }
        } else if (key & KEY_X) {
            const struct entry *item = list.size ? &list.items[selected] : NULL;
            if (item && !path_join(path, dir, item->name)) item = NULL;
            enum action action = item_menu(&view, item, &clip, !strncmp(dir, "cart:/", 6) && !strcmp(volumes[0].root, "sd:/"),backup);
            switch (action) {
                case COPY_PENDING: {
                    char owner[NRIO_SAVE_NAME];
                    if (!nrio_pending_save(owner)) {
                        message("No valid standard save pending.");
                        break;
                    }
                    snprintf(path, sizeof(path), "cart:%s", owner);
                    if (add_pick(&clip, path)) {
                        clip.mode = PENDING_SAVE;
                        message("Pending save queued.\nPaste it on the SD card.");
                    }
                    break;
                }
                case COPY: case CUT:
                    if (clip.count || add_pick(&clip, path))
                        clip.mode = action == CUT ? CUTTING : COPYING;
                    break;
                case COPY_FOLDER:
                    if (add_pick(&clip, path)) {
                        clip.folder = true;
                        clip.mode = COPYING;
                    }
                    break;
                case PASTE:
                    reload = paste_items(volumes, count, vol, dir, &clip);
                    break;
                case CLEAR_CLIPBOARD:
                    clear_picks(&clip);
                    break;
                case RENAME: {
                    char name[256];
                    strcpy(name, item->name);
                    if (!nrio_edit_name("Rename", name) || !strcmp(name, item->name)) break;
                    struct stat st;
                    if (!path_join(renamed, dir, name) ||
                        !stat(renamed, &st) || errno != ENOENT || rename(path, renamed)) {
                        message("Could not rename. The name\nmay already exist.");
                        break;
                    }
                    update_picks(&clip, path, renamed);
                    strcpy(names[vol], name);
                    reload = true;
                    break;
                }
                case CHECK_LAUNCH: check_rom_file(path, &volumes[vol]); break;
                case DELETE:
                    if (item->dir) reload = delete_folder(path, item->name, &clip);
                    else if (confirm("Delete file?", item->name)) {
                        if (unlink(path)) message("Could not delete file.");
                        else update_picks(&clip, path, NULL);
                        reload = true;
                    }
                    break;
                default: break;
            }
        } else if (list.size) {
            const struct entry *item = &list.items[selected];
            if (key & KEY_UP) selected = selected ? selected - 1 : list.size - 1;
            else if (key & KEY_DOWN) selected = (selected + 1) % list.size;
            else if (key & KEY_LEFT) selected = selected >= LIST_ROWS ? selected - LIST_ROWS : 0;
            else if (key & KEY_RIGHT) selected = selected + LIST_ROWS < list.size ? selected + LIST_ROWS : list.size - 1;
            else if (key & KEY_A) {
                if (!path_join(path,dir,item->name)) {
                    WorkspaceEnd();
                    message("Path too long.");
                    continue;
                }
                if (item->dir) {
                    strcpy(dir, path);
                    names[vol][0] = 0;
                    selected = 0;
                    reload = true;
                } else {
                    struct stat st;
                    if (!stat(path, &st)) {
                        char info[80];
                        snprintf(info, sizeof(info), "%s\n%lu bytes", display(item->name, 31), (unsigned long)st.st_size);
                        WorkspaceEnd();
                        message(info);
                    }
                }
            }
        }
    }
    WorkspaceEnd();
    release(&list);
    clear_picks(&clip);
}

static void run_browser(bool sd, bool slot2, bool slot1_fat, bool backup)
{
    nrio_browser_ecc = true;
    nrio_reads = (struct nrio_read_stats){0};
    SelectBotConsole();
    TopDebugOverlayBegin();
    struct volume volumes[3];
    unsigned count = 0;
    bool mounted_here = false;
    const char *cart_problem = NULL;
    if (sd) volumes[count++] = (struct volume){"sd:/", "SD Card"};
    if (slot2) volumes[count++] = (struct volume){"fat:/", "Slot-2"};
    if (slot1_fat) volumes[count++] = (struct volume){"fat:/", "N-Card"};
    else {
        cart_problem = try_mount_cart(&volumes[count],sd && !slot2,backup);
        mounted_here = cart_problem == NULL;
        if (mounted_here) ++count;
    }
    if (count) browse(volumes, count, cart_problem, &mounted_here, backup);
    else message(cart_problem ? cart_problem : "No mounted storage.");
    if (count && !strcmp(volumes[count-1].root,"legacy:/")) nrio_legacy_unmount();
    else if (mounted_here) nrioTool_unmount_setup_cart();
    nrio_browser_ecc = false;
    WorkspaceEnd();
    TopDebugOverlayEnd();
}

void nrio_backup_browser(void)
{
    run_browser(true,false,false,true);
}

void nrio_file_browser(bool sd, bool slot2, bool slot1_fat)
{
    run_browser(sd,slot2,slot1_fat,false);
}
