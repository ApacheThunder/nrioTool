#include <nds.h>
#include <stdio.h>
#include <string.h>

#include "file-transfer.h"
#include "name-editor.h"
#include "slot1-watch.h"
#include "ui.h"

enum { KEY_TOP = 60, KEY_STEP = 24, KEY_HEIGHT = 22, KEY_ROWS = 5, VIEW = 28 };
enum edit_key { EDIT_SPACE = 256, EDIT_ERASE, EDIT_CASE, EDIT_SYMBOLS, EDIT_SAVE, EDIT_CANCEL };
struct key { unsigned x, w, code; const char *label; };

static const char *const letters[] = {"1234567890", "qwertyuiop", "asdfghjkl", "zxcvbnm-_."};
static const char *const symbols[] = {"!@#$%^&()+", "-_=~`[]{}'", ",.;", "0123456789"};
static const struct key editing[] = {
    {8, 54, EDIT_CASE, "Shift"}, {64, 46, EDIT_SYMBOLS, "Sym"},
    {112, 78, EDIT_SPACE, "Space"}, {192, 56, EDIT_ERASE, "Del"},
};

static unsigned key_count(unsigned row, bool symbol)
{
    return row < 4 ? strlen((symbol ? symbols : letters)[row]) : 4;
}

/* The same pixel bounds are used to paint, hit-test and move between rows. */
static struct key key_at(unsigned row, unsigned col, bool symbol, bool upper)
{
    if (row == 4) return editing[col];
    unsigned c = (unsigned char)(symbol ? symbols : letters)[row][col];
    if (upper && c >= 'a' && c <= 'z') c += 'A' - 'a';
    return (struct key){(256 - key_count(row, symbol) * 24) / 2 + 24 * col, 22, c, NULL};
}

static unsigned nearest(unsigned target, unsigned row, bool symbol)
{
    unsigned best = 0, nearest_distance = 256;
    for (unsigned i = 0; i < key_count(row, symbol); ++i) {
        struct key key = key_at(row, i, symbol, false);
        unsigned centre = key.x + key.w / 2;
        unsigned distance = target > centre ? target - centre : centre - target;
        if (distance < nearest_distance) { best = i; nearest_distance = distance; }
    }
    return best;
}

/* Keep an existing UTF-8 filename editable without splitting a character.
 * Apache's console font is ASCII, so each non-ASCII character gets one '?'. */
static unsigned next_char(const char *name, unsigned pos, unsigned len)
{
    if (pos < len) do { ++pos; } while (pos < len && ((unsigned char)name[pos] & 0xc0) == 0x80);
    return pos;
}

static unsigned prev_char(const char *name, unsigned pos)
{
    if (pos) do { --pos; } while (pos && ((unsigned char)name[pos] & 0xc0) == 0x80);
    return pos;
}

static unsigned columns_between(const char *name, unsigned start, unsigned end)
{
    unsigned columns = 0;
    while (start < end) { start = next_char(name, start, end); ++columns; }
    return columns;
}

static void draw_editor(const char *title, const char *name, unsigned len, unsigned cursor,
                        unsigned offset, unsigned row, unsigned col, bool symbol,
                        bool upper, const char *hint)
{
    WorkspaceBegin();
    WorkspaceAt(8, 24);
    printf("%.15s", title);
    WorkspaceButton(144, 18, 56, 18, "Cancel", false);
    WorkspaceButton(202, 18, 46, 18, "Save", true);
    WorkspaceRect(8, 37, 240, 19, WORK_INPUT);
    WorkspaceRect(8, 55, 240, 1, WORK_EDGE);
    WorkspaceAt(8, 40);
    putchar(offset ? '<' : ' ');
    unsigned i = offset, cell = 0;
    while (i < len && cell++ < VIEW) {
        unsigned char c = name[i];
        putchar(c >= 32 && c < 127 ? c : '?');
        i = next_char(name, i, len);
    }
    if (i < len) { WorkspaceAt(240, 40); putchar('>'); }
    WorkspaceRect(16 + 8 * columns_between(name, offset, cursor), 50, 6, 2, WORK_ACCENT);
    for (unsigned r = 0; r < KEY_ROWS; ++r) {
        for (unsigned c = 0; c < key_count(r, symbol); ++c) {
            struct key key = key_at(r, c, symbol, upper);
            const char letter[] = {(char)key.code, 0};
            const unsigned y = KEY_TOP + KEY_STEP * r;
            WorkspaceButton(key.x, y, key.w, KEY_HEIGHT,
                            key.label ? key.label : letter, r == row && c == col);
            // Keep the selected mode visible even after focus moves to another key.
            if ((key.code == EDIT_CASE && upper && !symbol) ||
                (key.code == EDIT_SYMBOLS && symbol))
                WorkspaceRect(key.x + 6, y + KEY_HEIGHT - 4, key.w - 12, 2, WORK_ACCENT);
        }
    }
    WorkspaceAt(8, 184);
    if (hint) {
        BottomConsoleQueuedColor(true);
        fputs(hint, stdout);
        BottomConsoleQueuedColor(false);
    }
    else printf("%s  L/R Cursor  X Del  B Back", symbol ? "SYM" : upper ? "ABC" : "abc");
}

bool nrio_edit_name(const char *title, char name[256])
{
    unsigned row = 1, col = 0, len = strlen(name), cursor = len, offset = 0;
    bool upper = false, symbol = false, saved = false;
    const char *hint = NULL;
    unsigned previous = 0, held_frames = 0, touch_frames = 0;
    bool touch_delete = false;
    const unsigned repeat_mask = KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT |
                                 KEY_L | KEY_R | KEY_X;
    for (;;) {
        if (cursor < offset) offset = cursor;
        while (columns_between(name, offset, cursor) >= VIEW) offset = next_char(name, offset, len);
        draw_editor(title, name, len, cursor, offset, row, col, symbol, upper, hint);

        unsigned buttons;
        do {
            swiWaitForVBlank();
            if (nrio_slot1_changed()) goto done;
            scanKeys();
            buttons = keysDown();
            const unsigned held = keysHeld() & repeat_mask;
            if (held && held == previous) {
                if (++held_frames >= 18 && (held_frames - 18) % 5 == 0) buttons |= held;
            } else {
                previous = held;
                held_frames = 0;
            }
            if (touch_delete) {
                touchPosition touch = {0};
                if (keysHeld() & KEY_TOUCH) touchRead(&touch);
                if (touch.px < 192 || touch.px >= 248 || touch.py < 156 || touch.py >= 178)
                    touch_delete = false;
                else if (++touch_frames >= 18 && (touch_frames - 18) % 5 == 0)
                    buttons |= KEY_X;
            }
        } while (!buttons);

        unsigned code = 0;
        if (buttons & KEY_TOUCH) {
            touchPosition touch;
            touchRead(&touch);
            if (touch.py >= 18 && touch.py < 36) {
                if (touch.px >= 144 && touch.px < 200) code = EDIT_CANCEL;
                if (touch.px >= 202 && touch.px < 248) code = EDIT_SAVE;
            } else if (touch.py >= 37 && touch.py < 56) {
                unsigned cell = touch.px / 8;
                cursor = offset;
                if (cell < 2) cursor = prev_char(name, offset);
                else for (unsigned i = 2; i < cell && cursor < len; ++i)
                    cursor = next_char(name, cursor, len);
            } else if (touch.py >= KEY_TOP && touch.py < KEY_TOP + KEY_ROWS * KEY_STEP) {
                unsigned target = (touch.py - KEY_TOP) / KEY_STEP;
                if ((touch.py - KEY_TOP) % KEY_STEP < KEY_HEIGHT) {
                    for (unsigned i = 0; i < key_count(target, symbol); ++i) {
                        struct key key = key_at(target, i, symbol, upper);
                        if (touch.px < key.x || touch.px >= key.x + key.w) continue;
                        row = target;
                        col = i;
                        code = key.code;
                        if (code == EDIT_ERASE) { touch_delete = true; touch_frames = 0; }
                        break;
                    }
                }
            }
        } else if (buttons & KEY_B) code = EDIT_CANCEL;
        else if (buttons & KEY_START) code = EDIT_SAVE;
        else if (buttons & KEY_X) code = EDIT_ERASE;
        else if (buttons & KEY_Y) code = EDIT_CASE;
        else if (buttons & KEY_SELECT) code = EDIT_SYMBOLS;
        else if (buttons & KEY_L) cursor = prev_char(name, cursor);
        else if (buttons & KEY_R) cursor = next_char(name, cursor, len);
        else if (buttons & KEY_A) code = key_at(row, col, symbol, upper).code;
        else if (buttons & (KEY_UP | KEY_DOWN)) {
            struct key key = key_at(row, col, symbol, upper);
            row = (row + (buttons & KEY_UP ? KEY_ROWS - 1 : 1)) % KEY_ROWS;
            col = nearest(key.x + key.w / 2, row, symbol);
        } else if (buttons & (KEY_LEFT | KEY_RIGHT)) {
            unsigned width = key_count(row, symbol);
            col = (col + (buttons & KEY_LEFT ? width - 1 : 1)) % width;
        }
        if (!code) continue;
        hint = NULL;
        switch (code) {
            case EDIT_CANCEL: goto done;
            case EDIT_SAVE:
                if (nrio_file_valid_name(name)) { saved = true; goto done; }
                hint = "Enter a valid FAT name";
                break;
            case EDIT_SYMBOLS:
                symbol = !symbol;
                if (col >= key_count(row, symbol)) col = key_count(row, symbol) - 1;
                break;
            case EDIT_CASE:
                upper = !upper;
                symbol = false;
                if (col >= key_count(row, symbol)) col = key_count(row, symbol) - 1;
                break;
            case EDIT_ERASE:
                if (cursor) {
                    unsigned prev = prev_char(name, cursor);
                    memmove(name + prev, name + cursor, len - cursor + 1);
                    len -= cursor - prev;
                    cursor = prev;
                    if (offset > cursor) offset = cursor;
                }
                break;
            default:
                if (len < 255) {
                    memmove(name + cursor + 1, name + cursor, len - cursor + 1);
                    name[cursor++] = code == EDIT_SPACE ? ' ' : (char)code;
                    ++len;
                } else hint = "Filename is full";
                break;
        }
    }
done:
    WorkspaceEnd();
    return saved;
}
