#include "pairing.h"

#include <algorithm>

void Pairing::openWindow(uint64_t nowUs) {
    windowUntilUs_ = nowUs + kWindowUs;
    drop();
}

void Pairing::connected(uint64_t nowUs) {
    connected_ = true;
    trusted_ = false;
    dropped_ = false;
    pairing_ = false;
    number_ += 1;
    deadlineUs_ = nowUs + (windowOpen(nowUs) ? kPairingPatienceUs : kPatienceUs);
}

void Pairing::disconnected() {
    connected_ = false;
    trusted_ = false;
    pairing_ = false;
}

bool Pairing::mayPair(uint64_t nowUs) {
    if (!connected_ || dropped_ || trusted_) {
        return false;
    }

    if (!windowOpen(nowUs)) {
        deadlineUs_ = std::min(deadlineUs_, nowUs + kRefusedUs);
        return false;
    }

    // Also when the window ends meanwhile
    if (!pairing_) {
        pairing_ = true;
        deadlineUs_ = std::max(deadlineUs_, nowUs + kPairingPatienceUs);
    }

    return true;
}

void Pairing::secured(bool encrypted, bool bonded, uint8_t keySize) {
    if (!connected_ || dropped_ || trusted_) {
        return;
    }

    const bool wasPairing = pairing_;
    pairing_ = false;

    // It failed. The client can try again until its time is over.
    if (!encrypted) {
        return;
    }

    if (!bonded || keySize != kKeySize) {
        drop();
        return;
    }

    trusted_ = true;

    // One new bond for each time the button was held
    if (wasPairing) {
        closeWindow();
        paired_ = true;
    }
}

void Pairing::drop() {
    trusted_ = false;
    pairing_ = false;
    dropped_ = true;
}

bool Pairing::mustDisconnect(uint64_t nowUs) const {
    return connected_ && !trusted_ && (dropped_ || nowUs >= deadlineUs_);
}

bool Pairing::takePaired() {
    const bool paired = paired_;
    paired_ = false;

    return paired;
}
