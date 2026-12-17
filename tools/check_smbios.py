"""Check detached SMBIOS fixture files without accessing firmware.

Framing only (DMTF DSP0134 sections 5.2, 6.1 and 7.49). Supports the
standard 31-byte 32-bit and 24-byte 64-bit entry points. The table fixture
must end exactly after the Type 127 record; no image padding is accepted.
Physical addresses, string contents and type-specific fields are ignored.
Reference: https://www.dmtf.org/sites/default/files/standards/documents/DSP0134_3.9.0.pdf
"""

import argparse
import os
from pathlib import Path
import stat
import struct
import sys
from typing import NamedTuple


MAX_TABLE_BYTES = 16 * 1024 * 1024  # Local fixture-tool limit, not a format limit.
END_OF_TABLE = 127
HEADER_BYTES = 4
MAX_STRUCTURE_HANDLE = 0xFEFF  # DSP0134 6.1.2, SMBIOS 2.1 and later.


class EntryPoint(NamedTuple):
    bits: int
    major: int
    minor: int
    table_limit: int
    record_count: int | None = None
    record_limit: int | None = None


def parse_entry_point(data: bytes) -> EntryPoint:
    """Parse one complete detached 32-bit or 64-bit entry point."""
    if data.startswith(b"_SM3_"):
        if len(data) != 0x18 or data[6] != 0x18:
            raise ValueError("invalid 64-bit entry-point length")
        if sum(data) & 0xFF:
            raise ValueError("invalid 64-bit entry-point checksum")
        if data[10] != 1 or data[11] != 0:
            raise ValueError("unsupported 64-bit entry-point revision or reserved byte")
        if data[7] < 3:
            raise ValueError("unsupported 64-bit entry-point SMBIOS version")
        table_limit, = struct.unpack_from("<I", data, 0x0C)
        return EntryPoint(64, data[7], data[8], table_limit)

    if data.startswith(b"_SM_"):
        if len(data) != 0x1F or data[5] != 0x1F:
            raise ValueError("invalid 32-bit entry-point length")
        if sum(data) & 0xFF:
            raise ValueError("invalid 32-bit entry-point checksum")
        if data[0x10:0x15] != b"_DMI_" or sum(data[0x10:0x1F]) & 0xFF:
            raise ValueError("invalid 32-bit intermediate anchor or checksum")
        if any(data[0x0A:0x10]):
            raise ValueError("unsupported 32-bit entry-point revision or reserved bytes")
        if (data[6], data[7]) < (2, 2):
            raise ValueError("the fixture format requires SMBIOS 2.2 or newer")
        table_limit, = struct.unpack_from("<H", data, 0x16)
        record_count, = struct.unpack_from("<H", data, 0x1C)
        record_limit, = struct.unpack_from("<H", data, 0x08)
        return EntryPoint(32, data[6], data[7], table_limit, record_count, record_limit)

    raise ValueError("unrecognized SMBIOS entry-point anchor")


def validate_fixture(data: bytes, table: bytes) -> tuple[EntryPoint, int]:
    """Return entry-point metadata and record count for a valid fixture."""
    point = parse_entry_point(data)
    if len(table) > MAX_TABLE_BYTES:
        raise ValueError(f"structure table exceeds the {MAX_TABLE_BYTES}-byte fixture limit")
    if len(table) < HEADER_BYTES + 2:
        raise ValueError("truncated structure table")
    if point.bits == 32 and len(table) != point.table_limit:
        raise ValueError("structure table does not match the entry-point length")
    if point.bits == 64 and len(table) > point.table_limit:
        raise ValueError("structure table exceeds the entry-point maximum size")

    handles = set()
    offset = 0
    while offset < len(table):
        if len(table) - offset < HEADER_BYTES:
            raise ValueError(f"truncated structure header at offset {offset}")
        kind, length, handle = struct.unpack_from("<BBH", table, offset)
        if length < HEADER_BYTES or length > len(table) - offset:
            raise ValueError(f"invalid formatted structure length at offset {offset}")
        if handle > MAX_STRUCTURE_HANDLE:
            raise ValueError(f"reserved structure handle 0x{handle:04x} at offset {offset}")
        strings_offset = offset + length
        end = table.find(b"\0\0", strings_offset)
        if end < 0:
            raise ValueError(f"missing double-NUL terminator at offset {offset}")
        next_offset = end + 2
        if handle in handles:
            raise ValueError(f"repeated structure handle at offset {offset}")
        handles.add(handle)

        if point.record_limit is not None and next_offset - offset > point.record_limit:
            raise ValueError(f"structure at offset {offset} exceeds maximum structure size")
        if point.record_count is not None and len(handles) > point.record_count:
            raise ValueError("structure count exceeds the entry-point count")

        if kind == END_OF_TABLE:
            if length != HEADER_BYTES or end != strings_offset:
                raise ValueError("invalid end-of-table structure")
            if next_offset != len(table):
                raise ValueError("trailing bytes after end-of-table structure")
            if point.record_count is not None and len(handles) != point.record_count:
                raise ValueError("structure count does not match the entry-point count")
            return point, len(handles)
        offset = next_offset

    raise ValueError("no end-of-table structure")


def _read_regular(path: Path, limit: int) -> bytes:
    if not stat.S_ISREG(path.stat().st_mode):
        raise ValueError(f"{path}: expected a regular file")
    flags = os.O_RDONLY | getattr(os, "O_NONBLOCK", 0) | getattr(os, "O_BINARY", 0)
    fd = os.open(path, flags)
    try:
        # The path may have changed between stat and open.
        if not stat.S_ISREG(os.fstat(fd).st_mode):
            raise ValueError(f"{path}: expected a regular file")
        with os.fdopen(fd, "rb", closefd=False) as source:
            data = source.read(limit + 1)
    finally:
        os.close(fd)
    if len(data) > limit:
        raise ValueError(f"{path}: exceeds {limit} bytes")
    return data


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Check detached SMBIOS fixture files.")
    parser.add_argument("entry_point", type=Path, help="binary SMBIOS entry-point fixture")
    parser.add_argument("table", type=Path, help="binary SMBIOS structure-table fixture")
    args = parser.parse_args(argv)
    try:
        table = _read_regular(args.table, MAX_TABLE_BYTES)
        point, count = validate_fixture(_read_regular(args.entry_point, 0x1F), table)
    except (OSError, ValueError) as error:
        print(f"SMBIOS fixture: {error}", file=sys.stderr)
        return 1
    print(f"SMBIOS {point.major}.{point.minor} ({point.bits}-bit entry point): "
          f"{count} records, {len(table)} bytes")
    return 0


if __name__ == "__main__":
    sys.exit(main())
