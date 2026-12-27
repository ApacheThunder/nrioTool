#include "file-browser/b7-review.h"
#include <cassert>
#include <fstream>
#include <string>
#include <unistd.h>
using namespace b7review;
using std::string;
static bool cancel(){return false;}
static string contents(const string &name) {
    std::ifstream f(name,std::ios::binary);
    assert(f);
    return string(std::istreambuf_iterator<char>(f),{});
}
static void put(const string &name,const string &bytes) {
    std::ofstream f(name,std::ios::binary);
    f<<bytes;
    f.close();
    assert(f);
}
static const Entry &find(const Review &r,const string &name,State state) {
    for (unsigned i=0;i<r.count;i++) if (name==r.entries[i].path) {
        assert(r.entries[i].state==state);
        return r.entries[i];
    }
    assert(false);
    abort();
}
static void cache(const string &name,uint32_t hash,uint32_t cluster) {
    b7_cache *c=(b7_cache*)calloc(1,sizeof(b7_cache)+4);
    assert(c);
    c->key.magic=B7_MAGIC;
    c->key.header=hash;
    c->key.bytes=16384;
    c->key.cluster=cluster;
    c->key.chunks=1;
    c->checksum=b7_checksum(c,1);
    put(name,string((const char*)c,sizeof(b7_cache)+4));
    free(c);
}
int main(int argc,char **argv) {
    for (auto dir:{"cart:","cart:/DSYSTEM","cart:/Games","cart:/Other","sd:","sd:/_xulub7"})
        assert(!mkdir(dir,0700));
    const string rom="cart:/Games/Test.NDS",fix="cart:/Games/test.FIX",
        fx2="cart:/Games/TEST.fx2", orphan="cart:/Other/test.FIX",
        unpaired="cart:/Other/b.FX2", save="cart:/Games/Test.SAV";
    const string data(16384,'a');
    for (const auto &s:{rom,fix,fx2,orphan,unpaired,save,string("cart:/Other/B.srl")}) put(s,data);
    uint32_t hash=b7_hash(data.data(),512);
    char leaf[20];
    snprintf(leaf,sizeof leaf,"%08X.B74",hash);
    string ds=string("cart:/DSYSTEM/")+leaf,sd=string("sd:/_xulub7/")+leaf;
    const string missing="cart:/DSYSTEM/ABCDEF01.B74",foreign="sd:/_xulub7/ABCDEF01.B74";
    struct stat st;
    assert(!stat(rom.c_str(),&st));
    cache(ds,hash,(uint32_t)st.st_ino);
    cache(sd,hash,(uint32_t)st.st_ino+1);
    cache(missing,0xabcdef01,7);
    cache(foreign,0xabcdef01,7);
    put("cart:/Games/ABCDEF01.B74",contents(missing));
    put("cart:/DSYSTEM/12345678.B74","private");
    put("cart:/DSYSTEM/87654321.B74",contents(ds));
    string damaged=contents(missing);
    damaged.back()^=1;
    put("sd:/_xulub7/ABCD0000.B74",damaged);
    Review a;
    assert(a.scan(nullptr) && a.count==11);
    for (auto name:{fix,fx2}) assert(!find(a,name,Linked).eligible());
    assert(!find(a,orphan,Orphan).eligible());
    assert(!find(a,unpaired,Unpaired).eligible());
    assert(!find(a,ds,Current).eligible());
    assert(!find(a,foreign,OtherCart).eligible());
    find(a,"cart:/DSYSTEM/12345678.B74",Unknown);
    find(a,"cart:/DSYSTEM/87654321.B74",Unknown);
    find(a,"sd:/_xulub7/ABCD0000.B74",Unknown);
    const auto &stale=find(a,sd,Stale), &gone=find(a,missing,Missing);
    Review stopped;
    assert(!stopped.scan(cancel) && !stopped.park(gone));
    put("cart:/bad.nds","short");
    Review incomplete;
    assert(!incomplete.scan(nullptr) && !incomplete.park(gone));
    assert(!unlink("cart:/bad.nds"));
    string old=contents(sd);
    cache(sd,hash,(uint32_t)st.st_ino);
    Review returned;
    assert(returned.scan(nullptr) && !returned.park(stale));
    cache(sd,hash,(uint32_t)st.st_ino+2);
    Review changed;
    assert(changed.scan(nullptr) && !changed.park(stale));
    put(sd,old);
    auto dest=sd.substr(0,sd.size()-3)+"B7K";
    put(dest,"preserve");
    Review conflict;
    assert(conflict.scan(nullptr) && !conflict.park(stale) && contents(dest)=="preserve");
    assert(!unlink(dest.c_str()));
    Review ready;
    assert(ready.scan(nullptr) && ready.park(stale) && contents(dest)==old && access(sd.c_str(),F_OK));
    assert(!ready.park(gone));
    string prior=contents(missing);
    Review next;
    assert(next.scan(nullptr) && next.park(gone) && contents("cart:/DSYSTEM/ABCDEF01.B7K")==prior);
    for (auto name:{rom,fix,fx2,orphan,unpaired,save}) assert(contents(name)==data);
    puts("PASS paired repairs, orphan preview, active and stale caches, abort, changed files, conflicts and archive");
    const string big="cart:/Games/Large.nds";
    put(big,string(512,'z'));
    assert(!truncate(big.c_str(),B7_MAX_BYTES) && !stat(big.c_str(),&st));
    auto *large=(b7_cache*)calloc(1,sizeof(b7_cache)+4*B7_MAX_TAGS);
    assert(large);
    large->key.magic=B7_MAGIC;
    large->key.bytes=B7_MAX_BYTES;
    large->key.chunks=B7_MAX_TAGS;
    large->key.cluster=st.st_ino;
    large->key.header=b7_hash(string(512,'z').data(),512);
    large->checksum=b7_checksum(large,B7_MAX_TAGS);
    snprintf(leaf,sizeof leaf,"%08X.B74",large->key.header);
    string path=string("cart:/DSYSTEM/")+leaf;
    string blob((const char*)large,sizeof(b7_cache)+4*B7_MAX_TAGS);
    free(large);
    put(path,blob);
    Review bigReview;
    assert(bigReview.scan(nullptr));
    assert(!find(bigReview,path,Current).eligible());
    for(const auto &bad:{blob+"!",blob.substr(0,blob.size()-4)}){
        put(path,bad);Review invalid;assert(invalid.scan(nullptr));
        assert(!find(invalid,path,Unknown).eligible());
    }
    puts("PASS full dual-map cache and oversized/truncated records");
    for(int i=1;i<argc;i++){
        string source=argv[i], name="sd:/_xulub7/"+source.substr(source.rfind('/')+1);
        put(name,contents(source));
        Review real;
        assert(real.scan(nullptr));
        find(real,name,OtherCart);
        assert(contents(name)==contents(source));
    }
    printf("PASS %d archived SD caches retained\n",argc-1);
}
