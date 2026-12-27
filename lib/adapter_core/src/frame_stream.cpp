#include "frame_stream.h"

#include "bytes.h"

namespace {

constexpr uint8_t kExtended = 0x80;
constexpr uint8_t kRemote = 0x40;
constexpr uint8_t kSent = 0x20;

size_t recordSize(const CanFrame &frame) {
    return 2 + 1 + (frame.extended ? 4 : 2) + frame.dataLength();
}

void writeRecord(ByteWriter &writer, const CanFrame &frame, uint16_t deltaUs) {
    writer.u16(deltaUs);
    writer.u8((frame.extended ? kExtended : 0) | (frame.remote ? kRemote : 0) |
              (frame.sent ? kSent : 0) | (frame.dlc & 0x0f));

    if (frame.extended) {
        writer.u32(frame.id);
    } else {
        writer.u16(static_cast<uint16_t>(frame.id));
    }

    for (uint8_t i = 0; i < frame.dataLength(); i++) {
        writer.u8(frame.data[i]);
    }
}

}  // namespace

void FrameStream::start(bool history) {
    if (history) {
        cursor_.rewind();
    } else {
        cursor_.skipToEnd();
    }

    cursor_.resetLost();
    built_ = 0;
    active_ = true;
}

void FrameStream::stop() {
    active_ = false;
    built_ = 0;
}

void FrameStream::reset() {
    cursor_.skipToEnd();
    cursor_.resetLost();
    built_ = 0;
}

size_t FrameStream::build(uint8_t *out, size_t capacity, uint32_t lostEarlier,
                          uint32_t leftOut, uint64_t nowUs) {
    built_ = 0;

    if (!active_ || capacity < kMinPacketSize) {
        return 0;
    }

    cursor_.catchUp();

    if (cursor_.position() == cursor_.end()) {
        return 0;
    }

    const FrameRing &ring = cursor_.ring();
    const uint64_t first = cursor_.position();
    const uint64_t startUs = ring.at(first).timeUs;
    const FilterMode filterMode = ring.at(first).filterMode;
    uint64_t previousUs = startUs;
    size_t size = kHeaderSize;
    uint32_t count = 0;
    bool full = false;

    // The header needs the number of frames, so count them first.
    while (first + count < cursor_.end()) {
        const CanFrame &frame = ring.at(first + count);

        if (count == UINT8_MAX || size + recordSize(frame) > capacity ||
            frame.timeUs - previousUs > UINT16_MAX ||
            frame.filterMode != filterMode) {
            full = true;
            break;
        }

        size += recordSize(frame);
        previousUs = frame.timeUs;
        count += 1;
    }

    if (!full && nowUs - startUs < kMaxDelayUs) {
        return 0;
    }

    ByteWriter writer(out);
    writer.u8(kFormatVersion);
    writer.u8(static_cast<uint8_t>(count));
    writer.u32(static_cast<uint32_t>(first));
    writer.u32(cursor_.lost() + lostEarlier);
    writer.u32(leftOut);
    writer.u8(static_cast<uint8_t>(filterMode));
    writer.u64(startUs);
    previousUs = startUs;

    for (uint32_t i = 0; i < count; i++) {
        const CanFrame &frame = ring.at(first + i);
        writeRecord(writer, frame,
                    static_cast<uint16_t>(frame.timeUs - previousUs));
        previousUs = frame.timeUs;
    }

    built_ = count;

    return writer.size();
}

void FrameStream::commit() {
    cursor_.advance(built_);
    built_ = 0;
}
