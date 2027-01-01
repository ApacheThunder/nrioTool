#include "../arm9/source/xulu-file-restore.h"
#include <cassert>
#include <fstream>
#include <string>
#include <zlib.h>
using namespace filemenu;
using std::string;
static string original,menu;
static nrio_file_id id;
static int fault, stockWrites, backupReads;
static const char *damageAfterSwap;
static bool published;
static bool readOnly, denyBackupRead;
extern "C" FILE *__real_fopen(const char *,const char *);
extern "C" FILE *__wrap_fopen(const char *path,const char *mode) {
    assert(!readOnly || !strcmp(mode,"rb"));
    if (!strcmp(path,backup) && !strcmp(mode,"rb")) {
        ++backupReads;
        if ((fault==16 && backupReads==1) || fault==17) {errno=EIO;return nullptr;}
    }
    if (!strcmp(path,"cart:/DSYSTEM/XMB.TMP") && !strcmp(mode,"wb")) {
        ++stockWrites;
        if ((fault==14 && stockWrites==1) || fault==15 || fault==18) {
            errno=fault==18?ENOSPC:EIO;
            return nullptr;
        }
    }
    if (denyBackupRead && !strcmp(path,backup)) { errno=EIO;return nullptr; }
    if (!strcmp(path,"cart:/XULU.TMP") && !strcmp(mode,"wb") && (fault==11 || fault==12)) {
        errno=fault==11 ? ENOSPC : EIO;
        return nullptr;
    }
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
    if (fault==13 && !strcmp(to,staged)) {errno=EIO;return -1;}
    if (fault==7 && !strcmp(to,staged)) {
        // SD interrupted while the replacement file was being staged.
        int rc=__real_rename(from,to);
        assert(!rc && !truncate(sdBackup,1024));
        return rc;
    }
    if (!strcmp(from,staged) && !strcmp(to,live)) {
        if (fault==8) assert(!truncate(sdBackup,1024));
        if (fault==9) assert(!__real_unlink(sdBackup));
        if (fault==10) assert(!truncate(backup,1024));
        if (fault==1) {errno=EIO;return -1;}
        if (fault==3) denyBackupRead=true;
        if (fault==2) assert(!truncate(staged,1024));
    }
    if (damageAfterSwap && !strcmp(from,live) && !strcmp(to,restoreOld)) {
        int rc=__real_rename(from,to);
        assert(!rc && !truncate(damageAfterSwap,1024));
        damageAfterSwap=nullptr;
        return rc;
    }
    if (!strcmp(from,restoreNew) && !strcmp(to,live)) {
        published=true;
        if (fault==4 || fault==6) { errno=EIO; return -1; }
        if (fault==5) assert(!truncate(restoreNew,1024));
    }
    if (!strcmp(from,restoreOld) && fault==6) { errno=EIO; return -1; }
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
    std::ifstream f(path,std::ios::binary | std::ios::ate);
    assert(f && f.tellg()>=0);
    string bytes(static_cast<size_t>(f.tellg()),'\0');
    f.seekg(0);
    assert(f.read(bytes.data(),bytes.size()));
    return bytes;
}
static void put(const char *path,const string &s) {
    std::ofstream f(path,std::ios::binary); f<<s;f.close();assert(f);
}
static void fresh(const char *name) {
    assert(!chdir("..") && !mkdir(name,0777) && !chdir(name));
    for (auto dir:{"sd:","cart:","cart:/DSYSTEM","nitro:","sd:/nrioFiles"}) assert(!mkdir(dir,0777));
    put(source,menu);
    fault=0;stockWrites=backupReads=0;denyBackupRead=false;
}
static void run(const char *msg) {
    const char *result=install(id);
    if (strcmp(msg,result)) fprintf(stderr,"Expected %s got %s\n",msg,result);
    assert(!strcmp(msg,result));
}
int main(int argc,char **argv) {
    assert(argc==3 || argc==4 || argc==5);
    menu=readFile(argv[1]); original=readFile(argv[2]);
    id={menu.size(),uint32_t(crc32(0,(const Bytef*)menu.data(),menu.size()))};
    if (argc==4) {
        const string archived=readFile(argv[3]);
        assert(!mkdir("start",0777) && !chdir("start"));
        fresh("archive");
        put(live,archived);
        run("XuluMenu installed and verified.");
        assert(readFile(backup)==archived && readFile(sdBackup)==archived);
        RestorePlan plan{};
        assert(!reviewRestore(plan));
        put(sdBackup,original);
        assert(restoreStock(plan) && readFile(live)==menu);
        put(sdBackup,archived);
        string damaged=archived;
        damaged[80]^=1;
        put(backup,damaged);
        put(sdBackup,damaged);
        assert(stock(backup) && reviewRestore(plan) && readFile(live)==menu);
        put(backup,archived);
        put(sdBackup,archived);
        assert(!reviewRestore(plan) && !restoreStock(plan));
        assert(readFile(live)==archived && readFile(plan.rollback)==menu);
        put(backup,original);
        put(sdBackup,original);
        assert(reviewRestore(plan) && readFile(restoreOld)==menu);
        put(backup,archived);
        put(sdBackup,archived);
        assert(!reviewRestore(plan) && plan.finishOnly);
        assert(!strcmp(finishRestore(plan),"Stock XMenu restored. Verified."));
        assert(readFile(live)==archived && !present(restoreOld));
        if (archived!=original) {
            fresh("shared-sd"); put(live,archived); put(sdBackup,original);
            run("XuluMenu installed and verified.");
            char named[48];
            assert(!reviewRestore(plan));
            assert(readFile(stockPath(plan.stockId,named))==archived && readFile(sdBackup)==original);
            put(named,"damaged");
            assert(restoreStock(plan) && readFile(live)==menu);
            put(named,archived);
            assert(!reviewRestore(plan) && !restoreStock(plan));
            assert(readFile(live)==archived && readFile(sdBackup)==original);
            assert(!strcmp(finishRestore(plan),"Stock XMenu restored. Verified."));
            run("XuluMenu installed and verified.");
            assert(!unlink(backup) && reviewRestore(plan));
            puts("PASS shared SD, verified separate backups, damaged alternate and missing cart backup");
        }
        puts("PASS archive install, backup conflict, damage, rollback and restore");
        return 0;
    }
    // Optional disposable FAT image supplied by file-menu-fat.sh.
    if (argc==5) {
        const string phase=argv[3];
        const string earlier=readFile(argv[4]);
        const bool first=phase=="first" || phase=="stock";
        const bool oldMenu=first || phase=="repeat-old";
        assert(!earlier.empty() && earlier!=menu);
        if (oldMenu) {
            menu=earlier;
            id={menu.size(),uint32_t(crc32(0,(const Bytef*)menu.data(),menu.size()))};
        }
        const char *session="cart:/DSYSTEM/LASTSAVE.SDB";
        const char *database="cart:/DSYSTEM/SAVETYPE.SDB";
        // Preserve a fallback override, duplicate entries and both bank addresses.
        const uint32_t records[] = {0x45483241,2,0x50334f41,1,0x50334f41,2,
                                    0xfeefab01,0x400000,0xfeefab02,0x440000};
        const string selectors(reinterpret_cast<const char *>(records),sizeof records);
        const char *ds="cart:/White.SAV", *dsi="cart:/White.dsi.SAV";
        RestorePlan plan{};
        plan.menuId=id;
        plan.from=backup;
        assert(nrio_asset_info(NRIO_ASSET_XMENU,&plan.stockId.bytes,&plan.stockId.crc));
        snprintf(plan.rollback,sizeof(plan.rollback),"sd:/nrioFiles/%08lX.XUL",(unsigned long)id.crc);
        if (phase=="interrupted-copy" || phase=="retry-copy" || phase=="review-copy") {
            if (phase=="interrupted-copy") {
                assert(directory("cart:/DSYSTEM") && directory("sd:/nrioFiles"));
                put(source,menu);put(live,earlier);put(backup,original);put(sdBackup,original);
                put(ds,string(524288,'D'));put(database,selectors);
                put("cart:/XULU.TMP","");put("cart:/OTHER.TMP","");
                return 0;
            }
            if (phase=="retry-copy") {
                assert(readFile(live)==earlier && readFile("cart:/XULU.TMP").empty());
                run("XuluMenu updated and verified.");
            } else {
                readOnly=true;
                run("XuluMenu already installed.");
            }
            assert(!present("cart:/XULU.TMP") && readFile("cart:/OTHER.TMP").empty());
            assert(readFile(live)==menu && readFile(backup)==original && readFile(sdBackup)==original);
            assert(readFile(ds)==string(524288,'D') && readFile(database)==selectors);
            assert(!present(staged) && !present(previous));
            return 0;
        }
        if (phase=="missing" || phase=="unknown" || phase=="review-missing" || phase=="review-unknown") {
            const bool missing=phase.find("missing")!=string::npos;
            if (phase.find("review-")==0) {
                readOnly=true;
                run("XuluMenu already installed.");
            } else {
                assert(directory("cart:/DSYSTEM"));
                put(source,menu);put(live,earlier);put(database,selectors);
                put(ds,string(524288,'D'));
                if (!missing) put(backup,"unrecognized");
                bool verified=false;
                const char *result=install(id,&verified);
                assert(verified && (missing ? !strcmp(result,"XuluMenu updated and verified.") :
                                             !!strstr(result,"Unknown XMENU.BAK kept.")));
            }
            char path[48];
            snprintf(path,sizeof path,"sd:/nrioFiles/PREVIOUS/%08lX.DAT",
                     (unsigned long)crc32(0,(const Bytef*)earlier.data(),earlier.size()));
            assert(readFile(path)==earlier && readFile(live)==menu);
            assert(readFile(database)==selectors && readFile(ds)==string(524288,'D'));
            assert(readFile(backup)==(missing ? original : "unrecognized"));
            assert(readFile(sdBackup)==original && !present(staged) && !present(previous));
            if (!missing) {
                snprintf(path,sizeof path,"cart:/DSYSTEM/MENUS/%08lX.BAK",(unsigned long)plan.stockId.crc);
                assert(readFile(path)==original);
            }
            return 0;
        }
        if (phase=="late-sd" || phase=="review-late-sd") {
            if (phase=="late-sd") {
                // Only in the disposable image, seed a real earlier build.
                put(live,earlier);
                put(source,menu);
                fault=8;
                run("SD XMENU.BAK recheck failed.\nKeep cart backup and XULU.OLD.");
            } else {
                readOnly=true;
                run("Menu installed. XULU.OLD kept.\nCheck both stock backups.");
            }
            assert(readFile(live)==menu && readFile(previous)==earlier);
            assert(readFile(backup)==original && readFile(sdBackup)==original.substr(0,1024));
            assert(readFile(ds)==string(524288,'D') && readFile(dsi)==string(524288,'I'));
            assert(readFile(database)==selectors && readFile(session)==string(512,0));
            return 0;
        }
        if (first) {
            if (phase=="stock") {
                assert(!mkdir("cart:/DSYSTEM",0777));
                put(database,selectors);
                put(live,original);
            }
            put(source,menu);
            run("XuluMenu installed and verified.");
            if (phase=="first") put(database,selectors);
            put(ds,string(524288,'D'));
            put(dsi,string(524288,'I'));
            put(session,string(512,0));
        } else if (phase=="upgrade") {
            assert(readFile(live)==earlier);
            nrio_file_id current{};
            readOnly=true;
            const char *status=menuStatus(id,current);
            if (lookupBuild(id) && lookupBuild(current)) {
                assert(!strcmp(status,"Update available"));
                assert(!strcmp(updateStatus(current,id),"Cart newer than bundle"));
            } else assert(!strcmp(status,"Different build, order unknown"));
            readOnly=false;
            put(source,menu);
            run("XuluMenu updated and verified.");
        } else if (phase=="repeat" || phase=="repeat-old" || phase=="repeat-final") {
            readOnly=true;
            run("XuluMenu already installed.");
            assert(!reviewRestore(plan) && !plan.resume);
        } else if (phase=="interrupt") {
            assert(!reviewRestore(plan) && !plan.resume);
            // Fail publication and the immediate rollback, then remount.
            fault=6;
            assert(restoreStock(plan));
        } else if (phase=="review-gap") {
            readOnly=true;
            run("Check interrupted stock restore.");
            assert(!reviewRestore(plan) && plan.resume);
        } else if (phase=="restore" || phase=="resume") {
            assert(!reviewRestore(plan) && plan.resume==(phase=="resume"));
            assert(!restoreStock(plan));
        } else if (phase=="review-finish") {
            readOnly=true;
            run("Check interrupted stock restore.");
            assert(!reviewRestore(plan) && plan.finishOnly && !plan.resume);
            assert(!restoreStock(plan));
        } else if (phase=="finish") {
            assert(readFile(restoreOld)==menu);
            assert(!strcmp(finishRestore(plan),"Stock XMenu restored. Verified."));
        } else if (phase=="stock-check") {
            readOnly=true;
            RestorePlan check{};
            const char *msg=reviewRestore(check);
            assert(msg && !strcmp(msg,"Stock XMenu already installed."));
        } else {
            assert(phase=="reinstall" && readFile(live)==original);
            run("XuluMenu installed and verified.");
        }
        const bool gap=phase=="interrupt" || phase=="review-gap";
        const bool swapping=phase=="restore" || phase=="resume" || phase=="review-finish";
        if (gap) assert(!present(live) && readFile(restoreNew)==original);
        else {
            const bool restored=swapping || phase=="finish" || phase=="stock-check";
            assert(readFile(live)==(restored ? original : menu) && !present(restoreNew));
        }
        if (swapping || gap) assert(readFile(restoreOld)==menu);
        else assert(!present(restoreOld));
        if (!oldMenu && phase!="upgrade" && phase!="repeat")
            assert(readFile(plan.rollback)==menu);
        assert(readFile(backup)==original && readFile(sdBackup)==original);
        assert(readFile(ds)==string(524288,'D') && readFile(dsi)==string(524288,'I'));
        assert(readFile(session)==string(512,0));
        assert(readFile(database)==selectors);
        assert(!present(previous) && !present(staged));
        return 0;
    }
    assert(!mkdir("begin",0777) && !chdir("begin"));
    for (const auto &cart:builds) {
        assert(!strcmp(versionLabel(cart.id),cart.version));
        for (const auto &bundle:builds) {
            const char *expected=&cart<&bundle ? "Update available" :
                                 &cart>&bundle ? "Cart newer than bundle" : "Matches bundle";
            assert(!strcmp(updateStatus(bundle.id,cart.id),expected));
        }
        nrio_file_id wrongSize={cart.id.bytes+1,cart.id.crc};
        assert(!lookupBuild(wrongSize));
        assert(!strcmp(updateStatus(wrongSize,cart.id),"Different build, order unknown"));
        assert(!strcmp(updateStatus(cart.id,wrongSize),"Different build, order unknown"));
    }
    puts("PASS version order, same-size revisions and unknown builds");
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
    checkStatus("Different build, order unknown","autorun3.nds","udisk.nds");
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
    for (int error=14;error<=18;++error) {
        fresh(("stock-fault-"+std::to_string(error)).c_str());
        string prior=menu;prior.back()^=1;put(live,prior);fault=error;
        if (error==14 || error==16) {
            run("XuluMenu updated and verified.");
            assert(readFile(live)==menu && readFile(backup)==original && readFile(sdBackup)==original);
        } else {
            const char *why=install(id);
            assert(strstr(why,error==15?"Cannot write":error==17?"mismatch":"no space"));
            assert(readFile(live)==prior && !present(staged) && !present(previous));
        }
        assert(stockWrites==((error==14 || error==15)?2:1));
    }
    puts("PASS bounded retry for stock backup and no rewrites on transient readback");
    fresh("update-no-backup");string other=menu;other.back()^=1;put(live,other);
    char oldSD[48], cartAlt[48], sdAlt[48];
    snprintf(oldSD,sizeof oldSD,"sd:/nrioFiles/PREVIOUS/%08lX.DAT",
             (unsigned long)crc32(0,(const Bytef*)other.data(),other.size()));
    auto originalCRC=(unsigned long)crc32(0,(const Bytef*)original.data(),original.size());
    snprintf(cartAlt,sizeof cartAlt,"cart:/DSYSTEM/MENUS/%08lX.BAK",originalCRC);
    snprintf(sdAlt,sizeof sdAlt,"sd:/nrioFiles/MENUS/%08lX.BAK",originalCRC);
    run("XuluMenu updated and verified.");
    assert(readFile(backup)==original && readFile(sdBackup)==original);
    assert(readFile(live)==menu && readFile(oldSD)==other);
    repeat();
    fresh("prior-conflict");put(live,other);assert(directory("sd:/nrioFiles/PREVIOUS"));
    put(oldSD,"unrelated");
    run("Cannot back up old XuluMenu.\nCheck nrioFiles/PREVIOUS.\nCurrent menu unchanged.");
    assert(readFile(oldSD)=="unrelated" && readFile(live)==other && !present(backup));
    fresh("mixed");string hybrid=original;hybrid.replace(0,16,menu,0,16);put(live,hybrid);
    run("Unrecognized menu on cart.\nxmenu.dat was kept.\nCheck Utility Menu > XuluMenu\n> Status before replacing it.");assert(!present(backup) && !present(sdBackup));
    const char *warning="XuluMenu verified. Warning:\nUnknown XMENU.BAK kept.\nCheck before stock restore.\nStock copy in DSYSTEM/MENUS.";
    fresh("backup-is-xulu");put(live,other);put(backup,menu);
    bool verified=false;
    assert(!strcmp(install(id,&verified),warning) && verified);
    assert(readFile(backup)==menu && readFile(live)==menu && readFile(oldSD)==other);
    assert(readFile(cartAlt)==original && readFile(sdBackup)==original);
    RestorePlan unknownPlan{};
    assert(reviewRestore(unknownPlan));
    repeat();
    fresh("zero-backup");put(live,other);put(backup,"");run(warning);
    assert(readFile(backup).empty() && readFile(live)==menu);
    fresh("read-error");put(live,other);put(backup,original);denyBackupRead=true;
    run("Cannot read XMENU.BAK.");denyBackupRead=false;
    assert(readFile(live)==other && !present(staged));
    puts("PASS missing, unknown and unreadable stock backups, previous XuluMenu and repeat");
    fresh("empty");run("XuluMenu installed and verified.");assert(readFile(backup)==original);
    fresh("unknown");put(live,"something else");run("Unrecognized menu on cart.\nxmenu.dat was kept.\nCheck Utility Menu > XuluMenu\n> Status before replacing it.");
    assert(!present(backup) && readFile(live)=="something else");
    fresh("bad");put(live,original);put(backup,"bad");run(warning);
    assert(readFile(live)==menu && readFile(backup)=="bad" && readFile(cartAlt)==original);
    fresh("conflict");put(live,original);put(backup,original+"x");
    run("XuluMenu verified. Warning:\nDifferent XMENU.BAK kept.\nOld stock in DSYSTEM/MENUS.");
    assert(readFile(live)==menu && readFile(backup)==original+"x" && readFile(cartAlt)==original);
    fresh("sd-conflict");put(live,original);put(sdBackup,"other");
    run("XuluMenu installed and verified.");
    assert(readFile(sdBackup)=="other" && readFile(live)==menu && readFile(sdAlt)==original);
    fresh("bad-publish");put(live,other);put(backup,"bad");fault=1;
    run("Could not publish menu.");
    assert(readFile(live)==other && readFile(backup)=="bad" && readFile(oldSD)==other);
    fault=0;run(warning);assert(readFile(live)==menu && readFile(backup)=="bad");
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
    fresh("late-first");fault=9;
    run("SD backup check failed.\nKeep the cart backup.");
    assert(!present(previous) && readFile(backup)==original && readFile(live)==menu);
    fresh("late-sd-stage");put(live,prior);put(backup,original);fault=7;
    run("Stock backup changed.\nMenu not replaced.");
    assert(readFile(live)==prior && readFile(staged)==menu && !present(previous));
    for (int failure:{8,9,10}) {
        fresh(("late-backup-"+std::to_string(failure)).c_str());
        put(live,prior);put(backup,original);
        put(testBoot,menu);put(XuluConfig::live,"AutoXMenu=0\n");
        fault=failure;
        run(failure==10 ? "Cart XMENU.BAK recheck failed.\nKeep SD backup and XULU.OLD." :
                          "SD XMENU.BAK recheck failed.\nKeep cart backup and XULU.OLD.");
        assert(readFile(previous)==prior && readFile(live)==menu);
        assert(readFile(failure==10?sdBackup:backup)==original);
        assert(readFile(testBoot)==menu && !present(parked));
        assert(readFile(XuluConfig::live)=="AutoXMenu=0\n");
        readOnly=true;
        run("Menu installed. XULU.OLD kept.\nCheck both stock backups.");
        readOnly=false;
        assert(readFile(previous)==prior);
    }
    puts("PASS late cart/SD backup faults preserve previous menu, overrides and settings");
    fresh("postcheck");put(live,prior);put(backup,original);fault=3;
    run("Cart XMENU.BAK recheck failed.\nKeep SD backup and XULU.OLD.");
    denyBackupRead=false;
    assert(readFile(previous)==prior && readFile(sdBackup)==original);
    puts("PASS manual upgrade, distinct result and backup recheck failure");
    fresh("damaged");fault=2;put(live,original);run("Menu verification failed.");
    assert(readFile(live)==original && readFile(backup)==original);
    constexpr const char *tmp="cart:/XULU.TMP";
    fresh("empty-temp");put(live,prior);put(tmp,"");put(staged,"");
    put("sd:/nrioFiles/XPR.TMP","");put("sd:/nrioFiles/XMB.TMP","");put("cart:/DSYSTEM/XMB.TMP","");
    run("XuluMenu updated and verified.");
    assert(readFile(live)==menu && readFile(backup)==original && readFile(sdBackup)==original);
    assert(!present(tmp) && !present(staged) && !present(previous));
    fresh("verified-temp");put(live,prior);put(backup,original);put(tmp,menu);fault=11;
    run("XuluMenu updated and verified.");
    assert(readFile(live)==menu && !present(tmp) && !present(staged));
    fresh("partial-temp");put(live,prior);put(backup,original);put(tmp,"partial");
    run("XULU.TMP kept on cart.\nMove it to SD, then retry.\nKeep xmenu.dat.");
    assert(readFile(tmp)=="partial" && readFile(live)==prior && !present(staged));
    fresh("temp-directory");put(live,prior);put(backup,original);assert(!mkdir(tmp,0777));
    run("Cannot check XULU.TMP.\nRun Check Cart.");
    assert(present(tmp)<0 && readFile(live)==prior);
    fresh("empty-rollback");put(live,prior);put(previous,"");put(tmp,"");
    run("Check XULU.OLD on cart.");
    assert(readFile(previous).empty() && readFile(tmp).empty() && readFile(live)==prior);
    for (int error:{11,12,13}) {
        fresh(("copy-failure-"+std::to_string(error)).c_str());
        put(live,prior);put(backup,original);fault=error;
        run(error==11 ? "Cart reports no space.\nCheck free space and root\ndirectory slots. Keep xmenu.dat." :
            error==12 ? "Menu copy failed.\nCheck SD and cart access.\nKeep xmenu.dat." :
                        "Cannot stage XULU.NEW.\nCheck the cart root directory.\nKeep xmenu.dat.");
        assert(readFile(live)==prior && !present(previous) && !present(staged));
        fault=0;run("XuluMenu updated and verified.");
    }
    puts("PASS empty staging cleanup, verified resume, unknown file preservation and copy errors");
    fresh("stale");put(live,original);put(staged,"not ours");run("Check XULU.NEW on cart.");
    assert(readFile(live)==original && readFile(staged)=="not ours");
    fresh("interrupted");put(previous,original);put(staged,menu);put(backup,original);
    run("XuluMenu installed and verified.");assert(readFile(previous)==original && readFile(live)==menu);
    fresh("corrupt-source");put(source,prior);put(live,original);run("Cannot verify bundled menu.\nCopy nrioTool.nds to the SD\nroot again and relaunch.");
    assert(readFile(live)==original && !present(backup));
    puts("PASS file menu installs, upgrades, backups, override handling, interruptions and rollback");
    RestorePlan plan{};
    const char *journal="cart:/DSYSTEM/LASTSAVE.SDB";
    auto review=[&](const char *expected=nullptr) {
        readOnly=true;
        const char *result=reviewRestore(plan);
        if (expected) assert(result && !strcmp(result,expected));
        else assert(!result);
        readOnly=false;
    };
    auto seed=[&](const char *name) {
        fresh(name);
        put(live,menu); put(backup,original); put(sdBackup,original);
    };
    seed("restore-skin");
    string skin=original;
    skin[0xd8636]^=1;
    skin[0xfc836]^=1;
    skin[0x123236]^=1;
    skin[0xd7c20]^=1;
    unsigned bannerCrc=0xffff;
    for (unsigned i=0xd7c20;i<0xd8440;i++) {
        bannerCrc^=(unsigned char)skin[i];
        for (int j=0;j<8;j++) bannerCrc=(bannerCrc>>1)^((bannerCrc&1)?0xa001:0);
    }
    skin[0xd7c02]=bannerCrc&255;skin[0xd7c03]=bannerCrc>>8;
    put(backup,skin);put(sdBackup,skin);
    review();
    for (unsigned off:{0x20,0x400,0xcca00,0xd7800,0xd7a00,0xd7c20,0xd8601,0x120a00,0x120e00}) {
        string bad=skin;bad[off]^=1;
        put(backup,bad);put(sdBackup,bad);
        assert(reviewRestore(plan) && readFile(live)==menu);
    }
    put(backup,skin);put(sdBackup,skin);
    review();assert(!restoreStock(plan) && readFile(live)==skin);
    assert(!strcmp(finishRestore(plan),"Stock XMenu restored. Verified."));
    puts("PASS stock skin restore, executable, table, banner and settings validation");
    seed("restore");
    put(journal,string(512,0)); put(testBoot,"unrelated");
    put(XuluConfig::live,"Theme=Blue\nAutoXMenu=0\n");
    review();
    assert(plan.from==backup && !plan.resume && !present(plan.rollback));
    assert(!restoreStock(plan));
    assert(readFile(restoreOld)==menu && readFile(live)==original);
    assert(!strcmp(finishRestore(plan),"Stock XMenu restored. Verified."));
    assert(!present(restoreOld) && readFile(plan.rollback)==menu);
    assert(readFile(backup)==original && readFile(sdBackup)==original);
    assert(readFile(testBoot)=="unrelated" && readFile(journal)==string(512,0));
    assert(readFile(XuluConfig::live)=="Theme=Blue\nAutoXMenu=0\n");
    review("Stock XMenu already installed.");
    assert(!unlink(testBoot));run("XuluMenu installed and verified.");
    review();assert(!restoreStock(plan));finishRestore(plan);
    assert(readFile(plan.rollback)==menu && readFile(live)==original);
    puts("PASS restore, rollback copy, repeat, overrides, settings, backup and reinstall");

    fresh("restore-missing");put(live,menu);review("No stock XMENU.BAK found.");
    put(sdBackup,original);review();assert(plan.from==sdBackup);
    assert(!restoreStock(plan));finishRestore(plan);assert(readFile(live)==original);
    fresh("restore-cart");put(live,menu);put(backup,original);
    review();assert(!restoreStock(plan));finishRestore(plan);assert(readFile(live)==original);
    seed("restore-mismatch");string damaged=original;damaged[90]^=1;put(backup,damaged);
    assert(stock(backup));review("Stock backup mismatch.\nKeep both copies.");
    put(backup,original);put(sdBackup,menu);review("Stock backup mismatch.\nKeep both copies.");
    seed("restore-unknown");put(live,"private");review("Unknown menu kept.");
    seed("restore-journal");put(journal,"pending");
    review("Pending save or journal error.\nFinish save in XuluMenu first.");
    put(journal,string(513,0));review("Pending save or journal error.\nFinish save in XuluMenu first.");
    assert(!unlink(journal));put("cart:/DSYSTEM/LASTSAVE.SDB.xulu-old","prior");
    review("Pending save or journal error.\nFinish save in XuluMenu first.");
    seed("restore-collision");review();put(plan.rollback,"mine");review("Check SD rollback files.");
    seed("restore-other");put(staged,menu);review("Other update files found.\nKeep files and check cart.");
    seed("restore-stale");put(restoreNew,"unrelated");review("Unknown STOCK.NEW kept.");
    seed("restore-swapped");review();put(live,prior);
    assert(restoreStock(plan) && readFile(live)==prior && !present(plan.rollback));
    puts("PASS absent, conflicting or corrupt backups, pending owner, collision and changed menu");

    for (bool rollback:{false,true}) {
        seed(rollback?"restore-late-rollback":"restore-late-stage");
        review();
        damageAfterSwap=rollback?plan.rollback:restoreNew;
        published=false;
        assert(!strcmp(restoreStock(plan),"Restore failed.\nXuluMenu reinstated."));
        assert(!damageAfterSwap && !published);
        assert(readFile(live)==menu && !present(restoreOld));
        assert(readFile(backup)==original && readFile(sdBackup)==original);
        assert(readFile(rollback?plan.rollback:restoreNew).size()==1024);
    }
    puts("PASS late rollback and staged-file damage block publication");
    seed("restore-rename");review();fault=4;
    assert(!strcmp(restoreStock(plan),"Restore failed.\nXuluMenu reinstated."));
    assert(readFile(live)==menu && readFile(restoreNew)==original);
    fault=0;review();assert(!restoreStock(plan));finishRestore(plan);
    seed("restore-torn");review();fault=5;
    assert(!strcmp(restoreStock(plan),"Restore failed.\nXuluMenu reinstated."));
    assert(readFile(live)==menu && readFile(restoreNew).size()==1024);
    seed("restore-gap");review();fault=6;
    assert(restoreStock(plan) && !present(live) && readFile(restoreOld)==menu);
    run("Check interrupted stock restore.");
    fault=0;review();assert(plan.resume && !restoreStock(plan));
    assert(readFile(live)==original && readFile(restoreOld)==menu);
    denyBackupRead=true;
    assert(!strcmp(finishRestore(plan),"Recheck failed. Keep XULU.RBK."));
    assert(readFile(restoreOld)==menu);
    denyBackupRead=false;
    review();
    assert(plan.finishOnly && !plan.resume);
    // A second install must not strand the cart rollback while the
    // published stock file still needs its post-remount check.
    run("Check interrupted stock restore.");
    assert(readFile(live)==original && readFile(restoreOld)==menu);
    assert(readFile(plan.rollback)==menu && !present(staged) && !present(previous));
    put(plan.rollback,"changed");
    assert(restoreStock(plan) && readFile(restoreOld)==menu);
    put(plan.rollback,menu);
    assert(!restoreStock(plan));
    put(journal,"pending");
    assert(!strcmp(finishRestore(plan),"Recheck failed. Keep XULU.RBK."));
    assert(readFile(restoreOld)==menu);
    assert(!unlink(journal));
    put(restoreNew,original);
    assert(restoreStock(plan) && readFile(restoreOld)==menu);
    assert(!unlink(restoreNew));
    assert(!strcmp(finishRestore(plan),"Stock XMenu restored. Verified."));
    assert(!present(restoreOld) && readFile(plan.rollback)==menu);
    review("Stock XMenu already installed.");
    puts("PASS post-publication resume, changed rollback, late journal and conflicting stage");
    puts("PASS failed publish, torn menu, interrupted restore, resume and failed recheck");
}
