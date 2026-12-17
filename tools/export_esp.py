#!/usr/bin/env python3
"""Locate and optionally export an EFI System Partition in a raw GPT image."""

import argparse
from contextlib import contextmanager
import os
from pathlib import Path
import stat
import struct
import sys
import tempfile
import uuid
import zlib


GPT_HEADER = struct.Struct("<8sIIIIQQQQ16sQIII")
ESP_GUID = uuid.UUID("c12a7328-f81f-11d2-ba4b-00a0c93ec93b").bytes_le
UNUSED_GUID = bytes(16)
MAX_TABLE_BYTES = 16 * 1024 * 1024
COPY_BLOCK = 1024 * 1024


def read_exact(image, offset, length):
    image.seek(offset)
    data = image.read(length)
    if len(data) != length:
        raise ValueError("unexpected end of disk image")
    return data


def locate_esp(image, image_size, sector_size, index=None):
    """Return (one-based GPT index, byte offset, length); never modify image."""
    if sector_size not in (512, 4096):
        raise ValueError("unsupported logical sector size")
    sectors, remainder = divmod(image_size, sector_size)
    if sectors < 6 or remainder:
        raise ValueError("disk image is not a whole number of logical sectors")

    header = bytearray(read_exact(image, sector_size, sector_size))
    (signature, revision, header_size, header_crc, reserved, current, backup,
     first_usable, last_usable, _, table_lba, count, entry_size,
     table_crc) = GPT_HEADER.unpack_from(header)
    if (signature != b"EFI PART" or revision != 0x10000 or reserved != 0
            or not GPT_HEADER.size <= header_size <= sector_size):
        raise ValueError("invalid or unsupported primary GPT header")
    struct.pack_into("<I", header, 16, 0)
    if zlib.crc32(header[:header_size]) != header_crc:
        raise ValueError("GPT header CRC mismatch")
    if (current != 1 or backup != sectors - 1
            or not 1 < first_usable <= last_usable < backup):
        raise ValueError("invalid GPT usable or backup sector range")

    table_size = count * entry_size
    if (entry_size < 128 or entry_size & (entry_size - 1) or count == 0
            or table_size > MAX_TABLE_BYTES):
        raise ValueError("invalid or unsupported GPT entry table size")
    table_sectors = (table_size + sector_size - 1) // sector_size
    if table_lba < 2 or table_lba + table_sectors > first_usable:
        raise ValueError("GPT entry table overlaps usable sectors or metadata")
    table = read_exact(image, table_lba * sector_size, table_size)
    if zlib.crc32(table) != table_crc:
        raise ValueError("GPT entry table CRC mismatch")

    extents = []
    matches = []
    for pos in range(0, table_size, entry_size):
        kind = table[pos:pos + 16]
        if kind == UNUSED_GUID:
            continue
        slot = pos // entry_size + 1
        start, end = struct.unpack_from("<QQ", table, pos + 32)
        if not first_usable <= start <= end <= last_usable:
            raise ValueError(f"GPT partition {slot} lies outside the usable sectors")
        extents.append((start, end))
        if kind == ESP_GUID and (index is None or index == slot):
            matches.append((slot, start * sector_size, (end - start + 1) * sector_size))
    extents.sort()
    if any(left[1] >= right[0] for left, right in zip(extents, extents[1:])):
        raise ValueError("GPT partitions overlap")
    if not matches:
        raise ValueError("EFI System Partition not found")
    if len(matches) != 1:
        raise ValueError("more than one EFI System Partition; select --esp-index")
    return matches[0]


def publish_chunks(chunks, destination):
    """Publish a complete file exclusively; never replace an existing path."""
    if os.path.lexists(destination):
        raise FileExistsError(f"output already exists: {destination}")
    temp_path = None
    try:
        # Keep the temporary file on the same filesystem as the output.
        with tempfile.NamedTemporaryFile(dir=destination.parent, prefix=".esp-",
                                         delete=False) as temp:
            temp_path = Path(temp.name)
            for chunk in chunks:
                temp.write(chunk)
        # Unlike os.replace(), a filesystem hard link never overwrites a file.
        os.link(temp_path, destination)
    finally:
        if temp_path is not None:
            temp_path.unlink()


def export_esp(image, offset, size, destination):
    """Copy the selected sector span, publishing it only after a complete copy."""
    def chunks():
        image.seek(offset)
        remaining = size
        while remaining:
            chunk = image.read(min(COPY_BLOCK, remaining))
            if not chunk:
                raise ValueError("disk image ended while exporting the partition")
            yield chunk
            remaining -= len(chunk)

    publish_chunks(chunks(), destination)


@contextmanager
def open_image(path):
    if not stat.S_ISREG(path.stat().st_mode):
        raise ValueError("input must be a regular file, not a physical device")
    # Use nonblocking open where available so a swapped-in pipe cannot hang.
    flags = os.O_RDONLY | getattr(os, "O_NONBLOCK", 0) | getattr(os, "O_BINARY", 0)
    with os.fdopen(os.open(path, flags), "rb") as image:
        details = os.fstat(image.fileno())
        if not stat.S_ISREG(details.st_mode):
            raise ValueError("input must be a regular file")
        yield image, details.st_size


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path, help="ordinary raw disk-image file")
    parser.add_argument("--sector-size", type=int, default=512, choices=(512, 4096))
    parser.add_argument("--esp-index", type=int, help="one-based GPT partition index")
    parser.add_argument("--output", type=Path, help="new file on a filesystem that supports hard links")
    args = parser.parse_args(argv)
    try:
        with open_image(args.image) as (image, size):
            slot, offset, size = locate_esp(image, size, args.sector_size,
                                            args.esp_index)
            if args.output is not None:
                export_esp(image, offset, size, args.output)
        print(f"EFI System Partition {slot}: offset={offset} size={size} bytes")
        return 0
    except (OSError, ValueError) as error:
        print(f"{parser.prog}: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
