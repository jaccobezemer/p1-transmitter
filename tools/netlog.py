#!/usr/bin/env python3
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.
"""Read the p1-transmitter log over the network (TCP port 23) and reconnect automatically.

    python tools/netlog.py                  # p1-transmitter.local
    python tools/netlog.py 192.168.3.192    # or an IP address / other hostname
    python tools/netlog.py p1-transmitter.local --elf build/p1_transmitter.elf

On connect you first get the buffered history (about 8 KB, boot messages included, and after a
crash also the lines from before the crash), then live output. Stop with Ctrl+C.

Crash lines ("Backtrace:", "PC 0x...") are translated into function + file:line with addr2line
from the ESP-IDF toolchain. The ELF defaults to build/*.elf next to this script; it must be the
build of the firmware that crashed.
"""
import argparse
import glob
import os
import re
import shutil
import socket
import subprocess
import sys
import time

ADDR_RE = re.compile(r"0x4[0-9a-fA-F]{7}")
ANSI_RE = re.compile(r"\x1b\[[0-9;]*m")


def find_addr2line() -> str | None:
    exe = "xtensa-esp32s2-elf-addr2line"
    found = shutil.which(exe)
    if found:
        return found
    home = os.path.expanduser("~")
    pattern = os.path.join(home, ".espressif", "tools", "xtensa-esp-elf", "*", "xtensa-esp-elf", "bin", exe + "*")
    hits = sorted(glob.glob(pattern))
    return hits[-1] if hits else None


def default_elf() -> str | None:
    build = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "build")
    hits = [p for p in glob.glob(os.path.join(build, "*.elf")) if "bootloader" not in p]
    return os.path.normpath(hits[0]) if hits else None


def decode(line: str, addr2line: str, elf: str) -> list[str]:
    plain = ANSI_RE.sub("", line)
    if "Backtrace:" not in plain and "PC 0x" not in plain:
        return []
    addrs = ADDR_RE.findall(plain)
    if not addrs:
        return []
    try:
        r = subprocess.run([addr2line, "-pfiaC", "-e", elf, *addrs], capture_output=True, text=True, timeout=10)
    except (OSError, subprocess.TimeoutExpired) as e:
        return [f"    (addr2line mislukt: {e})"]
    return ["    " + l for l in r.stdout.splitlines() if l.strip()]


def main() -> None:
    ap = argparse.ArgumentParser(description="p1-transmitter netwerklog")
    ap.add_argument("host", nargs="?", default="p1-transmitter.local")
    ap.add_argument("port", nargs="?", type=int, default=23)
    ap.add_argument("--elf", help="ELF van de firmware (standaard build/*.elf)")
    args = ap.parse_args()

    if sys.platform == "win32":
        os.system("")  # let the Windows console understand the ANSI colours in the log
    elf = args.elf or default_elf()
    addr2line = find_addr2line()
    if elf and addr2line and os.path.exists(elf):
        print(f"--- crash-adressen worden vertaald met {os.path.basename(elf)} ---", flush=True)
    else:
        elf = None
        print("--- geen ELF of addr2line gevonden: crash-adressen worden niet vertaald ---", flush=True)

    while True:
        try:
            with socket.create_connection((args.host, args.port), timeout=5) as s:
                # short timeout: on Windows a blocking recv() never sees Ctrl+C
                s.settimeout(0.5)
                print(f"--- verbonden met {args.host}:{args.port} ---", flush=True)
                pending = ""
                while True:
                    try:
                        data = s.recv(4096)
                    except socket.timeout:
                        continue
                    if not data:
                        break
                    pending += data.decode("utf-8", errors="replace").replace("\r\n", "\n")
                    *lines, pending = pending.split("\n")
                    for line in lines:
                        print(line, flush=True)
                        if elf:
                            for extra in decode(line, addr2line, elf):
                                print(extra, flush=True)
                if pending:
                    print(pending, flush=True)
            print("--- verbinding verbroken, opnieuw proberen ---", flush=True)
        except KeyboardInterrupt:
            return
        except OSError as e:
            print(f"--- {args.host}:{args.port} niet bereikbaar ({e}), opnieuw over 3 s ---", flush=True)
        try:
            time.sleep(3)
        except KeyboardInterrupt:
            return


if __name__ == "__main__":
    main()
