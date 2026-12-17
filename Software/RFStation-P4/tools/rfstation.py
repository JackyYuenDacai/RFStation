"""Capture RFStation scans and tagged packets from the USB control screen."""

import argparse
import csv
import math
import re
import sys
import time

GREETING = "RFSTATION READY"
CONTROL_BAUD = 230400  # Firmware disables raw bridging at this CDC line rate.


def arguments(argv):
    parser = argparse.ArgumentParser(
        description="Select USB control on RFStation and stay on that screen. "
                    "The client waits up to 3 seconds for RFSTATION READY before sending anything. "
                    "Send & Recv treats USB bytes as radio data.",
        epilog="Requires pyserial. Example: python tools/rfstation.py --port COM6 scan > sweep.csv",
    )
    parser.add_argument("--port", required=True, help="RFStation CDC port, e.g. COM6 or /dev/ttyACM0")
    modes = parser.add_subparsers(dest="mode", required=True)
    modes.add_parser("status", help="print radio, transfer and storage status")
    scan = modes.add_parser("scan", help="write complete sweeps as CSV to stdout")
    scan.add_argument("--radio", type=int, choices=(0, 1), default=0)
    scan.add_argument("--first", type=int, default=0, help="first channel, default 0")
    scan.add_argument("--last", type=int, default=63, help="last channel, default 63")
    scan.add_argument("--dwell", type=int, default=80, help="5 to 1000 ms in steps of 5, default 80")
    scan.add_argument("--sweeps", type=int, default=1, help="number of sweeps, default 1")
    scan.add_argument("--hold", action="store_true", help="hold each channel's peak across sweeps")
    rx = modes.add_parser("rx", help="print RX lines with radio, channel, dBm and hexadecimal payload")
    rx.add_argument("--radio", choices=("0", "1", "both"), default="both")
    rx.add_argument("--channel", type=int, default=0, help="channel 0 to 63, default 0")
    rx.add_argument("--count", type=int, help="stop after this many packets, default until Ctrl+C")
    rx.add_argument("--timeout", type=float, help="fail after this many seconds without a packet")
    args = parser.parse_args(argv)
    if args.mode == "scan":
        if not 0 <= args.first <= args.last <= 63 or args.sweeps < 1:
            scan.error("require 0 <= first <= last <= 63 and at least one sweep")
        if not 5 <= args.dwell <= 1000 or args.dwell % 5:
            scan.error("dwell must be 5 to 1000 ms in steps of 5")
    if args.mode == "rx":
        if not 0 <= args.channel <= 63 or (args.count is not None and args.count < 1):
            rx.error("require channel 0 to 63 and a positive count")
        if args.timeout is not None and (not math.isfinite(args.timeout) or args.timeout <= 0):
            rx.error("timeout must be positive and finite")
    return args


def send(port, command):
    data = (command + "\n").encode("ascii")
    if port.write(data) != len(data):
        raise OSError("Incomplete command write")


def receive(port, timeout=3, *, skip_greeting=False):
    deadline = None if timeout is None else time.monotonic() + timeout
    line = bytearray()
    while True:
        if deadline is not None and time.monotonic() >= deadline:
            raise TimeoutError("Timed out waiting for RFStation")
        if len(line) >= 512:
            raise ValueError("Oversized response")
        line.extend(port.read_until(size=512 - len(line)))
        if not line.endswith(b"\n"):
            continue
        text = line.decode("ascii").removesuffix("\n").removesuffix("\r")
        if skip_greeting and text == GREETING:
            line.clear()
            continue
        if text.startswith("ERR "):
            raise ValueError(text)
        return text


def write_scan(port, args, output):
    writer = csv.writer(output, lineterminator="\n")
    writer.writerow(("sweep", "radio", "channel", "frequency_hz", "rssi_dbm", "peak_dbm"))
    base = (433_000_000, 915_000_000)[args.radio]
    for sweep in range(args.sweeps):
        for channel in range(args.first, args.last + 1):
            fields = receive(port).split()
            if len(fields) != 6 or fields[0] != "SCAN":
                raise ValueError("Expected a scan record")
            seq, radio, ch, live, peak = map(int, fields[1:])
            if (seq, radio, ch) != (sweep, args.radio, channel):
                raise ValueError(f"Missing or out-of-order scan data at sweep {sweep}, channel {channel}")
            writer.writerow((seq, radio, ch, base + ch * 250_000,
                             "" if live == -32768 else live, "" if peak == -32768 else peak))
        output.flush()


def capture(port, args, output):
    port.reset_input_buffer()
    if receive(port) != GREETING:
        raise ValueError("Select USB control on RFStation and reopen the port")
    if args.mode == "status":
        send(port, "STATUS")
        line = receive(port, skip_greeting=True)
        if not line.startswith("R0="):
            raise ValueError("Expected a status report")
        print(line, file=output)
        return

    if args.mode == "scan":
        command = f"SCAN {args.radio} {args.first} {args.last} {args.dwell} {int(args.hold)}"
    else:
        command = f"RX {2 if args.radio == 'both' else args.radio} {args.channel}"
    try:
        send(port, command)
        if receive(port, skip_greeting=True) != "OK":
            raise ValueError("Expected OK from RFStation")
        if args.mode == "scan":
            write_scan(port, args, output)
        else:
            count = 0
            while count != args.count:
                line = receive(port, args.timeout)
                match = re.fullmatch(r"RX ([01]) (\d+) -?\d+ (?:[0-9A-F]{2}){1,63}", line)
                if (not match or args.radio not in ("both", match[1]) or
                        int(match[2]) != args.channel):
                    raise ValueError("Unexpected RX record")
                print(line, file=output, flush=True)
                count += 1
    finally:
        send(port, "STOP")


def main():
    args = arguments(sys.argv[1:])
    try:
        import serial
    except ImportError:
        sys.exit("Install pyserial with python -m pip install pyserial")
    try:
        with serial.Serial(args.port, CONTROL_BAUD, timeout=0.2, write_timeout=2) as port:
            capture(port, args, sys.stdout)
    except KeyboardInterrupt:
        sys.exit(130)
    except (OSError, ValueError) as exc:
        sys.exit(f"RFStation: {exc}")


if __name__ == "__main__":
    main()
