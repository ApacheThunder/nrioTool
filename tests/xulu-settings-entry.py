"""Replay the actual ARM9 settings entry, including C++ first-use initialization."""
from pathlib import Path
import struct
import subprocess
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3
from unicorn.arm_const import UC_ARM_REG_SP, UC_ARM_REG_PC, UC_ARM_REG_LR

symbols = subprocess.check_output(["arm-none-eabi-nm", "arm9/nrioTool.elf"], text=True)
sym = {f[2]: int(f[0], 16) for line in symbols.splitlines() if len(f := line.split()) == 3}
names = {v: k for k, v in sym.items()}
image = Path("nrioTool.nds").read_bytes()
offset, _, base, length = struct.unpack_from("<4I", image, 32)
cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
cpu.mem_map(0x02000000, 0x1000000)
cpu.mem_write(base, image[offset:offset+length])
start = sym["__bss_start__"]
cpu.mem_write(start, bytes(sym["__bss_end__"]-start))
STOP = 0x02ff0000
cpu.mem_write(STOP+4, struct.pack("<I", 2))  # ENOENT
stubs = dict(SelectBotConsole=0, consoleClear=0, puts=0, printf=0,
             nrioTool_check_cart_filesystem=0, nrioTool_mount_setup_cart=1,
             nrioTool_unmount_setup_cart=0, nrio_slot1_allowed=1,
             swiWaitForVBlank=0, keysDown=2, scanKeys=0, fopen=0, __errno=STOP+4)
events = []
rows = []
keys = []

def string(ptr):
    return bytes(cpu.mem_read(ptr, 64)).split(b"\0", 1)[0]

def hook(u, pc, size, data):
    name = names.get(pc)
    assert name not in ("abort", "_exit", "__cxa_throw"), (name, events)
    if name not in stubs:
        return
    events.append(name)
    result = stubs[name]
    if name == "_ZN8filemenu13reviewRestoreERNS_11RestorePlanE":
        # ARM9 RestorePlan ends with two flags after IDs, pointer and path.
        p = u.reg_read(UC_ARM_REG_R0)
        state = "finish" if events.count(name)>1 else review_mode
        u.mem_write(p,bytes(68)+bytes([state=="resume",state=="finish"]))
    elif name == "_ZnwjRKSt9nothrow_t":
        result=0x02a00000+events.count(name)*0x10000
    elif name == "_ZN8b7review6Review4scanEPFbvE":
        start=u.reg_read(UC_ARM_REG_R0)
        u.mem_write(STOP+256,review_path+b"\0")
        u.mem_write(start,struct.pack("<4I",STOP+256,64,0,review_state))
        u.mem_write(start+512*32,struct.pack("<II",1,2))
    elif name == "open":
        assert "nrioTool_unmount_setup_cart" in events
        assert string(u.reg_read(UC_ARM_REG_R0)) == b"sd:/QA%03d.TXT" % (events.count("open")-1)
        assert u.reg_read(UC_ARM_REG_R1) == 0xa01  # newlib WRONLY | CREAT | EXCL
        if mode=="exists" and events.count("open")==1:
            u.mem_write(STOP+4,struct.pack("<I",17))
            result=0xffffffff
    elif name == "write":
        result=u.reg_read(UC_ARM_REG_R2)
        data=bytes(u.mem_read(u.reg_read(UC_ARM_REG_R1), result))
        assert data.startswith(b"N-Card checks") and b"Stock restore review" in data
        if mode=="short":
            result-=1
    elif name == "nrio_file_matches" and "write" in events:
        assert mode!="short"
        size=u.reg_read(UC_ARM_REG_R1)
        report=bytes(u.mem_read(sym["_ZZ13RunCartChecksvE6report"], size))
        assert zlib.crc32(report)==u.reg_read(UC_ARM_REG_R2)
    elif name == "fopen":
        assert string(u.reg_read(UC_ARM_REG_R1)) == b"rb"
    elif name == "printf" and "nrio_asset_expand" not in stubs:
        if string(u.reg_read(UC_ARM_REG_R2)) == b"Auto XMenu":
            rows.append(string(u.reg_read(UC_ARM_REG_R3)))
    elif name == "keysHeld" and "held" in globals():
        result = held.pop(0)
    elif name == "keysDown":
        result = keys.pop(0)
    u.reg_write(UC_ARM_REG_R0, result)
    u.reg_write(UC_ARM_REG_PC, u.reg_read(UC_ARM_REG_LR))

cpu.hook_add(UC_HOOK_CODE, hook)
for presses, expected in [([1, 2], [b"On", b"Off"]), ([2], [b"On"])]:
    events.clear()
    rows.clear()
    keys[:] = presses
    cpu.reg_write(UC_ARM_REG_SP, STOP-512)
    cpu.reg_write(UC_ARM_REG_LR, STOP | 1)
    cpu.emu_start(sym["_Z15RunXuluSettingsv"] | 1, STOP, count=50000)
    assert cpu.reg_read(UC_ARM_REG_PC) == STOP and not keys
    assert events.count("fopen") == 2 and events[-1] == "nrioTool_unmount_setup_cart"
    assert rows == expected, rows
print("PASS linked ARM9 settings entry, toggle, cancel, unmount and reopen")

# Exercise the linked read-only entry independently of the filesystem fixture.
assert "bank_restore" not in sym
stubs.update(nrioTool_mount_report_cart=1, nrio_snapshot=1, opendir=0, keysDownRepeat=0, iprintf=0)
for presses, mounted, captures in [([2048, 2], 1, 0), ([2], 1, 0), ([1, 2], 0, 0), ([1, 2], 1, 1)]:
    stubs["nrioTool_mount_report_cart"] = mounted
    events.clear()
    keys[:] = presses
    cpu.reg_write(UC_ARM_REG_SP, STOP-512)
    cpu.reg_write(UC_ARM_REG_LR, STOP | 1)
    cpu.emu_start(sym["nrio_snapshot_menu"] | 1, STOP, count=50000)
    assert cpu.reg_read(UC_ARM_REG_PC) == STOP and not keys
    assert "nrioTool_mount_setup_cart" not in events
    assert events.count("nrioTool_mount_report_cart") == int(presses[0] == 1)
    assert events.count("nrio_snapshot") == events.count("nrioTool_unmount_setup_cart") == captures
print("PASS linked snapshot menu cancel, mount failure, read-only capture entry and unmount")

# Host tests supply one common mount macro. Check the separate ARM9
# translation units too, since the menu and nrioTool mount different drives.
for obj in ("save-snapshot", "snapshot-bank-patch", "snapshot-banked"):
    data = Path("arm9/build/" + obj + ".o").read_bytes()
    suffix = b"savetype.sdb" if obj == "snapshot-banked" else b"system.sdb"
    assert b"cart:/dsystem/" + suffix in data, obj
    assert b"fat:/dsystem/" + suffix not in data, obj
print("PASS snapshot ARM9 mount paths")

# Replay both successful and failed status checks. No settings or installation calls.
stubs.update(nrio_asset_expand=1, nrio_file_matches=1, _ZN8filemenu4xuluEPKcj=1,
             _ZN8filemenu7presentEPKc=0, _ZN10XuluConfig4loadEv=1)
for bundle, mounted in ((0,1),(1,0),(1,1)):
    stubs["nrio_asset_expand"] = bundle
    stubs["nrioTool_mount_report_cart"] = mounted
    events.clear()
    keys[:] = [2]
    cpu.reg_write(UC_ARM_REG_SP, STOP-512)
    cpu.reg_write(UC_ARM_REG_LR, STOP | 1)
    cpu.emu_start(sym["_Z10XuluStatusv"] | 1, STOP, count=50000)
    assert cpu.reg_read(UC_ARM_REG_PC) == STOP and not keys
    assert "nrioTool_mount_setup_cart" not in events
    assert events.count("nrioTool_mount_report_cart") == bundle
    assert events.count("nrioTool_unmount_setup_cart") == bundle*mounted
print("PASS linked status menu, bundle failure, mount failure and read-only close")

# The registered/blocked path must never ask for a writable mount.
stubs.update(bank_inspect=STOP+4, bank_job_free=0)
for mounted in (0, 1):
    stubs["nrioTool_mount_report_cart"] = mounted
    events.clear()
    keys[:] = [2]
    cpu.reg_write(UC_ARM_REG_SP, STOP-512)
    cpu.reg_write(UC_ARM_REG_LR, STOP | 1)
    cpu.emu_start(sym["nrio_bank_menu"] | 1, STOP, count=50000)
    assert cpu.reg_read(UC_ARM_REG_PC) == STOP and not keys
    assert events.count("nrioTool_mount_report_cart") == 1
    assert events.count("bank_inspect") == events.count("nrioTool_unmount_setup_cart") == mounted
    assert "nrioTool_mount_setup_cart" not in events
    assert events.count("bank_job_free")==1
print("PASS linked 4 Mbit bank check, read-only mount, failure and close")

# Run the linked stock restore controls. The filesystem swap is separately
# fault-tested with real files in file-menu.cpp.
review = "_ZN8filemenu13reviewRestoreERNS_11RestorePlanE"
restore = "_ZN8filemenu12restoreStockERKNS_11RestorePlanE"
stubs.update({review:0, restore:0, "keysHeld":0, "unlink":0})
for review_mode,button in [(m,b) for m in ("replace","resume","finish") for b in (2,3,1)]:
    events.clear()
    held = [1, 1, 0]
    keys[:] = [button, 2] if button == 1 else [button]
    cpu.reg_write(UC_ARM_REG_SP, STOP-512)
    cpu.reg_write(UC_ARM_REG_LR, STOP | 1)
    cpu.emu_start(sym["_Z16RestoreStockMenuv"] | 1, STOP, count=50000)
    assert cpu.reg_read(UC_ARM_REG_PC) == STOP and not keys and not held
    assert events.count("nrioTool_mount_report_cart")==1
    assert events.count(review)==1+int(button==1)
    assert events.count("nrioTool_mount_setup_cart")== (2 if button==1 else 0)
    assert events.count(restore)==events.count("unlink")==int(button==1)
    assert events.count("nrioTool_unmount_setup_cart")== (3 if button==1 else 1)
review_mode="replace"
print("PASS restore, resume and finish controls, held A, cancel, A+B, confirmation and remount")

# One read-only session. Keep the real report formatter and CRC implementation.
import zlib
stubs.update(open=3, write=0, close=0, nrio_asset_info=0)
for mounted, mode in [(0,"none"), (1,"ok"), (1,"short"), (1,"exists")]:
    events.clear()
    keys[:] = [2]
    stubs["nrioTool_mount_report_cart"] = mounted
    cpu.mem_write(sym["nrio_reads"], bytes(range(20)))
    cpu.mem_write(sym["nrio_browser_ecc"], b"\0")
    cpu.reg_write(UC_ARM_REG_SP, STOP-512)
    cpu.reg_write(UC_ARM_REG_LR, STOP|1)
    cpu.emu_start(sym["_Z13RunCartChecksv"]|1, STOP, count=500000)
    assert cpu.reg_read(UC_ARM_REG_PC)==STOP and not keys, events
    assert cpu.mem_read(sym["nrio_reads"],20)==bytes(range(20))
    assert cpu.mem_read(sym["nrio_browser_ecc"],1)==b"\0"
    assert events.count("nrioTool_mount_report_cart")==1
    assert events.count("nrioTool_unmount_setup_cart")==events.count("bank_inspect")==mounted
    assert events.count(review)==events.count("bank_job_free")==mounted
    assert events.count("open")==mounted+int(mode=="exists")
    assert events.count("write")==events.count("close")==mounted
    assert all(x not in events for x in ("nrioTool_mount_setup_cart",restore,"unlink"))
print("PASS batch report, read-only mount, existing report, short write and stats isolation")

# Exercise the compiled controls separately from the real FAT fixture.
scan="_ZN8b7review6Review4scanEPFbvE"
park="_ZN8b7review6Review4parkERKNS_5EntryE"
idle="_ZN8filemenu8saveIdleEv"
stubs.update({scan:1,park:1,"_ZnwjRKSt9nothrow_t":0,"_ZdlPvj":0,"free":0,
              "_ZL6b7Pollv":1,"nrioTool_mount_report_cart":1,"nrioTool_mount_setup_cart":1})
for review_path in (b"cart:/DSYSTEM/12345678.B74",b"sd:/_xulub7/12345678.B74"):
    card=review_path.startswith(b"cart:")
    for review_state,presses,allow in [(0,[1024,2],1),(4,[1024,2],1),(6,[2],1),
            (6,[1024,2,2],1),(6,[1024,3,2],1),(6,[1024,1,2],0),(6,[1024,1,2],1)]:
        events.clear()
        stubs[idle]=allow
        keys[:]=presses
        held=[1024,0,1,0,0,0,0]
        cpu.reg_write(UC_ARM_REG_SP,STOP-512)
        cpu.reg_write(UC_ARM_REG_LR,STOP|1)
        cpu.emu_start(sym["_Z8ReviewB7v"]|1,STOP,count=500000)
        confirmed=1 in presses
        assert cpu.reg_read(UC_ARM_REG_PC)==STOP and not keys,events
        assert events.count(scan)==events.count('nrioTool_unmount_setup_cart')==1+confirmed
        assert events.count('nrioTool_mount_setup_cart')==int(card and confirmed)
        assert events.count(park)==int(confirmed and (allow or not card))
        assert "unlink" not in events
print("PASS B7 preview, held buttons, cancellation, cart save guard and SD-only rename routing")
