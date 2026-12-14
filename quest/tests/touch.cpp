#include "touch.h"
#include <cassert>
#include <iostream>
#include <string_view>

using namespace quest::touch;

int main() {
    ActionMap fresh{};
    fresh[2] = {2, 0x2e, 0};
    fresh[4] = {4, 0x22, 0};
    for (auto binding : defaults) fresh.at(binding.action) = binding;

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
