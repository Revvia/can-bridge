#include "bitrate_detector.h"

namespace {

// The most likely one is first.
constexpr uint16_t kCandidates[] = {250, 500, 125, 1000};
constexpr int kCandidateCount = sizeof(kCandidates) / sizeof(kCandidates[0]);

}  // namespace

void BitrateDetector::start(uint16_t currentKbit, uint64_t nowUs) {
    // During a search, the current one is only a candidate.
    if (!active_) {
        before_ = currentKbit;
    }

    active_ = true;
    step_ = 0;
    bitrate_ = kCandidates[0];
    sinceUs_ = nowUs;
}

BitrateDetector::Action BitrateDetector::update(uint32_t frames,
                                                uint32_t errors,
                                                uint64_t nowUs) {
    if (!active_) {
        return Action::Wait;
    }

    const bool timeIsUp = nowUs - sinceUs_ >= kListenUs;
    // The checksum of every frame was right, so on a slow bus even one is enough
    // when there was no error.
    const bool fewButClean = timeIsUp && frames > 0 && errors == 0;

    if ((frames >= kFramesNeeded && frames > errors) || fewButClean) {
        active_ = false;
        return Action::Found;
    }

    if (!timeIsUp) {
        return Action::Wait;
    }

    step_ += 1;
    sinceUs_ = nowUs;

    if (step_ == kCandidateCount * kRounds) {
        active_ = false;
        bitrate_ = before_;
        return Action::GaveUp;
    }

    bitrate_ = kCandidates[step_ % kCandidateCount];

    return Action::TryNext;
}
