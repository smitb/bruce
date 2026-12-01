#!/usr/bin/env python3
"""Capture the ornament's serial log, optionally sending console commands.

Runs inside the ESP-IDF container (it has pyserial):

    tools/idf shell -c "python tools/devlog.py -t 20 p"   # play, log 20 s
    tools/idf shell -c "python tools/devlog.py --reset"   # reboot, log boot
    tools/idf shell -c "python tools/devlog.py --reset -t 20 p@6 s@9"  # timed commands

Commands (single characters, see console_task in main/main.c):
    p = play, s = stop, m = random/sequential, 0-9 = volume 0-90 %, f = volume 100 %,
    U / N = enter / leave upload mode, L / E / A = SD library list / export / activate
"""
import argparse
import sys
import time

import serial

ap = argparse.ArgumentParser()
ap.add_argument("commands", nargs="*", help="console commands to send, e.g. p or p@6 (at 6 s)")
ap.add_argument("-p", "--port", default="/dev/ttyACM0")
ap.add_argument("-t", "--time", type=float, default=15, help="seconds to capture")
ap.add_argument("--reset", action="store_true", help="reset the board first")
ap.add_argument("--delay", type=float, default=1.0, help="seconds before sending commands")
args = ap.parse_args()


def open_port():
    s = serial.Serial()
    s.port, s.baudrate, s.timeout = args.port, 115200, 0.1
    s.dtr = s.rts = False
    s.open()
    return s


s = open_port()
if args.reset:
    s.rts = True
    time.sleep(0.1)
    s.rts = False

start = time.time()
pending = []
for c in args.commands:
    cmd, _, at = c.partition("@")
    pending.append((float(at) if at else args.delay, cmd))
pending.sort(key=lambda x: x[0])
while time.time() - start < args.time:
    if pending and time.time() - start >= pending[0][0]:
        cmd = pending.pop(0)[1]
        s.write(cmd.encode())
        print(f"\n>>> sent '{cmd}'", flush=True)
    try:
        data = s.read(4096)
    except serial.SerialException:
        # USB re-enumerates after a reset; reopen the port.
        time.sleep(0.5)
        try:
            s = open_port()
        except serial.SerialException:
            pass
        continue
    if data:
        sys.stdout.write(data.decode(errors="replace"))
        sys.stdout.flush()
