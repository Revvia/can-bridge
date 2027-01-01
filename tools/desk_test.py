#!/usr/bin/env python3
"""Tests the real adapter over USB on a desk, in about four minutes.

usage: tools/desk_test.py

Needs Linux, the adapter with version 2.2 or later, and a CANable 2 with its serial
(slcan) firmware. Connect both to this computer, and only their H and L with each other.
NEVER USE THIS ON A VEHICLE: it fills the bus, and writes settings. It plays the
controller itself. It listens first and stops when anything is there. It only writes after
the adapter read the settings that it made up for this run, and only sends other frames
after the adapter heard one that it made up.

No phone may be connected, and nothing else may use the two: not Revvia, and not
pretend_controller.py.

It can't test the light, the buttons, Bluetooth, and what Revvia shows.
"""

import contextlib
import fcntl
import glob
import os
import random
import re
import select
import struct
import sys
import termios
import time
import tty
from pathlib import Path

from pretend_controller import (
    IGNORED,
    SETTINGS,
    Canable,
    Controller,
    Player,
    crc16,
    expect_empty_bus,
    find_port,
)

ADAPTER = "/dev/serial/by-id/usb-Revvia_Revvia_CAN_Bridge_*"
NAME = "Revvia CAN Bridge"
ALLOW_READING = bytes([6, 2, 0])
ALLOW_WRITING = bytes([6, 1, 60])
BITRATE = 250
NOT_ALLOWED = 6
NOT_PROVEN = 7
BUSY = 4


# Settings that mean nothing here. Random ones show whose settings these are.
MADE_UP = range(20, 28)


class Failed(Exception):
    pass


class Unsafe(Exception):
    """Perhaps the adapter isn't only connected to the CANable. Ends everything."""


def expect(is_right, text):
    if not is_right:
        raise Failed(text)


def line_of(kind, content=b""):
    """A message of docs/protocol.md"""
    crc = crc16(kind.encode() + content)

    return f"!{kind}{content.hex()}{crc.to_bytes(2, 'little').hex()}\r".upper().encode()


def content_of(line):
    """Returns the letter and the content, or None for anything that isn't a message."""
    match = re.fullmatch(rb"!([A-Z])((?:[0-9A-F]{2})+)", line)

    if not match:
        return None

    kind, content = match[1].decode(), bytes.fromhex(match[2].decode())

    return (kind, content[:-2]) if line_of(kind, content[:-2])[:-1] == line else None


class Status:
    def __init__(self, data):
        self.received, self.sent, _, self.lost, self.overwritten = struct.unpack_from(
            "<5I", data, 10
        )
        self.uptime = struct.unpack_from("<Q", data, 30)[0]


def frames_in(packet):
    """Returns the number of the first frame, and all frames as ID and data."""
    expect(packet[0] == 0xC3, "unknown format of frames")
    first = int.from_bytes(packet[2:6], "little")
    at = 23
    frames = []

    for _ in range(packet[1]):
        bits = packet[at + 2]
        id_size = 4 if bits & 0x80 else 2
        size = 0 if bits & 0x40 else min(bits & 15, 8)
        begin = at + 3 + id_size
        frame_id = int.from_bytes(packet[at + 3 : begin], "little")
        frames.append((frame_id, packet[begin : begin + size]))
        at = begin + size

    expect(at == len(packet), "a packet of frames has another length")

    return first, frames


class Adapter:
    """A program that has the port open. Use it with "with", so that it gets closed."""

    def __init__(self, path, meanwhile=time.sleep):
        self.file = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        tty.setraw(self.file, termios.TCSANOW)
        self.meanwhile = meanwhile
        self.is_silent = False
        self.status_at = time.monotonic()
        self.text = b""
        self.reset()

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()

    def reset(self):
        self.messages = []
        self.damaged = 0
        self.others = []

    def close(self):
        if self.file is not None:
            os.close(self.file)
            self.file = None

    def write(self, data):
        while data:
            expect(select.select([], [self.file], [], 2)[1], "the port takes no data")
            data = data[os.write(self.file, data) :]

    def signals(self, dtr, rts):
        for bit, on in ((termios.TIOCM_DTR, dtr), (termios.TIOCM_RTS, rts)):
            request = termios.TIOCMBIS if on else termios.TIOCMBIC
            fcntl.ioctl(self.file, request, struct.pack("I", bit))

    def read(self):
        while select.select([self.file], [], [], 0)[0]:
            data = os.read(self.file, 65536)
            expect(data, "the port is gone")
            *lines, self.text = (self.text + data).split(b"\r")

            for line in lines:
                message = content_of(line)

                if message:
                    self.messages.append(message)

                    if message[0] == "S":
                        self.status_at = time.monotonic()

                        if not self.is_silent:
                            self.write(line_of("K"))
                elif line.startswith(b"!"):
                    self.damaged += 1
                elif line.strip():
                    self.others.append(line)

    def wait(self, seconds, until=lambda: False):
        end = time.monotonic() + seconds

        while time.monotonic() < end and not until():
            self.meanwhile(0.002)
            self.read()

        return until()

    def of(self, kind):
        return [content for letter, content in self.messages if letter == kind]

    def connect(self):
        nonce = os.urandom(4)

        for _ in range(12):
            self.write(b"\r" + line_of("H", nonce))

            if self.wait(0.5, lambda: nonce in self.of("G")):
                self.reset()
                return

        raise Failed("no answer to hello")

    def ask(self, command, seconds=7):
        """Returns the result and the rest of the answer."""
        before = len(self.of("A"))
        self.write(line_of("C", command))
        expect(
            self.wait(seconds, lambda: len(self.of("A")) > before),
            f"no answer to command {command[:3].hex()}",
        )
        answer = self.of("A")[before]
        expect(answer[0] == command[0] | 0x80, "the answer belongs to another command")

        return answer[1], answer[2:]

    def must(self, command, seconds=7):
        result, rest = self.ask(command, seconds)
        expect(result == 0, f"result {result} for command {command[:3].hex()}")

        return rest

    def status(self):
        before = len(self.of("S"))
        expect(self.wait(3, lambda: len(self.of("S")) > before), "no status")

        return Status(self.of("S")[-1])

    def frames(self):
        """All frames that arrived. Fails when a number is missing."""
        found = []
        following = None

        for packet in self.of("F"):
            first, frames = frames_in(packet)
            expect(following in (None, first), f"{first - (following or 0)} frames missing")
            following = first + len(frames)
            found += frames

        return found


def adapter_path():
    found = glob.glob(ADAPTER)
    expect(len(found) == 1, f"found {len(found)} ports with the name {NAME}")

    return found[0]


def expect_silent_bus():
    """The adapter hears nothing either, while the CANable sends nothing."""
    with Adapter(adapter_path()) as adapter:
        adapter.connect()
        # Another program can have left another one.
        adapter.must(b"\x02" + BITRATE.to_bytes(2, "little"))
        before = adapter.status().received
        adapter.wait(3)

        if adapter.status().received != before:
            raise Unsafe("the adapter hears something, and it isn't the CANable")


def test_name(_):
    tty_name = Path(adapter_path()).resolve().name
    device = Path(f"/sys/class/tty/{tty_name}/device/..").resolve()
    ids = ":".join((device / x).read_text().strip() for x in ("idVendor", "idProduct"))
    product = (device / "product").read_text().strip()
    expect(product == NAME, f"the name is {product}")

    return f"{product}, {ids}"


def test_no_restart(_):
    """Opening, closing and every signal leave it running."""
    with Adapter(adapter_path()) as adapter:
        adapter.connect()
        started = adapter.status().uptime
        begun = time.monotonic()
        version = adapter.must(b"\x01")

        # What esptool and the Arduino IDE do to restart a board into its download mode
        for dtr, rts in [
            (0, 0), (1, 0), (0, 1), (1, 1), (1, 0), (0, 0), (0, 1), (0, 0),
        ]:  # fmt: skip
            adapter.signals(dtr, rts)
            time.sleep(0.05)

        speeds = termios.tcgetattr(adapter.file)
        speeds[4] = speeds[5] = termios.B1200
        termios.tcsetattr(adapter.file, termios.TCSANOW, speeds)
        time.sleep(0.2)

    time.sleep(1)

    for _ in range(5):
        with Adapter(adapter_path()) as adapter:
            adapter.connect()
            uptime = adapter.status().uptime

    passed = (time.monotonic() - begun) * 1e6
    expect(abs(uptime - started - passed) < 1.5e6, "it restarted")

    return f"version {'.'.join(map(str, version[:3]))}, {uptime / 1e6:.0f} s since its start"


def start_flood(canable):
    """One frame that nobody confirms is repeated all the time."""
    canable.open()
    canable.send(0x123, bytes(range(8)))


def test_full_bus(canable):
    with Adapter(adapter_path()) as adapter:
        adapter.connect()
        start_flood(canable)
        adapter.must(b"\x03\x00")
        adapter.wait(2)
        before = adapter.status()
        adapter.reset()
        begun = time.monotonic()
        adapter.wait(20)
        passed = time.monotonic() - begun
        frames = adapter.frames()
        after = adapter.status()
        rate = len(frames) / passed
        expect(rate > 1500, f"only {rate:.0f} frames each second. Does it stay silent?")
        expect(set(frames) == {(0x123, bytes(range(8)))}, "a frame is wrong")
        expect(adapter.damaged == 0, f"{adapter.damaged} damaged lines")
        expect(after.lost == before.lost, "frames lost before the memory")
        expect(after.overwritten == before.overwritten, "frames lost in the memory")

    return f"{len(frames)} frames, {rate:.0f} each second, none missing, nobody confirmed"


def test_both_ways(canable):
    """Received and sent packets share a small memory in the chip."""
    sizes = (1, 2, 30, 61, 64, 70)
    count = 0

    with Adapter(adapter_path()) as adapter:
        adapter.connect()
        start_flood(canable)
        adapter.must(b"\x03\x00")
        adapter.wait(1)
        before = adapter.status()
        adapter.reset()
        end = time.monotonic() + 20

        while time.monotonic() < end:
            # Unknown commands, so nothing happens but the answers
            for size in sizes:
                adapter.write(line_of("C", b"\x7f" + bytes(size - 1)))

            count += len(sizes)
            expect(adapter.wait(2, lambda: len(adapter.of("A")) >= count), "an answer is missing")

        frames = adapter.frames()
        answers = set(adapter.of("A"))
        damaged = adapter.damaged
        after = adapter.status()
        expect(answers == {b"\xff\x01"}, f"wrong answers: {answers}")
        expect(set(frames) == {(0x123, bytes(range(8)))}, "a frame is wrong")
        expect(damaged == 0, f"{damaged} damaged lines")
        expect(after.lost == before.lost, "frames lost before the memory")
        expect(after.overwritten == before.overwritten, "frames lost in the memory")

    return f"{count} commands answered, with {len(frames)} frames in between"


def test_slow_program(canable):
    """A program that doesn't read holds nothing up, and losses are counted."""
    with Adapter(adapter_path()) as adapter:
        adapter.connect()
        start_flood(canable)
        adapter.must(b"\x03\x00")
        before = adapter.status()

        # It only says that it is there.
        for _ in range(8):
            time.sleep(1)
            adapter.write(line_of("K"))

        adapter.wait(2)
        after = adapter.status()
        expect(after.uptime > before.uptime + 8e6, "it restarted")
        expect(after.received - before.received > 12000, "it stopped receiving")
        expect(after.overwritten > before.overwritten, "the loss isn't counted")
        adapter.reset()
        adapter.wait(3)
        expect(len(adapter.frames()) > 4000, "it isn't fast again")

    return f"{after.overwritten - before.overwritten} lost and counted, then fast again"


def test_other_program(canable):
    """slcan that only listens"""
    with Adapter(adapter_path()) as adapter:
        adapter.connect()
        sent = adapter.status().sent
        adapter.write(line_of("B"))
        adapter.wait(0.2)
        start_flood(canable)
        # The flood shows that it stays silent: it would end when somebody confirms it.
        adapter.write(b"\rC\rS5\rZ0\rL\r")
        adapter.wait(1)
        adapter.reset()
        adapter.write(b"F\r")
        adapter.wait(5)
        frames = [x for x in adapter.others if x.startswith(b"t")]
        wrong = [x for x in frames if x != b"t12380001020304050607"]
        expect(len(frames) > 7500, f"only {len(frames)} frames")
        expect(not wrong, f"wrong: {wrong[:3]}")
        adapter.reset()
        adapter.write(b"F\rt1000\r")
        adapter.wait(0.5)
        expect(any(b"F00" in x for x in adapter.others), "it reports problems")
        expect(any(b"\a" in x for x in adapter.others), "it didn't refuse to send")
        adapter.write(b"C\r")
        adapter.wait(0.2)
        adapter.connect()
        expect(adapter.status().sent == sent, "it sent something")

    return f"{len(frames)} frames in 5 s, and sending is refused"


def frame_lines(lines):
    """Only the frames, written like the adapter does"""
    # The CANable adds old data to remote frames, which have none.
    ends = {b"t": None, b"T": None, b"r": 5, b"R": 10}

    return [x[:1] + x[1 : ends[x[:1]]].upper() for x in lines if x[:1] in ends]


def numbered_frames(count):
    return [b"t%03X4%08X" % (i, i * 0x01010101 & 0xFFFFFFFF) for i in range(count)]


def heard_by(canable, adapter, seconds, count):
    """The lines of the frames that the CANable got, up to this many and what comes then"""
    found = []
    end = time.monotonic() + seconds

    while time.monotonic() < end:
        adapter.wait(0.002)
        found += frame_lines(canable.lines(0))

        if len(found) >= count:
            end = min(end, time.monotonic() + 0.2)

    return found


def expect_same_bus(canable, adapter, bitrate):
    """Only listens, until it heard what only the CANable can have sent."""
    data = os.urandom(8)
    canable.open(bitrate)
    adapter.write(f"\rC\rM0\r{bitrate}\rZ0\rL\r".encode())
    adapter.wait(0.3)
    adapter.reset()
    # Nobody confirms it, so it is repeated.
    canable.send(0x7EF, data)
    adapter.wait(0.3)
    frames = set(frame_lines(adapter.others))

    if frames != {b"t7EF8" + data.hex().upper().encode()}:
        raise Unsafe("the adapter doesn't hear the CANable, or not only that")

    # Ends the repeating
    canable.close()
    canable.open(bitrate)
    canable.lines(0.1)


def send_only(canable, adapter, seconds):
    """A program that never reads, while others send too. Returns how many it sent."""
    count = 0
    heard = []
    end = time.monotonic() + seconds

    while time.monotonic() < end:
        adapter.write(b"t055402%06X\r" % count)
        canable.send(0x066, bytes(8))
        count += 1
        heard += frame_lines(canable.lines(0))
        time.sleep(0.004)

    end = time.monotonic() + 1

    while time.monotonic() < end:
        heard += frame_lines(canable.lines(0.05))

    expected = [b"t055402%06X" % i for i in range(count)]
    expect(
        heard == expected,
        f"{len(heard)} of {count} arrived from a program that never reads",
    )

    return count


def test_sending(canable):
    """Programs for other adapters can send any frame, and confirm those of others."""
    odd = [b"t0000", b"t7FF80123456789ABCDEF", b"T1FFFFFFF2AB01", b"T000001230", b"r1232"]
    # More than can wait, without looking at the answers
    count = 0

    with Adapter(adapter_path()) as adapter:
        # 20, 500 and 250 kbit/s. The CANable can't do 10: its firmware sets another rate.
        for bitrate, size in (("S1", 400), ("S6", 1000), ("S5", 1000)):
            many = numbered_frames(size)
            count += len(odd) + len(many)
            expect_same_bus(canable, adapter, bitrate)
            adapter.write(b"C\rO\r")
            adapter.wait(0.3)
            adapter.reset()

            for frames in (odd, many):
                heard = []

                # The adapter makes this wait, and the CANable can't keep much meanwhile.
                for at in range(0, len(frames), 50):
                    adapter.write(b"\r".join(frames[at : at + 50]) + b"\r")
                    heard += frame_lines(canable.lines(0))

                heard += heard_by(canable, adapter, 5, len(frames) - len(heard))
                expect(heard == frames, f"{len(heard)} of {len(frames)}, or others, arrived")

            answers = [x for x in adapter.others if x in (b"z", b"Z")]
            expect(len(answers) == len(odd) + len(many), f"{len(answers)} answers")

        # SavvyCAN's way for 29 bits
        adapter.write(b"T8000012310A\r")
        heard = heard_by(canable, adapter, 1, 1)
        expect(heard == [b"T0000012310A"], f"SavvyCAN's frame became {heard}")

        # Nobody else is there to confirm it. Without that, it would be repeated.
        adapter.reset()
        canable.send(0x321, b"\x01\x02")
        adapter.wait(1)
        got = [x for x in adapter.others if x.startswith(b"t")]
        expect(got == [b"t32120102"], f"it got {got[:3]}, {len(got)} in all")

        # A bit rate that it doesn't have. It must not take part at another one.
        adapter.write(b"C\rS7\rO\r")
        adapter.wait(0.3)
        adapter.reset()
        adapter.write(b"t1230\r")
        expect(not heard_by(canable, adapter, 0.3, 1), "it sent at a refused bit rate")
        adapter.write(b"C\rS5\rO\r")
        adapter.wait(0.3)

        # Longer than the memory for what it doesn't read
        sent = send_only(canable, adapter, 15)
        adapter.wait(0.5)
        # A script may end right after its last frames.
        adapter.write(b"\r".join(many[:20]) + b"\rC\r")

    end = time.monotonic() + 1
    heard = []

    while time.monotonic() < end:
        heard += frame_lines(canable.lines(0.05))

    expect(heard == many[:20], f"only {len(heard)} of the last 20 arrived")

    return f"{count + sent + 21} frames arrived in order"


def test_closing_while_sending(canable):
    """USB goes on when a program is gone while the adapter still answers it.

    The fault came about once in 70 times, so passing once proves little. The simulated test
    test_usb_driver finds it every time.
    """
    frames = b"\r".join(numbered_frames(1000)) + b"\r"
    rounds = 150

    for index in range(rounds):
        # The adapter's USB driver needed certain moments to fail, so they all differ.
        size = (100, 500, 1000)[index % 3] * len(frames) // 1000

        with Adapter(adapter_path()) as adapter:
            adapter.write(b"\rC\rS5\rO\r")
            adapter.wait(0.01 * (index % 30))
            adapter.write(frames[:size])

        time.sleep(0.01 * (index % 7))
        canable.lines(0)

        with Adapter(adapter_path()) as adapter:
            adapter.connect()

    # Nothing may be left for the next test.
    while canable.lines(0.2):
        pass

    return f"{rounds} times"


def test_odd_input(_):
    """Nothing that arrives may restart it. run() looks at that after every test."""
    lines = [
        *(x + y for x in "tTrRSOLCZFVNMmXUWsaAeE?!#" for y in ("", "0", "1", "9", "123")),
        *("", " ", "\n", "!", "!C", "!H", "!K", "!C01", "!C0G", "!X1234", "t" * 5000, "!C" * 2500),
    ]
    random_bytes = random.Random(1).randbytes(20000)

    with Adapter(adapter_path()) as adapter:
        for line in lines:
            adapter.write(line.encode() + b"\r")
            adapter.wait(0.01)

        # Commands without a connection, because some of these lines ended it
        for first in range(256):
            adapter.write(line_of("C", bytes([first])))

        adapter.connect()

        # Without 06, so nothing can be allowed, and not 10 to 13
        for first in [*range(6), *range(7, 16), 255]:
            for size in (1, 2, 3, 10, 125, 200):
                # It would clear the count of frames, but not their numbers. Until the adapter
                # starts again, Revvia would say at each recording that frames are missing.
                if (first, size) == (0x05, 1):
                    continue

                adapter.write(line_of("C", bytes([first] + [0] * (size - 1))))
                adapter.wait(0.01)

        for at in range(0, len(random_bytes), 500):
            adapter.write(random_bytes[at : at + 500])
            adapter.wait(0.01)

    # Opened and closed while much is on its way
    for _ in range(20):
        with Adapter(adapter_path()) as adapter:
            adapter.write(b"\rO\rV\rN\rF\r" * 50)

    with Adapter(adapter_path()) as adapter:
        # As it was before
        adapter.write(b"\rC\rM0\rS5\rZ0\r")
        adapter.connect()
        adapter.must(b"\x02\xfa\x00")
        # The answer shows that it still works.
        adapter.must(b"\x01")

    return f"{len(lines)} lines, nearly all commands, and {len(random_bytes)} random bytes"


class Bench:
    """The adapter, and a controller on the bus that answers meanwhile"""

    def __init__(self, canable):
        canable.open()
        self.said = []
        self.controller = Controller(self.said.append)
        settings = bytearray(SETTINGS)

        for at in MADE_UP:
            settings[at] = 1 + os.urandom(1)[0] % 255

        self.controller.stored = self.controller.shown = bytes(settings)
        self.player = Player(canable, self.controller)
        self.played_at = time.monotonic()
        self.longest_pause = 0
        self.adapter = None

    def __enter__(self):
        self.open()

        return self

    def __exit__(self, _, error, __):
        self.adapter.close()

        # A busy computer answers too late for the adapter.
        if error:
            print(f"        The controller got {self.said[-3:]}.", flush=True)
            print(f"        Its longest pause was {self.longest_pause:.2f} s.", flush=True)

    def open(self):
        self.adapter = Adapter(adapter_path(), self.step)

        try:
            self.adapter.connect()
        except Exception:
            self.adapter.close()
            raise

    def step(self, seconds):
        now = time.monotonic()
        self.longest_pause = max(self.longest_pause, now - self.played_at)
        self.played_at = now
        self.player.step(seconds)

    def play(self, seconds):
        end = time.monotonic() + seconds

        while time.monotonic() < end:
            self.step(0.001)

    def allow(self, command):
        for _ in range(15):
            result, _ = self.adapter.ask(command)

            if result == 0:
                return

            expect(result == NOT_PROVEN, f"result {result} for allowing")
            self.adapter.wait(0.5)

        raise Failed("it doesn't hear the bus")

    def read(self):
        """Fails for good unless these are the settings of the played controller."""
        settings = self.adapter.must(b"\x10")

        if settings != self.controller.shown:
            raise Unsafe("these settings are from somewhere else, or damaged")

        self.check()

        return settings

    def write_command(self, settings):
        """Only this makes one, so nothing is written before read() agreed."""
        self.read()

        return b"\x12" + settings + crc16(settings).to_bytes(2, "little")

    def check(self):
        bad = [x for x in self.said if "!!!" in x]

        if bad:
            raise Unsafe(f"the controller got: {bad}")


def changed(settings, value):
    """Other pole pairs, a value that means nothing here"""
    settings = bytearray(settings)
    settings[30] = value

    return bytes(settings)


def same(one, other):
    """Apart from what the controller ignores in a write"""
    return all(a == b for i, (a, b) in enumerate(zip(one, other)) if i not in IGNORED)


def test_settings(canable):
    with Bench(canable) as bench:
        adapter = bench.adapter
        expect(adapter.ask(b"\x10")[0] == NOT_ALLOWED, "it reads without permission")
        bench.allow(ALLOW_READING)
        wanted = changed(bench.read(), 9)

        for kind in (0, 8, 16):
            expect(len(adapter.must(bytes([0x11, kind]))) == 17, "wrong live values")

        expect(
            adapter.ask(bench.write_command(wanted))[0] == NOT_ALLOWED,
            "it writes without permission",
        )
        bench.allow(ALLOW_WRITING)
        adapter.must(bench.write_command(wanted))
        expect(same(bench.controller.stored, wanted), "the controller stored other ones")
        expect(adapter.ask(b"\x13")[0] == BUSY, "it restarts too early")
        adapter.wait(4)
        adapter.must(b"\x13")
        adapter.wait(4)
        expect(same(bench.read(), wanted), "reading gives something else")

    return "read, live values, write and restart are right"


def test_gone_while_writing(canable):
    """The program closes the port at different moments of a write.

    The adapter goes on for 5 seconds, so every write gets finished.
    """
    with Bench(canable) as bench:
        for index, delay in enumerate((0, 0.005, 0.01, 0.02, 0.05, 0.2)):
            bench.allow(ALLOW_READING)
            bench.allow(ALLOW_WRITING)
            wanted = changed(bench.controller.stored, 20 + index)
            bench.adapter.write(line_of("C", bench.write_command(wanted)))
            bench.play(delay)
            bench.adapter.close()
            bench.play(7)
            expect(
                same(bench.controller.stored, wanted),
                f"closed after {delay} s, and the write is missing or damaged",
            )
            bench.open()

        bench.check()

    return "all 6 writes complete"


def test_silent_program(canable):
    """A program that hangs loses its connection and its permission."""
    with Bench(canable) as bench:
        adapter = bench.adapter
        bench.allow(ALLOW_WRITING)
        adapter.is_silent = True
        adapter.reset()
        begun = time.monotonic()
        expect(
            adapter.wait(9, lambda: time.monotonic() - adapter.status_at > 2),
            "the connection doesn't end",
        )
        passed = adapter.status_at - begun
        adapter.write(line_of("C", b"\x10"))
        expect(
            adapter.wait(2, lambda: len(adapter.of("X")) > 0) and not adapter.of("A"),
            "it still has a connection",
        )
        bench.check()

    return f"the last status came after {passed:.0f} s"


TESTS = [
    ("Name and ID", test_name),
    ("No restart by programs", test_no_restart),
    ("Full bus", test_full_bus),
    ("Much both ways", test_both_ways),
    ("A program that is too slow", test_slow_program),
    ("Another CAN program", test_other_program),
    ("Sending of another program", test_sending),
    ("Port closed while sending", test_closing_while_sending),
    ("Odd input", test_odd_input),
    ("Settings", test_settings),
    ("Port closed while writing", test_gone_while_writing),
    ("A program that hangs", test_silent_program),
]


def adapter_start():
    """When it started, by the clock of this computer. Waits if that was just now."""
    end = time.monotonic() + 5

    while not glob.glob(ADAPTER) and time.monotonic() < end:
        time.sleep(0.1)

    with Adapter(adapter_path()) as adapter:
        adapter.connect()

        status = adapter.status()

        return time.monotonic() - status.uptime / 1e6


def run(canable, tests, start_of_adapter=lambda: 0):
    """Returns how many failed."""
    failed = 0
    started = start_of_adapter()

    for name, test in tests:
        try:
            result = test(canable)
            expect(start_of_adapter() - started < 1.5, "it restarted")
            print(f"ok      {name}: {result}", flush=True)
        except Unsafe:
            raise
        except Exception as error:  # Also damaged data. The others can still tell something.
            failed += 1
            print(f"FAILED  {name}: {error!r}", flush=True)

            # If it is gone, the next test says so.
            with contextlib.suppress(Failed, OSError):
                before, started = started, start_of_adapter()

                if started - before >= 1.5:
                    print("        The adapter restarted.", flush=True)

    return failed


def main():
    canable = Canable(find_port())

    try:
        canable.open()
        expect_empty_bus(canable)
        canable.close()
        expect_silent_bus()
        failed = run(canable, TESTS, adapter_start)
    except Unsafe as error:
        sys.exit(f"STOPPED: {error}. Check that H and L only go to the CANable.")
    except Failed as error:
        sys.exit(f"STOPPED: {error}")
    finally:
        with contextlib.suppress(OSError):
            canable.close()

    sys.exit(f"{failed} of {len(TESTS)} failed" if failed else 0)


if __name__ == "__main__":
    main()
