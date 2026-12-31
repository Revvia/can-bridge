# Tests at the desk, before the first vehicle

Do these in order after [building](../README.md#installing). None of them has been done yet. Stop when a result is different.

1. **[Install](../README.md#installing)** with only USB-C connected, with the whole cable and not the cut one. It says `Hash of data verified`.
2. **Unplug, put the AtomS3-Lite on the CAN base, connect USB-C again.** Leave the CAN terminal empty. The light pulses slowly in blue. Long red with short gaps means that the CAN hardware didn't start.
3. **Connect without pressing the button and read the status.** If a phone was paired before, for example in "First start", first hold the button for 10 seconds until the light is white, and remove "BLE Adapter" in the phone's Bluetooth settings. Then connect. Pairing is refused, and the phone is disconnected after some seconds.
4. **Pair:** hold the large button on top for 3 seconds until the light is cyan, then release it. Connect to "BLE Adapter", read the status and accept. The light is green for 2 seconds, then steady blue.
5. **Read the status.** It starts with `01-10-01-00-FA-00`. `14` as the second byte is also fine. With `00` or `04`, don't connect the adapter to a vehicle.
6. **Watch USB** (`pio device monitor`) while connecting. It says `# Bluetooth connection 0` or `1`. With 2 or more, stop: the library has no room for that.
7. **Ask for the version:** turn on notifications of the command characteristic and write `01`. The answer is `81 00 01 00 00 01 C3 00 10 20 03 00 00 00`. The first of the last four bytes has the features: with `04` added, this firmware could send, so stop. A later version can have other numbers, see [the protocol](protocol.md#features).
8. **Reconnect,** then restart the adapter and reconnect again. The light is steady blue both times, without the button. If it isn't, read the status once more: some phones only encrypt the connection then.
9. **Connect and cancel quickly,** about 50 times, also while walking out of range. The slow blue pulse always comes back, and the phone can connect again.
10. **Pair the same phone again:** remove the adapter on the phone, then hold the button for 3 seconds. Green for 2 seconds, and no restart.
11. **Forget all phones:** hold the button for 10 seconds, once while connected and once while a phone is trying to connect. The light is white for 4 seconds, and the old phone is refused. Three short red blinks mean that it failed: do it again. Then remove the adapter on the phone and pair again.
12. **Set the filter example:** turn on notifications of the command characteristic again, because forgetting the phone also deleted that. Then write `08 01`, `09 00 00 00 00 00 63 00 00 00`, `09 00 65 00 00 00 E7 03 00 00` and `0A 02`. The answers are `88 00`, `89 00`, `89 00` and `8A 00`. The second byte of the status becomes `70` or `74`. The filter is gone after a restart.
13. **Silence with one USB CAN adapter:** use a bus on the desk with 60 ohms at 250 kbit/s, and nothing else on it. Send **one single** frame from the USB CAN adapter, with its automatic repeating on. Read "received frames" in this adapter's status (bytes 10 to 13, lowest first) twice, some seconds apart:
    - **It keeps growing:** nobody acknowledged, so the sender repeats the frame. This is the good result. Some bus errors are normal.
    - **It grew by exactly 1:** this adapter probably acknowledged. Don't connect it to a vehicle. First check whether the USB CAN adapter really repeats.
    - **It stays the same:** this adapter hears nothing, and the test says nothing about silence. Check the power and the wires, also whether H and L are swapped.

    Don't go by what the program for the USB CAN adapter says. Many show a frame as sent although nobody acknowledged it.
14. **Silence at a wrong bit rate:** this needs a second CAN device and one that shows its error counters, or an oscilloscope. Set this adapter to 500 kbit/s (`02 F4 01`) on the 250 kbit/s bus. The error counters of the other devices stay the same, and G5 stays high. With an oscilloscope, also look at G5 at power-on and reset. A single low pulse of about 60 µs at power-on is expected (see "The moment of switching on" in the README): write down what you see. After that, G5 must stay high. **If you can't do this test, write that down:** test 13 doesn't replace it, and this part then rests on the code alone.
15. **Record with Revvia:** open Capture on the phone, choose "Bluetooth CAN Adapter" and start. With the bus of test 13, where one frame repeats, many frames arrive. Unplug the adapter, plug it in again: the recording continues. Stop, and look at the recording.
16. **Let it run for an hour** like this, with USB connected and `pio device monitor` open. The time in the status (bytes 30 to 37) never starts again at 0, which would be a restart. Compare the received and the lost frames. The bus of test 13 is almost full, so some loss is possible, but it must be counted.

Only then follow [the cable](../README.md#the-cable) and [recording](../README.md#recording) in the README, with the vehicle parked.
