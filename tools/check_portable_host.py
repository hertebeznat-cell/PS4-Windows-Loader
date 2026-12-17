#!/usr/bin/env python3
"""Run portable host tests without a console SDK or hardware.

Default: PE, HID, GPT and FAT32. Device Path, framebuffer, ACPI and
SMBIOS are opt-in and require their matching portable sources and tests.
Example: python3 tools/check_portable_host.py --suite acpi --suite smbios
Repeat --suite to select multiple suites. Use --sanitize for C checks.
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
C_SUITES = {
    # Entries list one implementation, one test, then their header dependencies.
    "pe": ("loader/src/main.c", "tests/test_pe.c",
           "loader/include/pwl.h"),
    "hid": ("loader/src/usb_boot_keyboard.c", "tests/test_usb_boot_keyboard.c",
            "loader/include/pwl.h", "loader/include/pwl_usb_boot_keyboard.h"),
    "device-path": ("loader/src/pwl_uefi_device_path.c",
                    "tests/test_uefi_device_path.c",
                    "loader/include/pwl_uefi_device_path.h"),
    "framebuffer": ("loader/src/pwl_framebuffer.c", "tests/test_pwl_framebuffer.c",
                    "loader/include/pwl_framebuffer.h", "loader/include/pwl.h"),
}
PY_SUITES = {
    # Entries list the test first, then its Python dependencies.
    "gpt": ("tests/test_export_esp.py", "tools/export_esp.py"),
    "fat32": ("tests/test_extract_efi_boot.py", "tools/extract_efi_boot.py",
              "tools/export_esp.py"),
    "acpi": ("tests/test_check_acpi_tables.py", "tools/check_acpi_tables.py"),
    "smbios": ("tests/test_check_smbios.py", "tools/check_smbios.py"),
}
DEFAULT_SUITES = ("pe", "hid", "gpt", "fat32")


def stage(work, selected):
    staged = set()
    for name in selected:
        files = C_SUITES[name] if name in C_SUITES else PY_SUITES[name]
        for relative in files:
            if relative in staged:
                continue
            source = ROOT / relative
            if not source.is_file():
                raise FileNotFoundError(f"{name}: required regular file is missing: {relative}")
            if source.resolve() != source:
                raise OSError(f"{name}: symlinked source is not allowed: {relative}")
            dest = work / relative
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(source, dest)
            staged.add(relative)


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
    parser.add_argument("--suite", action="append", choices=(*C_SUITES, *PY_SUITES),
                        help="run only the named suite (repeatable); default: PE, HID, GPT, FAT32")
    args = parser.parse_args()
    selected = dict.fromkeys(args.suite or DEFAULT_SUITES)
    flags = ["-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic", "-UNDEBUG"]
    if args.sanitize:
        flags += ["-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                  "-fno-omit-frame-pointer"]
    with tempfile.TemporaryDirectory(prefix="pwl-host-") as directory:
        work = Path(directory)
        stage(work, selected)
        modules = []
        for name in selected:
            if name in PY_SUITES:
                test = PY_SUITES[name][0]
                modules.append(test[:-3].replace("/", "."))
                continue
            source, test, *_ = C_SUITES[name]
            exe = work / name
            subprocess.run([args.cc, *flags, "-Iloader/include", source, test,
                            "-o", str(exe)], cwd=work, check=True)
            subprocess.run([str(exe)], cwd=work, check=True)
        if modules:
            subprocess.run([sys.executable, "-I", "-S", "-B", "-c", PY_DRIVER,
                            *modules], cwd=work, check=True)
    print("Portable host suites passed: " + ", ".join(selected))


if __name__ == "__main__":
    try:
        main()
    except (OSError, subprocess.CalledProcessError) as error:
        sys.exit(f"Portable host tests failed: {error}")
