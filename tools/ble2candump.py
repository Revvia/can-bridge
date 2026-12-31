#!/usr/bin/env python3
"""Turns a saved Bluetooth recording into the candump log format.

usage: ble2candump.py [recording] > recording.log

The recording has the notifications of the frame characteristic, either as the
plain bytes one after another, or as text with one notification in hex per line.
Times and other text in a line are fine. Status messages are ignored, and so is a
notification that is there twice in a row, because nRF Connect writes each one
twice. A line that starts with # in the result is a remark: canplayer skips those.

Everything else is reported on stderr: lost frames, frames left out by the ID
filter, and values that are damaged. When there are damaged values or no frames at
all, the exit code is 1. What could be read is still written.
"""

import re
import struct
import sys

VERSION = 0xC3
# version, frames, first sequence number, lost, left out, filter, time
HEADER = struct.Struct("<BBIIIBQ")
# Of version 1 and of version 2
STATUS_SIZES = (43, 44)
# A date and a time that are joined to the front of a value
LONGEST_CLOCK = 8
# The same remarks as from the device over USB
FILTERS = (
    "# ID filter off: everything is recorded",
    "# ID filter on: only the listed IDs are recorded",
    "# ID filter on: all except the listed IDs are recorded",
)
HEX_RUN = re.compile(
    r"(?:(?<![0-9A-Za-z])|(?<=0x))[0-9A-Fa-f]{2}(?:[ :-]?[0-9A-Fa-f]{2})*"
)
CLOCK = re.compile(r"\b\d\d:\d\d:\d\d(?:[.,]\d+)?")


def parse_packet(data, at=0):
    """Returns the packet and where it ends.

    The packet is (sequence, lost, left_out, filter, [(time, id, flags, data)]).
    """
    try:
        version, count, sequence, lost, left_out, filtered, time = (
            HEADER.unpack_from(data, at)
        )

        if version != VERSION:
            raise ValueError(f"byte {at} doesn't begin a packet that this can read")

        if filtered >= len(FILTERS):
            raise ValueError(f"the packet at byte {at} has an unknown filter")

        at += HEADER.size
        frames = []

        for _ in range(count):
            delta, flags = struct.unpack_from("<HB", data, at)
            kind = "<I" if flags & 0x80 else "<H"
            (can_id,) = struct.unpack_from(kind, data, at + 3)
            at += 3 + struct.calcsize(kind)
            size = 0 if flags & 0x40 else min(flags & 15, 8)
            payload = data[at : at + size]

            if len(payload) != size:
                raise struct.error

            if can_id > (0x1FFFFFFF if flags & 0x80 else 0x7FF):
                raise ValueError(f"byte {at} follows an ID that can't exist")

            at += size
            time += delta
            frames.append((time, can_id, flags, payload))
    except struct.error:
        raise ValueError("a packet is cut off") from None

    return (sequence, lost, left_out, filtered, frames), at


def find_packet(value):
    """Finds the packet in the bytes of a line. A time can be joined to its front."""
    at = value.find(VERSION)

    while at >= 0:
        try:
            packet, end = parse_packet(value, at)

            if end == len(value):
                return packet
        except ValueError:
            pass

        at = value.find(VERSION, at + 1)

    return None


def is_status(value):
    """Tells whether the bytes of a line are a status. A time can be in front."""
    return any(
        len(value) >= size
        and value[-size] == 1
        and len(value) - size <= LONGEST_CLOCK
        and VERSION not in value[:-size]
        for size in STATUS_SIZES
    )


def decode_text(recording):
    if recording[:2] in (b"\xff\xfe", b"\xfe\xff"):
        return recording.decode("utf-16", "replace")

    return recording.decode("utf-8", "replace")


class Reader:
    """Gives packets as (clock, packet) and counts what it had to skip."""

    def __init__(self):
        self.damaged = 0
        self.repeated = 0

    def read(self, recording):
        if recording[:1] == bytes([VERSION]):
            return self._read_bytes(recording)

        return self._read_text(decode_text(recording))

    def _read_bytes(self, data):
        at = 0

        while at < len(data):
            try:
                packet, at = parse_packet(data, at)
            except ValueError as error:
                # Without lines, there is no way to find the next one.
                print(f"Stopped at byte {at}: {error}.", file=sys.stderr)
                self.damaged += 1
                return

            yield None, packet

    def _read_text(self, text):
        previous = None

        for line in text.splitlines():
            # Not a part of the value that looks like a time
            clock = CLOCK.search(re.split("c3", line, maxsplit=1, flags=re.I)[0])

            for run in HEX_RUN.findall(line):
                value = bytes.fromhex(re.sub("[ :-]", "", run))
                packet = find_packet(value)

                if packet is None:
                    # Shorter ones are answers, addresses and times.
                    if len(value) >= HEADER.size and not is_status(value):
                        self.damaged += 1
                        previous = None
                elif packet == previous:
                    self.repeated += 1
                else:
                    previous = packet
                    yield clock and clock.group(), packet


class Converter:
    """Prints the packets and adds up what is missing."""

    def __init__(self):
        self.frames = 0
        self.missing = 0
        self.lost = 0
        self.lost_before = 0
        self.left_out = 0
        self.recordings = 0
        self.filtered = 0
        self._expected = None
        self._time = 0
        self._last_lost = 0
        self._last_left_out = 0

    def add(self, clock, packet):
        sequence, lost, left_out, filtered, frames = packet

        if not frames:
            return

        ahead = None
        if self._expected is not None:
            ahead = (sequence - self._expected) & 0xFFFFFFFF

        # The device started again, or it was told to send its history again.
        if ahead is None or ahead >= 0x80000000 or frames[0][0] < self._time:
            self.recordings += 1
            self.lost_before += lost
            self._last_lost = lost
            self._last_left_out = left_out
            self.filtered = 0

            if self.recordings > 1:
                print("# A new recording begins here")

            if clock:
                print(f"# {clock} in the log is about {seconds(frames[0][0])} here")
        else:
            self.missing += ahead

        # They begin again after the command to clear them.
        self.lost += lost - self._last_lost if lost >= self._last_lost else lost
        self.left_out += (
            left_out - self._last_left_out
            if left_out >= self._last_left_out
            else left_out
        )
        self._last_lost = lost
        self._last_left_out = left_out
        self._expected = (sequence + len(frames)) & 0xFFFFFFFF
        self._time = frames[-1][0]
        self.frames += len(frames)

        if filtered != self.filtered:
            self.filtered = filtered
            print(FILTERS[filtered])

        for frame in frames:
            print(candump(*frame))


def seconds(time):
    return f"{time // 1000000:010}.{time % 1000000:06}"


def candump(time, can_id, flags, payload):
    dlc = flags & 15
    text = f"{can_id:08X}#" if flags & 0x80 else f"{can_id:03X}#"
    text += f"R{min(dlc, 8) or ''}" if flags & 0x40 else payload.hex().upper()
    text += f"_{dlc:X}" if dlc > 8 else ""

    return f"({seconds(time)}) can0 {text}"


def main():
    if len(sys.argv) > 1:
        with open(sys.argv[1], "rb") as file:
            recording = file.read()
    else:
        recording = sys.stdin.buffer.read()

    reader = Reader()
    converter = Converter()

    for clock, packet in reader.read(recording):
        converter.add(clock, packet)

    report = [
        f"{converter.frames} frames in {converter.recordings} recording(s).",
        f"Missing between them: {converter.missing}.",
        f"The device counted {converter.lost} lost meanwhile and "
        f"{converter.lost_before} before.",
    ]

    if converter.left_out:
        report.append(f"The ID filter left out {converter.left_out} meanwhile.")

    if reader.repeated:
        report.append(f"Ignored {reader.repeated} repeated notifications.")

    if reader.damaged:
        report.append(f"Error: skipped {reader.damaged} damaged or unknown values.")

    if not converter.frames:
        report.append("Error: found no frames.")

    print("\n".join(report), file=sys.stderr)

    if reader.damaged or not converter.frames:
        sys.exit(1)


if __name__ == "__main__":
    main()
