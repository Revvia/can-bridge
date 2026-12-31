# The messages of a Votol controller

What this adapter says to a Votol controller, and what it answers. For the Bluetooth side,
see [the protocol](protocol.md). Numbers are hexadecimal unless they are lengths, places or
bit rates.

This was recorded on a Sondors Metacycle in December 2026, while the usual blue adapter
read, wrote and restarted its controller. `test/recorded.h` has some of these messages, and
the tests compare every byte.

The controller uses 250 kbit/s. The adapter asks with the standard ID `3FF`, and the
controller answers with `3FE`. All frames have 8 bytes. They have no numbers, so a lost one
is only noticed by the checksum or by the time.

| To the controller | Frames | Answer |
| --- | --- | --- |
| `0A 55 AA AA 00 00 00 00`: read | 1 | 17 frames with the settings |
| `09 55 AA AA 00 AA 00 00`: live values | 2 | 3 frames |
| `07 55 AA AA 00 AA 00 00`: write | 17 | 1 frame: `55` accepted, `AA` refused |
| `02 55 AA AA 00 AA 00 00`: restart | 1 | `02 55` |

**Other first bytes are dangerous.** `06` starts a firmware update. `01` turns off the
throttle until the next restart. In the request for live values, `55` as the sixth byte is
remote control and can turn the motor, and `55` as the eleventh stores the calibration. This
firmware never makes any of them. It also refuses settings that have `55 AA AA` where a command would have it, in
case the controller misses the first frame.

**An unfinished message is dangerous, too.** After the first frame of `07` or `09`, the
controller takes everything on `3FF` as the rest of it, for half a second. When it missed the
second frame of `09`, it would use the next message as its calibration, and measure a wrong
voltage and current. So the adapter is quiet for 0.8 seconds after one of these failed.

The blue adapter also sends `55 55 AA AA` and 4 more bytes after it got the settings. The
controller ignores that, and this adapter doesn't send it.

The adapter only sends after it heard 50 frames without an error, so it can't be used with a
controller that never sends anything by itself.

## The settings

A block has 136 bytes: `07 55 AA AA`, 4 bytes without a meaning, `37 5A 00 00`, 119 bytes of
settings, their CRC-16/XMODEM with the low byte first, and 3 zeros.

The settings are almost the ones of
[the serial protocol](https://metacyclopedia.github.io/serial-protocol/), in the same
order, but pairs of bytes are the other way around here. These are all values with 16 bits,
and also **the ports,** whose function comes first here. The pairs begin at 2, 4, 7, 9, 11, 17,
22, 24, 26, 34, 39, 41, 43, 52, 54, 56, 61, 63, 65, every second one from 68 to 82 and from 85
to 99, 108 and 110, counting from 0. The rest is different:

| Bytes | |
| --- | --- |
| 67 | The weak flux calibration. Over serial it is at 84. **What serial has at 67 is something else, and must not be copied to 67 here.** |
| 112, 113 | The calibration of the current. Over serial it is at 15 and 16. |
| 114, 115 | The calibration of the voltage. Over serial it is at 13 and 14. |
| 0, 13 to 16, 49, 50, 84, 101, 116 to 118 | 0 when read, and ignored when written |

The controller ignores 112 to 115 in a write, but gives them back until it is restarted. So
the adapter always writes the calibration that it read before.

- `55` after a write only says that the checksum was right. The controller stores the
  settings after that, and reading gives back what was written, stored or not, until it is
  restarted.
- When a frame of a write is missing, it doesn't answer and stores nothing. But it collects
  a write in the memory that it reads from. So until a restart, reading gives the new
  settings that arrived, together with the old ones. The same is true when it answers `AA`.

## Live values

The second frame of the request is the kind, the weak flux calibration, `AA`, the
calibration of the voltage and of the current with the high byte first, and a checksum.
**The controller uses this calibration at once.** With zeros, it measures 0 V. That is why a
program can't choose it.

The checksum is `DC`, combined by XOR with the 11 bytes after the first `AA AA`.

The answer has `09 55 AA AA` and 3 bytes without a meaning, then these 17, with the high byte
first:

| Offset | Size | |
| --- | --- | --- |
| 0 | 2 | Voltage in 0.1 V, or the first value of the axes |
| 2 | 2 | Current in 0.1 A with a sign, or the second value of the axes |
| 4 | 1 | Unknown |
| 5 | 4 | Faults, a bit for each |
| 9 | 2 | Speed in rpm, with a sign |
| 11 | 1 | Temperature of the controller in °C, plus 50 |
| 12 | 1 | Temperature of the motor in °C, plus 50 |
| 13 | 2 | Unknown |
| 15 | 1 | Gear in the lowest 2 bits, and other states |
| 16 | 1 | Status |
