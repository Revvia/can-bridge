import contextlib
import os
import pty
import threading
import time
import tty
import unittest

import desk_test as desk


class MessageTest(unittest.TestCase):
    def test_writes_the_examples_of_the_protocol(self):
        self.assertEqual(desk.line_of("H", bytes([1, 2, 3, 4])), b"!H01020304461E\r")
        self.assertEqual(desk.line_of("C", b"\x01"), b"!C01BE48\r")
        self.assertEqual(desk.line_of("K"), b"!KAFF9\r")

    def test_reads_only_undamaged_messages(self):
        self.assertEqual(desk.content_of(b"!C01BE48"), ("C", b"\x01"))
        self.assertEqual(desk.content_of(b"!KAFF9"), ("K", b""))

        for line in (b"!C02BE48", b"!C01BE4", b"C01BE48", b"!", b""):
            self.assertIsNone(desk.content_of(line))

    def test_reads_frames(self):
        head = b"\xc3\x03" + (7).to_bytes(4, "little") + bytes(17)
        frames = (
            bytes.fromhex("0000022301aabb")
            + bytes.fromhex("0000810100001cff")
            + bytes.fromhex("0000482301")
        )
        self.assertEqual(
            desk.frames_in(head + frames),
            (7, [(0x123, b"\xaa\xbb"), (0x1C000001, b"\xff"), (0x123, b"")]),
        )

        with self.assertRaises(desk.Failed):
            desk.frames_in(head + frames + b"\0")


class AdapterTest(unittest.TestCase):
    """Against a small imitation at the other end of a terminal"""

    def setUp(self):
        self.device, port = pty.openpty()
        tty.setraw(self.device)
        tty.setraw(port)
        self.addCleanup(os.close, self.device)
        self.addCleanup(os.close, port)
        self.heard = b""
        self.numbers = [0, 2]
        self.result = 0
        threading.Thread(target=self.answer, daemon=True).start()
        self.adapter = desk.Adapter(os.ttyname(port))
        self.addCleanup(self.adapter.close)

    def answer(self):
        with contextlib.suppress(OSError):
            while True:
                data = os.read(self.device, 4096)
                self.heard += data

                for line in data.split(b"\r"):
                    message = desk.content_of(line)

                    if message and message[0] == "H":
                        os.write(self.device, b"# start\r" + desk.line_of("G", message[1]))
                        os.write(self.device, desk.line_of("S", bytes(44)))
                    elif message and message[0] == "C":
                        answer = bytes([message[1][0] | 0x80, self.result, 2, 1, 0])
                        os.write(self.device, desk.line_of("A", answer))

                        for number in self.numbers:
                            self.send_frames(number)

    def send_frames(self, number):
        head = b"\xc3\x02" + number.to_bytes(4, "little") + bytes(17)
        packet = head + bytes.fromhex("0000002301") * 2
        os.write(self.device, desk.line_of("F", packet))

    def test_connects_and_answers_the_status(self):
        self.adapter.connect()
        self.assertEqual(self.adapter.must(b"\x01"), bytes([2, 1, 0]))
        self.adapter.wait(0.1)
        self.assertEqual(self.adapter.frames(), [(0x123, b"")] * 4)
        end = time.monotonic() + 1

        while b"!KAFF9\r" not in self.heard and time.monotonic() < end:
            time.sleep(0.01)

        self.assertIn(b"!KAFF9\r", self.heard)

    def test_notices_missing_frames_and_errors(self):
        self.numbers = [0, 3]
        self.adapter.connect()
        self.adapter.must(b"\x01")
        self.adapter.wait(0.1)

        with self.assertRaisesRegex(desk.Failed, "1 frames missing"):
            self.adapter.frames()

        self.result = 6

        with self.assertRaisesRegex(desk.Failed, "result 6"):
            self.adapter.must(b"\x01")


if __name__ == "__main__":
    unittest.main()
