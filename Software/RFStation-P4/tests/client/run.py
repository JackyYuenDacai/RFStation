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
        status = "R0=1 R1=1 MODE=IDLE F0=433000000/250000 F1=915000000/250000"
        self.assertEqual(run(Peer(READY, (status + "\r\n").encode()), "status"), status + "\n")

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

    def test_custom_scan(self):
        peer = Peer(READY, READY, OK, OK, b"SCAN 0 1 0 -82 -82 433920000\n",
                    b"SCAN 0 1 1 -73 -73 433932500\n")
        data = run(peer, "scan --radio 1 --freq 1 433920000 12500 --last 1")
        self.assertEqual(data.splitlines()[1:], [
            "0,1,0,433920000,-82,-82", "0,1,1,433932500,-73,-73",
        ])
        self.assertEqual(peer.writes, [b"FREQ 1 433920000 12500\n", b"SCAN 1 0 1 80 0\n", b"STOP\n"])

    def test_fixed_frequency_scan(self):
        peer = Peer(READY, OK, OK, b"SCAN 0 0 0 -90 -90 960000000\n")
        data = run(peer, "scan --freq 0 960000000 0")
        self.assertEqual(data.splitlines()[1:], ["0,0,0,960000000,-90,-90"])
        self.assertEqual(peer.writes, [b"FREQ 0 960000000 0\n", b"SCAN 0 0 0 80 0\n", b"STOP\n"])

    def test_custom_dual_rx(self):
        peer = Peer(READY, OK, OK, OK, b"RX 1 0 -80 22 868300000\n", b"RX 0 0 -60 11 433920000\n")
        data = run(peer, "rx --radio both --freq 0 433920000 0 --freq 1 868300000 0 --count 2")
        self.assertEqual(data, "RX 1 0 -80 22 868300000\nRX 0 0 -60 11 433920000\n")
        self.assertEqual(peer.writes, [b"FREQ 0 433920000 0\n", b"FREQ 1 868300000 0\n",
                                       b"RX 2 0\n", b"STOP\n"])
        # A non-default radio includes a frequency while the default peer omits it.
        peer = Peer(READY, OK, OK, b"RX 1 2 -90 AB\n", b"RX 0 2 -70 00 915500000\n")
        data = run(peer, "rx --freq 0 915500000 0 --channel 2 --count 2")
        self.assertEqual(data, "RX 1 2 -90 AB\nRX 0 2 -70 00 915500000\n")

    def test_frequency_confirmation(self):
        peer = Peer(READY, OK, b"ERR FREQUENCY\n")
        with self.assertRaisesRegex(ValueError, "ERR FREQUENCY"):
            run(peer, "rx --freq 0 119000000 0 --freq 1 960000000 0")
        self.assertEqual(peer.writes, [b"FREQ 0 119000000 0\n", b"FREQ 1 960000000 0\n"])
        for command, record in (("scan --last 0", b"SCAN 0 0 0 -82 -82\n"),
                                ("scan --last 0", b"SCAN 0 0 0 -82 -82 433920001\n"),
                                ("rx --count 1", b"RX 0 0 -70 11 433000000\n")):
            peer = Peer(READY, OK, OK, record)
            with self.assertRaisesRegex(ValueError, "frequency"):
                run(peer, command + " --freq 0 433920000 0")
            self.assertEqual(peer.writes[-1], b"STOP\n")

    def test_frequency_bounds(self):
        for hz in (119000000, 159000000, 177000000, 319000000,
                   353000000, 479000000, 705000000, 960000000):
            peer = Peer(READY, OK, OK, f"RX 0 0 -70 AB {hz}\n".encode())
            self.assertEqual(run(peer, f"rx --freq 0 {hz} 0 --count 1"), f"RX 0 0 -70 AB {hz}\n")
        for command in ("rx --freq 0 118999999 1", "rx --freq 0 159000001 1",
                        "rx --freq 1 350000000 1", "rx --freq 1 525000000 1",
                        "rx --freq 1 960000001 0", "rx --freq 0 119000000 841000001",
                        "rx --freq 0 433000000 -1", "rx --freq 0 960000000 1 --channel 1",
                        "scan --freq 1 433920000 0", "rx --radio 0 --freq 1 433920000 0",
                        "rx --freq 1 433920000 0 --freq 1 868300000 0",
                        # Both endpoints are valid but the middle channel falls in a gap.
                        "scan --freq 0 159000000 9000000 --last 2"):
            peer = Peer()
            with self.subTest(command=command), self.assertRaises(SystemExit), \
                    contextlib.redirect_stderr(io.StringIO()):
                run(peer, command)
            self.assertEqual(peer.writes, [])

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
