#include "pairing.h"

#include <algorithm>
#include <iterator>

namespace {

constexpr uint8_t kRandomAddress = 1;

}  // namespace

bool Pairing::Peer::valid() const {
    return type <= kRandomAddress &&
           std::any_of(std::begin(address), std::end(address),
                       [](uint8_t part) { return part != 0; });
}

void Pairing::openWindow(uint64_t nowUs) {
    windowUntilUs_ = nowUs + kWindowUs;
    drop();
}

void Pairing::connected(uint64_t nowUs) {
    connected_ = true;
    trusted_ = false;
    dropped_ = forgetting_;
    asked_ = false;
    bond_ = Bond::None;
    number_ += 1;
    deadlineUs_ = nowUs + (windowOpen(nowUs) ? kPairingPatienceUs : kPatienceUs);
}

void Pairing::disconnected() {
    connected_ = false;
    trusted_ = false;
}

bool Pairing::mayPair(const Peer &peer, uint64_t nowUs) {
    if (!connected_ || dropped_ || trusted_ || bond_ != Bond::None) {
        return false;
    }

    if (!windowOpen(nowUs) || !peer.valid()) {
        deadlineUs_ = std::min(deadlineUs_, nowUs + kRefusedUs);
        return false;
    }

    // Also when the window ends meanwhile. Asking again gives no more time.
    if (!asked_) {
        asked_ = true;
        deadlineUs_ = nowUs + kPairingPatienceUs;
    }

    return true;
}

bool Pairing::mayStore(const Peer &peer, uint8_t keySize) {
    if (!connected_ || dropped_ || trusted_ || !asked_ || bond_ != Bond::None ||
        !peer.valid() || keySize != kKeySize) {
        drop();
        return false;
    }

    bond_ = Bond::Half;
    windowUntilUs_ = 0;

    return true;
}

bool Pairing::mayStoreOtherHalf(uint8_t keySize) {
    if (!connected_ || dropped_ || bond_ != Bond::Half ||
        keySize != kKeySize) {
        drop();
        return false;
    }

    return true;
}

void Pairing::stored() {
    bond_ = Bond::Complete;
    paired_ = true;
}

void Pairing::secured(bool encrypted, bool bonded, uint8_t keySize) {
    // When it failed, the client can try again until its time is over.
    if (!connected_ || dropped_ || trusted_ || !encrypted) {
        return;
    }

    if (!bonded || keySize != kKeySize || bond_ == Bond::Half) {
        drop();
        return;
    }

    trusted_ = true;
}

void Pairing::drop() {
    trusted_ = false;
    dropped_ = true;
}

bool Pairing::mustDisconnect(uint64_t nowUs) const {
    return connected_ && !trusted_ && (dropped_ || nowUs >= deadlineUs_);
}

void Pairing::beginForgetting() {
    windowUntilUs_ = 0;
    forgetting_ = true;
    drop();
}

void Pairing::endForgetting() {
    forgetting_ = false;
    // Its bond is gone again.
    paired_ = false;
}

bool Pairing::takePaired() {
    const bool paired = paired_;
    paired_ = false;

    return paired;
}
