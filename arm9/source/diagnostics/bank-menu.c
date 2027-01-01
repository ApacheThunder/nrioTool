#include <nds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bank-setup.h"
#include "cart/slot1-watch.h"
#include "cart/cart-dldi.h"
#include "udisk/menu/udisk-setup.h"
#include "ui/ui.h"
#include "../../nrio-driver/card/bus.h"
#include "../../nrio-driver/ftl/state.h"
#include "../../nrio-driver/nand/page.h"

static struct bank_device reader(void)
{
    return (struct bank_device){.pages = nrio_pages_per_block,
                                .data_base = nrio_nand_data_base,
                                .table = nrio_block_table_address,
                                .read = nrio_bank_page};
}

static void progress(const char *label, unsigned i)
{
    iprintf("\x1b[4;0H%-18s %u  \n", label, i);
    swiWaitForVBlank();
}

static void describe(const struct bank_job *job)
{
    if (!job->plan.pair.pages || (job->plan.blank && job->plan.blank < 2))
        return;
    iprintf("Pages/block  %lu\n", (unsigned long)job->plan.pair.pages);
    const char *state[] = {"unverified", "erased", "data"};
    for (unsigned i = 0; i < 2; i++) {
        iprintf("Bank %u  %08lX  %s\n", i + 1, (unsigned long)job->plan.pair.addr[i],
                job->plan.blank ? "candidate" : state[job->states[i]]);
    }
}

#ifndef NRIO_BANK_INSPECT_ONLY
// Raw writes are bounded again at the device, including after card removal.
static const struct bank_plan *armed;
extern volatile bool sdMounted;
#ifdef NRIO_BANK_REPLACE
static uint32_t move_target;
#endif
static bool allowed(uint32_t at)
{
    if (!armed || !nrio_slot1_allowed() || nrio_bus_fault || !nrio_sector_capacity ||
        !nrioTool_mounted_cart_sectors() || at % BANK_PAGE)
        return false;
#ifdef NRIO_BANK_REPLACE
    if (move_target) {
        if (armed->blank || at - move_target >= BANK_BYTES) return false;
    } else if (armed->blank < 2 || armed->blank > 8) return false;
#endif
    struct bank_device d = reader();
    return bank_geometry_ok(&d) && bank_layout(&d, &armed->pair) && d.table == armed->table &&
           d.data_base == armed->data_base &&
           (at - armed->pair.addr[0] < BANK_BYTES || at - armed->pair.addr[1] < BANK_BYTES);
}
static bool erase_bank(uint32_t at)
{
    if (!allowed(at) || at % (nrio_pages_per_block * BANK_PAGE))
        return false;
    nrio_cached_logical_page = UINT32_MAX;
    nrio_set_nand_address(at);
    nrio_erase_nand_block();
    return allowed(at) && nrio_decode_nand_status() == 0 && allowed(at);
}
static bool program_bank(uint32_t at, const uint8_t *data, const uint8_t *spare)
{
    if (!allowed(at))
        return false;
    nrio_cached_logical_page = UINT32_MAX;
    nrio_set_nand_address(at);
    for (unsigned i = 0; i < 4; i++) {
        if (!allowed(at))
            return false;
        nrio_write_nand_sector_raw(data + 512 * i, i);
    }
    if (!allowed(at))
        return false;
    nrio_finish_nand_write((const u32 *)spare);
    return allowed(at) && nrio_decode_nand_status() == 0 && allowed(at);
}

static bool confirm(void)
{
    const unsigned mask = KEY_L | KEY_R | KEY_A;
    unsigned held = 0;
    while (nrio_slot1_allowed()) {
        swiWaitForVBlank();
        scanKeys();
        unsigned k = keysHeld();
        if (k & KEY_B)
            return false;
        if (k == mask)
            ++held;
        else
            held = 0;
        if (held == 180)
            return true;
        if (!(held % 6))
            iprintf("\x1b[16;0HHold   %3u%%", held * 100 / 180);
    }
    return false;
}

#ifdef NRIO_BANK_REPLACE
static const char *offer_move(struct bank_job *j, const struct bank_move *m)
{
    unsigned index=m->index;
    consoleClear();
    puts("4 Mbit bank recovery");
    iprintf("Bank %u   %08lX > %08lX\n",index+1,(unsigned long)m->old.addr[index],
            (unsigned long)j->plan.pair.addr[index]);
    iprintf("Affected sectors  %u\n",m->faults);
    puts("Affects all 4 Mbit games.\nOld banks stay intact.\n"
         "Backup to SD, test spare,\ncopy and verify, then switch.\n"
         "X  Review repair    B  Cancel");
    unsigned key;
    do {
        if (!nrio_slot1_allowed()) return "Card changed.";
        swiWaitForVBlank();
        scanKeys();
        key=keysDown() & (KEY_X|KEY_B);
    } while (!key);
    if (key & KEY_B) return "Cancelled. No changes.";
    consoleClear();
    puts("Confirm bank repair\nExperimental NAND write.");
    iprintf("Move bank %u to %08lX\n",index+1,(unsigned long)j->plan.pair.addr[index]);
    puts("Keep power connected.\nRelease all buttons first.\n"
         "Hold L + R + A for 3 seconds.\nB cancels.");
    // Require a release after X before counting the write chord.
    do {
        if (!nrio_slot1_allowed()) return "Card changed.";
        swiWaitForVBlank();
        scanKeys();
        key = keysHeld();
        if (key & KEY_B) return "Cancelled. No changes.";
    } while (key & (KEY_X | KEY_L | KEY_R | KEY_A));
    if (!confirm()) return "Cancelled. No changes.";
    consoleClear();
    puts("Saving verified SD backup...");
    if (!bank_move_backup(j,m)) return "SD backup failed. Cart intact.";
    if (!nrio_slot1_allowed() || !nrioTool_mount_setup_cart()) return "Cannot reopen cart.";
    struct bank_device writer=reader();
    writer.erase=erase_bank;
    writer.program=program_bank;
    move_target=j->plan.pair.addr[index];
    armed=&j->plan;
    const char *msg=bank_move_install(&writer,j,m,progress);
    armed=NULL;
    move_target=0;
    nrioTool_unmount_setup_cart();
    if (msg) return msg;
    if (!nrio_slot1_allowed() || !nrioTool_mount_report_cart()) return "Reopen failed. Keep backup.";
    struct bank_device verify=reader();
    bool ok=bank_move_verify(&verify,j,m);
    nrioTool_unmount_setup_cart();
    if (!ok) return "Recheck failed. Keep backup.";
    j->review[0]=0;
    return "New bank verified.\nOld bank and backup kept.\nRetry the game in XuluMenu.";
}
#endif
#if !defined(NRIO_BANK_REPLACE) || defined(NRIO_BANK_SETUP)
static const char *offer(struct bank_job *j)
{
    consoleClear();
    puts("4 Mbit setup / optional");
    describe(j);
    if (j->legacy)
        puts("Old filesystem data found.\nTwo areas are nearly zero.\nX  Review reuse    B  Back");
    else puts("\nTwo empty areas found.\nX  Review setup    B  Back");
    unsigned k;
    do {
        if (!nrio_slot1_allowed())
            return "Card changed.";
        swiWaitForVBlank();
        scanKeys();
        k = keysDown() & (KEY_X | KEY_B);
    } while (!k);
    if (k & KEY_B)
        return "Cancelled. No changes.";
    consoleClear();
    puts("First 4 Mbit bank setup\nExperimental NAND write.");
    describe(j);
    if (j->legacy)
        puts("Erase both old areas?\nOld data will be replaced.\nVerified SD backup first.\nHold L + R + A for 3 seconds.\nB cancels.");
    else puts("Test and register both banks.\nBackup to SD before writes.\nKeep power connected.\n"
         "Release all buttons first.\nHold L + R + A for 3 seconds.\nB cancels.");
    do {
        if (!nrio_slot1_allowed()) return "Card changed.";
        swiWaitForVBlank();
        scanKeys();
        k=keysHeld();
        if (k & KEY_B) return "Cancelled. No changes.";
    } while (k & (KEY_X | KEY_L | KEY_R | KEY_A));
    if (!confirm())
        return "Cancelled. No changes.";
    consoleClear();
    j->legacy_confirmed = j->legacy;
    puts("Saving backup on SD...");
    if (!bank_backup(j))
        return "SD backup failed. Cart intact.";
    if (!nrio_slot1_allowed() || !nrioTool_mount_setup_cart())
        return "Cannot reopen cart.";
    struct bank_device writer = reader();
    writer.erase = erase_bank;
    writer.program = program_bank;
    armed = &j->plan;
    const char *msg = bank_install(&writer, j, progress);
    armed = NULL;
    nrioTool_unmount_setup_cart();
    if (msg)
        return msg;
    // Reopen without write access so final verification cannot use the
    // previous libfat cache. Never run a second allocation here.
    if (!nrio_slot1_allowed() || !nrioTool_mount_report_cart())
        return "Reopen failed. Check banks.";
    struct bank_device d = reader();
    bool ok = bank_verify_install(&d, j);
    nrioTool_unmount_setup_cart();
    if (ok)
        j->plan.blank = 0;
    return ok ? "Banks installed and verified." : "Recheck failed. Keep backup.";
}
#endif
#endif

void nrio_bank_menu(void)
{
    SelectBotConsole();
    consoleClear();
    puts("4 Mbit banks / read only\nChecking registration...");
    struct bank_job job = {0};
    const char *msg = "Cannot mount N-Card.";
    bool read_only = true;
    const struct nrio_read_stats previous = nrio_reads;
    bool old_ecc = nrio_browser_ecc;
    nrio_browser_ecc = true;
    if (nrioTool_check_cart_filesystem() == NRIO_CART_FS_READY && nrioTool_mount_report_cart()) {
        struct bank_device d = reader();
        msg = bank_inspect(&d, &job, progress);
#ifdef NRIO_BANK_REPLACE
        struct bank_move move = {0};
        bool requested = job.plan.pair.pages && job.review[0] && nrio_slot1_allowed();
        if (requested && !sdMounted)
            msg="Repair needs an SD backup.\nRun from the DSi SD.";
        else if (requested) {
            puts("Checking for a safe spare...");
            msg=bank_move_plan(&d,&job,&move,progress);
        }
        nrioTool_unmount_setup_cart();
        if (requested && !msg && nrio_slot1_allowed()) {
            read_only=false;
            msg=offer_move(&job,&move);
        }
        free(move.overlay);
        free(move.updated);
#else
        nrioTool_unmount_setup_cart();
#endif
        // Only a successful first-time plan can enter first-time setup.
        // A failed repair must never fall through to allocation.
        if (!msg && nrio_slot1_allowed()) {
#if defined(NRIO_BANK_INSPECT_ONLY) || (defined(NRIO_BANK_REPLACE) && !defined(NRIO_BANK_SETUP))
            msg="Unregistered. Preview only.";
#else
            if (!sdMounted) msg="Setup needs a DSi SD backup.";
            else if (job.review[0] || job.plan.blank<2 || job.plan.blank>8)
                msg="Check bank registration.";
            else {
                read_only=false;
                msg=offer(&job);
            }
#endif
        }
    }
    nrio_browser_ecc = old_ecc;
    nrio_reads = previous;
    if (nrio_slot1_allowed() && msg) {
        consoleClear();
        puts(read_only ? "4 Mbit banks / read only" : "4 Mbit banks / result");
        if (read_only || !*job.review) describe(&job);
        if (*job.review) puts(job.review);
        puts(msg);
        if (read_only)
            puts("No changes made.");
        if (job.backup[0])
            iprintf("SD folder %s\n", job.backup);
        puts("\nA or B Back");
        do {
            swiWaitForVBlank();
            scanKeys();
        } while (nrio_slot1_allowed() && !(keysDown() & (KEY_A | KEY_B)));
    }
    bank_job_free(&job);
}

// Called with the report volume already mounted. Never arm a writer.
const char *nrio_check_banks(char *details, size_t capacity)
{
    struct bank_device d = reader();
    struct bank_job job = {0};
    const char *result = bank_inspect(&d, &job, NULL);
    if (job.plan.pair.pages && !job.plan.blank) {
        const char *state[] = {"unverified", "erased", "data"};
        snprintf(details,capacity,"Pages per block\t%lu\nLow bank\t%08lX  %s\nHigh bank\t%08lX  %s",
                 (unsigned long)job.plan.pair.pages,
                 (unsigned long)job.plan.pair.addr[0],state[job.states[0]],
                 (unsigned long)job.plan.pair.addr[1],state[job.states[1]]);
        if (*job.review && capacity) {
            size_t used = strlen(details);
            snprintf(details + used, capacity - used, "\n%s", job.review);
        }
    } else snprintf(details,capacity,"%s",job.review[0] ? job.review : "No confirmed bank pair.");
    if (job.legacy) result="Old areas. Review in Saves.";
    bank_job_free(&job);
    return result ? result : "Banks unregistered.";
}
