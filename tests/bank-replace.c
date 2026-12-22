// Exercise the same RAM NAND, FAT paths and write-fault hooks as setup.
#include "bank-setup.c"

static struct bank_move move;
static uint8_t contents[BANK_SAVE_BYTES], overlay[BANK_BYTES];
static const uint32_t rows[]={0x41424344,2,0xfeefab01,0x400000,0x45464748,3,0xfeefab02,0x440000};
static void prepare(unsigned pages, unsigned index)
{
    free(move.updated);
    free(move.overlay);
    move=(struct bank_move){0};
    fresh(pages,true);
    put(DB,rows,sizeof rows);
    for (unsigned i=0;i<2;++i) {
        for (unsigned off=0;off<BANK_BYTES;off+=BANK_PAGE) {
            uint8_t *p=page(BANK_FIRST+i*BANK_BYTES+off);
            memcpy(p,contents+i*BANK_BYTES+off,BANK_PAGE);
            uint8_t *s=p+BANK_PAGE;
            s[0]=s[2]=0x55;s[1]=s[3]=0xaa;
            s[7]=s[11]=s[15]=0;
            for (unsigned n=0;n<4;++n,s+=16) {
                udisk_payload_ecc(p+n*512,s+4);
                memcpy(s+8,s+4,3);memcpy(s+12,s+4,3);
            }
        }
    }
    // Reserve an occupied area ahead of the first usable candidate.
    page(0x480000)[0]=0;
    allowed[0]=allowed[1]=0x4c0000;
    page(BANK_FIRST+index*BANK_BYTES+7*BANK_PAGE)[1891]^=8;
}
static const char *plan_move(void)
{
    const char *msg=inspect();
    assert(msg && !writes);
    return bank_move_plan(&device,&job,&move,NULL);
}
static void start_move(unsigned pages,unsigned index)
{
    prepare(pages,index);
    const char *msg=plan_move();
    if (msg) fprintf(stderr,"%s\n",msg);
    assert(!msg && move.index==index && move.faults==1);
    assert(job.plan.pair.addr[index]==allowed[0]);
    assert(!memcmp(job.pattern,contents+index*BANK_BYTES,BANK_BYTES));
    assert(bank_move_backup(&job,&move));
}
static void preserved(void)
{
    assert(!memcmp(nand,job.image,3*SETUP_BANK));
    assert(!memcmp(nand+4*SETUP_BANK,job.image+4*SETUP_BANK,4*SETUP_BANK));
    expect("sd:/BANK000/WINDOW.BIN",job.image,SETUP_REGION);
    expect("sd:/BANK000/ORIGINAL.SDB",(const uint8_t *)rows,sizeof rows);
}
int main(int argc,char **argv)
{
    assert(argc==2 && read_file(argv[1],contents,sizeof contents)==sizeof contents);
    assert(!mkdir("init",0700) && !chdir("init"));
    FILE *f=fopen(getenv("MENU"),"rb");
    assert(f && !fseek(f,0x891d8,SEEK_SET) && fread(overlay+0x200,1,0x1960,f)==0x1960 && !fclose(f));
    for(unsigned pages=64;pages<=128;pages*=2) {
        uint32_t header[]={0xe012e00e,0x400000,0x440000,pages};
        memcpy(overlay+0x200,header,sizeof header);
        for(unsigned i=0;i<2;++i) {
            prepare(pages,i);
            put(BANK_OVERLAY,overlay,sizeof overlay);
            // DS filesystem is case-insensitive. Use one canonical name for the mock.
            assert(!rename(BANK_OVERLAY,"cart:/DSYSTEM/SYSTEM.SDB"));
            assert(!symlink("SYSTEM.SDB",BANK_OVERLAY));
            assert(!plan_move() && move.index==i && bank_move_backup(&job,&move));
            assert(!bank_move_install(&device,&job,&move,NULL));
            assert(bank_move_verify(&device,&job,&move));
            assert(erases==2*128/pages && programs==384);
            preserved();
            expect("cart:/DSYSTEM/BANKSYS.BAK",overlay,sizeof overlay);
            expect("sd:/BANK000/RECOVER.BIN",contents+i*BANK_BYTES,BANK_BYTES);
            struct bank_pair pair;
            assert(bank_lookup(&device,&pair) && pair.addr[i]==allowed[0] &&
                   pair.addr[1-i]==BANK_FIRST+(1-i)*BANK_BYTES);
            assert(bank_read(&device,&pair,i,job.work)==BANK_DATA);
            assert(!memcmp(job.work,contents+i*BANK_BYTES,BANK_BYTES));
            expect(OLD,(const uint8_t *)rows,sizeof rows);
            assert(strstr(inspect(),"ECC verified"));
        }
        printf("PASS %u pages, either bank, verified copy, old pair preserved, overlay parked\n",pages);
        // Sunny Flash layout: two registered slots and six empty candidates.
        prepare(pages,1);
        page(0x480000)[0]=255;
        allowed[0]=allowed[1]=0x480000;
        assert(!plan_move() && job.plan.pair.addr[1]==0x480000);
        assert(bank_move_backup(&job,&move) && !bank_move_install(&device,&job,&move,NULL));
        assert(!memcmp(nand,job.image,2*SETUP_BANK));
        assert(!memcmp(nand+3*SETUP_BANK,job.image+3*SETUP_BANK,5*SETUP_BANK));
        assert(bank_read(&device,&job.plan.pair,1,job.work)==BANK_DATA);
        assert(!memcmp(job.work,contents+BANK_BYTES,BANK_BYTES));
        puts("PASS first blank at 00480000, original two banks untouched");
        prepare(pages,1);put(LAST,"pending",7);assert(plan_move() && !writes);
        prepare(pages,1);put(NEW,"stale",5);assert(plan_move() && !writes);
        prepare(pages,1);page(0x440000+7*BANK_PAGE)[1891]^=1;assert(plan_move() && !writes);
        prepare(pages,1);page(0x400000)[0]^=1;assert(plan_move() && !writes);
        prepare(pages,1);memset(page(0x400000),255,SETUP_BANK);assert(plan_move() && !writes);
        prepare(pages,1);page(0x440000)[BANK_PAGE]=0;assert(plan_move() && !writes);
        prepare(pages,1);unreadable=0x440000;assert(plan_move() && !writes);unreadable=0;
        prepare(pages,1);alternating=0x440000;assert(plan_move() && !writes);alternating=0;
        prepare(pages,1);memset(page(0x480000),0,6*SETUP_BANK);assert(plan_move() && !writes);
        prepare(pages,1);memcpy(page(0x480000),page(0x400000),SETUP_PAGE);assert(plan_move() && !writes);
        prepare(pages,1);page(0x440000+7*BANK_PAGE)[1891]^=8;
        page(0x440000+7*BANK_PAGE)[BANK_PAGE+8]^=1;
        assert(!plan_move() && !memcmp(job.pattern,contents+BANK_BYTES,BANK_BYTES));
        start_move(pages,1);flip_first("sd:/BANK000/RECOVER.BIN");
        assert(bank_move_install(&device,&job,&move,NULL) && !writes);
        start_move(pages,1);put(LAST,"pending",7);
        assert(bank_move_install(&device,&job,&move,NULL) && !writes);
        start_move(pages,1);page(allowed[0])[0]=0;
        assert(bank_move_install(&device,&job,&move,NULL) && !writes);
        start_move(pages,1);move.updated[0]^=1;
        assert(bank_move_install(&device,&job,&move,NULL) && !writes);
        start_move(pages,1);fail_publish=true;
        assert(bank_move_install(&device,&job,&move,NULL));
        expect(DB,(const uint8_t *)rows,sizeof rows);preserved();
        start_move(pages,1);corrupt_at=384;
        assert(bank_move_install(&device,&job,&move,NULL));
        expect(DB,(const uint8_t *)rows,sizeof rows);preserved();
        printf("PASS %u pages, invalid source, live save, collisions, backup, late changes, rollback\n",pages);
        start_move(pages,1);
        for(unsigned failure=1;failure<=384+2*128/pages;++failure) {
            memcpy(nand,job.image,SETUP_REGION);
            writes=erases=programs=0;
            fail_at=failure;
            assert(bank_move_install(&device,&job,&move,NULL) && writes==failure);
            assert(!unlink(NEW));
            expect(DB,(const uint8_t *)rows,sizeof rows);
            assert(!memcmp(nand,job.image,3*SETUP_BANK));
            assert(!memcmp(nand+4*SETUP_BANK,job.image+4*SETUP_BANK,4*SETUP_BANK));
        }
        printf("PASS all %u candidate erase/program failure points\n",384+2*128/pages);
    }
    bank_job_free(&job);free(move.updated);free(move.overlay);
    return 0;
}
