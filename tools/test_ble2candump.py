"""Run with: python3 -m unittest discover tools"""

import subprocess
import sys
import unittest
from pathlib import Path

SCRIPT = Path(__file__).with_name("ble2candump.py")

# The same bytes as in test/test_frames/test_main.cpp
PACKET = bytes.fromhex(
    "c3040000000007000000090000000240420f0000000000"
    "000001ff0301"
    "020182785634120102"
    "010044ff07"
    "01002ffe030102030405060708"
)
FILTER_OFF = "# ID filter off: everything is recorded\n"
ONLY_LISTED = "# ID filter on: only the listed IDs are recorded\n"
ALL_EXCEPT = "# ID filter on: all except the listed IDs are recorded\n"
FRAMES = [
    "(0000000001.000000) can0 3FF#01\n",
    "(0000000001.000258) can0 12345678#0102\n",
    "(0000000001.000259) can0 7FF#R4\n",
    "(0000000001.000260) can0 3FE#0102030405060708_F\n",
]
LINES = ALL_EXCEPT + "".join(FRAMES)


def packet(sequence, time=2000000, lost=7, left_out=9, filtered=2):
    """One frame without data"""
    return (
        b"\xc3\x01"
        + sequence.to_bytes(4, "little")
        + lost.to_bytes(4, "little")
        + left_out.to_bytes(4, "little")
        + bytes([filtered])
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
        # Of version 1 and of version 2
        for size in (43, 44):
            status = ("01 " + "c3 " * (size - 1)).strip()
            self.expect(
                f"{status}\n12:34:56 {status}\n2026-12-26 12:34:56 {status}\n"
                f"{PACKET.hex(' ')}\nnothing 81 00\n"
                "81 00 01 00 00 01 c3 00 10 20 03 00 00 00\n"
            )

    def test_cut_packet_is_not_a_status(self):
        # In each one, the byte where a status would begin is 01.
        for status in (43, 44):
            for size in (1, 8, 9, 200):
                damaged = b"\xc3" + b"\2" * (size - 1) + b"\1" * status
                errors = self.expect(f"{damaged.hex()}\n{PACKET.hex()}\n", code=1)
                self.assertIn("skipped 1 damaged", errors)

        for value in (b"\2" * 9 + b"\1" * 43, b"\1" * 42):
            self.expect(f"{value.hex()}\n{PACKET.hex()}\n", code=1)

    def test_status_between_two_copies(self):
        status = "01" + "00" * 42
        errors = self.expect(f"{PACKET.hex()}\n{status}\n{PACKET.hex()}\n")
        self.assertIn("Ignored 1 repeated", errors)

    def test_filter_modes(self):
        modes = (0, 1, 1, 2, 0)
        packets = [packet(i, filtered=mode) for i, mode in enumerate(modes)]
        line = "(0000000002.000000) can0 123#\n"
        expected = (
            line + ONLY_LISTED + line * 2 + ALL_EXCEPT + line + FILTER_OFF + line
        )
        self.expect(b"".join(packets), expected)
        self.expect(packet(1, filtered=3), "", 1)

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
        one = "(0000000002.000000) can0 123#\n"
        self.expect(
            packet(5) + packet(5, filtered=0), ALL_EXCEPT + one + begins + one
        )
        errors = self.expect(
            packet(5) + packet(90, time=1000000),
            ALL_EXCEPT
            + "(0000000002.000000) can0 123#\n"
            + begins
            + ALL_EXCEPT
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
