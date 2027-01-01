"""A CANable 2 with its serial (slcan) firmware, as the other device on the bus"""

import glob
import os
import re
import select
import sys
import termios
import time
import tty


def crc16(data):
    """CRC-16/XMODEM"""
    crc = 0

    for byte in data:
        crc ^= byte << 8

        for _ in range(8):
            crc = (crc << 1) ^ 0x1021 if crc & 0x8000 else crc << 1
            crc &= 0xFFFF

    return crc


# Frames also have such digits, but not at the beginning.
VERSION = re.compile(rb"(^|\r)[0-9a-f]{7}[^\r]*\r")


class Canable:
    def __init__(self, port):
        # Nothing here may wait forever, because the adapter sometimes hangs.
        self.file = os.open(port, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        termios.tcflush(self.file, termios.TCIOFLUSH)
        tty.setraw(self.file, termios.TCSANOW)
        self.text = b""

    def write(self, text):
        data = text.encode()

        while data:
            if not select.select([], [self.file], [], 1)[1]:
                raise TimeoutError

            data = data[os.write(self.file, data) :]

    def open(self, bitrate="S5"):
        # The first line ends whatever another program left there. What comes before the
        # version is from before, too.
        self.write("?" * 160 + "\rC\rV\r")
        text = b""

        while not VERSION.search(text):
            if not select.select([self.file], [], [], 1)[0]:
                raise TimeoutError

            text += os.read(self.file, 4096)

        self.write(f"{bitrate}\rA1\rO\r")

    def close(self):
        self.write("C\r")

    def send(self, frame_id, data):
        self.write(f"t{frame_id:03x}{len(data)}{data.hex()}\r")

    def lines(self, seconds):
        """Returns what arrived, without waiting for more."""
        if not select.select([self.file], [], [], seconds)[0]:
            return []

        *lines, self.text = (self.text + os.read(self.file, 4096)).split(b"\r")

        return lines

    def read(self, seconds):
        """Returns the frames, as ID and data. 29-bit IDs are None."""
        return [frame for frame in map(parse, self.lines(seconds)) if frame]


def parse(line):
    """Returns None for what is no frame, or a damaged one."""
    if line.startswith((b"T", b"r", b"R")):
        return None, b""

    match = re.fullmatch(rb"t([0-9a-fA-F]{3})([0-8])((?:[0-9a-fA-F]{2})*)", line)

    if not match or len(match[3]) != 2 * int(match[2]):
        return None

    return int(match[1], 16), bytes.fromhex(match[3].decode())


def find_port():
    ports = [
        *glob.glob("/dev/serial/by-id/*CANable*"),
        *glob.glob("/dev/tty.usbmodem*"),
    ]

    if len(ports) != 1:
        sys.exit(f"Found {len(ports)} possible CANables")

    return ports[0]


def expect_empty_bus(canable):
    listen_until = time.monotonic() + 2

    while time.monotonic() < listen_until:
        heard = canable.read(0.1)

        if heard:
            sys.exit(
                f"Something is on this bus already: {heard[0]}. This is only for a desk with "
                "nothing else on it, so it stops here."
            )
