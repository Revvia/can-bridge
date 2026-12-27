"""Run with: python3 -m unittest discover tools"""

import subprocess
import sys
import unittest
from pathlib import Path

SCRIPT = Path(__file__).with_name("ble2candump.py")

# The same bytes as in test/test_frames/test_main.cpp
PACKET = bytes.fromhex(
    "c104000000000700000040420f0000000000"
    "000001ff0301"
    "020182785634120102"
    "010044ff07"
    "01002ffe030102030405060708"
)
LINES = """\
(0000000001.000000) can0 3FF#01
(0000000001.000258) can0 12345678#0102
(0000000001.000259) can0 7FF#R4
(0000000001.000260) can0 3FE#0102030405060708_F
"""


def run(recording):
    return subprocess.run(
        [sys.executable, SCRIPT], input=recording, capture_output=True
    )


class Ble2CandumpTest(unittest.TestCase):
    def test_bytes(self):
        result = run(PACKET)
        self.assertEqual(result.stdout.decode(), LINES)
        self.assertEqual(result.returncode, 0)

    def test_hex_text(self):
        for separator in ("", " ", "-", ":"):
            text = f"12:34:56.789 value: (0x) {PACKET.hex(separator) if separator else PACKET.hex()} end\n"
            self.assertEqual(run(text.encode()).stdout.decode(), LINES)

        self.assertEqual(run(f"0x{PACKET.hex()}".encode()).stdout.decode(), LINES)

    def test_other_text(self):
        status = "01 " * 38
        text = f"{status}\n{PACKET.hex(' ')}\nnothing here\n"
        self.assertEqual(run(text.encode()).stdout.decode(), LINES)

    def test_missing_frames(self):
        later = PACKET[:2] + b"\x09" + PACKET[3:]
        result = run(PACKET + later)
        self.assertEqual(result.stdout.decode(), LINES * 2)
        self.assertIn(b"Missing between them: 5.", result.stderr)

    def test_cut_off(self):
        for length in range(1, len(PACKET)):
            result = run(PACKET + PACKET[:length])
            self.assertEqual(result.returncode, 1, length)
            self.assertEqual(result.stdout.decode(), LINES)
            self.assertNotIn(b"Traceback", result.stderr)

    def test_unknown_packet(self):
        self.assertEqual(run(PACKET + b"\x02" * 40).returncode, 1)


if __name__ == "__main__":
    unittest.main()
