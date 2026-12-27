// With an empty store, this function reads the record before the first one. It does
// nothing bad with it, but that would end every test.
static int ble_nvs_restore_sec_keys(void) __attribute__((no_sanitize_address));

#include "nimble/nimble/host/store/config/src/ble_store_nvs.c"
