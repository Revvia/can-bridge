#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>

#include "pairing.h"

struct ble_store_value_sec;

// Makes the Bluetooth library keep to the rules in Pairing.
//
// The library has no settings for them, so the linker puts functions of this in
// front of some of the library's own (see platformio.ini). They are in
// pairing_guard.cpp, with the reason for each.
//
// The library reports a new connection to its user late: only after the other
// side has answered some questions, and never if it doesn't answer. Until then it
// can already pair and encrypt. So this doesn't wait for that report. A connection
// begins and ends here at the moment when it does so inside of the library.
//
// Uses only the C part of the library, so that test_nimble can run it together
// with the library's own code.
class PairingGuard {
public:
    // Called without any lock held
    class Owner {
    public:
        virtual ~Owner() = default;
        virtual uint64_t now() = 0;
        // Waits a moment while the library's task goes on.
        virtual void wait() = 0;
        // Deletes what the library has stored in flash.
        virtual bool eraseFlash() = 0;
        // In the library's task: another client begins without any settings.
        virtual void linkBegan() = 0;
        virtual void linkEnded() = 0;
    };

    static constexpr uint16_t kNoLink = 0xffff;
    static constexpr uint64_t kAdvertisePauseUs = 200000;
    static constexpr uint64_t kForgetPatienceUs = 2000000;

    // Call this before the library starts.
    void begin(Owner &owner);

    // Disconnects clients that aren't trusted in time. Call this often.
    void update();
    // The library stops advertising when someone connects. It only begins again
    // by itself when it had reported that connection.
    bool mustAdvertise();

    // The library's number for the connection, or kNoLink
    uint16_t link() const { return link_; }
    // The number of the trusted client, or 0. Another connection has another
    // number, even when it is the same phone.
    uint32_t client();

    void openWindow();
    bool windowOpen();
    bool takePaired();
    // Returns true when no bond is left. Stops advertising.
    bool deleteBonds();

    // The library reported that the encryption changed, or that this failed.
    // Returns true when that made the client trusted.
    bool encryptionChanged(uint16_t link);

private:
    friend struct PairingHooks;

    void began(uint16_t link);
    void ended();
    bool mayPair();
    bool store(const ble_store_value_sec &bond);
    bool storeOtherHalf(const ble_store_value_sec &bond);
    void storeFailed(const ble_store_value_sec &bond);
    bool waitUntilNoLink();

    Owner *owner_ = nullptr;
    std::atomic<uint16_t> link_{kNoLink};
    uint64_t advertiseAtUs_ = 0;
    // Only used by the library's task: the first half of a new bond is stored.
    bool halfStored_ = false;

    // Protects what is below. Don't call the library while holding it.
    std::mutex mutex_;
    Pairing pairing_;
};
