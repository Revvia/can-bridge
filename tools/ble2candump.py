#!/usr/bin/env python3
"""Turns a saved Bluetooth recording into the candump log format.

usage: ble2candump.py [recording] > bike.log

The recording has the notifications of the frame characteristic, either as the
plain bytes one after another, or as text with one notification in hex per line.
In text, only the longest run of hex bytes in a line is used, so times and other
text around it are fine. Other values are skipped. Reports lost frames on stderr.
"""

import re
import struct
import sys

VERSION = 0xC1
HEADER = struct.Struct("<BBIIQ")
HEX_RUN = re.compile(rb"(?:\b|0x)[0-9a-fA-F]{2}(?:[ :-]?[0-9a-fA-F]{2}){17,}\b")


def to_bytes(recording):
    """Accepts plain bytes or text with hex."""
    if recording[:1] == b"\xc1":
        return recording

    lines = [HEX_RUN.findall(line) for line in recording.splitlines()]
    values = [
        bytes.fromhex(re.sub(rb"^0x|[ :-]", b"", max(runs, key=len)).decode())
        for runs in lines
        if runs
    ]

    # Logs can also have status messages.
    return b"".join(value for value in values if value[0] == VERSION)


def packets(data):
    """Yields (sequence, lost, [(time, id, flags, data)]) for each packet."""
    at = 0

    while at < len(data):
        try:
            version, count, sequence, lost, time = HEADER.unpack_from(data, at)

            if version != VERSION:
                raise ValueError(f"unknown packet at byte {at}")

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

                at += size
                time += delta
                frames.append((time, can_id, flags, payload))
        except struct.error:
            raise ValueError("the recording ends in the middle of a packet")

        yield sequence, lost, frames


def candump(time, can_id, flags, payload):
    dlc = flags & 15
    text = f"{can_id:08X}#" if flags & 0x80 else f"{can_id:03X}#"
    text += f"R{min(dlc, 8) or ''}" if flags & 0x40 else payload.hex().upper()
    text += f"_{dlc:X}" if dlc > 8 else ""

    return f"({time // 1000000:010}.{time % 1000000:06}) can0 {text}"


def main():
    if len(sys.argv) > 1:
        with open(sys.argv[1], "rb") as file:
            recording = file.read()
    else:
        recording = sys.stdin.buffer.read()

    expected = None
    first_lost = None
    lost = frame_count = missing = 0

    try:
        for sequence, lost, frames in packets(to_bytes(recording)):
            if expected is not None:
                missing += (sequence - expected) & 0xFFFFFFFF

            first_lost = lost if first_lost is None else first_lost
            expected = sequence + len(frames)
            frame_count += len(frames)

            for frame in frames:
                print(candump(*frame))
    except ValueError as error:
        print(f"Error: {error}", file=sys.stderr)
        sys.exit(1)
    finally:
        # The device's number includes frames that never got a sequence number.
        print(
            f"{frame_count} frames. Missing between them: {missing}. The device "
            f"counted {lost} lost, {first_lost or 0} of them before the first "
            "packet.",
            file=sys.stderr,
        )


if __name__ == "__main__":
    main()
