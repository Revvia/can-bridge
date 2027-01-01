#include <unity.h>

// PlatformIO doesn't build src/ for tests.
#include "../../src/usb_driver.c"

namespace {

// In words of 4 bytes
constexpr uint32_t kMemory = 256;
constexpr uint32_t kReceiving = 52;
constexpr uint32_t kControl = 16;
// As read from the chip
constexpr uint32_t kAfterStart[] = {0x01000200, 0x01000300, 0x01000400, 0x01000500};

constexpr int kSending = 4;
constexpr uint8_t kSendingAddress = 0x84;
constexpr uint32_t kUnexplained = 1 << 15;
constexpr uint32_t kAddress = 23 << USB_DEVADDR_S;

bool open(uint8_t address, uint8_t type = TUSB_XFER_BULK, uint16_t size = 64) {
    const tusb_desc_endpoint_t endpoint = {address, {type}, size};

    return dcd_edpt_open(0, &endpoint);
}

// The endpoints of the serial port, in the order of its description
void openSerialPort() {
    TEST_ASSERT_TRUE(open(0x85, TUSB_XFER_INTERRUPT));
    TEST_ASSERT_TRUE(open(0x03));
    TEST_ASSERT_TRUE(open(kSendingAddress));
}

void interrupt(uint32_t reason) {
    USB0.gintsts.value = reason;
    _dcd_int_handler(nullptr);
}

void interruptOfSending(uint32_t flags) {
    USB0.daint = 1 << kSending;
    USB0.in_ep_reg[kSending].diepint.value = flags;
    interrupt(USB_IEPINT_M);
}

void receivePacket(int endpoint, uint32_t size) {
    constexpr uint32_t kPacket = 2;
    USB0.fifo[0][0] = 0x64636261;
    USB0.grxstsp = kPacket << USB_PKTSTS_S | size << USB_BCNT_S | endpoint << USB_CHNUM_S;
    interrupt(USB_RXFLVI_M);

    USB0.daint = 1 << (16 + endpoint);
    USB0.out_ep_reg[endpoint].doepint.value = USB_XFERCOMPL0_M;
    interrupt(USB_OEPINT_M);
}

// What the computer does when the adapter is plugged in
void plugIn() {
    interrupt(USB_USBRST_M);
    interrupt(USB_ENUMDONE_M);
    dcd_set_address(0, 23);
    openSerialPort();
}

}  // namespace

void setUp() {
    USB0 = {};
    finished = {};
    busResets = 0;
    locked = 0;

    for (int i = 0; i < 4; i++) {
        USB0.dieptxf[i] = kAfterStart[i];
    }

    // Three in ENUMSPD is full speed.
    USB0.dsts = 3 << USB_ENUMSPD_S;
    USB0.gintmsk = ~0u;
    plugIn();
}

void tearDown() {
    TEST_ASSERT_EQUAL(0, locked);
    TEST_ASSERT_FALSE(USB0.dtknqr4_fifoemptymsk.changedUnlocked);
}

void an_unexplained_flag_changes_nothing() {
    const uint32_t endpoints = USB0.daintmsk;
    uint8_t byte = 'a';

    TEST_ASSERT_EQUAL_HEX32(kAddress, USB0.dcfg & USB_DEVADDR_M);
    TEST_ASSERT_BITS_HIGH(1 << kSending | 1 << (16 + 3), endpoints);

    dcd_edpt_xfer(0, kSendingAddress, &byte, 1);
    interruptOfSending(kUnexplained | USB_D_XFERCOMPL0_M);

    TEST_ASSERT_EQUAL_HEX32(kAddress, USB0.dcfg & USB_DEVADDR_M);
    TEST_ASSERT_EQUAL_HEX32(endpoints, USB0.daintmsk);
    TEST_ASSERT_EQUAL_HEX32(0, USB0.in_ep_reg[kSending].diepint);
    // What came together with it still counts.
    TEST_ASSERT_EQUAL(1, finished.count);
    TEST_ASSERT_EQUAL_HEX8(kSendingAddress, finished.endpoint);
    TEST_ASSERT_EQUAL(1, finished.length);
}

void a_reset_by_the_computer_forgets_the_address() {
    interrupt(USB_USBRST_M);
    TEST_ASSERT_EQUAL_HEX32(0, USB0.dcfg & USB_DEVADDR_M);
    TEST_ASSERT_EQUAL_HEX32(USB_OUTEPMSK0_M | USB_INEPMSK0_M, USB0.daintmsk);

    interrupt(USB_ENUMDONE_M);
    TEST_ASSERT_EQUAL(2, busResets);
}

// Every change of the shared register is checked in tearDown().
void sends_a_packet() {
    uint8_t text[] = {'t', 'e', 's', 't'};

    dcd_edpt_xfer(0, kSendingAddress, text, sizeof(text));
    TEST_ASSERT_BITS_HIGH(1 << kSending, USB0.dtknqr4_fifoemptymsk.value);
    TEST_ASSERT_BITS_HIGH(USB_D_EPENA1_M | USB_D_CNAK1_M, USB0.in_ep_reg[kSending].diepctl);
    TEST_ASSERT_EQUAL_HEX32(1 << USB_D_PKTCNT0_S | 4, USB0.in_ep_reg[kSending].dieptsiz);

    interruptOfSending(USB_D_TXFEMP0_M);
    TEST_ASSERT_EQUAL_HEX32(0x74736574, USB0.fifo[kSending][0]);
    TEST_ASSERT_EQUAL(0, finished.count);

    // The chip counts down what it took.
    USB0.in_ep_reg[kSending].dieptsiz = 0;
    interruptOfSending(USB_D_XFERCOMPL0_M | USB_D_TXFEMP0_M);
    TEST_ASSERT_BITS_LOW(1 << kSending, USB0.dtknqr4_fifoemptymsk.value);
    TEST_ASSERT_EQUAL(1, finished.count);
    TEST_ASSERT_EQUAL(4, finished.length);
}

void receives_a_packet() {
    uint8_t data[64] = {};

    dcd_edpt_xfer(0, 0x03, data, sizeof(data));
    receivePacket(3, 6);

    TEST_ASSERT_EQUAL_STRING("abcdab", data);
    TEST_ASSERT_EQUAL(1, finished.count);
    TEST_ASSERT_EQUAL_HEX8(0x03, finished.endpoint);
    TEST_ASSERT_EQUAL(6, finished.length);
}

// The computer announced 7 bytes, such as for the settings of a serial port.
void more_than_announced_stays_out_of_memory() {
    struct {
        uint8_t data[7];
        uint8_t behind[200];
    } memory = {};
    const uint8_t untouched[200] = {};

    dcd_edpt_xfer(0, 0x00, memory.data, sizeof(memory.data));
    receivePacket(0, 64);
    TEST_ASSERT_EQUAL_MEMORY("abcdabc", memory.data, 7);
    TEST_ASSERT_EQUAL(1, finished.count);
    TEST_ASSERT_EQUAL(7, finished.length);

    receivePacket(0, 64);
    receivePacket(0, 63);
    TEST_ASSERT_EQUAL_MEMORY("abcdabc", memory.data, 7);
    TEST_ASSERT_EQUAL_MEMORY(untouched, memory.behind, sizeof(untouched));
}

void sends_from_memory_of_its_own() {
    const uint32_t buffer = USB0.in_ep_reg[kSending].diepctl >> 22 & 0x0F;
    const uint32_t place = USB0.dieptxf[buffer - 1] & 0xFFFF;
    const uint32_t size = USB0.dieptxf[buffer - 1] >> 16;

    TEST_ASSERT_EQUAL(1, buffer);
    TEST_ASSERT_GREATER_OR_EQUAL(kReceiving + kControl, place);
    TEST_ASSERT_LESS_OR_EQUAL(kMemory, place + size);
    // A whole packet fits.
    TEST_ASSERT_GREATER_OR_EQUAL(16, size);

    // The rest isn't used and stays as it was.
    TEST_ASSERT_EQUAL_HEX32_ARRAY(kAfterStart + 1, USB0.dieptxf + 1, 3);
}

void more_endpoints_get_memory_of_their_own() {
    TEST_ASSERT_TRUE(open(0x81));
    TEST_ASSERT_TRUE(open(0x82));
    TEST_ASSERT_TRUE(open(0x86));
    TEST_ASSERT_FALSE(open(0x83));

    for (int i = 0; i < 4; i++) {
        const uint32_t end = (USB0.dieptxf[i] & 0xFFFF) + (USB0.dieptxf[i] >> 16);

        TEST_ASSERT_LESS_OR_EQUAL(i < 3 ? USB0.dieptxf[i + 1] & 0xFFFF : kMemory, end);
    }
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(an_unexplained_flag_changes_nothing);
    RUN_TEST(a_reset_by_the_computer_forgets_the_address);
    RUN_TEST(sends_a_packet);
    RUN_TEST(receives_a_packet);
    RUN_TEST(more_than_announced_stays_out_of_memory);
    RUN_TEST(sends_from_memory_of_its_own);
    RUN_TEST(more_endpoints_get_memory_of_their_own);

    return UNITY_END();
}
