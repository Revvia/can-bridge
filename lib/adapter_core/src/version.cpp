#include "version.h"

#include "frame_stream.h"
#include "id_filter.h"
#include "status.h"

void encodeVersion(const Version &version, ByteWriter &writer) {
    for (const uint8_t part : version.firmware) {
        writer.u8(part);
    }

    writer.u8(kStatusVersion);
    writer.u8(FrameStream::kFormatVersion);
    writer.u16(version.memory);
    writer.u8(IdFilter::kCapacity);
    writer.u32(version.features);
}
