import contextlib
import os
import pty
import threading
import time
import tty
import unittest
from unittest import mock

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

    def test_reads_the_status(self):
        data = bytearray(44)

        for at, value in ((10, 1), (14, 2), (18, 3), (22, 4), (26, 5), (30, 6)):
            data[at] = value

        status = desk.Status(data)
        self.assertEqual(
            (status.received, status.sent, status.lost, status.overwritten, status.uptime),
            (1, 2, 4, 5, 6),
        )

    def test_compares_what_a_write_changes(self):
        other = bytearray(desk.SETTINGS)
        other[desk.IGNORED[0]] ^= 1
        self.assertTrue(desk.same(desk.SETTINGS, other))
        other[30] ^= 1
        self.assertFalse(desk.same(desk.SETTINGS, other))


class NumberedFramesTest(unittest.TestCase):
    def test_each_is_complete_and_different(self):
        frames = desk.numbered_frames(1000)
        self.assertEqual(1000, len(set(frames)))

        for frame in frames:
            self.assertRegex(frame, rb"^t[0-7][0-9A-F]{2}4[0-9A-F]{8}$")


class FakeCanable:
    """Hears nothing, because the adapter is on another bus."""

    def open(self):
        pass

    def read(self, seconds):
        time.sleep(seconds)
        return []

    def send(self, *_):
        pass


class RunTest(unittest.TestCase):
    def test_notices_a_restart(self):
        starts = iter([5, 5.1, 90, 90, 90.1])
        tests = [("fine", lambda _: ""), ("restarts", lambda _: ""), ("fine", lambda _: "")]
        self.assertEqual(desk.run(None, tests, lambda: next(starts)), 1)

    def test_goes_on_when_the_adapter_is_gone(self):
        starts = mock.Mock(side_effect=[5, desk.Failed("gone"), desk.Failed("gone"), 5, 5])
        self.assertEqual(desk.run(None, [("", str), ("", str)], starts), 1)


class SilentBusTest(unittest.TestCase):
    def check(self, *received):
        adapter = mock.MagicMock()
        adapter.__enter__.return_value = adapter
        adapter.status.side_effect = [mock.Mock(received=x) for x in received]

        with (
            mock.patch.object(desk, "Adapter", return_value=adapter),
            mock.patch.object(desk, "adapter_path"),
        ):
            desk.expect_silent_bus()

    def test_stops_when_the_adapter_hears_something(self):
        self.check(7, 7)

        with self.assertRaises(desk.Unsafe):
            self.check(7, 8)


class VehicleTest(unittest.TestCase):
    """The adapter is connected to a real controller by mistake."""

    def setUp(self):
        self.asked = []
        self.settings = desk.SETTINGS
        test = self

        class OnVehicle:
            def connect(self):
                pass

            def close(self):
                pass

            def wait(self, *_):
                pass

            def write(self, data):
                test.asked.append(data)

            def ask(self, command, _=7):
                test.asked.append(command)
                is_first = len(test.asked) == 1 and command == b"\x10"

                return (desk.NOT_ALLOWED if is_first else 0), b""

            def must(self, command, _=7):
                self.ask(command)

                return test.settings

        patches = [
            mock.patch.object(desk, "Adapter", lambda *_: OnVehicle()),
            mock.patch.object(desk, "adapter_path", lambda: ""),
        ]

        for patch in patches:
            patch.start()
            self.addCleanup(patch.stop)

    def test_writes_nothing(self):
        for test in (desk.test_settings, desk.test_gone_while_writing):
            self.asked.clear()

            with self.assertRaises(desk.Unsafe):
                desk.run(FakeCanable(), [("", test)])

            self.assertIn(b"\x10", self.asked)
            self.assertEqual([x for x in self.asked if len(x) > 3], [])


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
