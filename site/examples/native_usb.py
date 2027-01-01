#!/usr/bin/env python3
"""The CAN Bridge's own protocol over USB: exact times, and it counts lost frames.

    pip install pyserial
    python3 native_usb.py /dev/ttyACM0 --bitrate 250
    python3 native_usb.py /dev/ttyACM0 --bitrate 250 --send 123#AABB

Without --send, the adapter only listens. The commands, the status and the frames are
the same bytes over Bluetooth. There, they have no "!", letter or checksum around them.
"""

import argparse
import binascii
import os
import struct
import time

import serial

RESULTS = {
    1: "unknown command",
    2: "wrong length",
    3: "wrong value",
    4: "busy",
    6: "turn on sending first",
    8: "the filter wasn't begun, is full, or has another number of ranges",
    14: "not all frames got onto the bus",
    16: "too many errors on the bus (bus-off)",
    17: "another program uses the adapter",
}


class Bridge:
    def __init__(self, port):
        # pyserial turns on DTR, which the adapter needs.
        self.port = serial.Serial(port, timeout=0.1)
        self.buffer = b""
        self.status = b""
        self.frames = []
        self.lost = 0
        self.lost_before = None
        self.hello()
        self.status_at = time.monotonic()

    def write(self, letter, content=b""):
        message = letter.encode() + content
        checksum = struct.pack("<H", binascii.crc_hqx(message, 0))  # CRC-16/XMODEM
        text = "!" + letter + (content + checksum).hex().upper() + "\r"
        self.port.write(text.encode())

    def read(self):
        """Returns the letter and content of the next message, or None after 0.1 seconds."""
        while b"\r" not in self.buffer:
            more = self.port.read(self.port.in_waiting or 1)

            if not more:
                return None

            self.buffer += more

        line, self.buffer = self.buffer.split(b"\r", 1)

        try:
            letter, content = line[1:2], bytes.fromhex(line[2:].decode())
        except ValueError:
            return None

        content, checksum = content[:-2], content[-2:]

        if line[:1] != b"!" or checksum != struct.pack(
            "<H", binascii.crc_hqx(letter + content, 0)
        ):
            return None

        return letter.decode(), content

    def hello(self):
        token = os.urandom(4)
        self.port.write(b"\r")

        for _ in range(20):
            self.write("H", token)
            end = time.monotonic() + 0.5

            while time.monotonic() < end:
                if self.read() == ("G", token):
                    return

        raise TimeoutError("No answer. Is this a CAN Bridge with firmware 2.2 or later?")

    def poll(self):
        """Handles one message, and returns the answer to a command if it was one."""
        message = self.read()
        letter, content = message or ("", b"")

        if letter == "S":
            self.status = content
            self.status_at = time.monotonic()
            self.write("K")  # Without this, the connection ends after 5 seconds.
        elif letter == "F":
            self.frames += self.parse_frames(content)
        elif letter == "X":
            raise ConnectionError("The adapter ended the connection")

        # It comes every second, also on a quiet bus.
        if not message and time.monotonic() - self.status_at > 3:
            raise ConnectionError("The adapter doesn't answer anymore")

        return content if letter == "A" else None

    def command(self, *command):
        """Returns what comes after the result."""
        command = bytes(command)
        self.write("C", command)
        end = time.monotonic() + 10

        while time.monotonic() < end:
            answer = self.poll()

            if answer and answer[0] == command[0] | 0x80:
                if answer[1]:
                    raise RuntimeError(RESULTS.get(answer[1], f"result {answer[1]}"))

                return answer[2:]

        raise TimeoutError("No answer to the command")

    def parse_frames(self, packet):
        if packet[0] != 0xC3:
            raise ValueError("Unknown format of the frames")

        count, _, lost, _, _, time_us = struct.unpack_from("<BIIIBQ", packet, 1)
        at = 23

        # It also counts what was lost before this program came.
        if self.lost_before is None:
            self.lost_before = lost

        self.lost = lost - self.lost_before

        for _ in range(count):
            delta, bits = struct.unpack_from("<HB", packet, at)
            extended, remote = bool(bits & 0x80), bool(bits & 0x40)
            id_size = 4 if extended else 2
            size = 0 if remote else min(bits & 0x0F, 8)
            can_id = int.from_bytes(packet[at + 3 : at + 3 + id_size], "little")
            at += 3 + id_size
            time_us += delta
            yield {
                "time": time_us / 1e6,
                "id": can_id,
                "extended": extended,
                "remote": remote,
                "sent": bool(bits & 0x20),
                "data": packet[at : at + size],
            }
            at += size

    def send(self, can_id, data, extended=False, pause_ms=0):
        """Needs command 06 01 before it. Waits until the frame is on the bus."""
        frame = struct.pack(
            "<BBI" if extended else "<BBH",
            pause_ms,
            len(data) | (0x80 if extended else 0),
            can_id,
        )
        self.command(0x14, *frame, *data)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("port", help="such as /dev/ttyACM0 or COM5")
    parser.add_argument("--bitrate", type=int, default=250, help="in kbit/s")
    parser.add_argument("--send", metavar="ID#DATA")
    parser.add_argument("--seconds", type=float, default=10)
    args = parser.parse_args()

    bridge = Bridge(args.port)
    version = bridge.command(0x01)
    print("# Firmware", ".".join(map(str, version[:3])))
    features = int.from_bytes(version[8:12], "little")
    bridge.command(0x02, *struct.pack("<H", args.bitrate))
    bridge.command(0x07)  # All IDs. A filter stays until the adapter starts again.
    bridge.command(0x03, 0)  # Start the frames, without the ones from before

    if args.send:
        if not features & 0x10:
            raise SystemExit("This firmware can't send any frames. Install version 3.")

        can_id, data = args.send.split("#")
        bridge.command(0x06, 1)
        bridge.send(int(can_id, 16), bytes.fromhex(data), extended=len(can_id) > 3)

    end = time.monotonic() + args.seconds

    while time.monotonic() < end:
        bridge.poll()

        for frame in bridge.frames:
            can_id = f"{frame['id']:0{8 if frame['extended'] else 3}X}"
            data = "R" if frame["remote"] else frame["data"].hex().upper()
            note = "  sent by this program" if frame["sent"] else ""
            print(f"({frame['time']:.6f}) can0 {can_id}#{data}{note}", flush=True)

        bridge.frames.clear()

    print("# Lost frames:", bridge.lost)
    bridge.write("B")


if __name__ == "__main__":
    main()
