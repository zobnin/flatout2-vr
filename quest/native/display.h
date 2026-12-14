#pragma once
#include "stereo.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace quest {
// Ordered by pixels per eye, including the panel sizes of Quest 2 and 3.
inline constexpr EyeSize sizes[] = {
    {1280, 960}, {1600, 1200}, {1920, 1440}, {2048, 1536}, {1832, 1920}, {2064, 2208}
};
constexpr int defaultSize = 3, quest2Size = 4, quest3Size = 5;
static_assert(sizes[defaultSize].w == width && sizes[defaultSize].h == height);
constexpr float defaultRate = 72.f;

// FlatOut draws the countdown digits separately (0x495620). The normal
// instruments can already be hidden on the grid. Phase 8 also covers
// the end of a stunt round, when input stops and results must be visible.
constexpr bool raceHudPhase(unsigned phase, bool inputDisabled) {
    constexpr unsigned countdown = 7, racing = 8;
    return phase == countdown || (phase == racing && !inputDisabled);
}

inline int panelSize(std::string_view model) {
    if (model == "Quest 2" || model == "Meta Quest 2" || model == "Oculus Quest 2") return quest2Size;
    if (model == "Quest 3" || model == "Meta Quest 3") return quest3Size;
    return defaultSize;
}

struct DisplayChoice {
    int size;
    float hz;
    bool showFps;
    bool showHud;
    bool showGlass;
};

struct DisplaySettings {
    std::string path;
    std::vector<float> rates;
    int selected = defaultSize, panel = defaultSize;
    float target = defaultRate, actual{};
    bool showFps{}, showHud{true}, showGlass{true};

    void load(const char* dir, std::string_view model) {
        panel = selected = panelSize(model);
        target = defaultRate;
        showFps = false;
        showHud = true;
        showGlass = true;
        path.clear();
        if (!dir) return;
        path = std::string(dir) + "/vr-display.cfg";
        std::ifstream file(path);
        EyeSize saved;
        float hz;
        if (!(file >> saved.w >> saved.h >> hz)) return;
        for (int i = 0; i < int(std::size(sizes)); ++i)
            if (sizes[i] == saved) selected = i;
        if (std::isfinite(hz) && hz >= 70.f && hz <= 121.f) target = hz;
        // Only explicit zeroes hide the HUD or glass in older settings.
        int flag{};
        showFps = (file >> flag) && flag == 1;
        showHud = !(file >> flag) || flag != 0;
        showGlass = !(file >> flag) || flag != 0;
    }

    bool save(const DisplayChoice& choice) const {
        if (path.empty()) return false;
        auto temp = path + ".tmp";
        std::ofstream out(temp, std::ios::trunc);
        const auto eye = sizes[choice.size];
        out << eye.w << ' ' << eye.h << ' ' << choice.hz << ' '
            << int(choice.showFps) << ' ' << int(choice.showHud) << ' ' << int(choice.showGlass) << '\n';
        out.close();
        return out && std::rename(temp.c_str(), path.c_str()) == 0;
    }

    int indexOf(float hz) const {
        for (int i = 0; i < int(rates.size()); ++i)
            if (std::abs(hz - rates[i]) < .1f) return i;
        return 0;
    }
};

// Both menus edit a copy on the game thread. Only the OpenXR thread
// touches the headset, its swapchains and the on-disk configuration.
class NativeDisplayMenu {
public:
    enum : unsigned { Resolution, Rate, Counter, Hud, Glass, rowCount };

    struct Row {
        int percent;
        std::string label, value;
    };

private:
    struct Option {
        std::vector<std::string> labels;
        int position{};
        int last() const { return int(labels.size()) - 1; }
        bool select(int next) {
            if (next < 0 || next > last() || next == position) return false;
            position = next;
            return true;
        }
    };

    std::mutex mutex;
    std::vector<float> rates;
    std::array<Option, rowCount> options;
    int panel = defaultSize, defaultSpeed{};
    float fallback = defaultRate;
    bool changed{};
    std::optional<DisplayChoice> pending;
    std::atomic<bool> activeHud{true}, activeGlass{true};

public:
    // The game thread reads the applied settings while drawing.
    bool showRaceHud() const { return activeHud.load(std::memory_order_relaxed); }
    bool showCockpitGlass() const { return activeGlass.load(std::memory_order_relaxed); }

    NativeDisplayMenu() {
        for (auto eye : sizes)
            options[Resolution].labels.push_back(std::to_string(eye.w) + "x" + std::to_string(eye.h));
        options[Resolution].position = defaultSize;
        options[Rate].labels = {"Auto"};
        options[Counter].labels = options[Hud].labels = options[Glass].labels = {"Off", "On"};
        options[Hud].position = options[Glass].position = 1;
    }

    void sync(const DisplaySettings& settings) {
        std::lock_guard lock(mutex);
        if (changed || pending) return;
        activeHud.store(settings.showHud, std::memory_order_relaxed);
        activeGlass.store(settings.showGlass, std::memory_order_relaxed);
        panel = settings.panel;
        defaultSpeed = settings.indexOf(defaultRate);
        fallback = settings.target;
        if (rates != settings.rates) {
            rates = settings.rates;
            auto& labels = options[Rate].labels;
            labels.clear();
            for (float hz : rates) labels.push_back(std::to_string(int(std::lround(hz))) + " Hz");
            if (labels.empty()) labels.push_back("Auto");
        }
        options[Resolution].position = settings.selected;
        options[Rate].position = settings.indexOf(fallback);
        options[Counter].position = settings.showFps;
        options[Hud].position = settings.showHud;
        options[Glass].position = settings.showGlass;
    }

    void reset() {
        std::lock_guard lock(mutex);
        options[Resolution].position = panel;
        options[Rate].position = defaultSpeed;
        options[Counter].position = 0;
        options[Hud].position = options[Glass].position = 1;
        changed = true;
    }

    std::vector<std::string> choices(unsigned index) {
        std::lock_guard lock(mutex);
        if (index >= rowCount) return {};
        return options[index].labels;
    }

    // The game's main options screen uses zero-based choice indices.
    int selection(unsigned index, int requested = -1) {
        std::lock_guard lock(mutex);
        if (index >= rowCount) return -1;
        auto& option = options[index];
        changed |= option.select(requested);
        return option.position;
    }

    Row row(unsigned index) {
        std::lock_guard lock(mutex);
        if (index >= rowCount) return {};
        const auto& option = options[index];
        const int pos = option.position;
        constexpr const char* labels[] = {"Resolution", "Refresh rate", "FPS Counter", "Race HUD", "Cockpit Glass"};
        static_assert(std::size(labels) == rowCount);
        const char* name = labels[index];
        if (index == Resolution && pos == quest3Size) name = "Quest 3";
        if (index == Resolution && pos == quest2Size) name = "Quest 2";
        const int percent = option.last() ? 100 * pos / option.last() : rates.empty() ? 0 : 100;
        return {percent, name, option.labels[pos]};
    }

    void adjust(unsigned index, int step) {
        std::lock_guard lock(mutex);
        if (index >= rowCount) return;
        auto& option = options[index];
        changed |= option.select(std::clamp(option.position + step, 0, option.last()));
    }

    void leave() {
        std::lock_guard lock(mutex);
        if (!changed) return;
        const float hz = rates.empty() ? fallback : rates[options[Rate].position];
        pending = DisplayChoice{options[Resolution].position, hz,
                                options[Counter].position != 0, options[Hud].position != 0,
                                options[Glass].position != 0};
        // Rendering resumes on this thread before OpenXR may consume
        // the choice. A rejected save will restore the old value in sync().
        activeHud.store(pending->showHud, std::memory_order_relaxed);
        activeGlass.store(pending->showGlass, std::memory_order_relaxed);
        changed = false;
    }

    std::optional<DisplayChoice> take() {
        std::lock_guard lock(mutex);
        auto result = pending;
        pending.reset();
        return result;
    }
};
inline NativeDisplayMenu displayMenu;

struct DisplayRates {
    PFN_xrEnumerateDisplayRefreshRatesFB enumerate{};
    PFN_xrGetDisplayRefreshRateFB current{};
    PFN_xrRequestDisplayRefreshRateFB request{};

    void init(XrInstance instance, XrSession session, DisplaySettings& settings) {
        auto load = [&](const char* name, auto& fn) {
            return XR_SUCCEEDED(xrGetInstanceProcAddr(instance, name,
                reinterpret_cast<PFN_xrVoidFunction*>(&fn))) && fn;
        };
        if (!load("xrEnumerateDisplayRefreshRatesFB", enumerate) ||
            !load("xrGetDisplayRefreshRateFB", current) ||
            !load("xrRequestDisplayRefreshRateFB", request)) return;
        uint32_t count = 0;
        if (XR_FAILED(enumerate(session, 0, &count, nullptr)) || !count) return;
        std::vector<float> modes(count);
        if (XR_FAILED(enumerate(session, count, &count, modes.data()))) return;
        modes.resize(count);
        modes.erase(std::remove_if(modes.begin(), modes.end(),
            [](float hz) { return !(hz >= 70.f && hz <= 120.1f); }), modes.end());
        std::sort(modes.begin(), modes.end());
        modes.erase(std::unique(modes.begin(), modes.end()), modes.end());
        settings.rates = std::move(modes);
        if (!settings.rates.empty()) settings.target = settings.rates[settings.indexOf(settings.target)];
    }

    void read(XrSession session, DisplaySettings& settings) const {
        float hz{};
        if (current && XR_SUCCEEDED(current(session, &hz)) && hz > 0) settings.actual = hz;
    }
};
} // namespace quest
