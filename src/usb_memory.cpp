// Corrects a mistake of the USB library (TinyUSB 0.16, as part of the Arduino core).
//
// The USB part of the chip has 1024 bytes of memory for packets, and the library divides
// them. For each endpoint that sends, it picks one of the buffers for sending, but then it
// sets the place and size of another: of the one with the number of the endpoint. The serial
// port sends on endpoint 4 with buffer 1, which so kept the place from after a start, outside
// the memory. That wraps around to where received packets arrive. When much went both ways,
// they overwrote each other, and nothing was sent anymore until a restart.
//
// The linker puts this in front of the library's function, see platformio.ini.

#include <device/dcd.h>
#include <soc/usb_struct.h>

extern "C" {

bool __real_dcd_edpt_open(uint8_t port, const tusb_desc_endpoint_t *endpoint);

bool __wrap_dcd_edpt_open(uint8_t port, const tusb_desc_endpoint_t *endpoint) {
    constexpr uint8_t kSends = 0x80;
    // Registers for the buffers 1 to 4. The chip has no register for a fifth one.
    constexpr uint8_t kBuffers = 4;

    const bool opened = __real_dcd_edpt_open(port, endpoint);
    const uint8_t address = endpoint->bEndpointAddress;
    const uint8_t number = address & 0x0F;

    if (!opened || !(address & kSends) || number < 1 || number > kBuffers) {
        return opened;
    }

    const uint8_t buffer = USB0.in_ep_reg[number].diepctl >> 22 & 0x0F;

    if (buffer >= 1 && buffer <= kBuffers) {
        USB0.dieptxf[buffer - 1] = USB0.dieptxf[number - 1];
    }

    return opened;
}

}
