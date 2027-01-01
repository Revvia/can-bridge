#pragma once

#include <cstdint>

struct FakeUsbRegisters {
    uint32_t dieptxf[4];
    struct {
        uint32_t diepctl;
    } in_ep_reg[7];
};

inline FakeUsbRegisters USB0;
