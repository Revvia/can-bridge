#pragma once

#include <cstddef>
#include <cstdint>

// The serial port on USB-C. The chip has two parts for that, and this uses the one whose
// name and IDs can be chosen (USB-OTG). The other one, which is also there for installing,
// is always called "USB JTAG/serial debug unit".
//
// The library has room for only 64 bytes and waits for the computer when that is full. So
// this has its own memory, and a task that passes it on. Nothing in here waits.
//
// When nobody reads what the computer sends, USB itself makes the computer wait, and nothing
// is lost.
class UsbSerial {
public:
    // More than the longest line and the answers that must fit next to it
    static constexpr size_t kSize = 4096;

    void begin();

    // Whether a program has the port open. It has to turn on DTR, as they all do.
    bool connected() const;
    // The next byte, or -1
    int read();
    // How many bytes can be written now
    size_t room() const;
    // Only for loop(). Nothing happens while no program is connected, or with size 0.
    void write(const char *data, size_t size);

    // One round of the task
    void passOn();
};
