#pragma once

#include <cstdint>

#define TUSB_VERSION_MAJOR 0
#define TUSB_VERSION_MINOR 16

struct tusb_desc_endpoint_t {
    uint8_t bEndpointAddress;
};
