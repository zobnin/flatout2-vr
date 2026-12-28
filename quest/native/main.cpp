#include "xr.h"
#include "bridge.h"
#include "touch.h"
#include "guest_boot_worker.h"
#include "fo2_online.h"
#include "d3d9_bridge.h"
#include "vkbd.h"
#include <android/log.h>
#include <android/keycodes.h>
#include <array>
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <unistd.h>

// The port also uses this lookup for optional GLES procedures on Linux.
extern "C" void* SDL_GL_GetProcAddress(const char* name) {
    return reinterpret_cast<void*>(eglGetProcAddress(name));
}

namespace quest {
using Clock = std::chrono::steady_clock;
static GuestBootWorker* worker;
static std::string message;
static Controls previous;
static bool waitForNeutral;
static std::array<bool, 256> held{};
static int key;
static bool shift;
static Clock::time_point release;
static std::array<bool, 256> physical{};

// A paired keyboard can also navigate menus and enter a profile name.
static int32_t onInput(android_app*, AInputEvent* event) {
    if (AInputEvent_getType(event) != AINPUT_EVENT_TYPE_KEY) return 0;
    int code = AKeyEvent_getKeyCode(event);
    constexpr int letters[] = {0x1e, 0x30, 0x2e, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17, 0x24, 0x25, 0x26, 0x32,
                               0x31, 0x18, 0x19, 0x10, 0x13, 0x1f, 0x14, 0x16, 0x2f, 0x11, 0x2d, 0x15, 0x2c};
    int scan = 0;
    if (code >= AKEYCODE_A && code <= AKEYCODE_Z) scan = letters[code - AKEYCODE_A];
    switch (code) {
    case AKEYCODE_ENTER:
    case AKEYCODE_DPAD_CENTER:
        scan = 0x1c;
        break;
    case AKEYCODE_DEL:
        scan = 0x0e;
        break;
    case AKEYCODE_FORWARD_DEL:
        scan = touch::menuExtraScan;
        break;
    case AKEYCODE_ESCAPE:
        scan = 0x01;
        break;
    case AKEYCODE_SPACE:
        scan = 0x39;
        break;
    case AKEYCODE_DPAD_LEFT:
        scan = 0xcb;
        break;
    case AKEYCODE_DPAD_RIGHT:
        scan = 0xcd;
        break;
    case AKEYCODE_DPAD_UP:
        scan = 0xc8;
        break;
    case AKEYCODE_DPAD_DOWN:
        scan = 0xd0;
        break;
    case AKEYCODE_SHIFT_LEFT:
        scan = 0x2a;
        break;
    case AKEYCODE_CTRL_LEFT:
        scan = 0x1d;
        break;
    }
    if (!scan) return 0;
    bool down = AKeyEvent_getAction(event) == AKEY_EVENT_ACTION_DOWN;
    if (down) touch::keyboardHints = true;
    physical[scan] = down;
    if (!held[scan]) setGuestKey(scan, down);
    return 1;
}

void releaseInput() {
    physical = {};
    held = {};
    touch::keyboardHints = false;
    touch::drivingHints = false;
    previous = {};
    key = 0;
    waitForNeutral = touch::remapping.load();
    const float neutral[6]{};
    setGuestPad(neutral, 0, 0, 0);
    clearGuestInput();
}

// Navigation is separate from the DirectInput action map. Wait for the
// selecting A press to end before listening for a binding, and for the
// new binding to be released before passing navigation back to the menu.
static bool updateTouchPad(const Controls& c, bool driving, bool remap) {
    using namespace touch;
    static bool lastRemap;
    if (remap != lastRemap) {
        waitForNeutral = true;
        lastRemap = remap;
    }
    uint32_t buttons = 0;
    auto press = [&](Button b, bool down) { if (down) buttons |= 1u << b; };
    press(A, c.a);
    press(B, c.b);
    press(X, c.x);
    press(Y, c.y);
    press(LeftGrip, c.leftGrip > .35f);
    press(RightGrip, c.grip > .35f);
    press(ShiftUp, c.gears > .6f);
    press(ShiftDown, c.gears < -.6f);
    press(LeftClick, c.keyboard);
    press(RightClick, c.rightClick);
    if (driving || (!buttons && std::abs(c.steer) < .25f && std::abs(c.vertical) < .25f &&
                    c.gas < .1f && c.brake < .1f && !c.menu))
        waitForNeutral = false;
    float axes[6]{};
    if ((driving || remap) && !waitForNeutral) {
        axes[StickX] = c.steer;
        axes[Gas] = std::clamp(c.gas, 0.f, 1.f);
        axes[Brake] = std::clamp(c.brake, 0.f, 1.f);
    } else buttons = 0;
    setGuestPad(axes, buttons, 0, 0);
    return remap || waitForNeutral;
}

void input(Controls c) {
    if (!worker) return;
    std::array<bool, 256> keys{};
    auto& keyboard = vkbd::state();
    const bool driving = fo2InRace();
    const bool remap = touch::remapping.load();
    const bool capturing = updateTouchPad(c, driving, remap);
    touch::drivingHints.store(driving, std::memory_order_relaxed);
    if (touch::keyboardHints && (c.a || c.b || c.x || c.menu || c.keyboard ||
        std::abs(c.steer) > .35f || std::abs(c.vertical) > .45f || driving || remap))
        touch::keyboardHints = false;
    if (driving || capturing) {
        keyboard.visible = false;
        key = 0;
    } else if (c.keyboard && !previous.keyboard) {
        keyboard.visible = !keyboard.visible.load();
    }
    if (keyboard.visible) {
        auto step = [](float v, float last) {
            return int(v > .55f && last <= .55f) - int(v < -.55f && last >= -.55f);
        };
        vkbd::move(step(c.steer, previous.steer), step(-c.vertical, -previous.vertical));
        if (c.b || c.menu) keyboard.visible = false;
        if (c.y && !previous.y) keyboard.shift = !keyboard.shift.load();
        if ((c.a && !previous.a) || (c.x && !previous.x)) {
            const auto& k = vkbd::current();
            shift = false;
            key = 0;
            if (c.x)
                key = 0x0e;
            else if (k.special == vkbd::kShift)
                keyboard.shift = !keyboard.shift.load();
            else {
                key = k.scan;
                shift = k.needsShift || (keyboard.shift && k.lower >= 'a' && k.lower <= 'z');
                if (k.special == vkbd::kEnter) keyboard.visible = false;
            }
            release = Clock::now() + std::chrono::milliseconds(85);
        }
    } else if (capturing || driving) {
        keys[0x01] = c.menu && (driving || remap);
    } else {
        keys[0x01] = c.menu || c.b;
        keys[0x1c] = c.a;
        keys[touch::menuExtraScan] = touch::menuExtra(c.x, previous.x, held[touch::menuExtraScan]);
        keys[0xcb] = c.steer < -.35f;
        keys[0xcd] = c.steer > .35f;
        keys[0xc8] = c.vertical > .45f;
        keys[0xd0] = c.vertical < -.45f;
    }
    if (key && Clock::now() < release) {
        keys[key] = true;
        keys[0x2a] = shift;
    } else
        key = 0;
    // Shift must already be pressed when the guest queues a letter's WM_KEYDOWN.
    if (keys[0x2a] && !held[0x2a]) setGuestKey(0x2a, true);
    for (unsigned i = 0; i < keys.size(); ++i)
        if (keys[i] != held[i] && !physical[i]) setGuestKey(i, keys[i]);
    held = keys;
    previous = c;
}

// As in the PortMaster launcher, keep the saved mode in sync with the only
// advertised mode. A mismatch resets the game's other graphics options.
static void updateDisplayMode(const std::filesystem::path& path) {
    std::fstream file(path, std::ios::binary | std::ios::in | std::ios::out);
    if (!file) return; // The game creates device.cfg on first launch.
    constexpr std::streamoff offset = 120;
    constexpr std::array<uint32_t, 3> mode{width, height, 32}; // little-endian on arm64-v8a
    std::array<uint32_t, 3> saved{};
    file.seekg(offset);
    if (!file.read(reinterpret_cast<char*>(saved.data()), sizeof(saved)) || saved == mode) return;
    file.seekp(offset);
    file.write(reinterpret_cast<const char*>(mode.data()), sizeof(mode));
    file.close();
    if (!file) __android_log_print(ANDROID_LOG_WARN, "FO2VR", "Could not update device.cfg display mode");
}

void startGame(android_app* app) {
    if (!app->activity->externalDataPath) throw std::runtime_error("App storage unavailable");
    const std::filesystem::path base(app->activity->externalDataPath);
    const auto dir = base / "gamedata";
    std::error_code ec;
    std::filesystem::create_directories(dir / "Savegame", ec);
    if (ec) {
        message = "Cannot create gamedata/Savegame";
        __android_log_print(ANDROID_LOG_ERROR, "FO2VR", "%s in %s (%s)", message.c_str(), dir.c_str(),
                            ec.message().c_str());
        return;
    }
    // GameActivity has locked and checked the edition-specific files before
    // onResume. FlatOut reads the Steam or GOG archive list from "filesystem".
    if (chdir(base.c_str())) throw std::runtime_error("Cannot enter app storage");
    updateDisplayMode(dir / "Savegame" / "device.cfg");
    setenv("FO2_DIRECTINPUT_PAD", "1", 1);
    setGuestPadConnected(true);
    setD3D9Compatibility(true, 1);
    setD3D9HostWindow(app->window);
    setD3D9RenderSize(width, height);
    acknowledgeD3D9Surface(true);
    setGuestDisplaySize(width, height);
    setGuestResolution(width, height);
    // Present is paced by the headset's xrWaitFrame. A separate CPU timer
    // drifts relative to the predicted display times and causes repeats.
    setGuestFrameLimit(0);
    std::ifstream config(base / "online-server.cfg");
    if (config) {
        const auto server = fo2online::readServer(config);
        if (!server) __android_log_print(ANDROID_LOG_WARN, "FO2VR", "Invalid online-server.cfg, using LAN only");
        setGuestOnlineServer(server.value_or(""));
    }
    setGuestLanguage("English");
    setGuestWidescreen(false);
    app->onInputEvent = onInput;
    worker = new GuestBootWorker;
    worker->start(dir / "FlatOut2.exe");
    __android_log_print(ANDROID_LOG_INFO, "FO2VR", "Starting game in %s", dir.c_str());
}

const std::string& status() {
    if (worker && worker->isFinished() && message.empty()) {
        message = "Game stopped. Check logcat.";
        __android_log_print(ANDROID_LOG_ERROR, "FO2VR", "%s", worker->status().c_str());
    }
    return message;
}

void stopGame() {
    if (worker) {
        setGuestPaused(false);
        if (!worker->isFinished()) quiesceGuestFilesForExit(1000);
        delete worker;
        worker = nullptr;
    }
    setD3D9HostWindow(nullptr);
    acknowledgeD3D9Surface(false);
    message.clear();
    releaseInput();
}
} // namespace quest

static void waitForCommand(android_app* app) {
    android_poll_source* source{};
    if (ALooper_pollOnce(-1, nullptr, nullptr, reinterpret_cast<void**>(&source)) >= 0 && source)
        source->process(app, source);
}

void android_main(android_app* app) {
    // A direct Horizon launch can redirect to the update panel before onResume.
    // Let Android destroy that activity normally. No guest state needs resetting,
    // and exiting the process here can race the panel's launch of the real game.
    while (!app->window || app->activityState != APP_CMD_RESUME) {
        waitForCommand(app);
        if (app->destroyRequested) return;
    }
    JNIEnv* env{};
    auto* vm = app->activity->vm;
    if (vm->AttachCurrentThread(&env, nullptr) != JNI_OK) return;
    try {
        quest::run(app);
    } catch (const std::exception& e) {
        __android_log_print(ANDROID_LOG_ERROR, "FO2VR", "Shutdown: %s", e.what());
    }
    vm->DetachCurrentThread();
    if (!app->destroyRequested) {
        ANativeActivity_finish(app->activity);
        while (!app->destroyRequested) waitForCommand(app);
    }
    // The guest reserves a fixed address range and its global state can only
    // boot once per process. Android caches destroyed activities' processes.
    // The installer has its own process. Exit after teardown, never on pause.
    std::_Exit(0);
}
