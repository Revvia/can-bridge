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
13. **Silence with one USB CAN adapter:** use a bus on the desk with 60 ohms at 250 kbit/s and send from the USB CAN adapter. Two things must happen:
    - **This adapter's light shows some green or red** while the other one sends. If it doesn't, this adapter hears nothing, and the test says nothing about silence. Check the power and the wires, also whether H and L are swapped.
    - **The USB CAN adapter reports that nobody acknowledged.** If sending succeeds, this adapter isn't silent: don't connect it to a vehicle.
14. **Silence with a second CAN device or an oscilloscope,** if you have one: set this adapter to 500 kbit/s (`02 F4 01`) on the 250 kbit/s bus. The error counters of the other devices stay the same, and G5 stays high. Also look at G5 at power-on and reset. A single low pulse of about 60 µs at power-on is expected (see "The moment of switching on" in the README): write down what you see. After that, G5 must stay high.

Only then follow [the cable](../README.md#the-cable) and [recording](../README.md#recording) in the README, with the vehicle parked.
