#include "file-browser/file-transfer.h"
#include <stdio.h>
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <glob.h>
enum { BLOCK = 32768, SIZE = 80*BLOCK+47 };
static uint8_t source[SIZE], buffer[SIZE];
static int fail_write, short_write, fail_read, corrupt, fail_sync;
static unsigned writes;
static uint64_t stop;
static bool cancel_verify;
static const char *src = "sd:/A.NDS", *dst = "cart:/A.NDS";
ssize_t __real_write(int,const void *,size_t);
ssize_t __real_read(int,void *,size_t);
int __real_fsync(int);
ssize_t __wrap_write(int fd,const void *buf,size_t n)
{
    if (n==BLOCK) {
        ++writes;
        if (fail_write) { --fail_write; errno=EIO; return -1; }
        if (short_write) { --short_write; return __real_write(fd,buf,127); }
    }
    return __real_write(fd,buf,n);
}
ssize_t __wrap_read(int fd,void *buf,size_t n)
{
    if (n==BLOCK && fail_read) { --fail_read; errno=EIO; return -1; }
    return __real_read(fd,buf,n);
}
int __wrap_fsync(int fd)
{
    if (fail_sync) { --fail_sync; errno=EIO; return -1; }
    return __real_fsync(fd);
}
static bool fail_cleanup, fail_restore;
int __real_rename(const char *, const char *);
int __real_unlink(const char *);
int __wrap_rename(const char *from,const char *to)
{
    if (fail_restore && !strcmp(to,dst)) { errno=EIO; return -1; }
    return __real_rename(from,to);
}
int __wrap_unlink(const char *path)
{
    struct stat st;
    if (fail_cleanup && strstr(path,".BAK") && !stat(path,&st) && st.st_size) {
        errno=EIO;
        return -1;
    }
    return __real_unlink(path);
}
static void damage(void)
{
    glob_t g;
    assert(!glob("cart:/*.PRT",0,NULL,&g) && g.gl_pathc==1);
    int fd=open(g.gl_pathv[0],O_RDWR);
    assert(fd>=0 && pwrite(fd,"bad",3,3*BLOCK+15)==3 && !close(fd));
    globfree(&g);
}
static bool poll(void *unused,bool verify,uint64_t pos,uint64_t total)
{
    (void)unused;
    assert(total==SIZE);
    if (verify && !pos && corrupt) { damage(); --corrupt; }
    return !(stop && pos>=stop) && !(cancel_verify && verify);
}
static int paste(void) {return nrio_file_transfer(src,dst,false,true,poll,NULL);}
static void check(void)
{
    FILE *f=fopen(dst,"rb");
    assert(f && fread(buffer,1,SIZE,f)==SIZE && !memcmp(source,buffer,SIZE));
    assert(fgetc(f)==EOF && !fclose(f));
    glob_t g;
    assert(glob("cart:/*.PRT",0,NULL,&g)==GLOB_NOMATCH);
    assert(glob("cart:/*.RSM",0,NULL,&g)==GLOB_NOMATCH);
}
int main(void)
{
    assert(!mkdir("cart:",0700) && !mkdir("sd:",0700));
    for(unsigned i=0;i<SIZE;i++)source[i]=i*37+5;
    FILE *f=fopen(src,"wb");
    assert(f && fwrite(source,1,SIZE,f)==SIZE && !fclose(f));
    f=fopen(dst,"wb");
    assert(f && fputs("old",f)>=0 && !fclose(f));
    stop=38*BLOCK;
    assert(paste()==NRIO_FILE_CANCELLED && nrio_transfer.retained);
    f=fopen(dst,"rb");
    assert(f && fread(buffer,1,4,f)==3 && !memcmp(buffer,"old",3) && !fclose(f));
    damage();
    stop=0; writes=0;
    assert(paste()==NRIO_FILE_OK && nrio_transfer.resumed==37*BLOCK && writes==43);
    check();
    fail_read=1; short_write=1; fail_write=1; corrupt=1;
    assert(paste()==NRIO_FILE_OK && nrio_transfer.retries>=4);
    check();
    fail_write=4;
    assert(paste()==NRIO_FILE_FAILED && nrio_transfer.retained && nrio_transfer.retries==3);
    fail_sync=1;
    assert(paste()==NRIO_FILE_OK && nrio_transfer.retries==1);
    check();
    cancel_verify=true;
    assert(paste()==NRIO_FILE_CANCELLED && nrio_transfer.retained);
    cancel_verify=false; writes=0;
    assert(paste()==NRIO_FILE_OK && !writes && nrio_transfer.resumed==SIZE);
    check();
    f=fopen("cart:/NRIO0000.BAK","wb");
    assert(f && fputs("unrelated",f)>=0 && !fclose(f));
    fail_cleanup=true;
    assert(paste()==NRIO_FILE_OLD_KEPT && !strcmp(nrio_transfer.backup_name,"NRIO0001.BAK"));
    fail_cleanup=false;
    fail_restore=true;
    assert(paste()==NRIO_FILE_RESTORE_FAILED && !strcmp(nrio_transfer.backup_name,"NRIO0002.BAK"));
    assert(access(dst,F_OK)!=0 && access(src,F_OK)==0);
    for (int i=1;i<=2;++i) {
        f=fopen(i==1?"cart:/NRIO0001.BAK":"cart:/NRIO0002.BAK","rb");
        assert(f && fread(buffer,1,SIZE,f)==SIZE && !memcmp(buffer,source,SIZE) && !fclose(f));
    }
    fail_restore=false;
    assert(paste()==NRIO_FILE_OK && !nrio_transfer.backup_name[0]);
    check();
    puts("PASS exact retained filenames after cleanup and rollback failures");
    puts("PASS short writes, read/write/sync retries, repair, bounded failure, resume and replace");
}
