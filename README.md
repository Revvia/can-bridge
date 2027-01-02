# Revvia CAN Bridge

A small Bluetooth and USB adapter for any CAN bus that you put together yourself, in a few
minutes and **without soldering**. It works with any device on the bus, and with every program
that speaks [its open protocol](docs/protocol.md) or slcan.

<img src="site/static/can-bridge.webp" width="480" alt="The finished CAN Bridge: a white block with a USB-C port and a button, joined to a gray block labeled CAN, with the names of the connections H, L and G">

- **Record** everything that is on the CAN bus. It can find the bit rate by itself, record
  only chosen IDs, and it counts everything that got lost.
- **Send any frame** over Bluetooth or USB, also several in a row with pauses between them.
- **Use it with other CAN programs** over USB, such as python-can, SavvyCAN or Linux's `slcand`,
  [like other USB CAN adapters](docs/protocol.md#with-other-can-programs-slcan).
- **Only listen** whenever you want. After each start and each new connection, it does that until a program
  turns sending on.

The bus can be in a motorcycle, a scooter, a go-kart, a machine or something homemade. It has classic CAN at up to
1,000 kbit/s, and no CAN FD. [Revvia](https://revvia.github.io/) is one program for it: it records any bus,
and reads and changes the settings of Votol motor controllers.

**[The website](https://revvia.github.io/can-bridge/)** shows how to build and use it, compares it
with other adapters, and has examples for your own program.

This describes firmware 3.0. It records and sends over Bluetooth and USB, on a vehicle and at a
desk, and [these are the results](docs/safety.md#what-was-measured).

## The important warnings

- **Only 5 V.** The adapter must never get the voltage of the vehicle's battery, or 12 V.
- **The battery of an electric vehicle can have a voltage that kills,** also while the vehicle is
  switched off. Stay away from its wires, and only work on the CAN wires.
- **Only one supply.** The adapter gets its 5 V through its USB-C port, and from nowhere
  else.
- **Never plug it in, restart it or install on it while the vehicle or machine moves.** It can
  disturb the bus [for a moment](docs/safety.md#the-moment-of-switching-on) when it gets
  power.
- **The adapter sends what the program tells it to,** and doesn't know what that does.

## What you need

- [M5Stack AtomS3-Lite](https://docs.m5stack.com/en/core/AtomS3-Lite), a tiny computer with
  Bluetooth, a light and a button
- [M5Stack Atomic CAN Base](https://docs.m5stack.com/en/atom/Atomic_CAN_Base) (A103), the
  part that connects to the CAN bus
- a USB-C cable that carries data, for installing. Many cheap cables only charge.
- two wires to the CAN bus, and 5 V through USB-C
- a small screwdriver

M5Stack rates the AtomS3-Lite for 0 to 40 °C, so don't leave it on the vehicle in frost or in
summer sun.

## Put it together

**For a Sondors Metacycle,** Metacyclopedia shows
[every step, with photos of building it](https://metacyclopedia.github.io/connect-via-bluetooth/),
including the cable for its USB port.

1. **Install the firmware** on the AtomS3-Lite with
   [Revvia's install page](https://revvia.github.io/adapter), in Chrome or Edge on a computer.
   It shows every step. On Linux, you may first need
   [permission to use serial ports](https://revvia.github.io/docs/en/guides/connecting/#linux).
   You can also [build it yourself](docs/building.md).
2. **Push the AtomS3-Lite onto the CAN base,** all the way.

   <img src="site/static/parts.webp" width="400" alt="The two parts side by side: the white AtomS3-Lite, and the gray CAN base with two rows of pins and an orange terminal"> <img src="site/static/joined.webp" width="400" alt="The AtomS3-Lite pushed onto the CAN base">

3. **Put the two CAN wires into the terminals H and L** of the CAN base, and tighten the
   screws. Leave X and G empty.

   <img src="site/static/wired.webp" width="400" alt="A green wire in terminal H and a white wire in terminal L. A red and a black wire of the same cable aren't connected.">

   The red and the black wire of this cable aren't needed. Insulate wires like them.

That's it. Plug in USB-C, and the light pulses slowly in blue.

## Connect it to a CAN bus

| Adapter | Goes to |
| --- | --- |
| **H** of the CAN base | CAN H, also called CAN high or CAN+ |
| **L** of the CAN base | CAN L, also called CAN low or CAN- |
| USB-C port | 5 V from a power bank, or a computer that also gets the data, with a normal, uncut cable |

1. Park, and switch the vehicle off.
2. Connect H and L, then plug in the 5 V.
3. Switch the vehicle on.

If you have another CAN adapter, you can first check at a desk that yours is
[really silent](docs/safety.md#is-it-really-silent) while it only listens.

- **Find CAN H and CAN L in the wiring diagram** of your controller or vehicle, and not by
  trying. Go by the letters on the CAN base, not by its colors.
- **Don't add a termination resistor.** A working vehicle has its own two. Only a bus that you
  build on a desk needs them: 120 ohms at each end.
- **Ground:** the CAN side of the base is isolated, and G is only for a cable's shield.
- **Leave the Grove port empty,** the small socket for M5Stack's own cables. Its 5 V are connected with the
  ones of USB-C.
- A converter from the vehicle's battery to 5 V must be made for the battery's full voltage.
- Keep the two wires short, and insulate every open place. Check with a multimeter that they
  don't touch each other or anything else.
- When H and L are swapped, nothing breaks, and nothing arrives. Change them over before you turn
  on sending.
- With 5 V from the vehicle, one cable is enough. [How to make it](docs/usb-cable.md) from a
  normal USB cable, for a vehicle with CAN on its USB port:

  <img src="docs/one-cable.webp" width="400" alt="The adapter with one red USB cable. Its USB-C plug is in the AtomS3-Lite, and two thin wires from the opened cable go into the terminals H and L.">

## Use it

1. **Turn the vehicle or machine on.** Without power, its devices say nothing.
2. **Pair, only the first time,** or when
   [installing again](docs/building.md#installing-again) made the adapter forget this phone or
   computer. If "Revvia CAN Bridge" is still in its Bluetooth settings then, remove it there
   first. Then hold the large button on top for 3 seconds until the light blinks in cyan
   (blue-green), and release it. You have 60 seconds to connect.
3. **Connect in your program,** and choose "Revvia CAN Bridge". In Revvia, that is "Bluetooth CAN Adapter" on
   the Capture page for recording, or "Bluetooth Adapter" for the settings of a Votol controller.

**Over USB instead:** connect the USB-C port to the computer with a normal
data cable. Nothing has to be paired. In Revvia, choose "USB CAN Adapter as serial port" on the Capture
page, or "USB Adapter" for the settings. For other programs, see [recording](docs/recording.md#over-usb).
Only one can control the adapter at a time: the phone or the computer, whichever came first.

Revvia needs Chrome on Android, or Chrome or Edge on a computer. For recording with another
app, see [recording without Revvia](docs/recording.md).

## Light

| Pattern | Color | Meaning |
| --- | --- | --- |
| Slow pulse, 3 seconds | Blue | Waiting for a connection |
| The same, with one blink in the dark part | Blue, green blink | Waiting for a connection, and frames arrive |
| Steady | Blue | A paired phone or a program over USB is connected, the bus is quiet |
| Fast even flicker, 4 per second | Green | The same, receiving |
| The same flicker, with orange | Orange and green, or only orange | The adapter also sends frames |
| Even blinking, once per second | Cyan | A new phone can pair, for up to 60 seconds. Also while the button is held long enough for that. |
| Steady for 2 seconds | Green | A new phone was paired |
| Steady for 4 seconds | White | All phones are forgotten |
| 3 short blinks, then a pause | Red | Errors on the bus in the last 2 seconds. Right after holding the button for 10 seconds: forgetting the phones failed, so do it again. |
| 1 second on, half a second off | Red | The CAN hardware doesn't start |

A busy bus doesn't make anything faster. The
brightness is in `led_patterns.h`.

Red blinking usually means the wrong bit rate. Swapped H and L usually look like a quiet
bus.

## Button

This is the large one on top. The small one on the side is reset.

| Press | |
| --- | --- |
| Shorter than 3 seconds | Nothing |
| 3 to 10 seconds, then release | One new phone can pair, for 60 seconds. Disconnects the phone or program that is connected, but not one that uses slcan. Revvia on a computer connects again by itself, so disconnect it there first. |
| 10 seconds | Forgets all phones. White means that none is left. |

## Commands

For your own program. [The protocol](docs/protocol.md) has every byte, the answers, the format
of the frames and the status, and how to connect from a web page.

| Command | What it does | Needs first |
| --- | --- | --- |
| `01` | Version, and what this adapter can do | |
| `02` | Set the bit rate, 10 to 1000 kbit/s, or find it | |
| `03`, `04` | Start and stop sending the frames. The adapter remembers the last 4096. | |
| `05` | Clear the memory and the counters | |
| `06` | Turn sending on, or only listen | |
| `07` to `0A` | Choose which IDs are recorded | |
| `14` | Send up to 20 frames of your choice | `06` |

## More

- [One cable for power and CAN](docs/usb-cable.md), from a USB cable
- [Recording](docs/recording.md) without Revvia, and only some IDs
- [Safety and pairing](docs/safety.md), and what was measured
- [The protocol](docs/protocol.md) over Bluetooth and USB
- [Building and installing](docs/building.md), with an overview of the code
- [Tests at the desk](docs/bench-tests.md), before a new or changed firmware goes on a vehicle

## License

This firmware has the [MIT license](LICENSE). The built file also has parts of others in it:

| Part | License |
| --- | --- |
| [Arduino core for the ESP32](https://github.com/espressif/arduino-esp32) 2.0.17 | LGPL 2.1 or later |
| [ESP-IDF](https://github.com/espressif/esp-idf) 4.4.7 | Apache 2.0, with newlib, FreeRTOS, the TLSF allocator and other parts under their own free licenses |
| [TinyUSB](https://github.com/hathach/tinyusb), as part of the Arduino core, and its driver in `src/usb_driver.c` | MIT |
| [NimBLE-Arduino](https://github.com/h2zero/NimBLE-Arduino) 2.6.1 | Apache 2.0, with TinyCrypt, micro-ecc and parts of FreeBSD under BSD licenses |

Everything that is needed to build it again with a changed version of these parts is
[described here](docs/building.md). The
[full license texts](https://revvia.github.io/firmware/LICENSES.txt) are next to the file that
Revvia installs.
