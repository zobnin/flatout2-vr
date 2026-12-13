#pragma once
#include "stereo.h"
#include <GLES3/gl3.h>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <optional>

namespace quest {
// Only the XR thread acquires, waits for and releases swapchain images. The
// renderer borrows one image at a time. A timed out renderer must never draw
// into the previous image, even if the compositor hasn't presented it yet.
class FrameHandoff {
public:
    using Clock = std::chrono::steady_clock;
    struct Timing {
        double renderWaitMs{}, prepareMs{}, readyMs{};
        Clock::time_point submitted{};
    };
    struct Completed {
        GLuint texture;
        Camera camera;
        bool valid;
        Timing timing;
    };

private:
    enum class State { Idle, Offered, Drawing, Ready };
    std::mutex mutex;
    std::condition_variable changed;
    State state = State::Idle;
    Completed frame{};
    Clock::time_point started{};
    GLsync fence{};
    bool stopping{};
    unsigned timeouts{};

    static GLsync signalGpu() {
        GLsync done = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
        if (done) glFlush();
        else glFinish();
        return done;
    }

    void waitGpu() {
        if (!fence) return;
        glWaitSync(fence, 0, GL_TIMEOUT_IGNORED);
        glDeleteSync(fence);
        fence = nullptr;
    }

public:
    void start() {
        std::lock_guard lock(mutex);
        stopping = false;
        timeouts = 0;
        state = State::Idle;
    }

    void stop() {
        std::lock_guard lock(mutex);
        stopping = true;
        changed.notify_all();
    }

    unsigned timeoutCount() {
        std::lock_guard lock(mutex);
        return timeouts;
    }

    // Render thread. A suspended session cannot block device shutdown.
    GLuint begin(Camera& camera) {
        const auto waitStart = Clock::now();
        std::unique_lock lock(mutex);
        if (!changed.wait_for(lock, std::chrono::milliseconds(45),
                              [&] { return state == State::Offered || stopping; })) {
            ++timeouts;
            return 0;
        }
        if (stopping) return 0;
        waitGpu(); // Includes the XR context's wait for reuse of this image.
        camera = frame.camera;
        started = Clock::now();
        frame.timing.renderWaitMs = std::chrono::duration<double, std::milli>(started - waitStart).count();
        state = State::Drawing;
        return frame.texture;
    }

    void finish(const Camera& camera, bool valid) {
        GLsync done = signalGpu();
        std::lock_guard lock(mutex);
        fence = done;
        frame.camera = camera;
        frame.valid = valid;
        frame.timing.submitted = Clock::now();
        frame.timing.prepareMs = std::chrono::duration<double, std::milli>(frame.timing.submitted - started).count();
        state = State::Ready;
        changed.notify_one();
    }

    // XR thread. Only offer another image after releasing its predecessor.
    void offer(GLuint texture, const Camera& prediction) {
        GLsync available = signalGpu();
        std::lock_guard lock(mutex);
        fence = available;
        frame.texture = texture;
        frame.camera = prediction;
        state = State::Offered;
        changed.notify_one();
    }

    std::optional<Completed> take(Clock::time_point deadline = {}) {
        std::unique_lock lock(mutex);
        if (state != State::Ready && deadline > Clock::now())
            changed.wait_until(lock, deadline, [&] { return state == State::Ready || stopping; });
        if (state != State::Ready) return {};
        frame.timing.readyMs = std::chrono::duration<double, std::milli>(Clock::now() - frame.timing.submitted).count();
        waitGpu();
        glFlush();
        state = State::Idle;
        return frame;
    }

    // A suspended render thread may still own the image. Defer destruction
    // rather than waiting on it while Android is pausing the game.
    bool withdraw() {
        std::lock_guard lock(mutex);
        if (state == State::Drawing) return false;
        waitGpu();
        state = State::Idle;
        return true;
    }
};
} // namespace quest
