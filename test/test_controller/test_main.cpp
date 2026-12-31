#include <unity.h>

#include <cstring>
#include <vector>

#include "../recorded.h"
#include "controller_talk.h"

namespace {

using Kind = ControllerRequest::Kind;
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
        begin(Kind::Read, client);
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
    t.begin(Kind::Read);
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
    TEST_ASSERT_TRUE(answer.kind == Kind::Read);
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
            t.begin(Kind::Read);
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
            t.begin(Kind::Live);
            t.expect(CommandResult::ReadFirst);
        }
    }

    // Zeros have a right checksum.
    Talk t;
    t.begin(Kind::Read);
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
    t.begin(Kind::Live);
    t.expect(CommandResult::ReadFirst);
    t.read();
    t.begin(Kind::Live);
    const std::vector<Frame> sent = t.sendAll();
    TEST_ASSERT_EQUAL(2, sent.size());
    expectFrame(kRecordedLiveRequest[0], sent[0]);
    expectFrame(kRecordedLiveRequest[1], sent[1]);
    TEST_ASSERT_FALSE(t.talk.changesController());

    for (const auto &frame : kRecordedLiveAnswer) {
        t.expectNothing();
        t.hear(frame);
    }

    const ControllerAnswer answer = t.expect(CommandResult::Ok);
    TEST_ASSERT_TRUE(answer.kind == Kind::Live);
    TEST_ASSERT_EQUAL(17, answer.size);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(kRecordedLiveAnswer[0] + 7, answer.data, 17);
}

void the_calibration_is_only_from_this_client_and_controller() {
    Talk t;
    t.read();
    t.begin(Kind::Live, kClient + 1);
    t.expect(CommandResult::ReadFirst);
    t.begin(Kind::Write, kClient + 1);
    t.expect(CommandResult::ReadFirst);
    // Nor when the first one is back
    t.begin(Kind::Live);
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
    t.begin(Kind::Read);
    t.sendAll();

    for (int i = 0; i < 17; i++) {
        uint8_t frame[8];
        memcpy(frame, block + i * 8, 8);
        t.hear(frame);
    }

    // The settings are right, so they can be shown.
    t.expect(CommandResult::Ok);
    t.begin(Kind::Live);
    t.expect(CommandResult::ReadFirst);
}

void writes_what_was_recorded() {
    Talk t;
    t.read();
    ControllerRequest request;
    request.kind = Kind::Write;
    request.client = kClient;
    memcpy(request.settings, recordedSettings(), kSettingsSize);
    request.settings[0] = kRecordedWriteFirst;
    request.settings[kRecordedWriteAt] = kRecordedWriteValue;
    // Another controller's. It must not replace the one that was read.
    memset(request.settings + kCalibrationAt, 0x77, kCalibrationSize);
    t.talk.begin(request, t.nowUs);
    TEST_ASSERT_TRUE(t.talk.changesController());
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
    TEST_ASSERT_TRUE(t.expect(CommandResult::Ok).kind == Kind::Write);
}

void pauses_after_the_first_frame_of_a_write() {
    Talk t;
    t.read();
    t.begin(Kind::Write);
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
    t.begin(Kind::Live);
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
        t.begin(Kind::Write);
        Frame frame;

        for (int i = 0; i < frames; i++) {
            t.nowUs += ControllerTalk::kGapUs;
            TEST_ASSERT_TRUE(t.send(frame));
        }

        t.hear({0xaa, 0, 0, 0, 0, 0, 0, 0});
        t.expect(CommandResult::Refused);
        t.begin(Kind::Read);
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
    t.begin(Kind::Write);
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
    t.begin(Kind::Read);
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
        t.begin(Kind::Write);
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
        t.begin(Kind::Write);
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
    request.kind = Kind::Write;
    request.client = kClient;
    memcpy(request.settings, recordedSettings(), kSettingsSize);
    request.settings[kWeakFluxAt] = 0x0b;
    t.talk.begin(request, t.nowUs);
    t.sendAll();
    t.hear(kRecordedWriteAnswer);
    t.expect(CommandResult::Ok);
    t.begin(Kind::Live);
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
    for (const Kind kind : {Kind::Read, Kind::Live, Kind::Write, Kind::Restart}) {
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
    t.begin(Kind::Read);
    t.wait(ControllerTalk::kOpenUs - 2000);
    TEST_ASSERT_TRUE(t.talk.busy());
    t.wait(3000);
    t.expect(CommandResult::NotSent);
    // Nobody confirms a frame in the middle of a write.
    t.begin(Kind::Write);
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
    t.begin(Kind::Write);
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
    t.begin(Kind::Read);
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
    t.begin(Kind::Read);
    t.expect(CommandResult::OtherAdapter);
    t.nowUs += ControllerTalk::kOtherUs;
    t.begin(Kind::Write);
    Frame frame;
    t.send(frame);
    t.hear(kRecordedLiveRequest[0], ControllerTalk::kRequestId);
    t.expect(CommandResult::OtherAdapter);
    uint8_t out[8];
    TEST_ASSERT_FALSE(t.talk.next(out, t.nowUs + kSecond));
}

void other_frames_are_no_answers() {
    Talk t;
    t.begin(Kind::Read);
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
    RUN_TEST(other_frames_are_no_answers);
    RUN_TEST(crc_is_the_usual_one);
    return UNITY_END();
}
