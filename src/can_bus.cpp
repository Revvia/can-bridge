#include "can_bus.h"

#include <esp_rom_gpio.h>
#include <esp_task_wdt.h>
#include <esp_timer.h>
#include <hal/twai_ll.h>
#include <soc/gpio_sig_map.h>

#include <cstring>

#include "board.h"

namespace {

constexpr uint32_t kReceiveQueue = 128;
constexpr uint64_t kRetryUs = 1000000;
constexpr uint32_t kErrorPassive = 128;

uint64_t now() { return static_cast<uint64_t>(esp_timer_get_time()); }

twai_timing_config_t timingFor(uint16_t kbit) {
    switch (kbit) {
        case 125:
            return TWAI_TIMING_CONFIG_125KBITS();
        case 500:
            return TWAI_TIMING_CONFIG_500KBITS();
        case 1000:
            return TWAI_TIMING_CONFIG_1MBITS();
        default:
            return TWAI_TIMING_CONFIG_250KBITS();
    }
}

// What twai_hal_start() does when CONFIG_TWAI_ERRATA_FIX_LISTEN_ONLY_DOM is on.
// An error passive controller only sends recessive bits. In listen-only mode the
// error counter is frozen, so it stays that way.
void applyListenOnlyFix() {
    static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
    portENTER_CRITICAL(&lock);
    twai_ll_enter_reset_mode(&TWAI);
    twai_ll_set_mode(&TWAI, TWAI_MODE_LISTEN_ONLY);
    twai_ll_set_tec(&TWAI, 0);
    twai_ll_set_rec(&TWAI, kErrorPassive);
    (void)twai_ll_get_and_clear_intrs(&TWAI);
    twai_ll_exit_reset_mode(&TWAI);
    portEXIT_CRITICAL(&lock);
}

bool isListenOnly() {
    return TWAI.mode_reg.lom == 1 && twai_ll_get_rec(&TWAI) >= kErrorPassive;
}

CanFrame toFrame(const twai_message_t &message) {
    CanFrame frame;
    frame.id = message.identifier;
    frame.extended = message.extd;
    frame.remote = message.rtr;
    frame.dlc = message.data_length_code & 0x0f;
    memcpy(frame.data, message.data, frame.dataLength());

    return frame;
}

}  // namespace

void CanBus::parkTransmitPin() {
    gpio_set_level(board::kCanTx, 1);
    esp_rom_gpio_connect_out_signal(board::kCanTx, SIG_GPIO_OUT_IDX, false,
                                    false);
    gpio_config_t config = {};
    config.pin_bit_mask = 1ULL << board::kCanTx;
    config.mode = GPIO_MODE_OUTPUT;
    config.pull_up_en = GPIO_PULLUP_ENABLE;
    gpio_config(&config);
}

void CanBus::begin() {
    requests_ = xQueueCreate(4, sizeof(Request));
    // The same core as loop(), but more important. Bluetooth has the other one.
    xTaskCreatePinnedToCore(run, "can", 4096, this, 15, nullptr, 1);
}

CanStats CanBus::stats() {
    std::lock_guard<std::mutex> guard(mutex_);

    return stats_;
}

bool CanBus::setBitrate(uint16_t kbit) {
    return requestRate({Request::Kind::SetBitrate, kbit});
}

bool CanBus::detectBitrate() {
    return requestRate({Request::Kind::Detect, 0});
}

// With the lock held, so that the task can't be done with it before this says that
// it is still to come.
bool CanBus::requestRate(const Request &request) {
    std::lock_guard<std::mutex> guard(mutex_);

    if (xQueueSend(requests_, &request, 0) != pdTRUE) {
        return false;
    }

    stats_.changing = true;

    return true;
}

bool CanBus::ask(const ControllerRequest &request) {
    std::lock_guard<std::mutex> guard(mutex_);

    if (asked_) {
        return false;
    }

    asked_ = true;
    hasRequest_ = true;
    request_ = request;
    // That was about the one before.
    cancel_ = false;

    return true;
}

bool CanBus::takeAnswer(ControllerAnswer &answer) {
    std::lock_guard<std::mutex> guard(mutex_);

    if (!hasAnswer_) {
        return false;
    }

    answer = answer_;
    hasAnswer_ = false;
    asked_ = false;

    return true;
}

void CanBus::clear() {
    std::lock_guard<std::mutex> guard(mutex_);
    ring_.clear();
    stats_.busOffCount = 0;
    stats_.received = 0;
    stats_.sent = 0;
    stats_.sentChanges = 0;
    stats_.busErrors = 0;
    stats_.lost = 0;
    stats_.leftOut = 0;
}

void CanBus::setFilter(const IdFilter &filter) {
    std::lock_guard<std::mutex> guard(mutex_);
    filter_ = filter;
    stats_.filterMode = filter.mode();
    stats_.filterSize = static_cast<uint8_t>(filter.size());
}

void CanBus::allow(bool sending, uint64_t writeUntilUs) {
    std::lock_guard<std::mutex> guard(mutex_);
    sendingAllowed_ = sending;
    writeUntilUs_ = writeUntilUs;
    cancel_ = cancel_ || !sending;
}

void CanBus::run(void *self) {
    esp_task_wdt_add(nullptr);

    while (true) {
        esp_task_wdt_reset();
        static_cast<CanBus *>(self)->step();
    }
}

// Normal mode also acknowledges and sends error frames, which nothing else here
// checks. So it is only for a bit rate that was just proven by listening.
bool CanBus::mayBeNormal(uint64_t nowUs) {
    {
        std::lock_guard<std::mutex> guard(mutex_);

        if (!sendingAllowed_) {
            return false;
        }
    }

    return bitrateKbit_ == ControllerTalk::kBitrateKbit && !detector_.active() &&
           (normal_ || proof_.valid(nowUs));
}

void CanBus::step() {
    const uint64_t nowUs = now();

    if (normal_ && !mayBeNormal(nowUs)) {
        close(BusState::Closed);
    }

    const bool changed = handleRequests(nowUs);
    const bool wantNormal = mayBeNormal(nowUs);

    if (open_ && normal_ != wantNormal) {
        close(BusState::Closed);
    }

    if (!open_ && nowUs >= retryAtUs_ && !open(wantNormal)) {
        retryAtUs_ = nowUs + kRetryUs;
    }

    if (changed) {
        std::lock_guard<std::mutex> guard(mutex_);
        stats_.changing = false;
    }

    talk(nowUs);

    if (!open_) {
        vTaskDelay(pdMS_TO_TICKS(10));
        return;
    }

    receive();
    checkDriver(now());
    detect(now());
}

// Returns true when the bit rate has to be opened again.
bool CanBus::handleRequests(uint64_t nowUs) {
    Request request;
    bool changed = false;

    while (xQueueReceive(requests_, &request, 0) == pdTRUE) {
        changed = true;
        close(BusState::Closed);
        retryAtUs_ = 0;
        proof_.reset();

        {
            std::lock_guard<std::mutex> guard(mutex_);
            sendingAllowed_ = false;
        }

        if (request.kind == Request::Kind::Detect) {
            detector_.start(bitrateKbit_, nowUs);
            bitrateKbit_ = detector_.bitrate();
        } else {
            detector_.stop();
            bitrateKbit_ = request.bitrateKbit;
        }
    }

    return changed;
}

// Goes on with the conversation with the controller. It ends in time, whatever the
// bus does.
void CanBus::talk(uint64_t nowUs) {
    {
        std::lock_guard<std::mutex> guard(mutex_);

        if (hasRequest_) {
            hasRequest_ = false;
            talk_.begin(request_, nowUs);
        }

        if (cancel_ || (changesController(talk_.kind()) && nowUs >= writeUntilUs_)) {
            talk_.cancel(nowUs);
        }

        cancel_ = false;
    }

    talk_.update(nowUs);

    // It gave up while a frame still tries to get onto the bus. Only closing ends that.
    if (sending_ && !talk_.busy()) {
        close(BusState::Closed);
    }

    uint8_t data[8];

    if (open_ && normal_ && !sending_ && talk_.next(data, nowUs)) {
        transmit(data);
    }

    ControllerAnswer answer;

    if (talk_.takeAnswer(answer)) {
        std::lock_guard<std::mutex> guard(mutex_);
        answer_ = answer;
        hasAnswer_ = true;
    }
}

// The hardware repeats it after a collision, until talk() closes the bus.
void CanBus::transmit(const uint8_t (&data)[8]) {
    CanFrame frame;
    frame.id = ControllerTalk::kRequestId;
    frame.dlc = sizeof(data);
    memcpy(frame.data, data, sizeof(data));

    twai_message_t message = {};
    message.identifier = frame.id;
    message.data_length_code = frame.dlc;
    memcpy(message.data, data, sizeof(data));

    if (twai_transmit(&message, 0) == ESP_OK) {
        sending_ = true;
        sendingFrame_ = frame;
    } else {
        talk_.notSent(now());
    }
}

void CanBus::checkSent() {
    uint32_t alerts = 0;

    if (!sending_ || twai_read_alerts(&alerts, 0) != ESP_OK ||
        !(alerts & TWAI_ALERT_TX_SUCCESS)) {
        return;
    }

    sending_ = false;
    record(sendingFrame_, true);

    if (talk_.busy() && changesController(talk_.kind())) {
        std::lock_guard<std::mutex> guard(mutex_);
        stats_.sentChanges += 1;
    }

    talk_.sent(now());
}

void CanBus::receive() {
    twai_message_t message;
    TickType_t wait = pdMS_TO_TICKS(talk_.busy() ? 1 : 10);

    // The limit lets other things happen on a bus that is never quiet.
    for (uint32_t i = 0; i < kReceiveQueue; i++) {
        if (twai_receive(&message, wait) != ESP_OK) {
            return;
        }

        wait = 0;
        // An answer comes after the frame that it answers.
        checkSent();
        const CanFrame frame = toFrame(message);
        record(frame, false);
        talk_.received(frame, now());
        receivedHere_ += 1;
    }
}

void CanBus::record(CanFrame frame, bool sent) {
    frame.sent = sent;
    std::lock_guard<std::mutex> guard(mutex_);
    // With the lock held, so that the times in the ring never go back.
    frame.timeUs = now();
    (sent ? stats_.sent : stats_.received) += 1;

    // What this device sent itself is always recorded.
    if (!sent && !filter_.records(frame)) {
        stats_.leftOut += 1;
        return;
    }

    frame.filterMode = filter_.mode();
    ring_.push(frame);
}

void CanBus::checkDriver(uint64_t nowUs) {
    checkSent();
    twai_status_info_t info = {};

    if (twai_get_status_info(&info) != ESP_OK) {
        close(BusState::Closed);
        return;
    }

    countProblems(info);
    proof_.update(receivedHere_, driverErrors_ + driverLost_, nowUs);

    {
        std::lock_guard<std::mutex> guard(mutex_);
        stats_.rateProven =
            !normal_ && !detector_.active() && proof_.valid(nowUs);
    }

    if (info.state == TWAI_STATE_BUS_OFF) {
        {
            std::lock_guard<std::mutex> guard(mutex_);
            stats_.busOffCount += 1;
            stats_.busOffTotal += 1;
            // Continues by listening only.
            sendingAllowed_ = false;
        }

        close(BusState::BusOff);
        retryAtUs_ = nowUs + kRetryUs;
    }
}

void CanBus::countProblems(const twai_status_info_t &info) {
    const uint32_t lost = info.rx_missed_count + info.rx_overrun_count;

    {
        std::lock_guard<std::mutex> guard(mutex_);
        stats_.lost += lost - driverLost_;
        stats_.busErrors += info.bus_error_count - driverErrors_;
        stats_.txErrors = info.tx_error_counter;
        stats_.rxErrors = info.rx_error_counter;
    }

    driverLost_ = lost;
    driverErrors_ = info.bus_error_count;
}

void CanBus::detect(uint64_t nowUs) {
    if (!open_ || !detector_.active()) {
        return;
    }

    switch (detector_.update(receivedHere_, driverErrors_, nowUs)) {
        case BitrateDetector::Action::Wait:
            return;
        case BitrateDetector::Action::Found: {
            std::lock_guard<std::mutex> guard(mutex_);
            stats_.detecting = false;
            return;
        }
        case BitrateDetector::Action::TryNext:
        case BitrateDetector::Action::GaveUp:
            // step() opens it again at the other rate.
            bitrateKbit_ = detector_.bitrate();
            close(BusState::Closed);
    }
}

bool CanBus::open(bool normal) {
    parkTransmitPin();

    twai_general_config_t general = TWAI_GENERAL_CONFIG_DEFAULT(
        normal ? board::kCanTx : board::kUnconnected, board::kCanRx,
        normal ? TWAI_MODE_NORMAL : TWAI_MODE_LISTEN_ONLY);
    general.rx_queue_len = kReceiveQueue;
    general.tx_queue_len = normal ? 1 : 0;
    general.alerts_enabled = TWAI_ALERT_TX_SUCCESS;
    const twai_timing_config_t timing = timingFor(bitrateKbit_);
    const twai_filter_config_t filter = TWAI_FILTER_CONFIG_ACCEPT_ALL();

    if (twai_driver_install(&general, &timing, &filter) != ESP_OK) {
        return false;
    }

    open_ = true;
    normal_ = normal;
    sending_ = false;
    receivedHere_ = 0;
    driverLost_ = 0;
    driverErrors_ = 0;
    proof_.reset();

    if (twai_start() != ESP_OK) {
        close(BusState::Closed);
        return false;
    }

    if (!normal) {
        applyListenOnlyFix();

        if (!isListenOnly()) {
            close(BusState::Closed);
            return false;
        }
    }

    std::lock_guard<std::mutex> guard(mutex_);
    stats_.state = BusState::Running;
    stats_.normalMode = normal;
    stats_.silent = !normal;
    stats_.bitrateKbit = bitrateKbit_;
    stats_.detecting = detector_.active();

    return true;
}

void CanBus::close(BusState reason) {
    if (open_) {
        parkTransmitPin();
        twai_stop();  // Fails after a bus-off, when it is stopped already.
        checkSent();

        // Keep what was received until now.
        twai_message_t message;

        while (twai_receive(&message, 0) == ESP_OK) {
            const CanFrame frame = toFrame(message);
            record(frame, false);
            talk_.received(frame, now());
        }

        twai_status_info_t info = {};

        if (twai_get_status_info(&info) == ESP_OK) {
            countProblems(info);
        }

        ESP_ERROR_CHECK(twai_driver_uninstall());
        open_ = false;
        normal_ = false;
        sending_ = false;
        talk_.busClosed(now());
    }

    std::lock_guard<std::mutex> guard(mutex_);
    stats_.state = reason;
    stats_.normalMode = false;
    stats_.silent = false;
    stats_.rateProven = false;
}
