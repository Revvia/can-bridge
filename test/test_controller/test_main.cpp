#include <unity.h>

#include <cstring>
#include <vector>

#include "../recorded.h"
#include "controller_talk.h"

namespace {

using Kind = CommandKind;
using Frame = std::vector<uint8_t>;

constexpr uint32_t kClient = 7;
constexpr uint64_t kSecond = 1000000;

const uint8_t *recordedSettings() { return kRecordedRead[0] + kBlockStart; }

Frame bytes(const uint8_t (&frame)[8]) { return Frame(frame, frame + 8); }

struct Talk {
    ControllerTalk talk;
    uint64_t nowUs = kSecond;

    void begin(Kind kind, uint32_t client = kClient) {
        ControllerRequest request;
        request.kind = kind;
        request.client = client;
        memcpy(request.settings, recordedSettings(), kSettingsSize);
        talk.begin(request, nowUs);
    }

    // Whether the next frame is due. It gets onto the bus at once.
    bool send(Frame &frame) {
        uint8_t out[8];

        if (!talk.next(out, nowUs)) {
            return false;
        }

        frame = bytes(out);
        nowUs += 500;
        talk.sent(nowUs);

        return true;
    }

    std::vector<Frame> sendAll() {
        std::vector<Frame> frames;

        for (int ms = 0; ms < 20; ms++) {
            Frame frame;

            while (send(frame)) {
                frames.push_back(frame);
            }

            nowUs += 1000;
            talk.update(nowUs);
        }

        return frames;
    }

    void hear(const uint8_t (&data)[8],
              uint32_t id = ControllerTalk::kAnswerId) {
        CanFrame frame;
        frame.id = id;
        frame.dlc = 8;
        memcpy(frame.data, data, 8);
        nowUs += 500;
        talk.received(frame, nowUs);
    }

    void wait(uint64_t us) {
        for (const uint64_t end = nowUs + us; nowUs < end;) {
            nowUs += 1000;
            talk.update(nowUs);
        }
    }

    ControllerAnswer expect(CommandResult result) {
        ControllerAnswer answer;
        TEST_ASSERT_TRUE(talk.takeAnswer(answer));
        TEST_ASSERT_EQUAL(static_cast<int>(result),
                          static_cast<int>(answer.result));
        TEST_ASSERT_FALSE(talk.busy());
        TEST_ASSERT_EQUAL(result == CommandResult::Ok ? answer.size : 0,
                          answer.size);
        ControllerAnswer again;
        TEST_ASSERT_FALSE(talk.takeAnswer(again));

        return answer;
    }

    void expectNothing() {
        ControllerAnswer answer;
        TEST_ASSERT_FALSE(talk.takeAnswer(answer));
    }

    void read(uint32_t client = kClient) {
        begin(Kind::ReadSettings, client);
        TEST_ASSERT_EQUAL(1, sendAll().size());

        for (const auto &frame : kRecordedRead) {
            hear(frame);
        }

        expect(CommandResult::Ok);
    }
};

void expectFrame(const uint8_t (&expected)[8], const Frame &frame) {
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, frame.data(), 8);
}

}  // namespace

void setUp() {}
void tearDown() {}

void reads_the_recorded_settings() {
    Talk t;
    t.begin(Kind::ReadSettings);
    const std::vector<Frame> sent = t.sendAll();
    TEST_ASSERT_EQUAL(1, sent.size());
    const uint8_t expected[8] = {0x0a, 0x55, 0xaa, 0xaa, 0, 0, 0, 0};
    expectFrame(expected, sent[0]);
    // Something from before
    t.hear(kRecordedRead[5]);

    for (const auto &frame : kRecordedRead) {
        t.expectNothing();
        t.hear(frame);
    }

    const ControllerAnswer answer = t.expect(CommandResult::Ok);
    TEST_ASSERT_TRUE(answer.kind == Kind::ReadSettings);
    TEST_ASSERT_EQUAL(kClient, answer.client);
    TEST_ASSERT_EQUAL(119, answer.size);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(recordedSettings(), answer.data, 119);
    TEST_ASSERT_EQUAL_HEX8(0x51, answer.data[kCalibrationAt]);
    TEST_ASSERT_EQUAL_HEX8(0x0a, answer.data[kWeakFluxAt]);
}

void damaged_settings_are_never_used() {
    for (int broken = 0; broken < 17; broken++) {
        for (const bool missing : {false, true}) {
            Talk t;
            t.begin(Kind::ReadSettings);
            t.sendAll();

            for (int i = 0; i < 17; i++) {
                uint8_t frame[8];
                memcpy(frame, kRecordedRead[i], 8);
                // In the first frame, only the start matters. The rest has a checksum.
                frame[i == 16 ? 3 : 1] ^= i == broken && !missing ? 1 : 0;

                if (i != broken || !missing) {
                    t.hear(frame);
                }
            }

            t.wait(kSecond);
            t.expect(broken == 0 ? CommandResult::NotAnswered
                                 : CommandResult::Damaged);
            t.begin(Kind::ReadLive);
            t.expect(CommandResult::ReadFirst);
        }
    }

    // Zeros have a right checksum.
    Talk t;
    t.begin(Kind::ReadSettings);
    t.sendAll();
    t.hear(kRecordedRead[0]);
    t.hear({0x37, 0x5a, 0, 0, 0, 0, 0, 0});

    for (int i = 0; i < 15; i++) {
        t.hear({0, 0, 0, 0, 0, 0, 0, 0});
    }

    t.expect(CommandResult::Damaged);
}

void live_data_is_as_recorded() {
    Talk t;
    t.begin(Kind::ReadLive);
    t.expect(CommandResult::ReadFirst);
    t.read();
    t.begin(Kind::ReadLive);
    const std::vector<Frame> sent = t.sendAll();
    TEST_ASSERT_EQUAL(2, sent.size());
    expectFrame(kRecordedLiveRequest[0], sent[0]);
    expectFrame(kRecordedLiveRequest[1], sent[1]);

    for (const auto &frame : kRecordedLiveAnswer) {
        t.expectNothing();
        t.hear(frame);
    }

    const ControllerAnswer answer = t.expect(CommandResult::Ok);
    TEST_ASSERT_TRUE(answer.kind == Kind::ReadLive);
    TEST_ASSERT_EQUAL(17, answer.size);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(kRecordedLiveAnswer[0] + 7, answer.data, 17);
}

void the_calibration_is_only_from_this_client_and_controller() {
    Talk t;
    t.read();
    t.begin(Kind::ReadLive, kClient + 1);
    t.expect(CommandResult::ReadFirst);
    t.begin(Kind::WriteSettings, kClient + 1);
    t.expect(CommandResult::ReadFirst);
    // Nor when the first one is back
    t.begin(Kind::ReadLive);
    t.expect(CommandResult::ReadFirst);
}

void a_calibration_of_zeros_is_never_sent() {
    Talk t;
    t.read();
    uint8_t settings[kSettingsSize];
    memcpy(settings, recordedSettings(), kSettingsSize);
    memset(settings + kCalibrationAt, 0, kCalibrationSize);
    uint8_t block[kBlockSize];
    TEST_ASSERT_TRUE(encodeBlock(settings, block));
    t.begin(Kind::ReadSettings);
    t.sendAll();

    for (int i = 0; i < 17; i++) {
        uint8_t frame[8];
        memcpy(frame, block + i * 8, 8);
        t.hear(frame);
    }

    // The settings are right, so they can be shown.
    t.expect(CommandResult::Ok);
    t.begin(Kind::ReadLive);
    t.expect(CommandResult::ReadFirst);
}

void writes_what_was_recorded() {
    Talk t;
    t.read();
    ControllerRequest request;
    request.kind = Kind::WriteSettings;
    request.client = kClient;
    memcpy(request.settings, recordedSettings(), kSettingsSize);
    request.settings[0] = kRecordedWriteFirst;
    request.settings[kRecordedWriteAt] = kRecordedWriteValue;
    // Another controller's. It must not replace the one that was read.
    memset(request.settings + kCalibrationAt, 0x77, kCalibrationSize);
    t.talk.begin(request, t.nowUs);
    const std::vector<Frame> sent = t.sendAll();
    TEST_ASSERT_EQUAL(17, sent.size());
    expectFrame(kRecordedWriteStart, sent[0]);

    for (int i = 1; i < 16; i++) {
        uint8_t expected[8];
        memcpy(expected, kRecordedRead[i], 8);

        for (int j = 0; j < 8; j++) {
            const int at = i * 8 + j - static_cast<int>(kBlockStart);
            expected[j] = at == 0                  ? kRecordedWriteFirst
                          : at == kRecordedWriteAt ? kRecordedWriteValue
                                                   : expected[j];
        }

        expectFrame(expected, sent[i]);
    }

    expectFrame(kRecordedWriteEnd, sent[16]);
    t.expectNothing();
    t.hear(kRecordedWriteAnswer);
    TEST_ASSERT_TRUE(t.expect(CommandResult::Ok).kind == Kind::WriteSettings);
}

void pauses_after_the_first_frame_of_a_write() {
    Talk t;
    t.read();
    t.begin(Kind::WriteSettings);
    Frame frame;
    TEST_ASSERT_TRUE(t.send(frame));
    const uint64_t end = t.nowUs + ControllerTalk::kGapUs;
    t.nowUs = end - 1;
    TEST_ASSERT_FALSE(t.send(frame));
    t.nowUs = end;

    for (int i = 0; i < 16; i++) {
        TEST_ASSERT_TRUE(t.send(frame));
    }

    TEST_ASSERT_FALSE(t.send(frame));
}

void a_frame_waits_for_the_one_before() {
    Talk t;
    t.read();
    t.begin(Kind::ReadLive);
    uint8_t frame[8];
    TEST_ASSERT_TRUE(t.talk.next(frame, t.nowUs));
    TEST_ASSERT_FALSE(t.talk.next(frame, t.nowUs + 1000));
    t.talk.sent(t.nowUs + 1000);
    TEST_ASSERT_TRUE(t.talk.next(frame, t.nowUs + 1000));
}

void a_refused_write_is_reported_and_followed_by_silence() {
    // It answers at once, or at the end.
    for (const int frames : {3, 17}) {
        Talk t;
        t.read();
        t.begin(Kind::WriteSettings);
        Frame frame;

        for (int i = 0; i < frames; i++) {
            t.nowUs += ControllerTalk::kGapUs;
            TEST_ASSERT_TRUE(t.send(frame));
        }

        t.hear({0xaa, 0, 0, 0, 0, 0, 0, 0});
        t.expect(CommandResult::Refused);
        t.begin(Kind::ReadSettings);
        const uint64_t end = t.nowUs + ControllerTalk::kQuietUs;
        t.wait(ControllerTalk::kQuietUs - 2000);
        TEST_ASSERT_FALSE(t.send(frame));
        t.nowUs = end;
        TEST_ASSERT_TRUE(t.send(frame));
    }
}

void an_early_yes_is_not_believed() {
    Talk t;
    t.read();
    t.begin(Kind::WriteSettings);
    Frame frame;

    for (int i = 0; i < 16; i++) {
        t.nowUs += ControllerTalk::kGapUs;
        t.send(frame);
        t.hear(kRecordedWriteAnswer);
        t.expectNothing();
    }

    t.send(frame);
    t.expectNothing();
    t.hear(kRecordedWriteAnswer);
    t.expect(CommandResult::Ok);
}

// The answer can be there before it is known that the last frame was sent.
void an_answer_can_overtake() {
    Talk t;
    t.begin(Kind::ReadSettings);
    uint8_t frame[8];
    TEST_ASSERT_TRUE(t.talk.next(frame, t.nowUs));
    t.hear(kRecordedRead[0]);
    t.talk.sent(t.nowUs);

    for (int i = 1; i < 17; i++) {
        t.hear(kRecordedRead[i]);
    }

    t.expect(CommandResult::Ok);
}

void nothing_restarts_or_writes_while_it_stores() {
    // Also when the answer is lost
    for (const bool answered : {true, false}) {
        Talk t;
        t.read();
        t.begin(Kind::WriteSettings);
        t.sendAll();

        if (answered) {
            t.hear(kRecordedWriteAnswer);
            t.expect(CommandResult::Ok);
        } else {
            t.wait(ControllerTalk::kWriteAnswerUs);
            t.expect(CommandResult::NotAnswered);
        }

        const uint64_t end = t.nowUs + ControllerTalk::kStoringUs;
        t.begin(Kind::Restart);
        t.expect(CommandResult::Busy);
        t.begin(Kind::WriteSettings);
        t.expect(CommandResult::Busy);
        // Without an answer, it began some milliseconds earlier.
        t.nowUs = end - 30000;
        t.begin(Kind::Restart);
        t.expect(CommandResult::Busy);
        t.nowUs = end;
        t.begin(Kind::Restart);
        const std::vector<Frame> sent = t.sendAll();
        TEST_ASSERT_EQUAL(1, sent.size());
        expectFrame(kRecordedRestart, sent[0]);
        t.hear(kRecordedRestartAnswer);
        t.expect(CommandResult::Ok);
    }
}

void a_new_weak_flux_is_used_after_a_write() {
    Talk t;
    t.read();
    ControllerRequest request;
    request.kind = Kind::WriteSettings;
    request.client = kClient;
    memcpy(request.settings, recordedSettings(), kSettingsSize);
    request.settings[kWeakFluxAt] = 0x0b;
    t.talk.begin(request, t.nowUs);
    t.sendAll();
    t.hear(kRecordedWriteAnswer);
    t.expect(CommandResult::Ok);
    t.begin(Kind::ReadLive);
    const std::vector<Frame> sent = t.sendAll();
    TEST_ASSERT_EQUAL_HEX8(0x0b, sent[1][1]);
    // The calibration stays, only the checksum is another one.
    TEST_ASSERT_EQUAL_HEX8_ARRAY(kRecordedLiveRequest[1] + 2,
                                 sent[1].data() + 2, 5);
    TEST_ASSERT_EQUAL_HEX8(kRecordedLiveRequest[1][7] ^ 0x01, sent[1][7]);
}

void settings_that_look_like_a_command_are_never_sent() {
    uint8_t block[kBlockSize];

    for (size_t i = 0; i < kBlockSize; i++) {
        uint8_t settings[kSettingsSize];
        memcpy(settings, recordedSettings(), kSettingsSize);

        // From the third frame on, everything is settings.
        if (i < 16 || i + 3 >= kBlockStart + kSettingsSize) {
            continue;
        }

        uint8_t *place = settings + i - kBlockStart;
        place[0] = 0x55;
        place[1] = 0xaa;
        place[2] = 0xaa;
        TEST_ASSERT_EQUAL(i % 8 != 1, encodeBlock(settings, block));
    }

    const uint8_t zeros[kSettingsSize] = {};
    TEST_ASSERT_FALSE(encodeBlock(zeros, block));
}

void nobody_answers() {
    for (const Kind kind : {Kind::ReadSettings, Kind::ReadLive,
                            Kind::WriteSettings, Kind::Restart}) {
        Talk t;
        t.read();
        t.begin(kind);
        t.sendAll();
        t.expectNothing();
        t.wait(2 * kSecond);
        t.expect(CommandResult::NotAnswered);
    }
}

void a_frame_that_never_gets_onto_the_bus() {
    // The bus doesn't open.
    Talk t;
    t.read();
    t.begin(Kind::ReadSettings);
    t.wait(ControllerTalk::kOpenUs - 2000);
    TEST_ASSERT_TRUE(t.talk.busy());
    t.wait(3000);
    t.expect(CommandResult::NotSent);
    // Nobody confirms a frame in the middle of a write.
    t.begin(Kind::WriteSettings);
    Frame frame;
    t.send(frame);
    t.nowUs += ControllerTalk::kGapUs;
    uint8_t out[8];
    TEST_ASSERT_TRUE(t.talk.next(out, t.nowUs));
    t.wait(ControllerTalk::kFrameUs);
    t.expect(CommandResult::NotSent);
    // Nothing was stored, so only the silence has to pass.
    t.begin(Kind::Restart);
    TEST_ASSERT_EQUAL(0, t.sendAll().size());
    TEST_ASSERT_TRUE(t.talk.busy());
}

void a_lost_last_frame_of_a_write_is_no_no() {
    Talk t;
    t.read();
    t.begin(Kind::WriteSettings);
    Frame frame;

    for (int i = 0; i < 16; i++) {
        t.send(frame);
        t.nowUs += ControllerTalk::kGapUs;
    }

    uint8_t out[8];
    TEST_ASSERT_TRUE(t.talk.next(out, t.nowUs));
    t.talk.busClosed(t.nowUs);
    t.expect(CommandResult::NotAnswered);
}

void a_closed_bus_ends_it_only_after_it_began() {
    Talk t;
    t.talk.busClosed(t.nowUs);
    t.expectNothing();
    t.begin(Kind::ReadSettings);
    t.talk.busClosed(t.nowUs);
    t.expectNothing();
    Frame frame;
    TEST_ASSERT_TRUE(t.send(frame));
    t.talk.busClosed(t.nowUs);
    t.expect(CommandResult::NotAnswered);
}

void keeps_quiet_while_another_adapter_asks() {
    Talk t;
    t.read();
    t.hear(kRecordedLiveRequest[0], ControllerTalk::kRequestId);
    t.begin(Kind::ReadSettings);
    t.expect(CommandResult::OtherAdapter);
    t.nowUs += ControllerTalk::kOtherUs;
    // It may have stored something.
    t.begin(Kind::WriteSettings);
    t.expect(CommandResult::Busy);
    t.nowUs += ControllerTalk::kStoringUs;
    t.begin(Kind::WriteSettings);
    Frame frame;
    t.send(frame);
    t.hear(kRecordedLiveRequest[0], ControllerTalk::kRequestId);
    t.expect(CommandResult::OtherAdapter);
    uint8_t out[8];
    TEST_ASSERT_FALSE(t.talk.next(out, t.nowUs + kSecond));
}

void the_times_fit_the_controller() {
    // It waits for 0.5 s for the rest of a message.
    TEST_ASSERT_GREATER_THAN(500000, ControllerTalk::kQuietUs);
    // The usual blue adapter waits for 3 ms here.
    TEST_ASSERT_GREATER_OR_EQUAL(3000, ControllerTalk::kGapUs);
    TEST_ASSERT_LESS_THAN(20000, ControllerTalk::kGapUs);
    // Recorded: 14 ms for a write, 11 ms until it begins to send the settings, and 30 ms
    // for all of them. This leaves room for a busy bus.
    TEST_ASSERT_GREATER_OR_EQUAL(1000000, ControllerTalk::kWriteAnswerUs);
    TEST_ASSERT_GREATER_OR_EQUAL(200000, ControllerTalk::kAnswerUs);
    TEST_ASSERT_GREATER_OR_EQUAL(300000, ControllerTalk::kBlockUs);
    // The blue adapter asks again within a second.
    TEST_ASSERT_GREATER_THAN(1000000, ControllerTalk::kOtherUs);
    TEST_ASSERT_EQUAL(3500000, ControllerTalk::kStoringUs);
    // docs/protocol.md promises an answer within 5 s.
    TEST_ASSERT_LESS_THAN(5000000,
                          ControllerTalk::kQuietUs + ControllerTalk::kOpenUs +
                              ControllerTalk::kMessageUs +
                              ControllerTalk::kWriteAnswerUs);
}

// The controller would take the next message as the rest of this one, and use what is
// in it as its calibration.
void a_live_request_without_an_answer_is_followed_by_silence() {
    for (const Kind next : {Kind::ReadSettings, Kind::ReadLive,
                            Kind::WriteSettings, Kind::Restart}) {
        Talk t;
        t.read();
        t.begin(Kind::ReadLive);
        t.sendAll();
        t.wait(ControllerTalk::kAnswerUs);
        t.expect(CommandResult::NotAnswered);
        t.begin(next);
        t.wait(600000);
        Frame frame;
        TEST_ASSERT_FALSE(t.send(frame));
        t.wait(210000);
        TEST_ASSERT_TRUE(t.send(frame));
    }

    // Also when the second frame didn't get onto the bus
    Talk t;
    t.read();
    t.begin(Kind::ReadLive);
    Frame frame;
    TEST_ASSERT_TRUE(t.send(frame));
    uint8_t out[8];
    TEST_ASSERT_TRUE(t.talk.next(out, t.nowUs));
    t.talk.notSent(t.nowUs);
    t.expect(CommandResult::NotSent);
    t.begin(Kind::ReadSettings);
    t.wait(600000);
    TEST_ASSERT_FALSE(t.send(frame));
}

void a_disturbed_read_says_who_disturbed() {
    Talk t;
    t.begin(Kind::ReadSettings);
    t.sendAll();
    t.hear(kRecordedLiveRequest[0], ControllerTalk::kRequestId);
    t.expect(CommandResult::OtherAdapter);
}

void a_refusal_before_the_write_is_about_something_else() {
    Talk t;
    t.read();
    t.begin(Kind::WriteSettings);
    t.hear({0xaa, 0, 0, 0, 0, 0, 0, 0});
    t.expectNothing();
    TEST_ASSERT_EQUAL(17, t.sendAll().size());
    t.hear(kRecordedWriteAnswer);
    t.expect(CommandResult::Ok);
}

void half_of_an_answer_is_none() {
    Talk t;
    t.begin(Kind::ReadSettings);
    t.sendAll();
    // Later than the first frame may take, but not later than all of them
    t.wait(ControllerTalk::kAnswerUs * 2 / 3);
    t.hear(kRecordedRead[0]);
    t.wait(ControllerTalk::kAnswerUs * 2 / 3);
    t.expectNothing();
    t.wait(ControllerTalk::kBlockUs);
    t.expect(CommandResult::Damaged);
}

void a_disturbed_write_that_was_complete_is_unknown() {
    Talk t;
    t.read();
    t.begin(Kind::WriteSettings);
    TEST_ASSERT_EQUAL(17, t.sendAll().size());
    t.hear(kRecordedLiveRequest[0], ControllerTalk::kRequestId);
    t.expect(CommandResult::NotAnswered);
    t.nowUs += ControllerTalk::kStoringUs - 1000;
    t.begin(Kind::Restart);
    t.expect(CommandResult::Busy);
    // Nobody knows its weak flux calibration now.
    t.begin(Kind::ReadLive);
    t.expect(CommandResult::ReadFirst);
    t.read();
    t.nowUs += 1000;
    t.begin(Kind::Restart);
    TEST_ASSERT_EQUAL(1, t.sendAll().size());
    t.hear(kRecordedLiveRequest[0], ControllerTalk::kRequestId);
    t.expect(CommandResult::NotAnswered);
}

void a_slow_write_ends_before_the_controller_forgets_it() {
    Talk t;
    t.read();
    t.begin(Kind::WriteSettings);
    const uint64_t start = t.nowUs;
    uint8_t out[8];

    while (t.talk.busy()) {
        if (t.talk.next(out, t.nowUs)) {
            t.wait(100000);
            t.talk.sent(t.nowUs);
        }

        t.wait(1000);
    }

    t.expect(CommandResult::NotSent);
    TEST_ASSERT_LESS_THAN(ControllerTalk::kMessageUs + 110000, t.nowUs - start);
}

void a_request_that_waits_can_be_cancelled() {
    Talk t;
    t.talk.cancel(t.nowUs);
    t.expectNothing();
    t.begin(Kind::ReadSettings);
    t.talk.cancel(t.nowUs);
    t.expect(CommandResult::NotSent);
    // It didn't begin, so nothing has to be quiet.
    t.read();
    t.begin(Kind::WriteSettings);
    t.talk.cancel(t.nowUs);
    t.expect(CommandResult::NotSent);
    t.read();
    t.begin(Kind::WriteSettings);
    Frame frame;
    TEST_ASSERT_TRUE(t.send(frame));
    t.talk.cancel(t.nowUs);
    t.expectNothing();
}

void every_kind_of_live_values_is_asked_for() {
    for (const uint8_t kind : {0x08, 0x10}) {
        Talk t;
        t.read();
        ControllerRequest request;
        request.kind = Kind::ReadLive;
        request.client = kClient;
        request.liveKind = kind;
        t.talk.begin(request, t.nowUs);
        const std::vector<Frame> sent = t.sendAll();
        TEST_ASSERT_EQUAL(2, sent.size());
        TEST_ASSERT_EQUAL_HEX8(kind, sent[1][0]);
        TEST_ASSERT_EQUAL_HEX8_ARRAY(kRecordedLiveRequest[1] + 1,
                                     sent[1].data() + 1, 6);
        TEST_ASSERT_EQUAL_HEX8(kRecordedLiveRequest[1][7] ^ kind, sent[1][7]);
    }
}

void a_calibration_that_can_not_be_right_is_not_used() {
    struct {
        int current;
        int voltage;
        bool isRight;
    } cases[] = {{5, 300, true},     {3000, 6000, true}, {4, 1490, false},
                 {3001, 1490, false}, {81, 299, false},   {81, 6001, false}};

    for (const auto &x : cases) {
        Talk t;
        uint8_t settings[kSettingsSize];
        memcpy(settings, recordedSettings(), kSettingsSize);
        settings[112] = x.current & 0xff;
        settings[113] = x.current >> 8;
        settings[114] = x.voltage & 0xff;
        settings[115] = x.voltage >> 8;
        uint8_t block[kBlockSize];
        TEST_ASSERT_TRUE(encodeBlock(settings, block));
        t.begin(Kind::ReadSettings);
        t.sendAll();

        for (int i = 0; i < 17; i++) {
            uint8_t frame[8];
            memcpy(frame, block + i * 8, 8);
            t.hear(frame);
        }

        t.expect(CommandResult::Ok);
        t.begin(Kind::ReadLive);
        TEST_ASSERT_EQUAL(x.isRight ? 2 : 0, t.sendAll().size());
    }
}

void nothing_is_left_of_the_message_before() {
    Talk t;
    t.read();
    t.begin(Kind::WriteSettings);
    t.sendAll();
    t.hear(kRecordedWriteAnswer);
    t.expect(CommandResult::Ok);
    t.begin(Kind::ReadSettings);
    const std::vector<Frame> sent = t.sendAll();
    TEST_ASSERT_EQUAL(1, sent.size());
    expectFrame({0x0a, 0x55, 0xaa, 0xaa, 0, 0, 0, 0}, sent[0]);
}

void an_answer_to_something_else_is_none() {
    // Before it was asked
    Talk t;
    t.begin(Kind::ReadSettings);

    for (const auto &frame : kRecordedRead) {
        t.hear(frame);
    }

    t.expectNothing();
    t.sendAll();
    t.wait(kSecond);
    t.expect(CommandResult::NotAnswered);
    // Live values are no settings, and the other way around.
    t.begin(Kind::ReadSettings);
    t.sendAll();
    t.hear(kRecordedLiveAnswer[0]);
    t.wait(kSecond);
    t.expect(CommandResult::NotAnswered);
    t.read();
    t.begin(Kind::ReadLive);
    t.sendAll();
    t.hear(kRecordedRead[0]);
    t.wait(kSecond);
    t.expect(CommandResult::NotAnswered);
    t.begin(Kind::Restart);
    t.wait(kSecond);
    Frame frame;
    TEST_ASSERT_TRUE(t.send(frame));
    t.hear(kRecordedWriteAnswer);
    t.hear({0x02, 0xaa, 0, 0, 0, 0, 0, 0});
    t.expectNothing();
    t.wait(kSecond);
    t.expect(CommandResult::NotAnswered);
}

void other_frames_are_no_answers() {
    Talk t;
    t.begin(Kind::ReadSettings);
    t.sendAll();
    CanFrame frame;
    frame.id = ControllerTalk::kAnswerId;
    frame.dlc = 8;
    memcpy(frame.data, kRecordedRead[0], 8);
    CanFrame wrong = frame;
    wrong.extended = true;
    t.talk.received(wrong, t.nowUs);
    wrong = frame;
    wrong.remote = true;
    t.talk.received(wrong, t.nowUs);
    wrong = frame;
    wrong.dlc = 7;
    t.talk.received(wrong, t.nowUs);
    wrong = frame;
    wrong.id = 0x3fc;
    t.talk.received(wrong, t.nowUs);
    t.wait(kSecond);
    t.expect(CommandResult::NotAnswered);
}

void crc_is_the_usual_one() {
    TEST_ASSERT_EQUAL_HEX16(0x31c3,
                            crc16(reinterpret_cast<const uint8_t *>("123456789"), 9));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(reads_the_recorded_settings);
    RUN_TEST(damaged_settings_are_never_used);
    RUN_TEST(live_data_is_as_recorded);
    RUN_TEST(the_calibration_is_only_from_this_client_and_controller);
    RUN_TEST(a_calibration_of_zeros_is_never_sent);
    RUN_TEST(writes_what_was_recorded);
    RUN_TEST(pauses_after_the_first_frame_of_a_write);
    RUN_TEST(a_frame_waits_for_the_one_before);
    RUN_TEST(a_refused_write_is_reported_and_followed_by_silence);
    RUN_TEST(an_early_yes_is_not_believed);
    RUN_TEST(an_answer_can_overtake);
    RUN_TEST(nothing_restarts_or_writes_while_it_stores);
    RUN_TEST(a_new_weak_flux_is_used_after_a_write);
    RUN_TEST(settings_that_look_like_a_command_are_never_sent);
    RUN_TEST(nobody_answers);
    RUN_TEST(a_frame_that_never_gets_onto_the_bus);
    RUN_TEST(a_lost_last_frame_of_a_write_is_no_no);
    RUN_TEST(a_closed_bus_ends_it_only_after_it_began);
    RUN_TEST(keeps_quiet_while_another_adapter_asks);
    RUN_TEST(the_times_fit_the_controller);
    RUN_TEST(a_live_request_without_an_answer_is_followed_by_silence);
    RUN_TEST(a_disturbed_read_says_who_disturbed);
    RUN_TEST(a_refusal_before_the_write_is_about_something_else);
    RUN_TEST(half_of_an_answer_is_none);
    RUN_TEST(a_disturbed_write_that_was_complete_is_unknown);
    RUN_TEST(a_slow_write_ends_before_the_controller_forgets_it);
    RUN_TEST(a_request_that_waits_can_be_cancelled);
    RUN_TEST(every_kind_of_live_values_is_asked_for);
    RUN_TEST(a_calibration_that_can_not_be_right_is_not_used);
    RUN_TEST(nothing_is_left_of_the_message_before);
    RUN_TEST(an_answer_to_something_else_is_none);
    RUN_TEST(other_frames_are_no_answers);
    RUN_TEST(crc_is_the_usual_one);
    return UNITY_END();
}
