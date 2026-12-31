# CAN Bridge

Firmware for a small homemade adapter that listens to the CAN bus between a motor
controller and its vehicle, and sends what it hears to a phone over Bluetooth.
[Revvia](https://revvia.github.io/) can record with it: choose "Bluetooth CAN Adapter" on
its Capture page. Other programs can use it too, because
[the protocol](docs/protocol.md) is open. The vehicle can be anything that has a CAN bus: a
motorcycle, a scooter, a go-kart or something homemade.

**It worked on a real vehicle for the first time on 2026-12-31:** 8 minutes on a Sondors
Metacycle, with the same frames as another CAN adapter next to it. See what is still
[untested](#untested).

Version 1 only listens:

- The firmware can't send, acknowledge or disturb anything on the bus. The one known
  exception is [the moment of switching on](#the-moment-of-switching-on).
- It records frames with their time, and streams them over Bluetooth and USB.
- It counts everything that got lost.
- It can find the bit rate by itself, also only by listening.
- It can record only chosen CAN IDs, or all except some.

The structure for sending exists but is turned off. How the controller's settings
travel over the CAN bus has not been measured, so this can't read or change them.

From unpacking to the first recording: [what you need](#what-you-need),
[installing](#installing), [first start](#first-start), the
[tests at the desk](docs/bench-tests.md), [the cable](#the-cable), [recording](#recording).
Do them in this order. The first start and the tests are before the cable is made and
before anything touches the vehicle.

## The important warnings

- **Only 5 V.** The adapter must never get the voltage of the vehicle's battery, or
  12 V.
- **The vehicle's battery can have a voltage that kills**, above all when it is over 60 V.
  Switch it off before you touch any wire.
- **Never have two supplies at once.** With the cable described here that can't happen:
  power only comes in through the one USB-C port. Leave the Grove port of the AtomS3-Lite
  and the terminals X and G of the CAN base empty. The 5 V of the Grove port and of USB-C
  are the same line inside.
- **Never plug the finished cable into a computer, a charger or a power bank.** Its data
  wires go to the CAN base. Put a label on it: "Vehicle only".
- **Connect and power the adapter only while the vehicle is parked.** Parked means:
  the wheels can't move the vehicle, and nobody is riding it. Never plug it in, reset
  it or flash it while riding. [Here is why](#the-moment-of-switching-on).

## What you need

- [M5Stack AtomS3-Lite](https://docs.m5stack.com/en/core/AtomS3%20Lite): ESP32-S3
  with Bluetooth LE, a color LED and a button. The button is the large one on top. The
  small one on the side is reset.
- [M5Stack Atomic CAN Base](https://docs.m5stack.com/en/atom/Atomic%20CAN%20Base)
  (A103): isolated CAN transceiver CA-IS3050G, without a termination resistor. A
  working vehicle has its own termination, so don't add one there.
- **Two cables from USB-A to USB-C that carry data.** One gets cut and becomes
  [the cable](#the-cable) to the vehicle. The other one stays whole, for installing and
  for the tests at the desk. Many cheap cables only charge and have no data wires.
- A multimeter, a small knife, a wire cutter and stripper, a small screwdriver for the CAN
  base, tape or heat-shrink tube, a cable tie and a label. Nothing gets soldered.
- A simple USB meter that shows the voltage, for USB-A. It must not have functions for fast
  charging or trigger voltages, because the data wires of that port are the CAN bus.
- For [the check that it is silent](#is-it-really-silent): a USB CAN adapter, two resistors
  of 120 ohms and some wire

M5Stack rates the AtomS3-Lite for 0 to 40 °C. Treat the CAN base the same; its page
has no number. Don't leave them on the vehicle in frost or in summer sun.

## Installing

Only connect USB-C, with a whole cable, and never while the adapter is connected to a
vehicle. This replaces the program that M5Stack installed.

**There is no file to download yet**, so it has to be built first. This needs
[PlatformIO](https://platformio.org/). It was tested with version 6.1.18. Everything else
has fixed versions in `platformio.ini`.

```sh
python3 -m venv ~/.platformio/penv
~/.platformio/penv/bin/pip install platformio==6.1.18
~/.platformio/penv/bin/pio --version
```

If `pio` stopped working after an update of Python (`No module named 'platformio'`),
add `--upgrade` to the first command and repeat the second. Nothing is deleted.

On Linux, installing also needs PlatformIO's
[udev rules](https://docs.platformio.org/en/latest/core/installation/udev-rules.html).

### Every step, the first time

1. Get the files of this project, with git or as a ZIP file, and open a terminal in that
   folder.
2. Install PlatformIO as described above. On Linux, also install the udev rules, and reload
   them as that page says. **If `pio` isn't found later, write
   `~/.platformio/penv/bin/pio` instead,** or on Windows
   `%USERPROFILE%\.platformio\penv\Scripts\pio.exe`.
3. Build the file. This needs no hardware:

   ```sh
   python3 tools/package.py              # builds dist/can-bridge-atoms3-lite.bin
   ```

   To run the tests too, which needs a C++ compiler such as g++:

   ```sh
   pio test -e native -e nimble
   python3 -m unittest discover tools    # tests of the Python programs
   ```

4. Disconnect the adapter from everything, also from the vehicle. Disconnect every other
   board with an ESP32 from the computer.
5. Connect the AtomS3-Lite to the computer with a whole USB-C data cable. A cable that only
   charges doesn't work.
6. **Hold the small button on the side for about 2 seconds, until a green light comes on
   inside. Then release it.** This is reset, not the large button on top. The green light
   goes out again. That is right: the board is now in download mode and waits for a new
   program.
7. Install. On Linux:

   ```sh
   pio pkg exec -p tool-esptoolpy -- esptool.py --chip esp32s3 \
       --port /dev/serial/by-id/usb-Espressif_USB_JTAG_serial_debug_unit_* \
       write_flash 0x0 dist/can-bridge-atoms3-lite.bin
   ```

   On Windows or macOS, use `pio run -t upload` instead.

   Don't disconnect the board while this runs. It is finished when the text says
   `Hash of data verified` and the command has ended. A `SyntaxWarning` at the beginning is
   harmless.
8. **Press the small button on the side once, briefly.** The new program doesn't start
   before that, and the LED can stay dark. Unplugging the board and plugging it in again
   does the same.
9. Unplug USB-C. Put the AtomS3-Lite onto the pins of the CAN base, all the way, and plug
   USB-C in again. Leave the CAN terminal empty.
10. **It worked** when the LED pulses slowly in blue.

If it says `Permission denied`, the udev rules are missing or not loaded yet: reload them.
After that, or if the board isn't found or the LED stays dark, unplug it, take it off the
CAN base and start again at step 5. This always works, also after an installation that was
interrupted, because the download mode is built into the chip.

The long name in step 7 fits every board with this kind of chip, which is why no other one
may be connected. Other USB devices can't be chosen by mistake.

### Installing again

Repeat the steps from step 3. **That also forgets all paired phones**, so remove
"Revvia CAN Bridge" in the phone's Bluetooth settings afterwards, and pair again.

To keep the paired phones, use `pio run -t upload` in step 7. It builds and installs, and
ends with `SUCCESS`.

## First start

The AtomS3-Lite must be on the CAN base. Without it, the pin that receives is connected to
nothing.

Do this at a desk, with the adapter only connected to the computer's USB-C, and nothing on
the CAN terminal:

1. After installing, the LED **pulses slowly in blue**: it waits for a phone. When it
   shows a long red light with short gaps, the CAN hardware didn't start; stop here.
2. On the phone, install an app that shows Bluetooth services, for example nRF Connect.
3. **Hold the large button on top, not the small one on the side, for 3 seconds until the
   LED blinks in cyan** (blue-green), once per second. Release it. You now have 60
   seconds.
4. In the app, connect to **"Revvia CAN Bridge"** and read the status characteristic (the
   table with the long numbers is in [the protocol](docs/protocol.md)). The phone asks
   whether to pair. Accept. There is no code.
5. The LED is **green for 2 seconds**: this phone is paired. Then it is steady blue:
   connected, and the bus is quiet. The pairing time is over now.
6. Disconnect and connect again. It must become steady blue without the button. If it
   doesn't, read the status once more.
   **Look at the first bytes of the status.** `01-10-01-00-FA-00-...` is good: the hardware
   confirmed that it only listens (`10`), it is running, and the bit rate is 250 kbit/s
   (`FA-00`). The second byte is `14` while the MTU is still small, which is also good. When
   it is `00` or `04`, the adapter isn't confirmed to be silent: don't connect it to a
   vehicle.
7. Write `01` to the command characteristic with notifications turned on. The answer
   begins with `81 00`.
8. Hold the button for 10 seconds, until the LED is **white**. All phones are forgotten.
   Also remove "Revvia CAN Bridge" in the phone's Bluetooth settings, and pair again.

### Is it really silent?

Do this before the adapter touches a vehicle. It needs a small bus on the desk: H to H,
L to L, and about 60 ohms between H and L (two resistors of 120 ohms). Only these two
devices may be on it. This adapter gets its power from the computer, with the whole cable.

**With only one USB CAN adapter** you can check that this adapter doesn't acknowledge. A
sender repeats a frame until somebody acknowledges it, and this adapter counts what it
hears. So it doesn't matter whether the program for the USB CAN adapter reports errors; many
don't, and just show the frame as sent.

1. Set the USB CAN adapter to 250 kbit/s, in its normal mode, with automatic repeating on.
   For most of them that is the default.
2. Read the status of this adapter and write down the number of received frames (bytes 10
   to 13, the lowest first) and of bus errors (bytes 18 to 21).
3. Send **one single** frame, and read the status again. Read it once more after 10 seconds,
   and compare the received frames:
   - **They kept growing until the last time:** nobody acknowledges. That is good. Some bus
     errors are normal.
   - **They grew by exactly 1, and then no more:** probably this adapter acknowledged, so it
     is **not** silent. Don't connect it to a vehicle. First make sure that the USB CAN
     adapter really repeats.
   - **They grew and then stopped:** the USB CAN adapter gave up. The test says nothing.
     Check the wires and the 60 ohms, and repeat it.
   - **They never grew:** the test says nothing. When the bus errors grew, check the bit rate,
     the 60 ohms and whether repeating is on. When nothing grew, check the power and the
     wires, also whether H and L are swapped.
4. Disconnect the USB CAN adapter to end the repeating.

What this can't show is whether this adapter sends **error frames** at a wrong bit rate, or
what happens while it is switched on. The first is the bug that the
[firmware works around](#listening-only). Without one of the following, it rests on the
code and its tests alone:

- **a second CAN device, and one of the two shows its error counters**: they exchange
  frames at 250 kbit/s, and this adapter is set to 500 (`02 F4 01`). The error counters must
  stay the same.
- **an oscilloscope** on pin G5, where the adapter would send: it must stay high, except
  for a short pulse [while it is switched on](#the-moment-of-switching-on).

## The cable

One cable brings both power and CAN from a USB-A port that has CAN on its data wires. The
Sondors Metacycle is the example that this was made for. For everything else, see
[other vehicles](#other-vehicles).

It is a normal cable from USB-A to USB-C. **Only its two data wires are cut** and go into
the CAN base. Red and black stay whole and power the AtomS3-Lite through its USB-C port.

| Contact of the USB-A plug | Usual color | Goes to |
| --- | --- | --- |
| 1, +5 V | Red | stays whole, to the USB-C plug |
| 2, data - | White | cut, the USB-A side to **L** of the CAN base |
| 3, data + | Green | cut, the USB-A side to **H** of the CAN base |
| 4, ground | Black | stays whole, to the USB-C plug |

This cable worked on a Metacycle. Make it only after the
[tests at the desk](docs/bench-tests.md) passed.

Colors differ. In the cable that was used, data + was blue and ground was brown. The data
wires can be very thin.

### Example: Sondors Metacycle

The USB port in the phone compartment of this motorcycle has CAN on its data wires, as
owners [found out](https://metacyclopedia.github.io/connect-through-usb-port/). They
report 250 kbit/s. On some, the port only has the two power contacts. Then this can't
work. So first look into the port: it needs four contacts.

**Counting the contacts:** they are in one row, and the one with +5 V is number 1. Compare
with a picture of a "USB-A plug pinout", and look closely whether it shows the plug or the
socket. Counting from the wrong side swaps H and L. That does no harm while only listening:
nothing arrives, and you change the two wires over.

### 1. Make it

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
7. Put the label on it: "Vehicle only".

**Go by the letters H and L on the CAN base, not by its colors.** M5Stack's label has H on
blue and L on green, but the *green* wire of a USB cable usually is data +, and that goes to
H. So green doesn't go to green.

**Leave X and G empty.** G is only for a cable's shield. It is not a ground: inside the
base, it reaches the ground of the CAN side only through 1 megaohm.

### 2. Check it with nothing plugged in

With the multimeter, both ends unplugged and the AtomS3-Lite taken off the CAN base:

1. The two whole wires, usually red and black, are undamaged. Look closely. The contacts in
   the USB-C plug are too small for most multimeters.
2. Contact 2 goes to the terminal L, and contact 3 to the terminal H.
3. None of the four contacts of the USB-A plug has contact with another one. Between H and L
   there can be a resistance of the CAN base, but not nearly 0.
4. Contacts 1, 2 and 3 have no contact with the metal around the plug, which is the shield.
   Contact 4 may, because it is ground. If contact 1 has contact with the metal and contact
   4 doesn't, you probably counted from the wrong side.

### 3. Check the 5 V

**The vehicle's battery can have a voltage that kills**, above all when it is over 60 V.
This check doesn't need any open wire: use a USB meter, which plugs into a USB-A socket and
shows the voltage.

1. Park the vehicle. Plug the USB meter into its USB port, and nothing else.
2. Switch the vehicle on. The meter must show about 5 V, and not more than 5.5 V.
3. Switch the vehicle off again, and unplug the meter.

If it isn't about 5 V, stop here. Otherwise plug the AtomS3-Lite onto the CAN base again, all
the way, plug in USB-C, and go on with [recording](#recording).

### Other vehicles

The adapter needs CAN H, CAN L and 5 V. Without a USB port that has CAN, find CAN H and CAN L
in the wiring diagram of your controller or vehicle and not by trying. **Switch the vehicle's
battery off before you touch any wire.** Connect only CAN H to **H** and CAN L to **L**. Check
with the multimeter that they don't have contact with each other or with anything else, and
insulate every open place.

Power the adapter through its USB-C port, for example from a USB power bank with a whole
cable, or from a converter to 5 V with a USB socket that is made for the battery's full
voltage. Neither was tried. Plug the power in while the vehicle is parked and switched off, and
leave it on until the vehicle is parked again.

The bit rate must be checked later, when [recording](#recording): a start is always at
250 kbit/s, and the adapter can find 125, 250, 500 and 1000.

### Metacycle: the blue Votol adapter at the same time

This is only needed to record what the Votol software does. Use a **passive splitter**: one
plug, two sockets, nothing else inside. A USB hub doesn't work, because these wires
don't carry USB here. Many splitters carry data to only one socket, so check it before,
with nothing plugged in:

- All four contacts of the plug are connected straight through to the same contacts in
  **both** sockets. The two in the middle matter most: they are CAN.
- No contact is connected to another one.

The splitter's plug goes only into the vehicle. Leave the red and the black wire of
the blue adapter insulated, as always.

## Recording

With Revvia, connect as in step 1 and let its Capture page do the rest. The other steps are
for nRF Connect, which shows every detail.

1. The vehicle is parked and switched off. Connect the adapter to it, then switch the
   vehicle on. Without power, the controller says nothing.
2. In nRF Connect, connect to "Revvia CAN Bridge". On Android, **request an MTU of 517**.
   With the smallest MTU, frames don't fit and nothing is sent.
3. Turn on notifications of the command characteristic, the status and the frames.
4. The LED should flicker in green. When it blinks red, the bit rate is wrong: write
   `02 00 00` to the command characteristic to find it. When it stays blue, nothing
   arrives: H and L may be swapped, a wire is loose, or the bus is quiet.
5. Look at the status: `01-10-01-00-FA-00-...` means that it only listens, is running at
   250 kbit/s and has no filter. The second byte is `14` when the MTU is too small: repeat
   step 2. Other bit rates are `7D-00` (125), `F4-01` (500) and `E8-03` (1000).
6. To [record only some IDs](#recording-only-some-ids), send the list now. Without one,
   everything is recorded.
7. Write `03 00` to the command characteristic. Frames begin to arrive, and the second byte
   of the status becomes `11`, or `31` or `71` with a filter.
8. First record a minute while nothing else happens. Then do what you want to see, and
   note the time of each step. With the Votol software and
   [the blue adapter](#metacycle-the-blue-votol-adapter-at-the-same-time), these steps are
   good: connect, read the settings, and let it show live values for a while.
9. Write `04` to stop. Save the log and convert it:

   ```sh
   tools/ble2candump.py log.txt > recording.log
   ```

`recording.log` has the format of `candump -l`, and `canplayer` can read it. Its lines
with `#` are remarks: which time in the phone's log belongs to the first frame, where a
new recording begins, and which kind of filter was on. For programs that don't like them,
remove them with `grep -v '^#'`. The times are seconds since the adapter was switched on.
The converter also reports whether anything is missing or damaged.

At a desk, the same format comes out of USB: `pio device monitor`. A line like
`# lost 12 frames` tells when the computer was too slow. Because the adapter never
acknowledges, a test bus needs two other devices. With only one, it repeats the same frame
forever.

### How much fits through Bluetooth

By calculation, for frames with 11-bit IDs and a bus that is completely full. Measured only
once, on a laptop: about 3,170 frames per second with 2 bytes each at 250 kbit/s, for 21
seconds, and none was lost.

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

There are two kinds of lists: record **only the listed IDs**, or record **all except the
listed IDs**. One list is of one kind. It has up to 32 entries, and each is a single ID or a
range. They can have gaps between them.

Send the list just before you start the frames, which is step 6 of [recording](#recording).
**It is gone after every start of the adapter**, so also when the vehicle was switched off
and gives the adapter its power. Then everything is recorded until you send it again.

The list is sent in steps, and nothing changes before the last one:

| Write | |
| --- | --- |
| `08 00` or `08 01` | Begin a list: `00` for only these, `01` for all except these |
| `09`, type, first ID, last ID | Add an entry. Repeat this for each one. |
| `0A`, how many entries | Use the list |

The type is `00` for standard IDs (11 bits) and `01` for extended IDs (29 bits). Each ID
has 4 bytes, the lowest first. For a single ID, write it twice.

**Example: exclude 0-99 and 101-999.** These numbers are decimal. The commands need them in
hexadecimal: 99 is `63`, 101 is `65` and 999 is `3E7`.

| Write | |
| --- | --- |
| `08 01` | Record all except the following |
| `09 00 00 00 00 00 63 00 00 00` | Standard IDs 0 to 99 |
| `09 00 65 00 00 00 E7 03 00 00` | Standard IDs 101 to 999 |
| `0A 02` | Use these 2 |

Now the standard IDs 100 and 1000 to 2047 are recorded, and **all extended IDs too**: a list
of exceptions only leaves out what is in it. To record nothing but ID 100, use the other
kind:

| Write | |
| --- | --- |
| `08 00` | Record only the following |
| `09 00 64 00 00 00 64 00 00 00` | Standard ID 100 |
| `0A 01` | Use this one |

**Decimal or hexadecimal?** Most CAN programs, and the recordings of this adapter, show IDs
in hexadecimal. If that is where your numbers come from, 0-99 and 101-999 mean something
else: 99 is then `99 00 00 00` and 101 is `01 01 00 00`. The largest standard ID is 7FF in
hexadecimal, 2047 in decimal, so a standard range up to hexadecimal 999 is refused. Use 7FF
as its end.

`07` records everything again. Frames that are left out are counted, but not as lost. The
status shows which kind of list is on and how many entries it has, and each recording shows
the kind. Details are in [the protocol](docs/protocol.md#which-ids-a-filter-records).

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
| 3 short blinks, then a pause | Red | Errors on the bus in the last 2 seconds. Right after holding the button for 10 seconds: forgetting the phones failed, so do it again. |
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
| 10 seconds | Forgets all phones. White means that none is left. |

## Pairing

There is no code. **Holding the button is what allows pairing.** Each time allows one new
phone, and then the time is over, whatever failed before. Up to 8 phones are remembered,
and they reconnect without the button. Outside the pairing time, no phone is added, and
none can take the place of a known one. The exception is a pairing that began in time: it
may finish up to 40 seconds later, so that there is time for the question on the phone.
Only a paired phone with an encrypted connection can read anything or send commands.
Others are disconnected after some seconds.

What remains:

- **During the seconds of pairing, someone nearby with special equipment could get
  between the phone and the adapter.** They could then read and change everything that
  the phone can. The project accepts this risk, also for a later version that can send
  (decided on 2026-12-26). If you don't, pair where nobody else is near.
- A device that pairs in this time can say that it is one of the known phones, and then
  takes its place. It can't be told apart from the same phone pairing again. Yours then
  can't connect anymore.
- If a stranger's device pairs first, yours fails. Then hold the button for 10 seconds
  to forget all phones, and start again.
- Anyone near can see that a device named "Revvia CAN Bridge" is there, and recognize it
  again by its Bluetooth address. A changing address would be more private, but could break
  reconnecting from a web page in Chrome.
- A stranger can take the only connection for some seconds, again and again. This can
  lock you out as long as they are near, but they get nothing.
- When a phone forgot the adapter, or the other way around, remove it on both sides and
  pair again. The adapter keeps the old bond until the new one is complete, but power that
  fails in just that moment can lose it. Then pair once more.
- When 8 phones are stored, none can pair, not even a known one again. Forget them all first.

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

After every other restart, for example by the watchdog, G5 is not driven for a moment
either. By the transceiver's datasheet that is harmless: an open input means silent, and it
ends a signal by itself that lasts too long, after less than a millisecond. But when the
5 V fail for a moment, the pulse of switching on can come again. None of this was measured.

Because of this pulse, the adapter must only be connected, switched on, reset and flashed while the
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
  - `candump`, `command`, `status`, `version`: the formats
  - `id_filter`: which IDs are recorded
  - `bitrate_detector`, `rate_proof.h`: finding the bit rate and being sure of it
  - `pairing`: who may pair and who may use the adapter
  - `button.h`, `led_events.h`, `led_patterns`, `loss_report.h`
  - `transmit_gate`: decides what may be sent
- `src/can_bus`: the CAN driver and its task. `test/test_can` runs it with imitated
  hardware.
- `src/pairing_guard`: puts the rules of `pairing` into the Bluetooth library.
  `test/test_nimble` runs it together with the library's own code for connections, pairing
  and stored bonds.
- `src/ble_link`: the Bluetooth service
- `src/main.cpp`: connects everything
- `tools/ble2candump.py`: converts a saved Bluetooth recording
- `tools/package.py`: builds one file for installing, and refuses it without
  room for two copies, which a later update over Bluetooth needs
- [docs/protocol.md](docs/protocol.md): everything about the Bluetooth service, for other
  programs

It uses the Arduino core because it has a CAN (TWAI) driver with error counters, works
with NimBLE, which is much smaller than the other Bluetooth stack, and needs no large
download. There is no WiFi and no update over the air.

## Untested

These worked with the real parts on 2026-12-31: installing, pairing and recording with
Revvia, [the cable](#the-cable), 65,512 frames in 21 seconds without a loss, and that the
adapter doesn't acknowledge frames at 250 kbit/s. Most of it was with the firmware before
it was renamed to "Revvia CAN Bridge". The renamed one was installed the same day, and it
doesn't acknowledge frames either. The rest was only tested on a computer:

- Everything else on the device: the other LED signals, forgetting the phones with the
  button, frames over USB, watchdog, memory use, running for more than 10 minutes
- Pairing with nRF Connect, and with Chrome on Android, Windows and macOS. Also that it is
  really refused outside the pairing time, and that known phones reconnect.
- That Bluetooth connections only get the numbers 0 and 1. The library has room for no
  others. USB shows the number: `# Bluetooth connection 0`.
- That another phone can connect again after every kind of lost connection, and after
  all phones were forgotten
- That the adapter sends no error frames at a wrong bit rate. On the Metacycle, it was
  switched on while the bus was busy, and the other adapter missed no frame. A frame can
  still have been disturbed and repeated: the pulse of
  [that moment](#the-moment-of-switching-on) wasn't measured.
- That the log of nRF Connect can be converted. The tests use the format of a log in
  [Nordic's forum](https://devzone.nordicsemi.com/).
- The bus of other vehicles. For the Metacycle, 250 kbit/s is right, and the CAN
  IDs `3ff` for the software and `3fe` for the controller come from the settings of the
  Votol software.

## License

[MIT](LICENSE)
