# Protocol

For programs that talk to the adapter. The [README](../README.md) explains what it does.
Bytes that are written like `C3` are hexadecimal; other numbers are decimal. All numbers have
the lowest byte first.

The same commands, status and frames go over [Bluetooth](#bluetooth) or [USB](#usb).

## Bluetooth

The adapter advertises as "Revvia CAN Bridge" and has one service, which it doesn't advertise.
One phone can be connected.

| | UUID | |
| --- | --- | --- |
| Service | `66672b05-00fb-4821-8b46-04de55caecf4` | |
| Status | `a7cbf861-3ae6-41d6-9f03-8ccd1135b6b8` | read, notify |
| Frames | `2ec34966-91c5-486c-bf1b-13dad0a9e9ac` | notify |
| Command | `cfb37bcc-2fe4-41b6-89f0-cfcaa285dec1` | write, notify |

Everything, also turning on notifications, needs an encrypted connection with a bond (LE
Secure Connections, "Just Works").

**Read the status first after connecting.** That makes the phone encrypt or pair. When
the answer is empty, the adapter hasn't finished that yet: read again after a moment.

In a web page with Web Bluetooth:

```js
const device = await navigator.bluetooth.requestDevice({
    filters: [{ name: "Revvia CAN Bridge" }],
    optionalServices: ["66672b05-00fb-4821-8b46-04de55caecf4"],
});
```

Then connect, read the status, and only then turn on notifications and write. Chrome
[leaves pairing to the system](https://chromium.googlesource.com/chromium/src/+/main/content/browser/bluetooth/README.md)
on Android and macOS. On Windows and Linux it pairs by itself, and in its
[source](https://chromium.googlesource.com/chromium/src/+/main/content/browser/bluetooth/web_bluetooth_service_impl.cc)
a failed read starts pairing in more cases than a failed write. On Linux, Web Bluetooth
is [not fully supported](https://github.com/WebBluetoothCG/web-bluetooth/blob/main/implementation-status.md).
There, Chrome [keeps the connection of a paired adapter](https://chromium.googlesource.com/chromium/src/+/main/device/bluetooth/bluez/bluetooth_device_bluez.cc)
after `device.gatt.disconnect()`. Then sending stays on, and nobody else can use the adapter. So
before that, write `06 00`, wait for the answer, and write `04`. Closing the page may keep it too, so
also begin each connection with `06 00`. The adapter is free again when
the computer disconnects it, when you hold the button for 3 seconds, or when it is unplugged.
When the same page connects again there, call `stopNotifications()` before `startNotifications()`,
or no answers arrive.
With the adapter, only Chrome on Linux and one phone were tried, and pairing worked.

## USB

Since version 2.2. The USB-C port is a serial port, and every bit rate of it works. There
is no pairing. Each message is one line:

`!`, a letter, the content in hexadecimal with capital letters, a checksum, and a carriage return
(`0D`).

The checksum is the CRC-16/XMODEM of the letter and the content's bytes, also in hexadecimal, low
byte first. The content is the same as over Bluetooth:

| To the adapter | |
| --- | --- |
| `H`, 4 bytes of your choice | Hello. Begins a connection, and ends the one before. |
| `C`, command | [A command](#commands) |
| `K` | Still there. No other letter counts as that. |
| `B` | Goodbye |

| From the adapter | |
| --- | --- |
| `G`, your 4 bytes | The connection began. Ignore everything before this. |
| `A`, answer | The answer to a command |
| `S`, status | [The status](#status) |
| `F`, frames | [A packet with frames](#frames) |
| `X` | There is no connection. Say hello again. It is the answer to a message, and also comes when the button ended the connection. |

For example, hello is `!H01020304461E`, the question for the version is `!C01BE48`, and
still there is `!KAFF9`.

- **Answer each status with `K`.** USB doesn't always tell the adapter when a program is gone. So after
  5 seconds without a message, the connection ends, and so does everything that it allowed. You notice
  that because no status comes anymore. The next message gets `X`.
- Begin with a carriage return, which ends half a line from before. The adapter does the same, so
  ignore empty lines.
- Ignore lines with a wrong checksum and letters that you don't know. The adapter does that,
  too, so a damaged command gets no answer.
- When the computer reads too slowly, frames are lost and counted, as over Bluetooth.
- The port is called "Revvia CAN Bridge", and has the USB IDs `303A:4001`. Other devices with
  an Espressif chip can have the same IDs, so only the answer to hello shows that it is this
  adapter. While it waits for a new firmware, and for a moment when it starts, it is "USB
  JTAG/serial debug unit" with `303A:1001`. With a firmware before 2.2, it always is.
- **Turn on DTR,** or nothing arrives. Most programs do that when they open the port.
- Opening the port doesn't restart the adapter. After it was plugged in, it can take a moment, so
  say hello again every half second until the answer comes.

### Bluetooth and USB together

**Whoever came first uses the adapter** until its connection ends. The other one still gets the
status, with bit `80` set, and every command of it gets result 17.

### With other CAN programs (slcan)

Programs for serial CAN adapters, such as `slcand`, python-can and SavvyCAN, can record and
send any frame over USB. Only python-can was tried, with a simulated adapter. They use the text
commands of the LAWICEL CANUSB:

| Command | |
| --- | --- |
| `S0` to `S6`, `S8`, `S9` | 10, 20, 50, 100, 125, 250, 500, 1000 or 83.3 kbit/s. Not while a phone uses another one. `S7` is refused: it means 750 in some programs and 800 in others. |
| `O` | Open. The adapter then confirms the frames of others, and you can send. |
| `L` | Open and **only listen** |
| `M0`, `M1` | While closed: whether `O` is normal, or only listens like `L`, until the port closes |
| `t1232AABB`, `T000001232AABB` | Send a frame with an 11-bit or 29-bit ID: the ID, the length, the data. No CAN FD. |
| `r1232`, `R000001232` | The same for a remote frame, without data |
| `C` | Close. What was sent just before still goes out, until 0.1 seconds pass without a frame. The same with `L` after `O`. To stop a long list of frames at once, unplug the adapter. |
| `Z0`, `Z1` | Without or with times in the frames, until the port closes. A time is 4 hexadecimal digits at the end of a frame: milliseconds, from `0000` to `EA5F`, and then it starts over. |
| `F` | Problems since the last time, or since it was opened: `02` too many frames waited to be sent, `08` frames were lost, `80` bus errors. The answer is `F` and 2 hexadecimal digits, such as `F00`. |
| `V`, `N` | Version and serial number: `V1030` for version 3.0, and `NRCB1` for every adapter |

When a program closes the port without `C`, the adapter goes on listening, but sends nothing
until the next `O`. So ignore everything that comes before the answer to `O`. The same when
the computer slept while the port was open: the adapter still gives frames, but send `O` again
before sending.
A filter of a phone that is connected also counts here.

The answer to a frame is `z`, or `Z` for a 29-bit ID. It means that the frame waits to be sent,
not that it was. Your own frames don't come back. 288 can wait. Then the adapter takes the next
ones as fast as the bus does, and refuses them when nothing goes out for 0.1 seconds. When nobody on the bus
confirms your frames, they stay there until you close. After too many errors (bus-off), what
waits is lost, and frames are refused for a second.

With `O`, nothing checks the bit rate: **a wrong one disturbs the bus.** Only listen when you
aren't sure. After a bit rate that the adapter doesn't have, or that a phone changed meanwhile, `O` is
refused until the next `S`.

Everything else gets the error byte `07` and does nothing. So does a frame while it only
listens, or while too many wait.

Listening works while a phone is connected. Who may send follows the
[rule above](#bluetooth-and-usb-together): after `O`, a phone gets result 17 until you close, and
when the phone came first, `O` only listens until it is gone. This doesn't work together with a
connection that began with hello: the one that came last has the port.

## Commands

Over Bluetooth, turn on notifications of the command characteristic for the answers. Write one
command and wait for its answer before the next.

| Bytes | Command |
| --- | --- |
| `01` | Version |
| `02`, bit rate (2 bytes) | Bit rate in kbit/s: 10, 20, 50, 83 (means 83.3), 100, 125, 250, 500 or 1000. For example, `02 F4 01` is 500. 0 (`02 00 00`) finds it when it is 125 or more. The answer comes at once, and the search then takes up to 9 seconds and needs traffic. The status says when it is over. After a start it is 250. |
| `03`, history (1 byte) | Start the frames. History 0 begins now, 1 begins with the oldest frame in memory. |
| `04` | Stop the frames. Recording into memory continues. |
| `05` | Clear the memory and all counters. The numbers of the frames continue, so there can be a gap. Until the adapter starts again, a program can take that for missing frames. |
| `06`, mode (1 byte) | 0: only listen, as after each connection. 1: you may send. See [sending](#sending). |
| `07` | Record all IDs. This also ends a filter that was only begun. |
| `08`, mode (1 byte) | Begin a filter. Mode 0 records only the listed IDs, mode 1 records all except the listed IDs. |
| `09`, type (1 byte), first ID (4 bytes), last ID (4 bytes) | Add a range to the filter that was begun, up to 32. Type 0 is standard, 1 is extended. Both IDs belong to the range. A single ID is a range with the same ID twice. |
| `0A`, number of ranges (1 byte) | Use the filter that was begun. The number must be right, so that no range is missing. 0 is only possible in mode 1, and means that everything is recorded. |
| `14`, frames | [Send these frames](#sending) |

The answer is the first byte of the command with `80` added, then a result:

| Result | |
| --- | --- |
| 0 | Ok |
| 1 | Unknown command |
| 2 | Wrong length |
| 3 | Wrong value |
| 4 | Busy. The bit rate can't change while you may send or while frames are still on their way. Frames can't be sent while the bit rate changes, or before the answer to the ones before them. |
| 6 | Turn on sending first, with [`06 01`](#sending) |
| 8 | The filter wasn't begun, is full, has another number of ranges, or is an empty list of the only IDs to record. Begin again. |
| 14 | Not all of the frames got onto the bus. See [sending](#sending). |
| 16 | The same, or none of them, because of too many errors on the bus (bus-off) |
| 17 | Another program uses the adapter, over USB or Bluetooth. See [both together](#bluetooth-and-usb-together). |

Versions before 3 also had the commands `10` to `13` and the results 5, 7, 9 to 13 and 15, for one
kind of device. They won't be used for something else.

A command that isn't ok changes nothing, with two exceptions: results 14 and 16 can come after
some of the frames were sent, and result 8 throws away the filter that was begun. The one
in use stays. A filter that was begun is also gone after disconnecting; the one in use
stays until the next start.

The answer to a successful version command continues with the firmware version (3 bytes),
the version of the status format (1), the version of the frame format (1), how many
frames fit in the memory (2), how many ranges fit in the filter (1) and the features (4):
`81 00 03 00 00 01 C3 00 10 20 17 00 00 00` is version 3.0.0, status format 1, frame format
`C3`, 4096 frames, 32 ranges and the features 0, 1, 2 and 4.

### Sending

Any frame, to any device. This works the same over Bluetooth and USB.

1. Write `06 01`. From then on, the adapter takes part in the bus: it also confirms the frames
   of others. **The bit rate must be right, or this disturbs the bus.** Nothing checks it, as
   with other CAN adapters. To find out, listen first: the status counts
   the received frames and the bus errors.
2. Write `14` and the frames. They are sent in this order, and nothing of yours comes between them.
3. Wait for the answer. It comes when all of them are on the bus: `94`, a result, and how many
   were sent (1 byte). When nothing was sent because of the command itself, the answer has no
   number. Other commands work in between.

Each frame:

| Size | |
| --- | --- |
| 1 | Pause in milliseconds: at least this long after the frame before it was sent. 0 is as fast as possible. |
| 1 | Bits: `80` extended ID, `40` remote frame, and the length code in the lowest 4. The others must be 0. |
| 2 or 4 | ID, 4 bytes when it is extended |
| 0 to 8 | Data. A length code above 8 also means 8 bytes. A remote frame has none. |

After the pause, it is the same as in [a packet with frames](#frames). For example,
`14 00 02 23 01 AA BB` sends the standard ID `123` with the data `AA BB`.

One command has up to 20 frames and 244 bytes. That is 20 standard frames with 8 bytes, or 17
extended ones. Over Bluetooth, a command must fit into one write, which is the MTU minus 3: the
adapter takes no long writes. Most systems have an MTU of 247 or more. With a smaller one, use several commands.

- **What the adapter took, it sends**, also when the connection ends before that, or after
  `06 00`. So a message of several frames isn't cut in the middle.
- **When a frame can't be sent for 0.2 seconds,** the adapter stops, and nothing of the rest is sent later.
  The answer is result 14, or 16 after a bus-off. That happens when nobody on the bus
  confirms the frame, such as when everything else is turned off. The number says how many frames
  surely were sent. The one after them can have been sent, too.
- After a bus-off, the adapter doesn't send for a second, and frames get result 16. After that,
  sending works again. Don't just go on: something is wrong with the bit rate or the
  wires.
- **To get answers from a device,** start the frames with `03 00` before you send. Your own frames come back with
  bit `20`, in the right place between the others. A [filter](#which-ids-a-filter-records)
  with only the IDs that you need keeps the connection fast. Your own frames always pass it.
- **Only one command `14` runs at a time.** Another one gets result 4 until the answer to the first, so
  long pauses in it hold up everything else that you want to send.
- Sending is off again after `06 00`, when the connection ends, and for each new one.

#### Example: ask a device and get a long answer

This reads the vehicle identification number (VIN) with UDS, from a control unit that listens to
`7E0` and answers with `7E8`, at 500 kbit/s:

| | Write | |
| --- | --- | --- |
| 1 | `02 F4 01` | 500 kbit/s |
| 2 | `08 00`, `09 00 E8 07 00 00 E8 07 00 00`, `0A 01` | Only `7E8` |
| 3 | `03 00` | Start the frames |
| 4 | `06 01` | You may send |
| 5 | `14 00 08 E0 07 03 22 F1 90 00 00 00 00` | The question, `22 F1 90` |
| 6 | `14 00 08 E0 07 30 00 00 00 00 00 00 00` | After the first frame of the answer, which begins with `10`: send the rest |
| 7 | `06 00`, `07` | After the whole answer: only listen, and record all IDs again |

In the frames, you see your question with bit `20`, then the first frame from `7E8`, then your
second message, and then the rest. Wait for the answer to each command before the next one.
Nobody tried this example with a real device yet.

### Features

**Ask for the features, and don't guess them from the firmware version.** Then a program
also works with later versions and with adapters made by others. The features are one
number with a bit for each:

| Bit | Value | The adapter |
| --- | --- | --- |
| 0 | `01` | can find the bit rate: command `02` with 0 |
| 1 | `02` | can send the frames in its memory: command `03` with history 1 |
| 2 | `04` | has firmware that can send on the CAN bus. Version 1 never has this. Whether sending is allowed now is in the status. |
| 3 | `08` | had commands for one kind of device. Only version 2 has this. |
| 4 | `10` | sends any frames: command `14`, and command `06` with 2 bytes |

Without feature 0, the answer to `02 00 00` is result 3, and without feature 1 the answer to
`03 01` is. Nothing changes then: the bit rate stays, and the frames don't start.

There is no bit for the ID filter: an adapter without one says that 0 ranges fit.

- Ignore bits that you don't know.
- If the answer ends before the features or has only 1 to 3 bytes of them, nothing is
  known about them. It doesn't mean that the adapter has none.
- Later versions only add at the end of this answer, so ignore what comes after the part
  that you know. A new feature gets a new bit. A bit never gets another meaning, also when
  its feature is gone.
- The whole answer has to fit into 20 bytes, the most that the smallest MTU allows.

### Which IDs a filter records

One filter has one mode and up to 32 ranges, with any gaps and in any order. They can
overlap. Standard and extended IDs are separate, also when their numbers are equal:

| | In mode 0 | In mode 1 |
| --- | --- | --- |
| An ID in the list | recorded | left out |
| An ID that isn't in the list | left out | recorded |
| Extended IDs, when the list has only standard ones | all left out | **all recorded** |
| Standard IDs, when the list has only extended ones | all left out | **all recorded** |

To leave out all extended IDs in mode 1, add the range
`09 01 00 00 00 00 FF FF FF 1F`. Frames that the adapter itself sent are always recorded.

The change is complete between two frames: none is judged by a filter that is only partly
there.

## Status

44 bytes, once per second and after each command. After command `02`, it comes when the
new bit rate or the search has begun. Newer versions may add fields at
the end. Notifications need an MTU of at least 47, but it can always be read.

| Offset | Size | |
| --- | --- | --- |
| 0 | 1 | Format, 1 |
| 1 | 1 | Bits: `01` frames are started, `02` you may send, `04` the MTU is too small for frames, `08` finding the bit rate, `10` the hardware confirmed listen-only mode when the bus was opened, `20` an ID filter is on, `40` it records all except the listed IDs, `80` [another program](#bluetooth-and-usb-together) uses the adapter |
| 2 | 1 | Bus: 0 closed, 1 running, 2 bus-off |
| 3 | 1 | Mode: 0 listen-only, 1 normal |
| 4 | 2 | Bit rate in kbit/s |
| 6 | 1 | Transmit error counter. Always 0 while only listening, because the hardware doesn't count then. |
| 7 | 1 | Receive error counter, the same |
| 8 | 2 | Times of bus-off |
| 10 | 4 | Received frames, also those that the filter left out |
| 14 | 4 | Sent frames |
| 18 | 4 | Bus errors |
| 22 | 4 | Frames lost before they were in memory |
| 26 | 4 | Frames overwritten in memory before they could be sent |
| 30 | 8 | Microseconds since the start |
| 38 | 1 | Ranges in the ID filter, up to 32. 0 when everything is recorded |
| 39 | 4 | Frames that the ID filter left out |
| 43 | 1 | 0. Version 2 had a time here, and version 1 doesn't have this byte. |

## Frames

Each notification, or line over USB, has one packet with up to 255 frames. Over Bluetooth, it
needs an MTU of at least 41. A frame waits at most about 50 ms for others.

| Offset | Size | |
| --- | --- | --- |
| 0 | 1 | Format, `C3`. `C1` and `C2` were drafts. |
| 1 | 1 | Number of frames |
| 2 | 4 | Number of the first frame. All frames in memory are numbered in the order they were received. A gap between two packets means that this many are missing. Frames that the filter left out have no number. |
| 6 | 4 | All frames lost so far, the sum of both kinds in the status. It can be above 0 at the start of a recording, so only count what is added. |
| 10 | 4 | All frames that the ID filter left out so far |
| 14 | 1 | Filter in use when these frames were recorded: 0 none, 1 only the listed IDs, 2 all except the listed IDs. When it changes, a new packet begins. Another list with the same mode can't be seen here. |
| 15 | 8 | Time of the first frame in microseconds since the start |
| 23 | | The frames |

Each frame:

| Size | |
| --- | --- |
| 2 | Microseconds since the frame before it, 0 for the first |
| 1 | Bits: `80` extended ID, `40` remote frame, `20` sent by this adapter, `10` not used yet, and the length code in the lowest 4 |
| 2 or 4 | ID, 4 bytes when it is extended |
| 0 to 8 | Data. A length code above 8 also means 8 bytes. A remote frame has none. |

The time is when the frame was taken from the CAN driver, not when it was on the bus.
Usually that is much less than a millisecond later, but after a busy moment several
frames can have almost the same time. The order is always right.
