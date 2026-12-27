#include "pairing_guard.h"

#include <cstring>

#include "nimble/nimble/host/include/host/ble_gap.h"
#include "nimble/nimble/host/include/host/ble_hs.h"
#include "nimble/nimble/host/include/host/ble_store.h"
#include "nimble/nimble/host/src/ble_gap_priv.h"
#include "nimble/nimble/host/src/ble_hs_hci_priv.h"
#include "nimble/nimble/host/src/ble_hs_pvcy_priv.h"

// Every function of the library that is replaced. __real_x is the library's x.
extern "C" {
int __real_ble_gap_rx_conn_complete(ble_gap_conn_complete *event,
                                    uint8_t instance);
void __real_ble_sm_connection_broken(uint16_t link);
int __real_ble_store_util_count(int type, int *count);
int __real_ble_store_read_peer_sec(const ble_store_key_sec *key,
                                   ble_store_value_sec *bond);
int __real_ble_store_write_our_sec(const ble_store_value_sec *bond);
int __real_ble_store_write_peer_sec(const ble_store_value_sec *bond);
int __real_ble_store_write_cccd(const ble_store_value_cccd *subscription);
int __real_ble_store_delete_cccd(const ble_store_key_cccd *key);
int __real_ble_store_write_csfc(const ble_store_value_csfc *features);
int __real_ble_store_delete_csfc(const ble_store_key_csfc *key);
}

// The library would rewrite one half of a bond after each signed write.
static_assert(MYNEWT_VAL(BLE_ATT_SVR_SIGNED_WRITE) == 0, "See platformio.ini");

namespace {

PairingGuard *active = nullptr;
bool hideBondOnce = false;

// More than the library can store of all kinds together
constexpr int kMaxRecords = 200;

Pairing::Peer toPeer(const ble_addr_t &address) {
    Pairing::Peer peer;
    peer.type = address.type;
    memcpy(peer.address, address.val, sizeof(peer.address));

    return peer;
}

// The library's functions stop at the first error of the flash. But that record is
// gone from memory then, so they get further the next time.
template <typename Function>
void deleteFromMemory(Function deleteSome) {
    for (int i = 0; i < kMaxRecords && deleteSome() != 0; i++) {
    }
}

int countBonds(int type) {
    int count = 0;

    return __real_ble_store_util_count(type, &count) == 0 ? count : -1;
}

}  // namespace

struct PairingHooks {
    static void linkMayHaveBegun(uint16_t link) {
        if (active == nullptr) {
            return;
        }

        ble_gap_conn_desc connection;

        if (ble_gap_conn_find(link, &connection) == 0) {
            active->began(link);
            return;
        }

        // The library ignores a connection that arrives just after advertising was
        // stopped, and the phone would wait for answers. ble_gap_terminate() only
        // ends connections that the library knows.
        const ble_hci_lc_disconnect_cp command = {link, BLE_ERR_REM_USER_CONN_TERM};
        ble_hs_hci_cmd_tx(
            BLE_HCI_OP(BLE_HCI_OGF_LINK_CTRL, BLE_HCI_OCF_DISCONNECT_CMD), &command,
            sizeof(command), nullptr, 0);
    }

    static void linkEnded() {
        if (active != nullptr) {
            active->ended();
        }
    }

    static bool trusted() { return active != nullptr && active->client() != 0; }

    static bool mayPair() { return active != nullptr && active->mayPair(); }

    static int store(const ble_store_value_sec *bond) {
        return active != nullptr && active->store(*bond) ? 0 : BLE_HS_EREJECT;
    }

    static int storeOtherHalf(const ble_store_value_sec *bond) {
        return active != nullptr && active->storeOtherHalf(*bond)
                   ? 0
                   : BLE_HS_EREJECT;
    }
};

extern "C" {

// A connection begins.
int __wrap_ble_gap_rx_conn_complete(ble_gap_conn_complete *event,
                                    uint8_t instance) {
    const bool succeeded = event->status == 0;
    const uint16_t link = event->connection_handle;
    const int result = __real_ble_gap_rx_conn_complete(event, instance);

    if (succeeded) {
        PairingHooks::linkMayHaveBegun(link);
    }

    return result;
}

// A connection ends. The library calls this for every one, reported or not. An
// unfinished pairing fails in there, and that must not count anymore.
void __wrap_ble_sm_connection_broken(uint16_t link) {
    PairingHooks::linkEnded();
    __real_ble_sm_connection_broken(link);
}

// The first thing that the library does with a request to pair is to count the
// stored bonds. An error here refuses the request.
int __wrap_ble_store_util_count(int type, int *count) {
    return PairingHooks::mayPair() ? __real_ble_store_util_count(type, count)
                                   : BLE_HS_EREJECT;
}

// A known phone asks for a new bond. The library's own answer deletes the old one
// at once, also when the phone then fails to pair, or when it is another one that
// only uses the same address. Instead the old one is hidden from the check that
// asks this. Without a bond, the check lets the request go on.
int __wrap_ble_gap_repeat_pairing_event(const ble_gap_repeat_pairing *) {
    hideBondOnce = true;

    return BLE_GAP_REPEAT_PAIRING_RETRY;
}

int __wrap_ble_store_read_peer_sec(const ble_store_key_sec *key,
                                   ble_store_value_sec *bond) {
    if (hideBondOnce) {
        hideBondOnce = false;
        return BLE_HS_ENOENT;
    }

    return __real_ble_store_read_peer_sec(key, bond);
}

// The library stores a new bond in two halves, this one first. It ignores the
// results and says that the client is bonded in any case.
int __wrap_ble_store_write_our_sec(const ble_store_value_sec *bond) {
    return PairingHooks::store(bond);
}

int __wrap_ble_store_write_peer_sec(const ble_store_value_sec *bond) {
    return PairingHooks::storeOtherHalf(bond);
}

// Because the library says that every client is bonded, it would also store what a
// refused one subscribes to (cccd) and which features it has (csfc), until there is no
// room for others. Or it would change those of a known phone with the same address.
// An honest phone is trusted before the library stores anything of this kind.
int __wrap_ble_store_write_cccd(const ble_store_value_cccd *subscription) {
    return PairingHooks::trusted() ? __real_ble_store_write_cccd(subscription)
                                   : BLE_HS_EREJECT;
}

int __wrap_ble_store_delete_cccd(const ble_store_key_cccd *key) {
    return PairingHooks::trusted() ? __real_ble_store_delete_cccd(key)
                                   : BLE_HS_EREJECT;
}

int __wrap_ble_store_write_csfc(const ble_store_value_csfc *features) {
    return PairingHooks::trusted() ? __real_ble_store_write_csfc(features)
                                   : BLE_HS_EREJECT;
}

int __wrap_ble_store_delete_csfc(const ble_store_key_csfc *key) {
    return PairingHooks::trusted() ? __real_ble_store_delete_csfc(key)
                                   : BLE_HS_EREJECT;
}

}  // extern "C"

void PairingGuard::begin(Owner &owner) {
    owner_ = &owner;
    active = this;
}

void PairingGuard::update() {
    bool disconnect;

    {
        std::lock_guard<std::mutex> guard(mutex_);
        disconnect = pairing_.mustDisconnect(owner_->now());
    }

    const uint16_t link = link_;

    // Until it is gone, this repeats. The library doesn't mind.
    if (disconnect && link != kNoLink) {
        ble_gap_terminate(link, BLE_ERR_REM_USER_CONN_TERM);
    }
}

bool PairingGuard::mustAdvertise() {
    const uint64_t nowUs = owner_->now();

    if (link_ != kNoLink || nowUs < advertiseAtUs_) {
        return false;
    }

    advertiseAtUs_ = nowUs + kAdvertisePauseUs;

    return !ble_gap_adv_active();
}

uint32_t PairingGuard::client() {
    std::lock_guard<std::mutex> guard(mutex_);

    return pairing_.client();
}

void PairingGuard::openWindow() {
    std::lock_guard<std::mutex> guard(mutex_);
    pairing_.openWindow(owner_->now());
}

bool PairingGuard::windowOpen() {
    std::lock_guard<std::mutex> guard(mutex_);

    return pairing_.windowOpen(owner_->now());
}

bool PairingGuard::takePaired() {
    std::lock_guard<std::mutex> guard(mutex_);

    return pairing_.takePaired();
}

bool PairingGuard::deleteBonds() {
    {
        std::lock_guard<std::mutex> guard(mutex_);
        pairing_.beginForgetting();
    }

    ble_gap_adv_stop();
    // The library's task may be storing a bond right now. That is over when the
    // connection has ended.
    bool deleted = waitUntilNoLink();

    // The Bluetooth controller has a list of its own of the phones.
    ble_addr_t peers[MYNEWT_VAL(BLE_STORE_MAX_BONDS)];
    int count = 0;

    if (ble_store_util_bonded_peers(peers, &count,
                                    MYNEWT_VAL(BLE_STORE_MAX_BONDS)) == 0) {
        for (int i = 0; i < count; i++) {
            ble_hs_pvcy_remove_entry(peers[i].type, peers[i].val);
        }
    }

    deleteFromMemory(ble_store_clear);
    // Once a record is gone from memory, the library never looks for it in flash
    // again. So this makes sure that it isn't back after the next start.
    deleted = owner_->eraseFlash() && deleted;
    deleted = countBonds(BLE_STORE_OBJ_TYPE_OUR_SEC) == 0 &&
              countBonds(BLE_STORE_OBJ_TYPE_PEER_SEC) == 0 && deleted;
    std::lock_guard<std::mutex> guard(mutex_);
    pairing_.endForgetting();

    return deleted;
}

bool PairingGuard::waitUntilNoLink() {
    const uint64_t endUs = owner_->now() + kForgetPatienceUs;

    while (link_ != kNoLink) {
        if (owner_->now() >= endUs) {
            return false;
        }

        update();
        owner_->wait();
    }

    return true;
}

bool PairingGuard::encryptionChanged(uint16_t link) {
    ble_gap_conn_desc connection;

    if (link != link_ || ble_gap_conn_find(link, &connection) != 0) {
        return false;
    }

    const auto &state = connection.sec_state;
    std::lock_guard<std::mutex> guard(mutex_);
    const bool wasTrusted = pairing_.client() != 0;
    pairing_.secured(state.encrypted, state.bonded, state.key_size);

    return !wasTrusted && pairing_.client() != 0;
}

void PairingGuard::began(uint16_t link) {
    owner_->linkBegan();

    {
        std::lock_guard<std::mutex> guard(mutex_);
        pairing_.connected(owner_->now());
    }

    link_ = link;
}

void PairingGuard::ended() {
    hideBondOnce = false;
    halfStored_ = false;

    {
        std::lock_guard<std::mutex> guard(mutex_);
        pairing_.disconnected();
    }

    owner_->linkEnded();
    link_ = kNoLink;
}

bool PairingGuard::mayPair() {
    ble_gap_conn_desc connection;

    if (ble_gap_conn_find(link_, &connection) != 0) {
        return false;
    }

    std::lock_guard<std::mutex> guard(mutex_);

    return pairing_.mayPair(toPeer(connection.peer_id_addr), owner_->now());
}

bool PairingGuard::store(const ble_store_value_sec &bond) {
    {
        std::lock_guard<std::mutex> guard(mutex_);

        if (!pairing_.mayStore(toPeer(bond.peer_addr), bond.key_size)) {
            return false;
        }
    }

    // Now this phone has paired, so its old bond can go. It has to, because the
    // library writes nothing to flash when it replaces a bond.
    ble_hs_pvcy_remove_entry(bond.peer_addr.type, bond.peer_addr.val);
    halfStored_ = ble_store_util_delete_peer(&bond.peer_addr) == 0 &&
                  __real_ble_store_write_our_sec(&bond) == 0;

    if (!halfStored_) {
        storeFailed(bond);
    }

    return halfStored_;
}

bool PairingGuard::storeOtherHalf(const ble_store_value_sec &bond) {
    // The library goes on after the first half was refused. A bond that the phone
    // already had must stay then, and storeFailed() would delete it.
    if (!halfStored_) {
        return false;
    }

    halfStored_ = false;
    bool stored;

    {
        std::lock_guard<std::mutex> guard(mutex_);
        stored = pairing_.mayStoreOtherHalf(bond.key_size);
    }

    if (stored) {
        const int result = __real_ble_store_write_peer_sec(&bond);
        // Errors from there on are from the controller, about its own list of
        // phones. The bond is stored then.
        stored = result == 0 || result >= BLE_HS_ERR_HCI_BASE;
    }

    if (!stored) {
        storeFailed(bond);
        return false;
    }

    std::lock_guard<std::mutex> guard(mutex_);
    pairing_.stored();

    return true;
}

// Half a bond must not stay.
void PairingGuard::storeFailed(const ble_store_value_sec &bond) {
    {
        std::lock_guard<std::mutex> guard(mutex_);
        pairing_.drop();
    }

    deleteFromMemory([&bond] { return ble_store_util_delete_peer(&bond.peer_addr); });
}
