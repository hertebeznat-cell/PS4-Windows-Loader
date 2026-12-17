#!/usr/bin/env python3
"""Find space for an exact 300 GB interval in a synthetic byte-range map.

Read JSON from stdin: {"usable": [start, end], "occupied": [[start, end], ...]}.
All ranges are half-open in bytes; the start of the proposed range is aligned
to 1 MiB. The simulator does not inspect disks, write partition tables, resize
existing partitions, or check whether an operating system can be installed.
"""

import argparse
import json
import sys


INSTALL_BYTES = 300_000_000_000
ALIGNMENT_BYTES = 1024 * 1024
MAX_INPUT_CHARS = 1024 * 1024
MAX_BYTE_OFFSET = 2**64 - 1


def byte_range(value, name):
    """Validate a half-open range within the simulator's byte-coordinate domain."""
    if not isinstance(value, (tuple, list)) or len(value) != 2:
        raise ValueError(f"{name} must be a pair of integer byte offsets")
    start, end = value
    if type(start) is not int or type(end) is not int:
        raise ValueError(f"{name} offsets must be integers")
    if not 0 <= start < end <= MAX_BYTE_OFFSET:
        raise ValueError(f"{name} must be a nonempty nonnegative byte range")
    return start, end


def plan_install(usable, occupied):
    """Return the earliest aligned 300 GB interval outside every occupied range."""
    lower, upper = byte_range(usable, "usable")
    if not isinstance(occupied, (tuple, list)):
        raise ValueError("occupied must be an array of ranges")
    ranges = sorted(byte_range(interval, f"occupied[{index}]")
                    for index, interval in enumerate(occupied))
    previous_end = lower
    for start, end in ranges:
        if start < lower or end > upper:
            raise ValueError("occupied range is outside the usable interval")
        if start < previous_end:
            raise ValueError("occupied ranges overlap")
        previous_end = end

    cursor = lower
    # The zero-size sentinel represents the usable interval's upper bound.
    for next_start, next_end in [*ranges, (upper, upper)]:
        aligned = ((cursor + ALIGNMENT_BYTES - 1) // ALIGNMENT_BYTES) * ALIGNMENT_BYTES
        if next_start - aligned >= INSTALL_BYTES:
            return aligned, aligned + INSTALL_BYTES
        cursor = next_end
    raise ValueError("no aligned contiguous 300 GB extent fits the synthetic map")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.parse_args(argv)
    try:
        raw = sys.stdin.read(MAX_INPUT_CHARS + 1)
        if len(raw) > MAX_INPUT_CHARS:
            raise ValueError("synthetic map exceeds the input limit")
        fixture = json.loads(raw)
        if not isinstance(fixture, dict) or set(fixture) != {"usable", "occupied"}:
            raise ValueError("expected a JSON object with usable and occupied ranges")
        start, end = plan_install(fixture["usable"], fixture["occupied"])
    except (OSError, ValueError, RecursionError) as error:
        print(f"{parser.prog}: {error}", file=sys.stderr)
        return 1
    print(json.dumps({"simulated": True, "start_byte": start, "end_exclusive_byte": end,
                      "size_bytes": INSTALL_BYTES, "start_alignment_bytes": ALIGNMENT_BYTES}))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
