#include "cockpit.h"
#include "dashboard_fit.h"
#include "visibility.h"
#include <cassert>
#include <iostream>
#include <vector>

static unsigned fits{};
void quest::dashboard::fit(Probe& probe, const Batch* batches, size_t count) {
    assert(count == 1 && batches->vb == 1 && batches->ib == 2);
    // The wheel is in front of a flat dashboard 62 cm from the eye.
    const Point vertices[] = {{}, {-.8f,-1,.62f}, {1,-1,.62f}, {0,1,.62f}};
    const uint16_t indices[] = {9, 1,2,3};
    const auto* bytes = reinterpret_cast<const uint8_t*>(vertices);
    probe.mesh(*batches, bytes, sizeof vertices - 1, indices, 4);
    probe.mesh(*batches, bytes, sizeof vertices, indices, 3);
    assert(probe.radius == .732f);
    probe.mesh(*batches, bytes, sizeof vertices, indices, 4);
    ++fits;
}

namespace {
// A small guest address space lets the test run the same adapter as the
// Quest build, including the flags and palette touched during a draw.
unsigned char ram[0x700000];
void* ptr(uint32_t address, size_t size) {
    assert(address && address + size <= sizeof ram);
    return ram + address;
}
template<class T> void store(uint32_t address, const T& value) {
    std::memcpy(ptr(address, sizeof value), &value, sizeof value);
}
void write32(uint32_t address, uint32_t value) { store(address, value); }
uint32_t read32(uint32_t address) {
    uint32_t value;
    std::memcpy(&value, ptr(address, sizeof value), sizeof value);
    return value;
}
void callGuest(uint32_t fn, const std::vector<uint32_t>& args);
#define NFS_RUNTIME_LOG(...) ((void)0)
#include "../../runtime/guest/quest_cockpit.inc"
#undef NFS_RUNTIME_LOG

using C = QuestCockpit;
constexpr uint32_t player = 0x1000, car = 0x2000, driver = 0x8000, wheel = 0x9000;
constexpr uint32_t head = 0xa000, camera = 0xb000, active = 0xc000, args = 0xd000, anim = 0xe000;
constexpr uint32_t skeleton = 0x11000;
constexpr C::Point headCentre{0,.65f,0};
constexpr quest::Matrix identity{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
void closeTo(float a, float b) { assert(std::abs(a - b) < .0001f); }
unsigned samples{};
unsigned calibrations{};
void callGuest(uint32_t fn, const std::vector<uint32_t>& params) {
    assert(fn == 0x57ADA0 && params.size() == 4 && params[0] == anim &&
           params[1] == driver && params[3] == car + C::pose);
    float t;
    std::memcpy(&t, &params[2], sizeof t);
    if (t == .5f) {
        ++calibrations;
        return;
    }
    closeTo(t, .375f);
    C::Arms arms;
    arms.fill({0,1,0,0, -1,0,0,0, 0,0,1,0, 2,4,6,1});
    store(car + C::headPose + sizeof(quest::Matrix), arms);
    ++samples;
}

void testView() {
    write32(C::localPlayer, player);
    write32(camera - 0xc, player);
    write32(player + C::playerCar, car);
    write32(car + C::driverNode, driver);
    write32(car + C::wheelNode, wheel);
    write32(driver + 0x118, car + C::pose);
    write32(car + C::ragdoll, head);
    write32(car + C::ragdollDefinition, skeleton);
    write32(skeleton + C::firstSegmentBone, quest::cockpit::headBone);
    store(skeleton + C::firstSegmentCentre, headCentre);
    write32(active, 0x673ff8);
    cockpit.selectView(2, active);
    assert(!cockpit.selected);
    write32(active + 0x24, 1);
    cockpit.selectView(1, active);
    assert(!cockpit.selected && !cockpit.position(camera, false));
    write32(active + 0x24, 0);
    cockpit.selectView(1, active);
    assert(cockpit.selected);
    assert(!cockpit.position(camera, true)); // stale player slot after leaving a race
    write32(C::localCount, 1);
    write32(camera - 0xc, player + 4);
    assert(!cockpit.position(camera, true));
    write32(camera - 0xc, player);

    // Car facing +X. Seat is 40 cm left and 20 cm forward.
    const quest::Matrix basis{0,0,-1,0, 0,1,0,0, 1,0,0,0, 10,2,5,1};
    store(car + C::carMatrix, basis);
    store(car + C::seatLocation, C::Point{-.4f,0,.2f});
    store(head + 0x30, headCentre);
    auto eye = cockpit.position(camera, true);
    assert(eye && !cockpit.seat.calibrated);
    closeTo(eye->x, 10.19f);
    closeTo(eye->y, 2.6f);
    auto pose = basis;
    pose[12] += .1f;
    pose[14] += .4f;
    store(car + C::headPose, pose);
    write32(anim, 11);
    write32(anim + 8, 401);
    write32(anim + 0x14, 100);
    write32(anim + 0x18, 5);
    write32(args, anim);
    write32(args + 4, driver);
    store(args + 8, 1.f);
    write32(args + 12, car + C::pose);
    cockpit.sampleArms(car + C::ragdoll, args);
    eye = cockpit.position(camera, true);
    assert(cockpit.seat.calibrated && calibrations == 1);
    closeTo(eye->x, 10.215f);
    closeTo(eye->y, 2.62f);
    closeTo(eye->z, 5.4f);
    pose[13] += .08f;
    store(car + C::headPose, pose);
    assert(!cockpit.position(camera, false));
    cockpit.sampleArms(car + C::ragdoll, args);
    assert(calibrations == 1);
    closeTo(cockpit.position(camera, true)->y, 2.62f);

    quest::CameraEdit edit;
    quest::SceneView view;
    view.rotation = identity;
    view.tanX = 1.5f;
    view.tanY = 1;
    store(camera + 0x80, identity);
    const float frustum[]{-.3f,.3f,-.2f,.2f,.3f,1000};
    store(camera + 0xf0, frustum);
    assert(edit.begin(ptr(camera, 0x108), view, eye));
    closeTo(C::load<float>(camera + 0xb0), eye->x);
    closeTo(C::load<float>(camera + 0x100), quest::nearPlane);
    closeTo(C::load<float>(camera + 0xf4), 1.5f*quest::nearPlane);
    // The car faces +X but the tracked camera faces +Z (toward the left door).
    // The eye is off-centre, so the two doors are at different distances.
    cockpit.setClipVolumes(camera, view);
    assert(view.viewToCabin == quest::Matrix{} && view.viewToBody == quest::Matrix{});
    using quest::CarClip;
    using quest::cockpit::Bounds;
    store(car + C::bottomBox, Bounds{{0,0,0}, {.9f,.3f,2.f}});
    store(car + C::topBox, Bounds{{0,.55f,-.1f}, {.63f,.21f,.7f}});
    cockpit.setClipVolumes(camera, view);
    quest::setRenderScene(view);
    assert(!quest::carClipEnabled(false)); // car, driver and wheel
    const auto inside = [&](C::Point p) {
        const auto q = quest::cockpit::transform(quest::renderScene.clipMatrix(), p);
        return std::abs(q[0]) < 1 && std::abs(q[1]) < 1 && std::abs(q[2]) < 1;
    };
    quest::renderScene.clip = CarClip::Cabin;
    assert(quest::carClipEnabled(false) && !quest::carClipEnabled(true));
    assert(inside({0,0,.39f}) && !inside({0,0,.41f}));
    assert(inside({0,0,-1.19f}) && !inside({0,0,-1.21f}));
    assert(inside({.78f,0,0}) && !inside({.79f,0,0}));
    assert(inside({-1.41f,0,0}) && !inside({-1.42f,0,0}));
    assert(inside({0,-.91f,0}) && !inside({0,-.93f,0}));
    assert(inside({0,.25f,0}) && !inside({0,.27f,0}));

    // Grass is hidden out to the hood and trunk tips. Smoke stays visible there.
    assert(!inside({1.95f,0,0}) && !inside({-2.43f,0,0}));
    quest::renderScene.clip = CarClip::Body;
    assert(quest::carClipEnabled(false) && !quest::carClipEnabled(true));
    assert(inside({1.95f,0,0}) && !inside({1.97f,0,0}));
    assert(inside({-2.43f,0,0}) && !inside({-2.44f,0,0}));
    assert(inside({1.5f,0,.49f}) && !inside({1.5f,0,.51f}));
    assert(inside({1.5f,.25f,0}) && !inside({1.5f,.27f,0}));
    quest::viewportFade = true;
    assert(!quest::carClipEnabled(false));
    quest::viewportFade = false;
    quest::renderScene.sky = true;
    assert(!quest::carClipEnabled(false));
    quest::setRenderScene({});
    assert(quest::renderScene.clip == CarClip::Off && !quest::carClipEnabled(false));
    edit.restore();
    assert(C::load<quest::Matrix>(camera + 0x80) == identity);
    assert(!std::memcmp(ptr(camera + 0xf0, sizeof frustum), frustum, sizeof frustum));

    // The camera was left-facing. The dashboard must rotate with the car.
    cockpit.setDashboardView(edit.seat);
    assert(!cockpit.dashboardReady(player, false)); // no wheel transform yet
    store(wheel + 0xB0, C::Point{eye->x+.45f,eye->y-.20f,eye->z});
    constexpr uint32_t body=0x30000, model=0x31000, list=0x32000, batch=0x33000;
    write32(car + 0x1980, body);
    auto mesh = basis;
    mesh[12] = eye->x;
    mesh[13] = eye->y;
    mesh[14] = eye->z;
    store(body + 0x80, mesh);
    write32(body + 0xF0, model);
    write32(model + 0x30, list);
    write32(model + 0x34, list+4);
    write32(list, batch);
    write32(batch + 0x10, 12);
    write32(batch + 0x14, 4);
    write32(batch + 0x18, 3);
    write32(batch + 0x1c, 3);
    write32(batch + 0x20, 0x10001);
    write32(batch + 0x24, 0x34000);
    write32(batch + 0x28, 0x35000);
    write32(0x34024, 1);
    write32(0x3501C, 2);
    assert(!cockpit.dashboardReady(player+4, false));
    assert(cockpit.dashboardReady(player, false) && fits == 1);
    const auto& band = cockpit.dash.band;
    closeTo(band.azimuth, 0);
    closeTo(band.elevation, std::atan2(-.2f,.45f));
    assert(band.radius >= .60f && band.radius < .64f);
    closeTo(cockpit.dash.rotation[8], -1);
    cockpit.setDashboardView(basis);
    assert(cockpit.dash.rotation == identity);
    assert(cockpit.dashboardReady(player, false) && fits == 1);
    assert(cockpit.dashboardReady(player, true) && band.arena && fits == 2);
    assert(!cockpit.position(camera, false) && !cockpit.dashboardReady(player, true));
    assert(cockpit.position(camera, true) && !cockpit.dashboardReady(player, true));
}

void testDraw() {
    using quest::cockpit::adjacent;
    assert(!adjacent(.2f, 0, 1, 100).weight && !adjacent(.5f, 10, 0, 1).weight);
    assert(!adjacent(0, 16000, 160, 101).weight && !adjacent(1, 16000, 160, 101).weight);
    assert(!adjacent(.9999f, 16000, 160, 101).weight);
    closeTo(adjacent(.5f, 16000, 160, 101).weight, .996875f);
    store(args + 8, .125f);
    cockpit.sampleArms(car + 4 + C::ragdoll, args);
    assert(!samples);
    cockpit.sampleArms(car + C::ragdoll, args);
    assert(samples == 1);
    C::Arms current;
    current.fill(identity); // the game's own sample follows the hook
    store(car + C::headPose + sizeof(quest::Matrix), current);
    const auto saved = C::load<C::UpperBody>(car + C::headPose);
    // A previous ejection left the physics head out on the track.
    store(head + 0x30, C::Point{212,-7,389});
    write32(driver + C::flags, 0x203);
    write32(wheel + C::flags, 0x12);
    cockpit.show(car + 4, true);
    assert(read32(driver + C::flags) == 0x203);
    cockpit.show(car, true);
    assert(read32(driver + C::flags) == 0x201 && read32(wheel + C::flags) == 0x10);
    const auto draw = C::load<C::UpperBody>(car + C::headPose);
    closeTo(draw.head[8], .01f);
    auto collar = headCentre;
    collar[1] -= .12f;
    const auto before = quest::cockpit::transform(saved.head, collar);
    const auto after = quest::cockpit::transform(draw.head, collar);
    for (int i = 0; i < 3; ++i) closeTo(after[i], before[i]);
    for (const auto& arm : draw.arms) {
        closeTo(arm[0], std::sqrt(.5f));
        closeTo(arm[1], std::sqrt(.5f));
        closeTo(arm[12], 1);
        closeTo(arm[14], 3);
    }
    write32(driver + C::flags, 0x211);
    cockpit.restore();
    assert(read32(driver + C::flags) == 0x213 && read32(wheel + C::flags) == 0x12);
    assert(!std::memcmp(ptr(car + C::headPose, sizeof saved), &saved, sizeof saved));
    write32(car + C::wheelNode, 0);
    cockpit.show(car, false);
    assert(read32(driver + C::flags) == 0x211 && !cockpit.wheelFlags);
    cockpit.restore();
    write32(car + C::wheelNode, wheel);
}

void testWindows() {
    using Glass = quest::CockpitGlass;
    constexpr uint32_t list = 0xf000, front = 0x10000, side = 0x10100, quarter = 0x10200;
    constexpr uint32_t fixed = 0x10300, rival = 0x10400;
    store(list, std::array<uint32_t, 4>{front, side, quarter, fixed});
    write32(car + C::windowList, list);
    write32(car + C::windowList + 4, list + 16);
    const auto left = car + C::windowSlots + 2 * C::slotSize;
    write32(car + C::windowSlots, 0x22200);
    write32(left, 0x22300);
    write32(front, 0x22200);
    write32(side, 0x22300);
    write32(quarter, 0x22300);
    write32(fixed, 0x22400);
    write32(rival, 0x22200);
    for (auto batch : {front, side, quarter, rival}) write32(batch + C::batchFlags, 0x14003);
    write32(fixed + C::batchFlags, 0x40);
    store(left + C::broken, uint8_t(1));
    cockpit.show(car + 4, true);
    cockpit.show(car, false);
    assert(cockpit.windows.empty() && read32(front + C::batchFlags) == 0x14003);
    cockpit.restore();
    cockpit.show(car, true);
    assert(read32(front + C::batchFlags) == 0x4003);
    assert(read32(side + C::batchFlags) == 0x4003);
    assert(read32(rival + C::batchFlags) == 0x14003);
    assert(cockpit.glassOf(front) == Glass::Off); // only in PIPE_WINDOWS
    cockpit.windowPass = true;
    assert(cockpit.glassOf(front) == Glass::Whole && cockpit.glassOf(rival) == Glass::Off);
    assert(cockpit.glassOf(side) == Glass::Broken && cockpit.glassOf(quarter) == Glass::Broken);
    assert(cockpit.glassOf(fixed) == Glass::Whole);
    write32(front + C::batchFlags, 3); // the game's vertex update cleared 0x4000
    cockpit.restore();
    assert(cockpit.glassOf(front) == Glass::Off && cockpit.windows.empty());
    assert(read32(front + C::batchFlags) == 0x10003 && read32(fixed + C::batchFlags) == 0x40);
    assert(read32(quarter + C::batchFlags) == 0x14003);
    store(left + C::broken, uint8_t(0)); // repair, same car and camera mode
    store(car + C::windowSlots + C::broken, uint8_t(1));
    cockpit.show(car, true);
    cockpit.windowPass = true;
    assert(cockpit.glassOf(front) == Glass::Broken && cockpit.glassOf(side) == Glass::Whole);
    cockpit.restore();
    write32(car + C::ejected, 1);
    assert(!cockpit.position(camera, true));
    assert(!cockpit.dash.band.radius && !cockpit.dashboardReady(player, false));
    quest::SceneView view;
    view.viewToCabin = view.viewToBody = identity;
    cockpit.setClipVolumes(camera, view);
    assert(view.viewToCabin == quest::Matrix{} && view.viewToBody == quest::Matrix{});
    cockpit.show(car, true);
    assert(cockpit.windows.empty() && read32(front + C::batchFlags) == 0x10003);
    assert(read32(driver + C::flags) == 0x213 && read32(wheel + C::flags) == 0x12);
    assert(!cockpit.seat.calibrated && !cockpit.weight);
}

void testReseat() {
    // Recalibrate while the physics head still holds its world position.
    write32(car + C::ejected, 0);
    store(args + 8, 1.f);
    write32(car + C::ragdollDefinition, 0);
    cockpit.sampleArms(car + C::ragdoll, args);
    assert(!cockpit.seat.calibrated);
    write32(car + C::ragdollDefinition, skeleton);
    write32(skeleton + C::firstSegmentBone, 0);
    cockpit.sampleArms(car + C::ragdoll, args);
    assert(!cockpit.seat.calibrated);
    write32(skeleton + C::firstSegmentBone, quest::cockpit::headBone);
    cockpit.sampleArms(car + C::ragdoll, args);
    const auto eye = cockpit.position(camera, true);
    assert(eye && cockpit.seat.calibrated);
    closeTo(eye->x, 10.215f);
    closeTo(eye->y, 2.70f);
    closeTo(eye->z, 5.4f);
    cockpit.show(car, false);
    assert(!(read32(driver + C::flags) & C::hidden));
    cockpit.restore();
}
} // namespace

int main() {
    testView();
    testDraw();
    testWindows();
    testReseat();
    std::cout << "Cockpit view, driver animation, recovery after ejection, windows and draw restoration passed\n";
}
