// Exercise the browser's resume and publication code on one disposable SD folder.
// Only this harness redirects the logical cart volume. No Slot-1 backend is linked.
#include <stdio.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include "file-browser/file-transfer.h"
#include "file-browser/save-export.h"
#ifdef ARM9
#include <nds.h>
#include <fat.h>
static DISC_INTERFACE warm;
static bool started(void) { return true; }
#endif
static char root[24], src[64], dst[64], report[64];
static const char *target="cart:/OUTPUT.BIN";
enum { BLOCK=32768, TOTAL=34*BLOCK+47 };
static uint8_t block[BLOCK], compare[BLOCK];
static int fail_read, fail_write, short_write, sync_error, flip, fail_rename;
static unsigned writes, passes, stop_at;
static bool stop_verify;
static const char *problem="";

static bool resolve(const char *path,char *out) {
    if (!root[0]) return false;
    if (!strcmp(path,src)) { strcpy(out,src); return true; }
    if (strncmp(path,"cart:/",6)) return false;
    const char *leaf=path+6;
    if (!*leaf || strlen(leaf)>12 || strpbrk(leaf,"/:\\") || strstr(leaf,"..")) return false;
    snprintf(out,64,"%s/%s",root,leaf);
    return true;
}
static int op(const char *p,int flags,...) {
    char file[64];
    if (!resolve(p,file) || (!strcmp(file,src) && flags!=O_RDONLY)) {errno=EINVAL;return -1;}
    return open(file,flags,0666);
}
static int test_stat(const char *p,struct stat *s) {
    char file[64];
    if (!resolve(p,file)) {errno=EINVAL;return -1;}
    return stat(file,s);
}
static int discard(const char *p) {
    char file[64];
    if (!resolve(p,file) || !strcmp(file,src)) {errno=EINVAL;return -1;}
    return unlink(file);
}
static int publish(const char *a,const char *b) {
    char from[64],to[64];
    if (!resolve(a,from)||!resolve(b,to)||!strcmp(from,src)||!strcmp(to,src)) {errno=EINVAL;return -1;}
    if (fail_rename && strstr(a,".PRT") && !strcmp(b,target)) {--fail_rename;errno=EIO;return -1;}
    return rename(from,to);
}
static ssize_t get_data(int fd,void *buf,size_t n) {
    if (n==BLOCK && fail_read) {--fail_read;errno=EIO;return -1;}
    return read(fd,buf,n);
}
static ssize_t put_data(int fd,const void *buf,size_t n) {
    if (n==BLOCK) {
        ++writes;
        if (fail_write) {--fail_write;errno=EIO;return -1;}
        if (short_write) {--short_write;return write(fd,buf,127);}
        if (flip) {
            --flip;
            memcpy(block,buf,n);
            block[17]^=1;
            return write(fd,block,n);
        }
    }
    return write(fd,buf,n);
}
static int sync_data(int fd) {
    if (sync_error && writes) {--sync_error;errno=EIO;return -1;}
    return fsync(fd);
}
bool nrio_pending_save(char path[NRIO_SAVE_NAME]) {(void)path;return false;}
bool nrio_read_save_window(uint8_t *out) {(void)out;return false;}

// Omit only the cartridge-specific B7 observer. The test copies a .BIN file.
#ifdef ARM9
#define COPY_DEVICE
#undef ARM9
#endif
#define open op
#define read get_data
#define write put_data
#define stat(p,s) test_stat(p,s)
#define fsync sync_data
#define unlink discard
#define rename publish
#include "file-browser/file-transfer.c"
#undef rename
#undef unlink
#undef fsync
#undef stat
#undef write
#undef read
#undef open

static void pattern(unsigned pos,unsigned n) {
    for (unsigned i=0;i<n;i++) block[i]=(uint8_t)(i*37+pos/BLOCK*19+5);
}
static bool content(const char *name,bool create) {
    FILE *f=fopen(name,create?"wb":"rb");
    if (!f) return false;
    bool ok=true;
    for (unsigned pos=0;ok && pos<TOTAL;pos+=BLOCK) {
        unsigned n=TOTAL-pos<BLOCK?TOTAL-pos:BLOCK;
        pattern(pos,n);
        ok=create ? fwrite(block,1,n,f)==n : fread(compare,1,n,f)==n && !memcmp(block,compare,n);
    }
    if (!create) ok=ok && fgetc(f)==EOF && !ferror(f);
    return !fclose(f) && ok;
}
static bool sentinel(bool create) {
    FILE *f=fopen(dst,create?"wb":"rb");
    if (!f) return false;
    char buf[4];
    bool ok=create ? fwrite("old",1,3,f)==3 : fread(buf,1,4,f)==3 && !memcmp(buf,"old",3) && !ferror(f);
    return !fclose(f) && ok;
}
static bool progress(void *ctx,bool verify,uint64_t pos,uint64_t total) {
    (void)ctx;
    if (verify && !pos) ++passes;
#ifdef COPY_DEVICE
    if (!(pos%(BLOCK*8))) {
        iprintf("\x1b[6;0H%-8s %lu/%u KiB   ",nrio_transfer.phase,(unsigned long)(pos/1024),TOTAL/1024);
        fflush(stdout);
        swiWaitForVBlank();
    }
#endif
    return total==TOTAL && (!stop_at || pos<stop_at) && !(verify && stop_verify);
}
static int copy(void) {
    writes=passes=0;
    return nrio_file_transfer(src,target,false,true,progress,NULL);
}
static bool reopen(void) {
#ifdef COPY_DEVICE
    puts("\nReopening SD...");
    fatUnmount("sd:");
    return fatMountSimple("sd",&warm);
#else
    return true;
#endif
}
static bool no_parts(void) {
    DIR *dir=opendir(root);
    if (!dir) return false;
    bool ok=true;
    while (ok) {
        errno=0;
        struct dirent *it=readdir(dir);
        if (!it) {ok=!errno;break;}
        const char *ext=strrchr(it->d_name,'.');
        if (ext && (!strcasecmp(ext,".PRT") || !strcasecmp(ext,".RSM") || !strcasecmp(ext,".BAK"))) ok=false;
    }
    return !closedir(dir) && ok;
}
#define CHECK(x,msg) do { if (!(x)) {problem=msg;return false;} } while(0)
static bool trial(unsigned stage) {
    switch (stage) {
    case 1:
        CHECK(content(src,true) && sentinel(true),"Create data");
        stop_at=32*BLOCK;
        CHECK(copy()==NRIO_FILE_CANCELLED && nrio_transfer.retained,"Retain partial");
        stop_at=0;
        CHECK(reopen() && sentinel(false),"Reopen partial");
        break;
    case 2:
        CHECK(copy()==NRIO_FILE_OK && nrio_transfer.resumed==32*BLOCK && writes==2,"Resume count");
        break;
    case 3:
        fail_read=short_write=fail_write=sync_error=1;
        CHECK(copy()==NRIO_FILE_OK && nrio_transfer.retries==4,"Transient retries");
        break;
    case 4:
        CHECK(sentinel(true),"Set prior file");
        fail_write=4;
        CHECK(copy()==NRIO_FILE_FAILED && nrio_transfer.retained && nrio_transfer.retries==3 &&
              writes==4 && sentinel(false),"Retry bound");
        CHECK(copy()==NRIO_FILE_OK,"Recover after retry limit");
        break;
    case 5:
        flip=1;
        CHECK(copy()==NRIO_FILE_OK && passes==2 && writes==35,"Repair and reverify");
        break;
    case 6:
        stop_verify=true;
        CHECK(copy()==NRIO_FILE_CANCELLED && nrio_transfer.retained,"Stop verification");
        stop_verify=false;
        CHECK(copy()==NRIO_FILE_OK && nrio_transfer.resumed==TOTAL && !writes,"Resume verification");
        break;
    case 7:
        CHECK(sentinel(true),"Set prior file");
        fail_rename=1;
        CHECK(copy()==NRIO_FILE_FAILED && !fail_rename && sentinel(false),"Publish rollback");
        CHECK(copy()==NRIO_FILE_OK && !writes && reopen(),"Reopen result");
        break;
    }
    CHECK(content(src,false),"Source changed");
    CHECK(stage==1 || (content(dst,false) && no_parts()),"Final data or cleanup");
    return true;
}
static bool run(void) {
    for (int i=0;i<1000;i++) {
        snprintf(root,sizeof(root),"sd:/COPY%03d",i);
        if (!mkdir(root,0777)) break;
        CHECK(errno==EEXIST && i<999,"No new SD folder");
    }
    snprintf(src,sizeof src,"%s/INPUT.BIN",root);
    snprintf(dst,sizeof dst,"%s/OUTPUT.BIN",root);
    snprintf(report,sizeof report,"%s/REPORT.TXT",root);
    static const char *labels[]={"Cancel at 1 MiB","Resume after remount","Read/write/sync retries",
        "Retry limit and recovery","Repair and reverify","Cancel during verify","Publish rollback"};
    for (unsigned i=0;i<7;i++) {
#ifdef COPY_DEVICE
        consoleClear();
#endif
        printf("CopyRun  %u/7\n%s\n%s\nKeep power connected.\n",i+1,labels[i],root);
        bool ok=trial(i+1);
        FILE *f=fopen(report,"a");
        CHECK(f,"Report open");
        fprintf(f,"%s %u %s %s retries=%u resumed=%lu passes=%u writes=%u\n",
            ok?"PASS":"FAIL",i+1,labels[i],problem,nrio_transfer.retries,
            (unsigned long)nrio_transfer.resumed,passes,writes);
        int error=ferror(f);
        CHECK(!fclose(f) && !error,"Report close");
        if (!ok) return false;
    }
    return true;
}
int main(void) {
#ifdef COPY_DEVICE
    consoleDemoInit();
    puts("CopyRun / DSi SD only\n\n7 automatic tests\nSimulated interruptions\nNew folder, about 4 MiB\nNo N-Card needed\n\nA Run    B Cancel");
    do {swiWaitForVBlank();scanKeys();} while(keysHeld()&(KEY_A|KEY_B));
    unsigned key;
    do {swiWaitForVBlank();scanKeys();key=keysDown()&(KEY_A|KEY_B);} while(!key);
    if (key&KEY_B) puts("Cancelled");
    else if (!isDSiMode() || !get_io_dsisd() || !fatMountSimple("sd",get_io_dsisd())) puts("Need DSi SD");
    else {
        warm=*get_io_dsisd();
        warm.startup=started;
        bool ok=run();
        fatUnmount("sd:");
        consoleClear();
        printf("%s\n%s\n%s\nPhoto, then power off.\n",ok?"PASS 7/7":"STOP",root,problem);
    }
    for (;;) swiWaitForVBlank();
#else
    if (!run()) {puts(problem);return 1;}
    puts("PASS 7/7");
    return 0;
#endif
}
