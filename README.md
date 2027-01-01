# Revvia CAN Bridge

A small Bluetooth and USB adapter for the CAN bus of a motor controller that you put together
yourself, in a few minutes and **without soldering**. It works with
[Revvia](https://revvia.github.io/) and with any program that speaks
[its open protocol](docs/protocol.md).

- **Record** everything that is on the CAN bus. It can find the bit rate by itself, record
  only chosen IDs, and it counts everything that got lost.
- **Read and write the settings of a Votol controller,** and see its live values.
- **Use other CAN programs** over USB, such as python-can, SavvyCAN or Linux's `slcand`. They can
  record and send any frame, [as with other USB CAN adapters](docs/protocol.md#with-other-can-programs-slcan).
- **It sends nothing by itself.** For a recording with Revvia, it only listens. It asks the controller only
  when a paired phone or a program over USB wants that, for example because you opened the settings in Revvia.

The vehicle can be anything that has a CAN bus: a motorcycle, a scooter, a go-kart or
something homemade. Reading and writing settings needs a Votol controller. The Sondors
Metacycle is the vehicle that it was made with, and the only one where it was tried so far.
**This is version 2. It is new, and [much is still untested](docs/safety.md#untested).**

## The important warnings

- **Only 5 V.** The adapter must never get the voltage of the vehicle's battery, or 12 V.
- **The vehicle's battery can have a voltage that kills**, above all when it is over 60 V.
  Switch it off before you touch any wire.
- **Only one supply.** The adapter gets its 5 V through its USB-C port, and from nowhere
  else.
- **Never plug it in, restart it, install on it or write settings while riding.** It can
  disturb the bus [for a moment](docs/safety.md#the-moment-of-switching-on) when it gets
  power, and writing turns the drive off.
- **Wrong settings can damage the controller, or make it unusable.** The adapter writes what
  the program tells it to.

## What you need

- [M5Stack AtomS3-Lite](https://docs.m5stack.com/en/core/AtomS3%20Lite), a tiny computer with
  Bluetooth, a light and a button
- [M5Stack Atomic CAN Base](https://docs.m5stack.com/en/atom/Atomic%20CAN%20Base) (A103), the
  part that connects to the CAN bus
- a USB-C cable that carries data, for installing. Many cheap cables only charge.
- for the check at a desk: a USB CAN adapter and two resistors of 120 ohms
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
   [permission to use serial ports](https://github.com/Revvia/revvia.github.io/blob/master/docs/capturing.md#as-serial-port).
   You can also [build it yourself](docs/building.md).
2. **Push the AtomS3-Lite onto the CAN base,** all the way.
3. **Put the two CAN wires into the terminals H and L** of the CAN base, and tighten the
   screws. Leave X and G empty.

That's it. Plug in USB-C, and the light pulses slowly in blue.

## Connect it to a CAN bus

| Adapter | Goes to |
| --- | --- |
| **H** of the CAN base | CAN H, also called CAN high or CAN+ |
| **L** of the CAN base | CAN L, also called CAN low or CAN- |
| USB-C port | 5 V from a power bank, or a computer that also gets the data, with a normal, uncut cable |

1. **Before the first vehicle, check at a desk that it is
   [really silent](docs/safety.md#is-it-really-silent).**
2. Park, and switch the vehicle off while you work on its wires.
3. Connect H and L, then plug in the 5 V.
4. Switch the vehicle on.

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
- When you swap H and L, nothing breaks. Nothing arrives either, so change them over.
- With 5 V from the vehicle, one cable is enough. [How to make it](docs/usb-cable.md) from a
  normal USB cable, for a vehicle with CAN on its USB port.

## Use it

1. **Turn the vehicle on.** Without power, the controller says nothing.
2. **Pair, only the first time,** or when
   [installing again](docs/building.md#installing-again) made the adapter forget this phone or
   computer. If "Revvia CAN Bridge" is still in its Bluetooth settings then, remove it there
   first. Then hold the large button on top for 3 seconds until the light blinks in cyan
   (blue-green), and release it. You have 60 seconds to connect.
3. **Connect in Revvia:** "Bluetooth CAN Adapter" on the Capture page for recording, or
   "Bluetooth Adapter" for the settings. Choose "Revvia CAN Bridge".

**Over USB instead,** from version 2.2: connect the USB-C port to the computer with a normal
data cable. Nothing has to be paired. In Revvia, choose "USB CAN Adapter as serial port" on the Capture
page, or "USB Adapter" for the settings. Other programs can [record as well](docs/recording.md#over-usb).
Only one can use the adapter at a time: the phone or the computer, whichever came first.

Revvia needs Chrome on Android, or Chrome or Edge on a computer. For recording with another
app, see [recording without Revvia](docs/recording.md).

## Light

| Pattern | Color | Meaning |
| --- | --- | --- |
| Slow pulse, 3 seconds | Blue | Waiting for a paired phone |
| The same, with one blink in the dark part | Blue, green blink | Waiting for a paired phone, and frames arrive |
| Steady | Blue | A paired phone or a program over USB is connected, the bus is quiet |
| Fast even flicker, 4 per second | Green | The same, receiving |
| Even blinking, once per second | Cyan | A new phone can pair, for up to 60 seconds. Also while the button is held long enough for that. |
| Steady for 2 seconds | Green | A new phone was paired |
| Steady for 4 seconds | White | All phones are forgotten |
| 3 short blinks, then a pause | Red | Errors on the bus in the last 2 seconds. Right after holding the button for 10 seconds: forgetting the phones failed, so do it again. |
| 1 second on, half a second off | Red | The CAN hardware doesn't start |
| 2 short blinks, then a pause | Purple | Writing is allowed at the moment |
| Long flash of 0.4 seconds | Orange | A write or a restart was really sent. Reading doesn't show this. |

A busy bus doesn't make anything faster. The
brightness is in `led_patterns.h`.

Red blinking usually means the wrong bit rate. Swapped H and L usually look like a quiet
bus.

## Button

This is the large one on top. The small one on the side is reset.

| Press | |
| --- | --- |
| Shorter than 3 seconds | Nothing |
| 3 to 10 seconds, then release | One new phone can pair, for 60 seconds. Disconnects the phone or program that is connected. Revvia on a computer connects again by itself, so disconnect it there first. |
| 10 seconds | Forgets all phones. White means that none is left. |

## Commands

For your own program. [The protocol](docs/protocol.md) has every byte, the answers, the format
of the frames and the status, and how to connect from a web page.

| Command | What it does | Needs first |
| --- | --- | --- |
| `01` | Version, and what this adapter can do | |
| `02` | Set the bit rate, 125, 250, 500 or 1000 kbit/s, or find it | |
| `03`, `04` | Start and stop sending the frames. The adapter remembers the last 4096. | |
| `05` | Clear the memory and the counters | |
| `06` | Allow reading, allow writing for up to 60 seconds, or end that | |
| `07` to `0A` | Choose which IDs are recorded | |
| `10` | Read the settings of a Votol controller | `06` |
| `11` | Read its live values | `06` and `10` |
| `12` | Write its settings | `06` for writing, and `10` |
| `13` | Restart it | `06` for writing |

There is no command that sends a frame of your choice.

## More

- [Building and installing](docs/building.md), with an overview of the code
- [The protocol](docs/protocol.md) over Bluetooth and USB
- [The messages of the controller](docs/controller.md) on the CAN bus
- [One cable for power and CAN](docs/usb-cable.md), from a USB cable
- [Recording without Revvia](docs/recording.md)
- [Safety, pairing, and what is untested](docs/safety.md)
- [Tests at the desk](docs/bench-tests.md), before a new version goes on a vehicle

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
