# Use the CAN Bridge

It works over Bluetooth or USB, with any program that knows slcan or
[its own protocol](protocol.md). One program can use it at a time.

## Only listen, or also send

| | Only listening | Sending turned on |
| --- | --- | --- |
| Receives all frames | Yes | Yes |
| Confirms the frames of other devices (ACK) | No | Yes, like every normal device on the bus |
| Can send frames | No | Yes, any frame |
| A wrong bit rate | Disturbs nothing | **Disturbs the bus** |

**It always begins with only listening:** after it gets power, and for each new connection. The program
decides when that changes, and there is no button to press. Only a web page in Chrome on Linux can leave a Bluetooth
connection behind [with sending still on](program.md#mistakes-that-are-easy-to-make):

| | Only listen | Turn on sending |
| --- | --- | --- |
| slcan | `L`, or `M1` and then `O` | `O` |
| Its own protocol | `06 00` | `06 01` |

That a wrong bit rate disturbs nothing while it listens is how the firmware is made and tested in simulations.
[With an oscilloscope](https://github.com/Revvia/can-bridge/blob/master/docs/safety.md#worth-measuring), you can
check it yourself.

On a bus that you don't know, listen first. When frames arrive without errors, the bit rate is right.
The adapter can also find it by itself, with [command `02`](protocol.md#commands).

A device that is alone on a desk with the CAN Bridge needs someone who confirms its frames. So turn on
sending there, or it repeats the same frame forever.

## Over USB, with the program you have

Connect it to the computer. Nothing has to be installed or paired. It is a serial port with the name
"Revvia CAN Bridge": `/dev/ttyACM0` or similar on Linux, `/dev/cu.usbmodem…` on macOS and `COM…` on
Windows. The speed of the serial port doesn't matter.

### python-can

```sh
pip install "python-can>=4.7" pyserial
python3 -m can.logger -i slcan -c /dev/ttyACM0 -b 250000 --listen-only
```

Without `--listen-only`, it also takes part in the bus. **Older versions of python-can can
ignore it without a word,** so check yours with `pip show python-can`. To send from your own program, see the
[example](program.md#python-with-python-can).

### Linux, as a network interface

With [can-utils](https://github.com/linux-can/can-utils), every program for SocketCAN can use it. `-l` only
listens, `-s5` is 250 kbit/s:

```sh
sudo slcand -l -c -s5 /dev/ttyACM0 can0
sudo ip link set can0 up
candump can0
```

To also send, use `-o` in place of `-l`. Then send with `cansend can0 123#AABB`.

### SavvyCAN

Add a connection of the kind "LAWICEL / SLCAN Serial" and choose the port and the bit rate. SavvyCAN always opens the
adapter for sending, also when its own "Listen Only" is on. So the bit rate must be right.

### Bit rates

| slcan | `S0` | `S1` | `S2` | `S3` | `S4` | `S5` | `S6` | `S8` | `S9` |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| kbit/s | 10 | 20 | 50 | 100 | 125 | 250 | 500 | 1000 | 83.3 |

## Over Bluetooth

Each phone or computer has to be paired once:

1. Hold the **large button on top** for 3 seconds, until the light blinks in cyan (blue-green). Release it.
2. Within 60 seconds, connect in your program and choose "Revvia CAN Bridge". The light turns green for
   2 seconds when it is paired.

After that, it connects without the button. Up to 8 phones and computers can be paired. Hold the button for
10 seconds to forget all of them.

Programs for slcan don't find it over Bluetooth, because slcan needs a serial port. These work:

- **[Revvia](https://revvia.github.io/capture)** records and shows any CAN bus in the browser. It needs Chrome on
  Android, or Chrome or Edge on a computer. There is no program for iPhones.
- **[This small example](examples/web-bluetooth.html)** listens and sends in the browser. It is also a start for
  your own program.
- **[nRF Connect](https://github.com/Revvia/can-bridge/blob/master/docs/recording.md#with-nrf-connect)** shows every detail.

Pairing has no code. Whoever pairs while the light blinks in cyan can use the adapter, so look whether
it was you.

## Light

| Light | Meaning |
| --- | --- |
| Blue, slow pulse | Waiting for a connection. A green blink in between: frames arrive. |
| Blue, steady | Connected, and the bus is quiet |
| Green, flickering | Connected, and frames arrive |
| Orange in the flicker | It also sends |
| Cyan, blinking | A new phone or computer can pair |
| Green for 2 seconds | Paired |
| White for 4 seconds | All pairings are forgotten |
| Red, 3 short blinks | Errors on the bus, usually because of a wrong bit rate |
| Red, long with short gaps | The CAN hardware didn't start |

## When something doesn't work

- **No frames, and blue light:** H and L are swapped, a wire is loose, or the bus is switched off.
- **Three short red blinks:** try another bit rate.
- **The program can't open the port:** another program has it open, or on Linux
  [permission is missing](build.md#1-install-the-firmware). ModemManager can also hold it for the first
  minute.
- **"Revvia CAN Bridge" isn't in the Bluetooth list, or pairing fails:** hold the large button again. If it was paired
  before, first remove it in the Bluetooth settings of the phone or computer.
- **A program over USB can't send or change the bit rate, and a phone is connected:** whoever came first
  controls the adapter. Disconnect the phone.
- **Frames that you send don't arrive:** no other device on the bus confirms them. Check that something else is
  on, and that it has the same bit rate.

## What to know about safety

- **The adapter sends what the program tells it to,** and doesn't know what it does. Some frames can stop
  or damage a machine.
- **Only listening is checked in the hardware.** The adapter cuts its own sending line to the bus while it
  listens. The [details](https://github.com/Revvia/can-bridge/blob/master/docs/safety.md#listening-only), and how
  to test it yourself, are on GitHub.
- **A paired phone can send at any time** while it is in range. Forget the phones that shouldn't.
