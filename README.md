# Revvia Adapter

Firmware for a small homemade adapter that listens to the CAN bus between a motor
controller and its vehicle, and sends what it hears to a phone over Bluetooth. It is
meant to become an adapter for [Revvia](https://revvia.github.io/), which works with
the controller. The vehicle can be anything that has one: a motorcycle, a scooter, a
go-kart or something homemade.

**Nothing here was tried on real hardware yet.** See [Untested](#untested).

Version 1 only listens:

- The firmware can't send, acknowledge or disturb anything on the bus. The one
  exception is [the moment of switching on](#the-moment-of-switching-on).
- It records frames with their time, and streams them over Bluetooth and USB.
- It counts everything that got lost.
- It can find the bit rate by itself, also only by listening.
- It can record only chosen CAN IDs.

The structure for sending exists but is turned off. How the controller's settings
travel over the CAN bus has not been measured, so this can't read or change them.

From unpacking to the first recording: [what you need](#what-you-need),
[flashing](#flashing), [first start](#first-start), [wiring](#wiring),
[recording](#recording). Do them in this order. The first start is before anything
touches the vehicle.

## The important warnings

- **Only 5 V.** The adapter must never get the voltage of the vehicle's battery, or
  12 V.
- **Never have two supplies at once.** The 5 V from the vehicle and a computer's USB-C
  feed the same line inside, and the vehicle's ground would be connected to the
  computer. Disconnect one before you connect the other.
- **Never plug a cut USB cable into a computer or a charger.** Label it.
- **Connect and power the adapter only while the vehicle is parked.** Parked means:
  the wheels can't move the vehicle, and nobody is riding it. Never plug it in, reset
  it or flash it while riding. [Here is why](#the-moment-of-switching-on).

## What you need

- [M5Stack AtomS3-Lite](https://docs.m5stack.com/en/core/AtomS3%20Lite): ESP32-S3
  with Bluetooth LE, a color LED and a button
- [M5Stack Atomic CAN Base](https://docs.m5stack.com/en/atom/Atomic%20CAN%20Base)
  (A103): isolated CAN transceiver CA-IS3050G, without a termination resistor. A
  working vehicle has its own termination, so don't add one there.
- 5 V for the adapter: a Grove cable (HY2.0-4P), or wire and a soldering iron. M5Stack's
  contents list for the AtomS3-Lite has **no Grove cable**, so it may not be included.
- A multimeter
- A USB-C cable that carries data, for flashing

M5Stack rates the AtomS3-Lite for 0 to 40 °C. Treat the CAN base the same; its page
has no number. Don't leave them on the vehicle in frost or in summer sun.

## Flashing

This needs [PlatformIO](https://platformio.org/). It was tested with version 6.1.18.
Everything else has fixed versions in `platformio.ini`.

```sh
python3 -m venv ~/.platformio/penv
~/.platformio/penv/bin/pip install platformio==6.1.18
~/.platformio/penv/bin/pio --version
```

If `pio` stopped working after an update of Python (`No module named 'platformio'`),
add `--clear` to the first command. It empties that one folder and nothing else. A
`pio` that was a link into this folder then works again. Otherwise write the long path.

On Linux, uploading also needs PlatformIO's
[udev rules](https://docs.platformio.org/en/latest/core/installation/udev-rules.html).

```sh
pio test -e native                    # tests, no hardware needed
python3 -m unittest discover tools    # tests of the converter
pio run                               # build
pio run -t upload                     # flash, adapter only connected to USB-C
```

If it isn't found, hold the reset button on the side until the green light inside
comes on, about 2 seconds, and then release it. That is the download mode. Try again.

## First start

At a desk, with the adapter only connected to the computer's USB-C, and nothing on the
CAN terminal.

1. After flashing, the LED **pulses slowly in blue**: it waits for a phone. When it
   shows a long red light with short gaps, the CAN hardware didn't start; stop here.
2. On the phone, install an app that shows Bluetooth services, for example nRF Connect.
3. **Hold the adapter's button for 3 seconds until the LED blinks in cyan** (blue-green),
   once per second. Release it. You now have 60 seconds.
4. In the app, connect to **"BLE Adapter"** and read the status characteristic (the
   table with the long numbers is [below](#bluetooth-protocol)). The phone asks whether
   to pair. Accept. There is no code.
5. The LED is **green for 2 seconds**: this phone is paired. Then it is steady blue:
   connected, and the bus is quiet. The pairing time is over now.
6. Disconnect and connect again. It must become steady blue without the button. If it
   doesn't, read the status once more.
7. Write `01` to the command characteristic with notifications turned on. The answer
   begins with `81 00`.
8. Hold the button for 10 seconds, until the LED is **white**. All phones are forgotten.
   Also remove "BLE Adapter" in the phone's Bluetooth settings, and pair again.

### Is it really silent?

Do this before the adapter touches a vehicle. It needs a small bus on the desk: H to H,
L to L, and about 60 ohms between H and L (two resistors of 120 ohms).

**With only one USB CAN adapter** and a program such as
[cangaroo](https://github.com/OpenAutoDiagLabs/CANgaroo) on Linux, you can check that
this adapter doesn't acknowledge:

1. Set the USB CAN adapter to 250 kbit/s, in its normal mode, and send a frame.
2. This adapter's LED must show some green or red, so it hears something.
3. The USB CAN adapter must report that nobody acknowledged: an error, or a frame that
   is never finished. If sending succeeds, this adapter is **not** silent.

What one USB CAN adapter can't show is whether this adapter sends error frames at a
wrong bit rate, or what happens while it is switched on. That needs one of these:

- **a second CAN device**: the two exchange frames at 250 kbit/s, and this adapter is
  set to 500 (`02 F4 01`). Their error counters must stay the same.
- **an oscilloscope** on pin G5, where the adapter would send: it must stay high.

## Wiring

Four things have to be connected:

| From the vehicle | To |
| --- | --- |
| CAN H | CAN base, terminal **H** |
| CAN L | CAN base, terminal **L** |
| 5 V | the adapter's 5 V |
| Ground of the 5 V | the adapter's ground |

The label of the base's terminal says H, L, X, G. Leave X empty.
G is the ground of the base's isolated CAN side. It is also empty in the example below. If
there are errors although the bit rate is right, try connecting it to the ground of the
vehicle's CAN bus.

**Go by the letters H and L, not by the colors.** M5Stack's label has H on blue and L on
green. In a USB cable, the *green* wire usually is data +, and it goes to H in the
example below. So green doesn't go to green.

### 5 V and ground

Either way, disconnect USB-C first.

- **Grove cable**, in the port of the AtomS3-Lite: red is 5 V and black is ground.
  Insulate yellow and white, each by itself. Check the colors with the multimeter.
- **Soldering**: the CAN base's
  [schematic](https://docs.m5stack.com/en/atom/Atomic%20CAN%20Base) has 5 V on pin 3
  and ground on pin 4 of its 4-pin header (P2). They meet the pins **5V** and **G** of
  the AtomS3-Lite, whose [pin map](https://docs.m5stack.com/en/core/AtomS3%20Lite) has
  them at the end of the row, with G nearest to the Grove port. Solder the wires to
  these two pins of the base's header, on the board. Pull on them carefully, and make
  sure that the wires can't move.

The 5 V go straight to the inside of the adapter through both ways, without a diode. That
is why there must never be two supplies.

### Checks before connecting

With nothing powered and nothing plugged in, with the multimeter:

1. Each wire reaches the terminal or pin that you mean.
2. No two of the four wires are connected to each other. Between H and L there can be a
   resistance of the CAN base, but not nearly 0.

Then, with only the vehicle's side powered and the adapter still disconnected:

3. The 5 V wire has about 5 V against ground, and not the other way around. Not more
   than 5.5 V.

### Example: Sondors Metacycle

The USB port in the phone compartment of this motorcycle has CAN on its data wires, as
owners [found out](https://metacyclopedia.github.io/connect-through-usb-port/). They
report 250 kbit/s. On some, the port only has the two power contacts. Then this can't
work.

Cut a USB cable and keep the end with the USB-A plug. Cheap cables use other colors, so
find out with the multimeter which wire belongs to which of the four contacts. The two
outer contacts are the supply. To know which of them is contact 1, plug the cable into the
parked motorcycle with the bare wires apart, and measure: it is the one with +5 V.

| Contact | Usual color | Goes to |
| --- | --- | --- |
| 1, outside, +5 V | Red | 5 V of the adapter |
| 2, data - | White | CAN base, **L** |
| 3, data + | Green | CAN base, **H** |
| 4, outside, ground | Black | Ground of the adapter |

To connect the blue programming cable at the same time, use a **passive splitter**: one
plug, two sockets, nothing else inside. A USB hub doesn't work, because these wires
don't carry USB here. Many splitters carry data to only one socket, so check it before,
with nothing plugged in:

- All four contacts of the plug are connected straight through to the same contacts in
  **both** sockets. The two in the middle matter most: they are CAN.
- No contact is connected to another one.

The splitter's plug goes only into the motorcycle. Leave the red and the black wire of
the blue cable insulated, as always.

### Other vehicles

Find CAN H, CAN L and ground in the wiring diagram of your controller or vehicle, and
check them. The bit rate must be checked, too: a start is always at 250 kbit/s, and the
adapter can find 125, 250, 500 and 1000. If the vehicle has no 5 V, you need a converter
to 5 V that is made for the battery's full voltage. A USB power bank
should also work. Then connect the base's G to the vehicle's ground, so that both sides
have a common ground. Neither was tried.

## Recording

1. The vehicle is parked. Connect the adapter, then switch the vehicle on. Without
   power, the controller says nothing.
2. The LED should have green in it. When it blinks red, the bit rate is wrong: use the
   command `02 00 00` to find it. When it stays blue, nothing arrives: H and L may be
   swapped, a wire is loose, or the bus is quiet.
3. In nRF Connect, connect to "BLE Adapter". On Android, **request an MTU of 517**. With
   the smallest MTU, frames don't fit and nothing is sent.
4. Turn on notifications of the command characteristic, the status and the frames.
5. Look at the status: the bit rate must be right, and no filter should be on.
6. Write `03 00` to the command characteristic. The LED flickers in green.
7. First record a minute while nothing else happens. Then do what you want to see, and
   note the time of each step. For the Votol software with the blue cable: connect, read
   the settings, and let it show live values for a while.
8. Write `04` to stop. Save the log and convert it:

   ```sh
   tools/ble2candump.py log.txt > recording.log
   ```

`recording.log` has the format of `candump -l`, and `canplayer` can read it. Its lines
with `#` are remarks: which time in the phone's log belongs to the first frame, where a
new recording begins, and where a filter was on. For programs that don't like them,
remove them with `grep -v '^#'`. The times are seconds since the adapter was switched on.
The converter also reports whether anything is missing or damaged.

At a desk, the same format comes out of USB: `pio device monitor`. A line like
`# lost 12 frames` tells when the computer was too slow. Because the adapter never
acknowledges, a test bus needs two other devices.

### How much fits through Bluetooth

By calculation, for frames with 11-bit IDs and a bus that is completely full. Nothing of
this was measured.

| Bus | Frames per second | Bluetooth data | Memory lasts |
| --- | --- | --- | --- |
| 250 kbit/s, 8 bytes in each frame | 2252 | 31 kB/s | 1.8 s |
| 250 kbit/s, empty frames | 5319 | 28 kB/s | 0.8 s |
| 500 kbit/s, 8 bytes in each frame | 4504 | 61 kB/s | 0.9 s |
| 1 Mbit/s, 8 bytes in each frame | 9009 | 123 kB/s | 0.45 s |

Bluetooth LE carries at most about 100 kB/s at its normal speed, and many phones do much
less. The adapter asks for the double speed, but the phone decides. So **a full
1 Mbit/s bus can be too much**. A real bus is usually not full. When frames get lost,
the status and the converter say so.

The adapter's memory has the last 4096 frames. Stay connected while recording.

### Recording only some IDs

When a fast bus is too much, record only what is interesting. For example, 2 of 10
equally frequent IDs on the full 1 Mbit/s bus need only about 25 kB/s.

The filter has up to 16 single IDs or ranges. After a start it is off. It is sent in
steps, and nothing changes before the last one:

| Write | |
| --- | --- |
| `08` | Begin a new filter |
| `09 00 FE 03 00 00 FF 03 00 00` | Add the standard IDs 3FE to 3FF |
| `09 01 34 12 00 00 34 12 00 00` | Add the extended ID 1234 |
| `0A 02` | Use these 2 |

`07` records everything again. Frames that are left out are counted, but not as lost.
The filter only chooses what is kept in memory. The CAN hardware still receives
everything: a filter in the hardware can't be changed without closing the bus, and it
can't match several exact ranges. This filter has nothing to do with the list of frames
that may be sent.

## LED

| Pattern | Color | Meaning |
| --- | --- | --- |
| Slow pulse, 3 seconds | Blue | Waiting for a paired phone |
| The same, with one blink in the dark part | Blue, green blink | Waiting for a paired phone, and frames arrive |
| Steady | Blue | A paired phone is connected, the bus is quiet |
| Fast even flicker, 4 per second | Green | A paired phone is connected, receiving |
| Even blinking, once per second | Cyan | A new phone can pair, for up to 60 seconds. Also while the button is held long enough for that. |
| Steady for 2 seconds | Green | A new phone was paired |
| Steady for 4 seconds | White | All phones are forgotten |
| 3 short blinks, then a pause | Red | Errors on the bus in the last 2 seconds |
| 1 second on, half a second off | Red | The CAN hardware doesn't start |
| 2 short blinks, then a pause | Purple | Sending is allowed at the moment |
| Long flash of 0.4 seconds | Orange | A frame was really sent |

The last two can't happen in version 1. A busy bus doesn't make anything faster. The
brightness is in `led_patterns.h`.

Red blinking usually means the wrong bit rate. Swapped H and L usually look like a quiet
bus.

## Button

| Press | |
| --- | --- |
| Short, under 1 second | For sending, in a later version |
| 3 to 10 seconds, then release | One new phone can pair, for 60 seconds. Disconnects the phone that is connected. |
| 10 seconds | Forgets all phones |

## Pairing

There is no code. **Holding the button is what allows pairing.** Each time allows one new
phone, and then the time is over. Up to 8 phones are remembered, and they reconnect
without the button. Outside the pairing time, no phone is added, and none can take the
place of a known one. Only a paired phone with an encrypted connection can read anything
or send commands. Others are disconnected after some seconds.

What remains:

- **During the seconds of pairing, someone nearby with special equipment could get
  between the phone and the adapter.** They could then read and change everything that
  the phone can. The project accepts this risk, also for a later version that can send
  (decided on 2026-12-26). If you don't, pair where nobody else is near.
- If a stranger's device pairs first, yours fails. Then hold the button for 10 seconds
  to forget all phones, and start again.
- Anyone near can see that a device named "BLE Adapter" is there, and recognize it again
  by its Bluetooth address. A changing address would be more private, but could break
  reconnecting from a web page in Chrome.
- A stranger can take the only connection for some seconds, again and again. This can
  lock you out as long as they are near, but they get nothing.
- When a phone forgot the adapter, or the other way around, remove it on both sides and
  pair again. When 8 phones are stored, forget them all to add another one.

## Bluetooth protocol

The adapter advertises as "BLE Adapter" and has one service, which it doesn't advertise.
One phone can be connected. All numbers have the lowest byte first.

| | UUID | |
| --- | --- | --- |
| Service | `66672b05-00fb-4821-8b46-04de55caecf4` | |
| Status | `a7cbf861-3ae6-41d6-9f03-8ccd1135b6b8` | read, notify |
| Frames | `2ec34966-91c5-486c-bf1b-13dad0a9e9ac` | notify |
| Command | `cfb37bcc-2fe4-41b6-89f0-cfcaa285dec1` | write, notify |

Everything, also turning on notifications, needs an encrypted connection with a bond (LE
Secure Connections, "Just Works").

**Read the status first after connecting.** That makes the phone encrypt or pair. When
the answer is empty, the adapter hasn't finished that yet: read again after a moment.

In a web page with Web Bluetooth:

```js
const device = await navigator.bluetooth.requestDevice({
    filters: [{ name: "BLE Adapter" }],
    optionalServices: ["66672b05-00fb-4821-8b46-04de55caecf4"],
});
```

Then connect, read the status, and only then turn on notifications and write. Chrome
[leaves pairing to the system](https://chromium.googlesource.com/chromium/src/+/main/content/browser/bluetooth/README.md)
on Android and macOS. On Windows and Linux it pairs by itself, and in its
[source](https://chromium.googlesource.com/chromium/src/+/main/content/browser/bluetooth/web_bluetooth_service_impl.cc)
a failed read starts pairing in more cases than a failed write. On Linux, Web Bluetooth
is [not fully supported](https://github.com/WebBluetoothCG/web-bluetooth/blob/main/implementation-status.md).
None of this was tried with the adapter.

### Commands

Turn on notifications of the command characteristic for the answers. Write one
command and wait for its answer before the next.

| Bytes | Command |
| --- | --- |
| `01` | Version |
| `02`, bit rate (2 bytes) | Bit rate in kbit/s: 125 (`02 7D 00`), 250 (`02 FA 00`), 500 (`02 F4 01`) or 1000 (`02 E8 03`). 0 (`02 00 00`) finds it, which takes up to 9 seconds and needs traffic. After a start it is 250. |
| `03`, history (1 byte) | Start the frames. History 0 begins now, 1 begins with the oldest frame in memory. |
| `04` | Stop the frames. Recording into memory continues. |
| `05` | Clear the memory and all counters. The numbers of the frames continue, so there can be a gap. |
| `06`, mode (1 byte), seconds (1 byte) | Mode 0 with 0 seconds only listens. Mode 1 with 1 to 60 seconds asks to allow sending, which version 1 always refuses. |
| `07` | Record all IDs. This also ends a filter that was only begun. |
| `08` | Begin a filter |
| `09`, type (1 byte), first ID (4 bytes), last ID (4 bytes) | Add a range to the filter that was begun. Type 0 is standard, 1 is extended. Both IDs belong to the range. |
| `0A`, number of ranges (1 byte) | Use the filter that was begun. The number must be right, so that no range is missing. |

The answer is the first byte of the command with `80` added, then a result:

| Result | |
| --- | --- |
| 0 | Ok |
| 1 | Unknown command |
| 2 | Wrong length |
| 3 | Wrong value |
| 4 | Busy, or the bit rate can't change while sending is allowed |
| 5 | Nothing may be sent |
| 6 | The button must be pressed first |
| 7 | The bit rate isn't proven: too few frames without errors just now |
| 8 | The filter wasn't begun, is full, or has another number of ranges. Begin again. |

A command that isn't ok changes nothing, except that result 8 throws away the filter that
was begun. The one in use stays. A filter that was begun is also gone after
disconnecting; the one in use stays until the next start.

The answer to a successful version command continues with the firmware version (3 bytes),
the version of the status format (1), the version of the frame format (1), how many
frames fit in the memory (2) and how many ranges fit in the filter (1).

### Status

43 bytes, once per second and after each command. Newer versions may add fields at
the end. Notifications need an MTU of at least 46, but it can always be read.

| Offset | Size | |
| --- | --- | --- |
| 0 | 1 | Format, 1 |
| 1 | 1 | Bits: `01` frames are started, `02` sending is allowed, `04` the MTU is too small for frames, `08` finding the bit rate, `10` checked that the hardware is in listen-only mode, `20` an ID filter is on |
| 2 | 1 | Bus: 0 closed, 1 running, 2 bus-off |
| 3 | 1 | Mode: 0 listen-only, 1 normal |
| 4 | 2 | Bit rate in kbit/s |
| 6 | 1 | Transmit error counter. Always 0 while only listening, because the hardware doesn't count then. |
| 7 | 1 | Receive error counter, the same |
| 8 | 2 | Times of bus-off |
| 10 | 4 | Received frames, also those that the filter left out |
| 14 | 4 | Sent frames |
| 18 | 4 | Bus errors |
| 22 | 4 | Frames lost before they were in memory |
| 26 | 4 | Frames overwritten in memory before Bluetooth could send them |
| 30 | 8 | Microseconds since the start |
| 38 | 1 | Ranges in the ID filter, 0 when everything is recorded |
| 39 | 4 | Frames that the ID filter left out |

### Frames

Each notification has one packet with up to 255 frames. It needs an MTU of at least
40. A frame waits at most about 50 ms for others.

| Offset | Size | |
| --- | --- | --- |
| 0 | 1 | Format, `c2` |
| 1 | 1 | Number of frames |
| 2 | 4 | Number of the first frame. All frames in memory are numbered in the order they were received. A gap between two packets means that this many are missing. Frames that the filter left out have no number. |
| 6 | 4 | All frames lost so far, the sum of both kinds in the status |
| 10 | 4 | All frames that the ID filter left out so far |
| 14 | 8 | Time of the first frame in microseconds since the start |
| 22 | | The frames |

Each frame:

| Size | |
| --- | --- |
| 2 | Microseconds since the frame before it, 0 for the first |
| 1 | Bits: `80` extended ID, `40` remote frame, `20` sent by this adapter, `10` an ID filter was on, and the length code in the lowest 4 |
| 2 or 4 | ID, 4 bytes when it is extended |
| 0 to 8 | Data. A length code above 8 also means 8 bytes. A remote frame has none. |

The time is when the frame was taken from the CAN driver, not when it was on the bus.
Usually that is much less than a millisecond later, but after a busy moment several
frames can have almost the same time. The order is always right.

## Safety

### Listening only

The ESP32-S3's listen-only mode has a hardware bug: when there is an error, it still
sends an error frame. That would disturb the bus, especially at a wrong bit rate.
Espressif has a
[fix](https://github.com/espressif/esp-idf/blob/v4.4.7/components/driver/Kconfig)
(`TWAI_ERRATA_FIX_LISTEN_ONLY_DOM`), but it is turned off in the Arduino core. This
firmware does two things about it:

- While listening, the CAN controller's output goes to a pin that isn't connected to
  anything. The transceiver's input is held high, which means silent.
- It applies the same fix itself and reads it back. If that fails, it doesn't use the
  bus.

A watchdog restarts the adapter when it hangs. It then only listens, at 250 kbit/s.

### The moment of switching on

Before the firmware runs, it can't hold the transceiver's input high. Espressif's
[datasheet](https://www.espressif.com/sites/default/files/documentation/esp32-s3_datasheet_en.pdf)
(version 2.2, table 2-2) lists a low pulse of about 60 µs on GPIO5 while the chip gets
its power, and G5 is where the CAN base has this input. Low means "send". So the
adapter can disturb the bus for this moment: at 250 kbit/s that is about 15 bits, enough
to destroy a frame, which the others then repeat. Whether the pulse really reaches the
bus wasn't measured. The transceiver gets its own supply at the same time.

That is why the adapter must only be connected, switched on, reset and flashed while the
vehicle is parked. It should stay on for the whole recording.

**For an adapter that can't send at all**, disconnect G5: remove pin 2 (`CAN_TX`) of the
base's 5-pin header P1, so that it doesn't touch the AtomS3-Lite. Then connect the base's
side of it to the 3.3 V on pin 1 of the same header, so that the transceiver's input is
always high. Check afterwards that pin 1 and pin 4 of the 4-pin header (ground) aren't
connected. Receiving works as before. This can't be combined with a later version that
sends.

### Sending

Sending would need all of this:

- a frame on the allowlist in `main.cpp`, which is empty, and the build fails when it
  is changed without also changing the check next to it
- a short press on the button while a paired phone is connected, at most 15 seconds
  before the command
- the command from the same phone, in the same connection, which is valid for at most 60
  seconds
- a bit rate that was just proven right: at least 50 frames without an error between
  them, the last one less than a second ago

It ends by itself, after another press, when Bluetooth disconnects or a phone connects,
and after a bus-off. The CAN task also checks the time and the bit rate by itself, and
never sends while it looks for the bit rate.

[Before sending](docs/before-sending.md) has what was decided and what must be measured
first.

## Pins

| Use | GPIO | Source |
| --- | --- | --- |
| LED (WS2812C) | 35 | Pin map on the [AtomS3-Lite page](https://docs.m5stack.com/en/core/AtomS3%20Lite), and [M5Unified](https://github.com/m5stack/M5Unified/blob/master/src/M5Unified.inl) |
| Button, low when pressed | 41 | Same pin map |
| To the transceiver's TXD (its input) | 5 | See below |
| From the transceiver's RXD (its output) | 6 | See below |

The schematic on the CAN base's page has `CAN_TX` on pin 2 and `CAN_RX` on pin 3 of
the 5-pin header, below 3.3 V. `CAN_TX` goes to TXD of the CA-IS3050G and `CAN_RX`
comes from RXD. The AtomS3-Lite's pin map has G5 and G6 at these places. M5Stack's
[example](https://docs.m5stack.com/en/arduino/projects/atomic/atomic_can_base) for
the AtomS3R, which has the same header, also uses 5 for TX and 6 for RX. G7, G8, G38
and G39 are not connected in the base.

## Code

- `lib/adapter_core`: everything that needs no hardware, with tests in `test`
  - `frame_ring.h`, `frame_stream`: the memory and the Bluetooth packets
  - `candump`, `command`, `status`: the formats
  - `id_filter`: which IDs are recorded
  - `bitrate_detector`, `rate_proof.h`: finding the bit rate and being sure of it
  - `pairing`: who may pair and who may use the adapter
  - `button.h`, `led_events.h`, `led_patterns`, `loss_report.h`
  - `transmit_gate`: decides what may be sent
- `src/can_bus`: the CAN driver and its task. `test/test_can` runs it with imitated
  hardware.
- `src/ble_link`: the Bluetooth service
- `src/main.cpp`: connects everything
- `tools/ble2candump.py`: converts a saved Bluetooth recording

It uses the Arduino core because it has a CAN (TWAI) driver with error counters, works
with NimBLE, which is much smaller than the other Bluetooth stack, and needs no large
download. There is no WiFi and no update over the air.

## Untested

Only the logic was tested, on a computer. These need the real parts:

- Everything on the device: LED, button, Bluetooth, USB, watchdog, memory use
- Pairing: with Android, and with Web Bluetooth in Chrome on each system. Also that it is
  really refused outside the pairing time, and that known phones reconnect.
- That the adapter is really silent, and what happens while it is switched on
- How many frames per second Bluetooth can carry
- That the log of nRF Connect can be converted. The tests use the format of a log in
  [Nordic's forum](https://devzone.nordicsemi.com/).
- The bus itself. For the Metacycle, 250 kbit/s is only what people reported, and the CAN
  IDs `3ff` for the software and `3fe` for the controller come from the settings of the
  Votol software.

## License

[MIT](LICENSE)
