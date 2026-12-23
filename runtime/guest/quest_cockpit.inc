// FlatOut 2 guest addresses and offsets. See Saikava/flatout2-vr's game.h
// and render.cpp (Ivan Filatov, MIT) and THIRD_PARTY_NOTICES.md.
struct QuestCockpit {
    using Point = quest::cockpit::Point;
    using Matrix = quest::Matrix;
    using Arms = quest::cockpit::Arms;
    static constexpr uint32_t localCount = 0x006B21D8, localPlayer = 0x006B21F8, playerCar = 0x33C;
    static constexpr uint32_t carMatrix = 0x1B0, seatLocation = 0x1C78;
    // 433D09 and 433EA9 convert CollisionBottom/Top to local centre and half extents.
    static constexpr uint32_t bottomBox = 0xE8, topBox = 0x100;
    static constexpr uint32_t ragdoll = 0x2A90, ejected = ragdoll + 0x20;
    static constexpr uint32_t ragdollDefinition = ragdoll + 0x14;
    static constexpr uint32_t firstSegmentBone = 0x2140, firstSegmentCentre = 0x2C + 0x30;
    static constexpr uint32_t driverNode = ragdoll + 0x30, wheelNode = 0x32F0;
    static constexpr uint32_t bodyNode = 0x1980, nodeMatrix = 0x80, nodeOrigin = nodeMatrix + 0x30;
    static constexpr uint32_t pose = ragdoll + 0x50;
    static constexpr uint32_t headPose = pose + quest::cockpit::headBone * sizeof(Matrix);
    static constexpr uint32_t flags = 0x10, hidden = 2;

    template<class T> static T load(uint32_t address) {
        T value;
        std::memcpy(&value, ptr(address, sizeof value), sizeof value);
        return value;
    }

    bool selected{}, inCockpit{};
    quest::dashboard::View dash{};
    bool drawingHud{}, hudParticles{};
    uint32_t car{}, segments{};
    Point headCentre{};
    quest::cockpit::Seat seat;
    XrVector3f eye{};
    Arms nextArms{};
    float weight{};

    // 4C9E5C has just queried the active race camera. Its virtual method
    // 4CDE20 returns LodLevel (+24), the same mode used by SetCarView.
    void selectView(uint32_t count, uint32_t active) {
        selected = count == 1 && active && read32(active) == 0x00673FF8 &&
                   read32(active + 0x24) == 0;
    }

    void reset() {
        inCockpit = false;
        dash = {};
        car = segments = 0;
        seat = {};
        weight = 0;
    }

    void track(uint32_t current) {
        const uint32_t currentSegments = read32(current + ragdoll);
        if (car == current && segments == currentSegments) return;
        reset();
        car = current;
        segments = currentSegments;
    }

    const XrVector3f* position(uint32_t camera, bool inside) {
        // The renderer receives the camera at +20 in the view that
        // follows player +14. Don't move replays or the ejection camera.
        inCockpit = false;
        dash.rotation = {};
        hudParticles = false;
        if (!inside || !camera) return nullptr;
        const uint32_t player = read32(localCount) == 1 ? read32(localPlayer) : 0;
        if (!player || read32(camera - 0xC) != player) return nullptr;
        const uint32_t current = read32(player + playerCar);
        if (!current || read32(current + ejected)) {
            reset();
            return nullptr;
        }
        track(current);
        inCockpit = true;
        eye = seat.eye(load<Matrix>(car + carMatrix), load<Point>(car + seatLocation));
        return &eye;
    }

    // Remember the view before headset rotation. The player HUD follows
    // the scene, after the game camera and the driver's pose are restored.
    void setDashboardView(const Matrix& camera) {
        if (inCockpit)
            dash.rotation = quest::dashboard::carToSeat(load<Matrix>(car + carMatrix), camera);
    }

    void fitDashboard(const Matrix& basis, Point origin) {
        const auto body = read32(car + bodyNode);
        const auto model = body ? read32(body + 0xF0) : 0;
        if (!model) return;
        const auto begin = read32(model + 0x30), end = read32(model + 0x34);
        if (!begin || end <= begin || end - begin > 64*4 || (end - begin) % 4) return;
        std::vector<quest::dashboard::Batch> batches;
        for (auto p = begin; p < end; p += 4) {
            const auto b = read32(p);
            if (!b) continue;
            const auto type = read32(b + 0x14), vb = read32(b + 0x24), ib = read32(b + 0x28);
            if (!vb || !ib || (type != 4 && type != 5)) continue;
            batches.push_back({read32(vb + 0x24), read32(ib + 0x1C), read32(b + 0x10),
                               load<uint16_t>(b + 0x1E), load<uint16_t>(b + 0x20),
                               load<uint16_t>(b + 0x18), load<uint16_t>(b + 0x22),
                               load<uint16_t>(b + 0x1C), type == 5});
        }
        if (batches.empty()) return;
        quest::dashboard::Probe probe(dash.band, basis, load<Matrix>(body + nodeMatrix), origin);
        quest::dashboard::fit(probe, batches.data(), batches.size());
        dash.band.radius = probe.radius;
    }

    bool dashboardReady(uint32_t player, bool arena) {
        if (!inCockpit || !dash.rotation[15] || !seat.calibrated || !player || player != read32(localPlayer) ||
            read32(player + playerCar) != car || read32(car + ejected)) return false;
        if (dash.band.radius && dash.band.arena == arena) return true;
        const auto wheel = read32(car + wheelNode);
        if (!wheel) return false;
        const auto basis = load<Matrix>(car + carMatrix);
        const Point origin{eye.x, eye.y, eye.z};
        dash.band = quest::dashboard::fromWheel(basis, origin, load<Point>(wheel + nodeOrigin), arena);
        if (!dash.band.radius) return false;
        fitDashboard(basis, origin);
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "FO2VR", "Cockpit HUD %s radius %.3f m, wheel %.3f %.3f rad",
                        arena ? "derby" : "race", dash.band.radius, dash.band.azimuth, dash.band.elevation);
        return true;
    }

    void setClipVolumes(uint32_t camera, quest::SceneView& view) const {
        if (!inCockpit) {
            view.viewToBody = view.viewToCabin = {};
            return;
        }
        using quest::cockpit::Bounds;
        static_assert(sizeof(Bounds) == topBox - bottomBox);
        const auto basis = load<Matrix>(car + carMatrix), tracked = load<Matrix>(camera + 0x80);
        const auto bottom = load<Bounds>(car + bottomBox), top = load<Bounds>(car + topBox);
        view.viewToBody = quest::cockpit::clipTransform(basis, tracked, bottom, top, quest::CarClip::Body);
        view.viewToCabin = quest::cockpit::clipTransform(basis, tracked, bottom, top, quest::CarClip::Cabin);
    }

    // PoseDriver passes (animation, driver, normalized steering, matrices)
    // with EDX=0. Sample the next frame first, so the original call leaves
    // the skeleton and the animation's internal state exactly as usual.
    void sampleArms(uint32_t rag, uint32_t args) {
        const uint32_t player = read32(localCount) == 1 ? read32(localPlayer) : 0;
        if (!player || rag <= ragdoll || read32(player + playerCar) != rag - ragdoll) return;
        track(rag - ragdoll);
        weight = 0;
        if (!segments || (!inCockpit && seat.calibrated)) return;
        const uint32_t anim = read32(args), node = read32(args + 4), out = read32(args + 12);
        if (!anim || !node || out != car + pose || read32(anim) != quest::cockpit::boneCount ||
            read32(anim + 4) != 0 || read32(car + ejected)) return;
        const auto samplePose = [&](float t) {
            uint32_t time;
            std::memcpy(&time, &t, sizeof time);
            callGuest(0x0057ADA0, {anim, node, time, out});
        };
        // The animated head leans several centimetres at full lock. Use
        // the straight-ahead pose even when switching cameras mid-turn.
        if (!seat.calibrated) {
            // 57BC70 initializes each physics segment from the definition's
            // bind matrices. After ejection the live segment can still be in
            // world space. Both eye and collar need the model-space centre.
            const auto model = read32(car + ragdollDefinition);
            if (!model || read32(model + firstSegmentBone) != quest::cockpit::headBone) return;
            headCentre = load<Point>(model + firstSegmentCentre);
            samplePose(.5f);
            seat.calibrate(load<Matrix>(car + carMatrix), load<Point>(car + seatLocation),
                           load<Matrix>(car + headPose), headCentre);
            if (seat.calibrated)
                NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "FO2VR", "Cockpit eye from seat %.3f %.3f %.3f",
                                seat.offset[0], seat.offset[1], seat.offset[2]);
        }
        if (!inCockpit) return;
        const auto sample = quest::cockpit::adjacent(load<float>(args + 8), read32(anim + 8),
                                                      read32(anim + 0x14), read32(anim + 0x18));
        if (!sample.weight) return;
        samplePose(sample.time);
        nextArms = load<Arms>(car + headPose + sizeof(Matrix));
        weight = sample.weight;
    }

    // SetCarView caches its mode, so it may do nothing on the next frame.
    // Restore only the bits we change. BatchDraw can clear other flags.
    static constexpr uint32_t windowList = 0x45BC, batchFlags = 8, windowHidden = 0x10000;
    static constexpr uint32_t windowSlots = 0x45C8, slotSize = 0x14, broken = 0xC;
    struct Window { uint32_t batch; bool wasHidden; };
    std::vector<Window> windows;
    bool windowPass{}, drawingGlass{};
    uint32_t driverFlags{}, wheelFlags{}, wheelBatch{}, bones{};
    struct UpperBody { Matrix head; Arms arms; } saved{};
    static_assert(sizeof(UpperBody) == (quest::cockpit::boneCount - quest::cockpit::headBone) * sizeof(Matrix));

    static uint32_t reveal(uint32_t node) {
        if (!node) return 0;
        const auto before = read32(node + flags);
        if (!(before & hidden)) return 0;
        write32(node + flags, before & ~hidden);
        return node + flags;
    }

    // The wheel's first LOD has one interior batch. Match that instance,
    // since the rest of the cabin uses the same material and buffers.
    static uint32_t steeringBatch(uint32_t wheel) {
        const auto model = wheel ? read32(wheel + 0xF0) : 0;
        if (!model) return 0;
        const auto first = read32(model + 0x30);
        return first && read32(model + 0x34) == first + 4 ? read32(first) : 0;
    }

    void revealWindows() {
        const auto first = read32(car + windowList), end = read32(car + windowList + 4);
        if (!first || end <= first || (end - first) % 4) return;
        windows.reserve((end - first) / 4);
        for (auto p = first; p < end; p += 4) {
            const auto batch = read32(p);
            if (!batch) continue;
            const auto bits = read32(batch + batchFlags);
            windows.push_back({batch, (bits & windowHidden) != 0});
            if (bits & windowHidden) write32(batch + batchFlags, bits & ~windowHidden);
        }
    }

    // Match by batch first. Several meshes can share a window material,
    // and a rival can use exactly the same car model. The four damage
    // slots are front, rear, left and right. Other panes stay intact.
    quest::CockpitGlass glassOf(uint32_t batch) const {
        using Glass = quest::CockpitGlass;
        if (!windowPass) return Glass::Off;
        for (const auto& w : windows) {
            if (w.batch != batch) continue;
            const auto material = read32(batch);
            for (unsigned i = 0; i < 4; ++i) {
                const auto slot = car + windowSlots + i * slotSize;
                if (material && read32(slot) == material && load<uint8_t>(slot + broken))
                    return Glass::Broken;
            }
            return Glass::Whole;
        }
        return Glass::Off;
    }

    void show(uint32_t current, bool showGlass) {
        if (!inCockpit || current != car || driverFlags || wheelFlags || bones || !windows.empty() ||
            read32(car + ejected)) return;
        if (showGlass) revealWindows();
        const auto wheel = read32(car + wheelNode);
        wheelFlags = reveal(wheel);
        wheelBatch = steeringBatch(wheel);
        const uint32_t driver = read32(car + driverNode);
        if (!driver || !segments || !seat.calibrated || read32(driver + 0x118) != car + pose) return;
        driverFlags = reveal(driver);
        bones = car + headPose;
        saved = load<UpperBody>(bones);
        auto draw = saved;
        quest::cockpit::hideHead(draw.head, headCentre);
        if (weight > 0)
            for (unsigned i = 0; i < draw.arms.size(); ++i)
                quest::cockpit::blend(draw.arms[i], nextArms[i], weight);
        std::memcpy(ptr(bones, sizeof draw), &draw, sizeof draw);
    }

    void restore() {
        for (const auto& w : windows) {
            if (w.wasHidden) write32(w.batch + batchFlags, read32(w.batch + batchFlags) | windowHidden);
        }
        windows.clear();
        windowPass = drawingGlass = false;
        if (bones) std::memcpy(ptr(bones, sizeof saved), &saved, sizeof saved);
        if (driverFlags) write32(driverFlags, read32(driverFlags) | hidden);
        if (wheelFlags) write32(wheelFlags, read32(wheelFlags) | hidden);
        driverFlags = wheelFlags = wheelBatch = bones = 0;
    }
};

thread_local QuestCockpit cockpit;
