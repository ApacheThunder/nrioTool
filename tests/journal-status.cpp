#include "../arm9/source/diagnostics/journal-status.h"
#include <cassert>
#include <string>
#include <fstream>

int main(int argc,char **argv) {
    assert(argc==1 || argc==2);
    assert(!mkdir("cart:",0700) && !mkdir("cart:/DSYSTEM",0700));
    const char *path="cart:/DSYSTEM/LASTSAVE.SDB";
    char owner[XULU_SAVE_PATH_BYTES]={};
    auto test=[&](const std::string &bytes,const char *expected,const char *name="") {
        std::ofstream out(path,std::ios::binary);
        out<<bytes;
        out.close();
        assert(out);
        assert(!strcmp(filemenu::journalStatus(owner),expected) && !strcmp(owner,name));
        std::ifstream in(path,std::ios::binary);
        assert(std::string(std::istreambuf_iterator<char>(in),{})==bytes);
    };
    assert(!strcmp(filemenu::journalStatus(owner),"Idle"));
    test("","Idle");
    test(std::string(512,0),"Idle");
    test(std::string(513,0),"Unrecognized");
    unsigned char data[XULU_SAVE_RECORD_BYTES];
    for(bool banked:{false,true}) {
        const char *name="/Games/Example.SAV";
        auto n=(banked?xulu_bank_record:xulu_stock_save_record)(name,data);
        assert(n);
        std::string record((char*)data,n);
        test(record,banked?"Banked pending":"Pending",name);
        for(const char *suffix:{".xulu-old",".xulu-new"}) {
            std::string side=std::string(path)+suffix;
            std::ofstream(side)<<"partial";
            test(record,"Unfinished swap");
            assert(!unlink(side.c_str()));
        }
        test(record.substr(0,n-1),"Unrecognized");
    }
    assert(!unlink(path) && !mkdir(path,0700));
    assert(!strcmp(filemenu::journalStatus(owner),"Read error") && !*owner);
    assert(!rmdir(path));
    if(argc==2) {
        std::ifstream captured(argv[1],std::ios::binary);
        assert(captured);
        test(std::string(std::istreambuf_iterator<char>(captured),{}),"Banked pending","/IRAI.dsi.SAV");
    }
    puts("PASS idle, ordinary, banked, partial, interrupted and unreadable journals");
}
