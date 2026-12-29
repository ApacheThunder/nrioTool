// Host tests with disposable files and a deterministic, read-only NAND.
#include "dump-cart/full-dump.h"
#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <stdlib.h>

enum { ID=0x2555d5ec };
static uint32_t sectors=FULL_INTERVAL*2+137;
static unsigned pause_at=~0u, fail_at=~0u, change_at=~0u, crash_at=~0u, reads;
static bool pause_check;
static int sync_count, fail_sync;
static bool short_write;
ssize_t __real_write(int fd,const void *data,size_t bytes);
ssize_t __wrap_write(int fd,const void *data,size_t bytes)
{
    if (short_write && bytes==FULL_BUFFER) {
        short_write=false;
        return __real_write(fd,data,bytes/2);
    }
    return __real_write(fd,data,bytes);
}
int __real_fsync(int fd);
int __wrap_fsync(int fd)
{
    if (++sync_count==fail_sync) return -1;
    return __real_fsync(fd);
}
static unsigned char buffer[FULL_BUFFER], expected[FULL_BUFFER];
static bool source(uint32_t start,uint32_t count,void *data)
{
    assert(count && start+count<=sectors && count<=FULL_CHUNK);
    for (unsigned i=0;i<count*512;i++)
        ((unsigned char*)data)[i]=(start+i/512)*37+i*3+((start+i/512)>>8);
    if (start==change_at) ((unsigned char*)data)[4]^=1;
    if (count==FULL_CHUNK) reads++;
    if (start==fail_at) { memset(data,0xff,count*512); return false; }
    return true;
}
static bool progress(bool checking,uint32_t done,uint32_t total)
{
    assert(done<total);
    if (!checking && done==crash_at) _exit(17);
    return checking ? !pause_check : done!=pause_at;
}
static const struct full_io io={source,progress};
static struct full_dump plan(const char *dir)
{
    struct full_dump j;
    assert(full_plan(&j,dir,ID,sectors,false,&io,buffer)==FULL_OK);
    return j;
}
static void flip(const char *file,unsigned pos)
{
    int fd=open(file,O_RDWR);
    unsigned char byte;
    assert(fd>=0 && pread(fd,&byte,1,pos)==1);
    byte^=1;
    assert(pwrite(fd,&byte,1,pos)==1 && !close(fd));
}
static void validate(struct full_dump j)
{
    assert(access(j.record,F_OK) && access(j.part,F_OK));
    FILE *f=fopen(j.final,"rb");
    assert(f);
    for (unsigned i=0;i<sectors;i+=FULL_CHUNK) {
        unsigned count=sectors-i;
        if (count>FULL_CHUNK) count=FULL_CHUNK;
        assert(source(i,count,expected) && fread(buffer,512,count,f)==count);
        assert(!memcmp(buffer,expected,count*512));
    }
    assert(fgetc(f)==EOF && !ferror(f) && !fclose(f));
}
int main(void)
{
    // Optional 2 GiB test. Keep ordinary regression runs small.
    if (getenv("NRIO_TEST_2G")) {
        sectors=4194304;
        struct full_dump large=plan(".");
        pause_at=sectors-FULL_CHUNK;
        assert(full_run(&large,&io,buffer)==FULL_PAUSED);
        large=plan(".");
        assert(large.saved==pause_at && large.existing==2147418112u);
        reads=0;
        pause_at=~0u;
        assert(full_run(&large,&io,buffer)==FULL_OK);
        assert(reads==2); // One boundary check and one final read.
        validate(large);
        puts("PASS 2 GiB pause, reopen and byte comparison");
        return 0;
    }
    struct full_dump j=plan(".");
    assert(!strcmp(j.name,"nrio-full"));
    pause_at=FULL_INTERVAL+FULL_CHUNK;
    assert(full_run(&j,&io,buffer)==FULL_PAUSED && j.saved==pause_at);
    unsigned first=j.saved;
    j=plan(".");
    pause_at=~0u;
    struct full_dump other;
    assert(full_plan(&other,".",ID,sectors,true,&io,buffer)==FULL_OK);
    assert(!strcmp(other.name,"nrio-full-001"));
    assert(full_plan(&other,".",ID+1,sectors,false,&io,buffer)==FULL_OK && other.slot==2);
    change_at=0;
    assert(plan(".").slot==2 && full_run(&j,&io,buffer)==FULL_CHANGED);
    change_at=first-FULL_CHUNK;
    assert(full_run(&j,&io,buffer)==FULL_CHANGED);
    change_at=~0u;
    pause_check=true;
    assert(full_run(&j,&io,buffer)==FULL_PAUSED && j.saved==first);
    pause_check=false;
    flip(j.part,4096);
    assert(full_run(&j,&io,buffer)==FULL_CORRUPT);
    flip(j.part,4096);
    fail_at=first+FULL_CHUNK;
    assert(full_run(&j,&io,buffer)==FULL_READ && j.saved==fail_at);
    fail_at=~0u;
    j=plan(".");
    reads=0;
    assert(full_run(&j,&io,buffer)==FULL_OK);
    assert(reads==1+(sectors-first-FULL_CHUNK)/FULL_CHUNK);
    validate(j);
    puts("PASS pause, SD corruption, same-ID swap, read failure and exact final tail");

    // A killed process leaves extra bytes. Ignore a torn newer checkpoint.
    j=plan(".");
    assert(!strcmp(j.name,"nrio-full-001"));
    pid_t child=fork();
    assert(child>=0);
    if (!child) {
        crash_at=FULL_INTERVAL+2*FULL_CHUNK;
        full_run(&j,&io,buffer);
        _exit(42);
    }
    int status;
    assert(waitpid(child,&status,0)==child && WIFEXITED(status) && WEXITSTATUS(status)==17);
    j=plan(".");
    assert(j.saved==FULL_INTERVAL && j.existing>j.saved*512);
    pause_at=FULL_INTERVAL+3*FULL_CHUNK;
    assert(full_run(&j,&io,buffer)==FULL_PAUSED);
    flip(j.record,j.slot*512+20);
    j=plan(".");
    assert(j.saved==FULL_INTERVAL);
    pause_at=~0u;
    assert(full_run(&j,&io,buffer)==FULL_OK);
    validate(j);
    puts("PASS hard interruption, uncommitted tail and torn checkpoint");

    j=plan(".");
    FILE *old=fopen(j.part,"wb");
    assert(old && fputs("old",old)>=0 && !fclose(old));
    j=plan(".");
    assert(!strcmp(j.name,"nrio-full-003"));
    pause_at=FULL_CHUNK;
    assert(full_run(&j,&io,buffer)==FULL_PAUSED);
    assert(truncate(j.part,11)==0);
    assert(full_run(&j,&io,buffer)==FULL_METADATA);
    assert(plan(".").saved==0);
    assert(!close(open(j.final,O_CREAT|O_EXCL|O_WRONLY,0600)));
    assert(full_run(&j,&io,buffer)==FULL_RENAME);
    assert(!strcmp(plan(".").name,"nrio-full-004"));
    puts("PASS old partial preservation, truncated data and destination collision");

    j=plan(".");
    pause_at=~0u;
    short_write=true;
    assert(full_run(&j,&io,buffer)==FULL_WRITE);
    j=plan(".");
    assert(!j.saved && j.existing==FULL_BUFFER/2);
    fail_sync=sync_count+1;
    assert(full_run(&j,&io,buffer)==FULL_METADATA);
    j=plan(".");
    assert(!j.saved && j.existing==FULL_INTERVAL*512);
    fail_sync=sync_count+2;
    assert(full_run(&j,&io,buffer)==FULL_METADATA);
    assert(access(j.final,F_OK));
    fail_sync=0;
    j=plan(".");
    assert(full_run(&j,&io,buffer)==FULL_OK);
    validate(j);
    puts("PASS short SD write, failed data sync, failed record sync and retry");
}
