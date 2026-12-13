#pragma once
#include <cstdint>
#include <optional>

namespace quest {
// Measure distinct game frames on the OpenXR display timeline. Missing a
// whole refresh also costs time, even if xrWaitFrame skipped that refresh.
class FrameRate {
    int64_t start{};
    unsigned fresh{}, repeats{};
    bool active{}, stereo{};

public:
    struct Sample {
        unsigned fresh, repeats;
        double seconds;
        double fps() const { return fresh / seconds; }
    };

    void reset() { active = false; }

    std::optional<Sample> tick(int64_t displayTime, bool isStereo, bool newImage) {
        if (!active || isStereo != stereo || displayTime <= start) {
            active = true;
            stereo = isStereo;
            start = displayTime;
            fresh = repeats = 0;
            return {};
        }
        if (newImage) ++fresh;
        else ++repeats;
        const auto elapsed = displayTime - start;
        if (elapsed < 1000000000) return {};
        Sample result{fresh, repeats, elapsed * 1e-9};
        start = displayTime;
        fresh = repeats = 0;
        return result;
    }
};
} // namespace quest
