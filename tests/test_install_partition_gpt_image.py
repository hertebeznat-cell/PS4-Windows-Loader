"""Read-only integration on a sparse synthetic GPT file, not a PS4 image."""

import os
from pathlib import Path
import struct
import sys
import tempfile
import unittest
import uuid
import zlib

from tools import export_esp, simulate_install_partition


SECTOR = 512
IMAGE_BYTES = 1_000_000_000_000
LAST_LBA = IMAGE_BYTES // SECTOR - 1
ENTRY_COUNT = 128
ENTRY_SIZE = 128
TABLE_BYTES = ENTRY_COUNT * ENTRY_SIZE
TABLE_SECTORS = TABLE_BYTES // SECTOR
PRIMARY_TABLE = 2
BACKUP_TABLE = LAST_LBA - TABLE_SECTORS
FIRST_USABLE = PRIMARY_TABLE + TABLE_SECTORS
LAST_USABLE = BACKUP_TABLE - 1
ESP_START = 2048
ESP_END = 206848  # exclusive
LEFT_END = 240_000_000_000 // SECTOR
BASIC_DATA_GUID = uuid.UUID("ebd0a0a2-b9e5-4433-87c0-68b6b72699c7").bytes_le
DISK_GUID = uuid.UUID("fde231f1-e27e-4802-b8c3-94d709553a54").bytes_le


def write_fixture(path, right_start):
    """Write only two GPT copies, a PMBR, and marker sectors."""
    table = bytearray(TABLE_BYTES)
    partitions = (
        (export_esp.ESP_GUID, ESP_START, ESP_END, "Synthetic ESP"),
        (BASIC_DATA_GUID, ESP_END, LEFT_END, "Occupied before gap"),
        (BASIC_DATA_GUID, right_start, LAST_USABLE + 1, "Occupied after gap"),
    )
    for slot, (kind, first, end, name) in enumerate(partitions):
        offset = slot * ENTRY_SIZE
        struct.pack_into("<16s16sQQQ", table, offset, kind,
                         uuid.UUID(int=slot + 1).bytes_le, first, end - 1, 0)
        name_bytes = name.encode("utf-16le")
        table[offset + 56:offset + 56 + len(name_bytes)] = name_bytes

    def header(current, alternate, table_lba):
        block = bytearray(SECTOR)
        struct.pack_into("<8sIIIIQQQQ16sQIII", block, 0, b"EFI PART", 0x10000,
                         92, 0, 0, current, alternate, FIRST_USABLE, LAST_USABLE,
                         DISK_GUID, table_lba, ENTRY_COUNT, ENTRY_SIZE, zlib.crc32(table))
        struct.pack_into("<I", block, 16, zlib.crc32(block[:92]))
        return block

    pmbr = bytearray(SECTOR)
    struct.pack_into("<B3sB3sII", pmbr, 446, 0, b"\x00\x02\x00", 0xEE,
                     b"\xff\xff\xff", 1, min(LAST_LBA, 0xFFFFFFFF))
    pmbr[510:512] = b"\x55\xaa"
    blocks = (
        (0, pmbr),
        (1, header(1, LAST_LBA, PRIMARY_TABLE)),
        (PRIMARY_TABLE, table),
        (LEFT_END - 1, b"L" * SECTOR),
        (right_start, b"R" * SECTOR),
        (BACKUP_TABLE, table),
        (LAST_LBA, header(LAST_LBA, 1, BACKUP_TABLE)),
    )
    with path.open("xb") as stream:
        for lba, data in blocks:
            stream.seek(lba * SECTOR)
            stream.write(data)


def checked_ranges(image, image_size):
    """Translate standard GPT inclusive LBAs into the planner's half-open bytes."""
    esp = export_esp.locate_esp(image, image_size, SECTOR, verify_backup=True)
    header = export_esp.read_exact(image, SECTOR, SECTOR)
    first, last = struct.unpack_from("<QQ", header, 40)
    table_lba, count, entry_size = struct.unpack_from("<QII", header, 72)
    table = export_esp.read_exact(image, table_lba * SECTOR, count * entry_size)
    occupied = []
    for pos in range(0, len(table), entry_size):
        if any(table[pos:pos + 16]):
            start, end = struct.unpack_from("<QQ", table, pos + 32)
            occupied.append((start * SECTOR, (end + 1) * SECTOR))
    return esp, (first * SECTOR, (last + 1) * SECTOR), occupied


def snapshot(image, right_start):
    """Capture both metadata copies and the two occupied neighbors of the gap."""
    return tuple(export_esp.read_exact(image, lba * SECTOR, length)
                 for lba, length in ((0, 2 * SECTOR + TABLE_BYTES),
                                     (BACKUP_TABLE, TABLE_BYTES + SECTOR),
                                     (LEFT_END - 1, SECTOR), (right_start, SECTOR)))


@unittest.skipUnless(sys.platform.startswith("linux"), "requires a sparse Linux filesystem")
class InstallPartitionGptImageTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.image = Path(directory.name) / "synthetic.img"
        # Test sparse support at a modest size before attempting the 1 TB fixture.
        with tempfile.TemporaryFile(dir=directory.name) as storage:
            storage.seek(64 * 1024 * 1024 - 1)
            storage.write(b"\0")
            storage.flush()
            allocated = os.fstat(storage.fileno()).st_blocks * 512
        if allocated > 1024 * 1024:
            self.skipTest("temporary filesystem did not preserve a sparse test file")

    def check_fixture(self, right_start, expected):
        write_fixture(self.image, right_start)
        initial_stat = self.image.stat()
        self.assertEqual(initial_stat.st_size, IMAGE_BYTES)
        self.assertLess(initial_stat.st_blocks * 512, 8 * 1024 * 1024)
        with export_esp.open_image(self.image) as (image, image_size):
            before = snapshot(image, right_start)
            self.assertEqual(before[2:], (b"L" * SECTOR, b"R" * SECTOR))
            esp, usable, occupied = checked_ranges(image, image_size)
            self.assertEqual(esp, (1, ESP_START * SECTOR, (ESP_END - ESP_START) * SECTOR))
            if expected is None:
                with self.assertRaisesRegex(ValueError, "no aligned contiguous 300 GB"):
                    simulate_install_partition.plan_install(usable, occupied)
            else:
                start, stop = simulate_install_partition.plan_install(usable, occupied)
                self.assertEqual((start, stop), expected)
                self.assertEqual(stop - start, 300_000_000_000)
                self.assertEqual(start % (1024 * 1024), 0)
                self.assertEqual(stop % SECTOR, 0)
                self.assertTrue(all(stop <= left or start >= right for left, right in occupied))
            self.assertEqual(snapshot(image, right_start), before)
            self.assertEqual(checked_ranges(image, image_size), (esp, usable, occupied))
        after = self.image.stat()
        self.assertEqual((after.st_size, after.st_mtime_ns),
                         (initial_stat.st_size, initial_stat.st_mtime_ns))

    def test_plans_300_decimal_gb_without_modifying_gpt_or_neighbors(self):
        self.check_fixture(550_000_000_000 // SECTOR, (240_000_172_032, 540_000_172_032))

    def test_rejects_no_gap_without_modifying_gpt_or_neighbors(self):
        self.check_fixture(530_000_000_000 // SECTOR, None)


if __name__ == "__main__":
    unittest.main()
