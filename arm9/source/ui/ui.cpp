#include <nds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ui.h"
#include "operation-view.h"
#include "report-view.h"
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
static bool topDebug;
static volatile bool topOverlayActive;
static bool topOverlayPreviousDebug;
static u16 topOverlayMap[32 * 32];
static int topOverlayX, topOverlayY;

// libnds still handles escapes, cursor positions and scrolling. Its tile
// maps are backed by RAM so raw text never appears over a themed panel.
// Present only changed pages on the main thread, never in the VBlank IRQ.
struct TextSurface {
    u16 map[32*32], shown[32*32];
    bool visible;
    void reset() {
        visible=false;
        memcpy(shown,map,sizeof map);
    }
};
static TextSurface upperText,lowerText;
static bool textReady;
static volatile unsigned menuFrames;
static void RestoreBottomArt();

static void PresentText(TextSurface &surface, PrintConsole &console, bool top) {
    if (!memcmp(surface.shown,surface.map,sizeof surface.map)) return;
    // The progress interrupt can update the RAM map during a transfer.
    int irq=enterCriticalSection();
    memcpy(surface.shown,surface.map,sizeof surface.map);
    leaveCriticalSection(irq);
    static reportView::Line lines[24];
    unsigned count=reportView::collect(surface.shown+console.windowY*32+console.windowX,
        console.windowWidth,console.windowHeight,console.fontCharOffset,top?15:queuedPalette,lines);
    if (!count) {
        if (surface.visible) {
            if (top) LoadTopScreen(topDebug);
            else RestoreBottomArt();
        }
        surface.visible=false;
        return;
    }
    static u8 frame[256*192] __attribute__((aligned(32)));
    browserArt::Canvas canvas{frame,reinterpret_cast<const u8 *>(botConsoleBitmap)};
    reportView::render(canvas,lines,count);
    DC_FlushRange(frame,sizeof frame);
    browserArt::colors(top?BG_PALETTE:BG_PALETTE_SUB,botConsolePal);
    dmaCopy(frame,bgGetGfxPtr(top?bg:bgSub),sizeof frame);
    surface.visible=true;
    if (!top) {
        workspaceActive=true;
        pickerPalette=true;
    }
}

static void PresentReports() {
    if (!textReady) return;
    PresentText(upperText,tpConsole,true);
    PresentText(lowerText,btConsole,false);
}

extern "C" void nrioUiWait(void) {
    PresentReports();
    swiWaitForVBlank();
}
extern "C" void nrioUiScan(void) {
    static unsigned last;
    if (last!=menuFrames) {
        last=menuFrames;
        PresentReports();
    }
    scanKeys();
}

bool TopSelected = false;

void SelectTopConsole() { consoleSelect(&tpConsole); }
void SelectBotConsole() { consoleSelect(&btConsole); }
int BottomConsoleRow() { return btConsole.windowY; }
void BottomConsoleQueuedColor(bool enabled) {
	btConsole.fontCurPal = (enabled ? queuedPalette : 15) << 12;
}

static void RestoreBottomArt() {
    lowerText.reset();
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
	lowerText.reset();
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

// The console report renderer removes leading spaces. Draw these two
// lines with the same proportional font and pixel alignment as the picker.
void DrawStartupStatus(bool autoBoot) {
    BeginPanel(true);
    picker::backdrop(pixels,reinterpret_cast<const u8 *>(botConsoleBitmap));
    picker::text(pixels,0,76,256,autoBoot?"Launching XuluMenu":"Checking Cart",picker::Title,ui::Center);
    picker::text(pixels,0,100,256,"Please wait...",picker::Caption,ui::Center);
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
	if (wait) nrioUiWait();
	if (top) {
		SelectTopConsole();
		consoleClear();
		upperText.reset();
		browserArt::colors(BG_PALETTE,botConsolePal);
		dmaCopy(pixels,bgGetGfxPtr(bg),sizeof pixels);
		SelectBotConsole();
	} else {
		BeginPanel(true);
		browserArt::colors(BG_PALETTE_SUB,botConsolePal);
		dmaCopy(pixels,bgGetGfxPtr(bgSub),sizeof pixels);
	}
}

void OperationPage(bool upper, const char *title, const char *body,
                   const char *prompt, const char *cancel) {
	browserArt::Canvas canvas{pixels,reinterpret_cast<const u8 *>(botConsoleBitmap)};
	operation::render(canvas,title,body,prompt,cancel);
	PublishBrowser(upper,true);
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

void WorkspaceInput(const char *text,unsigned cursor) {
    // Preserve the keyboard's eight-pixel touch targets.
    for (unsigned i=0;i<16;++i) memset(pixels+256*i,WORK_INPUT,240);
    for (unsigned i=0;i<30 && text[i];++i) {
        char cell[2]={text[i],0};
        reportView::fit(pixels,8*i,0,8,16,cell,picker::Field);
    }
    volatile u16 *dst=bgGetGfxPtr(bgSub);
    for (unsigned y=0;y<16;++y)
        for (unsigned x=0;x<240;x+=2)
            dst[(38+y)*128+4+x/2]=pixels[y*256+x] | (pixels[y*256+x+1]<<8);
    if (cursor<30) WorkspaceRect(8+8*cursor,54,6,2,WORK_ACCENT);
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

static unsigned progressFrame;
void MenuProgressQueue(unsigned y, const char *text) {
    if (y < MENU_CONSOLE_TOP*8 || y>=192 || progressFrame==menuFrames) return;
    progressFrame=menuFrames;
    MenuCanvasWriteRow(y,text);
    PresentReports();
}
void MenuProgressCancel(void) { progressFrame=~0u; }
unsigned MenuFrameCount(void) { return menuFrames; }
void MenuProgressVBlank(void) { ++menuFrames; }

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
    upperText.reset();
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
	memset(tpConsole.fontBgMap,0,sizeof(topOverlayMap));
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
	memcpy(tpConsole.fontBgMap,topOverlayMap,sizeof topOverlayMap);
	tpConsole.cursorX = topOverlayX;
	tpConsole.cursorY = topOverlayY;
	SelectBotConsole();
	topOverlayActive = false;
}

void BootSplashInit() {
	textReady=false;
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
    bgHide(btConsole.bgId);
    bgHide(tpConsole.bgId);
    btConsole.fontBgMap=lowerText.map;
    tpConsole.fontBgMap=upperText.map;
    memset(lowerText.map,0,sizeof lowerText.map);
    memset(upperText.map,0,sizeof upperText.map);
    lowerText.reset();
    upperText.reset();
    textReady=true;
	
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

