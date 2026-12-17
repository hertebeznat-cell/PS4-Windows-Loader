#!/usr/bin/env python3
"""Run the portable PE/HID and GPT/FAT32 suites with a native C11 compiler.

Usage: python3 tools/check_portable_host.py [--cc clang] [--sanitize]
Works on a POSIX host with Python 3 and a GCC/Clang-compatible compiler.
Only explicitly listed sources are staged. No SDK, firmware, physical disk,
target binary or USB device is required, and no artifacts enter the checkout.
"""

import argparse
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


ROOT = Path(__file__).resolve().parents[1]
HEADERS = ("loader/include/pwl.h", "loader/include/pwl_usb_boot_keyboard.h")
C_SUITES = (
    ("pe", "loader/src/main.c", "tests/test_pe.c"),
    ("hid", "loader/src/usb_boot_keyboard.c", "tests/test_usb_boot_keyboard.c"),
)
PY_SOURCES = ("tools/export_esp.py", "tools/extract_efi_boot.py")
PY_TESTS = ("tests/test_export_esp.py", "tests/test_extract_efi_boot.py")


def stage(work):
    files = [*HEADERS, *PY_SOURCES, *PY_TESTS]
    for _, source, test in C_SUITES:
        files.extend((source, test))
    for relative in files:
        dest = work / relative
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(ROOT / relative, dest)


# -I -S keeps PYTHONPATH, user/site packages, and checkout startup hooks out.
# The temporary tree contains just the listed Python modules.
PY_DRIVER = """
import os, sys, unittest
sys.path.insert(0, os.getcwd())
suite = unittest.TestSuite()
for module in sys.argv[1:]:
    tests = unittest.defaultTestLoader.loadTestsFromName(module)
    if not tests.countTestCases():
        raise SystemExit("empty suite: " + module)
    suite.addTests(tests)
raise SystemExit(not unittest.TextTestRunner(verbosity=2).run(suite).wasSuccessful())
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default="cc", help="native GCC/Clang-compatible compiler")
    parser.add_argument("--sanitize", action="store_true", help="enable address and UB checks")
    args = parser.parse_args()
    flags = ["-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic", "-UNDEBUG"]
    if args.sanitize:
        flags += ["-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                  "-fno-omit-frame-pointer"]
    with tempfile.TemporaryDirectory(prefix="pwl-host-") as directory:
        work = Path(directory)
        stage(work)
        for name, source, test in C_SUITES:
            exe = work / name
            subprocess.run([args.cc, *flags, "-Iloader/include", source, test,
                            "-o", str(exe)], cwd=work, check=True)
            subprocess.run([str(exe)], cwd=work, check=True)
        modules = [path[:-3].replace("/", ".") for path in PY_TESTS]
        subprocess.run([sys.executable, "-I", "-S", "-B", "-c", PY_DRIVER,
                        *modules], cwd=work, check=True)
    print("Portable host suites passed (PE, HID, GPT, FAT32).")


if __name__ == "__main__":
    try:
        main()
    except (OSError, subprocess.CalledProcessError) as error:
        sys.exit(f"Portable host tests failed: {error}")
