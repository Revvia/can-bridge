#include <unity.h>

// PlatformIO doesn't build src/ for tests.
#include "../../src/usb_memory.cpp"

namespace {

// In words of 4 bytes
constexpr uint32_t kMemory = 256;
constexpr uint32_t kReceiving = 0x34;
constexpr uint32_t kControl = 16;
// As read from the chip
constexpr uint32_t kAfterStart[] = {0x01000200, 0x01000300, 0x01000400, 0x01000500};

bool works;
int nextBuffer;

void open(uint8_t address) {
    const tusb_desc_endpoint_t endpoint = {address};

    TEST_ASSERT_EQUAL(works, __wrap_dcd_edpt_open(0, &endpoint));
}

}  // namespace

// The same as the library does, with its mistake
extern "C" bool __real_dcd_edpt_open(uint8_t, const tusb_desc_endpoint_t *endpoint) {
    const uint8_t number = endpoint->bEndpointAddress & 0x0F;

    if (!works || !(endpoint->bEndpointAddress & 0x80)) {
        return works;
    }

    const uint32_t buffer = number == 5 ? 5 : nextBuffer++;
    const uint32_t begin = kReceiving + kControl;
    const uint32_t size = (kMemory - begin) / 4;

    USB0.in_ep_reg[number].diepctl = 0x80008040 | buffer << 22;

    if (number <= 4) {
        USB0.dieptxf[number - 1] = size << 16 | (begin + (buffer - 1) * size);
    }

    return true;
}

void setUp() {
    works = true;
    nextBuffer = 1;
    USB0 = {};

    for (int i = 0; i < 4; i++) {
        USB0.dieptxf[i] = kAfterStart[i];
    }
}

void tearDown() {}

// The endpoints of the serial port, in the order of its description
void sends_from_memory_of_its_own() {
    open(0x85);
    open(0x03);
    open(0x84);

    const uint32_t buffer = USB0.in_ep_reg[4].diepctl >> 22 & 0x0F;
    const uint32_t place = USB0.dieptxf[buffer - 1] & 0xFFFF;
    const uint32_t size = USB0.dieptxf[buffer - 1] >> 16;

    TEST_ASSERT_EQUAL(1, buffer);
    TEST_ASSERT_GREATER_OR_EQUAL(kReceiving + kControl, place);
    TEST_ASSERT_LESS_OR_EQUAL(kMemory, place + size);
    // A whole packet fits.
    TEST_ASSERT_GREATER_OR_EQUAL(16, size);
}

void leaves_the_rest_alone() {
    open(0x85);
    open(0x03);
    TEST_ASSERT_EQUAL_HEX32_ARRAY(kAfterStart, USB0.dieptxf, 4);

    // Only receiving, or not opened, although the register has a buffer
    USB0.in_ep_reg[4].diepctl = 1 << 22;
    open(0x04);
    TEST_ASSERT_EQUAL_HEX32_ARRAY(kAfterStart, USB0.dieptxf, 4);

    works = false;
    open(0x84);
    TEST_ASSERT_EQUAL_HEX32_ARRAY(kAfterStart, USB0.dieptxf, 4);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(sends_from_memory_of_its_own);
    RUN_TEST(leaves_the_rest_alone);

    return UNITY_END();
}
