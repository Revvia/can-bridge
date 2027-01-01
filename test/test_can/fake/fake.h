#pragma once

// Just enough of ESP-IDF to run src/can_bus.cpp on a computer, together with a
// bus at one bit rate and with frames from others. The other headers in this
// folder have the names that the firmware includes.

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <vector>

struct twai_message_t {
    bool extd;
    bool rtr;
    bool ss;
    uint32_t identifier;
    uint8_t data_length_code;
    uint8_t data[8];
    // At the end, because the tests name the values before it only by their order
    bool dlc_non_comp = false;
};

struct FakeHardware {
    uint64_t nowUs = 1000000;
    // What the transceiver's input is connected to: the controller, or something
    // else with this level. After power-on it isn't an output and low.
    bool controllerDrivesBus = false;
    int pinLevel = 0;
    int pinSignal = -1;
    bool pinInverted = false;
    bool pinIsOutput = false;
    // Whether it was an output that wasn't high, other than by the controller
    bool pulledLow = false;

    // Only an ordinary output that isn't inverted has the level that was set.
    bool pinIsHigh() const;
    void pinChanged() {
        pulledLow = pulledLow ||
                    (pinIsOutput && !controllerDrivesBus && !pinIsHigh());
    }
    // The installed driver
    bool installed = false;
    int installs = 0;
    int outputPin = -1;
    int mode = -1;
    int kbit = 0;
    uint32_t errors = 0;
    uint32_t missed = 0;
    uint32_t overrun = 0;
    bool busOff = false;
    bool ignoresListenOnly = false;
    bool ignoresErrorCount = false;
    bool startFails = false;
    uint32_t transmitQueue = 0;
    // The driver's start leaves the reset mode, in which nothing is heard. The
    // error counters and the mode can only be changed in it.
    bool inReset = true;
    // The bus. Every frame takes a millisecond. At another bit rate there are
    // errors instead.
    int busKbit = 250;
    bool traffic = true;
    uint32_t nextId = 0x100;
    // Already in the driver's queue. They come first.
    std::deque<twai_message_t> waiting;
    std::vector<twai_message_t> sent;
    // The driver refuses so many of the next frames.
    int refusesNext = 0;
    bool started = false;
    // Whether another device confirms what this one sends
    bool confirms = true;
    // In the driver, because nobody confirmed them, or because sending takes time
    uint32_t unconfirmed = 0;
    // How long each frame takes. With 0, it is sent at once.
    uint64_t sendUs = 0;
    uint64_t sendingSinceUs = 0;
    std::deque<twai_message_t> toSend;

    void sendOne(const twai_message_t &message) {
        sent.push_back(message);

        if (onSent != nullptr) {
            onSent(message);
        }
    }
    // What was sent until now
    void sendInTime() {
        while (!toSend.empty() && confirms && !busOff && nowUs >= sendingSinceUs + sendUs) {
            sendingSinceUs += sendUs;
            unconfirmed -= 1;
            sendOne(toSend.front());
            toSend.pop_front();
        }
    }
    // What another device on the bus does with a frame that was sent
    void (*onSent)(const twai_message_t &) = nullptr;
};

inline FakeHardware hardware;

using esp_err_t = int;
constexpr esp_err_t ESP_OK = 0;
constexpr esp_err_t ESP_FAIL = -1;
#define ESP_ERROR_CHECK(x) \
    if ((x) != ESP_OK) abort()

inline int64_t esp_timer_get_time() {
    return static_cast<int64_t>(hardware.nowUs);
}
inline void esp_task_wdt_add(void *) {}
inline void esp_task_wdt_reset() {}

enum gpio_num_t { GPIO_NUM_5 = 5, GPIO_NUM_6 = 6, GPIO_NUM_8 = 8 };
enum { GPIO_MODE_OUTPUT, GPIO_PULLUP_ENABLE, SIG_GPIO_OUT_IDX };
struct gpio_config_t {
    uint64_t pin_bit_mask;
    int mode;
    int pull_up_en;
};
inline bool FakeHardware::pinIsHigh() const {
    return pinSignal == SIG_GPIO_OUT_IDX && !pinInverted && pinLevel == 1;
}
inline void gpio_set_level(gpio_num_t pin, int level) {
    if (pin == GPIO_NUM_5) {
        hardware.pinLevel = level;
        hardware.pinChanged();
    }
}
inline void gpio_config(gpio_config_t *config) {
    if (config->pin_bit_mask == 1ULL << GPIO_NUM_5) {
        hardware.pinIsOutput = config->mode == GPIO_MODE_OUTPUT;
        hardware.pinChanged();
    }
}
inline void esp_rom_gpio_connect_out_signal(gpio_num_t pin, int signal,
                                            bool inverted, bool inverted2) {
    if (pin == GPIO_NUM_5) {
        hardware.controllerDrivesBus = false;
        hardware.pinSignal = signal;
        hardware.pinInverted = inverted || inverted2;
        hardware.pinChanged();
    }
}

using TickType_t = uint32_t;
#define pdMS_TO_TICKS(ms) (ms)
constexpr int pdTRUE = 1;

struct FakeQueue {
    size_t length;
    size_t itemSize;
    std::deque<std::vector<uint8_t>> items;
};
using QueueHandle_t = FakeQueue *;

inline QueueHandle_t xQueueCreate(size_t length, size_t itemSize) {
    static std::deque<FakeQueue> queues;
    queues.push_back({length, itemSize, {}});

    return &queues.back();
}
inline int xQueueSend(QueueHandle_t queue, const void *item, TickType_t) {
    if (queue->items.size() == queue->length) {
        return 0;
    }

    const auto *bytes = static_cast<const uint8_t *>(item);
    queue->items.emplace_back(bytes, bytes + queue->itemSize);

    return pdTRUE;
}
inline int xQueuePeek(QueueHandle_t queue, void *item, TickType_t) {
    if (queue->items.empty()) {
        return 0;
    }

    memcpy(item, queue->items.front().data(), queue->itemSize);

    return pdTRUE;
}
inline int xQueueReceive(QueueHandle_t queue, void *item, TickType_t) {
    if (queue->items.empty()) {
        return 0;
    }

    memcpy(item, queue->items.front().data(), queue->itemSize);
    queue->items.pop_front();

    return pdTRUE;
}
inline int xQueueReset(QueueHandle_t queue) {
    queue->items.clear();

    return pdTRUE;
}
inline uint32_t uxQueueMessagesWaiting(QueueHandle_t queue) { return queue->items.size(); }
inline void vTaskDelay(TickType_t ms) { hardware.nowUs += ms * 1000; }
inline void xTaskCreatePinnedToCore(void (*)(void *), const char *, int, void *,
                                    int, void *, int) {}
struct portMUX_TYPE {};

// How often a lock is taken now
inline int locked;
inline void (*onLock)() = nullptr;

inline void takeLock() {
    if (locked++ == 0 && onLock) {
        onLock();
    }
}

#define portMUX_INITIALIZER_UNLOCKED \
    {}
#define portENTER_CRITICAL(mux) ((void)(mux), takeLock())
#define portENTER_CRITICAL_ISR(mux) portENTER_CRITICAL(mux)
#define portEXIT_CRITICAL(mux) ((void)(mux), locked--)
#define portEXIT_CRITICAL_ISR(mux) portEXIT_CRITICAL(mux)

enum twai_mode_t { TWAI_MODE_NORMAL, TWAI_MODE_NO_ACK, TWAI_MODE_LISTEN_ONLY };
struct twai_dev_t {
    struct {
        int lom;
    } mode_reg;
    uint32_t tec;
    uint32_t rec;
};
inline twai_dev_t TWAI;

inline void twai_ll_enter_reset_mode(twai_dev_t *) {
    hardware.inReset = true;
}
inline void twai_ll_exit_reset_mode(twai_dev_t *) { hardware.inReset = false; }
inline void twai_ll_set_mode(twai_dev_t *device, twai_mode_t mode) {
    if (hardware.inReset) {
        device->mode_reg.lom =
            mode == TWAI_MODE_LISTEN_ONLY && !hardware.ignoresListenOnly;
    }
}
inline void twai_ll_set_tec(twai_dev_t *device, uint32_t count) {
    if (hardware.inReset) {
        device->tec = count;
    }
}
inline void twai_ll_set_rec(twai_dev_t *device, uint32_t count) {
    if (hardware.inReset && !hardware.ignoresErrorCount) {
        device->rec = count;
    }
}
inline uint32_t twai_ll_get_rec(twai_dev_t *device) { return device->rec; }
inline uint32_t twai_ll_get_and_clear_intrs(twai_dev_t *) { return 0; }

struct twai_timing_config_t {
    int kbit;
    // Dividing the clock by more makes it slower.
    int brp = 1;
};
#define TWAI_TIMING_CONFIG_10KBITS() {10}
#define TWAI_TIMING_CONFIG_20KBITS() {20}
#define TWAI_TIMING_CONFIG_50KBITS() {50}
#define TWAI_TIMING_CONFIG_100KBITS() {100}
#define TWAI_TIMING_CONFIG_125KBITS() {125}
#define TWAI_TIMING_CONFIG_250KBITS() {250}
#define TWAI_TIMING_CONFIG_500KBITS() {500}
#define TWAI_TIMING_CONFIG_1MBITS() {1000}
struct twai_filter_config_t {};
#define TWAI_FILTER_CONFIG_ACCEPT_ALL() \
    {}
struct twai_general_config_t {
    int tx;
    int rx;
    twai_mode_t mode;
    uint32_t rx_queue_len;
    uint32_t tx_queue_len;
    uint32_t alerts_enabled;
};
#define TWAI_GENERAL_CONFIG_DEFAULT(tx, rx, mode) {tx, rx, mode, 0, 0, 0}
enum { TWAI_STATE_STOPPED, TWAI_STATE_RUNNING, TWAI_STATE_BUS_OFF };
struct twai_status_info_t {
    int state;
    uint32_t msgs_to_tx;
    uint32_t rx_missed_count;
    uint32_t rx_overrun_count;
    uint32_t bus_error_count;
    uint8_t tx_error_counter;
    uint8_t rx_error_counter;
};

inline esp_err_t twai_driver_install(const twai_general_config_t *general,
                                     const twai_timing_config_t *timing,
                                     const twai_filter_config_t *) {
    if (hardware.installed) {
        return ESP_FAIL;
    }

    hardware.installed = true;
    hardware.installs += 1;
    hardware.outputPin = general->tx;
    hardware.mode = general->mode;
    hardware.kbit = timing->kbit / timing->brp;
    hardware.errors = 0;
    hardware.missed = 0;
    hardware.overrun = 0;
    hardware.busOff = false;
    hardware.unconfirmed = 0;
    hardware.toSend.clear();
    hardware.transmitQueue = general->tx_queue_len;
    hardware.inReset = true;
    // As if something was left over from before
    TWAI = {{0}, 7, 0};
    hardware.controllerDrivesBus = general->tx == GPIO_NUM_5;

    return ESP_OK;
}
// The real one refuses this while it runs.
inline esp_err_t twai_driver_uninstall() {
    if (hardware.started && !hardware.busOff) {
        return ESP_FAIL;
    }

    hardware.started = false;
    hardware.installed = false;

    return ESP_OK;
}
inline esp_err_t twai_start() {
    if (hardware.startFails) {
        return ESP_FAIL;
    }

    hardware.inReset = false;
    hardware.started = true;

    return ESP_OK;
}
inline esp_err_t twai_stop() {
    if (!hardware.started || hardware.busOff) {
        return ESP_FAIL;
    }

    hardware.sendInTime();
    hardware.started = false;
    hardware.unconfirmed = 0;
    hardware.toSend.clear();

    return ESP_OK;
}
inline esp_err_t twai_receive(twai_message_t *message, TickType_t wait) {
    if (!hardware.waiting.empty()) {
        *message = hardware.waiting.front();
        hardware.waiting.pop_front();
        return ESP_OK;
    }

    if (wait == 0) {
        return ESP_FAIL;
    }

    hardware.nowUs += 1000;

    if (!hardware.traffic || hardware.inReset) {
        return ESP_FAIL;
    }

    if (hardware.kbit != hardware.busKbit) {
        hardware.errors += 1;
        return ESP_FAIL;
    }

    *message = {};
    message->identifier = hardware.nextId;
    message->data_length_code = 1;
    hardware.nextId = hardware.nextId == 0x10f ? 0x100 : hardware.nextId + 1;

    return ESP_OK;
}
inline esp_err_t twai_transmit(const twai_message_t *message, TickType_t) {
    hardware.sendInTime();

    if ((message->data_length_code > 8 && !message->dlc_non_comp) ||
        !hardware.controllerDrivesBus ||
        hardware.mode != TWAI_MODE_NORMAL || hardware.busOff ||
        hardware.unconfirmed > hardware.transmitQueue) {
        return ESP_FAIL;
    }

    if (hardware.refusesNext > 0) {
        hardware.refusesNext -= 1;

        return ESP_FAIL;
    }

    if (hardware.sendUs > 0) {
        if (hardware.toSend.empty()) {
            hardware.sendingSinceUs = hardware.nowUs;
        }

        hardware.toSend.push_back(*message);
        hardware.unconfirmed += 1;
    } else if (hardware.confirms) {
        hardware.sendOne(*message);
    } else {
        hardware.sent.push_back(*message);
        hardware.unconfirmed += 1;
    }

    return ESP_OK;
}
inline esp_err_t twai_get_status_info(twai_status_info_t *info) {
    hardware.sendInTime();
    *info = {};
    info->state = hardware.busOff ? TWAI_STATE_BUS_OFF : TWAI_STATE_RUNNING;
    info->msgs_to_tx = hardware.unconfirmed;
    info->bus_error_count = hardware.errors;
    info->rx_missed_count = hardware.missed;
    info->rx_overrun_count = hardware.overrun;
    info->tx_error_counter = 3;
    info->rx_error_counter = 128;

    return ESP_OK;
}
