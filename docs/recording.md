# Recording without Revvia

With Revvia, connect and let its Capture page do the rest. These steps are for nRF Connect,
an app that shows every detail.

1. Pair as in the [tests at the desk](bench-tests.md). The vehicle is parked and switched
   off. Connect the adapter to it, then switch the vehicle on. Without power, the
   controller says nothing.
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
   [the blue adapter](usb-cable.md#the-blue-votol-adapter-at-the-same-time), these steps are
   good: connect, read the settings, and let it show live values for a while.
9. Write `04` to stop. Save the log and convert it:

   ```sh
   tools/ble2candump.py log.txt > recording.log
   ```

`recording.log` has the format of `candump -l`, and `canplayer` can read it. Its lines
with `#` are remarks: which time in the phone's log belongs to the first frame, where a
new recording begins, and which kind of filter was on. For programs that don't like them,
remove them with `grep -v '^#'`. The times are seconds since the adapter was switched on.
The converter also reports whether anything is missing or damaged. When the same log
also has the settings of a controller, each time counts as one damaged value.

## Over USB

Programs for serial CAN adapters can record through the USB-C port, with a normal data cable.
These commands let the adapter only listen, so a wrong bit rate disturbs nothing. To also send
with the program, see below. For example with [can-utils](https://github.com/linux-can/can-utils)
on Linux, at 250 kbit/s (`-s5`):

```sh
sudo slcand -l -c -s5 /dev/ttyACM0 can0
sudo ip link set can0 up
candump -l can0
```

Or with [python-can](https://python-can.readthedocs.io/):

```sh
python3 -m can.logger -i slcan -c /dev/ttyACM0 -b 250000 --listen-only -f recording.log
```

Before python-can 4.7, write `--listen-only=True`. Version 4.6 ignores that, but
knows `--bus-kwargs listen_only=True`. SavvyCAN can't only
listen: its setting for that only stops its own sending.

**To also send,** which needs version 2.2 of the adapter, use `-o` in place of `-l`, or leave out
`--listen-only`. Check the bit rate first.

If the last program crashed, the recording can begin with a frame or two from before. To avoid
that, unplug the adapter and plug it in again first.

The [list of commands](protocol.md#with-other-can-programs-slcan) has the other bit rates.

Because the adapter never acknowledges while it only listens, a test bus needs two other
devices. With only one, it repeats the same frame forever.

## How much fits through Bluetooth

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

## Recording only some IDs

When a fast bus is too much, record only what is interesting. For example, 2 of 10
equally frequent IDs on the full 1 Mbit/s bus need only about 25 kB/s.

There are two kinds of lists: record **only the listed IDs**, or record **all except the
listed IDs**. One list is of one kind. It has up to 32 entries, and each is a single ID or a
range. They can have gaps between them.

Send the list just before you start the frames, which is step 6 above.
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
the kind. Details are in [the protocol](protocol.md#which-ids-a-filter-records).

The filter only chooses what is kept in memory. The CAN hardware still receives
everything: a filter in the hardware can't be changed without closing the bus, and it
can't match several exact ranges. It has nothing to do with sending.
