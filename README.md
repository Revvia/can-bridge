# Revvia Adapter

Firmware for a small homemade adapter that listens to the CAN bus of a Sondors
Metacycle and sends what it hears to a phone over Bluetooth. It is meant to
become an adapter for [Revvia](https://revvia.github.io/).

**Nothing here was tried on real hardware yet.** See [Untested](#untested).

Version 1 only listens:

- It can't send, acknowledge or disturb anything on the bus. It is always like
  this after a start.
- It records frames with their time, and streams them over Bluetooth and USB.
- It counts everything that got lost.
- It can find the bit rate by itself, also only by listening.

The structure for sending exists but is turned off. How the controller's settings
travel over the CAN bus has not been measured, so this can't read or change them.

## Hardware

- [M5Stack AtomS3-Lite](https://docs.m5stack.com/en/core/AtomS3%20Lite): ESP32-S3
  with Bluetooth LE, a color LED and a button
- [M5Stack Atomic CAN Base](https://docs.m5stack.com/en/atom/Atomic%20CAN%20Base)
  (A103): isolated CAN transceiver CA-IS3050G, without a termination resistor. The
  bike has its own termination, so don't add one.

M5Stack rates the AtomS3-Lite for 0 to 40 °C. Treat the CAN base the same; its page
has no number. Do not leave them on the bike in frost or in summer sun.

### Pins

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

## Wiring

The Metacycle's USB port in the phone compartment has CAN on its data wires. Cut a
USB cable, keep the end with the USB-A plug, and connect:

| Wire in the cut USB cable | Goes to |
| --- | --- |
| Green (data +) | CAN base, H |
| White (data -) | CAN base, L |
| Red (+5 V) | Grove cable, red |
| Black (ground) | Grove cable, black |

- Insulate the yellow and the white wire of the Grove cable, each by itself.
- Leave the base's unconnected terminal and its G terminal empty.
- **Cheap cables use other colors.** Before connecting anything, find out with a
  multimeter which wire goes to which contact of the plug. Then plug it into the
  bike and check that red and black really have 5 V, the right way around.
- Some bikes only have the two power wires at this port. Then this can't work. See
  [Metacyclopedia](https://metacyclopedia.github.io/connect-through-usb-port/).

> **Warning: never plug the cut cable into a computer or a charger.** It is only
> for the bike.
>
> **Warning: never have the bike's 5 V and a computer's USB-C connected at the same
> time.** Both would feed the same 5 V line, and the ground of the bike would be
> connected to the computer. Unplug the adapter from the bike before you connect
> USB-C.

## Building and flashing

Needs [PlatformIO](https://platformio.org/). All versions are fixed in
`platformio.ini`.

```sh
pio test -e native                    # tests, no hardware needed
python3 -m unittest discover tools    # tests of the converter
pio run                               # build
pio run -t upload                     # flash, adapter only connected to USB-C
```

If it isn't found, hold the reset button on the side for 2 seconds to get into
download mode, and try again.

It uses the Arduino core because it has a CAN (TWAI) driver with error counters,
works with NimBLE, which is much smaller than the other Bluetooth stack, and needs
no large download. There is no WiFi and no update over the air.

## LED

| Pattern | Color | Meaning |
| --- | --- | --- |
| Slow pulse, 3 seconds | Blue | Waiting for Bluetooth |
| The same, with one blink in the dark part | Blue, green blink | Waiting for Bluetooth, and frames arrive |
| Steady | Blue | Connected, the bus is quiet |
| Fast even flicker, 4 per second | Green | Connected, receiving |
| 3 short blinks, then a pause | Red | Errors on the bus in the last 2 seconds |
| Steady | Red | The CAN hardware doesn't start |
| 2 short blinks, then a pause | Purple | Sending is allowed at the moment |
| Long flash of 0.4 seconds | Orange | A frame was really sent |

The last two can't happen in version 1. A busy bus doesn't make anything faster. The
brightness is in `led_patterns.h`.

Red blinking usually means the wrong bit rate, or H and L are swapped.

## Recording what the blue cable and the bike say to each other

This is needed to find out how settings travel over the bus.

1. Connect the adapter to the bike as above. Connect the H and L of the blue
   programming cable to the same green and white wires. Leave its positive and
   negative wires insulated, as always. Now both are on the bus together.
2. The LED should show green in between, even without a phone. When it blinks red, use
   the command to find the bit rate.
3. On the phone, use an app that shows Bluetooth services and saves a log, for
   example nRF Connect. Connect to "Revvia Adapter" and **request an MTU of 517**.
   With the smallest MTU, frames don't fit and nothing is sent.
4. Turn on notifications of the frame characteristic, and write `03 00` to the
   command characteristic.
5. First record a minute without the software running. Then connect the software to
   the blue cable, read the settings, and let it show the live values for a while.
   Note the time of each step.
6. Write `04` to stop. Save the log and convert it:

   ```sh
   tools/ble2candump.py log.txt > bike.log
   ```

`bike.log` has the format of `candump -l`. `canplayer` and other CAN programs can
read it. The converter reports whether frames are missing.

The adapter's own memory has the last 4096 frames. That is only 2 seconds of a
completely full bus at 250 kbit/s, so stay connected while recording.

At a desk, the same format comes out of USB: `pio device monitor`. A line like
`# lost 12 frames` tells when the computer was too slow. Because the adapter never
acknowledges, a test bus needs two other devices.

## Bluetooth protocol

The adapter advertises as "Revvia Adapter" and has one service. One phone can be
connected. All numbers have the lowest byte first.

| | UUID | |
| --- | --- | --- |
| Service | `66672b05-00fb-4821-8b46-04de55caecf4` | |
| Status | `a7cbf861-3ae6-41d6-9f03-8ccd1135b6b8` | read, notify |
| Frames | `2ec34966-91c5-486c-bf1b-13dad0a9e9ac` | notify |
| Command | `cfb37bcc-2fe4-41b6-89f0-cfcaa285dec1` | write, notify |

### Commands

Turn on notifications of the command characteristic for the answers. Write one
command and wait for its answer before the next.

| Bytes | Command |
| --- | --- |
| `01` | Version |
| `02`, bit rate (2 bytes) | Bit rate in kbit/s: 125, 250, 500 or 1000. 0 finds it, which takes up to 9 seconds. After a start it is 250. |
| `03`, history (1 byte) | Start the frames. History 0 begins now, 1 begins with the oldest frame in memory. |
| `04` | Stop the frames. Recording into memory continues. |
| `05` | Clear the memory and all counters |
| `06`, mode (1 byte), seconds (1 byte) | Mode 0 with 0 seconds only listens. Mode 1 with 1 to 60 seconds asks to allow sending, which version 1 always refuses. |

The answer is the first byte of the command with `80` added, then a result: 0 ok, 1
unknown command, 2 wrong length, 3 wrong value, 4 busy, 5 nothing may be sent, 6 the
button must be pressed first. The answer to a successful version command continues
with the firmware version (3 bytes), the version of the status format (1), the
version of the frame format (1) and how many frames fit in the memory (2).

### Status

38 bytes, once per second and after each command. Newer versions may add fields at
the end. Notifications need an MTU of at least 41, but it can always be read.

| Offset | Size | |
| --- | --- | --- |
| 0 | 1 | Format, 1 |
| 1 | 1 | Bits: `01` frames are started, `02` sending is allowed, `04` the MTU is too small for frames, `08` finding the bit rate, `10` checked that the hardware is in listen-only mode |
| 2 | 1 | Bus: 0 closed, 1 running, 2 bus-off |
| 3 | 1 | Mode: 0 listen-only, 1 normal |
| 4 | 2 | Bit rate in kbit/s |
| 6 | 1 | Transmit error counter. Always 0 while only listening, because the hardware doesn't count then. |
| 7 | 1 | Receive error counter, the same |
| 8 | 2 | Times of bus-off |
| 10 | 4 | Received frames |
| 14 | 4 | Sent frames |
| 18 | 4 | Bus errors |
| 22 | 4 | Frames lost before they were in memory |
| 26 | 4 | Frames overwritten in memory before Bluetooth could send them |
| 30 | 8 | Microseconds since the start |

### Frames

Each notification has one packet with up to 255 frames. It needs an MTU of at least
36. A frame waits at most about 50 ms for others.

| Offset | Size | |
| --- | --- | --- |
| 0 | 1 | Format, `c1` |
| 1 | 1 | Number of frames |
| 2 | 4 | Number of the first frame. All frames are numbered in the order they were received. A gap between two packets means that this many are missing. |
| 6 | 4 | All frames lost so far, the sum of both kinds in the status |
| 10 | 8 | Time of the first frame in microseconds since the start |
| 18 | | The frames |

Each frame:

| Size | |
| --- | --- |
| 2 | Microseconds since the frame before it, 0 for the first |
| 1 | Bits: `80` extended ID, `40` remote frame, `20` sent by this adapter, and the length code in the lowest 4 |
| 2 or 4 | ID, 4 bytes when it is extended |
| 0 to 8 | Data. A length code above 8 also means 8 bytes. A remote frame has none. |

The time is when the frame was taken from the CAN driver, not when it was on the bus.
Usually that is much less than a millisecond later, but after a busy moment several
frames can have almost the same time. The order is always right.

## Safety

**Listening only.** The ESP32-S3's listen-only mode has a hardware bug: when there is
an error, it still sends an error frame. That would disturb the bus, especially at a
wrong bit rate. Espressif has a
[fix](https://github.com/espressif/esp-idf/blob/v4.4.7/components/driver/Kconfig)
(`TWAI_ERRATA_FIX_LISTEN_ONLY_DOM`), but it is turned off in the Arduino core. This
firmware does two things about it:

- While listening, the CAN controller's output goes to a pin that isn't connected to
  anything. The transceiver's input is held high, which means silent.
- It applies the same fix itself and reads it back. If that fails, it doesn't use the
  bus.

For a moment after power on, before the firmware runs, the transceiver's input is not
driven. The transceiver pulls it up weakly by itself.

**Sending** would need all of this:

- a frame on the allowlist in `main.cpp`, which is empty, and the build fails when it
  is changed without also changing the check next to it
- a press on the adapter's button, at most 15 seconds before the command
- the command, which is valid for at most 60 seconds

It ends by itself, after another press, when Bluetooth disconnects, when the bit rate
changes and after a bus-off. The CAN task also checks the time by itself.

**Anyone nearby can connect** and read the frames, or change the bit rate or clear
the memory, because there is no pairing. They can't send to the bike. Before sending
is ever turned on, think again about whether the button is enough or pairing is also
needed.

A watchdog restarts the adapter when it hangs. It then only listens, at 250 kbit/s.

## Code

- `lib/adapter_core`: everything that needs no hardware, with tests in `test`
  - `frame_ring.h`, `frame_stream`: the memory and the Bluetooth packets
  - `candump`, `command`, `status`: the formats
  - `bitrate_detector`, `button.h`, `led_patterns`
  - `transmit_gate`: decides what may be sent
  - `votol_bridge`: the place for translating between Votol's serial messages and CAN
    frames. It is not used yet and translates nothing.
- `src/can_bus`: the CAN driver and its task
- `src/ble_link`: the Bluetooth service
- `src/main.cpp`: connects everything
- `tools/ble2candump.py`: converts a saved Bluetooth recording

## Untested

Only the logic was tested, on a computer. These need the real parts:

- Everything on the device: LED, button, Bluetooth, USB, watchdog, memory use
- That the adapter is really silent. Before it goes near the bike, check it at a desk
  with two other CAN devices: with the wrong bit rate set, they must not get errors.
- How many frames per second Bluetooth can carry
- That the log of nRF Connect can be converted
- The bus itself: 250 kbit/s is only what people reported, and the CAN IDs `3ff` for
  the software and `3fe` for the controller come from the settings of the Votol
  software

## License

[MIT](LICENSE)
