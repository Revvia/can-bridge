#include "fake.h"

#include "nimble/nimble/host/src/ble_hs_priv.h"
#include "nimble/nimble/host/src/ble_hs_resolv_priv.h"
#include "nimble/nimble/transport/include/nimble/transport.h"
#include "nimble/porting/nimble/include/mem/mem.h"

struct Fake fake;

// Flash

enum { kEntries = 100 };

static struct {
    char key[16];
    size_t size;
    uint8_t value[200];
} flash[kEntries];

static int find(const char *key) {
    for (int i = 0; i < kEntries; i++) {
        if (strcmp(flash[i].key, key) == 0) {
            return i;
        }
    }

    return -1;
}

static bool flash_fails_now(void) {
    if (fake.flash_changes_left < 0) {
        return false;
    }

    if (fake.flash_changes_left == 0) {
        return true;
    }

    fake.flash_changes_left -= 1;

    return false;
}

static bool flash_fails(void) {
    const bool fails = flash_fails_now();
    void (*const once)(void) = fake.at_flash_change;
    fake.at_flash_change = NULL;

    if (once != NULL) {
        once();
    }

    return fails;
}

void flash_erase(void) { memset(flash, 0, sizeof(flash)); }

int flash_bonds(void) {
    int count = 0;

    for (int i = 0; i < kEntries; i++) {
        count += strstr(flash[i].key, "_sec_") != NULL &&
                 strncmp(flash[i].key, "c", 1) != 0;
    }

    return count;
}

esp_err_t nvs_open(const char *space, int mode, uint32_t *handle) {
    assert(strcmp(space, "nimble_bond") == 0);
    *handle = 1;

    return ESP_OK;
}
void nvs_close(uint32_t handle) {}
esp_err_t nvs_commit(uint32_t handle) { return ESP_OK; }

esp_err_t nvs_get_blob(uint32_t handle, const char *key, void *value,
                       size_t *size) {
    const int i = find(key);

    if (i < 0) {
        return ESP_ERR_NVS_NOT_FOUND;
    }

    if (value != NULL) {
        assert(*size >= flash[i].size);
        memcpy(value, flash[i].value, flash[i].size);
    }

    *size = flash[i].size;

    return ESP_OK;
}

esp_err_t nvs_set_blob(uint32_t handle, const char *key, const void *value,
                       size_t size) {
    if (flash_fails()) {
        return ESP_FAIL;
    }

    int i = find(key);
    i = i < 0 ? find("") : i;
    assert(i >= 0 && size <= sizeof(flash[i].value));
    strcpy(flash[i].key, key);
    flash[i].size = size;
    memcpy(flash[i].value, value, size);

    return ESP_OK;
}

esp_err_t nvs_erase_key(uint32_t handle, const char *key) {
    if (flash_fails()) {
        return ESP_FAIL;
    }

    const int i = find(key);

    if (i < 0) {
        return ESP_ERR_NVS_NOT_FOUND;
    }

    memset(&flash[i], 0, sizeof(flash[i]));

    return ESP_OK;
}

esp_err_t nvs_erase_all(uint32_t handle) {
    if (flash_fails()) {
        return ESP_FAIL;
    }

    flash_erase();

    return ESP_OK;
}

// Operating system

static bool locked;

void ble_hs_lock(void) {
    assert(!locked);
    locked = true;
}
void ble_hs_unlock(void) {
    assert(locked);
    locked = false;
}
void ble_hs_lock_nested(void) {}
void ble_hs_unlock_nested(void) {}
int ble_hs_locked_by_cur_task(void) { return locked; }

ble_npl_time_t ble_npl_time_get(void) { return fake.now_us / 1000; }
ble_npl_time_t ble_npl_time_ms_to_ticks32(uint32_t ms) { return ms; }
ble_npl_error_t ble_npl_time_ms_to_ticks(uint32_t ms, ble_npl_time_t *ticks) {
    *ticks = ms;

    return 0;
}
uint32_t ble_npl_hw_enter_critical(void) { return 0; }
void ble_npl_hw_exit_critical(uint32_t state) {}
ble_npl_error_t ble_npl_mutex_init(struct ble_npl_mutex *mutex) { return 0; }
ble_npl_error_t ble_npl_mutex_deinit(struct ble_npl_mutex *mutex) { return 0; }
ble_npl_error_t ble_npl_mutex_pend(struct ble_npl_mutex *mutex,
                                   ble_npl_time_t timeout) {
    return 0;
}
ble_npl_error_t ble_npl_mutex_release(struct ble_npl_mutex *mutex) { return 0; }
ble_npl_error_t ble_npl_sem_init(struct ble_npl_sem *sem, uint16_t tokens) {
    return 0;
}
ble_npl_error_t ble_npl_sem_deinit(struct ble_npl_sem *sem) { return 0; }
ble_npl_error_t ble_npl_sem_pend(struct ble_npl_sem *sem, ble_npl_time_t timeout) {
    return 0;
}
ble_npl_error_t ble_npl_sem_release(struct ble_npl_sem *sem) { return 0; }
uint16_t ble_npl_sem_get_count(struct ble_npl_sem *sem) { return 0; }
void ble_npl_event_init(struct ble_npl_event *event, ble_npl_event_fn *function,
                        void *arg) {}
void ble_npl_eventq_put(struct ble_npl_eventq *queue,
                        struct ble_npl_event *event) {}

void *nimble_platform_mem_malloc(size_t size) { return malloc(size); }
void nimble_platform_mem_free(void *memory) { free(memory); }

// What ble_hs.c has

uint16_t ble_hs_max_attrs;
uint16_t ble_hs_max_services;
uint16_t ble_hs_max_client_configs;

int ble_hs_is_enabled(void) { return 1; }
void ble_hs_sched_reset(int reason) { assert(false); }
void ble_hs_hw_error(uint8_t code) { assert(false); }
void ble_hs_timer_resched(void) {}
void ble_hs_notifications_sched(void) {}
void ble_hs_wakeup_tx(void) {}
void ble_hs_enqueue_hci_event(uint8_t *event) { assert(false); }

// Buffers

static struct os_mempool pool;
static struct os_mbuf_pool buffers;
static os_membuf_t memory[OS_MEMPOOL_SIZE(24, 400)];

static struct os_mbuf *buffer(void) {
    struct os_mbuf *om = os_mbuf_get_pkthdr(&buffers, 0);
    assert(om != NULL);

    return om;
}

// Radio

// Linked in front of the library's own (see platformio.ini)
int __wrap_ble_hs_hci_cmd_tx(uint16_t opcode, const void *command, uint8_t size,
                             void *answer, uint8_t answer_size) {
    const uint8_t *bytes = command;

    if (answer != NULL) {
        memset(answer, 0, answer_size);
    }

    switch (opcode) {
        case BLE_HCI_OP(BLE_HCI_OGF_LE, BLE_HCI_OCF_LE_SET_ADV_ENABLE):
            fake.advertising = bytes[0] != 0;
            break;
        case BLE_HCI_OP(BLE_HCI_OGF_LINK_CTRL, BLE_HCI_OCF_DISCONNECT_CMD):
            assert(get_le16(bytes) == fake.link);
            fake.terminating = true;
            break;
        case BLE_HCI_OP(BLE_HCI_OGF_LE, BLE_HCI_OCF_LE_LT_KEY_REQ_REPLY):
            fake.has_key = true;
            memcpy(fake.key, bytes + 2, 16);
            memcpy(answer, command, 2);
            break;
        case BLE_HCI_OP(BLE_HCI_OGF_LE, BLE_HCI_OCF_LE_LT_KEY_REQ_NEG_REPLY):
            fake.has_key = false;
            memcpy(answer, command, 2);
            break;
        case BLE_HCI_OP(BLE_HCI_OGF_LE, BLE_HCI_OCF_LE_ADD_RESOLV_LIST):
            if (fake.phone_list_full) {
                return BLE_HS_HCI_ERR(BLE_ERR_MEM_CAPACITY);
            }

            assert(fake.phone_count < 20);
            memcpy(fake.phones[fake.phone_count], bytes, 7);
            fake.phone_count += 1;
            break;
        case BLE_HCI_OP(BLE_HCI_OGF_LE, BLE_HCI_OCF_LE_RMV_RESOLV_LIST):
            for (int i = 0; i < fake.phone_count; i++) {
                if (memcmp(fake.phones[i], bytes, 7) == 0) {
                    fake.phone_count -= 1;
                    memcpy(fake.phones[i], fake.phones[fake.phone_count], 7);
                    return 0;
                }
            }

            return BLE_HS_HCI_ERR(BLE_ERR_UNK_CONN_ID);
    }

    return 0;
}

int ble_hs_hci_cmd_send_buf(uint16_t opcode, const void *data, uint8_t size) {
    assert(false);

    return 0;
}
void ble_transport_free(void *data) {}

int ble_hs_tx_data(struct os_mbuf *om) {
    // Two bytes for the link, two for the length of all, and the same again
    uint8_t header[8];
    assert(os_mbuf_copydata(om, 0, sizeof(header), header) == 0);
    const size_t size = OS_MBUF_PKTLEN(om) - sizeof(header);
    assert(size <= sizeof(fake.pairing));

    if (header[6] == CHANNEL_PAIRING) {
        fake.pairing_size = size;
        os_mbuf_copydata(om, sizeof(header), size, fake.pairing);
    } else if (header[6] == CHANNEL_ATTRIBUTES) {
        fake.attribute_size = size;
        os_mbuf_copydata(om, sizeof(header), size, fake.attribute);
    }

    os_mbuf_free_chain(om);

    return 0;
}

static void event(uint8_t code, const void *data, uint8_t size) {
    uint8_t bytes[80] = {code, size};
    memcpy(bytes + 2, data, size);
    ble_hs_hci_evt_process((struct ble_hci_ev *)bytes);
}

void radio_connect(uint8_t type, const uint8_t address[6]) {
    assert(fake.advertising);
    fake.advertising = false;
    fake.terminating = false;
    fake.pairing_size = 0;
    fake.attribute_size = 0;
    struct ble_hci_ev_le_subev_conn_complete ev = {
        .subev_code = BLE_HCI_LE_SUBEV_CONN_COMPLETE,
        .conn_handle = fake.link,
        .role = BLE_HCI_LE_CONN_COMPLETE_ROLE_SLAVE,
        .peer_addr_type = type,
        .conn_itvl = 24,
        .supervision_timeout = 400,
    };
    memcpy(ev.peer_addr, address, 6);
    event(BLE_HCI_EVCODE_LE_META, &ev, sizeof(ev));
}

void radio_version(uint8_t status) {
    const struct ble_hci_ev_rd_rem_ver_info_cmp ev = {.status = status,
                                                      .conn_handle = fake.link};
    event(BLE_HCI_EVCODE_RD_REM_VER_INFO_CMP, &ev, sizeof(ev));
}

void radio_features(uint8_t status) {
    const struct ble_hci_ev_le_subev_rd_rem_used_feat ev = {
        .subev_code = BLE_HCI_LE_SUBEV_RD_REM_USED_FEAT,
        .status = status,
        .conn_handle = fake.link};
    event(BLE_HCI_EVCODE_LE_META, &ev, sizeof(ev));
}

void radio_disconnect(uint8_t reason) {
    const struct ble_hci_ev_disconn_cmp ev = {.conn_handle = fake.link,
                                              .reason = reason};
    fake.terminating = false;
    event(BLE_HCI_EVCODE_DISCONN_CMP, &ev, sizeof(ev));
}

void radio_encrypted(uint8_t status) {
    const struct ble_hci_ev_enrypt_chg ev = {.status = status,
                                             .connection_handle = fake.link,
                                             .enabled = status == 0};
    event(BLE_HCI_EVCODE_ENCRYPT_CHG, &ev, sizeof(ev));
}

void radio_ask_for_key(void) {
    const struct ble_hci_ev_le_subev_lt_key_req ev = {
        .subev_code = BLE_HCI_LE_SUBEV_LT_KEY_REQ, .conn_handle = fake.link};
    fake.has_key = false;
    event(BLE_HCI_EVCODE_LE_META, &ev, sizeof(ev));
}

void phone_sends(uint16_t channel, const uint8_t *data, size_t size) {
    struct os_mbuf *om = buffer();
    const uint8_t header[] = {fake.link, BLE_HCI_PB_FIRST_FLUSH << 4,
                              size + 4,  0,
                              size,      0,
                              channel,   0};
    assert(os_mbuf_append(om, header, sizeof(header)) == 0);
    assert(os_mbuf_append(om, data, size) == 0);
    ble_hs_hci_evt_acl_process(om);
}

// Cryptography

int ble_sm_alg_gen_key_pair(uint8_t *public_key, uint8_t *private_key) {
    memset(public_key, FAKE_PUBLIC_KEY, 64);
    memset(private_key, 1, 32);

    return 0;
}
int ble_sm_alg_gen_dhkey(const uint8_t *x, const uint8_t *y, const uint8_t *key,
                         uint8_t *shared) {
    memset(shared, 2, 32);

    return 0;
}
int na_ble_sm_alg_f4(const uint8_t *u, const uint8_t *v, const uint8_t *x,
                     uint8_t z, uint8_t *out) {
    memset(out, 3, 16);

    return 0;
}
int na_ble_sm_alg_f5(const uint8_t *shared, const uint8_t *random1,
                     const uint8_t *random2, uint8_t type1, const uint8_t *address1,
                     uint8_t type2, const uint8_t *address2, uint8_t *mac_key,
                     uint8_t *key) {
    memset(mac_key, 4, 16);

    for (int i = 0; i < 16; i++) {
        key[i] = random1[i] ^ random2[i] ^ 0x80;
    }

    return 0;
}
int na_ble_sm_alg_f6(const uint8_t *key, const uint8_t *random1,
                     const uint8_t *random2, const uint8_t *r, const uint8_t *io,
                     uint8_t type1, const uint8_t *address1, uint8_t type2,
                     const uint8_t *address2, uint8_t *out) {
    memset(out, FAKE_CHECK, 16);

    return 0;
}
int na_ble_sm_alg_g2(const uint8_t *u, const uint8_t *v, const uint8_t *x,
                     const uint8_t *y, uint32_t *out) {
    *out = 0;

    return 0;
}
int na_ble_sm_alg_aes_cmac(const uint8_t *key, const uint8_t *in, size_t size,
                           uint8_t *out) {
    return BLE_HS_ENOTSUP;
}
void na_ble_sm_alg_ecc_init(void) {}

// Start

void ble_store_config_init(void);

void fake_restart(void) {
    const uint8_t address[6] = {1, 2, 3, 4, 5, 6};
    const uint8_t key[16] = {7};
    ble_store_config_init();
    ble_hs_hci_init();
    ble_hs_hci_set_buf_sz(251, 1000);
    ble_hs_conn_init();
    ble_l2cap_init();
    ble_gap_init();
    ble_att_init();
    ble_att_svr_init();
    ble_gattc_init();
    ble_gatts_init();
    ble_sm_init();
    ble_hs_id_set_pub(address);
    ble_hs_pvcy_set_our_irk(key);
    fake.phone_count = 0;
    fake.advertising = false;
}

void fake_start(void) {
    static bool started = false;
    fake = (struct Fake){.now_us = 1000000, .flash_changes_left = -1};
    flash_erase();

    if (!started) {
        started = true;
        mem_init_mbuf_pool(memory, &pool, &buffers, 24, 400, "buffers");
        os_msys_register(&buffers);
    }

    fake_restart();
}
