import os
from pathlib import Path
import stat
import subprocess
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

from tools import check_smbios


# Detached synthetic fixtures containing no machine identifiers.
LEGACY = bytes.fromhex("5f 53 4d 5f 6c 1f 03 09 0b 00 00 00 00 00 00 00 5f 44 4d 49 5f 4e 17 00 00 00 00 00 03 00 00")
MODERN = bytes.fromhex("5f 53 4d 33 5f ca 18 03 09 00 01 00 80 00 00 00 00 00 00 00 00 00 00 00")
TABLE = bytes.fromhex(
    "80 06 01 00 00 00 41 00 42 00 00 "
    "81 04 02 00 00 00 "
    "7f 04 03 00 00 00"
)


class SmbiosFixturesTests(unittest.TestCase):
    def test_valid_fixtures(self):
        for entry, bits, limit in [(LEGACY, 32, len(TABLE)), (MODERN, 64, 128)]:
            with self.subTest(bits=bits):
                point, count = check_smbios.validate_fixture(entry, TABLE)
                self.assertEqual((bits, 3, 9, limit),
                                 (point.bits, point.major, point.minor, point.table_limit))
                self.assertEqual(3, count)

    def test_entry_boundary_and_checksum(self):
        for entry in (LEGACY, MODERN):
            for cut in range(len(entry)):
                with self.subTest(cut=cut, size=len(entry)), self.assertRaises(ValueError):
                    check_smbios.parse_entry_point(entry[:cut])
            for bad in (entry + b"\0", entry[:-1] + bytes([entry[-1] ^ 1])):
                with self.subTest(size=len(bad)), self.assertRaises(ValueError):
                    check_smbios.parse_entry_point(bad)

    def test_entry_semantics(self):
        for raw, error in [
            ("5f 53 4d 5f ba 1f 03 09 0b 00 00 00 00 00 00 00 5f 44 4d 49 5f 00 17 00 00 00 00 00 03 00 00", "intermediate"),
            ("5f 53 4d 33 5f c9 18 03 09 00 02 00 80 00 00 00 00 00 00 00 00 00 00 00", "revision"),
            ("5f 53 4d 33 5f c9 18 03 09 00 01 01 80 00 00 00 00 00 00 00 00 00 00 00", "reserved"),
        ]:
            with self.subTest(error=error), self.assertRaisesRegex(ValueError, error):
                check_smbios.parse_entry_point(bytes.fromhex(raw))

    def test_legacy_table_length_exact(self):
        for bad in (TABLE[:-1], TABLE + b"\0"):
            with self.subTest(length=len(bad)), self.assertRaisesRegex(ValueError, "length"):
                check_smbios.validate_fixture(LEGACY, bad)

    def test_entry_point_metadata_bounds(self):
        for raw, error in [
            ("5f 53 4d 33 5f 34 18 03 09 00 01 00 16 00 00 00 00 00 00 00 00 00 00 00", "maximum size"),
            ("5f 53 4d 5f 6c 1f 03 09 0b 00 00 00 00 00 00 00 5f 44 4d 49 5f 4f 17 00 00 00 00 00 02 00 00", "exceeds.*count"),
            ("5f 53 4d 5f 6c 1f 03 09 0b 00 00 00 00 00 00 00 5f 44 4d 49 5f 4d 17 00 00 00 00 00 04 00 00", "does not match.*count"),
            ("5f 53 4d 5f 6d 1f 03 09 0a 00 00 00 00 00 00 00 5f 44 4d 49 5f 4e 17 00 00 00 00 00 03 00 00", "maximum structure size"),
        ]:
            with self.subTest(error=error), self.assertRaisesRegex(ValueError, error):
                check_smbios.validate_fixture(bytes.fromhex(raw), TABLE)

    def test_all_short_table_prefixes_fail(self):
        for cut in range(len(TABLE)):
            with self.subTest(cut=cut), self.assertRaises(ValueError):
                check_smbios.validate_fixture(MODERN, TABLE[:cut])

    def test_invalid_records(self):
        bad_records = [
            (bytes.fromhex("80 03 01 00 00 00"), "formatted"),
            (bytes.fromhex("80 ff 01 00 00 00"), "formatted"),
            (TABLE[:-1] + b"!", "double-NUL"),
            (TABLE[:13] + bytes.fromhex("01 00") + TABLE[15:], "repeated.*handle"),
            (TABLE[:-6] + bytes.fromhex("7f 05 03 00 00 00 00"), "end-of-table"),
            (TABLE[:-2] + b"invalid\0\0", "end-of-table"),
            (TABLE[:-6], "no end-of-table"),
            (TABLE + b"\0", "trailing bytes"),
        ]
        for data, error in bad_records:
            with self.subTest(error=error), self.assertRaisesRegex(ValueError, error):
                check_smbios.validate_fixture(MODERN, data)

    def test_reserved_structure_handles(self):
        for entry in (LEGACY, MODERN):
            for offset in (2, len(TABLE) - 4):  # Data and End-of-Table headers.
                with self.subTest(entry=entry[:4], offset=offset):
                    boundary = TABLE[:offset] + bytes.fromhex("ff fe") + TABLE[offset + 2:]
                    _, count = check_smbios.validate_fixture(entry, boundary)
                    self.assertEqual(3, count)

                    for value in (0xFF00, 0xFFFE, 0xFFFF):
                        table = TABLE[:offset] + value.to_bytes(2, "little") + TABLE[offset + 2:]
                        with (self.subTest(value=value),
                              self.assertRaisesRegex(ValueError, "reserved structure handle")):
                            check_smbios.validate_fixture(entry, table)

    def test_local_size_limit(self):
        with patch.object(check_smbios, "MAX_TABLE_BYTES", 16):
            with self.assertRaisesRegex(ValueError, "16-byte fixture limit"):
                check_smbios.validate_fixture(MODERN, TABLE)

    def test_cli_with_real_files(self):
        script = Path(check_smbios.__file__).resolve()
        with tempfile.TemporaryDirectory() as directory:
            ep, table = (Path(directory) / name for name in ("eps.bin", "table.bin"))
            ep.write_bytes(MODERN)
            table.write_bytes(TABLE)
            command = [sys.executable, str(script), str(ep), str(table)]
            success = subprocess.run(command, capture_output=True, text=True, timeout=5)
            self.assertEqual(0, success.returncode, success.stderr)
            self.assertIn("3 records, 23 bytes", success.stdout)
            self.assertEqual("", success.stderr)
            table.write_bytes(TABLE + b"\0")
            failure = subprocess.run(command, capture_output=True, text=True, timeout=5)
            self.assertEqual(1, failure.returncode)
            self.assertIn("trailing bytes", failure.stderr)
            self.assertEqual("", failure.stdout)

    def test_cli_bounded_read(self):
        with tempfile.TemporaryDirectory() as directory:
            fixture = Path(directory) / "fixture.bin"
            fixture.write_bytes(b"12345")
            self.assertEqual(b"12345", check_smbios._read_regular(fixture, 5))
            with self.assertRaisesRegex(ValueError, "exceeds 4 bytes"):
                check_smbios._read_regular(fixture, 4)

    def test_nonregular_path_is_not_opened(self):
        with tempfile.TemporaryDirectory() as directory:
            with patch.object(check_smbios.os, "open",
                              side_effect=AssertionError("nonregular path reached open")) as opener:
                with self.assertRaisesRegex(ValueError, "expected a regular file"):
                    check_smbios._read_regular(Path(directory), 5)
                opener.assert_not_called()

    def test_rechecks_opened_descriptor_and_closes_it_on_rejection(self):
        with tempfile.TemporaryDirectory() as directory:
            fixture = Path(directory) / "fixture.bin"
            fixture.write_bytes(b"abc")
            nonregular = SimpleNamespace(st_mode=stat.S_IFIFO)
            with (patch.object(check_smbios.os, "fstat", return_value=nonregular),
                  patch.object(check_smbios.os, "fdopen") as stream,
                  patch.object(check_smbios.os, "close", wraps=os.close) as closer):
                with self.assertRaisesRegex(ValueError, "expected a regular file"):
                    check_smbios._read_regular(fixture, 5)
                stream.assert_not_called()
                closer.assert_called_once()


if __name__ == "__main__":
    unittest.main()
