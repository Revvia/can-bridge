"""Run with: python3 -m unittest discover tools"""

import subprocess
import sys
import unittest
from pathlib import Path

SCRIPT = Path(__file__).with_name("ble2candump.py")

# The same bytes as in test/test_frames/test_main.cpp
PACKET = bytes.fromhex(
    "c20400000000070000000900000040420f0000000000"
    "000001ff0301"
    "020182785634120102"
    "010054ff07"
    "01002ffe030102030405060708"
)
FILTER_ON = "# ID filter on: not every frame is here\n"
FRAMES = [
    "(0000000001.000000) can0 3FF#01\n",
    "(0000000001.000258) can0 12345678#0102\n",
    "(0000000001.000259) can0 7FF#R4\n",
    "(0000000001.000260) can0 3FE#0102030405060708_F\n",
]
# The third one was received with a filter.
LINES = "".join(FRAMES[:2] + [FILTER_ON, FRAMES[2], "# ID filter off\n", FRAMES[3]])


def packet(sequence, time=2000000, lost=7, left_out=9):
    """One frame without data"""
    return (
        b"\xc2\x01"
        + sequence.to_bytes(4, "little")
        + lost.to_bytes(4, "little")
        + left_out.to_bytes(4, "little")
        + time.to_bytes(8, "little")
        + b"\0\0\0\x23\x01"
    )


def run(recording):
    if isinstance(recording, str):
        recording = recording.encode()

    result = subprocess.run(
        [sys.executable, SCRIPT], input=recording, capture_output=True, text=False
    )

    return result.returncode, result.stdout.decode(), result.stderr.decode()


class Ble2CandumpTest(unittest.TestCase):
    def expect(self, recording, lines=LINES, code=0):
        result = run(recording)
        self.assertEqual(result[1], lines)
        self.assertEqual(result[0], code, result[2])
        self.assertNotIn("Traceback", result[2])

        return result[2]

    def test_bytes(self):
        self.expect(PACKET)

    def test_hex_text(self):
        for text in (PACKET.hex(), PACKET.hex(" "), PACKET.hex("-"), PACKET.hex(":")):
            for line in (text, text.upper(), f"0x{text}", f"value: (0x) {text} end"):
                self.expect(line)

    def test_time_joined_to_the_value(self):
        clock = "# 12:34:56 in the log is about 0000000001.000000 here\n"
        self.expect(f"12:34:56 {PACKET.hex('-')}\n", clock + LINES)
        self.expect(f"2026-12-26 12:34:56 {PACKET.hex(' ')}\n", clock + LINES)

    def test_nrf_connect_writes_everything_twice(self):
        # The format of a log on devzone.nordicsemi.com, question 112180
        uuid = "2ec34966-91c5-486c-bf1b-13dad0a9e9ac"
        text = ""

        for value in (PACKET, packet(4)):
            value = value.hex("-").upper()
            text += (
                f"I\t12:34:56.789\tNotification received from {uuid}, "
                f"value: (0x) {value}\n"
                f'A\t12:34:56.790\t"(0x) {value}" received\n'
            )

        clock = "# 12:34:56.789 in the log is about 0000000001.000000 here\n"
        errors = self.expect(
            text, clock + LINES + "(0000000002.000000) can0 123#\n"
        )
        self.assertIn("5 frames in 1 recording(s).", errors)
        self.assertIn("Ignored 2 repeated", errors)
        self.assertIn("Missing between them: 0.", errors)

    def test_utf16(self):
        self.expect(PACKET.hex(" ").encode("utf-16"))

    def test_status_and_other_text(self):
        status = ("01 " + "c2 " * 42).strip()
        self.expect(f"{status}\n12:34:56 {status}\n{PACKET.hex(' ')}\nnothing 81 00\n")

    def test_damaged_lines_are_skipped_and_reported(self):
        cut_off = PACKET.hex("-")[:-3]
        wrong = "c1" + PACKET.hex()[2:]
        errors = self.expect(f"{cut_off}\n{wrong}\n{PACKET.hex()}00\n{PACKET.hex()}", code=1)
        self.assertIn("skipped 3 damaged", errors)

    def test_nothing_found(self):
        for recording in (b"", "nothing", b"\0" * 100, b"\xff\xfe\0"):
            self.assertIn("found no frames", self.expect(recording, "", 1))

    def test_missing_frames(self):
        errors = self.expect(
            PACKET + packet(9, lost=10, left_out=20),
            LINES + "(0000000002.000000) can0 123#\n",
        )
        self.assertIn("Missing between them: 5.", errors)
        self.assertIn("counted 3 lost meanwhile and 7 before", errors)
        self.assertIn("filter left out 11 meanwhile", errors)

    def test_sequence_continues_after_32_bits(self):
        errors = run(packet(0xFFFFFFFF) + packet(0))[2]
        self.assertIn("2 frames in 1 recording(s).", errors)
        self.assertIn("Missing between them: 0.", errors)

    def test_new_recording(self):
        begins = "# A new recording begins here\n"
        # The sequence number or only the time goes back.
        self.expect(PACKET + PACKET, LINES + begins + LINES)
        errors = self.expect(
            packet(5) + packet(90, time=1000000),
            "(0000000002.000000) can0 123#\n"
            + begins
            + "(0000000001.000000) can0 123#\n",
        )
        self.assertIn("Missing between them: 0.", errors)

    def test_cleared_counters(self):
        errors = run(packet(1) + packet(2, lost=2, left_out=3))[2]
        self.assertIn("counted 2 lost meanwhile and 7 before", errors)
        self.assertIn("filter left out 3 meanwhile", errors)

    def test_cut_off_bytes(self):
        for length in range(1, len(PACKET)):
            self.expect(PACKET + PACKET[:length], code=1)

    def test_unknown_packet(self):
        self.expect(PACKET + b"\x02" * 40, code=1)

    def test_impossible_id(self):
        bad = bytearray(packet(1))
        bad[-1] = 0x08
        self.expect(bytes(bad), "", 1)


if __name__ == "__main__":
    unittest.main()
