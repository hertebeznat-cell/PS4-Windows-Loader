#!/usr/bin/env python3
"""Inspect or extract Windows boot files from an offline FAT32 image."""

import argparse
import hashlib
import json
from pathlib import Path
import struct
import sys

from .export_esp import open_image, publish_chunks, read_exact


FAT_END = 0x0FFFFFF8
FAT_MAX_CLUSTER = 0x0FFFFFEF
DIR_SCAN_BYTES = 4 * 1024 * 1024
MAX_BOOT_BYTES = 64 * 1024 * 1024
FALLBACK_PATH = "EFI/BOOT/BOOTX64.EFI"
BCD_PATH = "EFI/Microsoft/Boot/BCD"


class MissingFatEntry(ValueError):
    """The selected path does not exist on this FAT32 volume."""


def u16(data, offset):
    return struct.unpack_from("<H", data, offset)[0]


def u32(data, offset):
    return struct.unpack_from("<I", data, offset)[0]


def matching_long_name(slot, short_entry, name):
    """Match one VFAT long-name slot: Microsoft fits in one 13-unit record."""
    if (slot is None or slot[0] != 0x41 or slot[11:13] != b"\x0f\x00"
            or slot[26:28] != b"\x00\x00"):
        return False
    checksum = 0
    for byte in short_entry[:11]:
        checksum = (((checksum >> 1) | ((checksum & 1) << 7)) + byte) & 0xFF
    if checksum != slot[13]:
        return False
    units = struct.unpack("<13H", slot[1:11] + slot[14:26] + slot[28:32])
    n = len(name)
    # This lookup only handles short ASCII long names, not arbitrary VFAT paths.
    return (units[n:] == (0,) + (0xFFFF,) * (12 - n)
            and all(unit < 128 for unit in units[:n])
            and bytes(units[:n]).upper() == name)


class Fat32:
    """Bounded read-only reader for two fixed boot-media paths."""

    def __init__(self, image, image_size):
        self.image = image
        boot = read_exact(image, 0, 512)
        sector = u16(boot, 11)
        sectors_per_cluster = boot[13]
        reserved, tables = u16(boot, 14), boot[16]
        total, fat_sectors, flags = u32(boot, 32), u32(boot, 36), u16(boot, 40)
        if (boot[510:512] != b"\x55\xaa" or sector not in (512, 1024, 2048, 4096)
                or sectors_per_cluster == 0
                or sectors_per_cluster & (sectors_per_cluster - 1)
                or sector * sectors_per_cluster > 65536
                or not reserved or tables not in (1, 2) or not fat_sectors
                or u16(boot, 17) or u16(boot, 19) or u16(boot, 22) or u16(boot, 42)):
            raise ValueError("invalid or unsupported FAT32 boot sector")
        data_sector = reserved + tables * fat_sectors
        if data_sector >= total or total * sector > image_size:
            raise ValueError("invalid or truncated FAT32 volume")
        self.last = (total - data_sector) // sectors_per_cluster + 1
        if not 65526 <= self.last <= FAT_MAX_CLUSTER or (self.last + 1) * 4 > fat_sectors * sector:
            raise ValueError("cluster count or FAT table size is invalid for FAT32")
        active = flags & 0xF if flags & 0x80 else 0
        if active >= tables:
            raise ValueError("invalid active FAT table index")
        self.fat = (reserved + active * fat_sectors) * sector
        self.data = data_sector * sector
        self.cluster_size = sectors_per_cluster * sector
        self.root = u32(boot, 44)

    def clusters(self, initial):
        seen = set()
        current = initial
        while True:
            if not 2 <= current <= self.last:
                raise ValueError("invalid FAT cluster in chain")
            if current in seen:
                raise ValueError("cycle in FAT cluster chain")
            seen.add(current)
            yield current
            current = u32(read_exact(self.image, self.fat + current * 4, 4), 0) & 0x0FFFFFFF
            if current >= FAT_END:
                break

    def read_cluster(self, cluster):
        return read_exact(self.image, self.data + (cluster - 2) * self.cluster_size,
                          self.cluster_size)

    def entry(self, directory, name, require_directory, *, long_name=False):
        result = None
        previous_lfn = None
        for index, cluster in enumerate(self.clusters(directory)):
            if (index + 1) * self.cluster_size > DIR_SCAN_BYTES:
                raise ValueError("FAT directory exceeds the scan limit")
            data = self.read_cluster(cluster)
            end = False
            for offset in range(0, self.cluster_size, 32):
                entry = data[offset:offset + 32]
                if not entry[0]:
                    end = True
                    break
                attr = entry[11]
                if attr == 0x0F:
                    previous_lfn = entry
                    continue
                matches = (matching_long_name(previous_lfn, entry, name) if long_name
                           else entry[:11].upper() == name)
                previous_lfn = None
                if entry[0] == 0xE5 or attr & 0x08 or not matches:
                    continue
                if result is not None or bool(attr & 0x10) != require_directory:
                    raise ValueError(f"ambiguous or invalid FAT entry {name.decode('ascii').strip()}")
                start = ((u16(entry, 20) & 0x0FFF) << 16) | u16(entry, 26)
                result = start, u32(entry, 28)
            if end:
                break
        if result is None:
            raise MissingFatEntry(f"missing FAT entry {name.decode('ascii').strip()}")
        return result

    def boot_file(self, *, bcd=False):
        efi, _ = self.entry(self.root, b"EFI        ", True)
        if bcd:
            vendor, _ = self.entry(efi, b"MICROSOFT", True, long_name=True)
            boot, _ = self.entry(vendor, b"BOOT       ", True)
            first, length = self.entry(boot, b"BCD        ", False)
        else:
            boot, _ = self.entry(efi, b"BOOT       ", True)
            first, length = self.entry(boot, b"BOOTX64 EFI", False)
        if not 0 < length <= MAX_BOOT_BYTES:
            raise ValueError("invalid or oversized boot-media file")
        return first, length

    def fallback_file(self):
        return self.boot_file()

    def file_chunks(self, first, length):
        remaining = length
        for cluster in self.clusters(first):
            if not remaining:
                raise ValueError("FAT chain is longer than file size")
            yield self.read_cluster(cluster)[:remaining]
            remaining -= min(self.cluster_size, remaining)
        if remaining:
            raise ValueError("FAT chain ended before file size")


def inspect_boot_files(filesystem):
    """Report readability and SHA-256; do not authenticate or execute files."""
    files = {}
    for path, bcd in ((FALLBACK_PATH, False), (BCD_PATH, True)):
        try:
            first, length = filesystem.boot_file(bcd=bcd)
            digest = hashlib.sha256()
            for chunk in filesystem.file_chunks(first, length):
                digest.update(chunk)
            files[path] = {"status": "readable", "size_bytes": length,
                           "sha256": digest.hexdigest()}
        except MissingFatEntry as error:
            files[path] = {"status": "missing", "detail": str(error)}
        except ValueError as error:
            files[path] = {"status": "invalid", "detail": str(error)}
    return files


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("volume", type=Path, help="ordinary FAT32 image (e.g. esp.img)")
    parser.add_argument("output", type=Path, nargs="?",
                        help="new file on a filesystem that supports hard links (extraction only)")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--bcd", action="store_true",
                      help=f"copy {BCD_PATH} instead of {FALLBACK_PATH}")
    mode.add_argument("--inspect", action="store_true",
                      help="report both files' readability, sizes and SHA-256 as JSON; "
                           "exit 1 if either file is missing or invalid; does not authenticate files")
    args = parser.parse_args(argv)
    if args.inspect and args.output is not None:
        parser.error("--inspect does not take an output path")
    if not args.inspect and args.output is None:
        parser.error("extraction requires an output path")
    try:
        with open_image(args.volume) as (image, size):
            filesystem = Fat32(image, size)
            if args.inspect:
                report = inspect_boot_files(filesystem)
                print(json.dumps({"files": report}, indent=2))
                return int(any(item["status"] != "readable" for item in report.values()))
            first, length = filesystem.boot_file(bcd=args.bcd)
            publish_chunks(filesystem.file_chunks(first, length), args.output)
        source = BCD_PATH if args.bcd else FALLBACK_PATH
        print(f"Extracted {source} ({length} bytes)")
        return 0
    except (OSError, ValueError) as error:
        print(f"{parser.prog}: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
