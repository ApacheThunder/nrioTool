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
#include "cart/launch-check.h"
#include "file-browser.h"
#include "file-transfer.h"
#include "transfer-eta.h"
#include "../../nrio-driver/ftl/state.h"
#include "save-export.h"
#include "folder-copy.h"
#include "folder-delete.h"
#include "name-editor.h"
#include "udisk/menu/udisk-setup.h"
#include "ui/ui.h"
#include "cart/slot1-watch.h"

enum { PATH_BYTES = 1024, LIST_ROWS = 6, MAX_ENTRIES = 2048 };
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

enum { MARQUEE_GAP = 4 };
struct marquee {
    const char *text;
    unsigned x, y, width;
    bool queued;
};

static void draw_marquee(const struct marquee *line, size_t length, size_t offset)
{
    char window[30];
    for (unsigned i = 0; i < line->width; ++i) {
        size_t pos = offset + i;
        if (pos >= length + MARQUEE_GAP) pos -= length + MARQUEE_GAP;
        const unsigned char c = pos < length ? line->text[pos] : ' ';
        window[i] = c >= 32 && c < 127 ? c : '?';
    }
    window[line->width] = '\0';
    WorkspaceAt(line->x, line->y);
    if (line->queued) BottomConsoleQueuedColor(true);
    fputs(window, stdout);
    if (line->queued) BottomConsoleQueuedColor(false);
}

/* Main-list navigation can repeat. Confirmations still require a fresh press. */
static uint32_t list_input(const struct marquee *line)
{
    // VBlank ticks keep the text motion independent of input and FAT I/O.
    // Only repaint the active text cells, leaving the row and toolbar still.
    enum { START_PAUSE = 48, END_PAUSE = 36, STEP = 9 };
    const size_t length = line->text ? strlen(line->text) : 0;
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
            if (++offset == length + MARQUEE_GAP) offset = 0;
            draw_marquee(line, length, offset);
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
    BrowserHelp("File Browser", "A / B    Back", NULL, NULL, NULL, NULL);
    consoleClear();
    printf("%s\n\n", s);
    nrio_button_legend("A/B Back", NULL);
    while (!(input() & (KEY_A | KEY_B))) {}
}

static bool confirm(const char *question, const char *name)
{
    BrowserHelp("Confirm action", "A        Confirm", "B        Cancel", NULL, NULL, NULL);
    consoleClear();
    printf("%s\n%s\n\n", question, display(name, 31));
    nrio_button_legend("A Confirm   B Cancel", NULL);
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

static void print_size(uint64_t bytes)
{
    if (bytes >= (1u << 20)) printf("%lu MiB", (unsigned long)(bytes >> 20));
    else if (bytes >= 1024) printf("%lu KiB", (unsigned long)(bytes >> 10));
    else printf("%lu B", (unsigned long)bytes);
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
    if (swiCRC16(0xffff, chunk, 0x15e) != (chunk[0x15e] | (uint16_t)chunk[0x15f] << 8) ||
        !nrio_plan_cart_rom(chunk, &plan)) {
        fclose(f);
        message("DS ROM header is not valid\nor is not supported here.");
        return;
    }
    if (bytes < plan.minimum_bytes || (plan.uses_declared_size && bytes < plan.bytes)) {
        fclose(f);
        message("File is shorter than ROM\nheader's used size.");
        return;
    }
    if (chunks > NRIO_LAUNCH_MAX) {
        fclose(f);
        message("ROM exceeds the stock\n16,384-entry table.");
        return;
    }
    consoleClear();
    printf("Check ROM launch\n\n%lu of %u ROM map slots\n\n",
           (unsigned long)chunks, NRIO_LAUNCH_MAX);
    nrio_button_legend("A Scan file  B Back", NULL);
    if (!(input() & KEY_A)) { fclose(f); return; }
    uint32_t done = 0;
    bool ok = fseek(f, 0, SEEK_SET) == 0;
    while (ok && done < chunks) {
        if (!check_continue(NULL)) { fclose(f); message("ROM check cancelled."); return; }
        if (!(done % 64)) {
            consoleClear();
            printf("Checking ROM file\n\nChunk %lu / %lu\n\nB Cancel", (unsigned long)done,
                   (unsigned long)chunks);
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
    snprintf(report, sizeof(report), "ROM file read OK (%lu chunks).\n%s\n\nPhysical map not checked.\nNothing launched or written.",
             (unsigned long)chunks, chain_state);
    message(report);
}

enum action { CANCEL, COPY, COPY_FOLDER, CUT, PASTE, CLEAR_CLIPBOARD, RENAME, DELETE, CHECK_LAUNCH, COPY_PENDING };

static enum action item_menu(const struct entry *item, const struct clipboard *clip, bool opened, bool cart)
{
    struct action_item { enum action value; const char *label; } actions[7];
    unsigned count = 0, selected = 0;
    bool marked = clip->count && clip->mode == PICKING;
    bool queued = clip->count && clip->mode != PICKING;
    if (marked || (!queued && item && !item->dir)) {
        actions[count++] = (struct action_item){COPY, marked ? "Copy marked files" : "Copy"};
        actions[count++] = (struct action_item){CUT, marked ? "Cut marked files" : "Cut"};
    }
    if (!clip->count && item && item->dir)
        actions[count++] = (struct action_item){COPY_FOLDER, "Copy folder"};
    if (queued && opened) actions[count++] = (struct action_item){PASTE, "Paste here"};
    if (clip->count) actions[count++] = (struct action_item){CLEAR_CLIPBOARD,
                            queued ? "Cancel clipboard" : "Clear marks"};
    if (cart && !clip->count)
        actions[count++] = (struct action_item){COPY_PENDING, "Copy pending save"};
    if (item && !item->dir && nds_name(item->name))
        actions[count++] = (struct action_item){CHECK_LAUNCH, "Check ROM launch"};
    if (item) {
        actions[count++] = (struct action_item){RENAME, "Rename"};
        actions[count++] = (struct action_item){DELETE, "Delete"};
    }
    if (!count) {
        message("No file or clipboard item.");
        return CANCEL;
    }
    enum { ACTION_TOP = 48, ACTION_HEIGHT = 16 };
    enum action result = CANCEL;
    BrowserHelp("File actions", "Up/Down  Move   A  Select", "B        Back",
                "Or tap an action.", item ? "Selected item" : NULL, item ? item->name : NULL);
    for (;;) {
        WorkspaceBegin();
        WorkspaceAt(8, 16);
        fputs("File actions", stdout);
        WorkspaceButton(184, 14, 64, 18, "Back", false);
        WorkspaceAt(8, 32);
        fputs(item ? display(item->name, 30) : "Current folder", stdout);
        for (unsigned i = 0; i < count; ++i) {
            const unsigned y = ACTION_TOP + i * ACTION_HEIGHT;
            WorkspaceRect(8, y - 3, 240, 14, i == selected ? WORK_FOCUS : WORK_PANEL);
            if (i == selected) WorkspaceRect(8, y - 3, 2, 14, WORK_ACCENT);
            WorkspaceAt(16, y);
            fputs(actions[i].label, stdout);
        }
        unsigned key = input();
        if (key & KEY_B) break;
        if (key & KEY_A) { result = actions[selected].value; break; }
        if (key & KEY_TOUCH) {
            touchPosition touch;
            touchRead(&touch);
            if (touch.px >= 184 && touch.px < 248 && touch.py >= 14 && touch.py < 32) break;
            if (touch.px >= 8 && touch.px < 248 && touch.py >= ACTION_TOP - 3) {
                const unsigned offset = touch.py - (ACTION_TOP - 3);
                unsigned n = offset / ACTION_HEIGHT;
                if (n < count && offset % ACTION_HEIGHT < 14) {
                    result = actions[n].value;
                    break;
                }
            }
        }
        if (key & KEY_UP) selected = selected ? selected - 1 : count - 1;
        else if (key & KEY_DOWN) selected = (selected + 1) % count;
    }
    WorkspaceEnd();
    return result;
}

struct transfer_status {
    unsigned file, count, last, phase;
    const char *name;
    struct transfer_eta eta;
};

static bool progress(void *context, bool verify, uint64_t done, uint64_t total)
{
    struct transfer_status *p = context;
    unsigned percent = total ? (unsigned)(done * 100 / total) : 100;
    if (!done || (unsigned)verify != p->phase)
        BrowserHelp(verify ? "Verifying files" : "Copying files", "Hold B to stop the batch",
                    NULL, NULL, "Current file", p->name);
    if (!done || (unsigned)verify != p->phase) {
        MenuProgressCancel();
        consoleClear();
        printf("File %u of %u  %s\n\n%s\n", p->file, p->count,
               verify ? "Verifying" : "Copying", display(p->name, 30));
        // The legend supplies its own one-column margin on every row.
        WorkspaceAt(0, 160);
        nrio_button_legend("B Stop batch", NULL);
    }
    const bool resuming = !verify && done < nrio_transfer.resume_bytes;
    enum transfer_phase phase = verify ? ETA_VERIFY : resuming ? ETA_RESUME : ETA_COPY;
    if (eta_sample(&p->eta, phase, done, MenuFrameCount()) || done == total) {
        char line[31];
        eta_text(line, &p->eta, (resuming ? nrio_transfer.resume_bytes : total) - done);
        WorkspaceAt(8, 64);
        printf("%-30s", line);
    }
    if (!done || percent != p->last || (unsigned)verify != p->phase) {
        p->last = percent;
        p->phase = verify;
        char bar[28];
        int n = snprintf(bar, sizeof(bar), "%3u%% [", percent);
        for (unsigned i = 0; i < 20; ++i) bar[n++] = i < percent / 5 ? '#' : '.';
        bar[n++] = ']';
        bar[n] = 0;
        MenuProgressQueue(88, bar);
        WorkspaceAt(8, 112);
        printf("Reused %lu KiB         ", (unsigned long)(nrio_transfer.resumed / 1024));
        WorkspaceAt(8, 128);
        printf("Retry %u   ECC %lu      ", nrio_transfer.retries,
               (unsigned long)nrio_reads.corrected);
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

static void show_path(const char *path)
{
    /* Fit a deep path without hiding its final directory. */
    size_t n = strlen(path);
    if (n > 31) printf("~%s\n", display(path + n - 30, 30));
    else puts(display(path, 31));
}

static bool confirm_paste(const char *dir, const struct clipboard *clip, const struct volume *volumes,
                          unsigned count, const char *dest_label)
{
    BrowserHelp("Paste preview", "A        Paste", "B        Cancel", NULL, NULL, NULL);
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
    consoleClear();
    printf("%s %u file%s\n\n", clip->mode == CUTTING ? "Move" : "Copy",
           clip->count, clip->count == 1 ? "" : "s");
    if (clip->count == 1) printf("%s\n\n", display(basename_of(first), 31));
    else if (all_sizes) { print_size(total); puts(" total\n"); }
    if (one_folder) {
        static char source[PATH_BYTES];
        memcpy(source, first, parent_len);
        source[parent_len] = 0;
        printf("From %s\n", source_label);
        show_path(source);
    } else puts("From multiple folders");
    printf("\nTo %s\n", dest_label);
    show_path(dir);
    if (known) { print_size(free); puts(" free"); }
    putchar('\n');
    nrio_button_legend("A Paste   B Cancel", NULL);
    for (;;) {
        unsigned key = input();
        if (key & KEY_B) return false;
        if (key & KEY_A) return true;
    }
}

enum conflict { STOP, SKIP, KEEP_BOTH, REPLACE };
static enum conflict conflict_menu(const char *name, bool replace_ok)
{
    BrowserHelp("File conflict", "Up/Down  Move   A  Select", "B        Stop batch", NULL, NULL, NULL);
    unsigned pos = 0, count = replace_ok ? 3 : 2;
    static const char *const labels[] = {"Skip", "Keep both", "Replace"};
    for (;;) {
        consoleClear();
        printf("Destination already exists\n%s\n\n", display(name, 31));
        for (unsigned i = 0; i < count; ++i) printf("%c %s\n\n", pos == i ? '>' : ' ', labels[i]);
        nrio_button_legend("A Select   B Stop batch", NULL);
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
    BrowserHelp("Transfer results", "A / B    Back", count ? "X        Toggle file list" : NULL,
                count ? "Up/Down  Scroll file list" : NULL, NULL, NULL);
    bool show_files = false;
    unsigned first = 0;
    for (;;) {
        consoleClear();
        if (show_files) {
            puts("Completed files\n");
            for (unsigned i = first; i < count && i < first + 10; ++i) puts(done[i]);
            putchar('\n');
            nrio_button_legend("Up/Down Scroll  X Summary", "A/B Back");
        } else {
            printf("%s\n\n", summary);
            nrio_button_legend(count ? "X Completed files A/B Back" : "A/B Back", NULL);
        }
        unsigned key = input();
        if (key & (KEY_A | KEY_B)) return;
        if ((key & KEY_X) && count) show_files = !show_files;
        else if (show_files && (key & KEY_UP) && first) --first;
        else if (show_files && (key & KEY_DOWN) && first + 10 < count) ++first;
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
        if (!progress(&status, false, 0, 1)) { stopped = true; break; }
        enum nrio_file_result result = nrio_file_transfer(source, dest, clip->mode == CUTTING,
                                                         replace, progress, &status);
        MenuProgressCancel();
        if (result == NRIO_FILE_FAILED || (result == NRIO_FILE_CANCELLED && nrio_transfer.retained))
            transfer_failure(result == NRIO_FILE_CANCELLED, name);
        if (result == NRIO_FILE_CANCELLED) { stopped = true; break; }
        if (result == NRIO_FILE_OK || result == NRIO_FILE_SOURCE_KEPT || result == NRIO_FILE_OLD_KEPT) {
            if (result == NRIO_FILE_SOURCE_KEPT) {
                ++warnings;
                message("Copy verified. Could not\nremove the source.");
            } else if (result == NRIO_FILE_OLD_KEPT) {
                ++warnings;
                message("Copy verified. Old file kept\nas NRIOxxxx.BAK.");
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
                message("Could not finish replace.\nOld file is NRIOxxxx.BAK.");
                stopped = true;
                break;
            }
        }
    }
    MenuProgressCancel();
    char summary[160];
    snprintf(summary, sizeof(summary),
             "%s\n\nCompleted: %u of %u\nSkipped:   %u\nFailed:    %u\nWarnings:  %u\nStill queued: %u",
             stopped ? "Transfer stopped" : "Transfer finished", completed, total,
             skipped, failed, warnings, clip->count);
    if (nrio_indexed_chunks) snprintf(summary+strlen(summary),sizeof(summary)-strlen(summary),"\nB7 indexed %u chunks",nrio_indexed_chunks);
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
    consoleClear();
    puts("Scanning folder...\n");
    nrio_button_legend("B Cancel", NULL);
    enum nrio_folder_result result = nrio_folder_copy(source, NULL, &stats,
                                                       folder_poll, NULL, NULL, NULL);
    if (result != NRIO_FOLDER_OK) {
        if (result != NRIO_FOLDER_CANCELLED) message("Could not scan the folder.");
        return false;
    }
    BrowserHelp("Paste preview", "A        Paste", "B        Cancel", NULL, NULL, NULL);
    consoleClear();
    printf("Copy folder\n%s\n\n%u files, ", display(name, 31), stats.files);
    print_size(stats.bytes);
    puts("\n\nFrom");
    show_path(source);
    printf("To %s\n", label);
    show_path(dest);
    bool known;
    uint64_t free = free_bytes(dir, &known);
    if (known) { print_size(free); puts(" free"); }
    puts("\nExisting files are kept.\n");
    nrio_button_legend("A Paste   B Cancel", NULL);
    for (;;) {
        unsigned key = input();
        if (key & KEY_B) return false;
        if (key & KEY_A) break;
    }

    struct transfer_status status = {0, stats.files, 0, 0, name, {0}};
    nrio_transfer = (struct nrio_transfer_info){0};
    result = nrio_folder_copy(source, dest, &stats, folder_poll,
                              folder_next_file, folder_progress, &status);
    MenuProgressCancel();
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
    if (nrio_indexed_chunks) snprintf(summary+strlen(summary),sizeof(summary)-strlen(summary),"\nB7 indexed %u chunks",nrio_indexed_chunks);
    if (result == NRIO_FOLDER_OK) clear_picks(clip);
    message(summary);
    return true;
}

static bool paste_items(const struct volume *volumes, unsigned count, unsigned vol,
                        const char *dir, struct clipboard *clip)
{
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
        consoleClear();
        printf("Deleting folder\n%s\n\n", display(name, 31));
        nrio_button_legend("B Stop", NULL);
        swiWaitForVBlank();
        ok = nrio_delete_folder(path, true, folder_delete_continue, &result);
    }
    if (ok || recursive) update_picks(clip, path, NULL);
    if (!ok) {
        consoleClear();
        puts(result.error == ECANCELED ? "Delete stopped." : "Delete failed.");
        printf("Removed %u files, %u folders.\n\nStopped at:\n", result.files, result.folders);
        show_path(*result.failed_path ? result.failed_path : path);
        if (result.error != ECANCELED) printf("Error %d\n", result.error);
        nrio_button_legend("A/B Back", NULL);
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

static const char *try_mount_cart(void)
{
    BrowserHelp("File Browser", "Checking N-Card filesystem", NULL, NULL, NULL, NULL);
    consoleClear();
    puts("Checking N-Card filesystem...");
    switch (nrioTool_check_cart_filesystem()) {
        case NRIO_CART_FS_PROBE_FAILED: return "N-Card NAND did not respond.";
        case NRIO_CART_FS_NO_MAP: return "No usable N-Card FAT map.";
        default: break;
    }
    return nrioTool_mount_setup_cart() ? NULL : "N-Card FAT mount failed.";
}

enum { BROWSE_TOOLBAR_Y = 164, BROWSE_TOOLBAR_H = 26 };
enum browser_button { BROWSE_UP, BROWSE_ACTIONS, BROWSE_NEW_PASTE, BROWSE_EXIT };
static const struct { unsigned x, w; } toolbar[] = {
    [BROWSE_UP] = {8, 48}, [BROWSE_ACTIONS] = {60, 72},
    [BROWSE_NEW_PASTE] = {136, 60}, [BROWSE_EXIT] = {200, 48},
};

static void toolbar_button(enum browser_button id, const char *label, bool focus)
{
    WorkspaceButton(toolbar[id].x, BROWSE_TOOLBAR_Y, toolbar[id].w, BROWSE_TOOLBAR_H, label, focus);
}

static bool toolbar_hit(enum browser_button id, unsigned x, unsigned y)
{
    return y >= BROWSE_TOOLBAR_Y && y < BROWSE_TOOLBAR_Y + BROWSE_TOOLBAR_H &&
           x >= toolbar[id].x && x < toolbar[id].x + toolbar[id].w;
}

static void browse(struct volume *volumes, unsigned count, const char *cart_problem,
                   bool *mounted_here)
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
    unsigned vol = 0, selected = 0;
    bool reload = true, opened = false, space_ok = false;
    uint64_t free = 0;
    for (;;) {
        char *dir = dirs[vol];
        if (reload) {
            opened = read_dir(dir, &list);
            free = free_bytes(volumes[vol].root, &space_ok);
            if (names[vol][0]) {
                for (unsigned i = 0; i < list.size; ++i)
                    if (!strcasecmp(list.items[i].name, names[vol])) { selected = i; break; }
            }
            if (selected >= list.size) selected = list.size ? list.size - 1 : 0;
            reload = false;
        }
        enum { ROW_TOP = 56, ROW_H = 16, ROW_EDGE = ROW_TOP - 3 };
        const unsigned start = (selected / LIST_ROWS) * LIST_ROWS;
        const bool queued = clip.count && clip.mode != PICKING;
        const unsigned tabs = count + (cart_problem ? 1 : 0);
        const unsigned tab_width = 240 / tabs;
        const unsigned list_width = list.size > LIST_ROWS ? 216 : 240;
        const bool paste_available = queued && opened;
        const bool at_root = !strcmp(dir, volumes[vol].root);
        const struct entry *current = list.size ? &list.items[selected] : NULL;
        char navigation[30];
        snprintf(navigation, sizeof(navigation), "%s%s%s",
                 cart_problem ? "L/R Retry  " : tabs > 1 ? "L/R Drive  " : "",
                 at_root ? "B Exit" : "B Up",
                 opened ? "  START New" : "");
        BrowserHelp("File Browser",
                    "D-pad Move / page   Y Exit",
                    current ? (current->dir ? "A Open      X Actions" : "A Details   X Actions")
                            : clip.count ? "X Actions" : NULL,
                    navigation,
                    current && !current->dir && !queued ? "SELECT Mark / unmark file" :
                    paste_available ? "Tap Paste to use clipboard" :
                    current ? (current->dir ? "Selected folder" : "Selected file") : "Current path",
                    current ? current->name : dir);
        WorkspaceBegin();
        for (unsigned i = 0; i < tabs; ++i)
            WorkspaceButton(8 + i * tab_width, 14, tab_width - (i + 1 < tabs ? 4 : 0), 20,
                            i == count ? "N-Card !" : volumes[i].label, i == vol);

        WorkspaceRect(8, 37, 240, 14, WORK_INPUT);
        WorkspaceAt(16, 40);
        const size_t path_len = strlen(dir);
        const unsigned name_width = list_width == 240 ? 26 : 23;
        const bool long_selection = current && strlen(current->name) > name_width;
        struct marquee line = {0};
        if (path_len > 29 && !long_selection) {
            line = (struct marquee){dir, 16, 40, 29, false};
            fputs(display(dir, 29), stdout);
        } else if (path_len > 29) {
            putchar('<');
            fputs(display(dir + path_len - 28, 28), stdout);
        } else fputs(display(dir, 29), stdout);
        for (unsigned i = 0; i < LIST_ROWS; ++i) {
            unsigned n = start + i, y = ROW_TOP + i * ROW_H;
            if (n >= list.size && i) break;
            WorkspaceRect(8, y - 3, list_width, 14, list.size && n == selected ? WORK_FOCUS : WORK_PANEL);
            if (list.size && n == selected) WorkspaceRect(8, y - 3, 2, 14, WORK_ACCENT);
            WorkspaceAt(16, y);
            if (n < list.size) {
                const struct entry *entry = &list.items[n];
                bool marked = clip.count && path_join(path, dir, entry->name) && find_pick(&clip, path) >= 0;
                printf("%c ", marked ? '*' : entry->dir ? '/' : ' ');
                if (queued && marked) BottomConsoleQueuedColor(true);
                fputs(display(entry->name, name_width), stdout);
                if (n == selected && long_selection)
                    line = (struct marquee){entry->name, 32, y, name_width, queued && marked};
                if (queued && marked) BottomConsoleQueuedColor(false);
            } else if (!i) fputs(opened ? "Empty folder" : "Could not open folder", stdout);
        }
        if (start) WorkspaceButton(228, 54, 20, 40, "^", false);
        if (start + LIST_ROWS < list.size) WorkspaceButton(228, 105, 20, 40, "v", false);

        WorkspaceRect(8, 149, 240, 12, WORK_INPUT);
        WorkspaceAt(16, 152);
        if (clip.count) {
            if (queued) BottomConsoleQueuedColor(true);
            if (clip.count == 1) {
                const char *verb = clip.mode == CUTTING ? "Cut:" : queued ? "Copy:" : "Mark:";
                printf("%s %s", verb, display(basename_of(clip.paths[0]), 24));
            } else printf("%u files %s", clip.count, clip.mode == CUTTING ? "queued to move" : queued ? "queued to copy" : "marked");
            if (queued) BottomConsoleQueuedColor(false);
        } else if (cart_problem) fputs("N-Card offline", stdout);
        else if (list.incomplete) fputs("Listing limited", stdout);
        else if (list.size || space_ok) {
            if (list.size) printf("%u/%u", selected + 1, list.size);
            if (space_ok) { if (list.size) fputs("  |  ", stdout); print_size(free); fputs(" free", stdout); }
        }
        if (!at_root) toolbar_button(BROWSE_UP, "Up", false);
        if (current || clip.count) toolbar_button(BROWSE_ACTIONS, "Actions", false);
        if (opened) toolbar_button(BROWSE_NEW_PASTE, paste_available ? "Paste" : "New", paste_available);
        toolbar_button(BROWSE_EXIT, "Exit", false);

        unsigned key = list_input(&line);
        unsigned target = tabs;
        bool touch_paste = false;
        if (key & KEY_TOUCH) {
            touchPosition touch;
            touchRead(&touch);
            unsigned x = touch.px, y = touch.py;
            key = 0;
            if (y >= 14 && y < 34 && x >= 8) {
                unsigned tab = (x - 8) / tab_width;
                if (tab < tabs && (x - 8) % tab_width < tab_width - (tab + 1 < tabs ? 4 : 0) && tab != vol)
                    target = tab;
            } else if (y >= ROW_EDGE && y < ROW_EDGE + LIST_ROWS * ROW_H && x >= 8 && x < 8 + list_width) {
                unsigned n = start + (y - ROW_EDGE) / ROW_H;
                if (n < list.size && (y - ROW_EDGE) % ROW_H < 14) {
                    if (n == selected) key = KEY_A;
                    else selected = n;
                }
            } else if (x >= 228 && x < 248) {
                if (start && y >= 54 && y < 94) key = KEY_LEFT;
                if (start + LIST_ROWS < list.size && y >= 105 && y < 145) key = KEY_RIGHT;
            }
            if (!at_root && toolbar_hit(BROWSE_UP, x, y)) key = KEY_B;
            if ((current || clip.count) && toolbar_hit(BROWSE_ACTIONS, x, y)) key = KEY_X;
            if (opened && toolbar_hit(BROWSE_NEW_PASTE, x, y)) {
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
            parent(dir);
            names[vol][0] = 0;
            selected = 0;
            reload = true;
        } else if ((key & (KEY_L | KEY_R)) || target < tabs) {
            cursors[vol] = selected;
            if (list.size) strcpy(names[vol], list.items[selected].name);
            else names[vol][0] = 0;
            if (cart_problem && (target == count || target == tabs)) {
                WorkspaceEnd();
                cart_problem = try_mount_cart();
                if (cart_problem) {
                    message(cart_problem);
                    continue;
                }
                *mounted_here = true;
                volumes[count] = (struct volume){"cart:/", "N-Card"};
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
        } else if (key & KEY_START && opened) {
            char name[256] = "";
            if (nrio_edit_name("New folder", name)) {
                bool valid = path_join(path, dir, name);
                if (!valid || mkdir(path, 0777)) message("Could not create folder.");
                reload = true;
            }
        } else if (key & KEY_X) {
            const struct entry *item = list.size ? &list.items[selected] : NULL;
            if (item && !path_join(path, dir, item->name)) item = NULL;
            enum action action = item_menu(item, &clip, opened, !strncmp(dir, "cart:/", 6) && !strcmp(volumes[0].root, "sd:/"));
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
            if (!path_join(path, dir, item->name)) continue;
            if (key & KEY_UP) selected = selected ? selected - 1 : list.size - 1;
            else if (key & KEY_DOWN) selected = (selected + 1) % list.size;
            else if (key & KEY_LEFT) selected = selected >= LIST_ROWS ? selected - LIST_ROWS : 0;
            else if (key & KEY_RIGHT) selected = selected + LIST_ROWS < list.size ? selected + LIST_ROWS : list.size - 1;
            else if (key & KEY_A) {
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

void nrio_file_browser(bool sd, bool slot2, bool slot1_fat)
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
        cart_problem = try_mount_cart();
        mounted_here = cart_problem == NULL;
        if (mounted_here) volumes[count++] = (struct volume){"cart:/", "N-Card"};
    }
    if (count) browse(volumes, count, cart_problem, &mounted_here);
    else message(cart_problem ? cart_problem : "No mounted storage.");
    if (mounted_here) nrioTool_unmount_setup_cart();
    nrio_browser_ecc = false;
    TopDebugOverlayEnd();
}
