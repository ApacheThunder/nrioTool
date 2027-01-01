// Disposable host cart. No device drivers or real mount points.
#include "diagnostics/bank-setup.h"
#include "common/assets/bundle-assets.h"
#include "udisk/updater.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

#define DB "cart:/DSYSTEM/savetype.sdb"
#define OLD "cart:/DSYSTEM/BANKOLD.BAK"
#define NEW "cart:/DSYSTEM/BANKNEW.TMP"
#define LAST "cart:/DSYSTEM/LASTSAVE.SDB"
static uint8_t nand[SETUP_REGION], starter[BANK_BYTES];
#ifndef NRIO_BANK_REPLACE
static uint8_t original[BANK_BYTES];
#endif
static size_t size;
static unsigned erases, programs, fail_at, corrupt_at, writes;
static bool fail_publish;
static const char *damage_after_move;
static void flip_first(const char *name)
{
    FILE *f = fopen(name, "r+b");
    assert(f);
    int byte = fgetc(f);
    assert(byte != EOF && !fseek(f, 0, SEEK_SET));
    assert(fputc(byte ^ 1, f) != EOF && !fclose(f));
}
static unsigned unstable_page, unreadable, alternating, flip;
static unsigned transient_at, transient_mask, transient_count;
static bool transient_spare;
static struct bank_device device;
static struct bank_job job;
static uint32_t allowed[2];
static void put(const char *name, const void *buf, size_t n)
{
    FILE *f = fopen(name, "wb");
    assert(f && fwrite(buf, 1, n, f) == n && !fclose(f));
}
static size_t read_file(const char *name, uint8_t *out, size_t max)
{
    FILE *f = fopen(name, "rb");
    assert(f);
    size_t n = fread(out, 1, max, f);
    assert(fgetc(f) == EOF && !ferror(f) && !fclose(f));
    return n;
}
static void expect(const char *name, const uint8_t *data, size_t n)
{
    static uint8_t check[SETUP_REGION];
    assert(read_file(name, check, sizeof check) == n && !memcmp(data, check, n));
}
int __real_rename(const char *, const char *);
int __wrap_rename(const char *a, const char *b)
{
    if (fail_publish && !strcmp(a, NEW))
        return -1;
    int rc = __real_rename(a, b);
    if (!rc && damage_after_move && !strcmp(b, OLD)) {
        if (!strcmp(damage_after_move, DB) || !strcmp(damage_after_move, LAST))
            put(damage_after_move, "arrived", 7);
        else
            flip_first(damage_after_move);
        damage_after_move = NULL;
    }
    return rc;
}
uint32_t nrio_update_crc32(uint32_t crc, const uint8_t *buf, size_t n)
{
    return UINT32_MAX ^ crc32(crc ^ UINT32_MAX, buf, n);
}
bool nrio_asset_info(unsigned id, size_t *n, uint32_t *crc)
{
    assert(id == NRIO_ASSET_SAVETYPE);
    *n = size;
    *crc = crc32(0, starter, size);
    return true;
}
bool nrio_asset_expand(unsigned id, void *buf, size_t n)
{
    assert(id == NRIO_ASSET_SAVETYPE && n == size);
    memcpy(buf, starter, size);
    return true;
}
bool nrio_asset_slice(unsigned id, size_t offset, void *out, size_t length)
{
    assert(id==NRIO_ASSET_XMENU && offset==0x8ab3c && length==BANK_BYTES);
    FILE *f=fopen(getenv("MENU"),"rb");
    assert(f && !fseek(f,offset,SEEK_SET) && fread(out,1,length,f)==length && !fclose(f));
    return true;
}
static uint8_t *page(uint32_t at)
{
    assert(at >= BANK_FIRST && at < BANK_LIMIT && !(at % BANK_PAGE));
    return nand + (at - BANK_FIRST) / BANK_PAGE * SETUP_PAGE;
}
static bool read_raw(uint32_t at, uint8_t *data, uint8_t *spare)
{
    if (at == device.table) {
        memset(data, 0, BANK_PAGE);
        memset(spare, 0, 64);
        spare[0] = 0x55;
        spare[1] = 0xaa;
        spare[11] = spare[15] = 0xab;
        return true;
    }
    if (at == unreadable) return false;
    uint8_t *p = page(at);
    memcpy(data, p, BANK_PAGE);
    if (at == alternating && (++flip & 1)) data[0] ^= 1;
    memcpy(spare, p + BANK_PAGE, 64);
    if (at==transient_at && transient_count) {
        (transient_spare ? spare : data)[0]^=transient_mask;
        transient_count--;
    }
    if (at == unstable_page) {
        data[0] ^= 1;
        unstable_page = 0;
    }
    return true;
}
static bool authorize(uint32_t at)
{
    assert(at - allowed[0] < BANK_BYTES || at - allowed[1] < BANK_BYTES);
    assert(!access(NEW, F_OK));
    return ++writes != fail_at;
}
static bool erase(uint32_t at)
{
    assert(at % (device.pages * BANK_PAGE) == 0);
    if (!authorize(at))
        return false;
    memset(page(at), 255, device.pages * SETUP_PAGE);
    ++erases;
    return true;
}
static bool program(uint32_t at, const uint8_t *buf, const uint8_t *spare)
{
    if (!authorize(at))
        return false;
    uint8_t *p = page(at);
    for (unsigned i = 0; i < SETUP_PAGE; i++)
        assert(p[i] == 255);
    memcpy(p, buf, BANK_PAGE);
    memcpy(p + BANK_PAGE, spare, 64);
    ++programs;
    if (programs == corrupt_at)
        p[BANK_PAGE + 9] ^= 1;
    return true;
}
static void fresh(unsigned pages, bool has_db)
{
    static int id;
    char dir[40];
    bank_job_free(&job);
    sprintf(dir, "../case%03d", ++id);
    assert(!mkdir(dir, 0700) && !chdir(dir));
    assert(!mkdir("sd:", 0700) && !mkdir("cart:", 0700) && !mkdir("cart:/DSYSTEM", 0700));
    if (id%2) put("cart:/DSYSTEM/XMENU.BAK", "bad", 3);
    if (has_db)
        put(DB, starter, size);
    memset(nand, 255, sizeof nand);
    device = (struct bank_device){pages,    pages << 17, (pages << 17) - 0x100000,
                                  read_raw, erase,       program};
    erases = programs = fail_at = corrupt_at = writes = 0;
    fail_publish = false;
}
#ifndef NRIO_BANK_REPLACE
static void plan(void)
{
    assert(!bank_inspect(&device, &job, NULL));
    assert(!writes);
    memcpy(allowed, job.plan.pair.addr, sizeof allowed);
    assert(bank_backup(&job));
}
#endif
static const char *inspect(void)
{
    bank_job_free(&job);
    unsigned prior = writes;
    const char *msg = bank_inspect(&device, &job, NULL);
    assert(msg && prior == writes);
    return msg;
}
#ifndef NRIO_BANK_REPLACE
static const char *damage;
static bool after_test;
static void change_during_scan(const char *step, unsigned slot)
{
    if (damage && slot == 8 && !access(NEW, F_OK) &&
        !strcmp(step, after_test ? "Final check" : "Check window")) {
        put(damage, "bad", 3);
        damage = NULL;
    }
}

int main(int argc, char **argv)
{
    assert(argc == 2 || argc == 4 || argc == 6);
    size = read_file(argv[1], starter, sizeof starter);
    assert(size == 9952);
    assert(!mkdir("init", 0700) && !chdir("init"));
    struct bank_pair p;
    // A mounted modern volume may still carry the previous format's
    // allocation records in the bank window. Never offer an ordinary setup.
    fresh(128, true);
    const char *window=getenv("NRIO_BANK_LEGACY");
    if (window) {
        assert(read_file(window,nand,sizeof nand)==sizeof nand);
    } else {
        memset(nand,0,sizeof nand);
        for (unsigned slot=3;slot<=5;slot+=2) {
            for (unsigned k=0;k<128;k++) {
                uint8_t *s=nand+slot*SETUP_BANK+k*SETUP_PAGE+BANK_PAGE;
                s[0]=4;s[1]=8;s[4]=8+slot;
                memset(s+20,255,44);
            }
            nand[slot*SETUP_BANK+15]=3;
        }
    }
    static uint8_t legacy[SETUP_REGION];
    if (!window) {
        uint8_t *tag=nand+7*SETUP_BANK+80*SETUP_PAGE+BANK_PAGE;
        tag[0]=4;tag[1]=9;tag[4]=15;
        memset(tag+20,255,44);
    }
    memcpy(legacy,nand,sizeof nand);
    transient_at=BANK_FIRST+7*BANK_BYTES+80*BANK_PAGE;
    transient_mask=1;
    transient_count=1;
    assert(bank_compare_setup(&device,legacy,NULL));
    transient_count=20;
    assert(!bank_compare_setup(&device,legacy,NULL));
    transient_count=1;
    transient_mask=3;
    assert(!bank_compare_setup(&device,legacy,NULL));
    transient_mask=1;
    transient_count=1;
    transient_spare=true;
    assert(!bank_compare_setup(&device,legacy,NULL));
    transient_spare=false;
    transient_count=1;
    assert(!bank_capture_region(&device,legacy,true,NULL));
    transient_at=BANK_FIRST+3*BANK_BYTES;
    transient_count=1;
    assert(!bank_compare_setup(&device,legacy,NULL));
    assert(!writes);
    puts("PASS untouched legacy page reread, persistent change, multiple bits, spare and selected bank refusal");
    nand[3*SETUP_BANK+32]=0xff;
    assert(inspect() && !job.legacy);
    memcpy(nand,legacy,sizeof nand);
    nand[3*SETUP_BANK+BANK_PAGE+20]=0;
    assert(inspect() && !job.legacy);
    memcpy(nand,legacy,sizeof nand);
    nand[BANK_PAGE]=0x55;nand[BANK_PAGE+1]=0xaa;nand[BANK_PAGE+7]=0;
    assert(inspect() && !job.legacy);
    memcpy(nand,legacy,sizeof nand);
    bank_job_free(&job);
    plan();
    assert(job.legacy && allowed[0]==0x4c0000 && allowed[1]==0x540000);
    assert(bank_install(&device,&job,NULL) && !writes);
    job.legacy_confirmed=true;
    nand[5*SETUP_BANK+10]^=1;
    assert(bank_install(&device,&job,NULL) && !writes);
    memcpy(nand,legacy,sizeof nand);
    assert(!bank_install(&device,&job,NULL) && bank_verify_install(&device,&job));
    transient_at=BANK_FIRST+7*BANK_BYTES+80*BANK_PAGE;
    transient_count=1;
    assert(bank_verify_region(&device,&job.plan,legacy,NULL,true));
    transient_count=1;
    assert(!bank_verify_region(&device,&job.plan,legacy,NULL,false));
    transient_at=allowed[1];
    transient_count=1;
    assert(!bank_verify_region(&device,&job.plan,legacy,NULL,true));
    for (unsigned i=0;i<8;i++)
        if(i!=3 && i!=5) assert(!memcmp(legacy+i*SETUP_BANK,nand+i*SETUP_BANK,SETUP_BANK));
    puts("PASS legacy bank review, refusal, changed data, qualification and six adjacent regions preserved");
    for (unsigned pages = 64; pages <= 128; pages *= 2) {
        fresh(pages, true);
        uint32_t rows[] = {0xfeefab01, 0x400000, 0xfeefab02, 0x440000, 0xfeefab01, 0x480000};
        assert(bank_registration(&device, (uint8_t *)rows, 16, &p) == REGISTERED);
        assert(bank_registration(&device, (uint8_t *)rows, 8, &p) == CONFLICT);
        assert(bank_registration(&device, (uint8_t *)rows, 24, &p) == CONFLICT);
        assert(bank_registration(&device, (uint8_t *)rows, 15, &p) == CONFLICT);
        uint32_t bad[] = {0, 0x3c0000, 0x440001, 0x440000, 0x600000, 0xfffffffe};
        for (unsigned i = 0; i < sizeof bad / sizeof *bad; i++) {
            rows[1] = bad[i];
            put(DB, rows, 16);
            inspect();
            assert(!writes);
        }
        for (unsigned exists = 0; exists <= 1; exists++) {
            fresh(pages, exists);
            nand[0] = 42;
            nand[2 * SETUP_BANK + SETUP_PAGE - 1] = 0;
            plan();
            assert(allowed[0] == 0x440000 && allowed[1] == 0x4c0000);
            const char *result = bank_install(&device, &job, NULL);
            if (result)
                fprintf(stderr, "setup error %s (%u %u)\n", result, erases, programs);
            assert(!result);
            assert(erases == 6 * 128 / pages && programs == 768);
            assert(nand[0] == 42 && nand[2 * SETUP_BANK + SETUP_PAGE - 1] == 0);
            if (exists)
                expect(OLD, starter, size);
            else
                assert(access(OLD, F_OK));
            expect(DB, job.db, size + 16);
            assert(!memcmp(job.db, starter, size));
            unsigned before_check = writes;
            struct bank_device reader = device;
            reader.erase = NULL;
            reader.program = NULL;
            assert(bank_verify_install(&reader, &job));
            flip_first(DB);
            assert(bank_lookup(&reader, &p)); // Pair still looks valid.
            assert(!bank_verify_install(&reader, &job));
            flip_first(DB);
            if (exists) {
                flip_first(OLD);
                assert(!bank_verify_install(&reader, &job));
                flip_first(OLD);
            }
            flip_first("sd:/BANK000/PLAN.BIN");
            assert(!bank_verify_install(&reader, &job));
            flip_first("sd:/BANK000/PLAN.BIN");
            put(LAST,"pending",7);
            assert(!bank_verify_install(&reader, &job) && !unlink(LAST));
            put(NEW,"other",5);
            assert(!bank_verify_install(&reader, &job) && !unlink(NEW));
            assert(bank_verify_install(&reader, &job) && before_check == writes);
            assert(strstr(inspect(), "ECC verified"));
            assert(!memcmp(job.plan.pair.addr, allowed, sizeof allowed));
            assert(bank_install(&device, &job, NULL) && programs == 768);
            page(allowed[0])[BANK_PAGE + 8] ^= 1;
            assert(strstr(inspect(), "needs review"));
            assert(strstr(job.review,"Bank 1 first bad page 0") && strstr(job.review,"OK 2/3"));
            page(allowed[0])[BANK_PAGE + 8] ^= 1;
            unsigned at = allowed[1] + 127 * BANK_PAGE;
            uint8_t *raw = page(at), saved[SETUP_PAGE];
            memcpy(saved, raw, sizeof saved);
            raw[BANK_PAGE + 16 + 8] ^= 1;
            assert(strstr(inspect(), "needs review") && strstr(job.review,"Bank 2 first bad page 127"));
            assert(strstr(job.review,"Sector 1 ECC copies OK 2/3") && strstr(job.review,"Repeat reads match"));
            raw[BANK_PAGE + 16 + 4] ^= 1;
            raw[BANK_PAGE + 16 + 12] ^= 1;
            assert(strstr(inspect(), "needs review") && strstr(job.review,"OK 0/3"));
            raw[BANK_PAGE] = 0;
            assert(strstr(inspect(), "needs review") && strstr(job.review,"Spare 00AA55AA"));
            memset(raw, 255, sizeof saved);
            assert(strstr(inspect(), "needs review") && strstr(job.review,"1 erased, 127 data"));
            memcpy(raw, saved, sizeof saved);
            unstable_page = at;
            assert(strstr(inspect(), "needs review") && strstr(job.review,"now agree"));
            unreadable = at;
            assert(strstr(inspect(), "needs review") && strstr(job.review,"Read failed"));
            unreadable = 0;
            alternating = at;
            flip = 0;
            assert(strstr(inspect(), "needs review") && strstr(job.review,"Data reads differ"));
            alternating = 0;
            assert(strstr(inspect(), "ECC verified") && !*job.review);
            for (unsigned i=0;i<2;++i) memset(page(allowed[i]),255,SETUP_BANK);
            unsigned prior=writes;
            assert(strstr(inspect(), "Empty banks") && !*job.review);
            put(LAST,"pending",7);
            assert(strstr(inspect(), "Save pending") && !*job.review);
            assert(!unlink(LAST) && writes==prior);
            assert(programs == 768);
        }
        printf("PASS %u pages: existing, conflicts, starter, nonadjacent empty pair, ECC, repeat\n",
               pages);
    }
    fresh(128, true);
    put(LAST, "pending", 7);
    inspect();
    fresh(128, true);
    put(NEW, "prior", 5);
    inspect();
    fresh(128, true);
    put("cart:/DSYSTEM/SYSTEM.SDB", "stale", 5);
    inspect();
    fresh(128, true);
    memset(nand, 0, sizeof nand);
    inspect();
    fresh(128, true);
    device.table = 0x500000;
    inspect();
    fresh(128, true);
    plan();
    put(DB, "different", 9);
    assert(bank_install(&device, &job, NULL) && !writes);
    fresh(128, true);
    plan();
    put(LAST, "pending", 7);
    assert(bank_install(&device, &job, NULL) && !writes);
    fresh(128, true);
    plan();
    nand[0] = 0;
    assert(bank_install(&device, &job, NULL) && !writes);
    fresh(128, true);
    plan();
    put("sd:/BANK000/WINDOW.BIN", "bad", 3);
    assert(bank_install(&device, &job, NULL) && !writes);
    fresh(128, true);
    plan();
    const char *targets[] = {NEW, LAST, "sd:/BANK000/WINDOW.BIN", "sd:/BANK000/PLAN.BIN"};
    for (unsigned i = 0; i < sizeof targets / sizeof *targets; ++i) {
        damage = targets[i];
        assert(bank_install(&device, &job, change_during_scan) && !damage && !writes);
        expect(DB, starter, size);
        assert(!access(NEW, F_OK));
        fresh(128, true);
        plan();
    }
    after_test = true;
    damage = "sd:/BANK000/ORIGINAL.SDB";
    assert(bank_install(&device, &job, change_during_scan) && !damage && programs == 768);
    expect(DB, starter, size);
    assert(!access(NEW, F_OK) && access(OLD, F_OK));
    puts("PASS late staging, journal and backup changes block erase or publication");
    fresh(128, true);
    plan();
    damage_after_move = NEW;
    assert(bank_install(&device, &job, NULL) && !damage_after_move);
    expect(DB, starter, size);
    assert(!access(NEW, F_OK));
    fresh(128, true);
    plan();
    damage_after_move = OLD;
    assert(bank_install(&device, &job, NULL) && !damage_after_move);
    assert(access(DB, F_OK) && !access(OLD, F_OK) && !access(NEW, F_OK));
    fresh(64, true);
    plan();
    damage_after_move = DB;
    assert(bank_install(&device, &job, NULL) && !damage_after_move);
    expect(DB, (const uint8_t *)"arrived", 7);
    expect(OLD, starter, size);
    expect(NEW, job.db, size + 16);
    fresh(64, true);
    plan();
    damage_after_move = LAST;
    assert(bank_install(&device, &job, NULL) && !damage_after_move);
    expect(LAST, (const uint8_t *)"arrived", 7);
    expect(DB, starter, size);
    expect(NEW, job.db, size + 16);
    puts("PASS new database and pending journal preserved in rename gap");
    puts("PASS database swap rejects damaged staging and never restores damaged original");
    fresh(128, true);
    plan();
    fail_publish = true;
    assert(bank_install(&device, &job, NULL));
    expect(DB, starter, size);
    inspect();
    fresh(128, true);
    plan();
    corrupt_at = 730;
    assert(bank_install(&device, &job, NULL));
    expect(DB, starter, size);
    inspect();
    for (unsigned pages = 64; pages <= 128; pages *= 2) {
        // Three passes over two banks. Each bank is erased in full before
        // programming. Always include every erase and both ends of each block.
        const unsigned blocks = 128 / pages;
        const unsigned per_bank = blocks + 128;
        unsigned tested = 0;
        for (unsigned i = 0; i < 6 * per_bank; ++i) {
            unsigned step = i % per_bank;
            if (step >= blocks && (step - blocks) % pages != 0 &&
                (step - blocks) % pages != pages - 1 && i % 37 && !getenv("BANK_ALL_FAULTS"))
                continue;
            fresh(pages, true);
            plan();
            fail_at = i + 1;
            const char *result = bank_install(&device, &job, NULL);
            assert(result && strstr(result, "Bank test failed"));
            assert(writes == fail_at && programs + erases == i);
            expect(DB, starter, size);
            expect(NEW, job.db, size + 16);
            expect("sd:/BANK000/ORIGINAL.SDB", starter, size);
            expect("sd:/BANK000/WINDOW.BIN", job.image, SETUP_REGION);
            expect("sd:/BANK000/PLAN.BIN", (const uint8_t *)&job.plan, sizeof job.plan);
            assert(access(OLD, F_OK));
            inspect();
            ++tested;
        }
        printf("PASS %u pages: %u interrupted writes through operation %u\n",
               pages, tested, 6 * per_bank);
    }
    puts("PASS changed media, journal, backup mismatch, failed publication and injected NAND "
         "faults");
    fresh(128, true);
    unstable_page = BANK_FIRST + BANK_PAGE;
    assert(strstr(inspect(), "mismatch"));
    fresh(128, true);
    plan();
    assert(!remove("sd:/BANK000/PLAN.BIN"));
    assert(bank_install(&device, &job, NULL) && !writes);
    fresh(128, true);
    plan();
    assert(!bank_install(&device, &job, NULL));
    assert(!unlink(OLD));
    put(DB, starter, size);
    assert(strstr(inspect(), "No safe pair"));
    assert(!job.plan.pair.pages && strstr(job.review,"00400000"));
    fresh(128,true);
    memset(nand,0,sizeof nand);
    assert(strstr(inspect(),"No empty bank") && !job.plan.pair.pages && !writes);
    memset(nand,255,SETUP_BANK);
    assert(strstr(inspect(),"Only one empty") && !job.plan.pair.pages && !writes);
    puts("PASS unstable window, missing receipt, stranded initialized banks and incomplete pairs");
    if (argc >= 4) {
        fresh(128, true);
        assert(read_file(argv[2], nand, sizeof nand) == sizeof nand);
        inspect();
        assert(!writes);
        size_t n = read_file(argv[3], original, sizeof original);
        assert(bank_registration(&device, original, n, &p) == REGISTERED);
        assert(p.addr[0] == 0x400000 && p.addr[1] == 0x440000);
        put(DB, original, n);
        inspect();
        expect(DB, original, n);
        puts("PASS captured original window refused, physical pair registration recognized");
    }
    if (argc == 6) {
        // SNAP captures omit spare. Rebuild it with the independent updater encoder.
        uint8_t *half = malloc(BANK_BYTES);
        assert(half);
        for (unsigned b = 0; b < 2; b++) {
            assert(read_file(argv[4 + b], half, BANK_BYTES) == BANK_BYTES);
            for (unsigned i = 0; i < 128; i++) {
                uint8_t *at = page(p.addr[b] + i * BANK_PAGE), *spare = at + BANK_PAGE;
                memcpy(at, half + i * BANK_PAGE, BANK_PAGE);
                memset(spare, 255, 64);
                spare[0] = spare[2] = 0x55;
                spare[1] = spare[3] = 0xaa;
                spare[7] = spare[11] = spare[15] = 0;
                for (unsigned j = 0; j < 4; j++, spare += 16) {
                    udisk_payload_ecc(at + 512 * j, spare + 8);
                    memcpy(spare + 4, spare + 8, 3);
                    memcpy(spare + 12, spare + 8, 3);
                }
            }
        }
        free(half);
        assert(strstr(inspect(), "ECC verified"));
        memset(page(p.addr[1]), 255, SETUP_BANK);
        put(LAST, "pending", 7);
        assert(strstr(inspect(), "One bank erased"));
        expect(LAST, (const uint8_t *)"pending", 7);
        assert(!writes);
        puts("PASS captured data with reconstructed ECC and pending erased window preserved");
    }
    bank_job_free(&job);
    return 0;
}
#endif
