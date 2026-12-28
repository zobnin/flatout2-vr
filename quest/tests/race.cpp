#include "frame_trace.h"
#include "alpha_test.h"
#include <cassert>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace {
using namespace quest;
using namespace quest::race;

unsigned char ram[0x900000];
void* ptr(uint32_t addr, size_t bytes) {
    assert(addr && addr + bytes <= sizeof ram);
    return ram + addr;
}
struct QuestCockpit {
    static constexpr uint32_t localCount = 0x6B21D8, localPlayer = 0x6B21F8;
    static constexpr uint32_t playerCar = 0x33C, carMatrix = 0x1B0;
    template<typename T> static T load(uint32_t addr) {
        T v;
        std::memcpy(&v, ptr(addr, sizeof v), sizeof v);
        return v;
    }
};
uint32_t read32(uint32_t addr) { return QuestCockpit::load<uint32_t>(addr); }
void write32(uint32_t addr, uint32_t v) { std::memcpy(ptr(addr, 4), &v, 4); }
using GuestStop = std::runtime_error;
constexpr uint32_t flow = 0x1000, base = 0x4000, rival = 0x5000, car = 0x6000;
uint32_t g_eax = base, g_ebx = flow, g_ecx{}, g_edx = 17, g_esp = 0x20000;
bool released{};
unsigned posted{};

uint32_t callGuest(uint32_t address, std::vector<uint32_t> args, unsigned cleanup = 0) {
    switch (address) {
    case 0x6035CE:
        assert(args == std::vector<uint32_t>{0xF50} && cleanup == 4);
        return rival;
    case 0x4088C0:
        assert(g_ecx == rival && g_eax == 1 && args == std::vector<uint32_t>({1, 1}));
        write32(rival, 0x668AF8);
        write32(rival + 0x36C, 4);
        return rival;
    case 0x46A4C0:
        assert(g_ecx == base && args == std::vector<uint32_t>{1});
        released = true;
        return 0;
    case 0x457F00:
        assert(g_eax == 0x7000 && g_edx == g_esp && args == std::vector<uint32_t>{0});
        assert(read32(g_edx) == 0x7DA + posted && read32(g_edx + 8) == (posted ? 0u : 3000u));
        assert(read32(g_edx + 12) == 0xFFFF);
        ++posted;
        return 0;
    default: std::abort();
    }
}
#include "../../runtime/guest/quest_race_test.inc"

void testPlayer() {
    write32(0x8E8410, flow);
    write32(0x8E8414, 0x7000);
    write32(flow + 0x458, 2);
    write32(flow + 0x464, 3);
    write32(flow + 0x470, 2);
    write32(flow + 0x48C, 12);
    write32(flow + 0x480, 1);
    write32(base, 0x66D3F8);
    write32(base + 0x368, 1);
    write32(base + 0x36C, 1);
    try {
        raceTest.createPlayer();
        assert(false);
    } catch (const GuestStop&) {}
    assert(!released);
    write32(flow + 0x480, 28);
    raceTest.createPlayer();
    assert(released && g_eax == rival && read32(rival + 0x36C) == 1 && read32(rival) == 0x668AF8);
    write32(QuestCockpit::localCount, 1);
    write32(QuestCockpit::localPlayer, rival);
    write32(flow + 0x91C, 6);
    for (int i = 0; i < 29; ++i) raceTest.onGrid();
    assert(!posted);
    for (int i = 0; i < 60; ++i) raceTest.onGrid();
    assert(posted == 2 && g_eax == rival && g_edx == 17 && g_esp == 0x20000);
    write32(flow + 0x91C, 8);
    write32(flow + 0x9C0, 32);
    write32(rival + 0x33C, car);
    write32(car + 0x1E0, 0x3F800000);
    SceneSample sample;
    raceTest.sample(sample, true);
    assert(sample.drivers == 8 && sample.racePhase == 8 && sample.car.x == 1 && sample.cockpit);
}

void testCapture() {
    Capture c;
    assert(c.sample(1, true, 7, 10) == Capture::Wait);
    assert(c.sample(2, false, 8, 10) == Capture::Wait);
    assert(c.sample(3, true, 8, 10) == Capture::Begin);
    assert(c.sample(10000000003, false, 8, 10) == Capture::Record);
    assert(c.sample(10010000003, true, 8, 10) == Capture::Complete);
    assert(c.sample(1, true, 8, 10) == Capture::Abort);
    assert(c.sample(10020000003, true, 9, 10) == Capture::Abort);

    char dir[] = "work/test-race-XXXXXX";
    assert(mkdtemp(dir));
    FrameTrace trace;
    trace.init(dir);
    Camera camera;
    raceTest.sample(camera.scene, true);
    camera.work = {1234, 3, .5, .1, 1, 2};
    FrameHandoff::Timing timing{0, 3, 0, FrameHandoff::Clock::now()};
    for (int i = 0; i < 2; ++i)
        trace.record(10000000 * (i+1), 1, 100, !i, false, false, camera, timing, 0, 1, 2);
    assert(trace.save() && !trace.save());
    auto path = std::filesystem::path(dir) / "vr-frames.csv";
    std::ifstream in(path);
    std::string header, fresh, repeat;
    assert(std::getline(in, header) && std::getline(in, fresh) && std::getline(in, repeat));
    for (const auto& row : {fresh, repeat}) {
        assert(std::count(row.begin(), row.end(), ',') == std::count(header.begin(), header.end(), ','));
        assert(row.find(",0123456789abcdef,28,8,1,1.0000,") != std::string::npos);
    }
    assert(fresh.find(",1234,3,0.500,") != std::string::npos);
    assert(repeat.find(",1234,") == std::string::npos);
    std::filesystem::remove(path);
    std::filesystem::remove(dir);
}
} // namespace

int main() {
    assert(!request && quest::useAlphaRange());
    for (const char* bad : {"bad 28 10", "0123456789abcdef 7 105", "0123456789abcdef 1 176",
                            "0123456789abcdef 28 0", "0123456789abcdef 28 60 extra"}) {
        std::istringstream in(bad);
        assert(!Request::read(in));
    }
    std::istringstream in("0123456789abcdef 28 105\n");
    request = Request::read(in);
    assert(request && !quest::useAlphaRange() && request->menu().find("race.Level = 28\n") != std::string::npos);
    std::istringstream trial("0123456789abcdef 28 105 alpha-range\n");
    request = Request::read(trial);
    assert(request && quest::useAlphaRange());
    testPlayer();
    testCapture();
}
