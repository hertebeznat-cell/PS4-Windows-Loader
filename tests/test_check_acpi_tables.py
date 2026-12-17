import contextlib
import io
import os
from pathlib import Path
import struct
import tempfile
import unittest

from tools import check_acpi_tables


def fix_checksum(data, offset, end):
    data[offset] = 0
    data[offset] = (-sum(data[:end])) & 0xFF


def sdt(signature=b"TEST", payload=b"fixture"):
    data = bytearray(struct.pack(
        "<4sIBB6s8sI4sI", signature, 36 + len(payload), 1, 0,
        b"PYTEST", b"SYNTHETC", 1, b"TEST", 1,
    ) + payload)
    fix_checksum(data, 9, len(data))
    return data


def rsdp(revision=2, trailing=b""):
    data = bytearray(struct.pack("<8sB6sBI", b"RSD PTR ", 0, b"PYTEST", revision, 0))
    fix_checksum(data, 8, 20)
    if revision >= 2:
        data.extend(struct.pack("<IQB3x", 36 + len(trailing), 0, 0))
        data.extend(trailing)
        fix_checksum(data, 32, len(data))
    return data


def facs(length=64):
    return struct.pack("<4sI", b"FACS", length) + bytes([17]) * (length - 8)


class AcpiFixtureTests(unittest.TestCase):
    def validate(self, data):
        return check_acpi_tables.validate_fixture(bytes(data))

    def test_sdt_accepts_36_byte_header_and_payload(self):
        for data in (sdt(payload=b""), sdt(), sdt(signature=b"ASF!")):
            with self.subTest(signature=data[:4]):
                name, result = self.validate(data)
                self.assertEqual(name, data[:4].decode("ascii"))
                self.assertEqual(result, "checksum OK")

    def test_sdt_rejects_bad_checksum(self):
        data = sdt()
        data[-1] ^= 1
        with self.assertRaisesRegex(ValueError, "TEST checksum"):
            self.validate(data)

    def test_sdt_rejects_invalid_lengths_even_with_good_checksum(self):
        for length in (30, 42, 44):
            with self.subTest(length=length):
                data = sdt()
                struct.pack_into("<I", data, 4, length)
                fix_checksum(data, 9, len(data))
                with self.assertRaisesRegex(ValueError, "TEST (length|declares)"):
                    self.validate(data)

    def test_rejects_short_header_and_nonprintable_signature(self):
        with self.assertRaisesRegex(ValueError, "truncated"):
            self.validate(b"TEST")
        with self.assertRaisesRegex(ValueError, "invalid SDT signature"):
            self.validate(sdt(signature=b"TE\x00T"))

    def test_legacy_and_extended_rsdp(self):
        self.assertEqual(self.validate(rsdp(0)), ("RSDP", "checksum OK"))
        self.assertEqual(self.validate(rsdp(2)), ("RSDP", "both checksums OK"))
        self.assertEqual(self.validate(rsdp(3, b"future")), ("RSDP", "both checksums OK"))

    def test_rsdp_legacy_checksum_is_independent(self):
        data = rsdp()
        data[8] ^= 1
        fix_checksum(data, 32, len(data))
        with self.assertRaisesRegex(ValueError, "RSDP legacy checksum"):
            self.validate(data)

    def test_rsdp_extended_checksum_covers_extensions(self):
        data = rsdp(3, b"future")
        data[-1] ^= 1
        with self.assertRaisesRegex(ValueError, "RSDP extended checksum"):
            self.validate(data)

    def test_rsdp_rejects_unsupported_revision_and_malformed_lengths(self):
        samples = (
            (rsdp(1), "unsupported RSDP revision"),
            (rsdp(0) + b"x", "RSDP declares 20 bytes"),
            (rsdp(0)[:19], "truncated RSDP"),
            (rsdp(2)[:35], "truncated extended RSDP"),
            (rsdp(2) + b"x", "RSDP declares 36 bytes"),
            (rsdp(3, b"future")[:36], "RSDP declares 42 bytes"),
        )
        for data, error in samples:
            with self.subTest(error=error):
                with self.assertRaisesRegex(ValueError, error):
                    self.validate(data)
        data = rsdp()
        struct.pack_into("<I", data, 20, 35)
        fix_checksum(data, 32, len(data))
        with self.assertRaisesRegex(ValueError, "RSDP length 35"):
            self.validate(data)

    def test_facs_does_not_have_checksum(self):
        for length in (64, 80):
            with self.subTest(length=length):
                self.assertEqual(self.validate(facs(length)), ("FACS", "no checksum defined"))
        with self.assertRaisesRegex(ValueError, "FACS length"):
            self.validate(facs(63))
        with self.assertRaisesRegex(ValueError, "FACS declares"):
            self.validate(facs()[:-1])
        with self.assertRaisesRegex(ValueError, "FACS declares"):
            self.validate(facs() + b"x")

    def test_rejects_oversize_file_before_reading_contents(self):
        with tempfile.TemporaryDirectory() as folder:
            fixture = Path(folder) / "oversize.bin"
            with fixture.open("wb") as stream:
                stream.truncate(check_acpi_tables.MAX_FIXTURE_SIZE + 1)
            with self.assertRaisesRegex(ValueError, "size limit"):
                check_acpi_tables.read_fixture(fixture)

    @unittest.skipUnless(hasattr(os, "mkfifo"), "named pipes unavailable")
    def test_rejects_nonregular_input(self):
        with tempfile.TemporaryDirectory() as folder:
            fifo = Path(folder) / "pipe"
            os.mkfifo(fifo)
            for path in (fifo, Path(folder)):
                with self.subTest(path=path):
                    with self.assertRaisesRegex(ValueError, "regular fixture file"):
                        check_acpi_tables.read_fixture(path)

    def test_cli_checks_other_paths_after_a_failure_without_touching_inputs(self):
        with tempfile.TemporaryDirectory() as folder:
            broken = Path(folder) / "broken.bin"
            good = Path(folder) / "good.bin"
            broken.write_bytes(b"truncated")
            good.write_bytes(facs())
            before = [path.read_bytes() for path in (broken, good)]
            out, err = io.StringIO(), io.StringIO()
            with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
                self.assertEqual(check_acpi_tables.main([str(broken), str(good)]), 1)
                self.assertEqual(check_acpi_tables.main([str(good)]), 0)
            self.assertIn(f"{broken}:", err.getvalue())
            self.assertIn(f"{good}: FACS, 64 bytes, no checksum defined", out.getvalue())
            self.assertEqual([path.read_bytes() for path in (broken, good)], before)


if __name__ == "__main__":
    unittest.main()
