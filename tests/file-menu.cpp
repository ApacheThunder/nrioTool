#include "../arm9/source/xulu-file-install.h"
#include <cassert>
#include <fstream>
#include <string>
#include <zlib.h>
using namespace filemenu;
using std::string;
static string original,menu;
static nrio_file_id id;
static int fault;
static bool readOnly, denyBackupRead;
extern "C" FILE *__real_fopen(const char *,const char *);
extern "C" FILE *__wrap_fopen(const char *path,const char *mode) {
    assert(!readOnly || !strcmp(mode,"rb"));
    if (denyBackupRead && !strcmp(path,backup)) { errno=EIO;return nullptr; }
    return __real_fopen(path,mode);
}
extern "C" int __real_mkdir(const char *,mode_t);
extern "C" int __wrap_mkdir(const char *path,mode_t mode) {
    assert(!readOnly);
    return __real_mkdir(path,mode);
}
extern "C" int __real_unlink(const char *);
extern "C" int __wrap_unlink(const char *path) {
    assert(!readOnly);
    return __real_unlink(path);
}
extern "C" int __real_rename(const char *,const char *);
extern "C" int __wrap_rename(const char *from,const char *to) {
    assert(!readOnly);
    if (!strcmp(from,staged) && !strcmp(to,live)) {
        if (fault==1) {errno=EIO;return -1;}
        if (fault==3) denyBackupRead=true;
        if (fault==2) assert(!truncate(staged,1024));
    }
    return __real_rename(from,to);
}
extern "C" uint32_t nrio_update_crc32(uint32_t crc,const uint8_t *data,size_t bytes) {
    return UINT32_MAX ^ crc32(crc^UINT32_MAX,data,bytes);
}
bool nrio_asset_info(unsigned i,size_t *n,uint32_t *crc) {
    assert(i==NRIO_ASSET_XMENU);
    *n=original.size(); *crc=crc32(0,(const Bytef*)original.data(),*n); return true;
}
bool nrio_asset_stream(unsigned i,FILE *out) {
    return i==NRIO_ASSET_XMENU && fwrite(original.data(),1,original.size(),out)==original.size();
}
static string readFile(const char *path) {
    std::ifstream f(path,std::ios::binary);
    assert(f);return string(std::istreambuf_iterator<char>(f),{});
}
static void put(const char *path,const string &s) {
    std::ofstream f(path,std::ios::binary); f<<s;f.close();assert(f);
}
static void fresh(const char *name) {
    assert(!chdir("..") && !mkdir(name,0777) && !chdir(name));
    for (auto dir:{"sd:","cart:","cart:/DSYSTEM","nitro:","sd:/nrioFiles"}) assert(!mkdir(dir,0777));
    put(source,menu);
    fault=0;denyBackupRead=false;
}
static void run(const char *msg) {
    const char *result=install(id);
    if (strcmp(msg,result)) fprintf(stderr,"Expected %s got %s\n",msg,result);
    assert(!strcmp(msg,result));
}
int main(int argc,char **argv) {
    assert(argc==3);
    menu=readFile(argv[1]); original=readFile(argv[2]);
    id={menu.size(),uint32_t(crc32(0,(const Bytef*)menu.data(),menu.size()))};
    assert(!mkdir("begin",0777) && !chdir("begin"));
    fresh("status");
    auto checkStatus=[&](const char *expected,const char *stockPath,const char *xuluPath) {
        readOnly=true;
        nrio_file_id current{};
        assert(!strcmp(menuStatus(id,current),expected));
        assert(!strcmp(firstBootFile(true),stockPath));
        assert(!strcmp(firstBootFile(false),xuluPath));
        readOnly=false;
    };
    checkStatus("No xmenu.dat","none","none");
    put(live,original);
    checkStatus("Stock XMenu","xmenu.dat","xmenu.dat");
    put(live,menu);
    checkStatus("Matches bundle","xmenu.dat","xmenu.dat");
    put(live,menu.substr(0,menu.size()-1)+char(menu.back()^1));
    put("cart:/autorun3.nds","3");
    put("cart:/udisk.nds","u");
    checkStatus("Different XuluMenu build","autorun3.nds","udisk.nds");
    put(live,"bad");
    put("cart:/autorun1.nds","1");
    put(testBoot,"b");
    checkStatus("Unknown menu","autorun1.nds","boot.nds");
    puts("PASS read-only build comparison and stock vs replacement priorities");
    fresh("first");put(live,original);put(testBoot,menu);
    put(XuluConfig::live,"Theme=BlueDuo\nAutoXMenu=0\nCustom=keep\n");
    put("cart:/DSYSTEM/LASTSAVE.SDB","unchanged");
    run("XuluMenu installed and verified.");
    assert(readFile(live)==menu && readFile(backup)==original && readFile(sdBackup)==original);
    assert(!present(testBoot) && readFile(parked)==menu);
    assert(readFile(XuluConfig::live).find("Theme=BlueDuo\nAutoXMenu=1\nCustom=keep\n")==0);
    assert(readFile("cart:/DSYSTEM/LASTSAVE.SDB")=="unchanged");
    auto repeat=[] {
        readOnly=true;
        run("XuluMenu already installed.");
        readOnly=false;
    };
    repeat();
    assert(readFile(backup)==original && readFile(sdBackup)==original);
    fresh("manual");put(live,menu);put(backup,original);
    put(XuluConfig::live,"AutoXMenu=0\n");put(testBoot,menu);
    repeat();
    assert(!present(sdBackup) && readFile(backup)==original);
    assert(readFile(XuluConfig::live)=="AutoXMenu=0\n" && readFile(testBoot)==menu);
    fresh("no-backups");put(live,menu);repeat();
    assert(!present(backup) && !present(sdBackup));
    fresh("update-no-backup");string other=menu;other.back()^=1;put(live,other);
    run("Update needs stock XMENU.BAK.");
    assert(!present(backup) && !present(sdBackup) && readFile(live)==other);
    fresh("mixed");string hybrid=original;hybrid.replace(0,16,menu,0,16);put(live,hybrid);
    run("Unknown xmenu.dat kept.");assert(!present(backup) && !present(sdBackup));
    fresh("backup-is-xulu");put(live,other);put(backup,menu);
    run("Invalid XMENU.BAK kept.");assert(readFile(backup)==menu && !present(sdBackup));
    puts("PASS repeat install blocked before writes and XuluMenu excluded as stock");
    fresh("empty");run("XuluMenu installed and verified.");assert(readFile(backup)==original);
    fresh("unknown");put(live,"something else");run("Unknown xmenu.dat kept.");
    assert(!present(backup) && readFile(live)=="something else");
    fresh("bad");put(live,original);put(backup,"bad");run("Invalid XMENU.BAK kept.");
    assert(readFile(live)==original && readFile(backup)=="bad");
    fresh("conflict");put(live,original);put(backup,original+"x");run("Different XMENU.BAK kept.");
    fresh("sd-conflict");put(live,original);put(sdBackup,"other");run("Check SD nrioFiles/XMENU.BAK.");
    assert(readFile(sdBackup)=="other" && readFile(live)==original);
    fresh("override");put(testBoot,"other");put(live,original);run("Menu installed. Override kept.");
    assert(readFile(testBoot)=="other");
    fresh("update");string prior=menu;prior.back()^=1;put(live,prior);put(backup,original);
    fault=1;run("Could not publish menu.");assert(readFile(live)==prior && readFile(staged)==menu);
    fault=0;run("XuluMenu updated and verified.");assert(readFile(live)==menu);
    assert(readFile(backup)==original && readFile(sdBackup)==original);
    fresh("manual-upgrade");put(live,prior);put(backup,original);
    run("XuluMenu updated and verified.");
    assert(readFile(backup)==original && readFile(sdBackup)==original);
    repeat();
    fresh("postcheck");put(live,prior);put(backup,original);fault=3;
    run("Cart XMENU.BAK recheck failed.\nKeep SD backup and XULU.OLD.");
    denyBackupRead=false;
    assert(readFile(previous)==prior && readFile(sdBackup)==original);
    puts("PASS manual upgrade, distinct result and backup recheck failure");
    fresh("damaged");fault=2;put(live,original);run("Menu verification failed.");
    assert(readFile(live)==original && readFile(backup)==original);
    fresh("stale");put(live,original);put(staged,"not ours");run("Check XULU.NEW on cart.");
    assert(readFile(live)==original && readFile(staged)=="not ours");
    fresh("interrupted");put(previous,original);put(staged,menu);put(backup,original);
    run("XuluMenu installed and verified.");assert(readFile(previous)==original && readFile(live)==menu);
    fresh("corrupt-source");put(source,prior);put(live,original);run("Bundled menu check failed.");
    assert(readFile(live)==original && !present(backup));
    puts("PASS file menu installs, upgrades, backups, override handling, interruptions and rollback");
}
