# Building and installing

This is for building the firmware yourself. To only install it, use
[Revvia's install page](https://revvia.github.io/adapter). Building needs a computer with
Python and USB, and only the AtomS3-Lite.

To install it, only connect USB-C, with a normal, uncut cable, and never while the adapter is
connected to a vehicle. This replaces the program that M5Stack installed.

Building needs
[PlatformIO](https://platformio.org/). It was tested with version 6.1.18. Everything else
has fixed versions in `platformio.ini`.

```sh
python3 -m venv ~/.platformio/penv
~/.platformio/penv/bin/pip install platformio==6.1.18
~/.platformio/penv/bin/pio --version
```

On Windows, in the Command Prompt:

```bat
py -m venv %USERPROFILE%\.platformio\penv
%USERPROFILE%\.platformio\penv\Scripts\pip install platformio==6.1.18
%USERPROFILE%\.platformio\penv\Scripts\pio --version
```

If `pio` stopped working after an update of Python (`No module named 'platformio'`),
add `--upgrade` to the first command and repeat the second. Nothing is deleted.

On Linux, installing also needs PlatformIO's
[udev rules](https://docs.platformio.org/en/latest/core/installation/udev-rules.html).

## Every step, the first time

1. Get the files of this project, with git or as a ZIP file, and open a terminal in that
   folder.
2. Install PlatformIO as described above. On Linux, also install the udev rules, and reload
   them as that page says. **If `pio` isn't found later, write
   `~/.platformio/penv/bin/pio` instead,** or on Windows
   `%USERPROFILE%\.platformio\penv\Scripts\pio.exe`.
3. Build the file. This is only for Linux, because step 7 builds it by itself on other
   systems. It needs no hardware:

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
5. Connect the AtomS3-Lite to the computer with a normal, uncut USB-C data cable. A cable that only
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
8. Unplug USB-C. The new program doesn't start by itself, and the LED can stay dark until
   then. If the board is on the CAN base already, you can press the small button on the side
   briefly instead, and go on with step 10.
9. Put the AtomS3-Lite onto the pins of the CAN base, all the way, and plug USB-C in again.
   Leave the CAN terminal empty.
10. **It worked** when the LED pulses slowly in blue.

If it says `Permission denied`, the udev rules are missing or not loaded yet: reload them.
After that, or if the board isn't found or the LED stays dark, unplug it, take it off the
CAN base and start again at step 5. This always works, also after an installation that was
interrupted, because the download mode is built into the chip.

The long name in step 7 fits every board with this kind of chip, which is why no other one
may be connected. From firmware 2.2 on, the adapter only has it in download mode, and is
called "Revvia CAN Bridge" otherwise. Other USB devices can't be chosen by mistake.

## Installing again

**With Revvia's install page,** phones and computers stay paired when the adapter has working
firmware that Revvia installed. Otherwise, the adapter forgets them, and the page says how to
pair again. Keeping them paired this way wasn't tried on a real adapter yet.

**When you build it yourself,** repeat the steps from step 3. **The command for Linux in
step 7 makes the adapter forget all paired phones and computers, but they still remember the
adapter, and connecting fails.** So on each of them:

1. Open the Bluetooth settings, and remove or forget "Revvia CAN Bridge".
2. [Pair again](../README.md#use-it): hold the large button for 3 seconds until the light
   blinks in cyan, release it, and connect within 60 seconds.

To keep them paired, use `pio run -t upload` in step 7 on Linux too. It builds and installs,
and ends with `SUCCESS`. It doesn't touch the place with the pairings.

## First start

The AtomS3-Lite must be on the CAN base. Without it, the pin that receives is connected to
nothing. The LED **pulses slowly in blue**: it waits for a phone. When it shows a long red
light with short gaps, the CAN hardware didn't start; stop here.

The [tests at the desk](bench-tests.md) check everything else.

## The code

- `lib/adapter_core`: everything that needs no hardware, with tests in `test`
  - `frame_ring.h`, `frame_stream`: the memory and the Bluetooth packets
  - `command`, `status`, `version`, `slcan`: the formats
  - `client_link.h`, `usb_link`: what Bluetooth and USB have in common, and USB
  - `id_filter`: which IDs are recorded
  - `bitrate_detector`, `rate_proof.h`: finding the bit rate and being sure of it
  - `pairing`: who may pair and who may use the adapter
  - `button.h`, `led_events.h`, `led_patterns`, `loss_report.h`
  - `transmit_gate`: decides what may be sent, and when
  - `controller_talk`, `settings_block`: the messages of a Votol controller
- `src/can_bus`: the CAN driver and its task. `test/test_can` runs it with imitated
  hardware.
- `src/pairing_guard`: puts the rules of `pairing` into the Bluetooth library.
  `test/test_nimble` runs it together with the library's own code for connections, pairing
  and stored bonds.
- `src/ble_link`: the Bluetooth service
- `src/usb_serial`: the serial port on USB-C, with its name and IDs. `test/test_usb_serial` runs
  it with an imitated USB library.
- `src/usb_driver.c`: the Arduino core's driver for the chip's USB part, with several
  mistakes corrected. They are marked "Changed". `test/test_usb_driver` runs it with imitated
  registers.
- `src/main.cpp`: connects everything. `test/test_main` runs it with an imitated controller.
- `tools/ble2candump.py`: converts a saved Bluetooth recording
- `tools/pretend_controller.py`: plays a controller through a USB CAN adapter, for tests at a
  desk
- `tools/desk_test.py`: tests the real adapter over USB, with a USB CAN adapter
- `tools/package.py`: builds one file for installing, and refuses it without
  room for two copies, which a later update over Bluetooth needs
- [protocol.md](protocol.md): Bluetooth and USB, for other programs
- [controller.md](controller.md): what is on the CAN bus

It uses the Arduino core because it has a CAN (TWAI) driver with error counters, works
with NimBLE, which is much smaller than the other Bluetooth stack, and needs no large
download. There is no WiFi and no update over the air.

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

## Moving to a newer Arduino core

Tried on 2026-12-26 with PlatformIO's espressif32 8.0.0, which has Arduino core 3.3.12
with ESP-IDF 5.5. This firmware stays on core 2.0.17 with ESP-IDF 4.4.7, because:

- it doesn't build: `twai_ll_set_mode()` has other parameters there, and `can_bus.cpp`
  needs it for keeping silent
- the core's own configuration replaces settings for NimBLE from `platformio.ini`, such
  as the number of connections. That would have to be solved in another way.
- this firmware was tried on a device only with core 2.0.17, and changing the core means
  testing everything again

A good reason to move later: the core turns on Espressif's own fix for the listen-only
bug (`CONFIG_TWAI_ERRATA_FIX_LISTEN_ONLY_DOM=y`). After moving, check again:

- that the CAN controller's output still goes to the unconnected pin while listening,
  and that the fix can still be read back
- the [measurements of silence and power-on](safety.md#worth-measuring)
- every setting for NimBLE in `platformio.ini`, in the built program and not only in the
  file
- the rules about pairing. They depend on the functions inside NimBLE that
  `pairing_guard.cpp` replaces, and on when NimBLE calls them. So after every update of
  NimBLE, too: `pio test -e nimble` runs them with NimBLE's own code, and
  `.github/workflows/test.yml` checks that they are in the built firmware.
