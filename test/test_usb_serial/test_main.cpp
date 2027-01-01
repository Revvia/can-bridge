#include <unity.h>

#include <string>

// PlatformIO doesn't build src/ for tests.
#include "fake/USB.h"
#include "../../src/usb_serial.cpp"

namespace {

UsbSerial port;

std::string numbers(size_t count) {
    std::string text;

    while (text.size() < count) {
        text += std::to_string(text.size()) + ",";
    }

    return text.substr(0, count);
}

void send(const std::string &text) { port.write(text.data(), text.size()); }

// Until the task has nothing more to do
void work() {
    try {
        for (;;) {
            port.passOn();
        }
    } catch (const Idle &) {
    }

    while (fakeUsb.isOpen && fakeUsb.isReading && !fakeUsb.held.empty()) {
        fakeUsb.take();
    }
}

}  // namespace

void setUp() {
    fakeUsb = FakeUsb();
    port.begin();
    fakeUsb.isOpen = true;
}

void tearDown() {}

void has_its_own_name() {
    TEST_ASSERT_EQUAL_STRING("Revvia CAN Bridge", USB.name.c_str());
    TEST_ASSERT_EQUAL_HEX16(0x303A, USB.vendor);
    TEST_ASSERT_EQUAL_HEX16(0x4001, USB.product);
    TEST_ASSERT_EQUAL(TUSB_CLASS_CDC, USB.deviceClass);
    TEST_ASSERT_TRUE(fakeUsb.startedAfterPort);
}

// A restart on a vehicle can disturb its bus.
void no_program_can_restart_it() { TEST_ASSERT_FALSE(fakeUsb.mayRestart); }

void sends_everything_in_order() {
    // As much as fits, in parts of other sizes than a packet, on both sides
    fakeUsb.portion = 10;
    const std::string text = numbers(UsbSerial::kSize);

    for (size_t at = 0; at < text.size(); at += 97) {
        send(text.substr(at, 97));
    }

    TEST_ASSERT_EQUAL(0, port.room());
    work();
    TEST_ASSERT_TRUE(fakeUsb.received == text);
    // It goes on as soon as there is room. Waiting for its turn would be far too slow.
    TEST_ASSERT_GREATER_THAN(0, fakeUsb.waits);
    TEST_ASSERT_EQUAL(0, fakeUsb.waited);
    TEST_ASSERT_EQUAL(UsbSerial::kSize, port.room());
}

void only_a_sent_packet_makes_room() {
    __wrap_cdcd_xfer_cb(0, 0x03, XFER_RESULT_SUCCESS, 64);
    TEST_ASSERT_EQUAL(0, fakeUsb.notified);
    __wrap_cdcd_xfer_cb(0, 0x84, XFER_RESULT_SUCCESS, 64);
    TEST_ASSERT_EQUAL(1, fakeUsb.notified);

    // Before there is room, waking up would be for nothing.
    fakeUsb.held = numbers(64);
    fakeUsb.take();
    TEST_ASSERT_EQUAL(0, fakeUsb.heldWhenNotified);
}

// An answer for another CAN program can be empty before its end.
void writes_nothing() {
    send("");
    send("\r");
    work();
    TEST_ASSERT_EQUAL_STRING("\r", fakeUsb.received.c_str());
}

void waits_for_a_slow_computer() {
    fakeUsb.isReading = false;
    send(numbers(1000));
    // It never asks the library for more than there is room, see the imitated one. After a
    // while, the program closes the port.
    work();
    TEST_ASSERT_GREATER_THAN(100, fakeUsb.waits);
    // It sleeps meanwhile.
    TEST_ASSERT_GREATER_THAN(100, fakeUsb.waited);
}

void forgets_what_a_closed_program_did_not_take() {
    fakeUsb.isReading = false;
    send(numbers(1000));
    work();
    TEST_ASSERT_FALSE(fakeUsb.isOpen);
    TEST_ASSERT_EQUAL(UsbSerial::kSize, port.room());
    // Nobody is there.
    send("old");
    TEST_ASSERT_EQUAL(UsbSerial::kSize, port.room());

    // Only what the library has already can't be taken back.
    TEST_ASSERT_EQUAL(64, fakeUsb.held.size());
    fakeUsb.held.clear();
    fakeUsb.isReading = true;
    fakeUsb.isOpen = true;
    send("new");
    work();
    TEST_ASSERT_EQUAL_STRING("new", fakeUsb.received.c_str());
}

void reads() {
    TEST_ASSERT_EQUAL(-1, port.read());
    fakeUsb.input = "a\xff";
    libraryWorks();
    TEST_ASSERT_EQUAL('a', port.read());
    TEST_ASSERT_EQUAL(0xff, port.read());
    TEST_ASSERT_EQUAL(-1, port.read());
}

// A program that sends more than can be used at once has to wait, and nothing is lost.
void makes_a_fast_computer_wait() {
    const std::string text = numbers(10000);
    fakeUsb.input = text;

    for (int i = 0; i < 10; i++) {
        libraryWorks();
    }

    // The longest command is a write, with less than 300 characters.
    TEST_ASSERT_LESS_THAN(text.size() - 300, fakeUsb.input.size());
    TEST_ASSERT_GREATER_THAN(8000, fakeUsb.input.size());
    std::string got;

    // In parts of another size than a packet
    for (int i = 0; i < 1000 && got.size() < text.size(); i++) {
        for (int j = 0; j < 97; j++) {
            const int byte = port.read();

            if (byte >= 0) {
                got += static_cast<char>(byte);
            }
        }

        libraryWorks();
    }

    TEST_ASSERT_TRUE(got == text);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(has_its_own_name);
    RUN_TEST(no_program_can_restart_it);
    RUN_TEST(sends_everything_in_order);
    RUN_TEST(only_a_sent_packet_makes_room);
    RUN_TEST(writes_nothing);
    RUN_TEST(waits_for_a_slow_computer);
    RUN_TEST(forgets_what_a_closed_program_did_not_take);
    RUN_TEST(reads);
    RUN_TEST(makes_a_fast_computer_wait);
    return UNITY_END();
}
