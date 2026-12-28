#pragma once
#include "handoff.h"
#ifdef FO2_RACE_TEST
#include "race_test.h"
#endif
#include "runtime_log.h"
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace quest {
// XR thread only. Do not issue GPU queries or write a log line on every draw.
class FrameTrace {
    struct Window {
        unsigned fresh{}, intervals{}, recovered{}, early{}, untracked{}, overMargin{}, noSky{};
        double prepare{}, slowest{}, renderWait{}, ready{}, pickup{}, maxAge{}, maxAngle{};
        double minInterval{}, maxInterval{};
    } window;
    FrameHandoff::Clock::time_point previous{};
#ifndef NDEBUG
    struct Row {
        XrTime displayTime, poseTime;
        unsigned frame;
        float hz;
        EyeSize size;
        bool fresh, recovered, early;
        FrameHandoff::Timing timing;
        double pickupMs, intervalMs;
        SceneSample scene;
        XrVector3f head;
        XrQuaternionf orientation;
        unsigned shownTexture, renderTexture, skyDraws;
#ifdef FO2_RACE_TEST
        Camera::Work work{};
#endif
    };
    std::string path;
    std::vector<Row> rows;
    size_t count{};
#endif

public:
    void init(const char* dir) {
#ifndef NDEBUG
        if (!dir) return;
        path = std::string(dir) + "/vr-frames.csv";
        rows.resize(120 * 180);
#endif
    }

    void reset() {
        window = {};
        previous = {};
    }

    void record(XrTime displayTime, unsigned frame, float hz, bool fresh, bool recovered, bool early,
                const Camera& camera, FrameHandoff::Timing timing, double pickupMs,
                unsigned shownTexture, unsigned renderTexture) {
        // Start timing with the first new image after resuming or changing modes.
        const bool starting = previous == FrameHandoff::Clock::time_point{};
        if (starting && !fresh) return;
        double interval = 0;
        auto& w = window;
        w.pickup = std::max(w.pickup, pickupMs);
        w.maxAge = std::max(w.maxAge, (displayTime - camera.displayTime) * 1e-6);
        w.early += early;
        w.recovered += recovered;
        if (fresh) {
            ++w.fresh;
            w.prepare += timing.prepareMs;
            w.slowest = std::max(w.slowest, timing.prepareMs);
            if (starting) {
                timing.renderWaitMs = 0;
            } else {
                interval = std::chrono::duration<double, std::milli>(timing.submitted - previous).count();
                w.minInterval = w.intervals ? std::min(w.minInterval, interval) : interval;
                w.maxInterval = std::max(w.maxInterval, interval);
                ++w.intervals;
                w.renderWait += timing.renderWaitMs;
            }
            previous = timing.submitted;
            w.ready += timing.readyMs;
            w.maxAngle = std::max<double>(w.maxAngle, camera.scene.angleDegrees);
            w.overMargin += camera.scene.angleDegrees > 6.f;
            w.untracked += !camera.scene.displayTime;
            w.noSky += camera.scene.displayTime && !camera.skyDraws;
        }
#ifndef NDEBUG
        if (rows.empty()) return;
        rows[count++ % rows.size()] = {displayTime, camera.displayTime, frame, hz, camera.size, fresh,
            recovered, early, fresh ? timing : FrameHandoff::Timing{}, pickupMs, interval, camera.scene,
            camera.headOffset, camera.pose[0].orientation, shownTexture, renderTexture, camera.skyDraws};
#ifdef FO2_RACE_TEST
        if (fresh) rows[(count - 1) % rows.size()].work = camera.work;
#endif
#endif
    }

    void report() {
        const auto& w = window;
        const double n = std::max(1u, w.fresh);
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "FO2VR",
            "Timing stereo prepMs=%.2f maxPrepMs=%.2f glWaitMs=%.2f readyMs=%.2f maxPickupMs=%.2f "
            "intervalMs=%.2f..%.2f early=%u recovered=%u maxPoseLateMs=%.2f maxCullDeg=%.2f over6deg=%u untracked=%u noSky=%u",
            w.prepare/n, w.slowest, w.renderWait/std::max(1u,w.intervals), w.ready/n, w.pickup,
            w.minInterval, w.maxInterval, w.early, w.recovered,
            w.maxAge, w.maxAngle, w.overMargin, w.untracked, w.noSky);
        window = {};
    }

    // Serialize only once the session has stopped. Keep the latest three
    // minutes at 120 Hz, including the switches between display modes.
    bool save() {
#ifndef NDEBUG
        if (!count) return false;
        FILE* out = std::fopen(path.c_str(), "w");
        if (!out) {
            NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "FO2VR", "Could not open vr-frames.csv");
            return false;
        }
        std::fprintf(out, "display_ns,frame,hz,width,height,new,recovered,early,prepare_ms,gl_wait_ms,"
            "ready_ms,pickup_ms,interval_ms,pose_late_ms,cull_to_pose_ms,cull_deg,physics_ticks,game_x,game_y,game_z,"
            "head_x,head_y,head_z,left_qx,left_qy,left_qz,left_qw,"
            "shown_texture,render_texture,sky_draws,render_x,render_y,render_z,motion_lag_ms");
#ifdef FO2_RACE_TEST
        std::fprintf(out, ",run,track,drivers,cockpit,car_x,car_y,car_z,draws,two_pass,shaders_ms,textures_ms,file_ms,sync_ms,alpha_range");
#endif
        std::fputc('\n', out);
        const auto n = std::min(count, rows.size());
        for (size_t i = count - n; i < count; ++i) {
            const auto& r = rows[i % rows.size()];
            const auto& s = r.scene;
            auto p = s.gamePosition, h = r.head;
            auto q = r.orientation;
            std::fprintf(out, "%lld,%u,%.2f,%d,%d,%d,%d,%d,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,"
                "%u,%.4f,%.4f,%.4f,%.5f,%.5f,%.5f,%.6f,%.6f,%.6f,%.6f,"
                "%u,%u,%u,%.4f,%.4f,%.4f,%.3f",
                static_cast<long long>(r.displayTime), r.frame, r.hz, r.size.w, r.size.h, r.fresh,
                r.recovered, r.early, r.timing.prepareMs, r.timing.renderWaitMs, r.timing.readyMs,
                r.pickupMs, r.intervalMs, (r.displayTime-r.poseTime)*1e-6,
                s.displayTime ? (r.poseTime-s.displayTime)*1e-6 : 0., s.angleDegrees, s.physicsTicks,
                p.x, p.y, p.z, h.x, h.y, h.z, q.x, q.y, q.z, q.w,
                r.shownTexture, r.renderTexture, r.skyDraws,
                s.renderPosition.x, s.renderPosition.y, s.renderPosition.z, s.motionLagMs);
#ifdef FO2_RACE_TEST
            const auto& w = r.work;
            std::fprintf(out, ",%s,%u,%u,%d,%.4f,%.4f,%.4f,%u,%u,%.3f,%.3f,%.3f,%.3f,%d",
                race::request ? race::request->id.c_str() : "", race::request ? race::request->track : 0,
                s.drivers, s.cockpit, s.car.x, s.car.y, s.car.z, w.draws, w.twoPass,
                w.shadersMs, w.texturesMs, w.fileMs, w.syncMs, race::useAlphaRange());
#endif
            std::fputc('\n', out);
        }
        const bool failed = std::ferror(out);
        if (std::fclose(out) || failed) {
            NFS_RUNTIME_LOG(ANDROID_LOG_WARN, "FO2VR", "Could not save vr-frames.csv");
            return false;
        }
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "FO2VR", "Saved %zu stereo samples to vr-frames.csv", n);
        count = 0;
        return true;
#else
        return false;
#endif
    }
};
} // namespace quest
