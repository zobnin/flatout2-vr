#include "cockpit.h"
#include "dashboard_fit.h"
#include "steering_wheel.h"
#include "visibility.h"
#include "motion.h"
#include <cassert>
#include <iostream>
#include <unordered_map>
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
unsigned char ram[0x900000];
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
struct TestMemory {
    bool writable(uint32_t p, size_t bytes) const { return p && p + bytes <= sizeof ram; }
    bool readable(uint32_t p, size_t bytes) const { return writable(p, bytes); }
} testMemory;
auto* memory = &testMemory;
uint32_t allocateMotionMatrices(unsigned count) {
    assert(count * sizeof(quest::Matrix) <= 0x80000);
    return 0x400000;
}
#include "../../runtime/guest/quest_motion.inc"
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
    constexpr uint32_t model = 0x36000, list = 0x37000, batch = 0x38000;
    write32(wheel + 0xF0, model);
    write32(model + 0x30, list);
    write32(model + 0x34, list+4);
    write32(list, batch);
    cockpit.show(car + 4, true);
    assert(read32(driver + C::flags) == 0x203 && !cockpit.wheelBatch);
    cockpit.show(car, true);
    assert(cockpit.wheelBatch == batch);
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
    assert(!cockpit.wheelBatch);
    assert(read32(driver + C::flags) == 0x213 && read32(wheel + C::flags) == 0x12);
    assert(!std::memcmp(ptr(car + C::headPose, sizeof saved), &saved, sizeof saved));
    write32(car + C::wheelNode, 0);
    cockpit.show(car, false);
    assert(read32(driver + C::flags) == 0x211 && !cockpit.wheelFlags && !cockpit.wheelBatch);
    cockpit.restore();
    write32(car + C::wheelNode, wheel);
}

void testSteeringWheel() {
    using Wheel = quest::cockpit::SteeringWheel;
    // Two faces share a 30 degree chord. The list duplicates the ends
    // at a texture seam, while the strip shares them and starts with a restart.
    const float x = .17f * std::cos(.2617994f), y = .17f * std::sin(.2617994f);
    Wheel::Vertex v[] = {
        {}, {{x,-y,0}, {1,-1,0}, 0,0}, {{x,y,0}, {1,1,0}, 1,0},
        {{.13f,0,0}, {0,0,1}, 0,1}, {{.15f,0,-.025f}, {0,0,-1}, 1,1},
        {{x,-y,0}, {1,-1,0}, 0,1}, {{x,y,0}, {1,1,0}, 1,1}
    };
    const auto* bytes = reinterpret_cast<const uint8_t*>(v);
    Wheel w;
    const uint16_t list[] = {3,1,2, 6,5,4};
    assert(w.update(bytes, 7, list, 6, false));
    assert(w.indices.size() == 12 && w.vertices.size() == 8);
    for (unsigned i : {6,7}) {
        const auto& m = w.vertices[i];
        closeTo(m.position[0], .17f);
        closeTo(m.position[1], 0);
        closeTo(m.normal[0], 1);
        closeTo(m.u, .5f);
    }
    assert(w.vertices[6].v != w.vertices[7].v);
    const uint16_t strip[] = {3,3,3,1,2,4};
    assert(w.update(bytes, 5, strip, 6, true));
    assert(w.vertices.size() == 5 && w.indices.size() == 12);
    // Both halves of the original edge still have opposite winding.
    const auto directed = [&](int a, int b) {
        unsigned n = 0;
        for (size_t i = 0; i < w.indices.size(); i += 3)
            for (int j = 0; j < 3; ++j)
                n += w.indices[i+j] == a && w.indices[i+(j+1)%3] == b;
        return n;
    };
    for (int i : {0,1}) assert(directed(i,4) == 1 && directed(4,i) == 1);
    v[1].u = .2f; // Same buffer, new car.
    assert(w.update(bytes, 5, strip, 6, true));
    closeTo(w.vertices.back().u, .6f);
    assert(!w.update(bytes, 4, strip, 6, true));
    assert(!w.update(bytes, 7, list, 5, false));
    v[1].position = {}; // Hub and spokes alone must never be rounded.
    assert(!w.update(bytes, 5, strip, 6, true));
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

void testMotion() {
    constexpr uint32_t race = 0x100000, list = 0x200000, root = 0x201000, body = 0x202000;
    constexpr uint32_t otherRoot = 0x220000, prop = 0x230000, rigid = 0x240000;
    write32(QuestMotion::raceSlot, race);
    // The spatial index can list both siblings and duplicate nodes.
    const uint32_t dirty[] = {body, wheel, otherRoot, prop, driver, prop};
    store(list, dirty);
    write32(QuestMotion::dirty, list);
    write32(root, QuestMotion::group);
    for (auto node : {body, wheel, otherRoot, driver}) write32(node, QuestMotion::mesh);
    write32(driver + 0x114, quest::cockpit::boneCount);
    write32(prop, QuestMotion::prop);
    write32(prop + 0x14, rigid);
    store(rigid, identity);
    write32(car + QuestMotion::chassisNode, root);
    write32(car + C::bodyNode, body);
    write32(root + 0xc4, body);
    write32(body + 0xc0, root);
    write32(body + 0xc4, wheel);
    write32(wheel + 0xc0, body);
    const auto frame = [&](uint32_t tick, bool inside, XrTime time = 0) {
        quest::SceneView view;
        view.rotation = quest::rotationMatrix(0, std::sin(.3f), 0, std::cos(.3f));
        view.tanX = view.tanY = 1.4f;
        view.sample.displayTime = time ? time : tick * 7000000LL;
        view.sample.physicsTicks = tick;
        write32(QuestMotion::dirty + 4, list + sizeof dirty);
        motion.collect(race, tick);
        write32(QuestMotion::dirty + 4, list);
        quest::CameraEdit edit;
        const auto* eye = cockpit.position(camera, inside);
        assert(edit.begin(ptr(camera, 0x108), view, eye));
        motion.begin(edit, view, camera);
        return std::make_pair(edit, view);
    };
    store(camera + 0x80, identity);
    store(car + C::carMatrix, identity);
    store(root + C::nodeMatrix, identity);
    store(otherRoot + C::nodeMatrix, identity);
    auto first = frame(10, true);
    assert(motion.saved.empty());
    first.first.restore();

    auto carPose = quest::rotationMatrix(0, std::sin(.1f), 0, std::cos(.1f));
    carPose[12] = 1;
    auto rivalPose = identity;
    rivalPose[12] = -2;
    store(camera + 0x80, carPose);
    store(car + C::carMatrix, carPose);
    store(rigid, carPose);
    store(otherRoot + C::nodeMatrix, rivalPose);
    for (auto node : {root, body, wheel, driver}) store(node + C::nodeMatrix, carPose);
    for (unsigned i = 0; i < quest::cockpit::boneCount; ++i)
        store(car + C::pose + i*sizeof(quest::Matrix), carPose);
    cockpit.nextArms.fill(carPose);
    cockpit.weight = .5f;
    auto [edit, view] = frame(12, true);
    const auto draw = C::load<quest::Matrix>(root + C::nodeMatrix);
    closeTo(draw[12], .7f);
    closeTo(view.sample.motionLagMs, 6.f);
    assert(C::load<quest::Matrix>(car + C::carMatrix) == carPose);
    assert(motion.objects.size() == 4 && motion.redirected.size() == 1);
    const auto renderPose = read32(prop + 0x14);
    assert(renderPose != rigid && C::load<quest::Matrix>(renderPose) == draw);
    assert(C::load<quest::Matrix>(rigid) == carPose);
    closeTo(C::load<float>(otherRoot + C::nodeOrigin), -1.4f);
    for (auto node : {body, wheel, driver}) assert(C::load<quest::Matrix>(node + C::nodeMatrix) == draw);
    const auto seat = cockpit.seat.eye(draw, C::load<C::Point>(car + C::seatLocation));
    closeTo(edit.seat[12], seat.x);
    closeTo(edit.seat[14], seat.z);
    closeTo(view.sample.renderPosition.x, seat.x);
    // The current head rotation must still reach the tracked view unfiltered.
    const auto tracked = quest::turnCamera(draw, view.rotation);
    closeTo(C::load<quest::Matrix>(camera + 0x80)[8], tracked[8]);
    cockpit.show(car, false);
    assert(C::load<quest::Matrix>(car + C::pose) == draw);
    assert(C::load<quest::Matrix>(car + C::headPose + sizeof(draw)) == draw);
    cockpit.restore();
    motion.restore();
    edit.restore();
    assert(read32(prop + 0x14) == rigid && C::load<quest::Matrix>(rigid) == carPose);
    for (auto node : {root, body, wheel, driver}) assert(C::load<quest::Matrix>(node + C::nodeMatrix) == carPose);
    assert(C::load<quest::Matrix>(otherRoot + C::nodeMatrix) == rivalPose);
    assert(C::load<quest::Matrix>(camera + 0x80) == carPose);
    assert(cockpit.nextArms[0] == carPose);
    for (unsigned i = 0; i < quest::cockpit::boneCount; ++i)
        assert(C::load<quest::Matrix>(car + C::pose + i*sizeof(draw)) == carPose);

    // A stationary ejected driver must not inherit the moving car's delta.
    write32(car + C::ejected, 1);
    auto outside = frame(14, false);
    assert(!outside.second.sample.motionLagMs && !cockpit.inCockpit);
    assert(motion.saved.empty());
    outside.first.restore();
    carPose[12] = 2;
    store(car + C::carMatrix, carPose);
    store(root + C::nodeMatrix, carPose);
    store(camera + 0x80, carPose);
    auto chase = frame(16, false);
    assert(chase.first.seat[12] > 1 && chase.first.seat[12] < 2);
    closeTo(C::load<float>(driver + C::nodeOrigin), 1);
    closeTo(C::load<float>(car + C::headPose + 0x30), 1);
    motion.restore();
    chase.first.restore();

    // The car has stopped. The camera and the ejected driver advance
    // together, while individual bones can move relative to the head.
    auto flying = carPose;
    auto follow = carPose;
    follow[12] += 1;
    store(camera + 0x80, follow);
    store(driver + C::nodeMatrix, flying);
    std::array<quest::Matrix, quest::cockpit::boneCount> bones;
    for (unsigned i = 0; i < bones.size(); ++i) {
        bones[i] = flying;
        bones[i][13] = .1f * i;
    }
    store(car + C::pose, bones);
    const auto physics = C::load<quest::Matrix>(head);
    auto flight = frame(18, false);
    const auto& sample = flight.second.sample;
    assert(sample.motionLagMs > 0);
    const float blend = 1.f - sample.motionLagMs / 20.f;
    closeTo(C::load<float>(driver + C::nodeOrigin), 1 + blend);
    closeTo(flight.first.seat[12] - C::load<float>(driver + C::nodeOrigin), 1);
    for (unsigned i = 0; i < bones.size(); ++i) {
        auto bone = C::load<quest::Matrix>(car + C::pose + i * sizeof(draw));
        closeTo(bone[12], 1 + blend);
        closeTo(bone[13], .1f * i * blend);
    }
    assert(C::load<quest::Matrix>(head) == physics);
    motion.restore();
    flight.first.restore();
    assert(C::load<quest::Matrix>(driver + C::nodeMatrix) == flying);
    assert(C::load<quest::Matrix>(driver + C::nodeMatrix) == flying);
    assert(C::load<decltype(bones)>(car + C::pose) == bones);

    // A stationary camera and head do not freeze the limbs.
    bones[3][13] += 1;
    store(car + C::pose, bones);
    auto limb = frame(20, false);
    assert(!limb.second.sample.motionLagMs && motion.saved.size() == 1);
    const float y = C::load<decltype(bones)>(car + C::pose)[3][13];
    assert(y > .3f && y < 1.3f);
    motion.restore();
    limb.first.restore();
    assert(C::load<decltype(bones)>(car + C::pose) == bones);

    // Reuse the same driver object on the next attempt.
    write32(car + C::ejected, 0);
    auto reset = frame(22, true);
    assert(cockpit.inCockpit && motion.saved.empty());
    reset.first.restore();
    write32(car + C::ejected, 1);
    flying[12] += .5f;
    store(driver + C::nodeMatrix, flying);
    bones.fill(flying);
    store(car + C::pose, bones);
    auto retry = frame(24, true);
    assert(!cockpit.inCockpit && motion.saved.empty());
    assert(C::load<decltype(bones)>(car + C::pose) == bones);
    retry.first.restore();

    // A detached wheel leaves the hierarchy. It acquires its own history
    // and must not receive the chassis delta a second time.
    write32(body + 0xc4, 0);
    write32(wheel + 0xc0, 0);
    store(wheel + C::nodeMatrix, flying);
    auto detached = frame(26, false);
    assert(motion.objects.size() == 5 && motion.saved.empty());
    detached.first.restore();
    flying[12] += .5f;
    store(wheel + C::nodeMatrix, flying);
    store(rigid, flying);
    auto loose = frame(28, false);
    const float wheelX = C::load<float>(wheel + C::nodeOrigin);
    assert(wheelX > 2.5f && wheelX < 3);
    assert(read32(prop + 0x14) != rigid);
    motion.restore();
    loose.first.restore();
    assert(C::load<quest::Matrix>(wheel + C::nodeMatrix) == flying);
    assert(read32(prop + 0x14) == rigid);
    // Missing update or a stale scene must leave every object untouched.
    auto gap = frame(34, false);
    assert(!gap.second.sample.motionLagMs && motion.saved.empty() && motion.redirected.empty());
    gap.first.restore();
    write32(QuestMotion::dirty + 4, list + 1);
    motion.collect(race, 36);
    assert(!motion.race && motion.objects.empty());

    // At 30 m/s the unsmoothed prop would jump relative to the camera
    // even at a steady 72 FPS. Include a burst of missed refreshes and
    // a model whose palette is active without the player's ejection flag.
    write32(car + C::ejected, 0);
    float previousX = 0;
    unsigned blended = 0;
    for (unsigned n = 0; n < 360; ++n) {
        if (n >= 144 && n < 216 && n % 3 == 0) continue;
        const auto ticks = n * 100 / 72;
        auto m = identity;
        m[12] = .3f * ticks;
        store(camera + 0x80, m);
        store(root + C::nodeMatrix, m);
        store(wheel + C::nodeMatrix, m);
        store(driver + C::nodeMatrix, m);
        store(rigid, m);
        bones.fill(m);
        store(car + C::pose, bones);
        auto [cameraEdit, scene] = frame(ticks, false, 1000000000LL + n * 1000000000LL / 72);
        const float x = cameraEdit.seat[12];
        if (n >= 72 && n < 144) assert(std::abs(x - previousX - 30.f / 72) < .003f);
        if (n >= 144 && n < 216) assert(!scene.sample.motionLagMs);
        if (scene.sample.motionLagMs) ++blended;
        previousX = x;
        for (auto node : {root, wheel, driver}) closeTo(C::load<float>(node + C::nodeOrigin), x);
        closeTo(C::load<float>(car + C::headPose + 0x30), x);
        closeTo(C::load<float>(read32(prop + 0x14) + 0x30), x);
        assert(C::load<quest::Matrix>(rigid) == m);
        motion.restore();
        cameraEdit.restore();
        assert(read32(prop + 0x14) == rigid && C::load<decltype(bones)>(car + C::pose) == bones);
    }
    assert(blended > 250);
}

void testMotionBindings() {
    constexpr uint32_t race = 0x110000, list = 0x270000, mesh = 0x271000;
    constexpr uint32_t first = 0x272000, second = 0x273000, body = 0x274000, replacement = 0x275000;
    write32(QuestMotion::raceSlot, race);
    write32(QuestMotion::dirty, list);
    const uint32_t nodes[] = {mesh, first, second};
    store(list, nodes);
    write32(mesh, QuestMotion::mesh);
    for (auto node : {first, second}) {
        write32(node, QuestMotion::prop);
        write32(node + 0x14, body);
    }
    QuestMotion scene;
    quest::CameraEdit edit;
    edit.seat = identity;
    cockpit.reset();
    for (unsigned n = 0; n <= 8; ++n) {
        const unsigned tick = n * 100 / 120;
        auto m = identity;
        m[12] = .3f * tick;
        store(body, m);
        store(replacement, m);
        store(mesh + C::nodeMatrix, m);
        // Reuse a mesh slot and then a prop slot. Neither may inherit
        // motion from the old binding, even at nearly the same position.
        write32(mesh + 8, n < 4 ? 0x280000 : 0x281000);
        if (n == 8) write32(first + 0x14, replacement);
        // At 120 Hz frames 6 and 7 share one physics tick. The second
        // update only mentions the mesh, but both props still move.
        write32(QuestMotion::dirty + 4, list + (n == 7 ? 4 : sizeof nodes));
        scene.collect(race, tick);
        quest::SceneView view;
        view.sample.displayTime = 1000000000LL + n * 1000000000LL / 120;
        view.sample.physicsTicks = tick;
        scene.begin(edit, view, camera);
        assert(scene.objects.size() == 3);
        const float drawn = C::load<float>(read32(second + 0x14) + 0x30);
        if (n >= 2) assert(drawn < m[12]);
        closeTo(C::load<float>(read32(first + 0x14) + 0x30), n == 8 ? m[12] : drawn);
        closeTo(C::load<float>(mesh + C::nodeOrigin), n == 4 ? m[12] : drawn);
        scene.restore();
        assert(read32(first + 0x14) == (n == 8 ? replacement : body));
        assert(read32(second + 0x14) == body && C::load<quest::Matrix>(body) == m);
    }
}
} // namespace

int main() {
    testView();
    testDraw();
    testSteeringWheel();
    testWindows();
    testReseat();
    testMotion();
    testMotionBindings();
    std::cout << "Cockpit view, driver animation, recovery after ejection, windows and draw restoration passed\n";
}
