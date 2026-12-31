#pragma once

#include <cstdint>

struct Color {
    uint8_t red;
    uint8_t green;
    uint8_t blue;

    bool operator==(const Color &other) const {
        return red == other.red && green == other.green && blue == other.blue;
    }
    bool operator!=(const Color &other) const { return !(*this == other); }
};

// Decides what the LED shows. Each state also has its own rhythm, for people who
// can't tell the colors apart. The rhythms depend on time and not on the number
// of frames, so a busy bus doesn't turn into a blur. The README has the table.
class LedPatterns {
public:
    // Of 255. The LED is very bright.
    static constexpr uint8_t kBrightness = 24;
    static constexpr uint64_t kReceivingUs = 500000;
    static constexpr uint64_t kErrorUs = 2000000;
    static constexpr uint64_t kSentUs = 400000;
    static constexpr uint64_t kSentGapUs = 200000;
    static constexpr uint64_t kPairedUs = 2000000;
    static constexpr uint64_t kDeletedUs = 4000000;

    // Only a client that is allowed to do something counts as connected.
    void setConnected(bool connected) { connected_ = connected; }
    void setMayWrite(bool mayWrite) { mayWrite_ = mayWrite; }
    void setBroken(bool broken) { broken_ = broken; }
    void setPairing(bool pairing) { pairing_ = pairing; }

    void received(uint64_t nowUs) { receivingUntilUs_ = nowUs + kReceivingUs; }
    void busError(uint64_t nowUs) { errorUntilUs_ = nowUs + kErrorUs; }
    void paired(uint64_t nowUs) { pairedUntilUs_ = nowUs + kPairedUs; }
    void bondsDeleted(uint64_t nowUs) { deletedUntilUs_ = nowUs + kDeletedUs; }

    // Only for frames that the hardware confirmed
    void sent(uint64_t nowUs);

    Color at(uint64_t nowUs) const;

private:
    bool connected_ = false;
    bool mayWrite_ = false;
    bool broken_ = false;
    bool pairing_ = false;
    uint64_t receivingUntilUs_ = 0;
    uint64_t errorUntilUs_ = 0;
    uint64_t sentUntilUs_ = 0;
    uint64_t pairedUntilUs_ = 0;
    uint64_t deletedUntilUs_ = 0;
};
