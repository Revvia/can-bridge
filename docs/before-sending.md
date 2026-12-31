# Before a version that can send

Version 1 can't send. This is what was decided for a later version, and what must be
checked before it goes on a vehicle.

## Decided

**Pairing by button, without a code** (2026-12-26). Holding the button is what allows
pairing. There is no protection against someone nearby who, with special equipment,
gets between the phone and the adapter in the seconds of pairing. The owner of this
project accepts this risk for sending as well as for listening. The README describes
it for everyone else.

This decision is only about those seconds. All of the following is still needed to
send a frame:

- an encrypted connection with a bond that exists already. Outside the pairing time no
  bond is added or replaced.
- a short press on the button while exactly this client is connected, and then the
  command from the same client
- a bit rate that was just proven by listening
- the time limit of at most 60 seconds
- a frame on the allowlist. An entry without marked bits only permits exact data.

All of it exists and has tests, but only on a computer.

## To find out

- Which frames only read from the controller. Until that is measured, the allowlist
  stays empty.

## To measure at a desk

- **Power-on.** The ESP32-S3
  [datasheet](https://www.espressif.com/sites/default/files/documentation/esp32-s3_datasheet_en.pdf)
  (version 2.2, table 2-2) lists a low pulse of about 60 µs on GPIO5 at power-up. Low
  is what the transceiver sends as dominant. With an oscilloscope on G5 and between H
  and L, and 60 ohms between H and L: switch on 20 times, press reset 20 times, and
  slowly lower and raise the 5 V.
- **Restarts.** The same measurement when the watchdog or low voltage restarts it. Also worth
  doing for version 1.
- **Silence.** Two other CAN devices exchange frames at 250 kbit/s. The adapter is set
  to 125, 500 and 1000 and searches, for 10 minutes. The error counters of the others
  must not change, and G5 must stay high.
- The same while pressing reset, while flashing, and with test versions that crash and
  that hang.
- A bus that is held dominant for a minute at each bit rate must not restart the
  adapter.

## Moving to a newer Arduino core

Tried on 2026-12-26 with PlatformIO's espressif32 8.0.0, which has Arduino core 3.3.12
with ESP-IDF 5.5. This firmware stays on core 2.0.17 with ESP-IDF 4.4.7, because:

- it doesn't build: `twai_ll_set_mode()` has other parameters there, and `can_bus.cpp`
  needs it for keeping silent
- the core's own configuration replaces settings for NimBLE from `platformio.ini`, such
  as the number of connections. That would have to be solved in another way.
- nothing here was tried on a device yet, and changing the core and the hardware at the
  same time makes mistakes hard to find

A good reason to move later: the core turns on Espressif's own fix for the listen-only
bug (`CONFIG_TWAI_ERRATA_FIX_LISTEN_ONLY_DOM=y`). After moving, check again:

- that the CAN controller's output still goes to the unconnected pin while listening,
  and that the fix can still be read back
- the measurements of silence and power-on above
- every setting for NimBLE in `platformio.ini`, in the built program and not only in the
  file
- the rules about pairing. They depend on the functions inside NimBLE that
  `pairing_guard.cpp` replaces, and on when NimBLE calls them. So after every update of
  NimBLE, too: `pio test -e nimble` runs them with NimBLE's own code, and
  `.github/workflows/test.yml` checks that they are in the built firmware.
