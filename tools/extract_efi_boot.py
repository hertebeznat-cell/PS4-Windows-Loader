#!/usr/bin/env python3
"""Extract EFI/BOOT/BOOTX64.EFI from an offline FAT32 partition image."""

import argparse
from pathlib import Path
import struct
import sys

from .export_esp import open_image, publish_chunks, read_exact


FAT_END = 0x0FFFFFF8
FAT_MAX_CLUSTER = 0x0FFFFFEF
DIR_SCAN_BYTES = 4 * 1024 * 1024
MAX_BOOT_BYTES = 64 * 1024 * 1024


def u16(data, offset):
    return struct.unpack_from("<H", data, offset)[0]


def u32(data, offset):
    return struct.unpack_from("<I", data, offset)[0]


class Fat32:
    """Bounded read-only reader for the standard x64 fallback EFI pathname."""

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

    def entry(self, directory, name, require_directory):
        result = None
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
                if entry[0] == 0xE5 or attr & 0x08 or entry[:11].upper() != name:
                    continue
                if result is not None or bool(attr & 0x10) != require_directory:
                    raise ValueError(f"ambiguous or invalid FAT entry {name.decode('ascii').strip()}")
                start = ((u16(entry, 20) & 0x0FFF) << 16) | u16(entry, 26)
                result = start, u32(entry, 28)
            if end:
                break
        if result is None:
            raise ValueError(f"missing FAT entry {name.decode('ascii').strip()}")
        return result

    def fallback_file(self):
        efi, _ = self.entry(self.root, b"EFI        ", True)
        boot, _ = self.entry(efi, b"BOOT       ", True)
        first, length = self.entry(boot, b"BOOTX64 EFI", False)
        if not 0 < length <= MAX_BOOT_BYTES:
            raise ValueError("invalid or oversized EFI boot file")
        return first, length

    def file_chunks(self, first, length):
        remaining = length
        for cluster in self.clusters(first):
            if not remaining:
                raise ValueError("FAT chain is longer than file size")
            yield self.read_cluster(cluster)[:remaining]
            remaining -= min(self.cluster_size, remaining)
        if remaining:
            raise ValueError("FAT chain ended before file size")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("volume", type=Path, help="ordinary FAT32 image (e.g. esp.img)")
    parser.add_argument("output", type=Path, help="new file on a filesystem that supports hard links")
    args = parser.parse_args(argv)
    try:
        with open_image(args.volume) as (image, size):
            filesystem = Fat32(image, size)
            first, length = filesystem.fallback_file()
            publish_chunks(filesystem.file_chunks(first, length), args.output)
        print(f"Extracted EFI/BOOT/BOOTX64.EFI ({length} bytes)")
        return 0
    except (OSError, ValueError) as error:
        print(f"{parser.prog}: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
