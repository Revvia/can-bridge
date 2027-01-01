#pragma once

// The parts of TinyUSB that src/usb_driver.c uses

#include <cstdint>

#define BIT(n) (1u << (n))

#define TU_ASSERT(condition) \
    if (!(condition)) return false
#define TU_BREAKPOINT() ((void)0)

enum { TUSB_DIR_OUT, TUSB_DIR_IN, TUSB_DIR_IN_MASK = 0x80 };
enum { TUSB_XFER_ISOCHRONOUS = 1, TUSB_XFER_BULK = 2, TUSB_XFER_INTERRUPT = 3 };
enum { TUSB_REQ_RCPT_DEVICE, TUSB_REQ_TYPE_STANDARD = 0, TUSB_REQ_SET_CONFIGURATION = 9 };
enum { TUSB_SPEED_FULL };
enum { XFER_RESULT_SUCCESS };
enum {
    DCD_EVENT_BUS_RESET = 1,
    DCD_EVENT_UNPLUGGED,
    DCD_EVENT_SOF,
    DCD_EVENT_SUSPEND,
    DCD_EVENT_RESUME,
};

struct tusb_desc_endpoint_t {
    uint8_t bEndpointAddress;
    struct {
        uint8_t xfer;
    } bmAttributes;
    uint16_t wMaxPacketSize;
};

struct tusb_control_request_t {
    struct {
        uint8_t recipient, type, direction;
    } bmRequestType_bit;
    uint8_t bRequest;
    uint16_t wValue, wIndex, wLength;
};

inline uint8_t tu_edpt_number(uint8_t address) { return address & 0x0F; }
inline uint8_t tu_edpt_dir(uint8_t address) { return address >> 7; }
inline uint8_t tu_edpt_addr(uint8_t number, uint8_t dir) { return number | dir << 7; }
inline uint16_t tu_edpt_packet_size(const tusb_desc_endpoint_t *e) { return e->wMaxPacketSize; }

// What the driver told the library
struct Transfer {
    int count;
    uint8_t endpoint;
    uint32_t length;
};

inline Transfer finished;
inline int busResets;

inline int lastSignal;

inline void dcd_event_bus_signal(uint8_t, int signal, bool) { lastSignal = signal; }
inline void dcd_event_bus_reset(uint8_t, int, bool) { busResets++; }
inline void dcd_event_setup_received(uint8_t, const uint8_t *, bool) {}
inline void dcd_event_xfer_complete(uint8_t, uint8_t endpoint, uint32_t length, int, bool) {
    finished = {finished.count + 1, endpoint, length};
}

void dcd_connect(uint8_t port);
bool dcd_edpt_xfer(uint8_t port, uint8_t endpoint, uint8_t *data, uint16_t length);
