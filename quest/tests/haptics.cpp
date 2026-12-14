#include "haptics.h"
#include <array>
#include <atomic>
#include <cassert>
#include <cmath>
#include <cstring>
#include <deque>
#include <iostream>
#include <map>
#include <vector>

// Use the same 32-bit DirectInput objects and vtables as the guest.
using GuestStop = std::runtime_error;
unsigned char ram[65536];
void* ptr(uint32_t addr, size_t bytes) {
    assert(addr && addr + bytes <= sizeof ram);
    return ram + addr;
}
uint32_t allocate(uint32_t size) {
    static uint32_t next = 4;
    next += size;
    return next - size;
}
void write32(uint32_t addr, uint32_t value) { std::memcpy(ptr(addr, 4), &value, 4); }
uint32_t read32(uint32_t addr) {
    uint32_t value;
    std::memcpy(&value, ptr(addr, 4), 4);
    return value;
}
struct GuestHeaps {
    enum { process };
    void free(int, uint32_t) {}
    bool readable(uint32_t addr, size_t size) { return ptr(addr, size); }
    bool writable(uint32_t addr, size_t size) { return ptr(addr, size); }
} storage, *heaps = &storage, *memory = &storage;
std::mutex messageMutex;
std::vector<int> windowMessages;
std::map<uint32_t, int> windows{{1, 0}};
void setGuestKey(int, bool) {}
void clearGuestInput() {}
std::vector<uint32_t> args;
uint32_t result;
uint32_t arg(unsigned index) { return args.at(index); }
void ret(uint32_t value, unsigned count) {
    assert(count == args.size());
    result = value;
}
uint32_t callGuest(uint32_t callback, const std::vector<uint32_t>& params) {
    // The game's EnumObjects callback counts DIDOI_FFACTUATOR axes.
    assert(callback == 0x5614e0);
    if (read32(params[0] + 28) & 1) write32(params[1], read32(params[1]) + 1);
    return 1;
}
#define FO2_QUEST
constexpr int g_cur_func = 0;
void logMessage(const char*, const char*, ...) {}
#define NFS_RUNTIME_LOG(level, ...) logMessage(__VA_ARGS__)
#include "../../runtime/guest/guest_input.inc"

uint32_t invoke(uint32_t self, unsigned method, std::vector<uint32_t> params = {}) {
    args = std::move(params);
    args.insert(args.begin(), self);
    inputToken = read32(read32(self) + method * 4);
    inputDispatch();
    return result;
}

int main() {
    using namespace quest::touch;
    using namespace std::chrono_literals;
    const auto pad = createInputObject(4);
    const auto out = allocate(4), prop = allocate(20);
    assert(!invoke(pad, 4, {0x5614e0, out, 3}) && read32(out) == 1);
    write32(prop, 20);
    write32(prop + 4, 16);
    write32(prop + 16, 5000);
    assert(!invoke(pad, 6, {7, prop}));
    assert(!invoke(pad, 13, {1, 5}));
    inputObjects.at(pad).size = 272;
    assert(!invoke(pad, 7));
    assert(!invoke(pad, 22, {0x10}));

    const auto guid = allocate(16), params = allocate(56), wave = allocate(16);
    std::memcpy(ptr(guid, 16), squareGuid.data(), 16);
    write32(params, 56);
    write32(params + 8, UINT32_MAX);
    write32(params + 16, 10000);
    write32(params + 44, 16);
    write32(params + 48, wave);
    write32(wave, 8000);
    write32(wave + 12, 100000);
    assert(invoke(pad, 18, {guid, params, out, 0}) && !read32(out)); // continuous road effect
    write32(params + 8, 150000);
    write32(wave + 12, 75000);
    assert(!invoke(pad, 18, {guid, params, out, 0}));
    const auto effect = read32(out);
    assert(effect && !impacts.poll(true));
    assert(!invoke(effect, 7, {1, 0}));
    auto pulse = impacts.poll(true);
    assert(pulse && pulse->amplitude == .4f && pulse->remaining > 0ns && pulse->remaining <= 150ms);
    assert(!impacts.poll(true)); // no repeat on the next XR frame
    assert(!invoke(effect, 9, {out}) && read32(out) == 1);
    write32(wave, 10000);
    assert(!invoke(effect, 6, {params, 0x140}));
    assert(!invoke(effect, 7, {1, 0}));
    pulse = impacts.poll(true);
    assert(pulse && pulse->amplitude == .5f);
    assert(!invoke(pad, 22, {0x20}));
    pulse = impacts.poll(true);
    assert(pulse && !pulse->amplitude);
    assert(!invoke(effect, 9, {out}) && !read32(out));
    assert(!invoke(effect, 7, {1, 0}) && !impacts.poll(true));
    write32(prop + 16, 0);
    assert(!invoke(pad, 6, {7, prop}) && !invoke(pad, 22, {0x10}));
    assert(!invoke(effect, 7, {1, 0}) && !impacts.poll(true));
    assert(!invoke(effect, 2) && !invoke(pad, 2) && inputObjects.empty());

    const auto now = ImpactHaptics::Clock::now();
    impacts.start(1, 10000, 10000, 10000, now);
    pulse = impacts.poll(true, now + 20ms);
    assert(pulse && pulse->remaining == 130ms);
    assert(!impacts.playing(1, now + 150ms));
    assert(!impacts.poll(true, now + 150ms));
    impacts.start(1, 10000, 10000, 10000, now + 200ms);
    assert(!impacts.poll(false, now + 201ms));
    impacts.start(1, 10000, 10000, 10000, now + 202ms);
    assert(!impacts.poll(true, now + 203ms));
    std::cout << "Touch impact effect, force level, restart, stop and focus passed\n";
}
