// Standalone DSi filesystem rehearsal. Only the final report uses real storage.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cerrno>
#include <unistd.h>
#include <sys/stat.h>
#ifdef ARM9
#include <nds.h>
#include <fat.h>
#else
using sec_t=uint32_t;
#endif

static int failures;
static int publish(const char *from,const char *to) {
    if (failures && !strcmp(to,"test:/xmenu.dat")) {
        --failures;
        errno=EIO;
        return -1;
    }
    return rename(from,to);
}
#define rename publish
#include "xulu-file-restore.h"
#undef rename
using namespace filemenu;
#ifdef ARM9
void filemenu::showStep(const char *) {}
#endif

struct Seed { uint32_t sector; unsigned char data[512]; };
struct Volume { const char *name; uint32_t sectors; const Seed *seed; size_t count; };
#include "fixtures.h"

// Sparse backing store. Unallocated pages read as zero, including unused FAT entries.
static uint16_t *pages;
static unsigned char *pool;
static unsigned used;
static uint32_t sectors;
static constexpr unsigned capacity=1536;
static bool transfer(sec_t start,sec_t count,void *output,const void *input) {
    if (start>=sectors || count>sectors-start) return false;
    for (sec_t i=0;i<count;++i) {
        unsigned s=start+i;
        auto &page=pages[s/8];
        if (input && !page) {
            if (used==capacity) return false;
            page=++used;
            memset(pool+(page-1)*4096,0,4096);
        }
        unsigned char *p=page ? pool+(page-1)*4096+(s%8)*512 : nullptr;
        if (input) memcpy(p,(const unsigned char *)input+i*512,512);
        else if (p) memcpy((unsigned char *)output+i*512,p,512);
        else memset((unsigned char *)output+i*512,0,512);
    }
    return true;
}
static bool readBlocks(sec_t s,sec_t n,void *p) { return transfer(s,n,p,nullptr); }
static bool writeBlocks(sec_t s,sec_t n,const void *p) { return transfer(s,n,nullptr,p); }
#ifdef ARM9
static bool ready() { return true; }
static const DISC_INTERFACE ram={0x4d52414d,FEATURE_MEDIUM_CANREAD|FEATURE_MEDIUM_CANWRITE,
    ready,ready,readBlocks,writeBlocks,ready,ready};
static bool mounted;
static void closeDisk() {
    if (mounted) fatUnmount("test:");
    mounted=false;
}
static bool reopen() {
    closeDisk();
    mounted=fatMountSimple("test",&ram);
    return mounted;
}
#else
// POSIX exercises transactions. The exported seed is checked separately by fsck.fat.
static bool onFat;
static bool reopen() { return true; }
static void closeDisk() {}
#endif

static unsigned char original[0x8b000];
static uint32_t menu[8192], table[256];
static nrio_file_id stockId;
extern "C" uint32_t nrio_update_crc32(uint32_t c,const uint8_t *p,size_t n) {
    while (n--) c=table[(c^*p++)&255]^(c>>8);
    return c;
}
static nrio_file_id identify(const void *p,size_t n) {
    return {n,~nrio_update_crc32(UINT32_MAX,(const uint8_t *)p,n)};
}
bool nrio_asset_info(unsigned i,size_t *size,uint32_t *crc) {
    if (i!=NRIO_ASSET_XMENU) return false;
    *size=stockId.bytes;
    *crc=stockId.crc;
    return true;
}
bool nrio_asset_stream(unsigned i,FILE *out) {
    return i==NRIO_ASSET_XMENU && fwrite(original,1,sizeof original,out)==sizeof original;
}
static bool put(const char *path,const void *data,size_t n) {
    FILE *f=fopen(path,"wb");
    if (!f) return false;
    bool ok=fwrite(data,1,n,f)==n;
    return !fclose(f) && ok;
}
static int line;
static const char *phase;
#define CHECK(expr) do { if (!(expr)) {line=__LINE__;return false;} } while (0)
static void step(const char *name) {
    phase=name;
    puts(name);
}
static bool expect(const char *actual,const char *wanted) {
    if (actual && !strcmp(actual,wanted)) return true;
    if (actual) puts(actual);
    return false;
}
static bool run(const Volume &v) {
    step("1 Mount RAM disk");
    sectors=v.sectors;
    used=0;
    memset(pages,0,((sectors+7)/8)*sizeof(*pages));
    for (size_t i=0;i<v.count;++i) CHECK(writeBlocks(v.seed[i].sector,1,v.seed[i].data));
    unsigned char buf[1024];
    CHECK(!readBlocks(sectors,1,buf) && !writeBlocks(sectors-1,2,buf));
    CHECK(readBlocks(0,1,buf) && !memcmp(buf,v.seed[0].data,512));
#ifndef ARM9
    if (!onFat) {
        char image[32];
        snprintf(image,sizeof image,"%u.fat",sectors);
        FILE *disk=fopen(image,"wb");
        CHECK(disk && !ftruncate(fileno(disk),off_t(sectors)*512));
        for (unsigned i=0;i<used;++i) {
            unsigned page=0;
            while (pages[page]!=i+1) ++page;
            CHECK(!fseek(disk,page*4096,SEEK_SET) && fwrite(pool+i*4096,1,4096,disk)==4096);
        }
        CHECK(!fclose(disk));
        unsigned char pattern[1024];
        for (unsigned i=0;i<sizeof pattern;++i) pattern[i]=i*17+i/512;
        CHECK(writeBlocks(7,2,pattern) && readBlocks(7,2,buf) && !memcmp(buf,pattern,1024));
        CHECK(!mkdir("test:",0777));
    }
#endif
    CHECK(reopen() && directory("test:/media") && directory("test:/nitro"));
    step("2 Install and repeat");
    menu[8191]=1;
    auto first=identify(menu,sizeof menu);
    CHECK(put(source,menu,sizeof menu));
    if (&v!=volumes) CHECK(put(live,original,sizeof original));
    CHECK(expect(install(first),"XuluMenu installed and verified."));
    CHECK(reopen() && nrio_file_matches(live,first) && nrio_file_matches(backup,stockId)
          && nrio_file_matches(sdBackup,stockId));
    CHECK(expect(install(first),"XuluMenu already installed."));
    step("3 Pending save guard");
    const char *journal="test:/DSYSTEM/LASTSAVE.SDB";
    const char *ds="test:/Demo.SAV", *dsi="test:/Demo.dsi.SAV", *db="test:/DSYSTEM/SAVETYPE.SDB";
    CHECK(put(ds,"DS",2) && put(dsi,"DSi",3) && put(db,"database",8));
    unsigned char record[512]={1};
    RestorePlan plan{};
    CHECK(put(journal,record,sizeof record));
    CHECK(expect(reviewRestore(plan),"Pending save or journal error.\nFinish save in XuluMenu first."));
    CHECK(nrio_file_matches(journal,identify(record,sizeof record)) && nrio_file_matches(live,first));
    record[0]=0;
    CHECK(put(journal,record,sizeof record));
    step("4 Failed upgrade rollback");
    menu[8191]=2;
    auto next=identify(menu,sizeof menu);
    CHECK(put(source,menu,sizeof menu));
    failures=1;
    CHECK(expect(install(next),"Could not publish menu.") && !failures);
    CHECK(reopen() && nrio_file_matches(live,first) && nrio_file_matches(staged,next));
    step("5 Retry upgrade");
    CHECK(expect(install(next),"XuluMenu updated and verified."));
    CHECK(reopen() && nrio_file_matches(live,next) && !present(previous));
    step("6 Interrupt restore");
    CHECK(!reviewRestore(plan) && !plan.resume && !plan.finishOnly);
    failures=2;
    CHECK(restoreStock(plan) && !failures);
    CHECK(reopen() && !present(live) && nrio_file_matches(restoreOld,next)
          && nrio_file_matches(restoreNew,stockId) && nrio_file_matches(plan.rollback,next));
    step("7 Resume and verify");
    CHECK(expect(install(next),"Check interrupted stock restore."));
    CHECK(!reviewRestore(plan) && plan.resume && !restoreStock(plan));
    CHECK(reopen() && !reviewRestore(plan) && plan.finishOnly && !restoreStock(plan));
    CHECK(expect(finishRestore(plan),"Stock XMenu restored. Verified."));
    CHECK(nrio_file_matches(live,stockId) && !present(restoreOld) && !present(restoreNew));
    step("8 Reinstall and check saves");
    CHECK(expect(install(next),"XuluMenu installed and verified."));
    CHECK(reopen() && nrio_file_matches(live,next) && nrio_file_matches(plan.rollback,next)
          && nrio_file_matches(backup,stockId) && nrio_file_matches(sdBackup,stockId));
    CHECK(nrio_file_matches(ds,identify("DS",2)) && nrio_file_matches(dsi,identify("DSi",3))
          && nrio_file_matches(db,identify("database",8)) && nrio_file_matches(journal,identify(record,512)));
    return true;
}
#ifdef ARM9
static bool report(unsigned passed) {
    if (!get_io_dsisd() || !fatMountSimple("sd",get_io_dsisd())) return false;
    bool ok=false;
    for (int i=0;i<1000;++i) {
        char folder[24],path[48],message[256];
        snprintf(folder,sizeof folder,"sd:/MR%03d",i);
        if (mkdir(folder,0777)) {
            if (errno==EEXIST) continue;
            break;
        }
        snprintf(path,sizeof path,"%s/REPORT.TXT",folder);
        int n=snprintf(message,sizeof message,"MenuRun 1 RAM FAT12/16/32\nPassed %u/3\nLast %s\nLine %d\n",passed,phase,line);
        ok=n>0 && size_t(n)<sizeof message && put(path,message,n) && nrio_file_matches(path,identify(message,n));
        if (ok) puts(path);
        break;
    }
    fatUnmount("sd:");
    return ok;
}
#endif
int main() {
#ifdef ARM9
    consoleDemoInit();
    puts("MenuRun / DSi only\n3 RAM disks, 8 steps each\nSD report only\nNo N-Card needed\n\nA Run   B Cancel");
    do { swiWaitForVBlank(); scanKeys(); } while (keysHeld()&(KEY_A|KEY_B));
    unsigned key;
    do { swiWaitForVBlank(); scanKeys(); key=keysDown()&(KEY_A|KEY_B); } while (!key);
    if ((key&KEY_B) || !isDSiMode()) {
        puts((key&KEY_B)?"Cancelled":"Requires DSi mode");
        for (;;) swiWaitForVBlank();
    }
#endif
#ifndef ARM9
    onFat=getenv("MENURUN_FAT")!=nullptr;
#endif
    for (unsigned i=0;i<256;++i) {
        uint32_t c=i;
        for (int j=0;j<8;++j) c=(c>>1)^((c&1)?0xedb88320:0);
        table[i]=c;
    }
    seedStock(original);
    stockId=identify(original,sizeof original);
    memcpy(menu,"XULUMENU\0\0\0\0XUFM01\2",19);
    menu[0x210/4]=sizeof menu;
    unsigned pos=0x4000;
    const unsigned fields[]={0x20,0x30,0x1c0,0x1d0};
    for (auto offset:fields) {
        menu[offset/4]=pos;
        menu[offset/4+3]=4;
        pos+=4;
    }
    pages=(uint16_t *)calloc((volumes[2].sectors+7)/8,sizeof(*pages));
    pool=(unsigned char *)malloc(capacity*4096);
    unsigned passed=0;
    phase="Allocate RAM";
    if (pages && pool) for (const auto &v:volumes) {
#ifdef ARM9
        consoleClear();
#else
        if ((!onFat && mkdir(v.name,0777)) || chdir(v.name)) return 1;
#endif
        puts(v.name);
        bool ok=run(v);
        closeDisk();
#ifndef ARM9
        if (chdir("..")) return 1;
#endif
        if (!ok) break;
        ++passed;
    }
    free(pages);
    free(pool);
    printf("%s %u/3\n",passed==3?"PASS":"STOP",passed);
    if (passed!=3) printf("%s line %d\n",phase,line);
#ifdef ARM9
    puts(report(passed)?"Report verified":"No verified SD report");
    puts("Power off");
    for (;;) swiWaitForVBlank();
#else
    return passed!=3;
#endif
}
