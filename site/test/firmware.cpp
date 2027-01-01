// The real firmware on a computer, with an imitated CAN bus, behind a serial port that
// programs can open. It prints the name of the port. For the examples of the website,
// and for everyone who writes a program without having the adapter.
//
// The frames 100 to 10F arrive all the time, and a device answers 123 with two frames 456.

#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <termios.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <mutex>
#include <thread>

#include "../../test/test_main/device.h"

int main() {
    const int port = posix_openpt(O_RDWR | O_NOCTTY | O_NONBLOCK);

    if (port < 0 || grantpt(port) != 0 || unlockpt(port) != 0) {
        perror("No serial port");
        return 1;
    }

    // Without this, the system would answer with what a program wrote.
    termios settings;
    tcgetattr(port, &settings);
    cfmakeraw(&settings);
    tcsetattr(port, TCSANOW, &settings);

    puts(ptsname(port));
    fflush(stdout);
    // Until a program opened it once, the port seems to be open.
    close(open(ptsname(port), O_RDWR | O_NOCTTY));

    hardware.traffic = true;
    startDevice();
    const auto start = std::chrono::steady_clock::now();
    const uint64_t startUs = hardware.nowUs;

    while (true) {
        pollfd state = {port, POLLIN, 0};
        poll(&state, 1, 0);
        computer.isOpen = !(state.revents & POLLHUP);

        char data[4096];
        ssize_t size = read(port, data, sizeof(data));

        if (size > 0) {
            computer.input.insert(computer.input.end(), data, data + size);
        }

        loop();

        size = write(port, computer.output.data(), computer.output.size());
        computer.output.erase(0, std::max<ssize_t>(size, 0));

        // The adapter would lose frames too when nobody reads.
        computer.unread = std::min(computer.output.size(), UsbSerial::kSize);
        std::this_thread::sleep_until(
            start + std::chrono::microseconds(hardware.nowUs - startUs));
    }
}
