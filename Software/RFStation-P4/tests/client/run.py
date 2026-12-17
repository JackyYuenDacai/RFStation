"""Exercise USB control using a fake serial peer. No pyserial or device required."""

import contextlib
import io
from pathlib import Path
import sys
import unittest
from unittest.mock import MagicMock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
import rfstation


READY = b"RFSTATION READY\r\n"
OK = b"OK\r\n"


class Peer:
    def __init__(self, *lines):
        self.lines = iter(lines)
        self.writes = []

    def reset_input_buffer(self):
        assert not self.writes

    def read_until(self, size):
        part = next(self.lines)
        if isinstance(part, BaseException):
            raise part
        assert len(part) <= size
        return part

    def write(self, data):
        self.writes.append(data)
        return len(data)


def run(peer, command):
    args = rfstation.arguments(["--port", "fake", *command.split()])
    output = io.StringIO()
    rfstation.capture(peer, args, output)
    return output.getvalue()


class ClientTests(unittest.TestCase):
    def test_control_rate(self):
        serial = MagicMock()
        serial.Serial.return_value.__enter__.return_value = Peer(READY, b"R0=1\n")
        with patch.dict(sys.modules, serial=serial), patch.object(
            sys, "argv", ["rfstation.py", "--port", "fake", "status"]
        ), contextlib.redirect_stdout(io.StringIO()):
            rfstation.main()
        self.assertEqual(serial.Serial.call_args.args, ("fake", 230400))

    def test_handshake(self):
        for first in (b"DATA\n", b"RFSTATION READY! \r\n", b"\xff\n", KeyboardInterrupt()):
            peer = Peer(first)
            with self.assertRaises((ValueError, KeyboardInterrupt)):
                run(peer, "scan")
            self.assertEqual(peer.writes, [])
        peer = Peer(b"")
        with patch("rfstation.time.monotonic", side_effect=(0, 1, 4)):
            with self.assertRaises(TimeoutError):
                run(peer, "status")
        self.assertEqual(peer.writes, [])

    def test_status(self):
        peer = Peer(b"RFSTAT", b"ION READY\r\n", READY, b"R0=1 R1=0 MODE=IDLE\r\n")
        self.assertEqual(run(peer, "status"), "R0=1 R1=0 MODE=IDLE\n")
        self.assertEqual(peer.writes, [b"STATUS\n"])

    def test_scan(self):
        peer = Peer(READY, OK, b"SCAN 0 1 2 -66 -66\r\n", b"SCAN 1 1 2 -32768 -66\r\n")
        data = run(peer, "scan --radio 1 --first 2 --last 2 --dwell 20 --sweeps 2 --hold")
        self.assertEqual(data.splitlines(), [
            "sweep,radio,channel,frequency_hz,rssi_dbm,peak_dbm",
            "0,1,2,915500000,-66,-66", "1,1,2,915500000,,-66",
        ])
        self.assertEqual(peer.writes, [b"SCAN 1 2 2 20 1\n", b"STOP\n"])

    def test_rx(self):
        peer = Peer(READY, OK, b"RX 1 0 -97 AABB\r\n", b"RX 0 0 -61 00\r\n")
        self.assertEqual(run(peer, "rx --radio both --channel 0 --count 2"),
                         "RX 1 0 -97 AABB\nRX 0 0 -61 00\n")
        self.assertEqual(peer.writes, [b"RX 2 0\n", b"STOP\n"])

    def test_cleanup(self):
        for record, error in ((b"ERR RADIO\r\n", ValueError),
                              (b"SCAN 0 0 1 -80 -80\n", ValueError),
                              (KeyboardInterrupt(), KeyboardInterrupt)):
            peer = Peer(READY, OK, record)
            with self.assertRaises(error):
                run(peer, "scan")
            self.assertEqual(peer.writes, [b"SCAN 0 0 63 80 0\n", b"STOP\n"])
        peer = Peer(READY, OK, b"")
        with patch("rfstation.time.monotonic", side_effect=(0, 0, 0, 0, 0, 0, 2)):
            with self.assertRaises(TimeoutError):
                run(peer, "rx --timeout 1")
        self.assertEqual(peer.writes, [b"RX 2 0\n", b"STOP\n"])

    def test_bad_arguments(self):
        for command in ("scan --dwell 6", "scan --first 12 --last 11", "rx --timeout nan",
                        "rx --count 0", "rx --channel 64", "tx"):
            with self.assertRaises(SystemExit), contextlib.redirect_stderr(io.StringIO()):
                run(Peer(), command)


if __name__ == "__main__":
    unittest.main()
