#include <unity.h>

#include <algorithm>
#include <functional>
#include <string>
#include <utility>

#include "led_events.h"
#include "led_patterns.h"

namespace {

constexpr uint64_t kMs = 1000;

char name(Color color) {
    if (color == Color{0, 0, 0}) {
        return '.';
    }

    if (color.blue > 0) {
        if (color.green > 0) {
            return color.red > 0 ? 'W' : 'C';
        }

        return 'B';
    }

    if (color.red > 0) {
        return color.green > 0 ? 'O' : 'R';
    }

    return 'G';
}

// One letter for every 100 ms, taken in the middle. Starts at 30 s.
std::string show(LedPatterns &led, int count,
                 const std::function<void(uint64_t)> &each = nullptr) {
    std::string text;

    for (int i = 0; i < count; i++) {
        const uint64_t now = (30000 + i * 100 + 50) * kMs;

        if (each) {
            each(now);
        }

        text += name(led.at(now));
    }

    return text;
}

}  // namespace

void setUp() {}
void tearDown() {}

void waiting_is_a_slow_blue_pulse() {
    LedPatterns led;
    TEST_ASSERT_EQUAL_STRING("BBBBBBBBBBBBBBBBBBBB..........",
                             show(led, 30).c_str());
    TEST_ASSERT_EQUAL_UINT8(LedPatterns::kBrightness, led.at(1000 * kMs).blue);
    TEST_ASSERT_LESS_THAN(LedPatterns::kBrightness, led.at(500 * kMs).blue);
}

void waiting_shows_that_frames_arrive() {
    LedPatterns led;
    TEST_ASSERT_EQUAL_STRING(
        "BBBBBBBBBBBBBBBBBBBB....GG....",
        show(led, 30, [&](uint64_t now) { led.received(now); }).c_str());
}

void quiet_is_steady_blue() {
    LedPatterns led;
    led.setConnected(true);
    TEST_ASSERT_EQUAL_STRING("BBBBBBBBBB", show(led, 10).c_str());
}

void receiving_flickers_at_the_same_speed_on_a_busy_bus() {
    for (int perStep : {1, 1000}) {
        LedPatterns led;
        led.setConnected(true);
        int changes = 0;
        Color last = led.at(0);

        for (uint64_t ms = 0; ms < 1000; ms++) {
            for (int i = 0; i < perStep; i++) {
                led.received(ms * kMs);
            }

            const Color color = led.at(ms * kMs);
            TEST_ASSERT_TRUE(name(color) == 'G' || name(color) == '.');
            changes += color != last;
            last = color;
        }

        TEST_ASSERT_EQUAL(8, changes);
    }
}

void receiving_ends_after_the_last_frame() {
    LedPatterns led;
    led.setConnected(true);
    led.received(0);
    TEST_ASSERT_EQUAL('G', name(led.at(LedPatterns::kReceivingUs - 200 * kMs)));
    TEST_ASSERT_EQUAL('B', name(led.at(LedPatterns::kReceivingUs)));
}

void errors_blink_three_times() {
    LedPatterns led;
    led.setConnected(true);
    led.busError(30000 * kMs);
    // Also while frames arrive, and for two seconds
    TEST_ASSERT_EQUAL_STRING(
        "R.R.R..........R.R.R",
        show(led, 20, [&](uint64_t now) { led.received(now); }).c_str());
    TEST_ASSERT_EQUAL('B', name(led.at(33000 * kMs)));
}

void sending_flickers_orange() {
    for (const bool connected : {false, true}) {
        LedPatterns led;
        led.setConnected(connected);
        const auto send = [&](uint64_t now) { led.sent(now); };
        TEST_ASSERT_EQUAL_STRING("O.OO.O.OO.", show(led, 10, send).c_str());
        const auto both = [&](uint64_t now) {
            led.sent(now);
            led.received(now);
        };
        TEST_ASSERT_EQUAL_STRING("OGOOGOGOOG", show(led, 10, both).c_str());
        // It ends after the last one, and a problem is more important.
        led.sent(40000 * kMs);
        TEST_ASSERT_EQUAL('O', name(led.at(40250 * kMs)));
        led.busError(40000 * kMs);
        TEST_ASSERT_NOT_EQUAL('O', name(led.at(40250 * kMs)));
        // Steady when connected, and the end of a pulse when not
        TEST_ASSERT_EQUAL(connected ? 'B' : '.', name(led.at(44500 * kMs)));
    }
}

void broken_hardware_is_long_red() {
    LedPatterns led;
    led.setBroken(true);
    led.setConnected(true);
    // An error at the same time doesn't hide it.
    led.busError(30000 * kMs);
    TEST_ASSERT_EQUAL_STRING("RRRRRRRRRR.....RRRRRRRRRR.....",
                             show(led, 30).c_str());
}

void pairing_blinks_evenly_and_comes_first() {
    LedPatterns led;
    led.setPairing(true);
    led.setBroken(true);
    TEST_ASSERT_EQUAL_STRING("CCCCC.....CCCCC.....", show(led, 20).c_str());
    led.paired(30000 * kMs);
    TEST_ASSERT_EQUAL_STRING("GGGGGGGGGGGGGGGGGGGGCCCCC",
                             show(led, 25).c_str());
}

void deleting_bonds_is_long_white() {
    LedPatterns led;
    led.setConnected(true);
    led.setPairing(true);
    led.bondsDeleted(30000 * kMs);
    TEST_ASSERT_EQUAL_STRING("WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWCC",
                             show(led, 42).c_str());
}

BusCounts counts(uint32_t received, uint32_t sent, uint32_t problems,
                 bool detecting = false) {
    BusCounts result;
    result.received = received;
    result.sent = sent;
    result.problems = problems;
    result.detecting = detecting;

    return result;
}

void only_growing_counters_are_events() {
    for (const auto &[grown, expected] :
         {std::pair(counts(6, 5, 5), 'G'), std::pair(counts(5, 6, 5), 'O'),
          std::pair(counts(5, 5, 6), 'R'), std::pair(counts(5, 5, 5), 'B'),
          std::pair(counts(0, 0, 0), 'B')}) {
        LedPatterns led;
        LedEvents events;
        led.setConnected(true);
        events.update(counts(5, 5, 5), led, 0);
        events.update(grown, led, 30000 * kMs);
        TEST_ASSERT_EQUAL(expected, name(led.at(30000 * kMs)));
        // Nothing new, and the last event is long ago.
        events.update(grown, led, 33000 * kMs);
        TEST_ASSERT_EQUAL('B', name(led.at(33000 * kMs)));
    }
}

void errors_of_a_search_mean_nothing() {
    LedPatterns led;
    LedEvents events;
    led.setConnected(true);
    events.update(counts(0, 0, 1, true), led, 30000 * kMs);
    TEST_ASSERT_EQUAL('B', name(led.at(30000 * kMs)));
    // The last ones are counted when it ends.
    events.update(counts(0, 0, 2), led, 30000 * kMs);
    TEST_ASSERT_EQUAL('B', name(led.at(30000 * kMs)));
    events.update(counts(0, 0, 3), led, 30000 * kMs);
    TEST_ASSERT_EQUAL('R', name(led.at(30000 * kMs)));
}

void never_brighter_than_the_limit() {
    LedPatterns led;
    uint8_t brightest = 0;

    for (uint64_t ms = 1000; ms < 20000; ms += 7) {
        led.setConnected(ms > 4000);
        led.setPairing(ms > 12000 && ms < 14000);
        led.setBroken(ms > 15000 && ms < 17000);

        if (ms == 9001) {
            led.sent(ms * kMs);
        }

        if (ms == 10002) {
            led.bondsDeleted(ms * kMs);
        }

        const Color color = led.at(ms * kMs);
        brightest = std::max({brightest, color.red, color.green, color.blue});
    }

    TEST_ASSERT_LESS_OR_EQUAL(LedPatterns::kBrightness, brightest);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(waiting_is_a_slow_blue_pulse);
    RUN_TEST(waiting_shows_that_frames_arrive);
    RUN_TEST(quiet_is_steady_blue);
    RUN_TEST(receiving_flickers_at_the_same_speed_on_a_busy_bus);
    RUN_TEST(receiving_ends_after_the_last_frame);
    RUN_TEST(errors_blink_three_times);
    RUN_TEST(sending_flickers_orange);
    RUN_TEST(broken_hardware_is_long_red);
    RUN_TEST(pairing_blinks_evenly_and_comes_first);
    RUN_TEST(deleting_bonds_is_long_white);
    RUN_TEST(only_growing_counters_are_events);
    RUN_TEST(errors_of_a_search_mean_nothing);
    RUN_TEST(never_brighter_than_the_limit);
    return UNITY_END();
}
