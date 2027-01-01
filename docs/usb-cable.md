# One cable for power and CAN

One cable brings both power and CAN from a USB-A port that has CAN on its data wires. The
Sondors Metacycle is the example that this was made for. For everything else, see
[connecting it to a CAN bus](../README.md#connect-it-to-a-can-bus).

It is a normal cable from USB-A to USB-C. **Only its two data wires are cut** and go into
the CAN base. Red and black stay whole and power the AtomS3-Lite through its USB-C port.

| Contact of the USB-A plug | Usual color | Goes to |
| --- | --- | --- |
| 1, +5 V | Red | stays whole, to the USB-C plug |
| 2, data - | White | cut, the USB-A side to **L** of the CAN base |
| 3, data + | Green | cut, the USB-A side to **H** of the CAN base |
| 4, ground | Black | stays whole, to the USB-C plug |

This cable worked on a Metacycle. Make it only after the
[tests at the desk](bench-tests.md) passed.

**With a computer over USB,** leave the USB-A plug in the vehicle for CAN, and plug a normal
USB-C cable from the computer into the AtomS3-Lite. That gives power and data. This cable's own
USB-C plug stays loose. **It has 5 V from the vehicle, so cover it** with tape or a cap, and
never plug it into the computer. The CAN base keeps the vehicle's CAN wires apart from the
computer. This wasn't tried yet.

Colors differ. In the cable that was used, data + was blue and ground was brown. The data
wires can be very thin.

## Example: Sondors Metacycle

The USB port in the phone compartment of this motorcycle has CAN on its data wires, as
owners [found out](https://metacyclopedia.github.io/connect-through-usb-port/). They
report 250 kbit/s. On some, the port only has the two power contacts. Then this can't
work. So first look into the port: it needs four contacts.

**Counting the contacts:** they are in one row, and the one with +5 V is number 1. Compare
with a picture of a "USB-A plug pinout", and look closely whether it shows the plug or the
socket. Counting from the wrong side swaps H and L. That does no harm while only listening:
nothing arrives, and you change the two wires over.

## You need

- a USB-A to USB-C cable that carries data
- a multimeter, a small knife, a wire cutter and stripper, and a small screwdriver
- tape or heat-shrink tube, a cable tie, and a label
- a simple USB meter that shows the voltage. **It must not have functions for fast charging or
  trigger voltages,** because the data wires of that port are the CAN bus.

## 1. Make it

1. Check that the cable carries data, for example by installing the firmware with it.
2. Unplug both ends. Open the outer layer in the middle, about 5 cm (2 in), without
   touching red and black. Fold back or cut the foil and the shield, and insulate them so
   that they can't touch a wire.
3. **Colors are only a hint**, because cheap cables use other ones. So cut one wire at a time,
   nearer to the USB-C side, so that the USB-A side is long enough for the CAN base. Begin with
   the one that you think is data +. Then measure its USB-A side against the contacts of the
   USB-A plug:
   - Contact 3: this is H. Contact 2: this is L. Go on with the other data wire in the same
     way.
   - Contact 1 or 4: this was a power wire. Stop, throw this cable away and
     use another one.
4. **Insulate the two short data wires on the USB-C side**, each by itself. They lead into
   the AtomS3-Lite and stay unused.
5. Strip the two long ones and put them into the terminals **H** and **L** of the CAN
   base. Thin wires hold better when the end is folded double. Pull gently to check.
6. Secure it: tape or heat-shrink tube over the opening, and a cable tie so that a pull
   goes to the outer layer and not to the small wires.
7. Put the label on it: "Vehicle only". **Never plug the finished cable into a computer, a
   charger or a power bank.** Its data wires go to the CAN base.

**Go by the letters H and L on the CAN base, not by its colors.** M5Stack's label has H on
blue and L on green, but the *green* wire of a USB cable usually is data +, and that goes to
H. So green doesn't go to green.

**Leave X and G empty.** G is only for a cable's shield. It is not a ground: inside the
base, it reaches the ground of the CAN side only through 1 megaohm.

## 2. Check it with nothing plugged in

With the multimeter, both ends unplugged and the AtomS3-Lite taken off the CAN base:

1. The two whole wires, usually red and black, are undamaged. Look closely. The contacts in
   the USB-C plug are too small for most multimeters.
2. Contact 2 goes to the terminal L, and contact 3 to the terminal H.
3. None of the four contacts of the USB-A plug has contact with another one. Between H and L
   there can be a resistance of the CAN base, but not nearly 0.
4. Contacts 1, 2 and 3 have no contact with the metal around the plug, which is the shield.
   Contact 4 may, because it is ground. If contact 1 has contact with the metal and contact
   4 doesn't, you probably counted from the wrong side.

## 3. Check the 5 V

**The vehicle's battery can have a voltage that kills**, above all when it is over 60 V.
This check doesn't need any open wire: use a USB meter, which plugs into a USB-A socket and
shows the voltage.

1. Park the vehicle. Plug the USB meter into its USB port, and nothing else.
2. Switch the vehicle on. The meter must show about 5 V, and not more than 5.5 V.
3. Switch the vehicle off again, and unplug the meter.

If it isn't about 5 V, stop here. Otherwise plug the AtomS3-Lite onto the CAN base again, all
the way, and plug in USB-C.

## The blue Votol adapter at the same time

This is only needed to record what the Votol software does. Use a **passive splitter**: one
plug, two sockets, nothing else inside. A USB hub doesn't work, because these wires
don't carry USB here. Many splitters carry data to only one socket, so check it before,
with nothing plugged in:

- All four contacts of the plug are connected straight through to the same contacts in
  **both** sockets. The two in the middle matter most: they are CAN.
- No contact is connected to another one.

The splitter's plug goes only into the vehicle. Leave the red and the black wire of
the blue adapter insulated, as always.
