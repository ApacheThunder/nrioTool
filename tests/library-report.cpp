#include "diagnostics/library-report.h"
#include <cassert>
#include <fstream>
#include <string>
using std::string;

static volatile unsigned failures, calls;
static volatile bool shortRead;
extern "C" ssize_t __real_read(int,void *,size_t);
extern "C" ssize_t __wrap_read(int fd,void *buffer,size_t count) {
    ++calls;
    assert(count<=512 && !(reinterpret_cast<uintptr_t>(buffer)&3));
    if (failures && count==512) {
        --failures;
        if (shortRead) return __real_read(fd,buffer,64);
        errno=EIO;
        return -1;
    }
    return __real_read(fd,buffer,count);
}

extern "C" ssize_t __wrap___read_chk(int fd,void *buffer,size_t count,size_t capacity) {
    assert(count<=capacity);
    return __wrap_read(fd,buffer,count);
}

static void put(const char *name, const string &bytes) {
    std::ofstream f(name,std::ios::binary);
    f<<bytes;
    f.close();
    assert(f);
}

static string header(const char *id) {
    uint8_t h[0x160]={};
    memcpy(h+12,id,4);
    memcpy(h+16,"01",2);
    h[18]=2;
    h[30]=13;
    // Synthetic logo checksum without any ROM asset.
    static unsigned suffix=0;
    do {
        h[0x15a]=suffix;
        h[0x15b]=suffix>>8;
        if (nrio_safe_mode_crc16(h+0xc0,0x9c)==0xcf56) break;
        ++suffix;
    } while (suffix<65536);
    assert(suffix<65536);
    unsigned crc=nrio_safe_mode_crc16(h,0x15e);
    h[0x15e]=crc;
    h[0x15f]=crc>>8;
    return string((char*)h,sizeof h);
}

int main() {
    for (auto dir:{"cart:","cart:/DSYSTEM","cart:/Private"}) assert(!mkdir(dir,0700));
    put("cart:/Private/A.nds",header("A2HE"));
    put("cart:/Private/A.4MB","");
    put("cart:/B.NDS",header("A2HP"));
    put("cart:/B.4MB","nonempty");
    put("cart:/ignored.SAV","secret");
    put("cart:/short.nds","bad");
    put("cart:/homebrew.nds",header("####"));
    string corrupt=header("ADAE");
    corrupt[1]^=1;
    put("cart:/bad.nds",corrupt);
    library::Report missing;
    assert(missing.scan(nullptr) && missing.games==2 && missing.skipped==3);
    assert(strstr(missing.text,",-,1,missing,missing,0,0,0\n") && strstr(missing.text,",-,0,missing,missing,0,0,1\n"));
    const char *db="cart:/DSYSTEM/savetype.sdb";
    uint32_t rows[]={0xfeefab01,0x400000,0x45483241,6,0x45483241,2,0x45483241,1,0xfeefab02,0x440000};
    put(db,string((char*)rows,sizeof rows));
    library::Report checked;
    assert(checked.scan(nullptr) && checked.games==2 && checked.skipped==3);
    assert(strstr(checked.text,"A2HE,13,2,") && strstr(checked.text,",2,1,missing,missing,0,1,0\n"));
    assert(!strstr(checked.text,"Private") && !strstr(checked.text,"secret"));
    assert(checked.used==strlen(checked.text) && checked.incomplete==2 && checked.conflicts==2);
    // Reproduce three non-retail files before an isolated header I/O error.
    library::Report partial;
    partial.skipped=3;
    struct stat fixture{};
    fixture.st_size=512;
    fixture.st_ino=77;
    strcpy(partial.path,"cart:/B.NDS");
    put(partial.path,header("A2HP")+string(8192,'x'));
    failures=2;
    calls=0;
    assert(partial.file("B.NDS",fixture,false) && calls==2 && partial.unreadable==1);
    strcpy(partial.path,"cart:/");
    assert(partial.firstError==EIO && partial.firstCluster==77 && !strcmp(partial.firstLeaf,"B.NDS"));
    assert(!partial.scan(nullptr) && partial.games==2 && !strstr(partial.text,"B.NDS"));
    for (int pass=0;pass<2;++pass) {
        library::Report transient;
        shortRead=pass;
        failures=1;
        assert(transient.scan(nullptr) && transient.recovered==1 && transient.games==2);
        assert(!transient.firstCluster && !transient.firstLeaf[0]);
        library::Report persistent;
        failures=2;
        assert(!persistent.scan(nullptr) && persistent.games==1 && persistent.unreadable==1);
        assert(persistent.error==EIO);
    }
    library::Report bus;
    strcpy(bus.path,"cart:/B.NDS");
    bus.poll=[]{return false;};
    failures=1;
    calls=0;
    assert(!bus.file("B.NDS",fixture,false) && calls==1 && bus.error==EIO);
    puts("PASS bounded sector read, transient EIO, short read, partial report and fault stop");
    library::Report cancelled;
    assert(!cancelled.scan([]{return false;}));
    assert(!strcmp(cancelled.problem,"Scan stopped"));
    library::Report full;
    full.games=library::Report::limit;
    assert(!full.scan(nullptr));
    assert(!strcmp(full.problem,"512 game limit"));
    library::Report invalid;
    put("cart:/bad:name.nds",header("ABCD"));
    assert(!invalid.scan(nullptr) && !strcmp(invalid.problem,"Invalid name"));
    assert(!remove("cart:/bad:name.nds"));
    library::Report missingHeader;
    strcpy(missingHeader.path,"cart:/gone.nds");
    struct stat fake{};
    fake.st_size=0x160;
    assert(!missingHeader.file("gone.nds",fake,false));
    assert(!strcmp(missingHeader.problem,"Open .nds header") && missingHeader.error==ENOENT);
    library::Report missingRoot;
    strcpy(missingRoot.path,"cart:/missing/");
    assert(!missingRoot.scan(nullptr));
    assert(!strcmp(missingRoot.problem,"Open folder") && missingRoot.error==ENOENT);
    library::Report unrelated;
    assert(unrelated.ignore("notes.txt") && !unrelated.ignore("GAME.NDS"));
    put(db,"short");
    library::Report broken;
    assert(!broken.scan(nullptr) && !strcmp(broken.problem,"Invalid SAVETYPE.SDB size"));
    puts("PASS header filtering, revision, cart precedence, marker, privacy, cancellation and bounds");
}
