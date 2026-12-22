"""Read-only cross-check of a native NRIOREG1 region backup and its session."""
import argparse
import hashlib
from pathlib import Path
import re
import struct
import zlib


def progress(text, addresses):
    """Only complete, ordered log records can establish a reported success."""
    verified = 0
    active = None
    complete = False
    failed = cancelled = False
    for line in text.splitlines(keepends=True):
        if not line.endswith('\n'):
            break  # A torn final line cannot confirm a write or its verification.
        line = line.rstrip('\r\n')
        start = re.fullmatch(r'Checking and writing .+ 0x([0-9A-Fa-f]{8})\.', line)
        end = re.fullmatch(r'.+ 0x([0-9A-Fa-f]{8}) verified\.', line)
        if start:
            active_address = int(start[1], 16)
            if (active is not None or verified >= len(addresses) or
                    active_address != addresses[verified] or failed or cancelled):
                raise ValueError('Unexpected write order in session')
            active = active_address
        elif end:
            if active != int(end[1], 16) or failed or cancelled:
                raise ValueError('Verification does not match the active block')
            active = None
            verified += 1
        elif line == 'All rewritten blocks verified.':
            if complete or failed or cancelled or verified != len(addresses):
                raise ValueError('Final result contradicts block history')
            complete = True
        elif line == 'Cancelled before write.':
            if active is not None or verified:
                raise ValueError('Cancellation after a logged write')
            cancelled = True
        elif line.startswith(('NAND may be partly updated.', 'Final verification failed.',
                              'Stopped at stage ', 'Stage 6 verify,', 'No NAND changes made.')):
            if complete:
                raise ValueError('Conflicting final results')
            failed = True

    if complete:
        state = 'Session reports final verification passed.'
    elif cancelled:
        state = 'Session reports cancellation before writing.'
    elif active is not None:
        state = f'No verification recorded for block 0x{active:08X}.'
    elif verified:
        state = 'Final verification not confirmed.'
    else:
        state = 'No complete write record. Outcome unknown.'
    return [f'Blocks logged as verified   {verified}/{len(addresses)}', state]


def compare_udisk(blocks, previous, *, payload_only=False):
    """Check a complete managed, contiguous six-allocation pre-write image."""
    if not blocks:
        raise ValueError("Missing firmware backup")
    size = len(next(iter(blocks.values())))
    if size not in (0x20000, 0x40000):
        raise ValueError("Unsupported erase block size")
    payload = range(0x80000, 0x140000, size)
    expected_blocks = set(payload) if payload_only else {0x40000, *payload}
    if set(blocks) != expected_blocks or any(len(b) != size for b in blocks.values()):
        raise ValueError("Unexpected blocks for the selected backup type")
    if payload_only:
        proof = "Payload-only backup. No map evidence."
    else:
        # Only the first 128 KiB of the map block belongs to the stock route.
        table = blocks[0x40000][:0x20000]
        entries = struct.unpack_from('<49I', table)
        if entries != (*range(0x80000, 0x140000, 0x4000), 0xffffffff) or zlib.crc32(table) != 0xd9d5e30a:
            raise ValueError("Secondary map differs from the managed uDisk route")
        proof = "Secondary map verified   48 entries and terminator"
    image = b''.join(blocks[a] for a in payload)
    if not 512 <= len(previous) <= len(image):
        raise ValueError("Invalid previous firmware size")
    expected = previous.ljust(len(image), b'\xff')
    if image != expected:
        offset = next(i for i, (a, b) in enumerate(zip(image, expected)) if a != b)
        raise ValueError(f"Previous firmware mismatch at main address 0x{offset+0x80000:08X}")
    return [proof,
            f"Previous firmware matched   {len(previous)} bytes plus {len(image)-len(previous)} padding bytes",
            f"Previous file SHA-256   {hashlib.sha256(previous).hexdigest()}",
            f"Six-allocation CRC32   {zlib.crc32(image):08X}"]


def report(folder, previous=None, *, payload_only=False):
    text = (folder / "SESSION.TXT").read_text()
    data = (folder / "blocks.bin").read_bytes()
    magic, count = struct.unpack_from("<8sI", data)
    if magic != b"NRIOREG1" or not count:
        raise ValueError("Missing NRIOREG1 records")
    chip = re.search(r"NAND ID ([0-9A-Fa-f]{8})", text)
    if not chip:
        raise ValueError("Session lacks NAND ID")
    backups = re.findall(r"0x([0-9A-Fa-f]+) backed up, CRC ([0-9A-Fa-f]+)", text)
    if len(backups) != count:
        raise ValueError("Backup count differs from session")
    failure = re.search(r"(?:Stopped at stage 6, page |Stage 6 verify, page 0x)([0-9A-Fa-f]+)", text)
    page = int(failure[1], 16) if failure else None
    lines = [text.splitlines()[0], "NAND ID " + chip[1], "Pre-write backup"]
    offset = 12
    location = None
    addresses = []
    blocks = {}
    geometry = None
    for address, checksum in backups:
        sector, device, size, crc = struct.unpack_from("<4I", data, offset)
        offset += 16
        block = data[offset:offset+size]
        offset += size
        if (size not in (64*2112, 128*2112) or len(block) != size or
                device != int(chip[1], 16) or sector*512 != int(address, 16) or
                sector % (size//2112*4) or crc != int(checksum, 16) or
                zlib.crc32(block) ^ 0xffffffff != crc):
            raise ValueError("Invalid block or session mismatch at 0x" + address)
        if sector*512 in addresses or geometry not in (None, size):
            raise ValueError("Repeated block or inconsistent block size")
        geometry = size
        addresses.append(sector*512)
        if previous is not None:
            blocks[sector*512] = b''.join(block[i:i+2048] for i in range(0, size, 2112))
        lines.append(f"0x{sector*512:08X}  {size//2112} pages  CRC {crc:08X} OK")
        if page is not None and sector//4 <= page < sector//4 + size//2112:
            index = page - sector//4
            record = block[index*2112:(index+1)*2112]
            location = [f"Verify mismatch at page 0x{page:X}, main offset 0x{page*2048:X}",
                        f"Page index {index} in block 0x{sector*512:08X}",
                        f"Pre-write spare bytes equal to FF   {record[2048:].count(255)}/64"]
    if offset != len(data):
        raise ValueError("Unexpected trailing bytes")
    if previous is not None:
        lines.extend(compare_udisk(blocks, previous.read_bytes(), payload_only=payload_only))
    lines.extend(progress(text, addresses))
    if page is not None:
        lines.extend(location or ["Failed page outside backed-up blocks"])
    lines.append("These checks cover the backup only. Live NAND state is unknown.")
    return "\n".join(lines)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    compare = parser.add_mutually_exclusive_group()
    compare.add_argument("--previous-payload", type=Path,
                         help="check only the six allocations for a session that preserved the map")
    compare.add_argument("--previous-udisk", type=Path,
                        help="compare against the image installed BEFORE this session")
    args = parser.parse_args()
    try:
        print(report(args.folder, args.previous_udisk or args.previous_payload,
                     payload_only=args.previous_payload is not None))
    except (ValueError, OSError, struct.error) as error:
        parser.error(str(error))
