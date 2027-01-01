#include "status.h"

#include "bytes.h"

void encodeStatus(const Status &status, uint8_t (&out)[kStatusSize]) {
    ByteWriter writer(out);
    writer.u8(kStatusVersion);
    writer.u8((status.streaming ? 0x01 : 0) | (status.maySend ? 0x02 : 0) |
              (status.mtuTooSmall ? 0x04 : 0) | (status.detecting ? 0x08 : 0) |
              (status.silent ? 0x10 : 0) |
              (status.filterMode != FilterMode::Everything ? 0x20 : 0) |
              (status.filterMode == FilterMode::AllExceptListed ? 0x40 : 0) |
              (status.inUse ? 0x80 : 0));
    writer.u8(static_cast<uint8_t>(status.bus));
    writer.u8(status.normalMode ? 1 : 0);
    writer.u16(status.bitrateKbit);
    writer.u8(status.txErrors);
    writer.u8(status.rxErrors);
    writer.u16(status.busOffCount);
    writer.u32(status.received);
    writer.u32(status.sent);
    writer.u32(status.busErrors);
    writer.u32(status.lostInDriver);
    writer.u32(status.lostInStream);
    writer.u64(status.uptimeUs);
    writer.u8(status.filterSize);
    writer.u32(status.leftOut);
    // Was the time for writing in version 2
    writer.u8(0);
}
