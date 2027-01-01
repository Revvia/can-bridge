#include <unity.h>

#include <algorithm>
#include <initializer_list>
#include <string>

#include "crc16.h"
#include "device.h"

// What a program on the other end of the USB cable does. Everything runs in one
// process, as on the device, so setUp() ends what the last test began.

namespace {

using Bytes = std::vector<uint8_t>;

std::string line(char kind, const Bytes &content) {
    Bytes message = {static_cast<uint8_t>(kind)};
    message.insert(message.end(), content.begin(), content.end());
    const uint16_t sum = crc16(message.data(), message.size());
    message.push_back(sum & 0xff);
    message.push_back(sum >> 8);
    std::string text = {'!', kind};

    for (size_t i = 1; i < message.size(); i++) {
        char hex[3];
        snprintf(hex, sizeof(hex), "%02X", message[i]);
        text += hex;
    }

    return text + "\r";
}

void type(const std::string &text) {
    computer.input.insert(computer.input.end(), text.begin(), text.end());
}

void run(uint32_t ms) {
    const uint64_t end = hardware.nowUs + ms * 1000ULL;

    while (hardware.nowUs < end) {
        loop();
    }
}

std::string output() {
    std::string text;
    text.swap(computer.output);

    return text;
}

// The content of the lines of this kind, and only those
std::vector<Bytes> linesOf(char kind, const std::string &text) {
    std::vector<Bytes> found;
    size_t start = 0;

    while (start < text.size()) {
        const size_t end = text.find('\r', start);

        if (end == std::string::npos) {
            break;
        }

        const std::string one = text.substr(start, end - start);
        start = end + 1;

        if (one.size() < 6 || one[0] != '!' || one[1] != kind) {
            continue;
        }

        Bytes content;

        for (size_t i = 2; i + 4 < one.size(); i += 2) {
            content.push_back(std::stoi(one.substr(i, 2), nullptr, 16));
        }

        TEST_ASSERT_EQUAL_STRING(line(kind, content).c_str(), (one + "\r").c_str());
        found.push_back(content);
    }

    return found;
}

void greet() {
    type("\r" + line('H', {1, 2, 3, 4}));
    run(10);
    TEST_ASSERT_EQUAL(1, linesOf('G', output()).size());
}

// The answers over USB to one command
std::vector<Bytes> ask(const Bytes &command, uint32_t ms = 20) {
    output();
    type(line('C', command));
    run(ms);

    return linesOf('A', output());
}

void expectAnswer(const Bytes &expected, const std::vector<Bytes> &answers) {
    TEST_ASSERT_EQUAL(1, answers.size());
    TEST_ASSERT_EQUAL(expected.size(), answers[0].size());
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected.data(), answers[0].data(), expected.size());
}

void expectPhoneAnswer(const Bytes &command, const Bytes &expected) {
    ClientLink::RawCommand raw = {};
    raw.client = phone.client;
    raw.length = command.size();
    memcpy(raw.data, command.data(), command.size());
    phone.answers.clear();
    phone.commands.push_back(raw);
    run(20);
    expectAnswer(expected, phone.answers);
}

void keepAlive(uint32_t ms) {
    for (uint32_t i = 0; i < ms; i += 1000) {
        type(line('K', {}));
        run(1000);
    }
}

void allowSending() { expectAnswer({0x86, 0}, ask({0x06, 1})); }

// One frame with the ID 123
const Bytes kSend = {0x14, 0, 1, 0x23, 1, 0x77};

// Only the CAN hardware itself decides whether something can be sent.
void expectSilent() {
    run(20);
    TEST_ASSERT_FALSE(clientMaySend);
    TEST_ASSERT_TRUE(can.stats().silent);
    TEST_ASSERT_FALSE(can.stats().normalMode);
}

// What a client has to ask to record only the ID 7FF, which nothing sends
const Bytes kFilter[] = {{0x08, 0}, {0x09, 0, 0xff, 7, 0, 0, 0xff, 7, 0, 0}, {0x0a, 1}};

size_t count(const std::string &text, char wanted) {
    return std::count(text.begin(), text.end(), wanted);
}

}  // namespace

void setUp() {
    static bool started = false;

    if (!started) {
        startDevice();
        started = true;
    }

    computer = FakeComputer();
    // Everybody left.
    type("\rC\rM0\rS5\r" + line('B', {}));
    phone = FakePhone();
    hardware.traffic = true;
    hardware.confirms = true;
    hardware.sendUs = 0;
    hardware.busKbit = 250;
    run(100);
    can.setFilter(IdFilter());
    can.setBitrate(250);
    run(1000);
    hardware.sent.clear();
    output();
}

void tearDown() { TEST_ASSERT_FALSE(computer.overflowed); }

void the_first_one_uses_it() {
    phone.client = 7;
    run(10);
    greet();
    expectAnswer({0x83, 17}, ask({0x03, 0}));
    expectPhoneAnswer({0x04}, {0x84, 0});
    run(1100);
    TEST_ASSERT_EQUAL_HEX8(0x00, phone.status[1] & 0x80);
    const auto status = linesOf('S', output());
    TEST_ASSERT_EQUAL_HEX8(0x80, status.back()[1] & 0x80);

    // When it leaves, the other one can use it.
    phone.client = 0;
    run(10);
    expectAnswer({0x84, 0}, ask({0x04}));
    phone.client = 8;
    expectPhoneAnswer({0x04}, {0x84, 17});
    run(1100);
    TEST_ASSERT_EQUAL_HEX8(0x80, phone.status[1] & 0x80);
}

// Both can come between two rounds of the loop.
void a_command_right_after_hello() {
    type("\r" + line('H', {1, 2, 3, 4}) + line('C', {0x04}) + line('C', {0x05}));
    run(20);
    const std::string text = output();
    TEST_ASSERT_EQUAL(1, linesOf('G', text).size());
    TEST_ASSERT_EQUAL(2, linesOf('A', text).size());
}

void nothing_goes_on_with_the_next_client() {
    greet();
    allowSending();
    ask({0x03, 0});
    ask(kFilter[0]);
    TEST_ASSERT_TRUE(can.stats().normalMode);
    type(line('B', {}));
    expectSilent();
    TEST_ASSERT_FALSE(stream.active());
    greet();
    expectAnswer({0x89, 8}, ask(kFilter[1]));
    expectAnswer({0x94, 6}, ask(kSend));
    // Also without a goodbye
    allowSending();
    greet();
    expectAnswer({0x94, 6}, ask(kSend));
}

void ends_when_the_program_is_gone() {
    greet();
    allowSending();
    ask({0x03, 0});
    run(5100);
    TEST_ASSERT_EQUAL_UINT32(0, client);
    expectSilent();
    TEST_ASSERT_FALSE(stream.active());
    hardware.sent.clear();
    output();
    type(line('C', kSend));
    run(200);
    TEST_ASSERT_EQUAL(1, linesOf('X', output()).size());
    TEST_ASSERT_EQUAL(0, hardware.sent.size());
}

void the_button_ends_it() {
    greet();
    allowSending();
    buttonPressed = true;
    keepAlive(4000);
    buttonPressed = false;
    run(100);
    TEST_ASSERT_TRUE(linesOf('X', output()).size() > 0);
    TEST_ASSERT_EQUAL_UINT32(0, client);
    expectSilent();

    // Somebody who connects while it is still held
    buttonPressed = true;
    run(4000);
    greet();
    keepAlive(7000);
    buttonPressed = false;
    TEST_ASSERT_EQUAL_UINT32(0, client);
}

// The rest goes on while somebody floods the port.
void a_flood_does_not_hold_it_up() {
    std::string flood;

    for (int i = 0; i < 20000; i++) {
        flood += "V\r";
    }

    type(flood);
    loop();
    TEST_ASSERT_GREATER_THAN(30000, computer.input.size());
    TEST_ASSERT_LESS_THAN(40000, computer.input.size());
    computer.input.clear();
}

void records() {
    greet();
    expectAnswer({0x83, 0}, ask({0x03, 0}));
    run(1000);
    const auto packets = linesOf('F', output());
    TEST_ASSERT_TRUE(packets.size() > 1);

    for (const Bytes &packet : packets) {
        TEST_ASSERT_LESS_OR_EQUAL(ClientLink::kMaxPacketSize, packet.size());
    }

    TEST_ASSERT_EQUAL(0, hardware.sent.size());
    expectAnswer({0x84, 0}, ask({0x04}));
    run(100);
    TEST_ASSERT_EQUAL(0, linesOf('F', output()).size());
}

void sends_frames_for_a_client() {
    greet();
    expectAnswer({0x94, 6}, ask(kSend));
    TEST_ASSERT_EQUAL(0, hardware.sent.size());
    allowSending();
    run(20);
    TEST_ASSERT_TRUE(can.stats().normalMode);
    // No other bit rate while it may send
    expectAnswer({0x82, 4}, ask({0x02, 0xf4, 1}));
    hardware.traffic = false;
    ask({0x03, 0});
    type(line('C', kSend));
    run(100);
    const std::string text = output();
    expectAnswer({0x94, 0, 1}, linesOf('A', text));
    TEST_ASSERT_EQUAL(1, hardware.sent.size());
    TEST_ASSERT_EQUAL_HEX32(0x123, hardware.sent[0].identifier);
    // It sees its own frame, and then what the other device says to it.
    const auto packets = linesOf('F', text);
    TEST_ASSERT_EQUAL(1, packets.size());
    TEST_ASSERT_EQUAL_UINT8(3, packets[0][1]);
    const Bytes frames(packets[0].begin() + 23, packets[0].end());
    TEST_ASSERT_EQUAL_HEX8(0x21, frames[2]);
    TEST_ASSERT_EQUAL_HEX8(0x23, frames[3]);
    TEST_ASSERT_EQUAL_HEX8(0x01, frames[6 + 2]);
    TEST_ASSERT_EQUAL_HEX8(0x56, frames[6 + 3]);

    // Every other command still works before the answer.
    type(line('C', {0x14, 0, 0, 1, 0, 100, 0, 2, 0}) + line('C', {0x04}) + line('C', kSend));
    run(200);
    const auto answers = linesOf('A', output());
    TEST_ASSERT_EQUAL(3, answers.size());
    TEST_ASSERT_EQUAL_HEX8(0x84, answers[0][0]);
    TEST_ASSERT_TRUE((answers[1] == Bytes{0x94, 4}));
    TEST_ASSERT_TRUE((answers[2] == Bytes{0x94, 0, 2}));
    expectAnswer({0x86, 0}, ask({0x06, 0}));
    expectSilent();
    expectAnswer({0x82, 0}, ask({0x02, 0xfa, 0}));
}

// The next client must not take it for the answer to its own frames.
void frames_outlive_their_client_but_their_answer_does_not() {
    phone.client = 7;
    expectPhoneAnswer({0x06, 1}, {0x86, 0});
    ClientLink::RawCommand raw = {7, 13, {0x14, 0, 0, 1, 0, 100, 0, 2, 0, 100, 0, 3, 0}};
    phone.commands.push_back(raw);
    run(20);
    TEST_ASSERT_EQUAL(1, hardware.sent.size());
    phone.client = 0;
    phone.answers.clear();
    run(10);
    phone.client = 8;
    expectPhoneAnswer({0x06, 1}, {0x86, 0});
    expectPhoneAnswer({0x14, 0, 0, 4, 0}, {0x94, 4});
    phone.answers.clear();
    run(300);
    TEST_ASSERT_EQUAL(0, phone.answers.size());
    TEST_ASSERT_EQUAL(3, hardware.sent.size());
    // When no buffer is free, it tries again.
    phone.noBuffer = 3;
    expectPhoneAnswer({0x14, 0, 0, 4, 0}, {0x94, 0, 1});
    TEST_ASSERT_EQUAL(0, phone.noBuffer);
    expectPhoneAnswer({0x06, 0}, {0x86, 0});
}

// While nobody reads, answers and frames wait or are lost, but nothing is cut.
void a_program_that_does_not_read() {
    greet();
    ask({0x03, 0});
    computer.stuck = true;

    for (int i = 0; i < 10; i++) {
        type(line('C', {0x01}));
        keepAlive(1000);
    }

    TEST_ASSERT_LESS_OR_EQUAL(UsbSerial::kSize, computer.unread);
    computer.stuck = false;
    computer.unread = 0;
    output();
    keepAlive(1000);
    TEST_ASSERT_TRUE(linesOf('F', output()).size() > 0);
    expectAnswer({0x84, 0}, ask({0x04}));
}

void slcan_listens() {
    type("\r\r\rC\r");
    run(10);
    TEST_ASSERT_EQUAL_STRING("\r", output().c_str());
    type("V\rN\rS5\rO\r");
    run(10);
    TEST_ASSERT_EQUAL_STRING("V1030\rNRCB1\r\r\r", output().substr(0, 14).c_str());
    run(1000);
    const std::string frames = output();
    TEST_ASSERT_GREATER_THAN(100, count(frames, 't'));
    TEST_ASSERT_EQUAL(std::string::npos, frames.find('!'));
    TEST_ASSERT_EQUAL(std::string::npos, frames.find('#'));
    type("C\r");
    run(10);
    output();
    run(1000);
    TEST_ASSERT_EQUAL_STRING("", output().c_str());
}

// Each way to open it only for listening
void slcan_can_be_silent() {
    for (const char *open : {"L\r", "M1\rO\r"}) {
        type(open);
        run(3000);
        // Sent by others meanwhile
        TEST_ASSERT_GREATER_THAN(100, count(output(), 't'));

        for (const char *text : {"t3FF80A00000000000000\r", "T000003FF0\r", "r3FF0\r"}) {
            type(text);
            run(50);
            TEST_ASSERT_EQUAL_MESSAGE(1, count(output(), '\a'), text);
        }

        TEST_ASSERT_TRUE(can.stats().silent);
        type("C\r");
        run(20);
        output();
    }

    TEST_ASSERT_EQUAL(0, hardware.sent.size());
    TEST_ASSERT_FALSE(hardware.pulledLow);
    // Only while it is closed
    type("O\rM0\r");
    run(20);
    TEST_ASSERT_EQUAL(1, count(output(), '\a'));
    type("C\rM0\rO\r");
    run(20);
    TEST_ASSERT_TRUE(can.stats().normalMode);
}

// At any bit rate, and on a bus where nobody else sends
void slcan_sends_any_frame() {
    hardware.traffic = false;
    hardware.busKbit = 500;
    const uint32_t sentBefore = can.stats().sent;
    type("t1230\r");
    run(20);
    TEST_ASSERT_EQUAL_STRING("\a", output().c_str());
    // All at once, as programs do that don't wait for answers
    type("S6\rO\rt7FF3AABBCC\rT1ABCDEF01FF\rr0104\rR000000010\rt12\r");
    run(50);
    // Maybe followed by what the controller says to that, but not by its own frames
    const std::string text = output();
    TEST_ASSERT_EQUAL_STRING("\r\rz\rZ\rz\rZ\r\a", text.substr(0, 11).c_str());
    TEST_ASSERT_EQUAL(std::string::npos, text.find("t7FF"));
    TEST_ASSERT_EQUAL(0, count(text, 'T') + count(text, 'r') + count(text, 'R'));
    TEST_ASSERT_EQUAL(4, hardware.sent.size());
    TEST_ASSERT_EQUAL_HEX32(0x7ff, hardware.sent[0].identifier);
    TEST_ASSERT_EQUAL(3, hardware.sent[0].data_length_code);
    TEST_ASSERT_EQUAL_HEX8(0xcc, hardware.sent[0].data[2]);
    TEST_ASSERT_FALSE(hardware.sent[0].extd || hardware.sent[0].rtr);
    TEST_ASSERT_TRUE(hardware.sent[1].extd);
    TEST_ASSERT_TRUE(hardware.sent[2].rtr);
    TEST_ASSERT_TRUE(hardware.sent[3].extd && hardware.sent[3].rtr);
    TEST_ASSERT_EQUAL(500, hardware.kbit);
    TEST_ASSERT_EQUAL_UINT32(sentBefore + 4, can.stats().sent);
    type("C\r");
    run(20);
    TEST_ASSERT_TRUE(can.stats().silent);
}

// A program may end right after its last frame.
void slcan_sends_the_last_frames() {
    type("O\r");
    run(50);

    for (int i = 0; i < 20; i++) {
        type("t1230\r");
    }

    type("C\r");
    run(50);
    TEST_ASSERT_EQUAL(20, hardware.sent.size());
    TEST_ASSERT_TRUE(can.stats().silent);
}

// Scripts often close the port at once, and the frames still wait on USB then.
void slcan_sends_what_came_before_the_port_closed() {
    hardware.sendUs = 300;

    for (const int count : {1, 50, 1000}) {
        hardware.sent.clear();
        type("C\rS5\rO\r");

        for (int i = 0; i < count; i++) {
            type("t1230\r");
        }

        type("C\r");
        computer.isOpen = false;
        // The bus can be busy for a moment.
        run(20);
        hardware.confirms = false;
        run(80);
        hardware.confirms = true;
        run(3000);
        TEST_ASSERT_EQUAL(count, hardware.sent.size());
        TEST_ASSERT_TRUE(can.stats().silent);
        computer.isOpen = true;
        run(20);
    }
}

// A phone can have changed it in between.
void slcan_does_not_send_at_the_bit_rate_of_a_phone() {
    type("S5\rO\r");
    run(50);
    type("C\r");
    run(20);
    phone.client = 7;
    expectPhoneAnswer({0x02, 0xf4, 1}, {0x82, 0});
    type("O\r");
    run(50);
    phone.client = 0;
    output();
    type("t1230\r");
    run(50);
    TEST_ASSERT_EQUAL(1, count(output(), '\a'));
    TEST_ASSERT_TRUE(can.stats().silent);
    type("C\rS5\rO\r");
    run(50);
    TEST_ASSERT_TRUE(can.stats().normalMode);
}

// More than can wait, and nobody reads the answers
void slcan_slows_a_fast_program_down() {
    computer.stuck = true;

    // About the longest frame at 250 and at 10 kbit/s
    for (const uint64_t sendUs : {600, 16000}) {
        hardware.sendUs = sendUs;
        hardware.sent.clear();
        type("C\rO\r");

        for (int i = 0; i < 2000; i++) {
            type("t1230\r");
        }

        run(2000 * sendUs / 1000 + 1000);
        TEST_ASSERT_EQUAL(2000, hardware.sent.size());
        TEST_ASSERT_TRUE(can.stats().normalMode);
        TEST_ASSERT_FALSE(slcan.sendFull);
    }
}

void slcan_says_when_too_much_waits() {
    hardware.traffic = false;
    hardware.confirms = false;
    const uint32_t sentBefore = can.stats().sent;
    type("O\r");
    run(50);
    output();

    for (int i = 0; i < 400; i++) {
        type("t1230\r");
    }

    run(300);
    const std::string text = output();
    TEST_ASSERT_EQUAL(32 + 256, count(text, 'z'));
    TEST_ASSERT_EQUAL(400 - 32 - 256, count(text, '\a'));
    type("F\rF\r");
    run(20);
    TEST_ASSERT_EQUAL_STRING("F02\rF00\r", output().c_str());

    // Also forgotten when it is opened again
    for (int i = 0; i < 20; i++) {
        type("t1230\r");
    }

    run(50);
    type("O\rF\r");
    run(20);
    TEST_ASSERT_NOT_EQUAL(std::string::npos, output().find("F00\r"));
    TEST_ASSERT_EQUAL_UINT32(sentBefore, can.stats().sent);
    // It can always be ended, and nothing of it is left for the next one.
    type("C\r");
    run(200);
    TEST_ASSERT_TRUE(can.stats().silent);
    hardware.confirms = true;
    hardware.sent.clear();
    type("O\r");
    run(100);
    TEST_ASSERT_EQUAL(0, hardware.sent.size());
}

// Like a phone and a client on USB, whoever came first
void slcan_that_sends_uses_the_adapter() {
    type("O\r");
    run(50);
    phone.client = 7;
    expectPhoneAnswer({0x01}, {0x81, 17});
    run(1100);
    TEST_ASSERT_EQUAL_HEX8(0x80, phone.status[1] & 0x80);
    type("t1230\r");
    run(20);
    TEST_ASSERT_EQUAL(1, hardware.sent.size());
    // Only listening leaves it to the phone.
    type("C\rL\r");
    run(50);
    expectPhoneAnswer({0x07}, {0x87, 0});
    // The phone keeps it.
    type("C\rO\r");
    run(50);
    output();
    type("t1230\r");
    run(50);
    TEST_ASSERT_EQUAL(1, count(output(), '\a'));
    TEST_ASSERT_TRUE(can.stats().silent);
    phone.client = 0;
    run(50);
    type("t1230\r");
    run(50);
    TEST_ASSERT_EQUAL(2, hardware.sent.size());

    // A program that is gone doesn't.
    computer.isOpen = false;
    run(200);
    TEST_ASSERT_TRUE(can.stats().silent);
    // The next one may only want to listen, and doesn't know what this one left.
    type("C\rM1\rS7\r");
    run(200);
    computer.isOpen = true;
    run(50);
    TEST_ASSERT_TRUE(can.stats().silent);
    type("O\r");
    run(50);
    TEST_ASSERT_TRUE(can.stats().normalMode);
    // It only sends, and never reads.
    computer.stuck = true;
    run(9000);
    hardware.sent.clear();
    type("t1230\r");
    run(50);
    TEST_ASSERT_EQUAL(1, hardware.sent.size());
}

void slcan_changes_the_bit_rate() {
    hardware.busKbit = 500;
    type("S6\rO\r");
    run(1000);
    TEST_ASSERT_EQUAL_UINT16(500, can.stats().bitrateKbit);
    TEST_ASSERT_GREATER_THAN(100, count(output(), 't'));
    // Also while it is open: a program doesn't know what the last one left.
    type("S5\r");
    run(20);
    TEST_ASSERT_EQUAL(0, count(output(), '\a'));
    TEST_ASSERT_EQUAL_UINT16(250, can.stats().bitrateKbit);
}

// Programs don't look at the answer, and would disturb the bus.
void slcan_never_opens_at_another_bit_rate() {
    type("O\r");
    run(50);
    output();
    // What python-can writes for 750 kbit/s
    type("C\rS7\r\rO\rO\r");
    run(50);
    TEST_ASSERT_EQUAL_STRING("\r\a\a\a", output().c_str());
    TEST_ASSERT_TRUE(can.stats().silent);

    for (const char *listen : {"L\r", "M1\rO\r"}) {
        output();
        type(listen);
        run(500);
        TEST_ASSERT_TRUE(can.stats().silent);
        TEST_ASSERT_GREATER_THAN(10, count(output(), 't'));
        type("C\r");
    }

    // Also when it is open already
    type("M0\rS5\rO\rS7\rt1230\r");
    run(50);
    TEST_ASSERT_EQUAL(0, hardware.sent.size());
    TEST_ASSERT_TRUE(can.stats().silent);
    type("C\rsC03A\rO\r");
    run(50);
    TEST_ASSERT_TRUE(can.stats().silent);
    type("C\rS5\rO\r");
    run(50);
    TEST_ASSERT_TRUE(can.stats().normalMode);
    type("C\r");
    // A phone has another one, and goes.
    phone.client = 7;
    type("S6\rO\r");
    run(50);
    phone.client = 0;
    run(50);
    TEST_ASSERT_TRUE(can.stats().silent);
}

void slcan_tells_about_problems() {
    type("O\rF\r");
    run(20);
    output();
    type("F\r");
    run(20);
    TEST_ASSERT_NOT_EQUAL(std::string::npos, output().find("F00\r"));
    // Nobody reads for longer than the memory lasts.
    computer.stuck = true;
    run(8000);
    computer.stuck = false;
    computer.unread = 0;
    output();
    type("F\r");
    run(100);
    TEST_ASSERT_NOT_EQUAL(std::string::npos, output().find("F08\r"));

    // What passes while it is closed isn't lost.
    type("C\r");
    run(8000);
    type("F\rO\rC\r");
    run(20);
    TEST_ASSERT_EQUAL_STRING("\rF00\r\r\r", output().c_str());
    // Neither are problems from before it was opened.
    hardware.missed += 5;
    hardware.errors += 5;
    run(300);
    type("O\rF\r");
    run(20);
    TEST_ASSERT_NOT_EQUAL(std::string::npos, output().find("F00\r"));
    type("C\rF\rO\rF\r");
    run(20);
    std::string text = output();
    TEST_ASSERT_EQUAL_STRING("\rF00\r\r", text.substr(0, 6).c_str());
    TEST_ASSERT_EQUAL(std::string::npos, text.find("F08"));
    hardware.errors += 1;
    run(300);
    type("F\r");
    run(20);
    TEST_ASSERT_NOT_EQUAL(std::string::npos, output().find("F80\r"));
}

void slcan_has_times() {
    type("Z1\rO\r");
    run(300);
    std::string text = output();
    text.erase(0, 2);
    const std::string first = text.substr(0, text.find('\r'));
    TEST_ASSERT_EQUAL(1 + 3 + 1 + 2 * (first[4] - '0') + 4, first.size());
    type("Z0\r");
    run(20);
    output();
}

// Writing every line on its own was too slow for a full bus at 500 kbit/s.
void slcan_writes_many_lines_at_once() {
    type("O\r");
    run(20);

    for (const size_t left : {UsbSerial::kSize, size_t{550}}) {
        // Those from the bus before
        printFrames(now());
        output();
        std::string expected;

        for (int i = 0; i < 50; i++) {
            CanFrame frame;
            frame.id = i;
            frame.extended = true;
            frame.dlc = 8;
            // One of the program's own, which it doesn't get back
            frame.fromSlcan = i == 20;
            ring.push(frame);
            char line[kSlcanLineSize];
            expected += i == 20 ? "" : std::string(line, formatSlcan(frame, false, line));
        }

        computer.writes = 0;
        computer.unread = UsbSerial::kSize - left;

        // While there is only a little room, it gets free again after each time.
        for (int i = 0; i < 100; i++) {
            printFrames(now());
        }

        TEST_ASSERT_EQUAL_STRING(expected.c_str(), output().c_str());

        if (left == UsbSerial::kSize) {
            TEST_ASSERT_EQUAL(4, computer.writes);
        }
    }

    computer.unread = 0;
    TEST_ASSERT_FALSE(computer.overflowed);
}

// Otherwise the watchdog would restart the adapter.
void slcan_goes_on_when_the_bus_is_as_fast_as_usb() {
    type("O\r");
    run(20);
    computer.writes = 0;
    computer.onWrite = [] {
        for (int i = 0; i < 16 && computer.writes < 1000; i++) {
            ring.push(CanFrame());
        }
    };
    ring.push(CanFrame());
    printFrames(now());
    computer.onWrite = nullptr;
    TEST_ASSERT_GREATER_THAN(1, computer.writes);
    TEST_ASSERT_LESS_THAN(100, computer.writes);
}

void slcan_frames_leave_room_for_answers() {
    type("O\r");
    run(20);
    computer.stuck = true;

    for (size_t left = 17 * kSlcanLineSize; left < 40 * kSlcanLineSize; left++) {
        for (int i = 0; i < 20; i++) {
            CanFrame frame;
            frame.extended = true;
            frame.dlc = 8;
            ring.push(frame);
        }

        computer.unread = UsbSerial::kSize - left;
        printFrames(now());
        TEST_ASSERT_LESS_THAN(left, serial.room());
        TEST_ASSERT_GREATER_OR_EQUAL(16 * kSlcanLineSize, serial.room());
    }

    computer.stuck = false;
    computer.unread = 0;
}

// The light must not say that somebody is there.
void slcan_notices_that_nobody_reads() {
    type("O\r");
    run(4000);
    computer.stuck = true;
    run(4000);
    TEST_ASSERT_LESS_THAN(kSlcanPatienceUs, now() - slcan.roomAtUs);
    run(3000);
    TEST_ASSERT_GREATER_THAN(kSlcanPatienceUs, now() - slcan.roomAtUs);
    // It was only slow.
    computer.stuck = false;
    computer.unread = 0;
    run(100);
    TEST_ASSERT_LESS_THAN(1000000, now() - slcan.roomAtUs);
}

// The phone doesn't notice another program that only listens.
void slcan_next_to_bluetooth() {
    phone.client = 7;
    expectPhoneAnswer({0x07}, {0x87, 0});
    expectPhoneAnswer({0x08, 0}, {0x88, 0});
    expectPhoneAnswer({0x03, 0}, {0x83, 0});
    type("S5\rO\r");
    run(500);
    TEST_ASSERT_GREATER_THAN(100, count(output(), 't'));
    TEST_ASSERT_TRUE(phone.frames.size() > 0);
    TEST_ASSERT_TRUE(stream.active());
    TEST_ASSERT_EQUAL_UINT32(7, client);
    type("C\rS6\r");
    run(20);
    TEST_ASSERT_EQUAL(1, count(output(), '\a'));
    TEST_ASSERT_EQUAL_UINT16(250, can.stats().bitrateKbit);
}

void slcan_ignores_an_old_filter() {
    greet();

    for (const Bytes &command : kFilter) {
        ask(command);
    }

    TEST_ASSERT_EQUAL_UINT8(1, can.stats().filterSize);
    type(line('B', {}) + "O\r");
    run(500);
    TEST_ASSERT_GREATER_THAN(100, count(output(), 't'));

    // It keeps the one of a phone that is there.
    type("C\r");
    run(20);
    phone.client = 7;

    for (const Bytes &command : kFilter) {
        expectPhoneAnswer(command, {static_cast<uint8_t>(command[0] | 0x80), 0});
    }

    type("C\rO\r");
    run(20);
    output();
    run(500);
    TEST_ASSERT_EQUAL(0, count(output(), 't'));
    TEST_ASSERT_EQUAL_UINT8(1, can.stats().filterSize);
    phone.client = 0;
    run(500);
    TEST_ASSERT_GREATER_THAN(100, count(output(), 't'));
}

void nobody_has_the_port() {
    type("O\r");
    run(100);
    output();
    computer.isOpen = false;
    run(6000);
    TEST_ASSERT_EQUAL_STRING("", output().c_str());
    computer.isOpen = true;
    run(100);
    TEST_ASSERT_GREATER_THAN(10, count(output(), 't'));
}

// Only for a terminal
void tells_the_number_of_the_connection() {
    TEST_ASSERT_EQUAL(0, count(output(), '#'));
    type("O\r");
    phone.connection = 1;
    run(100);
    TEST_ASSERT_EQUAL(0, count(output(), '#'));
    type("C\r");
    output();
    run(20);
    TEST_ASSERT_EQUAL_STRING("\r# Bluetooth connection 1\r\n", output().c_str());
    greet();
    phone.connection = 0;
    run(100);
    TEST_ASSERT_EQUAL(0, count(output(), '#'));
}

void only_one_program_has_the_port() {
    type("O\r");
    run(100);
    greet();
    run(1100);
    std::string text = output();
    TEST_ASSERT_EQUAL(0, count(text, 't'));
    TEST_ASSERT_TRUE(linesOf('S', text).size() > 0);

    // Noise doesn't end it, but another program does.
    type("hello\rt1230\r");
    run(20);
    TEST_ASSERT_NOT_EQUAL(0, client);
    TEST_ASSERT_EQUAL(0, count(output(), '\a'));
    type("O\r");
    run(1100);
    text = output();
    TEST_ASSERT_EQUAL_UINT32(0, client);
    TEST_ASSERT_EQUAL(std::string::npos, text.find('!'));
    TEST_ASSERT_GREATER_THAN(100, count(text, 't'));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(the_first_one_uses_it);
    RUN_TEST(a_command_right_after_hello);
    RUN_TEST(nothing_goes_on_with_the_next_client);
    RUN_TEST(ends_when_the_program_is_gone);
    RUN_TEST(the_button_ends_it);
    RUN_TEST(a_flood_does_not_hold_it_up);
    RUN_TEST(records);
    RUN_TEST(sends_frames_for_a_client);
    RUN_TEST(frames_outlive_their_client_but_their_answer_does_not);
    RUN_TEST(a_program_that_does_not_read);
    RUN_TEST(slcan_listens);
    RUN_TEST(slcan_can_be_silent);
    RUN_TEST(slcan_sends_any_frame);
    RUN_TEST(slcan_sends_the_last_frames);
    RUN_TEST(slcan_never_opens_at_another_bit_rate);
    RUN_TEST(slcan_sends_what_came_before_the_port_closed);
    RUN_TEST(slcan_does_not_send_at_the_bit_rate_of_a_phone);
    RUN_TEST(slcan_slows_a_fast_program_down);
    RUN_TEST(slcan_says_when_too_much_waits);
    RUN_TEST(slcan_that_sends_uses_the_adapter);
    RUN_TEST(slcan_changes_the_bit_rate);
    RUN_TEST(slcan_tells_about_problems);
    RUN_TEST(slcan_has_times);
    RUN_TEST(slcan_writes_many_lines_at_once);
    RUN_TEST(slcan_goes_on_when_the_bus_is_as_fast_as_usb);
    RUN_TEST(slcan_frames_leave_room_for_answers);
    RUN_TEST(slcan_notices_that_nobody_reads);
    RUN_TEST(slcan_next_to_bluetooth);
    RUN_TEST(slcan_ignores_an_old_filter);
    RUN_TEST(nobody_has_the_port);
    RUN_TEST(tells_the_number_of_the_connection);
    RUN_TEST(only_one_program_has_the_port);
    return UNITY_END();
}
