#include "ui/report-view.h"
#include <cassert>
#include <initializer_list>

static uint8_t pixels[256*192], art[256*192];
static uint16_t colors[256], palette[256], map[32*24];
static bool output;

static void check(std::initializer_list<const char*> rows, unsigned expected) {
    memset(map,0,sizeof map);
    unsigned y=0;
    for (const char *s:rows) {
        assert(strlen(s)<=32 && y<22);
        for (unsigned i=0;s[i];++i) map[y*32+i]=0xf000|(s[i]-32);
        ++y;
    }
    reportView::Line lines[24];
    unsigned n=reportView::collect(map,32,22,0,4,lines);
    assert(n==expected);
    browserArt::Canvas c{pixels,art};
    reportView::render(c,lines,n);
    if (output) fwrite(pixels,sizeof pixels,1,stdout);
}

int main(int argc,char **argv) {
    output=argc==2 && !strcmp(argv[1],"--render");
    if (output) {
        assert(fread(colors,sizeof colors,1,stdin)==1);
        assert(fread(art,sizeof art,1,stdin)==1);
    }
    browserArt::colors(palette,colors);
    if (output) fwrite(palette,sizeof palette,1,stdout);
    check({"Check Cart  6/7","","Surviving boot data","Legacy OS map unconfirmed",
           "Legacy directory unconfirmed","Read twice, standard CRC32","040000 sector 68EC96B7",
           "040000 128 KiB D9D6E30A","080000 sector 69CFA4E3","Dump matches 6/6 blocks",
           "Match does not approve write."," +--------- BUTTONS ----------+",
           " | L Help  R Retry  A/B Back  |"," | Left/Right Page            |",
           " | X Backup  Y Scan  SEL 4GiB |"," +----------------------------+"},13);
    check({"Save snapshot / read only","","Writes a new folder to SD.","No N-Card changes.",
           "A  Capture pending save","X  Select comparison .SAV","Y  Review SD captures","B  Cancel",
           "Without a pending record,","A captures raw memory only."},9);
    check({"Select a file","> Diamond.SAV","  Example.SAV","A Choose    B Back"},4);
    assert(pixels[27*256+14]==WORK_ACCENT);
    check({"XuluDisk Manager","Menu crosses NAND blocks.","FAT LBA 00004600, entry 0",
           "No firmware changes.","A or B Back"},5);
    check({""},0);
    memset(map,0,sizeof map);
    for (unsigned i=0;i<32*22;++i) map[i]=0xf000|('W'-32);
    reportView::Line lines[24];
    browserArt::Canvas c{pixels,art};
    for (unsigned n=1;n<=22;++n) {
        assert(reportView::collect(map,32,n,0,5,lines)==n);
        assert(strlen(lines[n-1].text)==32);
        reportView::render(c,lines,n);
        lines[0].selected=true;
        reportView::render(c,lines,n);
    }
    if (!output) puts("PASS themed console panels, selections, controls and dense 32x22 pages");
}
