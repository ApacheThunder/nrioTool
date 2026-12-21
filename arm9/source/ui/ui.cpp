#include <nds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ui.h"
#include "browser-art.h"
#include "font.h"

#include "topScreen.h"
#include "topScreenDebug.h"
#include "botConsole.h"

static PrintConsole tpConsole;
static PrintConsole btConsole;
static unsigned queuedPalette = 15;

static int bg;
static int bgSub;
static bool workspaceActive, pickerPalette;
static u8 menuShadow[256];
static bool menuShadowReady;
static bool topDebug;
static volatile bool topOverlayActive;
static bool topOverlayPreviousDebug;
static u16 topOverlayMap[32 * 32];
static int topOverlayX, topOverlayY;

bool TopSelected = false;

void SelectTopConsole() { consoleSelect(&tpConsole); }
void SelectBotConsole() { consoleSelect(&btConsole); }
int BottomConsoleRow() { return btConsole.windowY; }
void BottomConsoleQueuedColor(bool enabled) {
	btConsole.fontCurPal = (enabled ? queuedPalette : 15) << 12;
}

static void RestoreBottomArt() {
	dmaCopy(botConsoleBitmap, bgGetGfxPtr(bgSub), botConsoleBitmapLen);
	dmaCopy(botConsolePal, BG_PALETTE_SUB, botConsolePalLen);
	BG_PALETTE_SUB[255] = RGB15(31,31,31);
	if (queuedPalette != 15) BG_PALETTE_SUB[queuedPalette * 16 + 15] = RGB15(31, 8, 8);
}

void WorkspaceRect(unsigned x, unsigned y, unsigned w, unsigned h, unsigned color) {
	// Bitmap VRAM accepts halfword writes, so paint two palette indices at once.
	const u16 pair = color * 0x0101;
	volatile u16 *pixels = bgGetGfxPtr(bgSub);
	for (unsigned row = y; row < y + h; ++row) {
		volatile u16 *line = pixels + row * 128 + x / 2;
		for (unsigned i = 0; i < w / 2; ++i) line[i] = pair;
	}
}

static void BeginPanel(bool menu) {
	SelectBotConsole();
	consoleClear();
	BottomConsoleQueuedColor(false);
	if (!workspaceActive || menu!=pickerPalette) {
		workspaceActive=true;
		pickerPalette=menu;
		picker::palette(BG_PALETTE_SUB,botConsolePal,menu);
	}
}

// Shared with the workspace label strip. Only one screen is active at a time.
static u8 pixels[256*192] __attribute__((aligned(32)));

void WorkspaceBegin() {
	BeginPanel(false);
	picker::backdrop(pixels,reinterpret_cast<const u8 *>(botConsoleBitmap));
	DC_FlushRange(pixels,sizeof pixels);
	dmaCopy(pixels,bgGetGfxPtr(bgSub),sizeof pixels);
}

void DrawPicker(const char *title, const char *const *names, unsigned count,
                unsigned first, unsigned selected, bool exits) {
	picker::render(pixels,reinterpret_cast<const u8 *>(botConsoleBitmap),title,names,{count,first,selected},exits);
	DC_FlushRange(pixels,sizeof pixels);
	swiWaitForVBlank();
	BeginPanel(true);
	dmaCopy(pixels,bgGetGfxPtr(bgSub),sizeof pixels);
}

static void PublishBrowser(bool top, bool wait) {
	DC_FlushRange(pixels,sizeof pixels);
	if (wait) swiWaitForVBlank();
	if (top) {
		SelectTopConsole();
		consoleClear();
		browserArt::colors(BG_PALETTE,botConsolePal);
		dmaCopy(pixels,bgGetGfxPtr(bg),sizeof pixels);
		SelectBotConsole();
	} else {
		BeginPanel(true);
		browserArt::colors(BG_PALETTE_SUB,botConsolePal);
		dmaCopy(pixels,bgGetGfxPtr(bgSub),sizeof pixels);
	}
}

void DrawBrowser(const BrowserView *view, const BrowserActions *actions) {
	browserArt::Canvas canvas{pixels,reinterpret_cast<const u8 *>(botConsoleBitmap)};
	canvas.topScreen(*view,actions);
	PublishBrowser(true,true);
	if (actions) canvas.actionScreen(*actions);
	else canvas.bottomScreen(*view);
	PublishBrowser(false,true);
}

void BrowserDialog(const char *title,const char *body,const char *controls,int percent,int focus) {
	browserArt::Canvas canvas{pixels,reinterpret_cast<const u8 *>(botConsoleBitmap)};
	canvas.dialog(title,body,controls,percent,focus);
	// Never wait a frame per chunk while the transfer callback owns I/O.
	PublishBrowser(false,percent<0);
}

void WorkspaceEnd() {
	if (!workspaceActive) return;
	workspaceActive = false;
	SelectBotConsole();
	consoleClear();
	BottomConsoleQueuedColor(false);
	RestoreBottomArt();
}

void WorkspaceAt(unsigned x, unsigned y) {
	btConsole.cursorX = x / 8;
	btConsole.cursorY = y / 8 - btConsole.windowY;
}

unsigned WorkspaceTextWidth(const char *text) {
	return ui::measure(text);
}

static void DrawLabel(unsigned x, unsigned y, unsigned w, const char *label, unsigned bg,
                      bool queued, int offset, ui::Align alignment) {
	if (x>=256 || y>192-ui::lineHeight || w>256-x || w<10) return;
	// The 8-bit BG cannot be written one byte at a time. Keep both ends even.
	if (x&1) { ++x; --w; }
	w&=~1u;
	const bool active=bg==WORK_FOCUS;
	picker::Ink ink=queued?(active?picker::ActiveMark:picker::Mark):
	    active?picker::Selected:bg==WORK_INPUT?picker::Field:bg==WORK_KEY?picker::Key:
	    bg==WORK_BG?picker::Title:picker::Normal;
	for (unsigned i=0;i<ui::lineHeight;++i) memset(pixels+i*256,bg,w);
	picker::text(pixels,0,0,w,label,ink,alignment,offset);
	volatile u16 *vram=bgGetGfxPtr(bgSub);
	for (unsigned row=0;row<ui::lineHeight;++row) {
		const u8 *src=pixels+row*256;
		volatile u16 *dst=vram+(y+row)*128+x/2;
		for (unsigned i=0;i<w;i+=2) dst[i/2]=src[i]|src[i+1]<<8;
	}
}

void WorkspaceLabel(unsigned x, unsigned y, unsigned width, const char *text,
                    unsigned background, bool queued, int offset) {
	DrawLabel(x,y,width,text,background,queued,offset,ui::Left);
}

void WorkspaceFooter(const char *label) {
	WorkspaceRect(8,172,240,18,WORK_PANEL);
	DrawLabel(12,173,232,label,WORK_PANEL,false,-1,ui::Center);
}

void WorkspaceButton(unsigned x, unsigned y, unsigned w, unsigned h, const char *label, bool focused) {
	WorkspaceRect(x+2,y,w-4,h,focused?WORK_ACCENT:WORK_EDGE);
	WorkspaceRect(x,y+2,w,h-4,focused?WORK_FOCUS:WORK_KEY);
	DrawLabel(x+2,y+(h-ui::lineHeight)/2,w-4,label,focused?WORK_FOCUS:WORK_KEY,false,-1,ui::Center);
}

void MenuCanvasBegin() {
	if (workspaceActive) WorkspaceEnd();
	SelectBotConsole();
	consoleClear();
	BottomConsoleQueuedColor(false);
	dmaCopy(botConsoleBitmap, bgGetGfxPtr(bgSub), botConsoleBitmapLen);

	if (menuShadowReady) return;
	menuShadowReady = true;
	// Reuse the backdrop's existing colors so pixels outside menu panels
	// stay untouched. Ignore unused entries and preserve the art's blue tint.
	const u16 *palette = botConsolePal;
	const u8 *art = reinterpret_cast<const u8 *>(botConsoleBitmap);
	bool used[256] = {};
	for (unsigned i = 0; i < botConsoleBitmapLen; ++i) used[art[i]] = true;
	for (unsigned src = 0; src < 256; ++src) {
		const u16 color = palette[src];
		const int r = (color & 31) * 2 / 3;
		const int g = ((color >> 5) & 31) * 2 / 3;
		const int b = ((color >> 10) & 31) * 3 / 4;
		int best = 3 * 32 * 32;
		menuShadow[src] = src;
		for (unsigned dst = 1; dst < botConsolePalLen / 2 && dst < 255; ++dst) {
			if (!used[dst] || !(palette[dst] & 0x7fff)) continue;
			if (queuedPalette != 15 && dst == queuedPalette * 16 + 15) continue;
			const int dr = (palette[dst] & 31) - r;
			const int dg = ((palette[dst] >> 5) & 31) - g;
			const int db = ((palette[dst] >> 10) & 31) - b;
			const int distance = dr * dr + dg * dg + db * db;
			if (distance < best) { best = distance; menuShadow[src] = dst; }
		}
	}
}

void MenuCanvasEnd() {
	consoleClear();
	dmaCopy(botConsoleBitmap, bgGetGfxPtr(bgSub), botConsoleBitmapLen);
}

void MenuCanvasShade(unsigned x, unsigned y, unsigned w, unsigned h) {
	volatile u16 *pixels = bgGetGfxPtr(bgSub);
	const u8 *art = reinterpret_cast<const u8 *>(botConsoleBitmap);
	for (unsigned row = y; row < y + h; ++row) {
		const unsigned start = row * 256 + x;
		for (unsigned i = start; i < start + w; i += 2)
			pixels[i / 2] = menuShadow[art[i]] | (menuShadow[art[i + 1]] << 8);
	}
}

static void MenuCanvasWriteRow(unsigned y, const char *text) {
	unsigned len = 0;
	while (len < 30 && text[len]) ++len;
	const unsigned first = (32 - len) / 2;
	volatile u16 *row = btConsole.fontBgMap + y / 8 * btConsole.consoleWidth;
	for (unsigned col = 0; col < 32; ++col) {
		const char c = col >= first && col - first < len ? text[col - first] : ' ';
		row[col] = btConsole.fontCurPal | (u16)(c + btConsole.fontCharOffset - btConsole.font.asciiOffset);
	}
}

static char pendingProgress[31];
static unsigned progressY;
static volatile bool progressQueued;

void MenuProgressQueue(unsigned y, const char *text) {
	if (y < MENU_CONSOLE_TOP * 8 || y >= 192) return;
	const unsigned len = strnlen(text, sizeof(pendingProgress) - 1);
	const int irq = enterCriticalSection();
	memcpy(pendingProgress, text, len);
	pendingProgress[len] = 0;
	progressY = y;
	progressQueued = true;
	leaveCriticalSection(irq);
}

void MenuProgressCancel(void) {
	progressQueued = false;
}

static volatile unsigned menuFrames;
unsigned MenuFrameCount(void) {
	return menuFrames;
}

void MenuProgressVBlank(void) {
	++menuFrames;
	if (!progressQueued) return;
	MenuCanvasWriteRow(progressY, pendingProgress);
	progressQueued = false;
}

void consoleClearTop(bool KeepTopSelected) {
	SelectTopConsole();
	consoleClear();
	if (!KeepTopSelected)SelectBotConsole();
}

void PrintToTop(const char* Message, int data, bool clearScreen) {
	if (topOverlayActive) return;
	if (!TopSelected) { SelectTopConsole(); TopSelected = true; }
	if (clearScreen)consoleClear();
	if (data != -1) { iprintf(Message, data); } else { printf(Message); }
	SelectBotConsole();
	TopSelected = false;
}

void LoadTopScreen(bool showDebug) {
	topDebug = showDebug;
	if (showDebug) {
		dmaCopy(topScreenDebugBitmap, bgGetGfxPtr(bg), topScreenDebugBitmapLen);
		dmaCopy(topScreenDebugPal, BG_PALETTE, topScreenDebugPalLen);
	} else {
		dmaCopy(topScreenBitmap, bgGetGfxPtr(bg), topScreenBitmapLen);
		dmaCopy(topScreenPal, BG_PALETTE, topScreenPalLen);
	}
	BG_PALETTE[255] = RGB15(31,31,31);
}

void TopDebugOverlayBegin() {
	if (topOverlayActive) return;
	topOverlayActive = true;
	topOverlayPreviousDebug = topDebug;
	topOverlayX = tpConsole.cursorX;
	topOverlayY = tpConsole.cursorY;
	memcpy(topOverlayMap, tpConsole.fontBgMap, sizeof(topOverlayMap));
	LoadTopScreen(true);
}

void BrowserHelp(const char *title, const char *first, const char *second, const char *third,
                 const char *detail, const char *name) {
	if (!topOverlayActive) return;
	browserArt::Canvas canvas{pixels,reinterpret_cast<const u8 *>(botConsoleBitmap)};
	canvas.help(title,first,second,third,detail,name);
	PublishBrowser(true,false);
}

void TopDebugOverlayEnd() {
	if (!topOverlayActive) return;
	LoadTopScreen(topOverlayPreviousDebug);
	// Map entries must be written as halfwords in VRAM.
	volatile u16 *map = tpConsole.fontBgMap;
	for (unsigned i = 0; i < 32 * 32; ++i) map[i] = topOverlayMap[i];
	tpConsole.cursorX = topOverlayX;
	tpConsole.cursorY = topOverlayY;
	SelectBotConsole();
	topOverlayActive = false;
}

void BootSplashInit() {
	videoSetMode(MODE_4_2D);
	videoSetModeSub(MODE_4_2D);
	vramSetBankA (VRAM_A_MAIN_BG);
	vramSetBankC (VRAM_C_SUB_BG);
	
	bg = bgInit(3, BgType_Bmp8, BgSize_B8_256x256, 1, 0);
	bgSub = bgInitSub(3, BgType_Bmp8, BgSize_B8_256x256, 1, 0);
	
	consoleInit(&btConsole, 0, BgType_Text4bpp, BgSize_T_256x256, 4, 6, false, false);
	consoleInit(&tpConsole, 0, BgType_Text4bpp, BgSize_T_256x256, 4, 6, true, false);
		
	ConsoleFont font;
	font.gfx = (u16*)fontTiles;
	font.pal = (u16*)fontPal;
	font.numChars = 95;
	font.numColors =  fontPalLen / 2;
	font.bpp = 4;
	font.asciiOffset = 32;
	font.convertSingleColor = true;
	consoleSetFont(&btConsole, &font);
	consoleSetFont(&tpConsole, &font);
	
	consoleSetWindow(&btConsole, 0, MENU_CONSOLE_TOP, 32, 24 - MENU_CONSOLE_TOP);
	consoleSetWindow(&tpConsole, 1, 5, 30, 19);
	
	// Load graphics after font or else you get palette conflicts. :P
	LoadTopScreen(false);
	dmaCopy(botConsoleBitmap, bgGetGfxPtr(bgSub), botConsoleBitmapLen);
	dmaCopy(botConsolePal, BG_PALETTE_SUB, botConsolePalLen);

	BG_PALETTE_SUB[255] = RGB15(31,31,31);
    // The bitmap and text share BG_PALETTE_SUB. Pick a text ink slot
    // that is unused by the bitmap so the highlight doesn't recolor it.
    const u8 *backdrop = reinterpret_cast<const u8 *>(botConsoleBitmap);
    bool used[256] = {};
    for (unsigned i = 0; i < botConsoleBitmapLen; ++i) used[backdrop[i]] = true;
    for (unsigned bank = 0; bank < 15; ++bank) {
        unsigned ink = bank * 16 + 15;
        if (!used[ink]) {
            BG_PALETTE_SUB[ink] = RGB15(31, 8, 8);
            queuedPalette = bank;
            break;
        }
    }

	
	consoleSelect(&btConsole);
}

