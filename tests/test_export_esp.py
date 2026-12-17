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


class EspTests(unittest.TestCase):
    def locate(self, image, sector=512, index=None):
        return export_esp.locate_esp(io.BytesIO(image), len(image), sector, index)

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

    def test_short_export_leaves_no_output(self):
        with tempfile.TemporaryDirectory() as folder:
            output = Path(folder) / "esp.img"
            with self.assertRaisesRegex(ValueError, "ended"):
                export_esp.export_esp(io.BytesIO(b"x"), 0, 10, output)
            self.assertEqual(list(Path(folder).iterdir()), [])


if __name__ == "__main__":
    unittest.main()
