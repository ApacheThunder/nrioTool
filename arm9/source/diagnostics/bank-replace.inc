// Included by bank-files.c in the replacement-only build. Never called
// by the launcher, the automatic QA report, or the provisioning flow.
#include "udisk/updater.h"

#define PARKED DIR_CART "BANKSYS.BAK"

static bool unchanged_overlay(const struct bank_move *m, bool parked)
{
    if (!m->overlay) return !info(OVERLAY, NULL) && !info(PARKED, NULL);
    return !info(parked ? OVERLAY : PARKED, NULL) &&
           same(parked ? PARKED : OVERLAY, m->overlay, BANK_BYTES);
}

static bool move_idle(const struct bank_move *m)
{
    return journal_idle() && !info(OLD, NULL) && unchanged_overlay(m, false);
}

static bool all_ff(const uint8_t *p, unsigned n)
{
    while (n--) if (*p++ != 255) return false;
    return true;
}

// Decode only a complete populated bank, with intact stock markers.
// Never guess a byte from a peer bank (its save contents are independent).
static bool recover_half(const uint8_t *raw, uint8_t *out, unsigned *faults)
{
    *faults = 0;
    for (unsigned page=0; page<128; ++page,raw+=SETUP_PAGE) {
        const uint8_t *s=raw+BANK_PAGE;
        if (memcmp(s,"\x55\xaa\x55\xaa",4) || s[7] || s[11] || s[15]) return false;
        for (unsigned i=0; i<4; ++i,s+=16,out+=512) {
            uint8_t actual[3];
            memcpy(out,raw+512*i,512);
            udisk_payload_ecc(out,actual);
            unsigned matches=0;
            for (unsigned j=4;j<=12;j+=4) matches+=!memcmp(actual,s+j,3);
            if (matches==3) continue;
            ++*faults;
            if (matches==2) continue;
            // A data correction requires all three copies to agree,
            // a single-bit syndrome and a fresh ECC match after correction.
            if (memcmp(s+4,s+8,3) || memcmp(s+4,s+12,3)) return false;
            unsigned at;
            uint8_t corrected;
            if (udisk_check_payload_ecc(out,actual,s+4,&at,&corrected)!=UDISK_ECC_DATA_CORRECTED ||
                at>=512) return false;
            out[at]=corrected;
            udisk_payload_ecc(out,actual);
            if (memcmp(actual,s+4,3)) return false;
        }
    }
    return true;
}

static const uint8_t *saved_area(const struct bank_job *j, uint32_t address)
{
    return j->image + (address-BANK_FIRST)/BANK_BYTES*SETUP_BANK;
}

static bool move_backup(const struct bank_job *j, const struct bank_move *m, bool create)
{
    char path[64];
    snprintf(path,sizeof path,"%s/RECOVER.BIN",j->backup);
    if (create ? !write_new(path,j->pattern,BANK_BYTES) : !same(path,j->pattern,BANK_BYTES))
        return false;
    if (!m->overlay) return true;
    snprintf(path,sizeof path,"%s/SYSTEM.SDB",j->backup);
    return create ? write_new(path,m->overlay,BANK_BYTES) : same(path,m->overlay,BANK_BYTES);
}

bool bank_move_backup(struct bank_job *j, const struct bank_move *m)
{
    return bank_backup(j) && move_backup(j,m,true);
}

const char *bank_move_plan(const struct bank_device *d, struct bank_job *j,
                           struct bank_move *m, bank_progress_fn progress)
{
    if (!j->db || !j->work || j->starter || j->image || j->pattern ||
        !j->review[0] || !bank_geometry_ok(d) ||
        bank_registration(d,j->db,j->bytes,&m->old)!=REGISTERED ||
        !original(j) || info(NEW,NULL) || info(OLD,NULL) || info(PARKED,NULL))
        return "Check database and setup files.";
    if (!journal_idle()) return "Save pending or interrupted.\nKeep the journal and SRAM.";
    size_t n=0;
    int overlay=info(OVERLAY,&n);
    if (overlay) {
        if (overlay!=1 || n!=BANK_BYTES || !bank_verify_worker())
            return "Unknown SYSTEM.SDB. Kept.";
        m->overlay=malloc(BANK_BYTES);
        FILE *f=fopen(OVERLAY,"rb");
        if (!f) return "Cannot read SYSTEM.SDB.";
        bool ok=m->overlay && fread(m->overlay,1,BANK_BYTES,f)==BANK_BYTES;
        uint32_t header[]={0xe012e00e,m->old.addr[0],m->old.addr[1],m->old.pages};
        if (fclose(f) || !ok || memcmp(m->overlay+0x200,header,sizeof header) ||
            !same(OVERLAY,m->overlay,BANK_BYTES)) return "Overlay does not match banks.";
    }
    j->image=malloc(SETUP_REGION);
    j->pattern=malloc(BANK_BYTES);
    m->updated=malloc(j->bytes);
    if (!j->image || !j->pattern || !m->updated) return "Not enough RAM.";
    if (!bank_capture_region(d,j->image,false,progress) ||
        !bank_capture_region(d,j->image,true,progress)) return "Unstable NAND. No move.";
    unsigned faults[2];
    for (unsigned i=0;i<2;++i)
        if (!recover_half(saved_area(j,m->old.addr[i]),j->work+i*BANK_BYTES,&faults[i]))
            return "Cannot verify save contents.\nKeep banks and saves.";
    if (!faults[0] && !faults[1]) return "Retry clean. No move needed.";
    if (faults[0] && faults[1]) return "Both banks affected. Stop.";
    m->index=faults[1]?1:0;
    m->faults=faults[m->index];
    memcpy(j->pattern,j->work+m->index*BANK_BYTES,BANK_BYTES);
    uint32_t target=0;
    for (unsigned slot=0;slot<8;++slot) {
        uint32_t at=BANK_FIRST+slot*BANK_BYTES;
        if (at==m->old.addr[0] || at==m->old.addr[1]) continue;
        const uint8_t *raw=saved_area(j,at);
        if (all_ff(raw,SETUP_BANK)) {
            if (!target) target=at;
            continue;
        }
        for (unsigned k=0;k<128;++k) {
            const uint8_t *s=raw+k*SETUP_PAGE+BANK_PAGE;
            if ((s[0]==0x55 || s[2]==0x55) && (s[1]==0xaa || s[3]==0xaa) &&
                (!s[7] || !s[11] || !s[15])) return "Other save area found. Stop.";
        }
    }
    if (!target) return "No empty bank available.";
    memcpy(m->updated,j->db,j->bytes);
    for (size_t k=0;k<j->bytes;k+=8) {
        uint32_t row[2];
        memcpy(row,j->db+k,sizeof row);
        if (row[0]==0xfeefab01u+m->index) memcpy(m->updated+k+4,&target,4);
        else if (row[0]!=0xfeefab01 && row[0]!=0xfeefab02 &&
                 (!row[0] || row[0]==UINT32_MAX || row[1]>4 || row[0]>>16==0xfeef))
            return "Unknown database records.";
    }
    struct bank_pair next=m->old;
    next.addr[m->index]=target;
    j->plan=(struct bank_plan){.pair=next,.table=d->table,.data_base=d->data_base};
    return NULL;
}

static bool move_valid(const struct bank_device *d, const struct bank_job *j,
                       const struct bank_move *m)
{
    struct bank_pair old,next;
    if (m->index>1 || !m->faults || !bank_geometry_ok(d) ||
        j->plan.table!=d->table || j->plan.data_base!=d->data_base ||
        bank_registration(d,j->db,j->bytes,&old)!=REGISTERED ||
        bank_registration(d,m->updated,j->bytes,&next)!=REGISTERED ||
        memcmp(&old,&m->old,sizeof old) || memcmp(&next,&j->plan.pair,sizeof next) ||
        old.addr[1-m->index]!=next.addr[1-m->index] ||
        old.addr[m->index]==next.addr[m->index] ||
        !all_ff(saved_area(j,next.addr[m->index]),SETUP_BANK)) return false;
    for (size_t k=0;k<j->bytes;k+=8) {
        uint32_t key;
        memcpy(&key,j->db+k,4);
        if (memcmp(j->db+k,m->updated+k,key==0xfeefab01u+m->index ? 4 : 8)) return false;
    }
    unsigned faults;
    return recover_half(saved_area(j,old.addr[m->index]),j->work,&faults) &&
           faults==m->faults && !memcmp(j->pattern,j->work,BANK_BYTES);
}

static void encode_page(uint8_t *page, const uint8_t *data)
{
    memcpy(page,data,BANK_PAGE);
    uint8_t *s=page+BANK_PAGE;
    memset(s,255,64);
    s[0]=s[2]=0x55; s[1]=s[3]=0xaa;
    s[7]=s[11]=s[15]=0;
    for (unsigned i=0;i<4;++i,s+=16) {
        udisk_payload_ecc(data+i*512,s+8);
        memcpy(s+4,s+8,3);
        memcpy(s+12,s+8,3);
    }
}

// Program an erased candidate only. The original pair is never a target.
static bool move_program(const struct bank_device *d, uint32_t base, struct bank_job *j,
                         bank_progress_fn progress)
{
    uint8_t *actual=j->work,*expected=j->work+SETUP_PAGE;
    uint8_t *pattern=expected+SETUP_PAGE;
    for (unsigned pass=0;pass<3;++pass) {
        if (progress) progress(pass==2?"Copy save":"Test spare",pass+1);
        memset(pattern,pass?0x55:0xaa,BANK_PAGE);
        for (unsigned off=0;off<BANK_BYTES;off+=BANK_PAGE) {
            if (!d->read(base+off,actual,actual+BANK_PAGE) || !all_ff(actual,SETUP_PAGE)) return false;
            encode_page(expected,pass==2?j->pattern+off:pattern);
            if (!d->program(base+off,expected,expected+BANK_PAGE)) return false;
        }
        for (unsigned read=0;read<2;++read)
            for (unsigned off=0;off<BANK_BYTES;off+=BANK_PAGE) {
                encode_page(expected,pass==2?j->pattern+off:pattern);
                if (!d->read(base+off,actual,actual+BANK_PAGE) || memcmp(actual,expected,SETUP_PAGE))
                    return false;
            }
        if (pass<2)
            for (unsigned off=0;off<BANK_BYTES;off+=d->pages*BANK_PAGE)
                if (!d->erase(base+off)) return false;
    }
    return true;
}

static bool move_window(const struct bank_device *d, struct bank_job *j, const struct bank_move *m)
{
    const uint32_t target=j->plan.pair.addr[m->index];
    for (unsigned slot=0;slot<8;++slot) {
        uint32_t base=BANK_FIRST+slot*BANK_BYTES;
        for (unsigned off=0;off<BANK_BYTES;off+=BANK_PAGE) {
            uint8_t *expected=j->work+SETUP_PAGE;
            if (base==target) encode_page(expected,j->pattern+off);
            else memcpy(expected,saved_area(j,base)+(off/BANK_PAGE)*SETUP_PAGE,SETUP_PAGE);
            if (!d->read(base+off,j->work,j->work+BANK_PAGE) || memcmp(j->work,expected,SETUP_PAGE))
                return false;
        }
    }
    return bank_pair_check(d,&j->plan.pair,j->states,j->work) &&
           j->states[0]==BANK_DATA && j->states[1]==BANK_DATA;
}

bool bank_move_verify(const struct bank_device *d, struct bank_job *j, const struct bank_move *m)
{
    return move_valid(d,j,m) && !info(NEW,NULL) && journal_idle() &&
           same(DB,m->updated,j->bytes) && same(OLD,j->db,j->bytes) &&
           unchanged_overlay(m,true) && backup_files(j,false) && move_backup(j,m,false) &&
           move_window(d,j,m);
}

const char *bank_move_install(const struct bank_device *d, struct bank_job *j,
                              const struct bank_move *m, bank_progress_fn progress)
{
    if (!d->erase || !d->program || !move_valid(d,j,m) || !move_idle(m) ||
        !original(j) || info(NEW,NULL) || !backup_files(j,false) || !move_backup(j,m,false) ||
        !bank_capture_region(d,j->image,true,progress)) return "Preflight changed. Stopped.";
    if (!write_new(NEW,m->updated,j->bytes) || !bank_capture_region(d,j->image,true,progress) ||
        !move_valid(d,j,m) || !move_idle(m) || !original(j) || !same(NEW,m->updated,j->bytes) ||
        !backup_files(j,false) || !move_backup(j,m,false)) return "Stage changed. No bank write.";
    if (!move_program(d,j->plan.pair.addr[m->index],j,progress) || !move_window(d,j,m))
        return "Spare failed. Original kept.";
    if (!move_idle(m) || !original(j) || !same(NEW,m->updated,j->bytes) ||
        !backup_files(j,false) || !move_backup(j,m,false)) return "Changed. Original pair kept.";
    // Park the old generated overlay before publishing changed addresses.
    // A failed swap can safely leave it parked. XuluMenu rebuilds it.
    if (m->overlay && rename(OVERLAY,PARKED)) return "Cannot preserve SYSTEM.SDB.";
    if (!unchanged_overlay(m,true) || !journal_idle() || info(OLD,NULL) ||
        !original(j) || rename(DB,OLD)) return "Cannot preserve database.";
    if (info(DB,NULL) || !same(OLD,j->db,j->bytes) || !journal_idle() ||
        !unchanged_overlay(m,true) || !same(NEW,m->updated,j->bytes) || rename(NEW,DB)) {
        if (!info(DB,NULL) && same(OLD,j->db,j->bytes) && (rename(OLD,DB) || !original(j)))
            return "Rollback failed. Keep backup.";
        return "Publish failed. Keep backup.";
    }
    return bank_move_verify(d,j,m) ? NULL : "Post-check failed. Keep backup.";
}
