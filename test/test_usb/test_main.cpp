#include <unity.h>

#include <deque>
#include <string>
#include <vector>

#include "crc16.h"
#include "slcan.h"
#include "usb_link.h"
#include "version.h"

namespace {

constexpr uint64_t kSecond = 1000000;

struct Port : UsbPort {
    std::deque<char> input;
    std::string output;
    size_t free = 4096;

    int read() override {
        if (input.empty()) {
            return -1;
        }

        const auto byte = static_cast<uint8_t>(input.front());
        input.pop_front();

        return byte;
    }
    size_t room() override { return free; }
    void write(const char *data, size_t size) override { output.append(data, size); }
};

struct Fixture {
    Port port;
    UsbLink usb{port};
    uint64_t nowUs = kSecond;

    // Returns the last line for others, or "".
    std::string type(const std::string &text) {
        port.input.insert(port.input.end(), text.begin(), text.end());
        std::string found;

        while (const char *line = usb.takeLine(nowUs)) {
            found = line;
        }

        return found;
    }
    std::string output() {
        std::string text;
        text.swap(port.output);

        return text;
    }
    void connect() {
        // As in docs/protocol.md
        type("\r!H01020304461E\r");
        TEST_ASSERT_EQUAL_STRING("\r!G01020304BF7B\r", output().c_str());
    }
};

}  // namespace

void setUp() {}
void tearDown() {}

void greets_with_the_same_number() {
    Fixture f;
    TEST_ASSERT_EQUAL_UINT32(0, f.usb.client());
    f.connect();
    const uint32_t first = f.usb.client();
    TEST_ASSERT_TRUE(first >= UsbLink::kFirstClient);
    f.connect();
    TEST_ASSERT_NOT_EQUAL(first, f.usb.client());
}

void sends_what_bluetooth_sends() {
    Fixture f;
    f.connect();
    f.type("!C01BE48\r");
    ClientLink::RawCommand command;
    TEST_ASSERT_TRUE(f.usb.takeCommand(command));
    TEST_ASSERT_EQUAL_UINT32(f.usb.client(), command.client);
    TEST_ASSERT_EQUAL(1, command.length);
    TEST_ASSERT_EQUAL_HEX8(1, command.data[0]);
    TEST_ASSERT_FALSE(f.usb.takeCommand(command));

    const uint8_t data[] = {0x84, 0x00};
    TEST_ASSERT_TRUE(f.usb.answer(data, 2));
    TEST_ASSERT_EQUAL_STRING("\r!A8400C1FD\r", f.output().c_str());
    TEST_ASSERT_TRUE(f.usb.sendFrames(data, 2));
    TEST_ASSERT_EQUAL_STRING("\r!F84005178\r", f.output().c_str());
}

void takes_one_command_at_a_time() {
    Fixture f;
    f.connect();
    // Both in one piece, as USB can bring them
    f.type("!C01BE48\r!C041B18\r");
    ClientLink::RawCommand command;
    TEST_ASSERT_TRUE(f.usb.takeCommand(command));
    TEST_ASSERT_EQUAL_HEX8(1, command.data[0]);
    TEST_ASSERT_FALSE(f.usb.takeCommand(command));
    f.type("");
    TEST_ASSERT_TRUE(f.usb.takeCommand(command));
    TEST_ASSERT_EQUAL_HEX8(4, command.data[0]);
}

void ignores_damaged_lines() {
    Fixture f;
    f.connect();
    for (const char *line : {"!C01BE49\r", "!C01\r", "!\r", "!C\r", "!C01BE4\r", "!CG1BE48\r",
                             "!C01be48\r", "!D01BE48\r"}) {
        f.type(line);
        ClientLink::RawCommand command;
        TEST_ASSERT_FALSE_MESSAGE(f.usb.takeCommand(command), line);
    }

    // Longer than any line can be, also when the end of it looks right
    f.type(std::string(5000, 'F') + "!C01BE48\r");
    ClientLink::RawCommand command;
    TEST_ASSERT_FALSE(f.usb.takeCommand(command));
    // Also when only the first part of it fits
    f.type("!C01BE48" + std::string(5000, ' ') + "\r");
    TEST_ASSERT_FALSE(f.usb.takeCommand(command));
    const std::string longest(2 * (kMaxCommandSize + 1), '0');
    f.type("!C" + longest + "2416" + "FF\r");
    TEST_ASSERT_FALSE(f.usb.takeCommand(command));
    f.type("!C01BE48\r");
    TEST_ASSERT_TRUE(f.usb.takeCommand(command));
    TEST_ASSERT_EQUAL_STRING("", f.output().c_str());
}

// A terminal can send back everything that it gets.
void an_echo_is_no_client() {
    Fixture f;
    f.type("\r!H01020304461E\r");
    const uint32_t client = f.usb.client();
    const uint8_t data[kStatusSize] = {};

    for (int i = 0; i < 5; i++) {
        f.nowUs += kSecond;
        f.usb.publishStatus(data);
        f.usb.answer(data, 2);
        f.usb.sendFrames(data, 20);
        TEST_ASSERT_EQUAL_STRING("", f.type(f.output()).c_str());
        TEST_ASSERT_EQUAL_UINT32(client, f.usb.client());
    }

    f.nowUs += 1;
    f.type("");
    TEST_ASSERT_EQUAL_UINT32(0, f.usb.client());
    f.type("!KAFF9\r");
    f.type(f.output());
    TEST_ASSERT_EQUAL_STRING("", f.output().c_str());
}

// It has to arrive as one that is too long, like over Bluetooth.
void keeps_a_command_that_is_one_byte_too_long() {
    Fixture f;
    f.connect();
    const std::string zeros(2 * (kMaxCommandSize + 1), '0');
    std::vector<uint8_t> message(1 + kMaxCommandSize + 1);
    message[0] = 'C';
    const uint16_t sum = crc16(message.data(), message.size());
    char checksum[6];
    snprintf(checksum, sizeof(checksum), "%02X%02X\r", sum & 0xff, sum >> 8);
    f.type("!C" + zeros + checksum);
    ClientLink::RawCommand command;
    TEST_ASSERT_TRUE(f.usb.takeCommand(command));
    TEST_ASSERT_EQUAL(kMaxCommandSize + 1, command.length);
    f.type("!C00" + zeros + checksum);
    TEST_ASSERT_FALSE(f.usb.takeCommand(command));
}

void ends_when_the_program_is_silent() {
    Fixture f;
    f.connect();

    for (int i = 0; i < 20; i++) {
        f.nowUs += UsbLink::kPatienceUs;
        f.type("!KAFF9\r");
        TEST_ASSERT_NOT_EQUAL(0, f.usb.client());
    }

    f.nowUs += UsbLink::kPatienceUs + 1;
    f.type("");
    TEST_ASSERT_EQUAL_UINT32(0, f.usb.client());
    TEST_ASSERT_EQUAL_STRING("", f.output().c_str());
    // A page that slept learns it, and nothing of it is done.
    f.type("!C01BE48\r");
    ClientLink::RawCommand command;
    TEST_ASSERT_FALSE(f.usb.takeCommand(command));
    TEST_ASSERT_EQUAL_STRING("\r!XFDDB\r", f.output().c_str());
}

void says_goodbye() {
    Fixture f;
    f.connect();
    f.usb.disconnect();
    TEST_ASSERT_EQUAL_UINT32(0, f.usb.client());
    f.type("");
    TEST_ASSERT_EQUAL_STRING("\r!XFDDB\r", f.output().c_str());
    f.usb.disconnect();
    f.type("");
    TEST_ASSERT_EQUAL_STRING("", f.output().c_str());

    f.connect();
    f.type("!B8668\r");
    TEST_ASSERT_EQUAL_UINT32(0, f.usb.client());
    TEST_ASSERT_EQUAL_STRING("", f.output().c_str());
}

void writes_only_what_fits() {
    Fixture f;
    f.port.free = 10;
    f.type("\r!H01020304461E\r");
    TEST_ASSERT_EQUAL_STRING("", f.output().c_str());
    // Nothing comes before the greeting.
    const uint8_t status[kStatusSize] = {};
    f.port.free = 4096;
    f.usb.publishStatus(status);
    TEST_ASSERT_FALSE(f.usb.sendFrames(status, kStatusSize));
    TEST_ASSERT_EQUAL_STRING("", f.output().c_str());
    f.type("");
    TEST_ASSERT_EQUAL_STRING("\r!G01020304BF7B\r", f.output().c_str());

    // Frames leave room for every answer.
    uint8_t data[ClientLink::kMaxPacketSize] = {};
    const size_t reserved = 512;
    const size_t answer = 2 * kVersionAnswerSize + 8;
    TEST_ASSERT_LESS_THAN(reserved, answer);
    f.port.free = 2 * sizeof(data) + 8 + reserved - 1;
    TEST_ASSERT_FALSE(f.usb.sendFrames(data, sizeof(data)));
    f.port.free += 1;
    TEST_ASSERT_TRUE(f.usb.sendFrames(data, sizeof(data)));
    f.output();
    f.port.free = answer;
    TEST_ASSERT_TRUE(f.usb.answer(data, kVersionAnswerSize));
    TEST_ASSERT_EQUAL(answer, f.output().size());
    f.port.free = answer - 1;
    TEST_ASSERT_FALSE(f.usb.answer(data, kVersionAnswerSize));
}

void leaves_other_lines_to_others() {
    Fixture f;
    TEST_ASSERT_EQUAL_STRING("S5", f.type("\r\r\rS5\r").c_str());
    TEST_ASSERT_EQUAL_STRING("V", f.type("V\r\n").c_str());
    TEST_ASSERT_EQUAL_STRING("", f.type("V").c_str());
    TEST_ASSERT_EQUAL_STRING("V", f.type("\n").c_str());
}

void knows_the_slcan_commands() {
    using Kind = SlcanCommand::Kind;
    const struct {
        const char *line;
        Kind kind;
        uint16_t kbit;
    } known[] = {
        {"S4", Kind::SetBitrate, 125}, {"S5", Kind::SetBitrate, 250},
        {"S6", Kind::SetBitrate, 500}, {"S8", Kind::SetBitrate, 1000},
        {"S9", Kind::SetBitrate, 83},  {"S7", Kind::SetBitrate, 0},
        {"S55", Kind::SetBitrate, 0},  {"sC03A", Kind::SetBitrate, 0},
        {"S0", Kind::SetBitrate, 10},  {"S1", Kind::SetBitrate, 20},
        {"S2", Kind::SetBitrate, 50},  {"S3", Kind::SetBitrate, 100},
        {"O", Kind::Open, 0},          {"L", Kind::Listen, 0},
        {"M0", Kind::SetSilent, 0},    {"M1", Kind::SetSilent, 0},
        {"C", Kind::Close, 0},         {"V", Kind::Version, 0},
        {"N", Kind::SerialNumber, 0},  {"F", Kind::Flags, 0},
        {"Z0", Kind::Timestamps, 0},   {"Z1", Kind::Timestamps, 0},
    };

    for (const auto &item : known) {
        const SlcanCommand command = parseSlcan(item.line);
        TEST_ASSERT_TRUE_MESSAGE(command.kind == item.kind, item.line);
        TEST_ASSERT_EQUAL_UINT16(item.kbit, command.bitrateKbit);
    }

    TEST_ASSERT_TRUE(parseSlcan("Z1").on);
    TEST_ASSERT_FALSE(parseSlcan("Z0").on);
    TEST_ASSERT_TRUE(parseSlcan("M1").on);
    TEST_ASSERT_FALSE(parseSlcan("M0").on);

    for (const char *line :
         {"", "M00000000", "M2", "OS", "o", "Z2", "AT"}) {
        TEST_ASSERT_TRUE_MESSAGE(parseSlcan(line).kind == Kind::Unknown, line);
    }
}

void reads_slcan_frames() {
    // The same that it writes
    for (const char *line :
         {"t0000", "t7FF80123456789ABCDEF", "t12331122FF", "T1FFFFFFF2AB01", "T000001230",
          "r1230", "r7FF8", "R1FFFFFFF8"}) {
        const SlcanCommand command = parseSlcan(line);
        TEST_ASSERT_TRUE_MESSAGE(command.kind == SlcanCommand::Kind::Send, line);
        char out[kSlcanLineSize];
        TEST_ASSERT_EQUAL_STRING((std::string(line) + "\r").c_str(),
                                 std::string(out, formatSlcan(command.frame, false, out)).c_str());
    }

    // SavvyCAN's way for 29 bits
    const CanFrame marked = parseSlcan("T800001230").frame;
    TEST_ASSERT_TRUE(marked.extended);
    TEST_ASSERT_EQUAL_HEX32(0x123, marked.id);
    TEST_ASSERT_EQUAL_HEX8(0xab, parseSlcan("t1231aB").frame.data[0]);

    // Too short, too long, no digit, or a value that CAN doesn't have
    for (const char *line :
         {"t", "t1", "t123", "t12", "t8000", "tFFF0", "t1239112233445566778899", "t12381122",
          "t123111223344", "t12311", "t1231122", "t12g0", "t123x", "t1231g1", "t123 0", "T1230",
          "r12311", "r1239", "R1230", "T0000012", "t-120"}) {
        TEST_ASSERT_TRUE_MESSAGE(parseSlcan(line).kind == SlcanCommand::Kind::Unknown, line);
    }
}

void slcan_frames() {
    char line[kSlcanLineSize];
    const auto format = [&](const CanFrame &frame, bool withTime) {
        return std::string(line, formatSlcan(frame, withTime, line));
    };
    CanFrame frame;
    frame.id = 0x3f;
    frame.dlc = 2;
    frame.data[0] = 0x01;
    frame.data[1] = 0xab;
    TEST_ASSERT_EQUAL_STRING("t03F201AB\r", format(frame, false).c_str());
    frame.timeUs = 61234567;
    TEST_ASSERT_EQUAL_STRING("t03F201AB04D2\r", format(frame, true).c_str());
    frame.remote = true;
    TEST_ASSERT_EQUAL_STRING("r03F2\r", format(frame, false).c_str());
    frame.extended = true;
    TEST_ASSERT_EQUAL_STRING("R0000003F2\r", format(frame, false).c_str());
    // The longest line there can be
    frame = CanFrame();
    frame.extended = true;
    frame.id = 0x1fffffff;
    frame.dlc = 15;
    frame.timeUs = 59999999;
    const std::string longest = format(frame, true);
    TEST_ASSERT_EQUAL_STRING("T1FFFFFFF80000000000000000EA5F\r", longest.c_str());
    TEST_ASSERT_LESS_THAN(kSlcanLineSize, longest.size());
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(greets_with_the_same_number);
    RUN_TEST(sends_what_bluetooth_sends);
    RUN_TEST(takes_one_command_at_a_time);
    RUN_TEST(ignores_damaged_lines);
    RUN_TEST(an_echo_is_no_client);
    RUN_TEST(keeps_a_command_that_is_one_byte_too_long);
    RUN_TEST(ends_when_the_program_is_silent);
    RUN_TEST(says_goodbye);
    RUN_TEST(writes_only_what_fits);
    RUN_TEST(leaves_other_lines_to_others);
    RUN_TEST(knows_the_slcan_commands);
    RUN_TEST(reads_slcan_frames);
    RUN_TEST(slcan_frames);
    return UNITY_END();
}
