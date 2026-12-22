// Collect the scene graph after 565EA0 has published the physics results.
// Only the game thread edits render inputs, between 4C9F7E and 4CBCF0.
struct QuestMotion {
    using C = QuestCockpit;
    using Matrix = quest::Matrix;
    using Delta = quest::motion::Delta;
    using Frame = quest::motion::Frame;
    using History = quest::motion::History;

    quest::motion::Clock clock;
    History chase;
    uint32_t activeView{}, race{}, ticks{};
    static constexpr uint32_t mesh = 0x67AE30, group = 0x67AF94, prop = 0x67D550;
    static constexpr uint32_t raceSlot = 0x696DC8, dirty = 0x8DD448, chassisNode = 0x338;
    static constexpr uint32_t maxNodes = 8192;
    struct Object {
        uint32_t node, type, binding;

        bool live() const {
            if (!memory->writable(node, type == prop ? 0x20 : 0xCC) || read32(node) != type)
                return false;
            if (type == prop) return binding && read32(node + 0x14) == binding;
            return read32(node + 8) == binding && !read32(node + 0xC0);
        }
    };
    std::vector<Object> objects;
    struct Track {
        History pose;
        bool seen{};
    };
    std::unordered_map<uint32_t, Track> tracks;

    void reset() {
        clock = {};
        chase = {};
        tracks.clear();
        objects.clear();
        race = activeView = 0;
    }

    // 58B730 consumes and clears the list. A chassis may appear through
    // dozens of children, a loose wheel through just one. Group by the
    // current parent chain, not by the car that originally owned the part.
    void collect(uint32_t currentRace, uint32_t currentTicks) {
        if (currentRace != race) reset();
        const auto first = read32(dirty), end = read32(dirty + 4);
        if (!currentRace || !first || end < first || end - first > maxNodes * 4 ||
            (end - first) % 4 || !memory->readable(first, end - first)) {
            reset();
            return;
        }
        if (race && currentTicks == ticks) {
            // The same physics tick can cover several images. A partial
            // update (e.g. steering) must not evict the other moving objects.
            if (first == end) return;
            objects.erase(std::remove_if(objects.begin(), objects.end(),
                [](const Object& object) { return !object.live(); }), objects.end());
        } else objects.clear();
        race = currentRace;
        ticks = currentTicks;
        for (auto p = first; p < end; p += 4) {
            auto node = read32(p);
            if (!node || !memory->readable(node, 0x20)) continue;
            auto type = read32(node);
            if (type == prop) {
                objects.push_back({node, type, read32(node + 0x14)});
                continue;
            }
            for (unsigned depth = 0; depth < 16 && (type == mesh || type == group); ++depth) {
                if (!memory->readable(node, 0xCC)) break;
                const auto parent = read32(node + 0xC0);
                if (!parent) {
                    objects.push_back({node, type, read32(node + 8)});
                    break;
                }
                if (!memory->readable(parent, 4)) break;
                node = parent;
                type = read32(node);
            }
        }
        std::sort(objects.begin(), objects.end(), [](Object a, Object b) { return a.node < b.node; });
        objects.erase(std::unique(objects.begin(), objects.end(),
            [](Object a, Object b) { return a.node == b.node; }), objects.end());
        if (objects.size() > maxNodes) reset();
    }

    struct Saved {
        void* address;
        Matrix original;
    };
    std::vector<Saved> saved;
    std::vector<std::pair<uint32_t, uint32_t>> redirected;
    uint32_t scratch{};

    // Track the render slot, not its source matrix. Several meshes may
    // point at one rigid body, and a reused slot can acquire a new binding.
    std::optional<Delta> sample(uint32_t slot, uint32_t owner, const Matrix& pose, Frame frame) {
        auto& entry = tracks[slot];
        entry.seen = true;
        return entry.pose.sample(owner, pose, frame, false);
    }

    void move(void* address, const Delta& delta) {
        auto& item = saved.emplace_back();
        item.address = address;
        std::memcpy(item.original.data(), address, sizeof(Matrix));
        const auto draw = delta.apply(item.original);
        std::memcpy(address, draw.data(), sizeof draw);
    }

    void restore() {
        for (auto [slot, original] : redirected) write32(slot, original);
        redirected.clear();
        for (auto it = saved.rbegin(); it != saved.rend(); ++it)
            std::memcpy(it->address, it->original.data(), sizeof(Matrix));
        saved.clear();
    }

    // 5A5300 reads a pointer to the actual rigid body. Lend the render
    // node a guest copy. The simulation always sees the original bytes.
    void drawProp(Object object, Frame frame) {
        const auto slot = object.node + 0x14;
        const auto body = object.binding;
        if (!memory->readable(body, sizeof(Matrix))) return;
        const auto pose = C::load<Matrix>(body);
        const auto delta = sample(slot, body, pose, frame);
        if (!delta) return;
        if (!scratch) scratch = allocateMotionMatrices(maxNodes);
        const uint32_t address = scratch + redirected.size() * sizeof(Matrix);
        const auto draw = delta->apply(pose);
        std::memcpy(ptr(address, sizeof draw), draw.data(), sizeof draw);
        redirected.emplace_back(slot, body);
        write32(slot, address);
    }

    // Follow 54D0B0. Only +80 is in world space. Validate the complete
    // hierarchy before applying a common rigid transform to its parts.
    bool moveTree(uint32_t root, const Delta& delta) {
        std::array<uint32_t, 256> nodes;
        nodes[0] = root;
        size_t count = 1;
        for (size_t i = 0; i < count; ++i) {
            for (auto p = read32(nodes[i] + 0xC4); p; p = read32(p + 0xC8)) {
                if (count == nodes.size() || !memory->writable(p, 0xCC) ||
                    read32(p + 0xC0) != nodes[i]) return false;
                nodes[count++] = p;
            }
        }
        for (size_t i = 0; i < count; ++i)
            move(ptr(nodes[i] + C::nodeMatrix, sizeof(Matrix)), delta);
        return true;
    }

    // Both 57C620 (physics) and 57C970 (steering) attach the world-space
    // bone palette directly to the mesh. Follow that binding in either
    // mode, even when the driver is no longer following a player car.
    uint32_t palette(uint32_t node) const {
        if (!memory->writable(node, 0x11C) || read32(node + 0x114) != quest::cockpit::boneCount) return 0;
        const auto bones = read32(node + 0x118);
        const auto offset = C::pose - C::ragdoll;
        if (bones < offset || !memory->writable(bones - offset, offset + quest::cockpit::boneCount * sizeof(Matrix)) ||
            read32(bones - (C::pose - C::driverNode)) != node) return 0;
        return bones;
    }

    void begin(quest::CameraEdit& edit, quest::SceneView& view, uint32_t camera) {
        auto& stats = view.sample;
        stats.gamePosition = stats.renderPosition = {edit.seat[12], edit.seat[13], edit.seat[14]};
        if (!race || race != read32(raceSlot) || ticks != stats.physicsTicks ||
            objects.empty() || !stats.displayTime) {
            reset();
            return;
        }
        const auto frame = clock.advance(stats.displayTime, ticks);
        const auto seat = cockpit.inCockpit ? cockpit.car : 0;
        const auto chassis = seat ? read32(seat + chassisNode) : 0;
        const auto driver = seat ? read32(seat + C::driverNode) : 0;
        std::optional<Delta> cameraMotion;
        if (seat) chase = {};
        else cameraMotion = chase.sample(activeView ? activeView : camera, edit.seat, frame);

        for (auto object : objects) {
            const auto node = object.node;
            if (!object.live() || node == driver) continue;
            if (object.type == prop) {
                drawProp(object, frame);
                continue;
            }
            const auto bones = object.type == mesh ? palette(node) : 0;
            const auto address = node + C::nodeMatrix;
            const auto pose = C::load<Matrix>(address);
            const auto owner = object.binding ? object.binding : node;
            const auto delta = sample(address, owner, pose, frame);
            if (delta && !moveTree(node, *delta)) continue;
            if (node == chassis) cameraMotion = delta;
            if (!bones) continue;
            for (unsigned i = 0; i < quest::cockpit::boneCount; ++i) {
                const auto bone = bones + i * sizeof(Matrix);
                if (auto d = sample(bone, owner, C::load<Matrix>(bone), frame))
                    move(ptr(bone, sizeof(Matrix)), *d);
            }
        }
        // A sleeping, detached or reallocated object gets a fresh first
        // sample when it reappears. Never dereference last frame's nodes.
        for (auto it = tracks.begin(); it != tracks.end();) {
            if (!it->second.seen) it = tracks.erase(it);
            else { it->second.seen = false; ++it; }
        }
        if (!cameraMotion) return;
        // Keep the cockpit animation, including the pending steering pose,
        // exactly rigid relative to the seat and the steering wheel.
        if (driver && palette(driver) == seat + C::pose) {
            move(ptr(driver + C::nodeMatrix, sizeof(Matrix)), *cameraMotion);
            for (unsigned i = 0; i < quest::cockpit::boneCount; ++i)
                move(ptr(seat + C::pose + i*sizeof(Matrix), sizeof(Matrix)), *cameraMotion);
            if (cockpit.weight > 0)
                for (auto& arm : cockpit.nextArms) move(arm.data(), *cameraMotion);
        }
        edit.seat = cameraMotion->apply(edit.seat);
        edit.track(view);
        stats.renderPosition = {edit.seat[12], edit.seat[13], edit.seat[14]};
        stats.motionLagMs = 10.f * frame.span * frame.back;
    }
};
thread_local QuestMotion motion;
