#pragma once
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <optional>

namespace quest::touch {
// FlatOut has one impact effect per pad. DirectInput starts/restarts it
// on the game thread. Only the OpenXR thread may touch the controllers.
class ImpactHaptics {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr auto duration = std::chrono::microseconds(150000);
    struct Pulse {
        float amplitude;
        std::chrono::nanoseconds remaining;
    };

    void start(uint32_t id, uint32_t magnitude, uint32_t effectGain, uint32_t padGain,
               Clock::time_point now = Clock::now()) {
        std::lock_guard lock(mutex);
        if (!enabled) return;
        effect = id;
        amplitude = scale(magnitude) * scale(effectGain) * scale(padGain);
        end = now + duration;
        pending = true;
    }

    bool playing(uint32_t id, Clock::time_point now = Clock::now()) {
        std::lock_guard lock(mutex);
        return effect == id && now < end;
    }

    void stop(uint32_t id = 0) {
        std::lock_guard lock(mutex);
        if (!id || effect == id) effect = 0;
    }

    // An empty result leaves the current output alone. A zero pulse
    // cancels it early. Never replay a queued hit after losing focus.
    std::optional<Pulse> poll(bool driving, Clock::time_point now = Clock::now()) {
        std::lock_guard lock(mutex);
        enabled = driving;
        if (!enabled || now >= end) effect = 0;
        if (effect && amplitude > 0) {
            if (!pending) return {};
            pending = false;
            outputEnd = end;
            return Pulse{amplitude, std::chrono::duration_cast<std::chrono::nanoseconds>(end - now)};
        }
        if (now >= outputEnd) return {};
        outputEnd = {};
        return Pulse{};
    }

private:
    static float scale(uint32_t value) { return std::min(10000u, value) / 10000.f; }
    std::mutex mutex;
    uint32_t effect{};
    float amplitude{};
    Clock::time_point end{}, outputEnd{};
    bool enabled{}, pending{};
};

inline ImpactHaptics impacts;
} // namespace quest::touch
