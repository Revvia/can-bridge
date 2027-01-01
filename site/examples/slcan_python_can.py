#!/usr/bin/env python3
"""Record with the CAN Bridge over USB, and optionally send one frame first.

    pip install "python-can>=4.7" pyserial
    python3 slcan_python_can.py /dev/ttyACM0 --bitrate 250000
    python3 slcan_python_can.py /dev/ttyACM0 --bitrate 250000 --send 123#AABB

Without --send, the adapter only listens. Versions of python-can before 4.4.2 ignore that
without a word. This works with every slcan adapter.
"""

import argparse
import time

import can


def parse_frame(text):
    """123#AABB has an 11-bit ID, and 00000123#AABB a 29-bit one, as with cansend."""
    can_id, data = text.split("#")

    return can.Message(
        arbitration_id=int(can_id, 16),
        is_extended_id=len(can_id) > 3,
        data=bytes.fromhex(data),
    )


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("port", help="such as /dev/ttyACM0 or COM5")
    parser.add_argument("--bitrate", type=int, default=250000)
    parser.add_argument("--send", type=parse_frame, metavar="ID#DATA")
    parser.add_argument("--seconds", type=float, default=10)
    args = parser.parse_args()

    with can.Bus(
        interface="slcan",
        channel=args.port,
        bitrate=args.bitrate,
        listen_only=args.send is None,
    ) as bus:
        if args.send:
            bus.send(args.send)

        end = time.monotonic() + args.seconds

        while (left := end - time.monotonic()) > 0:
            if message := bus.recv(timeout=left):
                print(message, flush=True)


if __name__ == "__main__":
    main()
