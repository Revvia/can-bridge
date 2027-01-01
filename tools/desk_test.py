#!/usr/bin/env python3
"""Tests the real adapter over USB on a desk, in about two minutes.

usage: tools/desk_test.py

Needs Linux, the adapter with version 2.1 or later, and a CANable 2 with its serial
(slcan) firmware. Connect both to this computer, and only their H and L with each other.
NEVER USE THIS ON A VEHICLE: it fills the bus, and writes settings. It plays the
controller itself, and stops when anything else is on the bus.

It can't test the light, the buttons, Bluetooth, and what Revvia shows.
"""

import contextlib
import fcntl
import glob
import os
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
ALLOW_NOTHING = bytes([6, 0, 0])
ALLOW_READING = bytes([6, 2, 0])
ALLOW_WRITING = bytes([6, 1, 60])
NOT_ALLOWED = 6
NOT_PROVEN = 7
BUSY = 4


class Failed(Exception):
    pass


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
        self.bits = data[1]
        self.is_running = data[2] == 1
        self.received, self.sent, self.bus_errors, self.lost, self.overwritten = (
            struct.unpack_from("<5I", data, 10)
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
    """A program that has the port open."""

    def __init__(self, path, meanwhile=lambda seconds: time.sleep(seconds)):
        self.file = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        tty.setraw(self.file, termios.TCSANOW)
        self.meanwhile = meanwhile
        self.is_silent = False
        self.text = b""
        self.reset()

    def reset(self):
        self.messages = []
        self.damaged = 0
        self.others = []

    def close(self):
        os.close(self.file)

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

                    if message[0] == "S" and not self.is_silent:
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


def test_name(_):
    tty_name = Path(adapter_path()).resolve().name
    device = Path(f"/sys/class/tty/{tty_name}/device/..").resolve()
    ids, product = (
        [(device / x).read_text().strip() for x in ("idVendor", "idProduct")],
        (device / "product").read_text().strip(),
    )
    expect(product == NAME, f"the name is {product}")

    return f"{product}, {':'.join(ids)}"


def test_no_restart(_):
    """Opening, closing and every signal leave it running."""
    adapter = Adapter(adapter_path())
    adapter.connect()
    started = adapter.status().uptime
    begun = time.monotonic()
    version = adapter.must(b"\x01")

    # What esptool and the Arduino IDE do to restart a board into its download mode
    for dtr, rts in [(0, 0), (1, 0), (0, 1), (1, 1), (1, 0), (0, 0), (0, 1), (0, 0)]:
        adapter.signals(dtr, rts)
        time.sleep(0.05)

    speeds = termios.tcgetattr(adapter.file)
    speeds[4] = speeds[5] = termios.B1200
    termios.tcsetattr(adapter.file, termios.TCSANOW, speeds)
    time.sleep(0.2)
    adapter.close()
    time.sleep(1)

    for _ in range(5):
        adapter = Adapter(adapter_path())
        adapter.connect()
        uptime = adapter.status().uptime
        adapter.close()

    passed = (time.monotonic() - begun) * 1e6
    expect(abs(uptime - started - passed) < 1.5e6, "it restarted")

    return f"version {'.'.join(map(str, version[:3]))}, {uptime / 1e6:.0f} s since its start"


def start_flood(canable):
    """One frame that nobody confirms is repeated all the time."""
    canable.open()
    canable.send(0x123, bytes(range(8)))


def test_full_bus(canable):
    adapter = Adapter(adapter_path())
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
    adapter.must(b"\x04")
    adapter.close()
    rate = len(frames) / passed
    expect(rate > 1500, f"only {rate:.0f} frames each second. Does it stay silent?")
    expect(set(frames) == {(0x123, bytes(range(8)))}, "a frame is wrong")
    expect(adapter.damaged == 0, f"{adapter.damaged} damaged lines")
    expect(after.lost == before.lost, "frames lost before the memory")
    expect(after.overwritten == before.overwritten, "frames lost in the memory")

    return f"{len(frames)} frames, {rate:.0f} each second, none missing, nobody confirmed"


def test_slow_program(canable):
    """A program that doesn't read holds nothing up, and losses are counted."""
    adapter = Adapter(adapter_path())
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
    count = len(adapter.frames())
    adapter.close()
    expect(count > 4000, "it isn't fast again")

    return f"{after.overwritten - before.overwritten} lost and counted, then fast again"


def test_other_program(canable):
    """slcan only listens."""
    adapter = Adapter(adapter_path())
    start_flood(canable)
    adapter.write(b"\rC\rS5\rO\r")
    adapter.wait(1)
    adapter.reset()
    adapter.write(b"F\r")
    adapter.wait(5)
    frames = [x for x in adapter.others if x.startswith(b"t")]
    wrong = [x for x in frames if x != b"t12380001020304050607"]
    expect(len(frames) > 7500, f"only {len(frames)} frames")
    # An answer without a line of its own can be before one.
    expect(len(wrong) < 3, f"wrong: {wrong[:3]}")
    adapter.reset()
    adapter.write(b"F\rt1000\r")
    adapter.wait(0.5)
    expect(any(b"F00" in x for x in adapter.others), "it reports problems")
    expect(any(b"\a" in x for x in adapter.others), "it didn't refuse to send")
    adapter.write(b"C\r")
    adapter.wait(0.2)
    adapter.connect()
    sent = adapter.status().sent
    adapter.close()

    return f"{len(frames)} frames in 5 s, and sending is refused ({sent} sent since the start)"


class Bench:
    """The adapter, and a controller on the bus that answers meanwhile"""

    def __init__(self, canable):
        canable.open()
        self.said = []
        self.controller = Controller(self.said.append)
        self.player = Player(canable, self.controller)
        self.adapter = None
        self.open()

    def open(self):
        self.adapter = Adapter(adapter_path(), self.player.step)
        self.adapter.connect()

    def allow(self, command):
        for _ in range(15):
            result, _ = self.adapter.ask(command)

            if result == 0:
                return

            expect(result == NOT_PROVEN, f"result {result} for allowing")
            self.adapter.wait(0.5)

        raise Failed("it doesn't hear the bus")

    def read(self):
        return self.adapter.must(b"\x10")

    def check(self):
        bad = [x for x in self.said if "!!!" in x]
        expect(not bad, f"the controller got: {bad}")


def changed(settings, value):
    """Other pole pairs, a value that means nothing here"""
    settings = bytearray(settings)
    settings[30] = value

    return bytes(settings)


def write_command(settings):
    return b"\x12" + settings + crc16(settings).to_bytes(2, "little")


def same(one, other):
    return all(a == b for i, (a, b) in enumerate(zip(one, other)) if i not in IGNORED)


def test_settings(canable):
    bench = Bench(canable)
    adapter = bench.adapter
    expect(adapter.ask(b"\x10")[0] == NOT_ALLOWED, "it reads without permission")
    bench.allow(ALLOW_READING)
    settings = bench.read()
    expect(settings == SETTINGS, "the settings are wrong")

    for kind in (0, 8, 16):
        expect(len(adapter.must(bytes([0x11, kind]))) == 17, "wrong live values")

    wanted = changed(settings, 9 if settings[30] != 9 else 8)
    expect(
        adapter.ask(write_command(wanted))[0] == NOT_ALLOWED,
        "it writes without permission",
    )
    bench.allow(ALLOW_WRITING)
    adapter.must(write_command(wanted))
    expect(same(bench.controller.stored, wanted), "the controller stored something else")
    expect(adapter.ask(b"\x13")[0] == BUSY, "it restarts too early")
    adapter.wait(4)
    adapter.must(b"\x13")
    adapter.wait(4)
    expect(same(bench.read(), wanted), "reading gives something else")
    bench.check()
    adapter.close()

    return "read, live values, write and restart are right"


def test_gone_while_writing(canable):
    """The program closes the port at different moments of a write."""
    bench = Bench(canable)
    complete = 0
    delays = (0, 0.005, 0.01, 0.02, 0.05, 0.2)

    for index, delay in enumerate(delays):
        bench.allow(ALLOW_READING)
        bench.read()
        bench.allow(ALLOW_WRITING)
        before = bench.controller.stored
        wanted = changed(before, 20 + index)
        bench.adapter.write(line_of("C", write_command(wanted)))
        end = time.monotonic() + delay

        while time.monotonic() < end:
            bench.player.step(0.001)

        bench.adapter.close()
        end = time.monotonic() + 7

        while time.monotonic() < end:
            bench.player.step(0.01)

        stored = bench.controller.stored
        expect(same(stored, wanted) or stored == before, "it stored a part")
        complete += stored != before
        bench.open()
        expect(
            bench.adapter.ask(b"\x10")[0] == NOT_ALLOWED,
            "the permission is still there",
        )

    bench.check()
    bench.adapter.close()

    return f"{complete} of {len(delays)} writes complete, none in part"


def test_silent_program(canable):
    """A program that hangs loses its connection and its permission."""
    bench = Bench(canable)
    adapter = bench.adapter
    bench.allow(ALLOW_WRITING)
    adapter.is_silent = True
    adapter.reset()
    begun = time.monotonic()
    expect(
        adapter.wait(8, lambda: len(adapter.of("S")) > 0 and not recently(adapter)),
        "the connection doesn't end",
    )
    passed = time.monotonic() - begun
    adapter.write(line_of("C", b"\x10"))
    expect(adapter.wait(2, lambda: len(adapter.of("X")) > 0), "it still has a connection")
    adapter.is_silent = False
    adapter.connect()
    expect(adapter.ask(b"\x10")[0] == NOT_ALLOWED, "the permission is still there")
    bench.check()
    adapter.close()

    return f"ended after about {passed - 2:.0f} s"


def recently(adapter):
    """Whether a status came in the last 2 seconds"""
    count = len(adapter.of("S"))

    if count != getattr(adapter, "seen", None):
        adapter.seen, adapter.seen_at = count, time.monotonic()

    return time.monotonic() - adapter.seen_at < 2


TESTS = [
    ("Name and ID", test_name),
    ("No restart by programs", test_no_restart),
    ("Full bus", test_full_bus),
    ("A program that is too slow", test_slow_program),
    ("Another CAN program", test_other_program),
    ("Settings", test_settings),
    ("Port closed while writing", test_gone_while_writing),
    ("A program that hangs", test_silent_program),
]


def main():
    canable = Canable(find_port())
    failed = 0

    try:
        canable.open()
        expect_empty_bus(canable)

        for name, test in TESTS:
            try:
                print(f"ok      {name}: {test(canable)}", flush=True)
            except (Failed, OSError) as error:
                failed += 1
                print(f"FAILED  {name}: {error}", flush=True)
    finally:
        with contextlib.suppress(OSError):
            canable.close()

    sys.exit(f"{failed} of {len(TESTS)} failed" if failed else 0)


if __name__ == "__main__":
    main()
