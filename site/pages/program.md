# Write software for the CAN Bridge

Everything that a program needs, for people and for AI agents. [The protocol](protocol.md) has every byte.
Each of these pages has a Markdown version, and [llms-full.txt](llms-full.txt) has all of them in one file.

## Which way to use

| You want | Use |
| --- | --- |
| A program on a computer that also works with other adapters | **slcan** over USB, with a library such as python-can |
| Bluetooth, on a phone or in a web page | The adapter's **own protocol** over Bluetooth LE |
| Over USB: exact times, a count of lost frames, filters, or the frames from before you connected | The **own protocol** over USB |

The own protocol has the same commands, answers and frames over Bluetooth and USB. Only what is around them differs.

## Facts

| | |
| --- | --- |
| CAN | Classic CAN (2.0A and 2.0B), 11-bit and 29-bit IDs, remote frames. No CAN FD. |
| Bit rates | 10, 20, 50, 83.3, 100, 125, 250, 500 and 1000 kbit/s. The own protocol can also find it, from 125 kbit/s. |
| USB | Serial port (CDC), IDs `303A:4001`, name "Revvia CAN Bridge". Any speed. DTR must be on. |
| Bluetooth | LE, name "Revvia CAN Bridge", one connection, paired (bonded) and encrypted |
| Service | `66672b05-00fb-4821-8b46-04de55caecf4` |
| Status, read and notify | `a7cbf861-3ae6-41d6-9f03-8ccd1135b6b8` |
| Frames, notify | `2ec34966-91c5-486c-bf1b-13dad0a9e9ac` |
| Command, write and notify | `cfb37bcc-2fe4-41b6-89f0-cfcaa285dec1` |
| Number format | Lowest byte first, in everything except slcan |
| Memory | The last 4096 frames |
| Filter | Up to 32 ranges of IDs to keep, or to leave out |
| After power-up | Only listens, at 250 kbit/s |

## The commands at a glance

| Bytes | Command |
| --- | --- |
| `01` | Version, and what this adapter can do |
| `02 FA 00` | Bit rate: 250 kbit/s. `02 00 00` finds it. |
| `03 00` | Start the frames. `03 01` begins with the ones in memory. |
| `04` | Stop the frames |
| `05` | Clear the memory and the counters |
| `06 01`, `06 00` | Turn on sending, or only listen |
| `07` to `0A` | Filter |
| `14 00 02 23 01 AA BB` | Send the frame `123#AABB`, without a pause before it |

The answer is the first byte with `80` added, and then a result. 0 is ok: `01` gets `81 00 …`.

## Mistakes that are easy to make

**Everywhere**

- **Set the bit rate before you turn on sending.** A wrong one disturbs the bus, and the adapter doesn't check it.
- **Turn on sending again for each connection.** Each one begins with only listening.
- **End a filter that you don't want,** with `07`. It stays until the adapter starts again, also for the next program.
- **Ask for the [features](protocol.md#features),** and don't guess them from the version. Ignore bits and bytes
  at the end that you don't know.

**With slcan**

- The answer `z` or `Z` says that the frame waits to be sent, not that it was. Your own frames don't come back.
- python-can doesn't tell you when the adapter refuses a bit rate or a frame. If nothing arrives, check them.
- `S7` is refused, because programs don't agree on what it means.
- End a command with a carriage return (`0D`), not with a line feed. The error answer is `07`, without a carriage return.

**With the own protocol**

- Write one command, and wait for its answer before the next.
- **Over USB, answer each status with `K`,** or the connection ends after 5 seconds. Nothing tells you about
  that: the status, which comes every second, just stops.
- `02 00 00` is answered at once. The search goes on until the bit `08` in the status is gone.
- **Over Bluetooth, read the status first.** That starts pairing. While the answer is empty, read again.
- **Over Bluetooth, ask for a large MTU** (247 or more) where the system lets you. Frames need at least 41, and the
  status 47. Keep each command within the MTU minus 3 bytes.
- **In a web page, turn everything off before you disconnect:** write `06 00`, wait for the answer, and write `04`.
  Chrome on Linux keeps the connection of a paired adapter, and sending would stay on. Closing the page may do
  the same, so also begin each connection with `06 00`. When you connect again in the
  same page, call `stopNotifications()` before `startNotifications()`, or no answers arrive there.
- Start the frames with `03 00` before you send a request, or you miss the answer to it.

## Python, with python-can

Works with every slcan adapter. [Download](examples/slcan_python_can.py)

{{example slcan_python_can.py python}}

## Python, with the own protocol over USB

Needs only pyserial. It shows when the adapter received each frame, which ones were its own, and how many were
lost. [Download](examples/native_usb.py)

{{example native_usb.py python}}

## Web page, with Bluetooth

[Try it here](examples/web-bluetooth.html), in Chrome or Edge, or on Android. Save that page to get the code. It has
no other files.

{{example web-bluetooth.html html}}

## Test without hardware

The firmware's tests run it on a computer, with an imitated CAN bus. For this website,
[a small program](https://github.com/Revvia/can-bridge/blob/master/site/test/firmware.cpp) gives it a serial port,
so your software can talk to the real firmware without an adapter. On Linux or macOS, with g++:

```sh
git clone https://github.com/Revvia/can-bridge.git
cd can-bridge
site/test/firmware.sh
```

It prints the name of the port. On this bus, the frames `100` to `10F` arrive all the time, and a device answers `123` with two frames `456`.

## Share it

Did you write something that uses the CAN Bridge?
[Tell us](https://github.com/Revvia/can-bridge/issues), and we add it here.
