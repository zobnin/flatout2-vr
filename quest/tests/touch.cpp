#include "touch.h"
#include "touch_prompts.h"
#include <algorithm>
#include <cassert>
#include <iostream>
#include <string_view>

using namespace quest::touch;

static void testPrompts(ActionMap map) {
    using namespace quest::prompts;
    assert(menuExtra(true, false, false));
    assert(menuExtra(true, true, true));
    assert(!menuExtra(true, true, false)); // X held across camera change or text entry.
    assert(!menuExtra(false, true, true));

    update(map);
    const auto menu = layout();
    assert(!menu.keyboard && menu.back == Icon::B);
    assert(menu.ragdoll == Icon::Y && menu.playerList == Icon::RS);
    stuntHud = true; // The start dialog appears before driving.
    const auto stunt = layout();
    assert(stunt.ragdoll == Icon::RG && stunt.back == Icon::B);
    assert(!(stunt == menu));
    keyboardHints = true;
    assert(layout().keyboard);
    remapping = true;
    assert(!layout().keyboard && layout().back == Icon::Menu);
    keyboardHints = false;
    remapping = false;
    drivingHints = true;
    assert(layout().back == Icon::Menu && layout().ragdoll == Icon::RG);
    stuntHud = false;
    assert(layout().ragdoll == Icon::Y);
    drivingHints = false;
    assert(layout() == menu);

    map[1] = {1, LeftGrip, 2};
    map[5] = {5, A, 2};
    map[7] = {7, Gas, 1, 0, 10000};
    update(map);
    assert(layout().ragdoll == Icon::A && layout().playerList == Icon::RT);
    stuntHud = true;
    assert(layout().ragdoll == Icon::LG);
    map[1] = {1, 0, 0};
    update(map);
    assert(layout().ragdoll == Icon::Unbound);
    stuntHud = false;
    assert(layout().ragdoll == Icon::A);
    assert(icon({5, StickX, 1, 0, -10000}) == Icon::Left);
    assert(icon({5, StickX, 1, 0, 10000}) == Icon::Right);
    assert(icon({5, Brake, 1}) == Icon::LT);
    assert(icon({5, 255, 2}) == Icon::Unbound);

    auto pixels = draw(menu);
    assert(pixels.size() == 256 * 128 * 4);
    assert(!matches(256, 128, std::vector<uint8_t>(256 * 128)));
    assert(!matches(256, 128, pixels));
    const auto inStunt = draw(stunt);
    assert(pixels != inStunt);
    for (unsigned i = 0; i < pixels.size(); ++i) {
        if (pixels[i] == inStunt[i]) continue;
        const unsigned x = i/4 % 256, y = i/4 / 256;
        assert(x >= 58 && x < 108 && y < 48);
    }
    const auto changed = draw(layout());
    // Remapping changes only the Reset and player list rectangles.
    unsigned differences = 0;
    for (unsigned i = 0; i < pixels.size(); ++i) {
        if (pixels[i] == changed[i]) continue;
        const unsigned x = i/4 % 256, y = i/4 / 256;
        assert((x >= 58 && x < 108 && y < 48) || (x >= 106 && x < 158 && y >= 46 && y < 92));
        ++differences;
    }
    assert(differences > 0);
    // The three main buttons are centered in the stock Enter, Esc and Delete cells.
    auto opaque = [&](int x, int y) { return pixels[4*(y*256+x)+3] == 255; };
    assert(opaque(29,24) && opaque(83,71) && opaque(33,72));
    for (unsigned w = 256; w > 1; w /= 2) {
        halve(pixels, w);
        assert(pixels.size() == 4 * (w/2) * std::max(1u, w/4));
    }
    assert(pixels[3] != 0);
    std::cout << "Touch menu, stunt and reset prompts, remapped icons and mip chain passed\n";
}

int main() {
    ActionMap fresh{};
    fresh[2] = {2, 0x2e, 0};
    fresh[4] = {4, 0x22, 0};
    for (auto binding : defaults) fresh.at(binding.action) = binding;
    testPrompts(fresh);

    // The game's PC controller layout resolves Reverse Camera to slot 4.
    assert((fresh[4] == Binding{4, LeftGrip, 2}));
    assert(std::string_view(name(fresh[4])) == "Left grip");
    assert((fresh[2] == Binding{2, 0x2e, 0}));
    assert(!repairLookBack(fresh));

    auto legacy = fresh;
    legacy[2] = {2, LeftGrip, 2};
    legacy[4] = {4, 0x22, 0};
    auto saved = legacy;
    saved[3] = {3, A, 2}; // Custom Change View button.
    auto expected = fresh;
    expected[3] = saved[3];
    assert(repairLookBack(saved));
    assert(saved == expected);
    assert(!repairLookBack(saved));

    // Keep deliberate remaps, including a grip reassigned to another action.
    for (auto binding : {Binding{4, X, 2}, Binding{4, Brake, 1, 0, 10000}, Binding{4, 0, 0},
                         Binding{2, 0, 0}}) {
        saved = legacy;
        saved[binding.action] = binding;
        if (binding.action == 2) saved[3] = {3, LeftGrip, 2};
        const auto before = saved;
        assert(!repairLookBack(saved));
        assert(saved == before);
    }
    std::cout << "Touch look-back defaults and saved bindings passed\n";
}
