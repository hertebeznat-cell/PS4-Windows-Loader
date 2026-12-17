import io
from pathlib import Path
import struct
import tempfile
import unittest
import uuid
import zlib

from tools import export_esp


ESP = uuid.UUID("c12a7328-f81f-11d2-ba4b-00a0c93ec93b").bytes_le
BASIC_DATA = uuid.UUID("ebd0a0a2-b9e5-4433-87c0-68b6b72699c7").bytes_le
REGULAR_ENTRIES = ((ESP, 40, 43), (BASIC_DATA, 50, 59))


def disk(sector=512, partitions=REGULAR_ENTRIES):
    image = bytearray(128 * sector)
    table = bytearray(128 * 128)
    for slot, (kind, first, last) in enumerate(partitions):
        struct.pack_into("<16s16sQQ", table, slot * 128, kind,
                         (slot + 1).to_bytes(16, "little"), first, last)
    struct.pack_into("<8sIIIIQQQQ16sQIII", image, sector,
                     b"EFI PART", 0x10000, 92, 0, 0, 1, 127,
                     34, 94, b"\x99" * 16, 2, 128, 128, zlib.crc32(table))
    struct.pack_into("<I", image, sector + 16, zlib.crc32(image[sector:sector + 92]))
    image[2 * sector:2 * sector + len(table)] = table
    image[40 * sector:44 * sector] = b"\xab" * (4 * sector)
    return image


def backup_offsets(sector):
    return sector * 127, sector * 127 - 16384


def refresh_header_crc(image, offset):
    struct.pack_into("<I", image, offset + 16, 0)
    struct.pack_into("<I", image, offset + 16, zlib.crc32(image[offset:offset + 92]))


def disk_with_backup(sector=512):
    image = disk(sector)
    header_offset, table_offset = backup_offsets(sector)
    image[header_offset:header_offset + sector] = image[sector:2 * sector]
    image[table_offset:table_offset + 16384] = image[2 * sector:2 * sector + 16384]
    struct.pack_into("<QQ", image, header_offset + 24, 127, 1)
    struct.pack_into("<Q", image, header_offset + 72, table_offset // sector)
    refresh_header_crc(image, header_offset)
    return image


def disk_with_compact_entry_arrays(sector, shifted=None):
    """Declare one 128-byte entry and reserve space separately in each copy."""
    image = disk_with_backup(sector)
    backup_header, backup_table = backup_offsets(sector)
    entry = image[2 * sector:2 * sector + 128]
    for label, header, table in (("primary", sector, 2 * sector),
                                 ("backup", backup_header, backup_table)):
        image[table:table + 16384] = bytes(16384)
        if label == shifted:
            limit = (34 * sector if label == "primary" else backup_header)
            table = limit - 16384 + sector
        image[table:table + len(entry)] = entry
        struct.pack_into("<QIII", image, header + 72, table // sector, 1, len(entry),
                         zlib.crc32(entry))
        refresh_header_crc(image, header)
    return image


class EspTests(unittest.TestCase):
    def locate(self, image, sector=512, index=None, *, verify_backup=False):
        return export_esp.locate_esp(io.BytesIO(image), len(image), sector, index,
                                     verify_backup=verify_backup)

    def test_both_sector_sizes(self):
        for sector in (512, 4096):
            with self.subTest(sector=sector):
                self.assertEqual(self.locate(disk(sector), sector),
                                 (1, 40 * sector, 4 * sector))

    def test_rejects_bad_header_and_array_crc(self):
        img = disk()
        img[512 + 56] ^= 1
        with self.assertRaisesRegex(ValueError, "header CRC"):
            self.locate(img)
        img = disk()
        img[2 * 512 + 56] ^= 1
        with self.assertRaisesRegex(ValueError, "entry table CRC"):
            self.locate(img)

    def test_rejects_out_of_range_and_overlapping_partitions(self):
        with self.assertRaisesRegex(ValueError, "outside"):
            self.locate(disk(partitions=((ESP, 40, 95),)))
        with self.assertRaisesRegex(ValueError, "overlap"):
            self.locate(disk(partitions=((ESP, 40, 43), (BASIC_DATA, 43, 59))))

    def test_selects_an_explicit_esp(self):
        image = disk(partitions=((ESP, 40, 43), (ESP, 55, 59)))
        with self.assertRaisesRegex(ValueError, "more than one"):
            self.locate(image)
        self.assertEqual(self.locate(image, index=2), (2, 55 * 512, 5 * 512))
        with self.assertRaisesRegex(ValueError, "not found"):
            self.locate(image, index=3)

    def test_truncated_disk(self):
        with self.assertRaises(ValueError):
            self.locate(disk()[:-1])

    def test_cli_exports_correct_bytes_without_overwriting(self):
        with tempfile.TemporaryDirectory() as folder:
            source = Path(folder) / "disk.img"
            output = Path(folder) / "esp.img"
            image = disk()
            source.write_bytes(image)
            args = [str(source), "--output", str(output)]
            self.assertEqual(export_esp.main(args), 0)
            self.assertEqual(output.read_bytes(), image[40 * 512:44 * 512])
            self.assertEqual(source.read_bytes(), image)
            output.write_bytes(b"keep")
            self.assertEqual(export_esp.main(args), 1)
            self.assertEqual(output.read_bytes(), b"keep")

    def test_matching_backup_both_sector_sizes(self):
        for sector in (512, 4096):
            with self.subTest(sector=sector):
                image = disk_with_backup(sector)
                self.assertEqual(self.locate(image, sector, verify_backup=True),
                                 (1, 40 * sector, 4 * sector))

    def test_small_arrays_are_allowed_if_both_have_reserved_space(self):
        for sector in (512, 4096):
            with self.subTest(sector=sector):
                image = disk_with_compact_entry_arrays(sector)
                self.assertEqual(self.locate(image, sector, verify_backup=True),
                                 (1, 40 * sector, 4 * sector))

    def test_strict_check_requires_16_kib_at_each_array(self):
        for sector in (512, 4096):
            for label in ("primary", "backup"):
                with self.subTest(sector=sector, label=label):
                    image = disk_with_compact_entry_arrays(sector, shifted=label)
                    self.assertEqual(self.locate(image, sector), (1, 40 * sector, 4 * sector))
                    with self.assertRaisesRegex(ValueError, f"{label} GPT has less than 16 KiB"):
                        self.locate(image, sector, verify_backup=True)

    def test_backup_is_optional(self):
        image = disk()
        self.assertEqual(self.locate(image), (1, 40 * 512, 4 * 512))
        with self.assertRaisesRegex(ValueError, "backup GPT header"):
            self.locate(image, verify_backup=True)

    def test_rejects_backup_header_and_entry_table_crc_errors(self):
        header, table = backup_offsets(512)
        for offset, error in ((header + 56, "header CRC"), (table + 56, "entry table CRC")):
            with self.subTest(error=error):
                image = disk_with_backup()
                image[offset] ^= 1
                with self.assertRaisesRegex(ValueError, f"backup GPT {error}"):
                    self.locate(image, verify_backup=True)

    def test_rejects_wrong_backup_header_locations(self):
        header, _ = backup_offsets(512)
        for field in (24, 32):
            with self.subTest(field=field):
                image = disk_with_backup()
                struct.pack_into("<Q", image, header + field, 2)
                refresh_header_crc(image, header)
                with self.assertRaisesRegex(ValueError, "backup GPT header LBA"):
                    self.locate(image, verify_backup=True)

    def test_rejects_backup_table_outside_metadata_space(self):
        header, _ = backup_offsets(512)
        for table_lba in (2, 94, 96):  # Primary area, usable area, backup header.
            with self.subTest(table_lba=table_lba):
                image = disk_with_backup()
                struct.pack_into("<Q", image, header + 72, table_lba)
                refresh_header_crc(image, header)
                with self.assertRaisesRegex(ValueError, "backup GPT entry table overlaps"):
                    self.locate(image, verify_backup=True)

    def test_rejects_backup_table_that_exceeds_size_limit(self):
        header, _ = backup_offsets(512)
        image = disk_with_backup()
        struct.pack_into("<I", image, header + 80, 2**32 - 1)
        refresh_header_crc(image, header)
        with self.assertRaisesRegex(ValueError, "backup GPT entry table size"):
            self.locate(image, verify_backup=True)

    def test_rejects_header_disagreement_with_good_crcs(self):
        header, table = backup_offsets(512)
        for field, value, fmt in ((40, 35, "<Q"), (48, 93, "<Q"),
                                  (56, b"\x98" * 16, "<16s")):
            with self.subTest(field=field):
                image = disk_with_backup()
                struct.pack_into(fmt, image, header + field, value)
                refresh_header_crc(image, header)
                with self.assertRaisesRegex(ValueError, "headers disagree"):
                    self.locate(image, verify_backup=True)

        image = disk_with_backup()
        struct.pack_into("<II", image, header + 80, 64, 256)
        self.assertEqual(zlib.crc32(image[table:table + 16384]),
                         struct.unpack_from("<I", image, header + 88)[0])
        refresh_header_crc(image, header)
        with self.assertRaisesRegex(ValueError, "headers disagree"):
            self.locate(image, verify_backup=True)

    def test_cli_rejects_valid_but_different_backup_before_writing(self):
        image = disk_with_backup()
        header, table = backup_offsets(512)
        struct.pack_into("<Q", image, table + 40, 44)  # Backup ESP ends one sector later.
        struct.pack_into("<I", image, header + 88, zlib.crc32(image[table:table + 16384]))
        refresh_header_crc(image, header)
        with self.assertRaisesRegex(ValueError, "entry tables disagree"):
            self.locate(image, verify_backup=True)
        with tempfile.TemporaryDirectory() as folder:
            source = Path(folder) / "disk.img"
            output = Path(folder) / "esp.img"
            source.write_bytes(image)
            args = [str(source), "--output", str(output)]
            self.assertEqual(export_esp.main([*args, "--verify-backup"]), 1)
            self.assertEqual(list(Path(folder).iterdir()), [source])
            self.assertEqual(source.read_bytes(), image)
            # Strict checking is opt-in; the original command still works.
            self.assertEqual(export_esp.main(args), 0)
            self.assertEqual(output.read_bytes(), image[40 * 512:44 * 512])

    def test_cli_exports_with_matching_backup_and_preserves_input(self):
        with tempfile.TemporaryDirectory() as folder:
            source = Path(folder) / "disk.img"
            output = Path(folder) / "esp.img"
            image = disk_with_backup()
            source.write_bytes(image)
            args = [str(source), "--verify-backup", "--output", str(output)]
            self.assertEqual(export_esp.main(args), 0)
            self.assertEqual(output.read_bytes(), image[40 * 512:44 * 512])
            self.assertEqual(source.read_bytes(), image)

    def test_short_export_leaves_no_output(self):
        with tempfile.TemporaryDirectory() as folder:
            output = Path(folder) / "esp.img"
            with self.assertRaisesRegex(ValueError, "ended"):
                export_esp.export_esp(io.BytesIO(b"x"), 0, 10, output)
            self.assertEqual(list(Path(folder).iterdir()), [])


if __name__ == "__main__":
    unittest.main()
