# Build a CAN Bridge

You need a few minutes, a computer with Chrome or Edge, and a small screwdriver. Nothing gets
soldered.

## Parts

| Part | Price | What it does |
| --- | --- | --- |
| [M5Stack AtomS3-Lite](https://docs.m5stack.com/en/core/AtomS3%20Lite) (C124) | $7.50 to $9 | A tiny computer with Bluetooth, USB-C, a light and a button |
| [M5Stack Atomic CAN Base](https://docs.m5stack.com/en/atom/Atomic%20CAN%20Base) (A103) | $7.50 to $10 | Connects it to the CAN bus, electrically isolated |

Prices are from January 2027, before shipping. M5Stack sells both, and so do many electronics
shops.

**Get exactly these two.** The firmware is made for the AtomS3-Lite, not for the older ATOM Lite,
which looks almost the same. The CAN Base is also sold as "ATOMIC CANBus Base (CA-IS3050G)".

You also need:

- a USB-C cable that carries data. Many cheap cables only charge.
- two wires that lead to CAN H and CAN L of your bus
- 5 V through USB-C: a computer, a power bank or a USB charger

<figure><img src="parts.webp" width="1200" height="570" alt="The two parts side by side: the white AtomS3-Lite, and the gray CAN Base with two rows of pins and an orange terminal"><figcaption>The AtomS3-Lite on the left, and the CAN Base</figcaption></figure>

## 1. Install the firmware

Do this first, with nothing but USB-C connected to the AtomS3-Lite. It replaces the program that
M5Stack installed.

1. Connect the AtomS3-Lite to the computer.
2. Hold the **small button on the side** for about 2 seconds, until a green light comes on. Release
   it. The light goes out again, and the board waits for the firmware.
3. Open the [install page](https://revvia.github.io/adapter) in Chrome or Edge, and press
   "Install". Choose "USB JTAG/serial debug unit" in the list. Don't unplug it meanwhile. The page
   belongs to Revvia, a program that uses this adapter. It may first show its own welcome.
4. When it says "Installed", press the small button on the side once, briefly.

**The list is empty?** Try another cable or USB port, and repeat step 2. **It can't be opened on Linux?** Your
user needs permission for serial ports. Run this once, then log out and in again:

```sh
sudo usermod -aG dialout $USER
```

You can also [build the firmware yourself](https://github.com/Revvia/can-bridge/blob/master/docs/building.md).

## 2. Put it together

Push the AtomS3-Lite onto the pins of the CAN Base, all the way. It only fits one way.

<figure><img src="joined.webp" width="1200" height="570" alt="The finished adapter: the AtomS3-Lite sits on the CAN Base"><figcaption>That is the whole adapter</figcaption></figure>

Plug in USB-C. **The light pulses slowly in blue:** it works, and waits for a connection. A long red light with
short gaps means that the CAN hardware didn't start. Push the two parts together again.

## 3. Connect it to a CAN bus

| On the CAN Base | Goes to |
| --- | --- |
| **H** | CAN H, also called CAN high or CAN+ |
| **L** | CAN L, also called CAN low or CAN- |
| X and G | Nothing. G is only for the shield of a cable. |

<figure><img src="wired.webp" width="1200" height="513" alt="A green wire in terminal H and a white wire in terminal L. A red and a black wire of the same cable aren't connected."><figcaption>Only H and L are connected. The red and the black wire of this cable aren't needed. Insulate wires like them.</figcaption></figure>

1. Switch the vehicle or machine off.
2. Put the two wires into H and L, and tighten the screws. Go by the letters, not by colors.
3. Plug in USB-C.
4. Switch the vehicle or machine on.

- **Look up CAN H and CAN L in a wiring diagram.** When they are swapped, nothing
  arrives. Change them over before you turn on sending.
- **Don't add a resistor to a bus that works.** A finished bus has two of 120 ohms, one at each end. Only
  a bus that you build on a desk needs them from you.
- **Keep the two wires short,** and insulate every open place.

## Warnings

- **Only 5 V, and only through USB-C.** Never connect 12 V or the battery of a vehicle to the adapter.
- **The battery of an electric vehicle can have a voltage that kills,** also while the vehicle is switched
  off. Stay away from its wires, which are often orange, and only work on the CAN wires.
- **Don't plug the adapter in, restart it or install on it while the vehicle or machine moves.** It can
  [disturb the bus for a moment](https://github.com/Revvia/can-bridge/blob/master/docs/safety.md#the-moment-of-switching-on)
  when it gets power.
- **0 to 40 °C** is what M5Stack allows for the AtomS3-Lite.

## Before the first vehicle

If you have another CAN adapter, you can
[check at a desk](https://github.com/Revvia/can-bridge/blob/master/docs/safety.md#is-it-really-silent) that
yours is really silent while it only listens.

Next: [use it](use.md).
