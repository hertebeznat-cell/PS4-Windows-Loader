from pathlib import Path
import struct
import tempfile
import unittest

from tools import extract_efi_boot


SECTOR = 512
RESERVED = 32
FAT_SECTORS = 512
DATA = RESERVED + FAT_SECTORS
TOTAL = DATA + 65525
EOC = 0x0FFFFFFF
PAYLOAD = b"MZ" + bytes(range(256)) * 3


def directory_entry(short_name, cluster, attributes, size=0):
    entry = bytearray(32)
    entry[:11] = short_name
    entry[11] = attributes
    struct.pack_into("<H", entry, 20, cluster >> 16)
    struct.pack_into("<HI", entry, 26, cluster & 0xFFFF, size)
    return entry


def write_image(path, chain_tail=EOC, missing=False, active=False):
    data_start = DATA + FAT_SECTORS * active
    total = TOTAL + FAT_SECTORS * active
    with path.open("wb") as stream:
        stream.truncate(total * SECTOR)
        bpb = bytearray(SECTOR)
        struct.pack_into("<HBHB", bpb, 11, SECTOR, 1, RESERVED, 1 + active)
        struct.pack_into("<IIHHI", bpb, 32, total, FAT_SECTORS, 0x81 if active else 0, 0, 2)
        bpb[510:512] = b"\x55\xaa"
        stream.write(bpb)
        stream.seek((RESERVED + FAT_SECTORS * active) * SECTOR)
        fat = [0x0FFFFFF8, EOC, EOC, EOC, EOC, 9, 0, 0, 0, chain_tail]
        stream.write(struct.pack("<10I", *fat))
        for cluster, data in [
            (2, directory_entry(b"EFI        ", 3, 0x10)),
            (3, directory_entry(b"BOOT       ", 4, 0x10)),
            (4, directory_entry(b"BOOTX64 EFI", 5, 0x20, len(PAYLOAD)) if not missing else b""),
            (5, PAYLOAD[:SECTOR]),
            (9, PAYLOAD[SECTOR:]),
        ]:
            stream.seek((data_start + cluster - 2) * SECTOR)
            stream.write(data)


class FatExtractTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.volume = Path(temporary.name) / "esp.img"
        self.output = Path(temporary.name) / "bootx64.efi"
        self.argv = [str(self.volume), str(self.output)]

    def test_fragmented_file_extracts_exact_bytes(self):
        write_image(self.volume)
        self.assertEqual(extract_efi_boot.main(self.argv), 0)
        self.assertEqual(self.output.read_bytes(), PAYLOAD)

    def test_selects_active_fat(self):
        write_image(self.volume, active=True)
        self.assertEqual(extract_efi_boot.main(self.argv), 0)
        self.assertEqual(self.output.read_bytes(), PAYLOAD)

    def test_missing_filename_preserves_nothing(self):
        write_image(self.volume, missing=True)
        self.assertEqual(extract_efi_boot.main(self.argv), 1)
        self.assertFalse(self.output.exists())

    def test_cycle_is_rejected_without_partial_publish(self):
        write_image(self.volume, chain_tail=5)
        self.assertEqual(extract_efi_boot.main(self.argv), 1)
        self.assertFalse(self.output.exists())
        self.assertEqual(list(self.volume.parent.iterdir()), [self.volume])

    def test_short_chain_is_rejected(self):
        write_image(self.volume)
        with self.volume.open("r+b") as image:
            image.seek(RESERVED * SECTOR + 5 * 4)
            image.write(struct.pack("<I", EOC))
        self.assertEqual(extract_efi_boot.main(self.argv), 1)
        self.assertFalse(self.output.exists())

    def test_truncated_volume_rejected(self):
        write_image(self.volume)
        with self.volume.open("r+b") as image:
            image.truncate(SECTOR * (TOTAL - 1))
        self.assertEqual(extract_efi_boot.main(self.argv), 1)
        self.assertFalse(self.output.exists())

    def test_existing_destination_preserved(self):
        write_image(self.volume)
        self.output.write_bytes(b"keep")
        self.assertEqual(extract_efi_boot.main(self.argv), 1)
        self.assertEqual(self.output.read_bytes(), b"keep")


if __name__ == "__main__":
    unittest.main()
