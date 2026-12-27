#pragma once

// Just enough of ESP-IDF to build the Bluetooth library's own code on a computer.
// The other headers in this folder have the names that the library includes.

#include <assert.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The library uses them, but only the queue.h of ESP-IDF has them.
#define STAILQ_LAST(head, type, field)                               \
    (STAILQ_EMPTY(head) ? NULL                                       \
                        : (struct type *)((char *)(head)->stqh_last - \
                                          offsetof(struct type, field)))
#define STAILQ_REMOVE_AFTER(head, element, field)                             \
    do {                                                                      \
        STAILQ_NEXT(element, field) =                                         \
            STAILQ_NEXT(STAILQ_NEXT(element, field), field);                  \
        if (STAILQ_NEXT(element, field) == NULL) {                            \
            (head)->stqh_last = &STAILQ_NEXT(element, field);                 \
        }                                                                     \
    } while (0)

#ifdef __cplusplus
extern "C" {
#endif

typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_NVS_NOT_FOUND 0x1102
#define IRAM_ATTR

typedef enum {
    ESP_LOG_NONE,
    ESP_LOG_ERROR,
    ESP_LOG_WARN,
    ESP_LOG_INFO,
    ESP_LOG_DEBUG,
    ESP_LOG_VERBOSE
} esp_log_level_t;
#define LOG_LOCAL_LEVEL ESP_LOG_NONE
#define ESP_LOGE(...)
#define ESP_LOGW(...)
#define ESP_LOGI(...)
#define ESP_LOGD(...)
#define ESP_LOG_LEVEL_LOCAL(...)

enum { NVS_READWRITE = 1 };
esp_err_t nvs_open(const char *space, int mode, uint32_t *handle);
void nvs_close(uint32_t handle);
esp_err_t nvs_get_blob(uint32_t handle, const char *key, void *value,
                       size_t *size);
esp_err_t nvs_set_blob(uint32_t handle, const char *key, const void *value,
                       size_t size);
esp_err_t nvs_erase_key(uint32_t handle, const char *key);
esp_err_t nvs_erase_all(uint32_t handle);
esp_err_t nvs_commit(uint32_t handle);

// Instead of the library's nimble_npl_os.h, which needs FreeRTOS
#define _NIMBLE_NPL_OS_H_
#define BLE_NPL_OS_ALIGNMENT 8
#define BLE_NPL_TIME_FOREVER UINT32_MAX
typedef uint32_t ble_npl_time_t;
typedef int32_t ble_npl_stime_t;
struct ble_npl_event {
    void *arg;
};
struct ble_npl_eventq {
    int unused;
};
struct ble_npl_callout {
    int unused;
};
struct ble_npl_mutex {
    int unused;
};
struct ble_npl_sem {
    int unused;
};

#ifdef __cplusplus
}
#endif
