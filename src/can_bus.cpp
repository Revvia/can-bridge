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
// For the last frames of a program that ends right after them. Begins again with each one.
constexpr uint64_t kLastFramesUs = 100000;
constexpr uint32_t kErrorPassive = 128;

uint64_t now() { return static_cast<uint64_t>(esp_timer_get_time()); }

twai_timing_config_t timingFor(uint16_t kbit) {
    switch (kbit) {
        case 10:
            return TWAI_TIMING_CONFIG_10KBITS();
        case 20:
            return TWAI_TIMING_CONFIG_20KBITS();
        case 50:
            return TWAI_TIMING_CONFIG_50KBITS();
        case 83: {
            // 83.3 kbit/s, with the sample point of the others
            twai_timing_config_t timing = TWAI_TIMING_CONFIG_250KBITS();
            timing.brp *= 3;

            return timing;
        }
        case 100:
            return TWAI_TIMING_CONFIG_100KBITS();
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
    outbox_ = xQueueCreate(kOutbox, sizeof(FrameToSend));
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

    // Half of what was asked for would be worse.
    if (sendsAll_ || xQueueSend(requests_, &request, 0) != pdTRUE) {
        return false;
    }

    stats_.changing = true;
    // They were for the bit rate before.
    xQueueReset(outbox_);

    return true;
}

void CanBus::clear() {
    std::lock_guard<std::mutex> guard(mutex_);
    ring_.clear();
    stats_.busOffCount = 0;
    stats_.received = 0;
    stats_.sent = 0;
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

void CanBus::allowSending(bool allowed) {
    std::lock_guard<std::mutex> guard(mutex_);

    if (sendingAllowed_ && !allowed) {
        lastFramesUntilUs_ = now() + kLastFramesUs;
    }

    sendingAllowed_ = allowed;
}

bool CanBus::send(const CanFrame &frame) {
    std::lock_guard<std::mutex> guard(mutex_);

    // It would go out much later, when nobody expects it anymore.
    const bool isPaused =
        stats_.state == BusState::BusOff || (stats_.detecting && !stats_.changing);
    const FrameToSend waiting = {frame, 0};

    return sendingAllowed_ && !isPaused && xQueueSend(outbox_, &waiting, 0) == pdTRUE;
}

CommandResult CanBus::sendAll(const FrameToSend *frames, uint8_t count) {
    std::lock_guard<std::mutex> guard(mutex_);

    if (!sendingAllowed_) {
        return CommandResult::NotAllowed;
    }

    if (stats_.state == BusState::BusOff) {
        return CommandResult::BusFailed;
    }

    if (sendsAll_ || hasSendResult_ || stats_.changing || stats_.detecting ||
        uxQueueMessagesWaiting(outbox_) + count > kOutbox) {
        return CommandResult::Busy;
    }

    for (uint8_t i = 0; i < count; i++) {
        xQueueSend(outbox_, &frames[i], 0);
    }

    sendsAll_ = true;
    toSend_ = count;
    sendResult_ = SendResult();
    movedUs_ = now();

    return CommandResult::Ok;
}

bool CanBus::takeSendResult(SendResult &result) {
    std::lock_guard<std::mutex> guard(mutex_);

    if (!hasSendResult_) {
        return false;
    }

    result = sendResult_;
    hasSendResult_ = false;

    return true;
}

bool CanBus::hasRoomToSend() {
    std::lock_guard<std::mutex> guard(mutex_);

    return uxQueueMessagesWaiting(outbox_) < kOutbox;
}

void CanBus::run(void *self) {
    esp_task_wdt_add(nullptr);

    while (true) {
        esp_task_wdt_reset();
        static_cast<CanBus *>(self)->step();
    }
}

// Mode::Normal also acknowledges and sends error frames. Whoever may send chose the bit rate.
CanBus::Mode CanBus::wantedMode(uint64_t nowUs) {
    if (detector_.active()) {
        return Mode::Silent;
    }

    std::lock_guard<std::mutex> guard(mutex_);
    const bool isWaiting = countInDriver_ > 0 || uxQueueMessagesWaiting(outbox_) > 0;
    // checkSendAll() ends what sendAll() began.
    const bool isOpen = sendingAllowed_ || sendsAll_ ||
                        (isWaiting && nowUs < lastFramesUntilUs_);

    return isOpen ? Mode::Normal : Mode::Silent;
}

void CanBus::step() {
    const uint64_t nowUs = now();

    if (mode_ != Mode::Silent && mode_ != wantedMode(nowUs)) {
        close(BusState::Closed);
    }

    const bool changed = handleRequests(nowUs);
    const Mode wanted = wantedMode(nowUs);

    if (wanted == Mode::Silent) {
        std::lock_guard<std::mutex> guard(mutex_);

        // Too late for these
        if (!sendingAllowed_) {
            xQueueReset(outbox_);
        }
    }

    if (open_ && mode_ != wanted) {
        close(BusState::Closed);
    }

    if (!open_ && nowUs >= retryAtUs_ && !open(wanted)) {
        retryAtUs_ = nowUs + kRetryUs;
    }

    if (changed) {
        std::lock_guard<std::mutex> guard(mutex_);
        stats_.changing = false;
    }

    if (!open_) {
        checkSendAll();
        vTaskDelay(pdMS_TO_TICKS(10));
        return;
    }

    sendWaiting();
    receive();
    checkDriver(now());
    checkSendAll();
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

// Returns true when it is too early for this frame.
bool CanBus::mustPause(const FrameToSend &next) {
    const uint64_t nowUs = now();

    if (next.pauseMs == 0 ||
        (countInDriver_ == 0 && nowUs >= lastSentUs_ + next.pauseMs * 1000ULL)) {
        return false;
    }

    // While the one before it is still in the driver, that one is late, and not this one.
    if (countInDriver_ == 0) {
        std::lock_guard<std::mutex> guard(mutex_);
        movedUs_ = nowUs;
    }

    return true;
}

void CanBus::sendWaiting() {
    FrameToSend next;

    while (mode_ == Mode::Normal && countInDriver_ < kDriverQueue &&
           xQueuePeek(outbox_, &next, 0) == pdTRUE && !mustPause(next)) {
        xQueueReceive(outbox_, &next, 0);
        const CanFrame &frame = next.frame;
        twai_message_t message = {};
        message.identifier = frame.id;
        message.extd = frame.extended;
        message.rtr = frame.remote;
        message.data_length_code = frame.dlc;
        // Without this, the driver refuses a length code above 8.
        message.dlc_non_comp = frame.dlc > 8;
        memcpy(message.data, frame.data, sizeof(frame.data));

        if (twai_transmit(&message, 0) == ESP_OK) {
            inDriver_[(firstInDriver_ + countInDriver_) % kDriverQueue] = frame;
            countInDriver_ += 1;
        } else {
            dropWaiting();
        }
    }
}

// After a frame of sendAll() that got lost, the ones after it must not go out.
void CanBus::dropWaiting() {
    std::lock_guard<std::mutex> guard(mutex_);

    if (sendsAll_) {
        xQueueReset(outbox_);
    }
}

// Records what the driver has sent since the last time.
void CanBus::countSent() {
    twai_status_info_t info = {};

    // After a bus-off, it is unknown what was sent.
    if (countInDriver_ == 0 || twai_get_status_info(&info) != ESP_OK ||
        info.state != TWAI_STATE_RUNNING) {
        return;
    }

    while (countInDriver_ > info.msgs_to_tx) {
        const CanFrame &frame = inDriver_[firstInDriver_];
        record(frame, true);
        firstInDriver_ = (firstInDriver_ + 1) % kDriverQueue;
        countInDriver_ -= 1;
        lastSentUs_ = now();
        std::lock_guard<std::mutex> guard(mutex_);
        movedUs_ = lastSentUs_;

        // Those of another program can still be on their way before them.
        if (sendsAll_ && !frame.fromSlcan) {
            sendResult_.sent += 1;
        }

        if (!sendingAllowed_) {
            lastFramesUntilUs_ = lastSentUs_ + kLastFramesUs;
        }
    }
}

// Ends sendAll() when all of it is sent, when something dropped the rest, or when it takes
// too long.
void CanBus::checkSendAll() {
    bool isStuck;

    {
        std::lock_guard<std::mutex> guard(mutex_);
        isStuck = sendsAll_ && now() - movedUs_ >= kPatienceUs;

        if (isStuck) {
            xQueueReset(outbox_);
        }
    }

    // The hardware would try it forever. Only closing ends that.
    if (isStuck && countInDriver_ > 0) {
        close(BusState::Closed);
    }

    std::lock_guard<std::mutex> guard(mutex_);

    if (!sendsAll_ || countInDriver_ > 0 || uxQueueMessagesWaiting(outbox_) > 0) {
        return;
    }

    sendsAll_ = false;
    hasSendResult_ = true;
    sendResult_.result = sendResult_.sent == toSend_         ? CommandResult::Ok
                         : stats_.state == BusState::BusOff ? CommandResult::BusFailed
                                                            : CommandResult::NotSent;
}

void CanBus::receive() {
    twai_message_t message;
    TickType_t wait = pdMS_TO_TICKS(mode_ == Mode::Normal ? 1 : 10);

    // The limit lets other things happen on a bus that is never quiet.
    for (uint32_t i = 0; i < kReceiveQueue; i++) {
        if (twai_receive(&message, wait) != ESP_OK) {
            return;
        }

        wait = 0;
        // An answer comes after the frame that it answers.
        countSent();
        record(toFrame(message), false);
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
    countSent();
    twai_status_info_t info = {};

    if (twai_get_status_info(&info) != ESP_OK) {
        close(BusState::Closed);
        return;
    }

    countProblems(info);

    if (info.state == TWAI_STATE_BUS_OFF) {
        {
            std::lock_guard<std::mutex> guard(mutex_);
            stats_.busOffCount += 1;
            // What comes after the pause can go out.
            xQueueReset(outbox_);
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

bool CanBus::open(Mode mode) {
    const bool normal = mode != Mode::Silent;
    parkTransmitPin();

    twai_general_config_t general = TWAI_GENERAL_CONFIG_DEFAULT(
        normal ? board::kCanTx : board::kUnconnected, board::kCanRx,
        normal ? TWAI_MODE_NORMAL : TWAI_MODE_LISTEN_ONLY);
    general.rx_queue_len = kReceiveQueue;
    general.tx_queue_len = normal ? kDriverQueue : 0;
    const twai_timing_config_t timing = timingFor(bitrateKbit_);
    const twai_filter_config_t filter = TWAI_FILTER_CONFIG_ACCEPT_ALL();

    if (twai_driver_install(&general, &timing, &filter) != ESP_OK) {
        return false;
    }

    open_ = true;
    mode_ = mode;
    countInDriver_ = 0;
    receivedHere_ = 0;
    driverLost_ = 0;
    driverErrors_ = 0;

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
        // The driver forgets that when it stops.
        countSent();

        if (countInDriver_ > 0) {
            countInDriver_ = 0;
            dropWaiting();
        }

        parkTransmitPin();
        twai_stop();  // Fails after a bus-off, when it is stopped already.

        // Keep what was received until now.
        twai_message_t message;

        while (twai_receive(&message, 0) == ESP_OK) {
            record(toFrame(message), false);
        }

        twai_status_info_t info = {};

        if (twai_get_status_info(&info) == ESP_OK) {
            countProblems(info);
        }

        ESP_ERROR_CHECK(twai_driver_uninstall());
        open_ = false;
        mode_ = Mode::Silent;
    }

    std::lock_guard<std::mutex> guard(mutex_);
    stats_.state = reason;
    stats_.normalMode = false;
    stats_.silent = false;
}
