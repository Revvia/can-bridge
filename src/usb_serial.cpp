#include "usb_serial.h"

#include <USB.h>
#include <USBCDC.h>
#include <freertos/FreeRTOS.h>
#include <freertos/stream_buffer.h>
#include <freertos/task.h>
#include <tusb.h>
#include <device/usbd_pvt.h>

#include <algorithm>
#include <atomic>

extern "C" bool __real_cdcd_xfer_cb(uint8_t port, uint8_t endpoint, xfer_result_t result,
                                    uint32_t size);

namespace {

// Espressif's vendor ID, with the product ID of any serial port that is made with TinyUSB.
// Revvia has the same ones in src/services/usb-bridge.ts.
constexpr uint16_t kVendor = 0x303A;
constexpr uint16_t kProduct = 0x4001;
constexpr size_t kPacket = 64;
// When the computer takes nothing, look again after this.
constexpr TickType_t kPatience = pdMS_TO_TICKS(5);

// More than the longest line
constexpr size_t kInput = 1024;
StreamBufferHandle_t waiting = nullptr;
StreamBufferHandle_t input = nullptr;
// The library still has some for which there was no room.
std::atomic<bool> inputIsLeft{false};
TaskHandle_t task = nullptr;

// Its constructor needs the one of USB, so it must not run before that.
USBCDC &device() {
    static USBCDC cdc;

    return cdc;
}

// Only in the library's own task. As long as it has something left, it takes nothing more from
// the computer.
void takeInput(void *) {
    uint8_t packet[kPacket];

    while (tud_cdc_available() > 0) {
        if (xStreamBufferSpacesAvailable(input) < sizeof(packet)) {
            inputIsLeft = true;
            return;
        }

        xStreamBufferSend(input, packet, tud_cdc_read(packet, sizeof(packet)), 0);
    }
}

void run(void *self) {
    for (;;) {
        static_cast<UsbSerial *>(self)->passOn();
    }
}

}  // namespace

// In front of the one of the Arduino core, see platformio.ini. That one stops the library's
// task while there is no room, also for what goes to the computer, and after 10 ms it throws
// bytes away. Two frames could become another one then.
extern "C" void __wrap_tud_cdc_rx_cb(uint8_t) { takeInput(nullptr); }

// Also in front of the one of the Arduino core, which makes an event of every packet. Nobody
// needs these, and they take too long for a full bus.
extern "C" void __wrap_tud_cdc_tx_complete_cb(uint8_t) {}

// In front of the library's own. Only after it there is room again for the next packet.
extern "C" bool __wrap_cdcd_xfer_cb(uint8_t port, uint8_t endpoint, xfer_result_t result,
                                    uint32_t size) {
    constexpr uint8_t kSends = 0x80;
    const bool done = __real_cdcd_xfer_cb(port, endpoint, result, size);

    if (endpoint & kSends) {
        xTaskNotifyGive(task);
    }

    return done;
}

// Runs before anything else needs memory, so nothing here can fail for lack of it.
void UsbSerial::begin() {
    waiting = xStreamBufferCreate(kSize, 1);
    input = xStreamBufferCreate(kInput, 1);
    // More important than loop(), less than CAN. On the core of loop(), the only one that
    // writes: the memory allows one writer, and waking this from another core isn't safe.
    xTaskCreatePinnedToCore(run, "usb", 3072, this, 5, &task, 1);

    // Otherwise a program could restart the adapter by opening the port, also on a vehicle.
    device().enableReboot(false);
    device().begin();

    USB.VID(kVendor);
    USB.PID(kProduct);
    USB.manufacturerName("Revvia");
    USB.productName("Revvia CAN Bridge");
    // Only a serial port. As a device with several parts, Windows would show the name of
    // the part, which the library chooses.
    USB.usbClass(TUSB_CLASS_CDC);
    USB.usbSubClass(CDC_COMM_SUBCLASS_ABSTRACT_CONTROL_MODEL);
    USB.usbProtocol(0);
    USB.begin();
}

bool UsbSerial::connected() const { return tud_cdc_connected(); }

int UsbSerial::read() {
    if (inputIsLeft && xStreamBufferSpacesAvailable(input) >= kPacket) {
        inputIsLeft = false;
        usbd_defer_func(takeInput, nullptr, false);
    }

    uint8_t byte;

    return xStreamBufferReceive(input, &byte, 1, 0) == 1 ? byte : -1;
}

size_t UsbSerial::room() const { return xStreamBufferSpacesAvailable(waiting); }

void UsbSerial::write(const char *data, size_t size) {
    // FreeRTOS restarts the chip when it is asked to send nothing.
    if (size > 0 && connected()) {
        xStreamBufferSend(waiting, data, size, 0);
    }
}

void UsbSerial::passOn() {
    uint8_t packet[kPacket];
    const size_t size =
        xStreamBufferReceive(waiting, packet, sizeof(packet), portMAX_DELAY);
    size_t sent = 0;

    // What is left when the program is gone is thrown away. The last packets can still
    // be in the library, and reach the next program.
    while (sent < size && connected()) {
        // The library would wait forever for more room than this.
        const size_t room = std::max(device().availableForWrite(), 0);
        const size_t written = device().write(packet + sent, std::min(room, size - sent));
        sent += written;

        if (written == 0) {
            ulTaskNotifyTake(pdTRUE, kPatience);
        }
    }
}
