from contextlib import redirect_stderr, redirect_stdout
import hashlib
from io import StringIO
import json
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


BCD_BYTES = b"example BCD file contents"
# VFAT single-slot encoding of "MiCrOsOfT" bound to "MICROS~7   " (sum 0x99).
MICROSOFT_LFN = bytes.fromhex(
    "41 4d00 6900 4300 7200 4f00 0f 00 99 7300 4f00 6600 5400 0000 ffff 0000 ffff ffff"
)


def add_bcd(volume, lfn=MICROSOFT_LFN, alias=b"MICROS~7   ", extra=b""):
    """Put the LFN and its associated entry in different directory clusters."""
    with volume.open("r+b") as image:
        def put(cluster, data, offset=0):
            image.seek((DATA + cluster - 2) * SECTOR + offset)
            image.write(data)

        def link(cluster, tail):
            image.seek(RESERVED * SECTOR + cluster * 4)
            image.write(struct.pack("<I", tail))

        for cluster in (10, 11, 12, 13):
            link(cluster, EOC)
        link(3, 10)
        deleted = b"\xe5" + bytes(31)
        put(3, deleted * 14 + (lfn or deleted), 32)  # preserve the fallback BOOT entry
        put(10, extra + directory_entry(alias, 11, 0x10))
        put(11, directory_entry(b"BOOT       ", 12, 0x10))
        put(12, directory_entry(b"BCD        ", 13, 0x20, len(BCD_BYTES)))
        put(13, BCD_BYTES)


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

    def test_bcd_with_verified_long_name_across_cluster_boundary(self):
        write_image(self.volume)
        add_bcd(self.volume)
        self.assertEqual(extract_efi_boot.main(["--bcd", *self.argv]), 0)
        self.assertEqual(self.output.read_bytes(), BCD_BYTES)

    def test_bcd_does_not_guess_short_alias(self):
        write_image(self.volume)
        add_bcd(self.volume, lfn=None, alias=b"MICROS~1   ")
        self.assertEqual(extract_efi_boot.main(["--bcd", *self.argv]), 1)
        self.assertFalse(self.output.exists())

    def test_bcd_ignores_lfn_for_different_short_alias(self):
        write_image(self.volume)
        add_bcd(self.volume, alias=b"MICROS~1   ")
        self.assertEqual(extract_efi_boot.main(["--bcd", *self.argv]), 1)
        self.assertFalse(self.output.exists())

    def test_bcd_requires_adjacent_long_name(self):
        write_image(self.volume)
        add_bcd(self.volume, extra=directory_entry(b"OTHER      ", 11, 0x10))
        self.assertEqual(extract_efi_boot.main(["--bcd", *self.argv]), 1)
        self.assertFalse(self.output.exists())

    def test_bcd_selection_does_not_change_default(self):
        write_image(self.volume)
        add_bcd(self.volume)
        self.assertEqual(extract_efi_boot.main(self.argv), 0)
        self.assertEqual(self.output.read_bytes(), PAYLOAD)

    def inspect(self):
        with redirect_stdout(StringIO()) as output:
            result = extract_efi_boot.main(["--inspect", str(self.volume)])
        return result, json.loads(output.getvalue())["files"]

    def test_inspect_reports_exact_lengths_and_hashes_without_copying(self):
        write_image(self.volume)
        add_bcd(self.volume)
        result, files = self.inspect()
        self.assertEqual(result, 0)
        self.assertEqual(files, {
            "EFI/BOOT/BOOTX64.EFI": {
                "status": "readable", "size_bytes": len(PAYLOAD),
                "sha256": hashlib.sha256(PAYLOAD).hexdigest(),
            },
            "EFI/Microsoft/Boot/BCD": {
                "status": "readable", "size_bytes": len(BCD_BYTES),
                "sha256": hashlib.sha256(BCD_BYTES).hexdigest(),
            },
        })
        self.assertEqual(list(self.volume.parent.iterdir()), [self.volume])

    def test_inspect_reports_absent_bcd_without_hiding_fallback(self):
        write_image(self.volume)
        result, files = self.inspect()
        self.assertEqual(result, 1)
        self.assertEqual(files["EFI/BOOT/BOOTX64.EFI"]["status"], "readable")
        self.assertEqual(files["EFI/Microsoft/Boot/BCD"]["status"], "missing")

    def test_inspect_does_not_report_partial_hash_for_invalid_chain(self):
        write_image(self.volume, chain_tail=5)
        add_bcd(self.volume)
        result, files = self.inspect()
        self.assertEqual(result, 1)
        broken = files["EFI/BOOT/BOOTX64.EFI"]
        self.assertEqual(broken["status"], "invalid")
        self.assertNotIn("sha256", broken)
        self.assertEqual(files["EFI/Microsoft/Boot/BCD"]["status"], "readable")

    def test_inspection_and_extraction_arguments_are_exclusive(self):
        write_image(self.volume)
        for args in (["--inspect", *self.argv],
                     ["--inspect", "--bcd", str(self.volume)],
                     [str(self.volume)]):
            with self.subTest(args=args), redirect_stderr(StringIO()):
                with self.assertRaises(SystemExit) as error:
                    extract_efi_boot.main(args)
                self.assertEqual(error.exception.code, 2)
        self.assertFalse(self.output.exists())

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
