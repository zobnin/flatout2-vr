#include "motion.h"
#include <cassert>
#include <iostream>

using namespace quest;

static Matrix pose(float x, float yaw = 0) {
    auto m = rotationMatrix(0, std::sin(yaw/2), 0, std::cos(yaw/2));
    m[12] = x;
    return m;
}

static void testCadence(unsigned hz) {
    // A car at 30 m/s in a sustained turn. At 72 Hz the raw steps are
    // 30 or 60 cm. At 120 Hz some fresh images share a physics tick.
    motion::Clock clock;
    motion::History history;
    Matrix last{};
    for (unsigned n = 0; n < hz*6; ++n) {
        const auto tick = n * 100 / hz;
        const auto time = 1000000000LL + n * 1000000000LL / hz;
        const auto frame = clock.advance(time, tick);
        const auto current = pose(.30f*tick, .01f*tick);
        const auto delta = history.sample(1, current, frame);
        const auto draw = delta ? delta->apply(current) : current;
        assert(draw[12] <= current[12] && draw[12] >= current[12] - .30f*frame.span - 1e-4f);
        if (n > hz) {
            const float distance = draw[12] - last[12];
            assert(std::abs(distance - 30.f/hz) < .003f);
            const float angle = std::atan2(draw[8]*last[0] - draw[0]*last[8],
                                           draw[8]*last[8] + draw[0]*last[0]);
            assert(std::abs(angle - 1.f/hz) < .00011f);
        }
        last = draw;
    }
}

static void testTumblingParts() {
    // The camera-cut threshold must not interrupt a spinning object.
    constexpr motion::Frame halfway{2, 2, .5f};
    for (auto degrees : {45, 46, 90, 120, 175, -175}) {
        for (int axis = 0; axis < 4; ++axis) {
            const auto turn = [&](float fraction) {
                const float a = degrees * .00872664626f * fraction;
                if (axis == 3) {
                    const float v = std::sin(a) / std::sqrt(3.f);
                    return rotationMatrix(v, -v, v, std::cos(a));
                }
                float v[3]{};
                v[axis] = std::sin(a);
                return rotationMatrix(v[0], v[1], v[2], std::cos(a));
            };
            motion::History part;
            assert(!part.sample(1, turn(0), halfway, false));
            const auto delta = part.sample(1, turn(1), halfway, false);
            assert(delta);
            const auto drawn = delta->apply(turn(1)), expected = turn(.5f);
            for (unsigned i = 0; i < drawn.size(); ++i)
                assert(std::abs(drawn[i] - expected[i]) < .0001f);
        }
    }
}

int main() {
    for (auto hz : {72, 80, 90, 100, 120}) testCadence(hz);
    testTumblingParts();

    motion::Clock clock;
    assert(!clock.advance(10000000, 1).span);
    assert(clock.advance(24000000, 3).back > 0);
    assert(!clock.advance(24000000, 4).span); // duplicate prediction
    assert(!clock.advance(23000000, 5).span);
    assert(!clock.advance(1000000000, 6).span); // resume
    assert(!clock.advance(1014000000, 1).span); // counter reset
    XrTime now = 1014000000;
    // A missed refresh followed by a few fresh images should not switch
    // sources back and forth, even when the game has advanced only twice.
    for (unsigned i = 0; i < 10; ++i) {
        now += i % 4 ? 13888889 : 27777778;
        assert(!clock.advance(now, 3 + 2*i).back);
    }
    bool resumed = false;
    for (unsigned i = 1; i <= 16; ++i)
        resumed |= clock.advance(now + i * 13888889LL, 21 + 100*i/72).back > 0;
    assert(resumed);

    motion::History history;
    constexpr motion::Frame half{2,2,.5f};
    assert(!history.sample(1, pose(2), half));
    assert(!history.sample(1, pose(2), half)); // stationary
    assert(!history.sample(2, pose(3), half)); // different car
    assert(!history.sample(2, pose(200), half)); // reset to track
    assert(!history.sample(2, pose(201, 3.14f), half)); // look back
    assert(!history.sample(2, pose(202, NAN), half));
    assert(!history.sample(2, pose(203), half));
    const auto delta = history.sample(2, pose(204), half);
    assert(delta && delta->apply(pose(204))[12] == 203.5f);
    const auto spin = history.sample(2, pose(205, 3.14f), half, false);
    assert(spin && spin->apply(pose(205, 3.14f))[12] == 204.5f);
    std::cout << "Race motion at 72–120 Hz, repeated ticks, camera cuts and resets passed\n";
}
