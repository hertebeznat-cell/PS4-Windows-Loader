#!/usr/bin/env python3
"""Check lengths and checksums of synthetic ACPI fixtures, one table per file.

Supports RSDP, FACS, and tables with a common SDT header (ACPI 6.6 §5.2).
Does not inspect firmware, follow addresses, interpret AML, or validate a
platform's table set. A pass establishes only these file-level checks.
"""

import argparse
import os
from pathlib import Path
import stat
import struct
import sys


RSDP_SIGNATURE = b"RSD PTR "
RSDP_V1_SIZE = 20
RSDP_EXTENDED_MIN_SIZE = 36
SDT_HEADER_SIZE = 36
FACS_MIN_SIZE = 64
MAX_FIXTURE_SIZE = 16 * 1024 * 1024


def check_length(data, length, minimum, name):
    if length < minimum:
        raise ValueError(f"{name} length {length} is below {minimum}")
    if length != len(data):
        raise ValueError(f"{name} declares {length} bytes; file has {len(data)}")


def check_checksum(data, name):
    if sum(data) & 0xFF:
        raise ValueError(f"{name} checksum mismatch")


def validate_fixture(data):
    """Return (display signature, checksum status) or raise ValueError."""
    if len(data) > MAX_FIXTURE_SIZE:
        raise ValueError("fixture exceeds the 16 MiB size limit")

    if data.startswith(RSDP_SIGNATURE):
        if len(data) < RSDP_V1_SIZE:
            raise ValueError("truncated RSDP header")
        revision = data[15]
        if revision == 0:
            check_length(data, RSDP_V1_SIZE, RSDP_V1_SIZE, "RSDP")
        elif revision >= 2:
            if len(data) < RSDP_EXTENDED_MIN_SIZE:
                raise ValueError("truncated extended RSDP header")
            length, = struct.unpack_from("<I", data, 20)
            check_length(data, length, RSDP_EXTENDED_MIN_SIZE, "RSDP")
        else:
            raise ValueError(f"unsupported RSDP revision {revision}")
        check_checksum(data[:RSDP_V1_SIZE], "RSDP legacy")
        if revision >= 2:
            check_checksum(data, "RSDP extended")
        return "RSDP", "checksum OK" if revision == 0 else "both checksums OK"

    if len(data) < 8:
        raise ValueError("truncated ACPI signature or length")
    length, = struct.unpack_from("<I", data, 4)
    if data.startswith(b"FACS"):
        check_length(data, length, FACS_MIN_SIZE, "FACS")
        return "FACS", "no checksum defined"

    signature = data[:4]
    if any(not 0x20 <= byte <= 0x7E for byte in signature):
        raise ValueError("invalid SDT signature")
    name = signature.decode("ascii")
    check_length(data, length, SDT_HEADER_SIZE, name)
    check_checksum(data, name)
    return name, "checksum OK"


def read_fixture(path):
    if not stat.S_ISREG(path.stat().st_mode):
        raise ValueError("input must be a regular fixture file")
    flags = os.O_RDONLY | getattr(os, "O_NONBLOCK", 0) | getattr(os, "O_BINARY", 0)
    with os.fdopen(os.open(path, flags), "rb") as stream:
        details = os.fstat(stream.fileno())
        if not stat.S_ISREG(details.st_mode):
            raise ValueError("input must be a regular fixture file")
        if details.st_size > MAX_FIXTURE_SIZE:
            raise ValueError("fixture exceeds the 16 MiB size limit")
        data = stream.read(details.st_size + 1)
        if len(data) != details.st_size:
            raise ValueError("fixture size changed while reading")
        return data


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("fixture", type=Path, nargs="+", help="regular standalone fixture file")
    args = parser.parse_args(argv)
    status = 0
    for fixture in args.fixture:
        try:
            data = read_fixture(fixture)
            name, result = validate_fixture(data)
        except (OSError, ValueError) as error:
            print(f"{fixture}: {error}", file=sys.stderr)
            status = 1
        else:
            print(f"{fixture}: {name}, {len(data)} bytes, {result}")
    return status


if __name__ == "__main__":
    raise SystemExit(main())
