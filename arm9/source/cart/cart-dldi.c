#include <nds.h>
#include <fat.h>

#include "../../nrio-driver/dldi/iointerface.h"
#include "../../nrio-driver/ftl/mapping.h"
#include "cart-dldi.h"
#include "menu-fat.h"
#include "../../nrio-driver/ftl/state.h"
#include "cart-probe.h"
#include "slot1-watch.h"
#include "udisk/menu/udisk-setup.h"

static bool opened;
static bool writable;
static bool mounted;
static struct nrio_fat_pair mirrors;
static struct nrio_menu_fat menu;

/* libfat and direct sector users share one ARM9 driver instance. Only
   nrioTool's explicit cart: mount uses it, not a launcher's DLDI slot. */
static DISC_INTERFACE guarded;

static bool can_access(void)
{
    return opened && nrio_slot1_allowed();
}

static bool guarded_startup(void)
{
    return can_access() && DLDI_Startup();
}

static bool guarded_inserted(void)
{
    return can_access() && DLDI_IsInserted();
}

static bool direct_read(sec_t sector, sec_t count, void *data)
{
    if (!can_access() || !DLDI_ReadSectors(sector,count,data)) return false;
    if (sector==0 && count && writable && !mounted)
        nrio_pair_detect(&mirrors,data,nrio_sector_capacity);
    return true;
}

static bool direct_write(sec_t sector, sec_t count, const void *data)
{
    return can_access() && writable && DLDI_WriteSectors(sector, count, data);
}

static bool guarded_read(sec_t sector,sec_t count,void *data)
{
    return nrio_menu_read(&menu,sector,count,data,direct_read);
}

bool nrio_menu_begin(void)
{
    if (!can_access() || !mounted || !writable || !mirrors.length || menu.failed || menu.active) return false;
    menu.active=true;
    return true;
}

bool nrio_menu_end(void)
{
    menu.active=false;
    return nrio_menu_flush(&menu,&mirrors,direct_read,direct_write);
}

static bool guarded_write(sec_t sector, sec_t count, const void *data)
{
    if (!mounted) return direct_write(sector,count,data);
    if (!can_access() || !writable) return false;
    if (nrio_menu_write(&menu,&mirrors,sector,count,data,direct_read,direct_write)) return true;
    // Do not let a later flush publish a partially written staging file.
    if (menu.active) menu.failed=true;
    return false;
}

static bool guarded_clear(void)
{
    return can_access() && DLDI_ClearStatus();
}

static bool guarded_shutdown(void)
{
    /* The linked driver's shutdown only invalidates state, even on eject. */
    return !opened || DLDI_Shutdown();
}

static bool open_driver(bool allow_writes)
{
    if (opened || nrio_cart_probe_is_foreign() || !nrio_slot1_allowed()) return false;
    sysSetCardOwner(BUS_OWNER_ARM9);
    guarded = (DISC_INTERFACE){
        .ioType = 0x4f49524e, // NRIO
        .features = FEATURE_SLOT_NDS | FEATURE_MEDIUM_CANREAD |
                    (allow_writes ? FEATURE_MEDIUM_CANWRITE : 0),
        .startup = guarded_startup,
        .isInserted = guarded_inserted,
        .readSectors = guarded_read,
        .writeSectors = guarded_write,
        .clearStatus = guarded_clear,
        .shutdown = guarded_shutdown,
    };
    mirrors=(struct nrio_fat_pair){0};
    menu=(struct nrio_menu_fat){0};
    writable = allow_writes;
    opened = true;
    return true;
}

static bool mount_cart(bool allow_writes)
{
    if (!open_driver(allow_writes)) return false;
    mounted = fatMountSimple("cart", &guarded);
    if (!mounted) nrioTool_unmount_setup_cart();
    return mounted;
}

const DISC_INTERFACE *nrioTool_open_cart_sectors(bool allow_writes)
{
    if (!open_driver(allow_writes)) return NULL;
    if (guarded_startup()) return &guarded;
    nrioTool_unmount_setup_cart();
    return NULL;
}

const DISC_INTERFACE *nrioTool_mounted_cart_sectors(void)
{
    return mounted ? &guarded : NULL;
}

void nrioTool_close_cart_sectors(void)
{
    if (opened && !mounted) nrioTool_unmount_setup_cart();
}

bool nrioTool_mount_setup_cart(void) { return mount_cart(true); }
bool nrioTool_mount_report_cart(void) { return mount_cart(false); }

void nrioTool_unmount_setup_cart(void)
{
    if (!opened) return;
    if (mounted) fatUnmount("cart:");
    guarded_shutdown();
    mounted = false;
    writable = false;
    opened = false;
}

bool nrioTool_lookup_cart_sector(uint32_t sector, uint32_t *address)
{
    return can_access() && mounted && !writable && nrio_lookup_mapped_sector(sector, address);
}
