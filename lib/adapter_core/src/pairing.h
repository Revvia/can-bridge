#pragma once

#include <cstdint>

// Decides who may pair and who may use the adapter. There is no code to type in:
// holding the button is what allows one new phone, for a short time.
//
// A client is trusted when its link is encrypted with the key of a stored bond.
// Everyone else is disconnected soon, because only one can be connected.
//
// All of this is about one connection at a time. connected() has to come before
// everything else about it, and disconnected() after everything else.
//
// Not thread safe: the caller locks.
class Pairing {
public:
    // What a phone wants to be known by
    struct Peer {
        uint8_t type = 0;
        uint8_t address[6] = {};

        // The Bluetooth library takes the address 0 for "any phone", and it only
        // knows the types public (0) and random (1).
        bool valid() const;
    };

    static constexpr uint64_t kWindowUs = 60000000;
    // How long a client may stay without being trusted. While pairing, a person
    // has to find and confirm a question on the phone.
    static constexpr uint64_t kPatienceUs = 15000000;
    static constexpr uint64_t kPairingPatienceUs = 40000000;
    // Enough time for the refusal to arrive
    static constexpr uint64_t kRefusedUs = 500000;
    static constexpr uint8_t kKeySize = 16;

    // Also sends away the client that is connected, to make room for a new one.
    void openWindow(uint64_t nowUs);
    bool windowOpen(uint64_t nowUs) const { return nowUs < windowUntilUs_; }

    void connected(uint64_t nowUs);
    void disconnected();

    // The client asks for a new bond. Can be called more than once for the same
    // request.
    bool mayPair(const Peer &peer, uint64_t nowUs);

    // The library is about to store a new bond, which has two halves. There is one
    // for each window, and one for each connection, whatever failed before.
    // Everything that isn't as expected ends the trust in the connection.
    bool mayStore(const Peer &peer, uint8_t keySize);
    bool mayStoreOtherHalf(uint8_t keySize);
    void stored();

    // The encryption of the link changed, or an attempt at it failed.
    void secured(bool encrypted, bool bonded, uint8_t keySize);

    // Ends the trust in this connection for good. It must be disconnected.
    void drop();
    bool mustDisconnect(uint64_t nowUs) const;

    // While all bonds are being deleted, nobody becomes trusted, and nobody who
    // connects meanwhile does later.
    void beginForgetting();
    void endForgetting();

    // The number of the trusted client, or 0. Every connection has a new number.
    uint32_t client() const { return trusted_ ? number_ : 0; }

    // True once after each new bond
    bool takePaired();

private:
    enum class Bond : uint8_t { None, Half, Complete };

    bool connected_ = false;
    bool trusted_ = false;
    bool dropped_ = false;
    // Has asked for a bond while that was allowed
    bool asked_ = false;
    bool paired_ = false;
    bool forgetting_ = false;
    // The new one, stored during this connection
    Bond bond_ = Bond::None;
    uint32_t number_ = 0;
    uint64_t windowUntilUs_ = 0;
    uint64_t deadlineUs_ = 0;
};
