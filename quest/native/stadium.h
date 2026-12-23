#pragma once

#include <string_view>

namespace quest::stadium {
enum class Material { Original, Audience, Metal };

// The same shader also draws flames, road markings and car parts. Match the
// stunt track's diffuse texture instead of the shader or a runtime texture ID.
inline Material classify(std::string_view path) {
    constexpr std::string_view folder = "data/tracks/stunt/textures/";
    if (path.substr(0, folder.size()) != folder) return Material::Original;
    path.remove_prefix(folder.size());
    if (path == "alpha_audience_a.tga" || path == "alpha_audience_b.tga" ||
        path == "alpha_audience_c.tga" || path == "alpha_audience_d.tga")
        return Material::Audience;
    // "aplha" is the spelling in the track data.
    if (path == "alpha_dynamic.tga" || path == "aplha_metal_structure_d.tga" ||
        path == "alpha_wirefence.tga" || path == "alpha_wirefence_b.tga" ||
        path == "alpha_wirefence_d.tga" || path == "alpha_wirefence_white.tga")
        return Material::Metal;
    return Material::Original;
}
} // namespace quest::stadium
