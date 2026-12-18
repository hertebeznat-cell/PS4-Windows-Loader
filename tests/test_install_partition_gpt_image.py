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
ENTRY_COUNT = 128
ENTRY_SIZE = 128
TABLE_BYTES = ENTRY_COUNT * ENTRY_SIZE
PRIMARY_TABLE = 2
MIB = 1024 * 1024
ESP_START_BYTES = MIB
ESP_END_BYTES = 101 * MIB  # exclusive
LEFT_END_BYTES = 240_000_000_000
BASIC_DATA_GUID = uuid.UUID("ebd0a0a2-b9e5-4433-87c0-68b6b72699c7").bytes_le
DISK_GUID = uuid.UUID("fde231f1-e27e-4802-b8c3-94d709553a54").bytes_le


def write_fixture(path, right_start, *, sector=SECTOR):
    """Write only two GPT copies, a PMBR, and marker sectors."""
    last_lba = IMAGE_BYTES // sector - 1
    table_sectors = TABLE_BYTES // sector
    backup_table = last_lba - table_sectors
    first_usable = PRIMARY_TABLE + table_sectors
    last_usable = backup_table - 1
    esp_start, esp_end = ESP_START_BYTES // sector, ESP_END_BYTES // sector
    left_end = LEFT_END_BYTES // sector
    table = bytearray(TABLE_BYTES)
    partitions = (
        (export_esp.ESP_GUID, esp_start, esp_end, "Synthetic ESP"),
        (BASIC_DATA_GUID, esp_end, left_end, "Occupied before gap"),
        (BASIC_DATA_GUID, right_start, last_usable + 1, "Occupied after gap"),
    )
    for slot, (kind, first, end, name) in enumerate(partitions):
        offset = slot * ENTRY_SIZE
        struct.pack_into("<16s16sQQQ", table, offset, kind,
                         uuid.UUID(int=slot + 1).bytes_le, first, end - 1, 0)
        name_bytes = name.encode("utf-16le")
        table[offset + 56:offset + 56 + len(name_bytes)] = name_bytes

    def header(current, alternate, table_lba):
        block = bytearray(sector)
        struct.pack_into("<8sIIIIQQQQ16sQIII", block, 0, b"EFI PART", 0x10000,
                         92, 0, 0, current, alternate, first_usable, last_usable,
                         DISK_GUID, table_lba, ENTRY_COUNT, ENTRY_SIZE, zlib.crc32(table))
        struct.pack_into("<I", block, 16, zlib.crc32(block[:92]))
        return block

    pmbr = bytearray(sector)
    struct.pack_into("<B3sB3sII", pmbr, 446, 0, b"\x00\x02\x00", 0xEE,
                     b"\xff\xff\xff", 1, min(last_lba, 0xFFFFFFFF))
    pmbr[510:512] = b"\x55\xaa"
    blocks = (
        (0, pmbr),
        (1, header(1, last_lba, PRIMARY_TABLE)),
        (PRIMARY_TABLE, table),
        (left_end - 1, b"L" * sector),
        (right_start, b"R" * sector),
        (backup_table, table),
        (last_lba, header(last_lba, 1, backup_table)),
    )
    with path.open("xb") as stream:
        for lba, data in blocks:
            stream.seek(lba * sector)
            stream.write(data)


def checked_ranges(image, image_size, *, sector=SECTOR):
    """Translate standard GPT inclusive LBAs into the planner's half-open bytes."""
    esp = export_esp.locate_esp(image, image_size, sector, verify_backup=True)
    header = export_esp.read_exact(image, sector, sector)
    first, last = struct.unpack_from("<QQ", header, 40)
    table_lba, count, entry_size = struct.unpack_from("<QII", header, 72)
    table = export_esp.read_exact(image, table_lba * sector, count * entry_size)
    occupied = []
    for pos in range(0, len(table), entry_size):
        if any(table[pos:pos + 16]):
            start, end = struct.unpack_from("<QQ", table, pos + 32)
            occupied.append((start * sector, (end + 1) * sector))
    return esp, (first * sector, (last + 1) * sector), occupied


def snapshot(image, right_start, *, sector=SECTOR):
    """Capture both metadata copies and the two occupied neighbors of the gap."""
    backup_table = IMAGE_BYTES // sector - 1 - TABLE_BYTES // sector
    left_neighbor = LEFT_END_BYTES // sector - 1
    return tuple(export_esp.read_exact(image, lba * sector, length)
                 for lba, length in ((0, 2 * sector + TABLE_BYTES),
                                     (backup_table, TABLE_BYTES + sector),
                                     (left_neighbor, sector), (right_start, sector)))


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

    def check_fixture(self, right_start, expected, *, sector=SECTOR,
                      sector_padding=0):
        write_fixture(self.image, right_start, sector=sector)
        initial_stat = self.image.stat()
        self.assertEqual(initial_stat.st_size, IMAGE_BYTES)
        self.assertLess(initial_stat.st_blocks * 512, 8 * 1024 * 1024)
        with export_esp.open_image(self.image) as (image, image_size):
            before = snapshot(image, right_start, sector=sector)
            self.assertEqual(before[2:], (b"L" * sector, b"R" * sector))
            esp, usable, occupied = checked_ranges(image, image_size, sector=sector)
            self.assertEqual(esp, (1, ESP_START_BYTES, ESP_END_BYTES - ESP_START_BYTES))
            if expected is None:
                with self.assertRaisesRegex(ValueError, "no aligned contiguous 300 GB"):
                    simulate_install_partition.plan_install(usable, occupied)
            else:
                start, stop = simulate_install_partition.plan_install(usable, occupied)
                self.assertEqual((start, stop), expected)
                self.assertEqual(stop - start, 300_000_000_000)
                self.assertEqual((start % MIB, start % sector), (0, 0))
                aligned_stop = ((stop + sector - 1) // sector) * sector
                self.assertEqual(aligned_stop - stop, sector_padding)
                self.assertEqual(aligned_stop % sector, 0)
                self.assertLess(aligned_stop - stop, sector)
                self.assertLessEqual(aligned_stop, usable[1])
                self.assertTrue(all(aligned_stop <= left or start >= right
                                    for left, right in occupied))
                if sector_padding:
                    self.assertNotEqual(stop % sector, 0)
                    # This fixture's rounded range fits exactly at the next partition.
                    self.assertEqual(aligned_stop, right_start * sector)
                    self.assertEqual(aligned_stop - start, 300_000_002_048)
            self.assertEqual(snapshot(image, right_start, sector=sector), before)
            self.assertEqual(checked_ranges(image, image_size, sector=sector),
                             (esp, usable, occupied))
        after = self.image.stat()
        self.assertEqual((after.st_size, after.st_mtime_ns),
                         (initial_stat.st_size, initial_stat.st_mtime_ns))

    def test_plans_300_decimal_gb_without_modifying_gpt_or_neighbors(self):
        self.check_fixture(550_000_000_000 // SECTOR, (240_000_172_032, 540_000_172_032))

    def test_4k_native_rounds_300_gb_to_a_whole_sector_without_modifying_image(self):
        sector = 4096
        right_start = 540_000_174_080 // sector
        self.check_fixture(right_start, (240_000_172_032, 540_000_172_032),
                           sector=sector, sector_padding=2048)

    def test_rejects_no_gap_without_modifying_gpt_or_neighbors(self):
        self.check_fixture(530_000_000_000 // SECTOR, None)


if __name__ == "__main__":
    unittest.main()
