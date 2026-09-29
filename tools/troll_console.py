#!/usr/bin/env python3
"""Troll Bot: send one console command over USB and print the answer.

    python tools/troll_console.py --port COM5 status
    python tools/troll_console.py --port COM5 --timeout 120 selftest
    python tools/troll_console.py --port COM5 --listen 30        # only read the log

The command is everything after the options. The script prints every line the robot sends
and stops at the line that ends the answer:

    [CON] ok ... / [CON] err ...        for every command
    [SELFTEST] SUMMARY ...              for `selftest` (the run goes on after "[CON] ok")

Exit code: 0 answer complete, 1 the robot answered "[CON] err" or a self-test module FAILed,
2 no answer within the timeout, 3 the port could not be opened.

Needs pyserial (installed together with PlatformIO). Without --port the first port whose
description mentions Espressif / USB JTAG / CP210 / CH34 is used. Close `pio device monitor`
first: a port has one reader.
"""
import argparse
import sys
import time

try:
    import serial
    from serial.tools import list_ports
except ImportError:
    sys.stderr.write("pyserial is missing: pip install pyserial\n")
    sys.exit(3)

BAUD = 115200
HINTS = ("espressif", "usb jtag", "usb serial", "cp210", "ch34", "303a")


def find_port():
    ports = list(list_ports.comports())
    for p in ports:
        text = ("%s %s %s" % (p.device, p.description, p.hwid)).lower()
        if any(h in text for h in HINTS):
            return p.device
    return ports[0].device if ports else None


def open_port(name):
    ser = serial.Serial()
    ser.port = name
    ser.baudrate = BAUD
    ser.timeout = 0.1
    # Do not touch the reset lines: the robot must keep running when the port opens.
    ser.dtr = False
    ser.rts = False
    ser.open()
    return ser


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", help="serial port, e.g. COM5 or /dev/ttyACM0")
    ap.add_argument("--timeout", type=float, default=15.0, help="seconds to wait for the end of the answer")
    ap.add_argument("--listen", type=float, default=0.0, help="send nothing, print the log for this many seconds")
    ap.add_argument("command", nargs="*", help="console command, e.g. selftest touch mic")
    a = ap.parse_args()

    command = " ".join(a.command).strip()
    if not command and a.listen <= 0:
        ap.error("give a command or --listen SECONDS")

    port = a.port or find_port()
    if not port:
        sys.stderr.write("no serial port found, is the robot connected to the USB connector?\n")
        return 3
    try:
        ser = open_port(port)
    except (serial.SerialException, OSError) as e:
        sys.stderr.write("cannot open %s: %s\n" % (port, e))
        return 3

    out = sys.stdout
    if hasattr(out, "reconfigure"):
        out.reconfigure(encoding="utf-8", errors="replace")

    is_selftest = command.lower().startswith("selftest")
    deadline = time.time() + (a.listen if not command else a.timeout)
    code = 2 if command else 0
    failed = False
    buf = b""
    try:
        if command:
            time.sleep(0.2)
            ser.reset_input_buffer()
            ser.write((command + "\n").encode("utf-8"))
            ser.flush()
        while time.time() < deadline:
            chunk = ser.read(256)
            if not chunk:
                continue
            buf += chunk
            while b"\n" in buf:
                raw, buf = buf.split(b"\n", 1)
                line = raw.decode("utf-8", errors="replace").rstrip("\r")
                if not line:
                    continue
                out.write(line + "\n")
                out.flush()
                if not command:
                    continue
                if "[SELFTEST] " in line and " FAIL " in line:
                    failed = True
                if "[CON] err" in line:
                    return 1
                if is_selftest and "[SELFTEST] SUMMARY" in line:
                    return 1 if (failed or "aborted=" in line) else 0
                if not is_selftest and "[CON] ok" in line:
                    return 0
    finally:
        ser.close()
    if code == 2:
        sys.stderr.write("no end of answer within %.0f s\n" % a.timeout)
    return code


if __name__ == "__main__":
    sys.exit(main())
