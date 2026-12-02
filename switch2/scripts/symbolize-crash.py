#!/usr/bin/env python3
"""Turns a crash report from the console into source locations.

On a crash the app writes sdmc:/switch/TachiyomiSY/logs/crash-<time>.txt
(and last-crash.txt) with the registers and a backtrace as offsets into the
NRO's code ("text+0x1234"). Give it the ELF from the same build:

    python3 scripts/symbolize-crash.py build-s2/tachiyomisy.elf last-crash.txt

Each build's ELF only matches the NRO built with it: keep them together.
"""
import os
import re
import shutil
import subprocess
import sys

if len(sys.argv) != 3:
    print(__doc__.strip())
    sys.exit(2)

elf, report = sys.argv[1], sys.argv[2]
addr2line = shutil.which("aarch64-none-elf-addr2line") or os.path.join(
    os.environ.get("DEVKITPRO", "/opt/devkitpro"), "devkitA64/bin/aarch64-none-elf-addr2line")
nm = addr2line.replace("addr2line", "nm")

# The NRO's .text starts at the ELF's lowest code address (__start__).
base = 0
try:
    syms = subprocess.run([nm, elf], capture_output=True, text=True, check=True).stdout
    for line in syms.splitlines():
        parts = line.split()
        if len(parts) == 3 and parts[2] == "__start__":
            base = int(parts[0], 16)
except Exception as e:  # noqa: BLE001
    print(f"(nm failed: {e}; assuming .text starts at 0)")

text = open(report, encoding="utf-8", errors="replace").read()
offsets = re.findall(r"(#\d+|pc:|lr:).*?text\+0x([0-9a-f]+)", text)
if not offsets:
    print("no text+0x... offsets in the report (the crash was outside the app's code?)")
    print(text)
    sys.exit(1)
print(text.split("backtrace")[0].strip())
print("\nsymbolized:")
for label, off in offsets:
    addr = base + int(off, 16)
    r = subprocess.run([addr2line, "-e", elf, "-f", "-C", "-i", "-p", hex(addr)], capture_output=True, text=True)
    print(f"  {label:4} text+0x{off:<8} {r.stdout.strip()}")
