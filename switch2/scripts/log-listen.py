#!/usr/bin/env python3
"""Prints the TachiyomiSY Switch 2 log live.

The console broadcasts every log line over UDP (port 6969) and also sends it
to each address in sdmc:/switch/TachiyomiSY/loghost.txt (one "ip" or
"ip:port" per line) - use that file when broadcasts do not reach this
computer. Usage:

    python3 scripts/log-listen.py [port]

Lines are also appended to ./tachiyomisy-live.log.
"""
import socket
import sys
import time

port = int(sys.argv[1]) if len(sys.argv) > 1 else 6969
sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
if hasattr(socket, "SO_REUSEPORT"):
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEPORT, 1)
sock.bind(("", port))

try:
    probe = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    probe.connect(("192.0.2.1", 9))
    print(f"listening on udp/{port}; this computer is {probe.getsockname()[0]}")
except OSError:
    print(f"listening on udp/{port}")

COLORS = {"[E]": "\033[31m", "[W]": "\033[33m", "[D]": "\033[90m", "[T]": "\033[90m"}
with open("tachiyomisy-live.log", "a", encoding="utf-8") as out:
    out.write(f"\n=== listener started {time.ctime()} ===\n")
    while True:
        data, addr = sock.recvfrom(4096)
        line = data.decode("utf-8", "replace").rstrip("\n")
        out.write(line + "\n")
        out.flush()
        color = next((c for k, c in COLORS.items() if k in line), "")
        print(f"{color}{line}\033[0m" if color else line, flush=True)
