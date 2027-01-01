# Tests at the desk, before the first vehicle

Do these in order after [building](building.md), and all of them again with every new version.
Stop when a result is different.

When nothing arrives, first unplug the USB CAN adapter from the computer, plug it in again and
send the frame again.

**Results so far, all from 2026-12-31 and with version 1:** tests 1, 2 and 13 passed. In test 13,
one frame was received 65,512 times, until the USB CAN adapter was switched off. Tests 4 and 15
passed in part: pairing and recording with Revvia worked on a laptop with Linux, but not every
detail was checked. The others have not been done yet. With version 2.2, only
[the program for USB](#over-usb), replugging and pairing were done. With version 3.0,
only the program for USB. [What else was tried](safety.md#untested) isn't part of these tests.

1. **[Install](building.md)** with only USB-C connected, with a normal, uncut cable. It says `Hash of data verified`, or "Installed" on Revvia's install page.
2. **Unplug, put the AtomS3-Lite on the CAN base, connect USB-C again.** Leave the CAN terminal empty. The light pulses slowly in blue. Long red with short gaps means that the CAN hardware didn't start.
3. **Connect without pressing the button and read the status.** If a phone was paired before, first hold the button for 10 seconds until the light is white, and remove "Revvia CAN Bridge" in the phone's Bluetooth settings. Then connect. Pairing is refused, and the phone is disconnected after some seconds.
4. **Pair:** hold the large button on top for 3 seconds until the light is cyan, then release it. Connect to "Revvia CAN Bridge", read the status and accept. The light is green for 2 seconds, then steady blue.
5. **Read the status.** It starts with `01-10-01-00-FA-00`. `14` as the second byte is also fine. With `00` or `04`, don't connect the adapter to a vehicle.
6. **Watch USB** (`pio device monitor`) while connecting. Close the monitor afterwards. It says `# Bluetooth connection 0` or `1`. With 2 or more, stop: the library has no room for that.
7. **Ask for the version:** turn on notifications of the command characteristic and write `01`. The answer is `81 00 03 00 00 01 C3 00 10 20 17 00 00 00`. See [the protocol](protocol.md#features) for what the numbers mean.
8. **Reconnect,** then restart the adapter and reconnect again. The light is steady blue both times, without the button. If it isn't, read the status once more: some phones only encrypt the connection then.
9. **Connect and cancel quickly,** about 50 times, also while walking out of range. The slow blue pulse always comes back, and the phone can connect again.
10. **Pair the same phone again:** remove the adapter on the phone, then hold the button for 3 seconds. Green for 2 seconds, and no restart.
11. **Forget all phones:** hold the button for 10 seconds, once while connected and once while a phone is trying to connect. The light is white for 4 seconds, and the old phone is refused. Three short red blinks mean that it failed: do it again. Then remove the adapter on the phone and pair again.
12. **Set the filter example:** turn on notifications of the command characteristic again, because forgetting the phone also deleted that. Then write `08 01`, `09 00 00 00 00 00 63 00 00 00`, `09 00 65 00 00 00 E7 03 00 00` and `0A 02`. The answers are `88 00`, `89 00`, `89 00` and `8A 00`. The second byte of the status becomes `70` or `74`. The filter is gone after a restart.
13. **Silence with one USB CAN adapter:** do [these steps](safety.md#is-it-really-silent), with nothing else on the bus. Only this result is good: after **one single** frame, "received frames" in this adapter's status keeps growing until the last time you look. If it grew by exactly 1, don't connect this adapter to a vehicle. Everything else says nothing about silence: find the reason and repeat the test. Don't go by what the program for the USB CAN adapter says. Many show a frame as sent although nobody acknowledged it.
14. **Silence at a wrong bit rate:** this needs a second CAN device and one that shows its error counters, or an oscilloscope. Set this adapter to 500 kbit/s (`02 F4 01`) on the 250 kbit/s bus. The error counters of the other devices stay the same, and G5 stays high. With an oscilloscope, also look at G5 at power-on and reset. A single low pulse of about 60 µs at power-on is expected (see [the moment of switching on](safety.md#the-moment-of-switching-on)): write down what you see. After that, G5 must stay high. **If you can't do this test, write that down:** test 13 doesn't replace it, and this part then rests on the code alone.
15. **Record with Revvia:** open Capture on the phone, choose "Bluetooth CAN Adapter" and start. On the bus of test 13, connect the USB CAN adapter again and send one frame, which then repeats: many frames arrive. Unplug the adapter, plug it in again: the recording continues. Stop, and look at the recording.
16. **Let it run for an hour** like this. The time since the start, bytes 30 to 37 of the status, must never go back: that would be a restart. At the end, look at "Frames" and "Missing" in Revvia. The bus of test 13 is almost full, so some can be missing, but they must be counted.

## Sending over Bluetooth

On the bus of test 13, with the USB CAN adapter open in its normal mode at 250 kbit/s, and **nothing else**. Turn on notifications of the command characteristic first.

17. **Not without asking:** write `14 00 02 23 01 AA BB`. The answer is `94 06`, and the USB CAN adapter gets nothing.
18. **Send:** write `06 01`, then the same again. The answers are `86 00` and `94 00 01`, and the USB CAN adapter gets the ID `123` with `AA BB` once. The light flickers in orange for a moment.
19. **Nobody there:** close the USB CAN adapter in its program, and send the same again. The answer is `94 0E 00` after less than a second. Nothing arrives when you open it again.
20. **Disconnect and connect again.** Sending is off, as in test 17.

## Over USB

Connect the adapter to the computer with a normal, uncut data cable, on the bus of test 13. Close everything else that uses its serial port.

**Most of this runs by itself,** in about four minutes: `python3 tools/desk_test.py`, with a CANable 2 that has its serial (slcan) firmware as the USB CAN adapter, and nothing else on the bus. It needs Linux. It checks the name, that programs can't restart the adapter, a full bus, also with many commands, slow and hanging programs, slcan, odd input, and sending in both ways, also when the port closes meanwhile. After each test, it looks whether the adapter restarted. What follows is what it can't see: the light, the buttons, Bluetooth and Revvia.

21. **Open it:** in Chrome or Edge, choose "USB CAN Adapter as serial port" on Revvia's Capture page and start. In the list, it is called "Revvia CAN Bridge". The light becomes steady blue or flickers green, and doesn't go dark for a moment first, which would be a restart.
22. **Record** as in test 15, also with unplugging.
23. **One at a time:** connect a paired phone during this. Revvia on the phone says that the adapter is in use. Stop on the computer: the phone can connect.
24. **Close the tab without stopping.** After at most 5 seconds, the light goes back to the slow pulse.
25. **Another program:** record with [python-can](recording.md#over-usb), and with SavvyCAN or `slcand` if you have them. Send a frame with it: the CANable gets it. With the program set to only listen, sending does nothing.
26. **Install again with Revvia's install page.** With a phone paired and Revvia connected over USB, press "Install Adapter Firmware" on the Capture page, then "Install". It asks to disconnect first. Do that, hold the button on the side until the green light comes on, and install. The phone connects without pairing.
27. **Sleep:** on a USB port or powered hub that keeps its power, let the computer sleep for a minute while Revvia records over USB, and once with the port closed. Afterwards recording works, without plugging in again.
28. **Plug in again:** on a powered hub, unplug the hub from the computer while another program records, and plug it in again. The adapter keeps its power. Recording works again.
29. **A refused request:** while another program records on a full bus, run `sudo lsusb -v -d 303a:4001`. Recording goes on.

Only then use it with [a vehicle](../README.md#connect-it-to-a-can-bus), parked. Record first, before you send anything.
