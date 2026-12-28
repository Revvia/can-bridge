#include "version.h"

#include "frame_stream.h"
#include "id_filter.h"
#include "status.h"

void encodeAnswer(uint8_t firstByte, CommandResult result,
                  const Version &version, ByteWriter &writer) {
    writer.u8(firstByte | 0x80);
    writer.u8(static_cast<uint8_t>(result));

    if (result != CommandResult::Ok ||
        firstByte != static_cast<uint8_t>(CommandKind::Version)) {
        return;
    }

    for (const uint8_t part : version.firmware) {
        writer.u8(part);
    }

    writer.u8(kStatusVersion);
    writer.u8(FrameStream::kFormatVersion);
    writer.u16(version.memory);
    writer.u8(IdFilter::kCapacity);
    writer.u32(version.features);
}
