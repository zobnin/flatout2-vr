#define XR_USE_PLATFORM_ANDROID
#define XR_USE_GRAPHICS_API_OPENGL_ES
#include "xr.h"
#include "bridge.h"
#include "visibility.h"
#include "handoff.h"
#include "scene_swapchains.h"
#include "fps.h"
#include "frame_trace.h"
#include "display.h"
#include "haptics.h"
#include <GLES2/gl2ext.h>
#include "guest_runtime.h"
#include "vkbd_font.h"
#include <android/log.h>
#include <openxr/openxr_platform.h>
#include <algorithm>
#include <cstring>
#include <fstream>
#include <mutex>
#include <sys/system_properties.h>
#include <unistd.h>
#include <stdexcept>
#include <vector>

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "FO2VR", __VA_ARGS__)
#define XR(call) check((call), #call)

namespace quest {
namespace {
void check(XrResult result, const char* call) {
    if (XR_FAILED(result)) throw std::runtime_error(std::string(call) + " failed " + std::to_string(result));
}

void makeCurrent(EGLDisplay display, EGLConfig config, EGLContext share, EGLContext& context,
                 EGLSurface& surface) {
    const EGLint attrs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    const EGLint size[] = {EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE};
    context = eglCreateContext(display, config, share, attrs);
    surface = eglCreatePbufferSurface(display, config, size);
    if (!context || !surface || !eglMakeCurrent(display, surface, surface, context))
        throw std::runtime_error("EGL initialization failed " + std::to_string(eglGetError()));
}

// Pose queries do not need to wait on swapchain acquisition or on GPU work.
struct Exchange {
    EGLDisplay display{};
    EGLConfig config{};
    EGLContext context{};
    FrameHandoff frames;
    std::mutex mutex;
    SceneView scene{};
} exchange;

} // namespace

void startRenderer(EGLDisplay& display, EGLConfig& config, EGLContext& context, EGLSurface& surface) {
    display = exchange.display;
    config = exchange.config;
    makeCurrent(display, config, exchange.context, context, surface);
    // Original game shaders already produce display-encoded colours.
    if (std::strstr(reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS)),
                    "GL_EXT_sRGB_write_control"))
        glDisable(GL_FRAMEBUFFER_SRGB_EXT);
    LOG("D3D9 renderer %s", glGetString(GL_RENDERER));
}

SceneView predictedScene() {
    std::lock_guard lock(exchange.mutex);
    return exchange.scene;
}

GLuint beginImage(Camera& camera, bool driving) {
    // The prediction travels with the image. A late GL wake-up must not pick
    // up the following refresh's pose from the visibility thread's mailbox.
    const GLuint image = exchange.frames.begin(camera);
    camera.stereo = image && camera.stereo && driving;
    return image;
}

void finishImage(const Camera& camera, bool valid) {
    exchange.frames.finish(camera, valid);
}

namespace {
constexpr auto stereo = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
constexpr XrPosef identity = {{0, 0, 0, 1}, {0, 0, 0}};

struct Swapchain {
    XrSwapchain handle{};
    std::vector<XrSwapchainImageOpenGLESKHR> images;
    std::optional<uint32_t> acquired;
    GLuint writing{}, released{};

    bool create(XrSession session, const XrSwapchainCreateInfo& sc) {
        auto result = xrCreateSwapchain(session, &sc, &handle);
        if (XR_FAILED(result)) {
            LOG("Swapchain %ux%u rejected (%d)", sc.width, sc.height, int(result));
            handle = XR_NULL_HANDLE;
            return false;
        }
        uint32_t n{};
        result = xrEnumerateSwapchainImages(handle, 0, &n, nullptr);
        if (XR_SUCCEEDED(result) && n) {
            images.assign(n, {XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR});
            auto* data = reinterpret_cast<XrSwapchainImageBaseHeader*>(images.data());
            result = xrEnumerateSwapchainImages(handle, n, &n, data);
        }
        if (XR_FAILED(result) || !n) {
            LOG("Cannot enumerate swapchain images (%d)", int(result));
            destroy();
            return false;
        }
        return true;
    }

    uint32_t acquireIndex() {
        uint32_t index{};
        XrSwapchainImageAcquireInfo ai{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
        XR(xrAcquireSwapchainImage(handle, &ai, &index));
        return index;
    }

    GLuint acquire(bool early = false, bool keepReleased = false) {
        if (!acquired) acquired = acquireIndex();
        const GLuint image = images[*acquired].image;
        if (early && keepReleased && image == released) return 0;
        XrSwapchainImageWaitInfo wi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
        wi.timeout = early ? 0 : XR_INFINITE_DURATION;
        const auto result = xrWaitSwapchainImage(handle, &wi);
        // A timed-out wait leaves the same acquired index pending.
        if (result == XR_TIMEOUT_EXPIRED) {
            if (early) return 0;
            throw std::runtime_error("Infinite swapchain wait timed out");
        }
        check(result, "xrWaitSwapchainImage");
        acquired.reset();
        writing = image;
        // Even after xrEndFrame the previous image may be needed for a repeat.
        // Hold its index until we acquire a different one, then release the
        // untouched image before waiting on the next (OpenXR FIFO order).
        if (keepReleased && image == released && images.size() > 1) {
            acquired = acquireIndex();
            release();
            LOG("Protected repeated texture %u, acquired index %u", image, *acquired);
            return acquire();
        }
        return image;
    }

    void release() {
        XrSwapchainImageReleaseInfo info{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
        XR(xrReleaseSwapchainImage(handle, &info));
        released = writing;
        writing = 0;
    }

    void destroy() {
        if (handle) xrDestroySwapchain(handle);
        handle = XR_NULL_HANDLE;
        acquired.reset();
        writing = released = 0;
        images.clear();
    }
};

struct Runtime {
    EGLSurface surface{};
    XrInstance instance{};
    XrSession session{};
    XrSpace local{}, view{};
    SceneSwapchains<Swapchain> scene;
    Swapchain counter, retired, pendingScene;
    XrSwapchainCreateInfo sceneInfo{XR_TYPE_SWAPCHAIN_CREATE_INFO};
    EyeSize activeSize{};
    DisplaySettings settings;
    DisplayRates rates;
    bool queued{};
    FrameHandoff::Timing shownTiming{};
    static constexpr int counterWidth = 144, counterHeight = 40;
    FrameRate rate;
    FrameTrace trace;
#ifdef FO2_RACE_TEST
    race::Capture captureRace;
    race::Capture::Step step = race::Capture::Wait;
#endif

    bool shouldTrace(XrTime time, bool fresh) {
        if (!shown.stereo) return false;
#ifdef FO2_RACE_TEST
        if (!race::request) return true;
        const auto& run = *race::request;
        step = captureRace.sample(time, fresh, shown.scene.racePhase, run.seconds);
        if (step == race::Capture::Begin)
            LOG("RaceTest START id=%s track=%u drivers=%u display_ns=%lld", run.id.c_str(),
                run.track, shown.scene.drivers, static_cast<long long>(time));
        return step != race::Capture::Wait && step != race::Capture::Abort;
#else
        return true;
#endif
    }

    std::optional<int> counterValue;
    unsigned lastTimeouts{};
    XrActionSet actions{};
    XrAction stick{}, gas{}, brake{}, grip{}, leftGrip{}, gears{}, rightClick{};
    XrAction a{}, b{}, x{}, y{}, menu{}, keyboard{};
    XrAction leftImpact{}, rightImpact{};
    bool reportedImpactError{};
    GLuint readFbo{};
    XrSessionState state = XR_SESSION_STATE_UNKNOWN;
    XrVector3f origin{};
    Camera shown{}, prediction{};
    bool running{}, centered{};
    std::string lastMessage;
    unsigned frames = 0;

    void resetPace() {
        rate.reset();
        scene.resetPace();
        trace.reset();
        lastTimeouts = exchange.frames.timeoutCount();
    }

    ~Runtime() {
        exchange.frames.stop();
        stopGame();
        trace.save();
        if (scene.writing() || retired.handle) {
            exchange.frames.withdraw();
            glFinish();
            XrSwapchainImageReleaseInfo info{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
            xrReleaseSwapchainImage(retired.handle ? retired.handle : scene.writer().handle, &info);
            retired.destroy();
        }
        if (local) xrDestroySpace(local);
        if (view) xrDestroySpace(view);
        scene.destroy();
        counter.destroy();
        pendingScene.destroy();
        if (session) xrDestroySession(session);
        if (actions) xrDestroyActionSet(actions);
        if (instance) xrDestroyInstance(instance);
        auto& e = exchange;
        if (e.display) {
            if (e.context) {
                eglMakeCurrent(e.display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
                eglDestroyContext(e.display, e.context);
            }
            if (surface) eglDestroySurface(e.display, surface);
            eglTerminate(e.display);
        }
    }

    void init(android_app* app) {
        auto& e = exchange;
        e.display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
        const EGLint attrs[] = {EGL_RENDERABLE_TYPE,
                                EGL_OPENGL_ES3_BIT,
                                EGL_SURFACE_TYPE,
                                EGL_PBUFFER_BIT,
                                EGL_RED_SIZE,
                                8,
                                EGL_GREEN_SIZE,
                                8,
                                EGL_BLUE_SIZE,
                                8,
                                EGL_ALPHA_SIZE,
                                8,
                                EGL_SAMPLES,
                                0,
                                EGL_NONE};
        EGLint count{};
        if (!eglInitialize(e.display, nullptr, nullptr) ||
            !eglChooseConfig(e.display, attrs, &e.config, 1, &count) || count != 1)
            throw std::runtime_error("No GLES 3 EGL config");
        makeCurrent(e.display, e.config, EGL_NO_CONTEXT, e.context, surface);
        PFN_xrInitializeLoaderKHR initialize{};
        XR(xrGetInstanceProcAddr(XR_NULL_HANDLE, "xrInitializeLoaderKHR",
                                 reinterpret_cast<PFN_xrVoidFunction*>(&initialize)));
        XrLoaderInitInfoAndroidKHR loader{XR_TYPE_LOADER_INIT_INFO_ANDROID_KHR};
        loader.applicationVM = app->activity->vm;
        loader.applicationContext = app->activity->clazz;
        XR(initialize(reinterpret_cast<XrLoaderInitInfoBaseHeaderKHR*>(&loader)));
        XrInstanceCreateInfoAndroidKHR android{XR_TYPE_INSTANCE_CREATE_INFO_ANDROID_KHR};
        android.applicationVM = loader.applicationVM;
        android.applicationActivity = loader.applicationContext;
        uint32_t countExt{};
        XR(xrEnumerateInstanceExtensionProperties(nullptr, 0, &countExt, nullptr));
        std::vector<XrExtensionProperties> supported(countExt, {XR_TYPE_EXTENSION_PROPERTIES});
        XR(xrEnumerateInstanceExtensionProperties(nullptr, countExt, &countExt, supported.data()));
        bool canSetRate = std::any_of(supported.begin(), supported.end(), [](const auto& ext) {
            return std::strcmp(ext.extensionName, XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME) == 0;
        });
        const char* extensions[] = {XR_KHR_ANDROID_CREATE_INSTANCE_EXTENSION_NAME,
                                    XR_KHR_OPENGL_ES_ENABLE_EXTENSION_NAME,
                                    XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME};
        XrInstanceCreateInfo ci{XR_TYPE_INSTANCE_CREATE_INFO, &android};
        std::strcpy(ci.applicationInfo.applicationName, "FlatOut 2 VR");
        ci.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 0);
        ci.enabledExtensionCount = canSetRate ? 3 : 2;
        ci.enabledExtensionNames = extensions;
        XR(xrCreateInstance(&ci, &instance));
        XrSystemGetInfo system{XR_TYPE_SYSTEM_GET_INFO};
        system.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
        XrSystemId id{};
        XR(xrGetSystem(instance, &system, &id));
        PFN_xrGetOpenGLESGraphicsRequirementsKHR requirements{};
        XR(xrGetInstanceProcAddr(instance, "xrGetOpenGLESGraphicsRequirementsKHR",
                                 reinterpret_cast<PFN_xrVoidFunction*>(&requirements)));
        XrGraphicsRequirementsOpenGLESKHR caps{XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_ES_KHR};
        XR(requirements(instance, id, &caps));
        XrGraphicsBindingOpenGLESAndroidKHR binding{XR_TYPE_GRAPHICS_BINDING_OPENGL_ES_ANDROID_KHR};
        binding.display = e.display;
        binding.config = e.config;
        binding.context = e.context;
        XrSessionCreateInfo si{XR_TYPE_SESSION_CREATE_INFO, &binding};
        si.systemId = id;
        XR(xrCreateSession(instance, &si, &session));
        char model[PROP_VALUE_MAX]{};
        __system_property_get("ro.product.model", model);
        settings.load(app->activity->externalDataPath, model);
        const auto panel = sizes[settings.panel];
        LOG("%s default %dx%d per eye at %.0f Hz", model, panel.w, panel.h, defaultRate);
        trace.init(app->activity->externalDataPath);
        if (canSetRate) rates.init(instance, session, settings);
        for (float hz : settings.rates) LOG("Supported display mode %.2f Hz", hz);
        XrReferenceSpaceCreateInfo ri{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
        ri.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
        ri.poseInReferenceSpace = identity;
        XR(xrCreateReferenceSpace(session, &ri, &local));
        ri.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
        XR(xrCreateReferenceSpace(session, &ri, &view));
        bindControls();
        if (std::strstr(reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS)),
                        "GL_EXT_sRGB_write_control"))
            glDisable(GL_FRAMEBUFFER_SRGB_EXT);
        e.frames.start();
        glGenFramebuffers(1, &readFbo);
    }

    void createSwapchains() {
        uint32_t n{};
        XR(xrEnumerateSwapchainFormats(session, 0, &n, nullptr));
        std::vector<int64_t> formats(n);
        XR(xrEnumerateSwapchainFormats(session, n, &n, formats.data()));
        XrSwapchainCreateInfo sc{XR_TYPE_SWAPCHAIN_CREATE_INFO};
        sc.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
        sc.format = std::find(formats.begin(), formats.end(), GL_SRGB8_ALPHA8) != formats.end()
                        ? GL_SRGB8_ALPHA8
                        : GL_RGBA8;
        sc.sampleCount = sc.faceCount = sc.mipCount = 1;
        sc.arraySize = 2;
        sceneInfo = sc;
        activeSize = sizes[settings.selected];
        if (!createScene(scene.front, activeSize)) {
            if (activeSize == EyeSize{} || !createScene(scene.front, {}))
                throw std::runtime_error("Cannot allocate OpenXR render target");
            activeSize = {};
            settings.selected = defaultSize;
        }
        if (settings.showFps && !ensureCounter()) settings.showFps = false;
        createSpare();
        displayMenu.sync(settings);
        LOG("OpenXR initialized, %dx%d per eye, direct array, FPS counter %s",
            activeSize.w, activeSize.h, settings.showFps ? "on" : "off");
    }

    bool ensureCounter() {
        if (counter.handle) return true;
        auto info = sceneInfo;
        info.arraySize = 1;
        info.width = counterWidth;
        info.height = counterHeight;
        return counter.create(session, info);
    }

    bool createScene(Swapchain& chain, EyeSize size) {
        auto info = sceneInfo;
        info.width = size.w;
        info.height = size.h;
        return chain.create(session, info);
    }

    void createSpare() {
        // One chain is sufficient for correctness. A second lets GL start
        // without waiting for the compositor to finish with the first.
        createScene(scene.spare, activeSize);
        LOG("Scene swapchain images %zu + %zu at %dx%d per eye",
            scene.front.images.size(), scene.spare.images.size(), activeSize.w, activeSize.h);
    }

    bool requestRate(float hz) {
        if (settings.rates.empty()) return true;
        const auto result = rates.request(session, hz);
        LOG("Display request %.2f Hz, result %d", hz, int(result));
        return XR_SUCCEEDED(result);
    }

    void applySettings(DisplayChoice choice) {
        const auto requested = sizes[choice.size];
        const float hz = choice.hz;
        if (choice.size == settings.selected && hz == settings.target &&
            choice.showFps == settings.showFps && choice.showHud == settings.showHud) return;
        if (choice.showFps && !ensureCounter()) return;
        if (requested != activeSize && !createScene(pendingScene, requested)) {
            LOG("Rejected VR resolution %dx%d", requested.w, requested.h);
            return;
        }
        const bool changingHz = settings.target != hz;
        if (changingHz && !requestRate(hz)) {
            pendingScene.destroy();
            return;
        }
        if (!settings.save(choice)) {
            pendingScene.destroy();
            if (changingHz) requestRate(settings.target);
            LOG("Could not save VR display settings");
            return;
        }
        settings.selected = choice.size;
        settings.target = hz;
        settings.showFps = choice.showFps;
        settings.showHud = choice.showHud;
        LOG("Saved VR settings %dx%d per eye, target %.2f Hz, FPS counter %s, race HUD %s",
            requested.w, requested.h, hz, settings.showFps ? "on" : "off", settings.showHud ? "on" : "off");
        counterValue.reset();
        resetPace();
    }

    XrPath path(const char* name) {
        XrPath result{};
        XR(xrStringToPath(instance, name, &result));
        return result;
    }

    void bindControls() {
        XrActionSetCreateInfo ci{XR_TYPE_ACTION_SET_CREATE_INFO};
        std::strcpy(ci.actionSetName, "driving");
        std::strcpy(ci.localizedActionSetName, "Driving");
        XR(xrCreateActionSet(instance, &ci, &actions));
        std::vector<XrActionSuggestedBinding> bindings;
        auto bind = [&](XrAction& action, const char* name, const char* source,
                        XrActionType type = XR_ACTION_TYPE_BOOLEAN_INPUT) {
            XrActionCreateInfo ac{XR_TYPE_ACTION_CREATE_INFO};
            ac.actionType = type;
            std::strcpy(ac.actionName, name);
            std::strcpy(ac.localizedActionName, name);
            XR(xrCreateAction(actions, &ac, &action));
            bindings.push_back({action, path(source)});
        };
        bind(stick, "steer", "/user/hand/left/input/thumbstick", XR_ACTION_TYPE_VECTOR2F_INPUT);
        bind(gas, "accelerate", "/user/hand/right/input/trigger/value", XR_ACTION_TYPE_FLOAT_INPUT);
        bind(brake, "brake", "/user/hand/left/input/trigger/value", XR_ACTION_TYPE_FLOAT_INPUT);
        bind(grip, "nitro", "/user/hand/right/input/squeeze/value", XR_ACTION_TYPE_FLOAT_INPUT);
        bind(leftGrip, "look_back", "/user/hand/left/input/squeeze/value", XR_ACTION_TYPE_FLOAT_INPUT);
        bind(gears, "gear_shift", "/user/hand/right/input/thumbstick", XR_ACTION_TYPE_VECTOR2F_INPUT);
        bind(rightClick, "player_list", "/user/hand/right/input/thumbstick/click");
        bind(a, "accept", "/user/hand/right/input/a/click");
        bind(b, "back", "/user/hand/right/input/b/click");
        bind(x, "camera", "/user/hand/left/input/x/click");
        bind(y, "reset", "/user/hand/left/input/y/click");
        bind(menu, "pause", "/user/hand/left/input/menu/click");
        bind(keyboard, "keyboard", "/user/hand/left/input/thumbstick/click");
        bind(leftImpact, "left_impact", "/user/hand/left/output/haptic", XR_ACTION_TYPE_VIBRATION_OUTPUT);
        bind(rightImpact, "right_impact", "/user/hand/right/output/haptic", XR_ACTION_TYPE_VIBRATION_OUTPUT);
        XrInteractionProfileSuggestedBinding profile{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
        profile.interactionProfile = path("/interaction_profiles/oculus/touch_controller");
        profile.countSuggestedBindings = bindings.size();
        profile.suggestedBindings = bindings.data();
        XR(xrSuggestInteractionProfileBindings(instance, &profile));
        XrSessionActionSetsAttachInfo attach{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
        attach.countActionSets = 1;
        attach.actionSets = &actions;
        XR(xrAttachSessionActionSets(session, &attach));
    }

    void updateHaptics(bool driving) {
        const auto pulse = touch::impacts.poll(driving);
        if (!pulse) return;
        XrHapticVibration vibration{XR_TYPE_HAPTIC_VIBRATION};
        vibration.duration = pulse->remaining.count();
        vibration.frequency = XR_FREQUENCY_UNSPECIFIED;
        vibration.amplitude = pulse->amplitude;
        for (auto action : {leftImpact, rightImpact}) {
            XrHapticActionInfo info{XR_TYPE_HAPTIC_ACTION_INFO};
            info.action = action;
            const auto result = pulse->amplitude > 0
                ? xrApplyHapticFeedback(session, &info, reinterpret_cast<const XrHapticBaseHeader*>(&vibration))
                : xrStopHapticFeedback(session, &info);
            if (XR_FAILED(result) && !reportedImpactError) {
                LOG("Touch haptic feedback unavailable (%d)", int(result));
                reportedImpactError = true;
            }
        }
    }

    void pollInput() {
#ifdef FO2_RACE_TEST
        if (race::request) return;
#endif
        if (state != XR_SESSION_STATE_FOCUSED) return;
        XrActiveActionSet active{actions, XR_NULL_PATH};
        XrActionsSyncInfo sync{XR_TYPE_ACTIONS_SYNC_INFO};
        sync.countActiveActionSets = 1;
        sync.activeActionSets = &active;
        if (xrSyncActions(session, &sync) != XR_SUCCESS) {
            updateHaptics(false);
            input({});
            return;
        }
        XrActionStateGetInfo get{XR_TYPE_ACTION_STATE_GET_INFO};
        auto button = [&](XrAction action) {
            XrActionStateBoolean v{XR_TYPE_ACTION_STATE_BOOLEAN};
            get.action = action;
            XR(xrGetActionStateBoolean(session, &get, &v));
            return v.isActive && v.currentState;
        };
        auto axis = [&](XrAction action) {
            XrActionStateFloat v{XR_TYPE_ACTION_STATE_FLOAT};
            get.action = action;
            XR(xrGetActionStateFloat(session, &get, &v));
            return v.isActive ? v.currentState : 0.f;
        };
        auto thumbstick = [&](XrAction action) {
            XrActionStateVector2f v{XR_TYPE_ACTION_STATE_VECTOR2F};
            get.action = action;
            XR(xrGetActionStateVector2f(session, &get, &v));
            return v.isActive ? v.currentState : XrVector2f{};
        };
        const auto left = thumbstick(stick);
        Controls c{left.x, left.y, axis(gas), axis(brake), axis(grip), axis(leftGrip), thumbstick(gears).y,
                   button(a), button(b), button(x), button(y), button(menu), button(keyboard), button(rightClick)};
        if (!pendingScene.handle) {
            if (auto choice = displayMenu.take()) {
                applySettings(*choice);
                displayMenu.sync(settings);
            }
        }
        input(c);
        updateHaptics(!c.menu && fo2InRace());
    }

    bool events() {
        for (;;) {
            XrEventDataBuffer ev{XR_TYPE_EVENT_DATA_BUFFER};
            const auto result = xrPollEvent(instance, &ev);
            if (result == XR_EVENT_UNAVAILABLE) return true;
            XR(result);
            if (ev.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING) return false;
            if (ev.type == XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING) centered = false;
            if (ev.type == XR_TYPE_EVENT_DATA_DISPLAY_REFRESH_RATE_CHANGED_FB) {
                settings.actual = reinterpret_cast<XrEventDataDisplayRefreshRateChangedFB&>(ev).toDisplayRefreshRate;
                LOG("Display active %.2f Hz", settings.actual);
                resetPace();
            }
            if (ev.type != XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) continue;
            state = reinterpret_cast<XrEventDataSessionStateChanged&>(ev).state;
            resetPace();
            LOG("OpenXR session state %d", int(state));
            if (state != XR_SESSION_STATE_FOCUSED) {
                updateHaptics(false);
                releaseInput();
            }
            else {
                if (rates.enumerate && settings.rates.empty()) rates.init(instance, session, settings);
                rates.read(session, settings);
                displayMenu.sync(settings);
                LOG("Display active %.2f Hz, target %.2f Hz", settings.actual, settings.target);
                if (std::abs(settings.target - settings.actual) > .1f) requestRate(settings.target);
            }
            if (state == XR_SESSION_STATE_READY) {
                createSwapchains();
                XrSessionBeginInfo begin{XR_TYPE_SESSION_BEGIN_INFO};
                begin.primaryViewConfigurationType = stereo;
                XR(xrBeginSession(session, &begin));
                running = true;
            } else if (state == XR_SESSION_STATE_STOPPING) {
                // Android can pause the GL thread mid-draw. Keep that one
                // swapchain alive until its image is returned after resume.
                if (scene.writing()) {
                    if (exchange.frames.withdraw()) {
                        glFinish();
                        scene.release(false);
                    } else {
                        std::swap(scene.writer(), retired);
                    }
                }
                XR(xrEndSession(session));
                running = false;
                glBindTexture(GL_TEXTURE_2D, 0);
                scene.destroy();
                counter.destroy();
                pendingScene.destroy();
                counterValue.reset();
                queued = false;
                trace.save();
            } else if (state == XR_SESSION_STATE_EXITING || state == XR_SESSION_STATE_LOSS_PENDING)
                return false;
        }
    }

    XrSpace sceneSpace() const {
#ifdef FO2_RACE_TEST
        // A headset on a desk may be looking at the roof or behind the
        // driver. In unattended races use the headset-relative eye poses,
        // preserving the real IPD, FOV and projection for each eye.
        if (race::request) return view;
#endif
        return local;
    }

    void locate(XrTime time) {
        XrViewLocateInfo info{XR_TYPE_VIEW_LOCATE_INFO};
        info.viewConfigurationType = stereo;
        info.space = sceneSpace();
        info.displayTime = time;
        XrViewState vs{XR_TYPE_VIEW_STATE};
        XrView views[2]{{XR_TYPE_VIEW}, {XR_TYPE_VIEW}};
        uint32_t n{};
        XR(xrLocateViews(session, &info, &vs, 2, &n, views));
        constexpr auto valid = XR_VIEW_STATE_POSITION_VALID_BIT | XR_VIEW_STATE_ORIENTATION_VALID_BIT;
        prediction.stereo = n == 2 && (vs.viewStateFlags & valid) == valid;
        if (prediction.stereo) updatePose(views, time);
        // Only publish the culling basis. Invalid tracking must clear it too.
        const auto basis = sceneView(prediction);
        std::lock_guard lock(exchange.mutex);
        exchange.scene = basis;
    }

    void updatePose(const XrView (&views)[2], XrTime time) {
        const auto l = views[0].pose.position, r = views[1].pose.position;
        const XrVector3f head{(l.x + r.x) / 2, (l.y + r.y) / 2, (l.z + r.z) / 2};
        if (!centered) {
            origin = head;
            centered = true;
            LOG("Stereo tracking valid, eye distance %.1f mm",
                1000.f * std::hypot(l.x - r.x, l.y - r.y, l.z - r.z));
        }
        prediction.headOffset = {head.x - origin.x, head.y - origin.y, head.z - origin.z};
        prediction.displayTime = time;
        for (int i = 0; i < 2; ++i) {
            prediction.pose[i] = views[i].pose;
            prediction.fov[i] = views[i].fov;
            prediction.eye[i] = projection(views[i].pose, views[i].fov, origin);
        }
    }

    static void drawText(uint32_t* pixels, int w, int h, const std::string& s, int y, int scale,
                         uint32_t color) {
        int left = (w - int(s.size()) * 10 * scale) / 2;
        for (unsigned char ch : s) {
            int c = ch - 32;
            if (c < 0 || c >= 96) continue;
            for (int py = 0; py < 16 * scale && y + py < h; ++py)
                for (int px = 0; px < 16 * scale; ++px) {
                    int x = left + px;
                    int index = (c / 16 * 16 + py / scale) * kVkbdFontW + c % 16 * 16 + px / scale;
                    if (x >= 0 && x < w && kVkbdFont[index] > 80)
                        pixels[(h - 1 - y - py) * w + x] = color;
                }
            left += 10 * scale;
        }
    }

    void panel(const std::string& text) {
        const auto [width, height] = activeSize;
        std::vector<uint32_t> pixels(width * height, 0xff221811);
        drawText(pixels.data(), width, height, "FLATOUT 2 VR", height / 2 - 110, 6, 0xff41acff);
        drawText(pixels.data(), width, height, text, height / 2 + 34, 3, 0xfff8f7f5);
        glBindTexture(GL_TEXTURE_2D_ARRAY, scene.front.acquire());
        glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, 0, 0, width, height, 1, GL_RGBA, GL_UNSIGNED_BYTE,
                        pixels.data());
        glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
        glFlush();
        scene.front.release();
        lastMessage = text;
        shown = {};
        scene.haveImage = true;
    }

    void updateCounter(int value) {
        if (value == counterValue) return;
        constexpr int w = counterWidth;
        std::array<uint32_t, counterWidth * counterHeight> pixels;
        pixels.fill(0xb0000000);
        auto label = (value < 0 ? "--" : std::to_string(value)) + " FPS";
        drawText(pixels.data(), w, counterHeight, label, 4, 2, 0xffffffff);
        glBindTexture(GL_TEXTURE_2D, counter.acquire());
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, counterHeight, GL_RGBA, GL_UNSIGNED_BYTE,
                        pixels.data());
        glFlush();
        auto err = glGetError();
        if (err != GL_NO_ERROR) LOG("FPS layer GL error 0x%x", err);
        counter.release();
        counterValue = value;
    }

#ifndef NDEBUG
    void capture(GLuint texture) {
        const auto [width, height] = shown.size;
        if (frames % 30 != 0 || access("capture.request", F_OK) != 0) return;
        // Multiview FBOs cannot be read directly. Read individual layers,
        // retaining the side-by-side file format of the diagnostic tool.
        const int count = shown.stereo ? 2 : 1;
        std::vector<uint8_t> pixels(width * height * 4 * count);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, readFbo);
        glPixelStorei(GL_PACK_ROW_LENGTH, width * count);
        for (int i = 0; i < count; ++i) {
            glFramebufferTextureLayer(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, texture, 0, i);
            glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data() + i * width * 4);
        }
        glPixelStorei(GL_PACK_ROW_LENGTH, 0);
        glFramebufferTextureLayer(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, 0, 0, 0);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
        if (FILE* f = std::fopen("capture.rgba", "wb")) {
            for (int row = height - 1; row >= 0; --row)
                std::fwrite(pixels.data() + 4 * width * count * row, 4, width * count, f);
            std::fclose(f);
            LOG("Captured %dx%d", width * count, height);
        }
        unlink("capture.request");
    }
#endif

    bool updateImage(FrameHandoff::Clock::time_point deadline) {
        if (retired.handle && exchange.frames.withdraw()) {
            glFinish();
            retired.release();
            retired.destroy();
        }
        const auto& error = status();
        if (scene.writing()) {
            auto done = exchange.frames.take(deadline);
            if (!done) return false;
            if (done->texture != scene.writing())
                throw std::runtime_error("Renderer returned the wrong OpenXR texture");
            if (done->valid && error.empty()) {
                if (frames++ == 0 || shown.stereo != done->camera.stereo || frames % 600 == 0)
                    LOG("Guest frame %u, %s", frames, done->camera.stereo ? "stereo" : "menu");
                shown = done->camera;
                shownTiming = done->timing;
#ifndef NDEBUG
                capture(done->texture);
#endif
                scene.release(true);
                return true;
            }
            scene.release(false);
        }
        if (!error.empty()) {
            if (!scene.haveImage || lastMessage != error) panel(error);
        } else if (!scene.haveImage && !frames) {
            panel("Loading game...");
        }
        return false;
    }

    void offerImage(bool early = false) {
        if (scene.writing() || retired.handle || !status().empty()) return;
        // Never replace a swapchain while the GL thread holds an image.
        if (pendingScene.handle) {
            if (early) return;
            glFinish();
            scene.destroy();
            std::swap(scene.front, pendingScene);
            activeSize = sizes[settings.selected];
            createSpare();
            resetPace();
            LOG("Direct render size %dx%d per eye", activeSize.w, activeSize.h);
        }
        const auto image = scene.acquire(early, shown.stereo);
        if (!image) return;
        // FrameHandoff copies the XR thread's pose together with this image.
        prediction.size = activeSize;
        exchange.frames.offer(image, prediction);
    }

    void frame() {
        using Clock = FrameHandoff::Clock;
        using namespace std::chrono;
        XrFrameWaitInfo wait{XR_TYPE_FRAME_WAIT_INFO};
        XrFrameState fs{XR_TYPE_FRAME_STATE};
        XR(xrWaitFrame(session, &wait, &fs));
        const auto wake = Clock::now();
        const auto period = nanoseconds(fs.predictedDisplayPeriod);
        if (!rates.current && fs.predictedDisplayPeriod > 0)
            settings.actual = float(1e9 / fs.predictedDisplayPeriod);
        XrFrameBeginInfo begin{XR_TYPE_FRAME_BEGIN_INFO};
        XR(xrBeginFrame(session, &begin));
        XrFrameEndInfo end{XR_TYPE_FRAME_END_INFO};
        end.displayTime = fs.predictedDisplayTime;
        end.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
        XrCompositionLayerProjection world{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
        XrCompositionLayerProjectionView eyes[2]{{XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW},
                                                 {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW}};
        XrCompositionLayerQuad screen{XR_TYPE_COMPOSITION_LAYER_QUAD};
        XrCompositionLayerQuad hud{XR_TYPE_COMPOSITION_LAYER_QUAD};
        const XrCompositionLayerBaseHeader* layers[2]{};
        pollInput();
        bool recover = false;
        if (fs.shouldRender) {
            locate(fs.predictedDisplayTime + fs.predictedDisplayPeriod);
            scene.observeDisplayTime(fs.predictedDisplayTime, fs.predictedDisplayPeriod);
            const bool wasStereo = shown.stereo;
            const bool racing = scene.haveImage && wasStereo && !pendingScene.handle &&
                                state == XR_SESSION_STATE_FOCUSED;
            // At 72 Hz a busy scene can spend much of the 13.9 ms budget
            // inside xrEndFrame. Use the spare image at every refresh rate.
            const bool overlap = racing && period > 0ns && scene.canOverlap();
            // Budget from xrWaitFrame, so slow input/pose queries eat into
            // the grace period instead of pushing the submission further out.
            const auto deadline = overlap ? wake + std::min(period / 5, nanoseconds(1750us))
                                          : racing ? Clock::now() + 850us : Clock::time_point{};
            // A late image released after the last xrEndFrame must be shown
            // exactly once before we release any newer image on this chain.
            const auto pickup = Clock::now();
            const bool recovered = queued;
            const bool fresh = recovered || updateImage(deadline);
            const auto pickupMs = duration<double, std::milli>(Clock::now() - pickup).count();
            queued = false;
            if (!scene.haveImage) {
                XR(xrEndFrame(session, &end));
                offerImage();
                return;
            }
            bool early = false;
            if (overlap && shown.stereo) {
                // Overlap the next draw with the HUD and xrEndFrame. Only
                // release the next image in a later submission.
                if (fresh) {
                    offerImage(true);
                    early = scene.writing() != 0;
                } else recover = scene.writing() != 0;
            }
            const auto [width, height] = activeSize;
            if (shown.stereo) {
                world.space = sceneSpace();
                world.views = eyes;
                world.viewCount = 2;
                for (int i = 0; i < 2; ++i) {
                    eyes[i].pose = shown.pose[i];
                    eyes[i].fov = shown.fov[i];
                    eyes[i].subImage = {scene.front.handle, {{0, 0}, {width, height}}, uint32_t(i)};
                }
                layers[0] = reinterpret_cast<XrCompositionLayerBaseHeader*>(&world);
            } else {
                screen.space = sceneSpace();
                screen.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
                screen.subImage = {scene.front.handle, {{0, 0}, {width, height}}, 0};
                screen.pose = identity;
                screen.pose.position = {origin.x, origin.y, origin.z - 2.f};
                screen.size = {2.56f, 1.92f};
                layers[0] = reinterpret_cast<XrCompositionLayerBaseHeader*>(&screen);
            }
            end.layerCount = 1;
            end.layers = layers;
            if (frames && state == XR_SESSION_STATE_FOCUSED) {
                if (wasStereo != shown.stereo) {
                    resetPace();
                    counterValue.reset();
                }
                if (settings.showFps && !counterValue) updateCounter(-1);
                if (shouldTrace(fs.predictedDisplayTime, fresh))
                    trace.record(fs.predictedDisplayTime, frames, settings.actual, fresh, recovered,
                                 early, shown, shownTiming, pickupMs, scene.front.released, scene.writing());
                if (auto sample = rate.tick(fs.predictedDisplayTime, shown.stereo, fresh)) {
                    const unsigned timeouts = exchange.frames.timeoutCount();
                    LOG("Pace %s %.2f FPS new=%u repeat=%u seconds=%.3f timeouts=%u eye=%dx%d Hz=%.1f",
                        shown.stereo ? "stereo" : "menu", sample->fps(), sample->fresh, sample->repeats,
                        sample->seconds, timeouts - lastTimeouts, width, height, settings.actual);
                    if (shown.stereo) trace.report();
                    lastTimeouts = timeouts;
                    if (settings.showFps) updateCounter(int(std::lround(sample->fps())));
                }
            }
            if (frames && state == XR_SESSION_STATE_FOCUSED && settings.showFps) {
                hud.space = view;
                hud.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
                hud.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
                constexpr int w = counterWidth;
                hud.subImage = {counter.handle, {{0, 0}, {w, counterHeight}}, 0};
                hud.pose = identity;
                hud.size = {.065f * w / counterHeight, .065f};
                hud.pose.position = {-.747f + hud.size.width * .5f, .50f, -1.5f};
                layers[1] = reinterpret_cast<XrCompositionLayerBaseHeader*>(&hud);
                end.layerCount = 2;
            }
        } else {
            resetPace();
        }
        XR(xrEndFrame(session, &end));
        if (!fs.shouldRender) return;
        // After submitting a repeat, collect a slightly late frame while
        // there is still time before the next refresh. This frees the GL
        // thread without waiting another whole display period. The late
        // frame owns the next submission, so aim the new draw one slot later.
        if (recover && updateImage(wake + period / 2)) {
            queued = true;
            if (!shown.stereo) counterValue.reset();
            locate(fs.predictedDisplayTime + 2 * fs.predictedDisplayPeriod);
        }
        offerImage(queued);
    }
};

} // namespace

void run(android_app* app) {
#ifdef FO2_RACE_TEST
    if (!app->activity->externalDataPath) throw std::runtime_error("App storage unavailable");
    const auto path = std::string(app->activity->externalDataPath) + "/race-test.request";
    if (std::ifstream in{path}) {
        race::request = race::Request::read(in);
        if (unlink(path.c_str()) || !race::request)
            throw std::runtime_error("Invalid or unconsumed race-test.request");
        LOG("RaceTest REQUEST id=%s track=%u seconds=%u", race::request->id.c_str(),
            race::request->track, race::request->seconds);
    }
#endif
    Runtime runtime;
    runtime.init(app);
    startGame(app);
    while (!app->destroyRequested) {
        android_poll_source* source{};
        int timeout = runtime.running ? 0 : 20;
        while (ALooper_pollOnce(timeout, nullptr, nullptr, reinterpret_cast<void**>(&source)) >= 0) {
            if (source) source->process(app, source);
            if (app->destroyRequested) return;
            timeout = 0;
        }
        if (!runtime.events()) break;
        setGuestPaused(!app->window || app->activityState != APP_CMD_RESUME ||
                       runtime.state == XR_SESSION_STATE_VISIBLE || !runtime.running);
        if (runtime.running) runtime.frame();
#ifdef FO2_RACE_TEST
        if (race::request) {
            // Do not mix headset sleep, menus or a failed guest run into
            // a successful measurement. Save only after the last xrEndFrame.
            const bool interrupted = runtime.captureRace.first &&
                (runtime.state != XR_SESSION_STATE_FOCUSED || !runtime.shown.stereo ||
                 !app->window || app->activityState != APP_CMD_RESUME);
            if (runtime.step == race::Capture::Abort || interrupted || !status().empty()) {
                LOG("RaceTest ABORT id=%s", race::request->id.c_str());
                break;
            }
            if (runtime.step == race::Capture::Complete) {
                LOG("RaceTest %s id=%s", runtime.trace.save() ? "DONE" : "ABORT", race::request->id.c_str());
                break;
            }
        }
#endif
    }
}
} // namespace quest
