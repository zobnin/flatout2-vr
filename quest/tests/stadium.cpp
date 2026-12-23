#include "stadium.h"
#include <cassert>
#include <string>

int main() {
    using namespace quest::stadium;
    const std::string folder = "data/tracks/stunt/textures/";
    for (char section : std::string("abcd"))
        assert(classify(folder + "alpha_audience_" + section + ".tga") == Material::Audience);
    for (auto name : {"alpha_dynamic", "aplha_metal_structure_d", "alpha_wirefence",
                      "alpha_wirefence_b", "alpha_wirefence_d", "alpha_wirefence_white"})
        assert(classify(folder + name + ".tga") == Material::Metal);

    // Neighbours in the same draw list, including the fire rings.
    for (auto name : {"alpha_burning_flamea", "alpha_trafficline_stunt", "alpha_stadion",
                      "alpha_wall", "aplha_elevator_mechanic", "alpha_audience_e"})
        assert(classify(folder + name + ".tga") == Material::Original);
    assert(classify("data/tracks/city/textures/alpha_dynamic.tga") == Material::Original);
    assert(classify(folder + "alpha_wirefence.tga.bak") == Material::Original);
    assert(classify("alpha_audience_a.tga") == Material::Original);
    assert(classify({}) == Material::Original);
}
