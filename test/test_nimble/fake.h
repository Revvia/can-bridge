#pragma once

// The radio, the flash and the time for the Bluetooth library's own code, and the
// means to be a phone on the other side. The cryptography is imitated: these tests
// are about what is accepted and stored when, not about the numbers.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct Fake {
    uint64_t now_us;
    uint16_t link;
    bool advertising;
    // The library wants to disconnect. Nothing happens until radio_disconnect().
    bool terminating;
    // What the library sent last to the phone, for each kind
    uint8_t pairing[70];
    size_t pairing_size;
    uint8_t attribute[70];
    size_t attribute_size;
    // The answer to the last question for a key
    bool has_key;
    uint8_t key[16];
    // The controller's list of phones: a type and an address each
    uint8_t phones[20][7];
    int phone_count;
    bool phone_list_full;
    // The flash fails after this many more changes. Negative: never.
    int flash_changes_left;
    // Runs once, right after the next change of the flash was tried.
    void (*at_flash_change)(void);
};

extern struct Fake fake;

// The public key of the adapter
#define FAKE_PUBLIC_KEY 0x77
// The answer to every check that a phone has to send
#define FAKE_CHECK 5

// Begins with an empty flash, too.
void fake_start(void);
// Loads everything from flash again.
void fake_restart(void);
void flash_erase(void);
// Halves of bonds
int flash_bonds(void);

void radio_connect(uint8_t type, const uint8_t address[6]);
// The other side has answered the library's questions.
void radio_version(uint8_t status);
void radio_features(uint8_t status);
void radio_disconnect(uint8_t reason);
void radio_encrypted(uint8_t status);
// The phone wants to use a key that it has. The answer is in fake.key.
void radio_ask_for_key(void);
void phone_sends(uint16_t channel, const uint8_t *data, size_t size);

enum { CHANNEL_ATTRIBUTES = 4, CHANNEL_PAIRING = 6 };

#ifdef __cplusplus
}
#endif
