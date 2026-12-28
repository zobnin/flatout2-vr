// Only the game thread accesses the player and the event queue. Send the
// measurement state to XR with the same SceneSample as the camera matrices.
struct RaceTest {
    uint32_t player{};
    unsigned gridFrames{};

    void createPlayer() {
        const auto flow = g_ebx, local = g_eax;
        if (player || flow != read32(0x008E8410) || read32(flow + 0x464) != 3 ||
            read32(flow + 0x480) != quest::race::request->track ||
            !local || read32(local) != 0x0066D3F8 || read32(local + 0x36C) != 1)
            throw GuestStop("Unexpected single race or local player");

        // At 45DD02 the base object is not yet published. Construct the full
        // rival subclass as at 45DDC7 (player number in EAX, this in ECX,
        // one-based AI profile and zero-based class on the stack). A regular
        // player has only 0x6E0 bytes and cannot hold the AI's steering state.
        const auto storage = callGuest(0x006035CE, {0xF50}, 4);
        if (!storage) throw GuestStop("Cannot allocate AI player");
        const auto carClass = read32(flow + 0x470);
        g_eax = read32(local + 0x368);
        g_ecx = storage;
        player = callGuest(0x004088C0, {1, carClass ? carClass - 1 : 0});
        if (player != storage || read32(player) != 0x00668AF8 || read32(player + 0x36C) != 4)
            throw GuestStop("AI player constructor failed");
        // Keep AI virtual methods but register as LOCAL for the original
        // camera, selected car, cockpit and HUD. Destroy the unused base.
        write32(player + 0x36C, 1);
        g_ecx = local;
        callGuest(0x0046A4C0, {1});
        g_eax = player;
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "FO2VR", "RaceTest AI track=%u car=%u profile=1",
                        read32(flow + 0x480), read32(flow + 0x48C));
    }

    void onGrid() {
        // The grid itself can be paused, so this must run before fo2InRace().
        const auto flow = read32(0x008E8410);
        if (!player || gridFrames >= 30 || !flow || read32(flow + 0x91C) != 6 ||
            read32(QuestCockpit::localPlayer) != player || ++gridFrames != 30) return;
        // Queue the same countdown and race-start events as the grid's
        // Start action (45BCF3). The game dispatches them on its next tick.
        const auto ax = g_eax, dx = g_edx;
        for (uint32_t id : {0x7DAu, 0x7DBu}) {
            uint32_t event[9] = {id, 0, id == 0x7DA ? 3000u : 0u, 0xFFFF};
            g_esp -= sizeof event;
            std::memcpy(ptr(g_esp, sizeof event), event, sizeof event);
            g_edx = g_esp;
            g_eax = read32(0x008E8414);
            callGuest(0x00457F00, {0});
            g_esp += sizeof event;
        }
        g_eax = ax;
        g_edx = dx;
    }

    void sample(quest::SceneSample& scene, bool inside) {
        const auto flow = read32(0x008E8410);
        if (!player || !flow || read32(flow + 0x458) != 2 ||
            read32(QuestCockpit::localCount) != 1 || read32(QuestCockpit::localPlayer) != player ||
            read32(player) != 0x00668AF8) return;
        const auto car = read32(player + QuestCockpit::playerCar);
        if (!car) return;
        scene.racePhase = read32(flow + 0x91C);
        scene.drivers = (read32(flow + 0x9C0) - read32(flow + 0x9BC)) / 4;
        scene.car = QuestCockpit::load<XrVector3f>(car + QuestCockpit::carMatrix + 0x30);
        scene.cockpit = inside;
    }
};
RaceTest raceTest;
