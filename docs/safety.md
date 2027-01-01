# Safety, pairing, and what is untested

## Listening only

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

## The moment of switching on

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

Because of this pulse, the adapter must only be connected, switched on, reset and flashed
while the vehicle is parked. It should stay on for the whole recording.

**For an adapter that can't send at all**, disconnect G5: remove pin 2 (`CAN_TX`) of the
base's 5-pin header P1, so that it doesn't touch the AtomS3-Lite. Then connect the base's
side of it to the 3.3 V on pin 1 of the same header, so that the transceiver's input is
always high. Check afterwards that pin 1 and pin 4 of the 4-pin header (ground) aren't
connected. Receiving works as before. Then it can't read or write settings.

## Sending

The adapter sends nothing by itself.

**Programs for other CAN adapters** (slcan, over USB) can send any frame at any bit rate, like
with every other adapter. Nothing below holds them back. See [the commands](protocol.md#with-other-can-programs-slcan).

**Revvia, and every program with [the adapter's own commands](protocol.md#commands),** can only send
[the messages for a Votol controller](controller.md) that read and write its settings, read
live values and restart it. It can't send a frame of its choice, and there is no
remote control, no storing of a calibration and no firmware update. It needs all of this:

- a phone that is paired, with an encrypted connection, or [a program over USB](#usb)
- a command from it that allows this, in the same connection. It allows reading until
  the connection ends, or also writing and restarting for at most 60 seconds.
- 250 kbit/s, and a bit rate that was just proven right: at least 50 frames without an error
  between them, the last one less than a second ago
- for writing, that the same connection read the settings before

It ends when the connection ends. After too many errors on the bus
(bus-off), nothing is sent anymore until then. The task for the CAN bus also
checks the bit rate and the time by itself.

**Holding the button for 3 seconds only ends it for a moment.** It disconnects, but
a program can connect again and go on. To stop a paired phone for good, hold the button
for 10 seconds, which forgets all of them, or unplug the adapter.

**What it doesn't check is whether settings make sense, or whether the motor stands still.**
That is what the program is for. Revvia checks both. Another program on a paired
phone or computer could restart the controller while riding.

A few milliseconds after a message, the controller answers. When it doesn't, the adapter
waits before the next one, because the controller could take it as the rest of the last one.

## Is it really silent?

This check is for listening. While sending is allowed, the adapter confirms the frames of
others, and that is right.

It needs a small bus on the desk: H to H,
L to L, and about 60 ohms between H and L (two resistors of 120 ohms). Only these two
devices may be on it. This adapter gets its power from the computer, with a normal, uncut cable.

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

## Pairing

There is no code. **Holding the button is what allows pairing.** Each time allows one new
phone, and then the time is over, whatever failed before. Up to 8 phones are remembered,
and they reconnect without the button. Outside the pairing time, no phone is added, and
none can take the place of a known one. The exception is a pairing that began in time: it
may finish up to 40 seconds later, so that there is time for the question on the phone.
Over Bluetooth, only a paired phone with an encrypted connection can read anything or send
commands. Others are disconnected after some seconds.

**A paired phone needs no press on the button to read or write** (decided on 2026-12-31).
So a program on it can write settings whenever it is in range and the vehicle is on. Forget
the phones that shouldn't do that, by holding the button for 10 seconds.

What remains:

- **Whoever pairs in this time can read and write from then on,** also a stranger nearby with
  a normal phone. If the light showed that a phone was paired, but yours isn't connected, hold
  the button for 10 seconds to forget all, and pair again.
- A paired phone that is near can take the only connection while you pair a new one.
  Disconnect it there first.
- **During the seconds of pairing, someone nearby with special equipment could get between
  the phone and the adapter.** They could then read and change everything that the phone
  can. The project accepts this risk, also for sending (decided on 2026-12-26). If you
  don't, pair where nobody else is near.
- A device that pairs in this time can say that it is one of the known phones, and then
  takes its place. It can't be told apart from the same phone pairing again. Yours then
  can't connect anymore.
- Anyone near can see that a device named "Revvia CAN Bridge" is there, and recognize it
  again by its Bluetooth address. A changing address would be more private, but could break
  reconnecting from a web page in Chrome.
- A stranger can take the only connection for some seconds, again and again. This can
  lock you out as long as they are near, but they get nothing.
- When a phone forgot the adapter, or the other way around, remove it on both sides and
  pair again. The adapter keeps the old bond until the new one is complete, but power that
  fails in just that moment can lose it. Then pair once more.
- When 8 phones are stored, none can pair, not even a known one again. Forget them all first.

## USB

**Whoever has the USB cable needs no pairing:** every program on that computer that may use serial
ports can read and write settings with the same commands as a phone, or send any frame like
with other CAN adapters. A web page has to ask first. While a phone uses the adapter, a program
over USB can only listen, and the other way around.

USB doesn't always say when a program is gone. After 5 seconds of silence, the adapter ends the
connection and what it allowed. With a program for other CAN adapters (slcan), it only listens
again soon after the program closes the port, when what it sent before that is done.

Once the adapter has started, no program can restart it over USB, by opening the port or with
signals. For a new firmware, somebody has to hold the button on the side.

## Untested

**Version 2.2 was only tested at a desk,** with [a program](bench-tests.md#over-usb) on Linux and a
simulated controller, on 2027-01-01. It adds sending with programs for other CAN adapters, and
corrects the USB driver. All 12 tests passed three times in a row. Each time, about 6,000 sent
frames arrived in order at 20, 250 and 500 kbit/s, and USB kept working when the port closed 150
times while the adapter sent. Nobody tried it yet with python-can, SavvyCAN or `slcand`, with
other devices on the bus, with Revvia, with a phone or over Bluetooth, on Windows or macOS, or
with a real controller. Three things were only tried in simulations: waking up after the computer
slept, plugging USB in again while the adapter keeps its power, and USB requests that the adapter
refuses. On a completely full bus with 8 bytes in each frame, USB passed on everything to a
program for other CAN adapters, for 15 seconds at each bit rate: about 1,880 frames each second at
250 kbit/s, 3,760 at 500 and 7,520 at 1,000. Shorter frames, of which more fit on the bus, and
Revvia above 250 kbit/s weren't tried.

**Version 2.1, with the connection over USB, was only tested at a desk,** with
[a program](bench-tests.md#over-usb) on Linux and a simulated controller, on 2027-01-01. Its 10
tests passed, one with 37,440 frames in 20 seconds without a loss while 5,922 commands were
answered. In 6 writes during which the port closed, the controller got everything. It wasn't
tried on Windows or macOS, on a phone, or with a real controller, and this final build not
with Revvia. What follows is about version 2.0.

**Version 2 was tried with one real controller so far,** the one of a Metacycle, on
2026-12-31, with Revvia in Chrome on Linux. Every setting that can be read over CAN was the
same as with the blue Votol adapter. Then it changed one setting, the soft start level, and
changed it back. Reading after each write showed exactly that, and no other setting had
changed. After writing, the controller restarted by itself, as the owner saw. Revvia sends
`13` after a write, so that very likely works, but the CAN bus wasn't recorded. Nobody noted
whether the settings were read before or after the restart, so [it isn't certain that they
were stored](controller.md#the-settings).

With [a simulated controller](bench-tests.md#sending-with-a-simulated-controller), reading, live
values, writing and restarting worked the same day, and it refused to read or write before
that was allowed. A laptop stayed paired when only the program was replaced. The silence of
version 2 wasn't tested again.

These worked with version 1 and the real parts on 2026-12-31: installing, pairing and recording with
Revvia, [the cable](usb-cable.md), 65,512 frames in 21 seconds without a loss, and that the
adapter doesn't acknowledge frames at 250 kbit/s. Most of it was with the firmware before
it was renamed to "Revvia CAN Bridge". The renamed one was installed the same day, and it
doesn't acknowledge frames either. The rest was only tested on a computer:

- **Version 2 with any other controller,** and other settings than that one. Its messages are
  the same, byte for byte, as the ones of the blue Votol adapter that were recorded on a
  Metacycle.
- A recording of restarting a real controller with `13`
- That phones stay paired when Revvia's install page installs again
- Live values from a real controller
- What happens on a real controller when a write fails or is interrupted
- Everything else on the device: the other LED signals, forgetting the phones with the
  button, watchdog, memory use, running for more than 10 minutes
- Pairing with nRF Connect, and with Chrome on Android, Windows and macOS. Also that it is
  really refused outside the pairing time, and that known phones reconnect.
- That Bluetooth connections only get the numbers 0 and 1. The library has room for no
  others. USB shows the number while no program uses it: `# Bluetooth connection 0`.
- That another phone can connect again after every kind of lost connection, and after
  all phones were forgotten
- That the adapter sends no error frames at a wrong bit rate. On the Metacycle, it was
  switched on while the bus was busy, and the other adapter missed no frame. A frame can
  still have been disturbed and repeated: the pulse of
  [that moment](#the-moment-of-switching-on) wasn't measured.
- That the log of nRF Connect can be converted. The tests use the format of a log in
  Nordic's forum.
- The bus of other vehicles. For the Metacycle, 250 kbit/s is right, and the CAN
  IDs `3ff` for the software and `3fe` for the controller were recorded there.

## Worth measuring

- **Power-on.** The ESP32-S3
  [datasheet](https://www.espressif.com/sites/default/files/documentation/esp32-s3_datasheet_en.pdf)
  (version 2.2, table 2-2) lists a low pulse of about 60 µs on GPIO5 at power-up. Low
  is what the transceiver sends as dominant. With an oscilloscope on G5 and between H
  and L, and 60 ohms between H and L: switch on 20 times, press reset 20 times, and
  slowly lower and raise the 5 V.
- **Restarts.** The same measurement when the watchdog or low voltage restarts it.
- **Silence.** Two other CAN devices exchange frames at 250 kbit/s. The adapter is set
  to 125, 500 and 1000 and searches, for 10 minutes. The error counters of the others
  must not change, and G5 must stay high.
- The same while pressing reset, while flashing, and with test versions that crash and
  that hang.
- A bus that is held dominant for a minute at each bit rate must not restart the
  adapter.
