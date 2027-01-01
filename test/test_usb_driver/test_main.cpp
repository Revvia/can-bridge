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
    USB0.fifo[0] = {0x64636261, 0};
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
    onLock = nullptr;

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

// It wakes up with the address and endpoints from before.
void sleeping_is_not_unplugging() {
    dcd_init(0);
    TEST_ASSERT_BITS_HIGH(USB_USBSUSPMSK_M | USB_WKUPINTMSK_M, USB0.gintmsk);

    const uint8_t fifos = _allocated_fifos;
    interrupt(USB_USBSUSP_M);
    TEST_ASSERT_EQUAL(DCD_EVENT_SUSPEND, lastSignal);
    TEST_ASSERT_EQUAL(fifos, _allocated_fifos);

    interrupt(USB_WKUPINT_M);
    TEST_ASSERT_EQUAL(DCD_EVENT_RESUME, lastSignal);
    TEST_ASSERT_EQUAL_HEX32(kAddress, USB0.dcfg & USB_DEVADDR_M);
}

void what_comes_during_an_interrupt_waits_for_the_next() {
    constexpr uint32_t kLater = USB_USBRST_M | USB_ENUMDONE_M | USB_USBSUSP_M | USB_WKUPINT_M;

    onLock = [] { USB0.gintsts.value |= kLater; };
    interruptOfSending(USB_D_XFERCOMPL0_M);
    TEST_ASSERT_BITS_HIGH(kLater, USB0.gintsts.value);
}

// Otherwise it would interrupt again and again.
void every_interrupt_that_is_on_gets_cleared() {
    // These follow other registers.
    constexpr uint32_t kReadOnly = USB_RXFLVI_M | USB_IEPINT_M | USB_OEPINT_M | USB_OTGINT_M;

    dcd_init(0);

    for (uint32_t bit = 1; bit != 0; bit <<= 1) {
        if (USB0.gintmsk & bit & ~kReadOnly) {
            interrupt(bit);
            TEST_ASSERT_EQUAL_HEX32(0, USB0.gintsts.value);
        }
    }
}

// Every change of the shared register is checked in tearDown().
void sends_a_packet() {
    uint8_t text[] = {'t', 'e', 's', 't'};

    dcd_edpt_xfer(0, kSendingAddress, text, sizeof(text));
    TEST_ASSERT_BITS_HIGH(1 << kSending, USB0.dtknqr4_fifoemptymsk.value);
    TEST_ASSERT_BITS_HIGH(USB_D_EPENA1_M | USB_D_CNAK1_M, USB0.in_ep_reg[kSending].diepctl);
    TEST_ASSERT_EQUAL_HEX32(1 << USB_D_PKTCNT0_S | 4, USB0.in_ep_reg[kSending].dieptsiz);

    interruptOfSending(USB_D_TXFEMP0_M);
    TEST_ASSERT_EQUAL_HEX32(0x74736574, USB0.fifo[kSending].word);
    TEST_ASSERT_EQUAL(0, finished.count);

    // The chip counts down what it took.
    USB0.in_ep_reg[kSending].dieptsiz = 0;
    interruptOfSending(USB_D_XFERCOMPL0_M | USB_D_TXFEMP0_M);
    TEST_ASSERT_BITS_LOW(1 << kSending, USB0.dtknqr4_fifoemptymsk.value);
    TEST_ASSERT_EQUAL(1, finished.count);
    TEST_ASSERT_EQUAL(4, finished.length);
}

// An interrupt on the other core must see all of the transfer before, or all of the new one.
void a_transfer_changes_only_under_the_lock() {
    static uint32_t size;
    static uint16_t length;
    uint8_t data[2];

    onLock = [] {
        size = USB0.in_ep_reg[kSending].dieptsiz;
        length = xfer_status[kSending][TUSB_DIR_IN].total_len;
    };
    dcd_edpt_xfer(0, kSendingAddress, data, 1);
    dcd_edpt_xfer(0, kSendingAddress, data, 2);
    TEST_ASSERT_EQUAL_HEX32(1 << USB_D_PKTCNT0_S | 1, size);
    TEST_ASSERT_EQUAL(1, length);
    TEST_ASSERT_EQUAL_HEX32(1 << USB_D_PKTCNT0_S | 2, USB0.in_ep_reg[kSending].dieptsiz);

    // The interrupt changes nothing before it has the lock either.
    static uint32_t flags;
    onLock = [] { flags = USB0.in_ep_reg[kSending].diepint; };
    interruptOfSending(USB_D_XFERCOMPL0_M);
    TEST_ASSERT_EQUAL_HEX32(USB_D_XFERCOMPL0_M, flags);

    onLock = [] {
        flags = USB0.fifo[0].used;
        onLock = nullptr;
    };
    receivePacket(3, 6);
    TEST_ASSERT_EQUAL(0, flags);
}

void a_closed_endpoint_takes_no_transfer() {
    static uint16_t size;
    uint8_t byte = 'a';

    // Starting a transfer divides by this, so it only changes under the lock.
    onLock = [] { size = xfer_status[kSending][TUSB_DIR_IN].max_size; };
    dcd_edpt_close_all(0);
    TEST_ASSERT_EQUAL(64, size);
    TEST_ASSERT_FALSE(dcd_edpt_xfer(0, kSendingAddress, &byte, 1));
    TEST_ASSERT_EQUAL_HEX32(0, USB0.in_ep_reg[kSending].dieptsiz);
}

void a_new_address_replaces_the_old_one() {
    dcd_set_address(0, 8);
    TEST_ASSERT_EQUAL_HEX32(8 << USB_DEVADDR_S, USB0.dcfg & USB_DEVADDR_M);
}

void refusing_a_request_throws_away_nothing_else() {
    constexpr uint32_t kAll = 0x10;

    TEST_ASSERT_EQUAL(kAll, USB0.grstctl.flushed);
    dcd_edpt_stall(0, 0x80);
    TEST_ASSERT_EQUAL(0, USB0.grstctl.flushed);

    dcd_edpt_stall(0, kSendingAddress);
    TEST_ASSERT_EQUAL(1, USB0.grstctl.flushed);
}

// The chip never gives the signs that it waits for here. It goes on all the same.
void waits_for_the_chip_only_for_a_while() {
    uint8_t data[64];

    dcd_edpt_xfer(0, kSendingAddress, data, 1);
    dcd_edpt_xfer(0, 0x03, data, 64);
    dcd_edpt_stall(0, kSendingAddress);
    dcd_edpt_stall(0, 0x03);

    TEST_ASSERT_BITS_HIGH(USB_D_STALL1_M, USB0.in_ep_reg[kSending].diepctl);
    TEST_ASSERT_BITS_HIGH(USB_STALL0_M, USB0.out_ep_reg[3].doepctl);

    // When it gives them, nothing waits.
    USB0.in_ep_reg[kSending].diepint.value = USB_D_INEPNAKEFF0_M | USB_D_EPDISBLD0_M;
    flagReads = 0;
    dcd_edpt_stall(0, kSendingAddress);
    TEST_ASSERT_LESS_THAN(10, flagReads);
}

void receives_a_packet() {
    uint8_t data[64] = {};

    dcd_edpt_xfer(0, 0x03, data, sizeof(data));
    receivePacket(3, 6);

    TEST_ASSERT_EQUAL_STRING("abcdab", data);
    TEST_ASSERT_EQUAL(1, finished.count);
    TEST_ASSERT_EQUAL_HEX8(0x03, finished.endpoint);
    TEST_ASSERT_EQUAL(6, finished.length);
    TEST_ASSERT_EQUAL(2, USB0.fifo[0].used);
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
    // All of it is taken off, otherwise the next packet would begin with the rest.
    TEST_ASSERT_EQUAL(16, USB0.fifo[0].used);

    receivePacket(0, 64);
    TEST_ASSERT_EQUAL(16, USB0.fifo[0].used);
    receivePacket(0, 61);
    TEST_ASSERT_EQUAL(16, USB0.fifo[0].used);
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
    RUN_TEST(sleeping_is_not_unplugging);
    RUN_TEST(what_comes_during_an_interrupt_waits_for_the_next);
    RUN_TEST(every_interrupt_that_is_on_gets_cleared);
    RUN_TEST(sends_a_packet);
    RUN_TEST(a_transfer_changes_only_under_the_lock);
    RUN_TEST(a_closed_endpoint_takes_no_transfer);
    RUN_TEST(a_new_address_replaces_the_old_one);
    RUN_TEST(refusing_a_request_throws_away_nothing_else);
    RUN_TEST(waits_for_the_chip_only_for_a_while);
    RUN_TEST(receives_a_packet);
    RUN_TEST(more_than_announced_stays_out_of_memory);
    RUN_TEST(sends_from_memory_of_its_own);
    RUN_TEST(more_endpoints_get_memory_of_their_own);

    return UNITY_END();
}
