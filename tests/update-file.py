#!/usr/bin/env python3
"""Check the builder. Pass a stock 1.45 update.nds to replay its ARM9 decoder."""
import argparse
import ctypes as c
import hashlib
import os
from pathlib import Path
import struct
import subprocess
import tempfile

SOURCE = Path(__file__).resolve().parents[1] / "arm9/source/udisk"
SECTOR = 512
RECORD = 515
ALLOCATION = 0x20000
PACKED_ALLOCATION = ALLOCATION // SECTOR * RECORD


def check_stock(updater, pack):
    from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
    from unicorn.arm_const import (
        UC_ARM_REG_LR, UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_SP,
        UC_ARM_REG_PC,
    )

    rom = updater.read_bytes()
    assert hashlib.sha256(rom).hexdigest() == (
        "3391af866e42057576c2c9841cf748242612fde77bd3853fceaecaaea482ca11"
    ), "expected the archived stock uDisk 1.45 BIOS updater"
    stock = rom[0x24200:0xE5400]
    raw = b"".join(stock[i:i + SECTOR] for i in range(0, len(stock), RECORD))
    generated = pack(raw)
    assert generated == stock
    print(f"Stock payload reproduced byte for byte ({len(stock)} bytes)")

    def decode(payload):
        assert len(payload) % RECORD == 0
        cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
        cpu.mem_map(0x02000000, 0x400000)
        offset, _, base, size = struct.unpack_from("<4I", rom, 0x20)
        assert base == 0x02000000
        cpu.mem_write(base, rom[offset:offset + size])
        descriptor, destination = 0x02100000, 0x02101000
        scratch, stop = 0x02200000, 0x023FF000
        cpu.mem_write(descriptor + 0x88, struct.pack("<I", len(payload)))
        cpu.mem_write(destination, b"\xff" * len(payload))

        def host_io(uc, address, _size, _data):
            if address == 0x02005B78:  # malloc
                assert uc.reg_read(UC_ARM_REG_R0) == RECORD
                uc.reg_write(UC_ARM_REG_R0, scratch)
            elif address == 0x02003D24:  # Read the NitroFS entry into RAM.
                assert uc.reg_read(UC_ARM_REG_R1) == destination
                assert uc.reg_read(UC_ARM_REG_R2) >= len(payload)
                uc.mem_write(destination, payload)
            elif address == 0x02005210:  # free
                assert uc.reg_read(UC_ARM_REG_R0) == scratch
            else:
                return
            uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))

        cpu.hook_add(UC_HOOK_CODE, host_io, begin=0x02003D24, end=0x02005B78)
        cpu.reg_write(UC_ARM_REG_SP, 0x023FE000)
        cpu.reg_write(UC_ARM_REG_LR, stop)
        cpu.reg_write(UC_ARM_REG_R0, descriptor)
        cpu.reg_write(UC_ARM_REG_R1, destination)
        cpu.emu_start(0x02000460, stop, count=90_000_000)
        assert cpu.reg_read(UC_ARM_REG_PC) == stop
        length = len(payload) // RECORD * SECTOR
        return cpu.reg_read(UC_ARM_REG_R0), bytes(cpu.mem_read(destination, length))

    assert decode(generated) == (1, raw)
    # Force a non-erased final sector, then exercise an unaligned input with
    # erased padding. Both must unpack in the original ARM9 routine.
    full = bytes((i * 31) & 255 for i in range(ALLOCATION))
    assert decode(pack(full)) == (1, full)
    short = full[:8197]
    assert decode(pack(short)) == (1, short.ljust(ALLOCATION, b"\xff"))
    # The original builder used a dummy marker even for data sectors. Compare
    # both status and decoded bytes because the stock final record can mask an
    # earlier error in the returned status.
    old = b"".join(generated[i:i + SECTOR] + b"MKR"
                   for i in range(0, len(generated), RECORD))
    assert decode(old) != (1, raw)
    print("Stock ARM9 unpacker recovered the new payloads and failed the all-MKR control")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("stock_updater", type=Path, nargs="?")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        so = tmp / "update-file.so"
        subprocess.run([
            os.environ.get("CC", "cc"), "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
            "-shared", "-fPIC", str(SOURCE / "payload.c"), str(SOURCE / "update-file.c"),
            "-o", str(so),
        ], check=True)
        lib = c.CDLL(str(so))
        stdio = c.CDLL(None)
        stdio.fopen.argtypes = (c.c_char_p, c.c_char_p)
        stdio.fopen.restype = c.c_void_p
        stdio.fclose.argtypes = (c.c_void_p,)
        lib.udisk_build_update_file.argtypes = (c.c_void_p, c.c_void_p, c.c_size_t, c.c_void_p)
        lib.udisk_build_update_file.restype = c.c_bool
        lib.udisk_update_file_size.argtypes = (c.c_size_t,)
        lib.udisk_update_file_size.restype = c.c_size_t
        lib.udisk_unpack_payload.argtypes = (c.c_char_p, c.c_size_t, c.c_void_p, c.c_size_t)
        lib.udisk_unpack_payload.restype = c.c_bool

        def pack(raw, claimed_size=None, expected=True):
            source, destination = tmp / "in.bin", tmp / "out.bin"
            source.write_bytes(raw)
            streams = [stdio.fopen(os.fsencode(p), m) for p, m in
                       ((source, b"rb"), (destination, b"wb"))]
            assert all(streams)
            try:
                size = len(raw) if claimed_size is None else claimed_size
                assert lib.udisk_build_update_file(*streams, size, None) == expected
            finally:
                for stream in streams:
                    assert stdio.fclose(stream) == 0
            return destination.read_bytes()

        for size in (1, 511, 512, 513, ALLOCATION, ALLOCATION + 1):
            raw = bytes(i % 251 for i in range(size))
            packed = pack(raw)
            decoded_size = (size + ALLOCATION - 1) // ALLOCATION * ALLOCATION
            decoded = c.create_string_buffer(decoded_size)
            assert len(packed) == lib.udisk_update_file_size(size)
            assert lib.udisk_unpack_payload(packed, len(packed), decoded, decoded_size)
            assert decoded.raw == raw.ljust(decoded_size, b"\xff")
            assert (packed[-3:] == b"\xff\xff\0") == (size != ALLOCATION)
        assert pack(b"", expected=False) == b""
        assert pack(b"123", 4, expected=False) == b""
        assert pack(b"123", 2, expected=False) != b""
        max_raw = (0x200000 // PACKED_ALLOCATION) * ALLOCATION
        assert lib.udisk_update_file_size(max_raw) == (max_raw // ALLOCATION) * PACKED_ALLOCATION
        assert not lib.udisk_update_file_size(max_raw + 1)
        print("Boundary padding, terminal tags, round trips and input-size errors passed")
        if args.stock_updater:
            check_stock(args.stock_updater, pack)


if __name__ == "__main__":
    main()
