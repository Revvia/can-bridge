#pragma once

#include <cstddef>
#include <cstdint>

// Writes little-endian numbers. The caller makes sure that they fit.
class ByteWriter {
public:
    explicit ByteWriter(uint8_t *out) : out_(out) {}

    void u8(uint8_t value) { out_[size_++] = value; }
    void u16(uint16_t value) { number(value, 2); }
    void u32(uint32_t value) { number(value, 4); }
    void u64(uint64_t value) { number(value, 8); }
    size_t size() const { return size_; }

private:
    void number(uint64_t value, int bytes) {
        for (int i = 0; i < bytes; i++) {
            u8(static_cast<uint8_t>(value >> (8 * i)));
        }
    }

    uint8_t *out_;
    size_t size_ = 0;
};
