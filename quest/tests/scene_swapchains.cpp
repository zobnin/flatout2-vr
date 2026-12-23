#include "scene_swapchains.h"
#include <cassert>
#include <vector>

namespace {
struct Chain {
    unsigned handle{};
    std::vector<unsigned> images;
    unsigned writing{}, released{};
    bool busy{};

    unsigned acquire(bool early, bool keepReleased = false) {
        assert(handle && !writing);
        if (busy && early) return 0;
        busy = false;
        auto image = images.front();
        if (keepReleased && image == released && images.size() > 1) image = images.back();
        return writing = image;
    }
    void release() {
        assert(writing);
        released = std::exchange(writing, 0);
    }
    void destroy() {
        assert(!writing);
        *this = {};
    }
};
using Scene = quest::SceneSwapchains<Chain>;

void stereoAndMenu() {
    Scene scene{{1, {11, 12}}, {2, {21, 22}}};
    assert(scene.acquire(false, false) == 11);
    scene.release(true);
    assert(scene.acquire(false, false) == 12);
    scene.release(true);
    assert(scene.front.handle == 1);

    // Timeout before submission, then retry after xrEndFrame.
    scene.spare.busy = true;
    assert(!scene.acquire(true, true) && !scene.writing());
    assert(scene.acquire(false, true) == 21);
    assert(!scene.acquire(true, true));
    assert(scene.haveImage && scene.front.released == 12);
    assert(scene.writing() == 21 && scene.writer().handle == 2);
    scene.release(true);
    assert(scene.front.handle == 2 && scene.front.released == 21);

    // Reserve a late frame for submission while drawing the following one.
    assert(scene.acquire(true, true) == 11);
    assert(scene.front.released == 21);
    scene.release(true);
    assert(scene.acquire(true, true) == 21);
    scene.release(false);
    assert(scene.front.handle == 1 && !scene.haveImage && !scene.writing());
    scene.destroy();
}

void fallback() {
    Scene scene{{1, {11, 12}}, {}};
    assert(scene.canOverlap());
    assert(scene.acquire(false, true) == 11);
    scene.release(true);
    assert(scene.acquire(true, true) == 12 && scene.haveImage);
    scene.release(true);
    scene.destroy();

    scene.front = {3, {31}};
    assert(!scene.canOverlap());
    assert(scene.acquire(false, true) == 31);
    scene.release(true);
    assert(!scene.acquire(true, true) && scene.haveImage);
    assert(scene.acquire(false, true) == 31 && !scene.haveImage);
    scene.release(true);
    scene.spare = {4, {41}};
    assert(scene.canOverlap());
    assert(scene.acquire(true, true) == 41 && scene.haveImage);
    scene.release(true);
    scene.destroy();
}

void pauseDuringDraw() {
    Scene scene{{1, {11}}, {2, {21}}};
    assert(scene.acquire(false, true) == 11);
    scene.release(true);
    assert(scene.acquire(true, true) == 21);
    Chain retired;
    std::swap(scene.writer(), retired);
    scene.destroy();
    assert(!scene.writing() && !scene.haveImage);
    assert(retired.handle == 2 && retired.writing == 21);
    retired.release();
    retired.destroy();
}

void skippedRefreshes() {
    Scene scene{{1, {11, 12}}, {2, {21, 22}}};
    scene.observeDisplayTime(100, 10);
    assert(scene.acquire(false, false) == 11);
    scene.release(true);
    scene.observeDisplayTime(111, 10);
    assert(scene.acquire(true, true) == 21);
    // A skipped refresh must not change the owner of an outstanding draw.
    scene.observeDisplayTime(131, 10);
    assert(scene.writer().handle == 2);
    scene.release(true);
    assert(scene.acquire(true, true) == 22);
    scene.release(true);
    scene.observeDisplayTime(141, 10);
    scene.observeDisplayTime(161, 10);
    for (int i = 1; i < 8; ++i) {
        scene.observeDisplayTime(161 + i * 10, 10);
        assert(scene.acquire(true, true) && scene.writer().handle == 2);
        scene.release(true);
    }
    scene.observeDisplayTime(241, 10);
    assert(scene.acquire(true, true) == 11);
    scene.release(true);
    scene.observeDisplayTime(261, 10);
    scene.resetPace();
    scene.observeDisplayTime(1000, 12);
    assert(scene.acquire(true, true) == 21);
    scene.release(true);
    scene.destroy();
}
} // namespace

int main() {
    stereoAndMenu();
    fallback();
    pauseDuringDraw();
    skippedRefreshes();
}
