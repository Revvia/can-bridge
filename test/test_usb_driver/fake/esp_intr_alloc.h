#pragma once

using intr_handle_t = void *;
using intr_handler_t = void (*)(void *);

#define ETS_USB_INTR_SOURCE 0
#define ESP_INTR_FLAG_LOWMED 0

inline void esp_intr_alloc(int, int, intr_handler_t, void *, intr_handle_t *) {}
inline void esp_intr_free(intr_handle_t) {}
