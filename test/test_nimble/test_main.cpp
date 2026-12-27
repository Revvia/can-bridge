// Runs the firmware's pairing rules together with the Bluetooth library's own code,
// against phones that keep to the rules and others that don't.

#include <unity.h>

#include <cstring>
#include <initializer_list>

#include "fake.h"
#include "nimble/nimble/host/include/host/ble_att.h"
#include "nimble/nimble/host/include/host/ble_gap.h"
#include "nimble/nimble/host/include/host/ble_gatt.h"
#include "nimble/nimble/host/include/host/ble_hs.h"
#include "nimble/nimble/host/include/host/ble_store.h"
#include "nimble/nimble/host/src/ble_gap_priv.h"

// PlatformIO doesn't build src/ for tests.
#include "../../src/pairing_guard.cpp"

extern "C" void ble_gatts_set_clt_cfg_perm_flags(uint8_t flags);
extern "C" int __real_ble_store_util_count(int type, int *count);

namespace {

constexpr uint64_t kSecond = 1000000;
constexpr uint8_t kPairFailed = 5;
constexpr uint8_t kPairResponse = 2;
constexpr uint8_t kAttributeError = 1;

// Does what BleLink does.
struct Adapter : PairingGuard::Owner {
    PairingGuard guard;
    int began = 0;
    int ended = 0;
    // The controller takes this long to disconnect.
    uint64_t disconnectUs = 30000;
    uint64_t terminatingUs = 0;
    // Runs at the next wait.
    void (*meanwhile)() = nullptr;

    uint64_t now() override { return fake.now_us; }

    void wait() override {
        fake.now_us += 10000;

        if (meanwhile != nullptr) {
            void (*const once)() = meanwhile;
            meanwhile = nullptr;
            once();
        }

        terminatingUs = fake.terminating ? terminatingUs + 10000 : 0;

        if (terminatingUs >= disconnectUs) {
            radio_disconnect(BLE_ERR_CONN_TERM_LOCAL);
        }
    }

    bool eraseFlash() override {
        uint32_t handle;

        return nvs_open("nimble_bond", NVS_READWRITE, &handle) == ESP_OK &&
               nvs_erase_all(handle) == ESP_OK;
    }

    void linkBegan() override { began += 1; }
    void linkEnded() override { ended += 1; }
};

Adapter *adapter = nullptr;
bool reported = false;

// Does what NimBLEServer does.
int onGapEvent(ble_gap_event *event, void *) {
    switch (event->type) {
        case BLE_GAP_EVENT_CONNECT:
            reported = event->connect.status == 0;
            break;
        case BLE_GAP_EVENT_ENC_CHANGE:
            adapter->guard.encryptionChanged(event->enc_change.conn_handle);
            break;
        case BLE_GAP_EVENT_REPEAT_PAIRING: {
            ble_gap_conn_desc connection;
            ble_gap_conn_find(event->repeat_pairing.conn_handle, &connection);
            ble_store_util_delete_peer(&connection.peer_id_addr);

            return BLE_GAP_REPEAT_PAIRING_RETRY;
        }
    }

    return 0;
}

void advertise() {
    ble_gap_adv_params params = {};
    params.conn_mode = BLE_GAP_CONN_MODE_UND;
    ble_gap_adv_start(BLE_OWN_ADDR_PUBLIC, nullptr, BLE_HS_FOREVER, &params,
                      onGapEvent, nullptr);
}

// What loop() does, until the time is over
void loopFor(uint64_t us) {
    const uint64_t end = fake.now_us + us;

    while (fake.now_us < end) {
        adapter->guard.update();

        if (adapter->guard.mustAdvertise()) {
            advertise();
        }

        adapter->wait();
    }
}

int readStatus(uint16_t, uint16_t, ble_gatt_access_ctxt *context, void *) {
    return os_mbuf_append(context->om, "ok", 2);
}

uint16_t statusHandle;

void startAdapter() {
    static const ble_uuid16_t service = BLE_UUID16_INIT(0x1234);
    static const ble_uuid16_t status = BLE_UUID16_INIT(0x5678);
    static ble_gatt_chr_def characteristics[2] = {};
    characteristics[0].uuid = &status.u;
    characteristics[0].access_cb = readStatus;
    characteristics[0].flags =
        BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_ENC | BLE_GATT_CHR_F_NOTIFY;
    characteristics[0].val_handle = &statusHandle;
    static ble_gatt_svc_def services[2] = {};
    services[0].type = BLE_GATT_SVC_TYPE_PRIMARY;
    services[0].uuid = &service.u;
    services[0].characteristics = characteristics;

    ble_hs_cfg.sm_io_cap = BLE_HS_IO_NO_INPUT_OUTPUT;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 0;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_sc_only = 0;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = ble_hs_cfg.sm_our_key_dist;
    ble_hs_cfg.store_status_cb = [](ble_store_status_event *, void *) -> int {
        return BLE_HS_ESTORE_CAP;
    };
    ble_gatts_set_clt_cfg_perm_flags(BLE_ATT_F_READ | BLE_ATT_F_READ_ENC |
                                     BLE_ATT_F_WRITE | BLE_ATT_F_WRITE_ENC);
    TEST_ASSERT_EQUAL(0, ble_gatts_count_cfg(services));
    TEST_ASSERT_EQUAL(0, ble_gatts_add_svcs(services));
    TEST_ASSERT_EQUAL(0, ble_gatts_start());
    adapter->guard.begin(*adapter);
    advertise();
}

bool trusted() { return adapter->guard.client() != 0; }

int countStored(int type) {
    int count = -1;
    TEST_ASSERT_EQUAL(0, __real_ble_store_util_count(type, &count));

    return count;
}

int bonds() {
    const int count = countStored(BLE_STORE_OBJ_TYPE_OUR_SEC);
    // Never half a bond
    TEST_ASSERT_EQUAL(count, countStored(BLE_STORE_OBJ_TYPE_PEER_SEC));

    return count;
}

// Turns it off and on again.
void restart() {
    if (adapter->guard.link() != PairingGuard::kNoLink) {
        radio_disconnect(BLE_ERR_CONN_SPVN_TMO);
    }

    fake_restart();
    Adapter *old = adapter;
    adapter = new Adapter;
    delete old;
    startAdapter();
}

struct Phone {
    uint8_t number;
    // What it says who it is
    uint8_t identityType = 0;
    uint8_t identity[6];
    uint8_t key[16] = {};
    uint8_t keySize = 16;
    bool bonding = true;

    explicit Phone(uint8_t number) : number(number) {
        memset(identity, number, sizeof(identity));
    }

    // Without report, the library still waits for answers.
    void connect(bool report = true) const {
        connectAs(BLE_ADDR_PUBLIC, number, report);
    }

    void connectAs(uint8_t type, uint8_t number, bool report = true) const {
        reported = false;

        if (!fake.advertising) {
            advertise();
        }

        uint8_t address[6];
        memset(address, number, sizeof(address));
        radio_connect(type, address);

        if (report) {
            finishReport();
        }
    }

    void finishReport() const {
        radio_version(0);
        radio_features(0);
        TEST_ASSERT_TRUE(reported);
    }

    void disconnect() const { radio_disconnect(BLE_ERR_REM_USER_CONN_TERM); }

    // Returns what kind of answer came.
    uint8_t ask() const {
        const uint8_t request[] = {1, BLE_HS_IO_NO_INPUT_OUTPUT, 0,
                                   uint8_t(bonding ? 0x09 : 0x08), keySize, 3, 3};
        fake.pairing_size = 0;
        phone_sends(CHANNEL_PAIRING, request, sizeof(request));

        return fake.pairing_size > 0 ? fake.pairing[0] : 0;
    }

    void send(uint8_t kind, uint8_t value, size_t size) const {
        uint8_t message[70];
        message[0] = kind;
        memset(message + 1, value, size);
        phone_sends(CHANNEL_PAIRING, message, size + 1);
    }

    void sendPublicKey(uint8_t key = 0x10) const { send(0x0c, key, 64); }

    // Until the link is encrypted and only its identity is missing
    void agreeOnKey() {
        static uint8_t random = 0;
        random += 1;
        send(4, random, 16);
        send(0x0d, FAKE_CHECK, 16);
        radio_ask_for_key();
        TEST_ASSERT_TRUE(fake.has_key);
        memcpy(key, fake.key, sizeof(key));
        radio_encrypted(0);
    }

    void sendIdentity() const {
        send(8, number, 16);
        uint8_t message[8] = {9, identityType};
        memcpy(message + 2, identity, sizeof(identity));
        phone_sends(CHANNEL_PAIRING, message, sizeof(message));
    }

    // Everything after connect(). Returns true when the adapter trusts it.
    bool pair() {
        if (ask() != kPairResponse) {
            return false;
        }

        sendPublicKey();
        agreeOnKey();
        sendIdentity();

        return trusted();
    }

    // Uses its key of an earlier pairing, after connect().
    bool encrypt() const {
        radio_ask_for_key();

        // With another key, the encryption fails.
        if (!fake.has_key || memcmp(fake.key, key, sizeof(key)) != 0) {
            return false;
        }

        radio_encrypted(0);

        return trusted();
    }

    bool comesBack() const {
        connect();
        const bool result = encrypt();
        disconnect();

        return result;
    }

    // Returns true when it may read the status.
    bool reads() const {
        const uint8_t request[] = {0x0a, uint8_t(statusHandle & 0xff),
                                   uint8_t(statusHandle >> 8)};
        fake.attribute_size = 0;
        phone_sends(CHANNEL_ATTRIBUTES, request, sizeof(request));
        TEST_ASSERT_GREATER_THAN(0, fake.attribute_size);

        return fake.attribute[0] != kAttributeError;
    }

    // Turns notifications of the status on or off. Returns true when it may.
    bool subscribes(bool on = true) const {
        const uint16_t handle = statusHandle + 1;
        const uint8_t request[] = {0x12, uint8_t(handle & 0xff),
                                   uint8_t(handle >> 8), on, 0};
        fake.attribute_size = 0;
        phone_sends(CHANNEL_ATTRIBUTES, request, sizeof(request));
        TEST_ASSERT_GREATER_THAN(0, fake.attribute_size);

        return fake.attribute[0] != kAttributeError;
    }
};

// A phone that has paired and left again
Phone pairedPhone(uint8_t number) {
    Phone phone(number);
    adapter->guard.openWindow();
    phone.connect();
    TEST_ASSERT_TRUE(phone.pair());
    TEST_ASSERT_TRUE(adapter->guard.takePaired());
    phone.disconnect();

    return phone;
}

}  // namespace

void setUp() {
    fake_start();
    adapter = new Adapter;
    startAdapter();
}

void tearDown() {
    delete adapter;
    adapter = nullptr;
}

void pairs_only_while_the_window_is_open() {
    Phone phone(0xa1);
    phone.connect();
    TEST_ASSERT_FALSE(phone.reads());
    TEST_ASSERT_EQUAL(kPairFailed, phone.ask());
    TEST_ASSERT_EQUAL(0, bonds());
    phone.disconnect();
    adapter->guard.openWindow();
    phone.connect();
    TEST_ASSERT_TRUE(phone.pair());
    TEST_ASSERT_TRUE(phone.reads());
    TEST_ASSERT_TRUE(adapter->guard.takePaired());
    TEST_ASSERT_FALSE(adapter->guard.windowOpen());
    TEST_ASSERT_EQUAL(1, bonds());
    // Only the first time is news.
    TEST_ASSERT_FALSE(adapter->guard.encryptionChanged(adapter->guard.link()));
    // Asking again changes nothing.
    TEST_ASSERT_EQUAL(kPairFailed, phone.ask());
    TEST_ASSERT_TRUE(trusted());
    phone.disconnect();
    TEST_ASSERT_FALSE(trusted());

    TEST_ASSERT_TRUE(phone.comesBack());
    TEST_ASSERT_FALSE(adapter->guard.takePaired());
    Phone other(0xa2);
    other.connect();
    TEST_ASSERT_EQUAL(kPairFailed, other.ask());
    other.disconnect();
    // Another one with the same address
    TEST_ASSERT_FALSE(Phone(0xa1).comesBack());
    restart();
    TEST_ASSERT_TRUE(phone.comesBack());
}

// The library would refuse everyone with sm_sc_only: it then also wants the code that
// this device can't show.
void the_setting_for_only_secure_connections_would_refuse_all_reads() {
    for (const bool only : {false, true}) {
        ble_hs_cfg.sm_sc_only = only;
        adapter->guard.openWindow();
        Phone phone(0xa1);
        phone.connect();
        TEST_ASSERT_TRUE(phone.pair());
        TEST_ASSERT_EQUAL(!only, phone.reads());

        if (only) {
            TEST_ASSERT_EQUAL(BLE_ATT_ERR_INSUFFICIENT_AUTHEN, fake.attribute[4]);
        }

        phone.disconnect();
    }
}

void works_before_the_library_reports_the_connection() {
    adapter->guard.openWindow();
    Phone phone(0xa1);
    phone.connect(false);
    TEST_ASSERT_TRUE(phone.pair());
    TEST_ASSERT_TRUE(phone.reads());
    const uint32_t client = adapter->guard.client();
    phone.finishReport();
    TEST_ASSERT_EQUAL(client, adapter->guard.client());
    TEST_ASSERT_TRUE(phone.reads());
    phone.disconnect();
    phone.connect(false);
    TEST_ASSERT_TRUE(phone.encrypt());
    phone.finishReport();
    TEST_ASSERT_TRUE(trusted());
    phone.disconnect();

    // The report comes in the middle.
    adapter->guard.openWindow();
    Phone other(0xa2);
    other.connect(false);
    TEST_ASSERT_EQUAL(kPairResponse, other.ask());
    radio_version(0);
    other.sendPublicKey();
    other.agreeOnKey();
    radio_features(0);
    other.sendIdentity();
    TEST_ASSERT_TRUE(trusted());
    TEST_ASSERT_EQUAL(2, bonds());
}

void nothing_stays_from_a_connection_that_was_never_reported() {
    Phone phone = pairedPhone(0xa1);

    for (const uint8_t reason :
         {BLE_ERR_CONN_ESTABLISHMENT, BLE_ERR_CONN_SPVN_TMO,
          BLE_ERR_REM_USER_CONN_TERM}) {
        const int ended = adapter->ended;
        phone.connect(false);
        TEST_ASSERT_TRUE(phone.encrypt());
        radio_disconnect(reason);
        TEST_ASSERT_FALSE(reported);
        TEST_ASSERT_FALSE(trusted());
        TEST_ASSERT_EQUAL(ended + 1, adapter->ended);
        TEST_ASSERT_EQUAL(adapter->began, adapter->ended);
        TEST_ASSERT_EQUAL_HEX16(PairingGuard::kNoLink, adapter->guard.link());
        // The next one with the same number isn't trusted.
        Phone other(0xa2);
        other.connect(false);
        TEST_ASSERT_FALSE(trusted());
        TEST_ASSERT_EQUAL(kPairFailed, other.ask());
        other.disconnect();
    }
}

void advertises_again_after_every_kind_of_end() {
    for (const bool report : {true, false}) {
        for (const uint8_t reason :
             {BLE_ERR_CONN_ESTABLISHMENT, BLE_ERR_CONN_SPVN_TMO,
              BLE_ERR_REM_USER_CONN_TERM}) {
            Phone(0xa1).connect(report);
            loopFor(kSecond);
            TEST_ASSERT_FALSE(fake.advertising);
            radio_disconnect(reason);
            loopFor(kSecond);
            TEST_ASSERT_TRUE(fake.advertising);
        }
    }
}

void a_failed_connection_changes_nothing() {
    Phone phone = pairedPhone(0xa1);
    phone.connect();
    TEST_ASSERT_TRUE(phone.encrypt());
    const int began = adapter->began;
    ble_gap_conn_complete failed = {};
    failed.status = BLE_ERR_DIR_ADV_TMO;
    failed.connection_handle = adapter->guard.link();
    ble_gap_rx_conn_complete(&failed, 0);
    TEST_ASSERT_EQUAL(began, adapter->began);
    TEST_ASSERT_TRUE(trusted());
}

// The controller had accepted the connection just before it was told to stop. The
// library then ignores it, so the phone would wait for answers that never come.
void a_connection_that_the_library_ignores_is_ended() {
    TEST_ASSERT_EQUAL(0, ble_gap_adv_stop());
    fake.advertising = true;
    const uint8_t address[6] = {9, 9, 9, 9, 9, 9};
    radio_connect(BLE_ADDR_PUBLIC, address);
    TEST_ASSERT_TRUE(fake.terminating);
    TEST_ASSERT_EQUAL(0, adapter->began);
    TEST_ASSERT_EQUAL_HEX16(PairingGuard::kNoLink, adapter->guard.link());
    loopFor(kSecond);
    TEST_ASSERT_FALSE(fake.terminating);
    TEST_ASSERT_EQUAL(0, adapter->ended);
    TEST_ASSERT_TRUE(fake.advertising);
    TEST_ASSERT_TRUE(pairedPhone(0xa1).comesBack());
}

void silent_clients_have_to_go() {
    // It answers nothing, only half, with an error, or everything.
    for (int answers = 0; answers < 4; answers++) {
        Phone(0xa1).connect(false);

        if (answers > 0) {
            radio_version(0);
        }

        if (answers > 1) {
            radio_features(answers == 2 ? BLE_ERR_LMP_LL_RSP_TMO : 0);
        }

        loopFor(Pairing::kPatienceUs - kSecond);
        TEST_ASSERT_NOT_EQUAL(PairingGuard::kNoLink, adapter->guard.link());
        loopFor(2 * kSecond);
        TEST_ASSERT_EQUAL_HEX16(PairingGuard::kNoLink, adapter->guard.link());
        TEST_ASSERT_TRUE(fake.advertising);
    }
}

void either_number_of_a_connection_works() {
    for (const uint16_t link : {1, 0, 1}) {
        fake.link = link;
        TEST_ASSERT_TRUE(pairedPhone(0xa1 + link).comesBack());
    }

    TEST_ASSERT_EQUAL(2, bonds());
}

// The library answers a copy of its own key with an error, but it goes on when the
// right one follows.
void one_window_gives_one_bond_whatever_fails_before() {
    adapter->guard.openWindow();
    Phone attacker(0xb0);
    attacker.connect();
    TEST_ASSERT_EQUAL(kPairResponse, attacker.ask());
    attacker.sendPublicKey(FAKE_PUBLIC_KEY);
    TEST_ASSERT_EQUAL(kPairFailed, fake.pairing[0]);
    attacker.sendPublicKey();
    attacker.agreeOnKey();
    attacker.sendIdentity();
    // Whoever is first gets the bond, but the window is over and the LED shows it.
    TEST_ASSERT_EQUAL(1, bonds());
    TEST_ASSERT_TRUE(adapter->guard.takePaired());
    TEST_ASSERT_FALSE(adapter->guard.windowOpen());
    attacker.disconnect();

    for (uint8_t number = 0xb1; number < 0xb4; number++) {
        Phone next(number);
        next.connect();
        TEST_ASSERT_EQUAL(kPairFailed, next.ask());
        next.disconnect();
    }

    TEST_ASSERT_EQUAL(1, bonds());
}

void failed_attempts_leave_the_window_open() {
    adapter->guard.openWindow();
    Phone phone(0xa1);
    phone.connect();
    TEST_ASSERT_EQUAL(kPairResponse, phone.ask());
    phone.send(5, 8, 1);
    TEST_ASSERT_FALSE(trusted());
    TEST_ASSERT_TRUE(adapter->guard.windowOpen());
    TEST_ASSERT_TRUE(phone.pair());
    TEST_ASSERT_EQUAL(1, bonds());
}

void short_keys_are_never_stored() {
    adapter->guard.openWindow();

    for (uint8_t size = 7; size < 16; size++) {
        Phone phone(size);
        phone.keySize = size;
        phone.connect();
        TEST_ASSERT_FALSE(phone.pair());
        TEST_ASSERT_EQUAL(0, bonds());
        loopFor(kSecond);
        TEST_ASSERT_EQUAL_HEX16(PairingGuard::kNoLink, adapter->guard.link());
    }

    TEST_ASSERT_TRUE(adapter->guard.windowOpen());
    TEST_ASSERT_FALSE(adapter->guard.takePaired());
    pairedPhone(0xa1);
}

void phones_without_bonding_are_not_trusted() {
    adapter->guard.openWindow();
    Phone phone(0xa1);
    phone.bonding = false;
    phone.connect();
    TEST_ASSERT_FALSE(phone.pair());
    TEST_ASSERT_EQUAL(0, bonds());
    TEST_ASSERT_FALSE(adapter->guard.takePaired());
}

void impossible_identities_are_never_stored() {
    Phone owner = pairedPhone(0xa1);

    for (const uint8_t type : {0, 1, 2, 3, 0xff}) {
        Phone attacker(0xb1);
        attacker.identityType = type;

        // With the types that exist, the address 0
        if (type < 2) {
            memset(attacker.identity, 0, sizeof(attacker.identity));
        }

        adapter->guard.openWindow();
        attacker.connect();
        TEST_ASSERT_FALSE(attacker.pair());
        TEST_ASSERT_EQUAL(1, bonds());
        TEST_ASSERT_FALSE(adapter->guard.takePaired());
        attacker.disconnect();
        TEST_ASSERT_TRUE(owner.comesBack());
    }

    // It comes from the address 0.
    Phone nobody(0);
    nobody.connect();
    TEST_ASSERT_EQUAL(kPairFailed, nobody.ask());
    nobody.disconnect();
    TEST_ASSERT_TRUE(owner.comesBack());
    TEST_ASSERT_EQUAL(1, bonds());
    // The other type of address is fine.
    Phone other(0xc1);
    other.identityType = 1;
    adapter->guard.openWindow();
    other.connect();
    TEST_ASSERT_TRUE(other.pair());
}

void the_old_bond_stays_until_a_new_one_is_complete() {
    Phone owner = pairedPhone(0xa1);

    // Someone else with the same address gets up to a different step each time.
    for (int steps = 1; steps <= 4; steps++) {
        Phone attacker(0xa1);
        adapter->guard.openWindow();
        attacker.connect();
        TEST_ASSERT_EQUAL(kPairResponse, attacker.ask());

        if (steps > 1) {
            attacker.sendPublicKey();
        }

        if (steps > 2) {
            attacker.agreeOnKey();
        }

        if (steps > 3) {
            // It says that it is somebody else.
            memset(attacker.identity, 0xb1, sizeof(attacker.identity));
            attacker.sendIdentity();
            TEST_ASSERT_TRUE(trusted());
        }

        attacker.disconnect();
        TEST_ASSERT_TRUE(owner.comesBack());
        TEST_ASSERT_EQUAL(steps > 3 ? 2 : 1, bonds());
    }
}

void a_known_phone_is_asked_for_its_key_after_a_failed_attempt() {
    Phone owner = pairedPhone(0xa1);
    adapter->guard.openWindow();
    Phone other(0xa1);
    other.connect();
    TEST_ASSERT_EQUAL(kPairResponse, other.ask());
    other.disconnect();
    owner.connect();
    TEST_ASSERT_FALSE(owner.reads());
    // Not that it has to pair
    TEST_ASSERT_EQUAL(BLE_ATT_ERR_INSUFFICIENT_ENC, fake.attribute[4]);
}

void pairing_again_replaces_the_bond_also_in_flash() {
    Phone phone = pairedPhone(0xa1);
    pairedPhone(0xa2);
    const Phone old = phone;
    adapter->guard.openWindow();
    phone.connect();
    TEST_ASSERT_TRUE(phone.pair());
    phone.disconnect();
    TEST_ASSERT_EQUAL(2, bonds());
    TEST_ASSERT_EQUAL(2, fake.phone_count);

    for (int i = 0; i < 2; i++) {
        TEST_ASSERT_FALSE(old.comesBack());
        TEST_ASSERT_TRUE(phone.comesBack());
        restart();
    }
}

// Most phones change their address all the time. The controller recognizes a phone that
// has paired and tells its real address, with a type of its own.
void a_changing_address_is_no_problem() {
    for (const uint8_t type : {BLE_ADDR_PUBLIC, BLE_ADDR_RANDOM}) {
        Phone phone(0xa1 + type);
        phone.identityType = type;
        const uint8_t recognized =
            type == BLE_ADDR_PUBLIC ? BLE_ADDR_PUBLIC_ID : BLE_ADDR_RANDOM_ID;

        // The second time, it had forgotten the adapter. The third time, the
        // adapter's controller already knows it.
        for (int i = 0; i < 3; i++) {
            adapter->guard.openWindow();

            if (i < 2) {
                phone.connectAs(BLE_ADDR_RANDOM, 0x40 + i);
            } else {
                phone.connectAs(recognized, phone.number);
            }

            TEST_ASSERT_TRUE(phone.pair());
            phone.disconnect();
            TEST_ASSERT_EQUAL(1 + type, bonds());
            TEST_ASSERT_EQUAL(1 + type, fake.phone_count);
            phone.connectAs(recognized, phone.number);
            TEST_ASSERT_TRUE(phone.encrypt());
            phone.disconnect();
        }
    }
}

void refused_phones_change_nothing_that_is_stored() {
    Phone owner = pairedPhone(0xa1);
    owner.connect();
    TEST_ASSERT_TRUE(owner.encrypt());
    TEST_ASSERT_TRUE(owner.subscribes());
    owner.disconnect();
    adapter->guard.openWindow();
    // What the library calls when a phone says that it has other features
    ble_store_key_csfc features = {};
    memcpy(features.peer_addr.val, owner.identity, sizeof(owner.identity));

    // More than there is room for. The last one says that it is the owner.
    for (uint8_t number = 0x20; number <= 0x48; number++) {
        Phone refused(number);
        refused.keySize = 7;

        if (number == 0x48) {
            memcpy(refused.identity, owner.identity, sizeof(owner.identity));
        }

        refused.connect();
        TEST_ASSERT_FALSE(refused.pair());
        TEST_ASSERT_FALSE(refused.subscribes());
        TEST_ASSERT_FALSE(refused.subscribes(false));
        TEST_ASSERT_EQUAL(BLE_HS_EREJECT, ble_store_delete_csfc(&features));
        refused.disconnect();
        TEST_ASSERT_EQUAL(1, countStored(BLE_STORE_OBJ_TYPE_CCCD));
        TEST_ASSERT_EQUAL(1, countStored(BLE_STORE_OBJ_TYPE_CSFC));
    }

    TEST_ASSERT_TRUE(adapter->guard.windowOpen());

    // An honest one may also subscribe before its pairing is complete.
    for (const bool early : {false, true}) {
        Phone phone(0xa2 + early);
        adapter->guard.openWindow();
        phone.connect();
        TEST_ASSERT_EQUAL(kPairResponse, phone.ask());
        phone.sendPublicKey();
        phone.agreeOnKey();
        TEST_ASSERT_TRUE(!early || phone.subscribes());
        phone.sendIdentity();
        TEST_ASSERT_TRUE(early || phone.subscribes());
        phone.disconnect();
        TEST_ASSERT_EQUAL(2 + early, countStored(BLE_STORE_OBJ_TYPE_CCCD));
        TEST_ASSERT_EQUAL(2 + early, countStored(BLE_STORE_OBJ_TYPE_CSFC));
    }

    restart();
    TEST_ASSERT_EQUAL(3, countStored(BLE_STORE_OBJ_TYPE_CCCD));
    owner.connect();
    TEST_ASSERT_TRUE(owner.encrypt());
    TEST_ASSERT_TRUE(owner.subscribes(false));
    TEST_ASSERT_EQUAL(2, countStored(BLE_STORE_OBJ_TYPE_CCCD));
    TEST_ASSERT_EQUAL(0, ble_store_delete_csfc(&features));
}

void known_phone_does_not_use_up_the_window() {
    Phone phone = pairedPhone(0xa1);
    adapter->guard.openWindow();
    TEST_ASSERT_TRUE(phone.comesBack());
    TEST_ASSERT_TRUE(adapter->guard.windowOpen());
    TEST_ASSERT_FALSE(adapter->guard.takePaired());
}

void another_window_or_forgetting_stops_a_pairing() {
    for (const bool forget : {false, true}) {
        for (int steps = 0; steps < 3; steps++) {
            adapter->guard.openWindow();
            Phone phone(0xb1);
            phone.connect(steps > 0);
            phone.ask();
            phone.sendPublicKey();

            if (steps > 1) {
                phone.agreeOnKey();
            }

            if (forget) {
                // The controller doesn't disconnect in time.
                adapter->disconnectUs = UINT64_MAX;
                TEST_ASSERT_FALSE(adapter->guard.deleteBonds());
            } else {
                adapter->guard.openWindow();
            }

            if (steps <= 1) {
                phone.agreeOnKey();
            }

            phone.sendIdentity();
            TEST_ASSERT_FALSE(trusted());
            TEST_ASSERT_EQUAL(0, bonds());
            TEST_ASSERT_EQUAL(0, flash_bonds());
            TEST_ASSERT_FALSE(adapter->guard.takePaired());
            adapter->disconnectUs = 30000;
            loopFor(kSecond);
            TEST_ASSERT_EQUAL_HEX16(PairingGuard::kNoLink, adapter->guard.link());
            TEST_ASSERT_FALSE(phone.comesBack());
        }
    }
}

// The button acts on the other core, so also between the two halves of a bond.
void another_window_between_the_halves_of_a_bond_stops_it() {
    adapter->guard.openWindow();
    Phone phone(0xa1);
    phone.connect();
    TEST_ASSERT_EQUAL(kPairResponse, phone.ask());
    phone.sendPublicKey();
    phone.agreeOnKey();
    fake.at_flash_change = [] { adapter->guard.openWindow(); };
    phone.sendIdentity();
    TEST_ASSERT_NULL(fake.at_flash_change);
    TEST_ASSERT_FALSE(trusted());
    TEST_ASSERT_EQUAL(0, bonds());
    TEST_ASSERT_EQUAL(0, flash_bonds());
    TEST_ASSERT_FALSE(adapter->guard.takePaired());
    phone.disconnect();
    TEST_ASSERT_FALSE(phone.comesBack());
}

void forgetting_leaves_nothing() {
    Phone phones[] = {pairedPhone(0xa1), pairedPhone(0xa2), pairedPhone(0xa3)};
    TEST_ASSERT_EQUAL(3, fake.phone_count);
    phones[1].connect();
    TEST_ASSERT_TRUE(phones[1].encrypt());
    TEST_ASSERT_TRUE(adapter->guard.deleteBonds());
    TEST_ASSERT_EQUAL_HEX16(PairingGuard::kNoLink, adapter->guard.link());
    TEST_ASSERT_FALSE(adapter->guard.windowOpen());
    TEST_ASSERT_EQUAL(0, bonds());
    TEST_ASSERT_EQUAL(0, flash_bonds());
    TEST_ASSERT_EQUAL(0, fake.phone_count);
    advertise();
    adapter->guard.openWindow();
    TEST_ASSERT_TRUE(adapter->guard.deleteBonds());
    TEST_ASSERT_FALSE(adapter->guard.windowOpen());
    // Nobody could connect meanwhile.
    TEST_ASSERT_FALSE(fake.advertising);
    loopFor(kSecond);
    TEST_ASSERT_TRUE(fake.advertising);

    for (int i = 0; i < 2; i++) {
        for (const Phone &phone : phones) {
            TEST_ASSERT_FALSE(phone.comesBack());
        }

        restart();
    }

    TEST_ASSERT_TRUE(pairedPhone(0xa1).comesBack());
}

// The library's task is in the middle of storing a bond when the button says that
// everything has to go.
void forgetting_waits_for_a_bond_that_is_being_stored() {
    static Phone phone(0xa1);
    phone = Phone(0xa1);
    adapter->guard.openWindow();
    phone.connect();
    phone.ask();
    phone.sendPublicKey();
    phone.agreeOnKey();
    adapter->meanwhile = [] { phone.sendIdentity(); };
    TEST_ASSERT_TRUE(adapter->guard.deleteBonds());
    TEST_ASSERT_EQUAL(0, bonds());
    TEST_ASSERT_FALSE(adapter->guard.takePaired());
    TEST_ASSERT_FALSE(phone.comesBack());
}

void nobody_who_connects_while_forgetting_gets_in() {
    static Phone phone = pairedPhone(0xa1);
    phone = pairedPhone(0xa1);
    Phone other(0xa2);
    other.connect();
    adapter->meanwhile = [] {
        radio_disconnect(BLE_ERR_REM_USER_CONN_TERM);
        phone.connect();
        TEST_ASSERT_FALSE(phone.encrypt());
    };
    TEST_ASSERT_TRUE(adapter->guard.deleteBonds());
    TEST_ASSERT_FALSE(trusted());
    TEST_ASSERT_FALSE(phone.comesBack());
}

void a_broken_flash_is_reported_and_trusted_with_nothing() {
    // Every change that a new bond needs fails once.
    for (int changes = 0; changes < 2; changes++) {
        adapter->guard.openWindow();
        Phone phone(0xa1);
        phone.connect();
        fake.flash_changes_left = changes;
        TEST_ASSERT_FALSE(phone.pair());
        TEST_ASSERT_FALSE(adapter->guard.takePaired());
        TEST_ASSERT_EQUAL(0, bonds());
        loopFor(kSecond);
        fake.flash_changes_left = -1;
        TEST_ASSERT_FALSE(phone.comesBack());
        TEST_ASSERT_TRUE(adapter->guard.deleteBonds());
    }

    for (int changes = 0; changes < 6; changes++) {
        Phone phone = pairedPhone(0xa1);
        pairedPhone(0xa2);
        fake.flash_changes_left = changes;
        TEST_ASSERT_FALSE(adapter->guard.deleteBonds());
        // At least until the next start, nobody gets in.
        TEST_ASSERT_EQUAL(0, bonds());
        // Also when nothing is left to delete in memory
        TEST_ASSERT_FALSE(adapter->guard.deleteBonds());
        fake.flash_changes_left = -1;
        TEST_ASSERT_TRUE(adapter->guard.deleteBonds());
        restart();
        TEST_ASSERT_EQUAL(0, bonds());
        TEST_ASSERT_FALSE(phone.comesBack());
    }
}

// The old key would work again after the next start.
void a_bond_that_flash_keeps_is_not_replaced() {
    pairedPhone(0xa1);
    Phone phone(0xa1);
    adapter->guard.openWindow();
    phone.connect();
    TEST_ASSERT_EQUAL(kPairResponse, phone.ask());
    phone.sendPublicKey();
    phone.agreeOnKey();
    // Only the first change fails: deleting the old bond.
    fake.flash_changes_left = 0;
    fake.at_flash_change = [] { fake.flash_changes_left = -1; };
    phone.sendIdentity();
    TEST_ASSERT_EQUAL(-1, fake.flash_changes_left);
    TEST_ASSERT_FALSE(trusted());
    TEST_ASSERT_FALSE(adapter->guard.takePaired());
    phone.disconnect();
    TEST_ASSERT_EQUAL(0, bonds());
}

// Then the phone's changing address isn't recognized, but it has paired.
void a_full_list_in_the_controller_does_not_break_the_bond() {
    fake.phone_list_full = true;
    Phone phone = pairedPhone(0xa1);
    TEST_ASSERT_EQUAL(1, bonds());
    TEST_ASSERT_TRUE(phone.comesBack());
    TEST_ASSERT_TRUE(adapter->guard.deleteBonds());
}

void a_full_store_refuses_and_keeps_everything() {
    for (uint8_t number = 1; number <= 8; number++) {
        pairedPhone(number);
    }

    adapter->guard.openWindow();
    Phone phone(9);
    phone.connect();
    TEST_ASSERT_EQUAL(kPairFailed, phone.ask());
    phone.disconnect();
    TEST_ASSERT_EQUAL(8, bonds());
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(pairs_only_while_the_window_is_open);
    RUN_TEST(the_setting_for_only_secure_connections_would_refuse_all_reads);
    RUN_TEST(works_before_the_library_reports_the_connection);
    RUN_TEST(nothing_stays_from_a_connection_that_was_never_reported);
    RUN_TEST(advertises_again_after_every_kind_of_end);
    RUN_TEST(a_failed_connection_changes_nothing);
    RUN_TEST(a_connection_that_the_library_ignores_is_ended);
    RUN_TEST(silent_clients_have_to_go);
    RUN_TEST(either_number_of_a_connection_works);
    RUN_TEST(one_window_gives_one_bond_whatever_fails_before);
    RUN_TEST(failed_attempts_leave_the_window_open);
    RUN_TEST(short_keys_are_never_stored);
    RUN_TEST(phones_without_bonding_are_not_trusted);
    RUN_TEST(impossible_identities_are_never_stored);
    RUN_TEST(the_old_bond_stays_until_a_new_one_is_complete);
    RUN_TEST(a_known_phone_is_asked_for_its_key_after_a_failed_attempt);
    RUN_TEST(pairing_again_replaces_the_bond_also_in_flash);
    RUN_TEST(a_changing_address_is_no_problem);
    RUN_TEST(refused_phones_change_nothing_that_is_stored);
    RUN_TEST(known_phone_does_not_use_up_the_window);
    RUN_TEST(another_window_or_forgetting_stops_a_pairing);
    RUN_TEST(another_window_between_the_halves_of_a_bond_stops_it);
    RUN_TEST(forgetting_leaves_nothing);
    RUN_TEST(forgetting_waits_for_a_bond_that_is_being_stored);
    RUN_TEST(nobody_who_connects_while_forgetting_gets_in);
    RUN_TEST(a_broken_flash_is_reported_and_trusted_with_nothing);
    RUN_TEST(a_bond_that_flash_keeps_is_not_replaced);
    RUN_TEST(a_full_list_in_the_controller_does_not_break_the_bond);
    RUN_TEST(a_full_store_refuses_and_keeps_everything);
    return UNITY_END();
}
