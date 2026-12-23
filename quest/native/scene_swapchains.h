#pragma once
#include <cstdint>
#include <utility>

namespace quest {
// Only the XR thread touches these chains. A layer always references front,
// even while GL draws the next stereo pair or misses its deadline.
template<class Swapchain>
struct SceneSwapchains {
    Swapchain front, spare;
    bool haveImage{};
    int64_t previousDisplay{};
    unsigned settling{};

    void resetPace() {
        previousDisplay = 0;
        settling = 0;
    }

    void observeDisplayTime(int64_t displayTime, int64_t period) {
        // When the GPU falls behind, feeding both chains can turn missed
        // refreshes into longer bursts. Let one chain pace rendering until
        // OpenXR has predicted eight consecutive regular intervals.
        if (previousDisplay && period > 0 && displayTime - previousDisplay > period * 3 / 2)
            settling = 8;
        else if (settling)
            --settling;
        previousDisplay = displayTime;
    }

    bool canOverlap() const {
        return spare.handle || front.images.size() > 1;
    }

    unsigned writing() const {
        return spare.writing ? spare.writing : front.writing;
    }

    Swapchain& writer() {
        return spare.writing ? spare : front;
    }

    unsigned acquire(bool early, bool stereo) {
        if (writing()) return 0;
        // An early timeout leaves the acquired index on that same chain.
        // Only a completed draw can change which chain is front.
        if (haveImage && stereo && spare.handle && (!settling || front.images.size() == 1))
            return spare.acquire(early);
        if (early && front.images.size() < 2) return 0;
        const auto image = front.acquire(early, haveImage);
        // A single-image runtime cannot repeat while GL owns that image.
        if (image && image == front.released) haveImage = false;
        return image;
    }

    void release(bool valid) {
        auto& chain = writer();
        chain.release();
        if (valid && &chain == &spare) std::swap(front, spare);
        haveImage = valid;
    }

    void destroy() {
        front.destroy();
        spare.destroy();
        haveImage = false;
        resetPace();
    }
};
} // namespace quest
