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
STOP = 0x02e00000  # Scratch and return target must stay outside DTCM.
cpu.mem_write(STOP+4, struct.pack("<I", 2))  # ENOENT
stubs = dict(SelectBotConsole=0, consoleClear=0, puts=0, printf=0,
             nrioTool_check_cart_filesystem=0, nrioTool_mount_setup_cart=1,
             nrioTool_unmount_setup_cart=0, nrio_slot1_allowed=1,
             swiWaitForVBlank=0, keysDown=2, scanKeys=0, fopen=0, __errno=STOP+4)
events = []
pages = []
rows = []
keys = []

def string(ptr):
    return bytes(cpu.mem_read(ptr, 256)).split(b"\0", 1)[0]

def hook(u, pc, size, data):
    global library_data
    name = names.get(pc)
    assert name not in ("abort", "_exit", "__cxa_throw"), (name, events)
    if name not in stubs:
        return
    events.append(name)
    result = stubs[name]
    if name=="nrio_snapshot_sram":
        u.mem_write(u.reg_read(UC_ARM_REG_R0),b"sd:/SNAP007\0")
    if name=="nrio_folder_copy":
        assert string(u.reg_read(UC_ARM_REG_R0))==b"legacy:/SAV"
        assert string(u.reg_read(UC_ARM_REG_R1))==b"sd:/SNAP007/SAV"
        u.mem_write(u.reg_read(UC_ARM_REG_R2),struct.pack("<QIII",524288,2,2,0))
    if name=="nrio_asset_expand" and "status_bundle" in globals():
        u.mem_write(u.reg_read(UC_ARM_REG_R1), struct.pack("<4I",0,0,*status_bundle))
    elif name=="nrio_file_identify" and "status_cart" in globals():
        assert string(u.reg_read(UC_ARM_REG_R0)) == b"cart:/xmenu.dat"
        u.mem_write(u.reg_read(UC_ARM_REG_R2), struct.pack("<2I",*status_cart))
    elif name=="_ZN8filemenu7presentEPKc" and "status_cart" in globals():
        result = int(string(u.reg_read(UC_ARM_REG_R0)) == b"cart:/xmenu.dat")
    elif name=="nrio_asset_expand" and "installer_case" in globals():
        u.mem_write(u.reg_read(UC_ARM_REG_R1),struct.pack("<4I",0,0,967680,0xc8806839))
    elif name == "OperationPage":
        title,body,prompt=(string(u.reg_read(reg)) for reg in (UC_ARM_REG_R1,UC_ARM_REG_R2,UC_ARM_REG_R3))
        pages.append((title,body,prompt))
        if title==b"XuluMenu settings" and b"!Auto XMenu" in body:
            rows.append(body.split(b"!Auto XMenu    ")[1].split(b"\n")[0])
    elif name == "_ZN8filemenu13reviewRestoreERNS_11RestorePlanE":
        # ARM9 RestorePlan ends with two flags after IDs, pointer and path.
        p = u.reg_read(UC_ARM_REG_R0)
        state = "finish" if events.count(name)>1 else review_mode
        u.mem_write(STOP+512,b"cart:/DSYSTEM/XMENU.BAK\0")
        u.mem_write(p,struct.pack("<5I48sBB",1310720,0xd766d235,967680,0xc8806839,STOP+512,
                                 b"sd:/nrioFiles/C8806839.XUL",state=="resume",state=="finish"))
    elif name == "_ZnwjRKSt9nothrow_t":
        result=0x02a00000+events.count(name)*0x10000
    elif name == "_ZN8b7review6Review4scanEPFbvE":
        start=u.reg_read(UC_ARM_REG_R0)
        u.mem_write(STOP+256,review_path+b"\0")
        u.mem_write(start,struct.pack("<4I",STOP+256,64,0,review_state))
        u.mem_write(start+512*32,struct.pack("<II",1,2))
    elif name == "_ZN8b7review9walkFilesIN7library6ReportEEEbRT_bj" and mode=="library-ecc":
        u.mem_write(sym["nrio_reads"]+16,struct.pack("<I",1))
    elif name == "open":
        assert "nrioTool_unmount_setup_cart" in events
        if mode.startswith("library") and events.count("open")>1:
            ext = b"ERR" if mode in ("library-error","library-ecc") else b"CSV"
            assert string(u.reg_read(UC_ARM_REG_R0)) == b"sd:/LIB%03d.%s" % (events.count("open")-2,ext), (mode,string(u.reg_read(UC_ARM_REG_R0)),events[-10:])
            assert events.count("nrioTool_unmount_setup_cart")==2
            if mode=="library-existing" and events.count("open")==2:
                u.mem_write(STOP+4,struct.pack("<I",17))
                result=0xffffffff
        else:
            assert string(u.reg_read(UC_ARM_REG_R0)) == b"sd:/QA%03d.TXT" % (events.count("open")-1)
        assert u.reg_read(UC_ARM_REG_R1) == 0xa01  # newlib WRONLY | CREAT | EXCL
        if mode=="exists" and events.count("open")==1:
            u.mem_write(STOP+4,struct.pack("<I",17))
            result=0xffffffff
    elif name == "write":
        result=u.reg_read(UC_ARM_REG_R2)
        data=bytes(u.mem_read(u.reg_read(UC_ARM_REG_R1), result))
        if mode.startswith("library") and events.count("write")==2:
            library_data=data
            assert data.startswith(b"code,revision,unit,header_crc,cart_first,marker_4mb,arm9i,arm7i,ntr,db_conflict,marker_problem\n"),data
            assert (b"# Incomplete" in data)==(mode in ("library-error","library-ecc")),data
            if mode=="library-short": result-=1
        else:
            assert data.startswith(b"N-Card checks") and b"Stock restore review" in data
        if mode=="short":
            result-=1
    elif name == "nrio_file_matches" and "write" in events:
        assert mode!="short"
        size=u.reg_read(UC_ARM_REG_R1)
        if mode.startswith("library") and events.count("write")==2:
            assert mode!="library-short"
            report=library_data
        else:
            report=bytes(u.mem_read(sym["_ZZ13RunCartChecksvE6report"], size))
        assert zlib.crc32(report)==u.reg_read(UC_ARM_REG_R2)
    elif name == "fopen":
        if "nrio_folder_copy" in events:
            assert string(u.reg_read(UC_ARM_REG_R0))==b"sd:/SNAP007/LEGACY.TXT"
            assert string(u.reg_read(UC_ARM_REG_R1))==b"w"
        else:
            assert string(u.reg_read(UC_ARM_REG_R1)) == b"rb"
    elif name == "printf" and "nrio_snapshot" not in stubs and "nrio_asset_expand" not in stubs:
        if string(u.reg_read(UC_ARM_REG_R2)) == b"Auto XMenu":
            rows.append(string(u.reg_read(UC_ARM_REG_R3)))
    elif name == "keysHeld" and "held" in globals():
        result = held.pop(0)
    elif name == "keysDown":
        result = keys.pop(0)
    u.reg_write(UC_ARM_REG_R0, result)
    u.reg_write(UC_ARM_REG_PC, u.reg_read(UC_ARM_REG_LR))

cpu.hook_add(UC_HOOK_CODE, hook)
stubs.update(OperationPage=0,WorkspaceEnd=0,TopDebugOverlayBegin=0,TopDebugOverlayEnd=0)
for presses, expected in [([1, 2], [b"On", b"Off"]), ([2], [b"On"])]:
    events.clear()
    rows.clear()
    keys[:] = presses
    cpu.reg_write(UC_ARM_REG_SP, STOP-512)
    cpu.reg_write(UC_ARM_REG_LR, STOP | 1)
    cpu.emu_start(sym["_Z15RunXuluSettingsv"] | 1, STOP, count=50000)
    assert cpu.reg_read(UC_ARM_REG_PC) == STOP and not keys
    assert events.count("fopen") == 2 and events.count("nrioTool_unmount_setup_cart")==1 and events[-1]=="TopDebugOverlayEnd"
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

cpu.mem_write(STOP+128,b"Snapshot\0")
stubs.update(nrio_snapshot_sram=1,nrioTool_check_cart_filesystem=2,
             nrio_legacy_mount=STOP+128,nrio_legacy_unmount=0,nrio_legacy_used_one_fat=1,
             nrio_folder_copy=0)
for entry, presses, captures in [
    ("nrio_raw_sram_menu", [2], 0),
    ("nrio_raw_sram_menu", [1,2], 1),
    ("nrio_snapshot_menu", [1,2], 1),
]:
    events.clear()
    keys[:] = presses
    cpu.reg_write(UC_ARM_REG_SP, STOP-512)
    cpu.reg_write(UC_ARM_REG_LR, STOP | 1)
    cpu.emu_start(sym[entry] | 1, STOP, count=50000)
    assert cpu.reg_read(UC_ARM_REG_PC) == STOP and not keys
    assert events.count("nrio_snapshot_sram") == captures
    assert events.count("nrio_folder_copy")==events.count("nrio_legacy_unmount")==int(entry=="nrio_snapshot_menu")
    assert events.count("nrioTool_check_cart_filesystem") == int(entry == "nrio_snapshot_menu")
    assert not set(events).intersection(("nrioTool_mount_setup_cart", "nrioTool_mount_report_cart", "nrio_snapshot"))
stubs["nrioTool_check_cart_filesystem"] = 0
print("PASS direct SRAM, cancel and missing map fallback without a cart mount")

# Host tests supply one common mount macro. Check the separate ARM9
# translation units too, since the menu and nrioTool mount different drives.
for obj in ("save-snapshot", "snapshot-bank-patch", "snapshot-banked"):
    data = Path("arm9/build/" + obj + ".o").read_bytes()
    suffix = b"savetype.sdb" if obj == "snapshot-banked" else b"system.sdb"
    assert b"cart:/dsystem/" + suffix in data, obj
    assert b"fat:/dsystem/" + suffix not in data, obj
print("PASS snapshot ARM9 mount paths")

stubs.update(OperationPage=0,WorkspaceEnd=0,TopDebugOverlayBegin=0,TopDebugOverlayEnd=0)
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

# Use the linked ARM9 comparison and page formatting, with only file IDs mocked.
stubs["nrio_file_identify"] = 1
recent = [(967680,0xc8806839), (968704,0xa71b9d02), (970240,0xe1b99490)]
labels = [b"3d606f6", b"HB-save", b"DB+288"]
recent.extend([(1030144,0x2b4d5072), (1030656,0x10e157e2), (1030656,0xeba435a5)])
labels.extend([b"Auto XOV", b"Shared XOV", b"Packed map"])
for i,status_bundle in enumerate(recent):
    for j,status_cart in enumerate(recent + [(970240,0xe1b99491)]):
        pages.clear()
        events.clear()
        keys[:] = [2]
        cpu.reg_write(UC_ARM_REG_SP, STOP-512)
        cpu.reg_write(UC_ARM_REG_LR, STOP | 1)
        cpu.emu_start(sym["_Z10XuluStatusv"] | 1, STOP, count=50000)
        assert cpu.reg_read(UC_ARM_REG_PC) == STOP and not keys
        assert "nrioTool_mount_setup_cart" not in events
        top = next(body for title,body,_ in pages if title == b"Menu versions and CRC32")
        assert b"Bundle\t%s  %08X" % (labels[i],status_bundle[1]) in top, top
        assert b"Cart\t%s  %08X" % ((labels+[b"unknown"])[j],status_cart[1]) in top, top
        expected = (b"Different build, order unknown" if j==len(recent) else b"Matches bundle" if i==j
                    else b"Update available" if i>j else b"Cart newer than bundle")
        assert pages[-1][1].startswith(expected), pages[-1]
del status_cart, status_bundle, stubs["nrio_file_identify"]
print("PASS linked status labels, checksums, upgrade direction and unknown CRC")

# A scan with no validated blank plan must stay read-only.
assert {"bank_install", "bank_qualify_empty", "bank_verify_install"} <= sym.keys()
assert {"bank_move_plan", "bank_move_install", "bank_move_verify"} <= sym.keys()
stubs.update(bank_install=STOP+4, bank_backup=0, bank_move_plan=STOP+4, bank_move_backup=0, bank_move_install=STOP+4, free=0)
stubs.update(bank_inspect=STOP+4, bank_job_free=0)
for mounted,eligible in ((0,False),(1,True),(1,False)):
    stubs["nrioTool_mount_report_cart"] = mounted
    stubs["bank_inspect"] = 0 if eligible else STOP+4
    events.clear()
    keys[:] = [1024, 1] if eligible else [2]
    cpu.reg_write(UC_ARM_REG_SP, STOP-512)
    cpu.reg_write(UC_ARM_REG_LR, STOP | 1)
    cpu.emu_start(sym["nrio_bank_menu"] | 1, STOP, count=50000)
    assert cpu.reg_read(UC_ARM_REG_PC) == STOP and not keys
    assert events.count("nrioTool_mount_report_cart") == 1
    assert events.count("bank_inspect") == events.count("nrioTool_unmount_setup_cart") == mounted
    assert "nrioTool_mount_setup_cart" not in events
    assert events.count("bank_job_free")==1
    assert not {"bank_install","bank_backup","bank_move_plan","bank_move_backup","bank_move_install"} & set(events)
print("PASS linked 4 Mbit bank check, unconfirmed blank plan and registered read-only, failure and close")

# Run the linked stock restore controls. The filesystem swap is separately
# fault-tested with real files in file-menu.cpp.
review = "_ZN8filemenu13reviewRestoreERNS_11RestorePlanE"
restore = "_ZN8filemenu12restoreStockERKNS_11RestorePlanE"
stubs.update({review:0, restore:0, "keysHeld":0, "unlink":0})
for review_mode,button in [(m,b) for m in ("replace","resume","finish") for b in (2,3,1)]:
    events.clear()
    pages.clear()
    held = [1, 1, 0]
    keys[:] = [button, 2] if button == 1 else [button]
    cpu.reg_write(UC_ARM_REG_SP, STOP-512)
    cpu.reg_write(UC_ARM_REG_LR, STOP | 1)
    cpu.emu_start(sym["_Z16RestoreStockMenuv"] | 1, STOP, count=50000)
    assert cpu.reg_read(UC_ARM_REG_PC) == STOP and not keys and not held
    assert events.count("nrioTool_mount_report_cart")==1
    assert events.count(review)==1+int(button==1)
    assert any(b"cart:/DSYSTEM/XMENU.BAK" in body for _,body,_ in pages),pages
    expected={"finish":b"A   Finish","resume":b"A   Resume","replace":b"A   Restore"}
    assert any(prompt==expected[review_mode] for _,_,prompt in pages),pages
    assert events.count("TopDebugOverlayBegin")==events.count("TopDebugOverlayEnd")==1
    assert events.count("WorkspaceEnd")==1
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
    pages.clear()
    keys[:] = [16,32,2] if mounted else [2]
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
    if mounted:
        assert [title for title,_,_ in pages[-6:]]==[b"Menu and startup    1 / 2",b"Saves and backups",
            b"4 Mbit banks    2 / 2",b"Read statistics",b"Menu and startup    1 / 2",b"Saves and backups"]
        assert pages[-2][2] == (b"SD report not verified" if mode=="short" else
                                b"sd:/QA001.TXT" if mode=="exists" else b"sd:/QA000.TXT")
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
walk="_ZN8b7review9walkFilesIN7library6ReportEEEbRT_bj"
load_db="_ZN7library6Report12loadDatabaseEv"
stubs[load_db]=1
for mode in ("library", "library-short", "library-existing", "library-cancel","library-error","library-ecc"):
    events.clear()
    pages.clear()
    stubs[walk]=int(mode!="library-error")
    keys[:]=[1024]+([] if mode in ("library-error","library-ecc") else [2 if mode=="library-cancel" else 0])+[2,2]
    cpu.reg_write(UC_ARM_REG_SP,STOP-512)
    cpu.reg_write(UC_ARM_REG_LR,STOP|1)
    cpu.emu_start(sym["_Z13RunCartChecksv"]|1,STOP,count=500000)
    assert cpu.reg_read(UC_ARM_REG_PC)==STOP and not keys
    assert events.count("nrioTool_mount_report_cart")==events.count("nrioTool_unmount_setup_cart")==2
    assert not events.count("nrioTool_mount_setup_cart") and "unlink" not in events
    assert events.count("write")==events.count("close")==1+(mode!="library-cancel")
    expected={"library":b"LIB000.CSV", "library-existing":b"LIB001.CSV",
              "library-short":b"not verified", "library-cancel":b"Cancelled with B",
              "library-error":b"LIB000.ERR","library-ecc":b"N-Card read failed"}
    assert any(expected[mode] in body for _,body,_ in pages),pages
del stubs[walk],stubs[load_db]
print("PASS linked X library export, cancel, SD collision and short write")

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

# Keep real rendering calls at the UI boundary. Never reach a live filesystem.
install="_ZN8filemenu7installE12nrio_file_idPb"
stubs[install]=STOP+1024
cpu.mem_write(STOP+1024,b"XuluMenu already installed.\0")
for installer_case,asset,mount,message in [
    ("bad bundle",0,1,b"Cannot read bundled menu.\nCopy nrioTool.nds to the SD\nroot again and relaunch."),
    ("no cart",1,0,b"Cannot open cart files.\nRun Check Cart. Do not format.\nNo menu changes."),
    ("repeat",1,1,b"XuluMenu already installed.")]:
    stubs.update(nrio_asset_expand=asset,nrioTool_mount_setup_cart=mount)
    events.clear()
    pages.clear()
    keys[:]=[2]
    cpu.reg_write(UC_ARM_REG_SP,STOP-512)
    cpu.reg_write(UC_ARM_REG_LR,STOP|1)
    cpu.emu_start(sym["_Z15InstallXuluMenuv"]|1,STOP,count=50000)
    assert cpu.reg_read(UC_ARM_REG_PC)==STOP and not keys
    assert events.count(install)==events.count("nrioTool_unmount_setup_cart")==asset*mount
    assert events.count("TopDebugOverlayBegin")==events.count("TopDebugOverlayEnd")==1
    assert events.count("WorkspaceEnd")==1
    assert pages[-1][1]==message and pages[-1][2]==b"A / B   Back",pages
    assert b"cart:/xmenu.dat" in pages[0][1]
print("PASS installer progress, repeat and failure screens and cleanup")

# Distinguish an absent modern map from an ordinary mount error.
stubs.update(nrioTool_check_cart_filesystem=2, nrio_asset_expand=1)
events.clear()
pages.clear()
keys[:]=[2]
cpu.reg_write(UC_ARM_REG_SP,STOP-512)
cpu.reg_write(UC_ARM_REG_LR,STOP|1)
cpu.emu_start(sym["_Z15InstallXuluMenuv"]|1,STOP,count=50000)
assert cpu.reg_read(UC_ARM_REG_PC)==STOP and not keys
assert install not in events and "nrioTool_mount_setup_cart" not in events
assert all(text in pages[-1][1] for text in (b"Check Cart",b"uDisk 1.45",b"XuluDisk",b"erases files and saves"))
print("PASS no-map XuluMenu guidance without mounting for writes")
