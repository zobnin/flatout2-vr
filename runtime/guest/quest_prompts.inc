// Render thread only. Keep the original DXT shadow for keyboard navigation,
// and refresh the visible levels together before the next scene.
bool promptUploadPending = false;

bool isPromptSheet(CompressedTexture& texture) {
    return texture.format == D3DFMT_DXT3 && texture.faces == 1 &&
           quest::prompts::matches(texture.width, texture.height, texture.bytes(0, 0));
}

void refreshTouchPrompts() {
    static quest::prompts::Layout last{};
    const auto layout = quest::prompts::layout();
    if (!promptUploadPending && layout == last) return;
    promptUploadPending = false;
    last = layout;

    // Only on a sheet load or an input change. Resolve the live objects
    // here so level reloads and recycled D3D handles cannot leave stale IDs.
    std::lock_guard<std::recursive_mutex> lock(objectsMutex);
    for (auto& entry : objects) {
        auto& object = entry.second;
        auto* source = object.compressed.texture.get();
        if (object.kind != Kind::Texture || !source || !isPromptSheet(*source)) continue;
        auto* texture = static_cast<IDirect3DTexture9*>(object.native);
        std::vector<uint8_t> pixels;
        unsigned width = 256;
        if (!layout.keyboard) pixels = quest::prompts::draw(layout);
        for (unsigned level = 0; level < source->levels; ++level) {
            const auto w = source->mipWidth(level), h = source->mipHeight(level);
            if (layout.keyboard) {
                const auto& raw = source->bytes(0, level);
                pixels = decodeDXT(3, w, h, raw.data(), raw.size());
            } else {
                while (width > w) {
                    quest::prompts::halve(pixels, width);
                    width /= 2;
                }
            }
            if (glesUploadDecodedLevel(texture, level, pixels.data(), nullptr)) continue;
            D3DLOCKED_RECT dst{};
            if (FAILED(texture->LockRect(level, &dst, nullptr, D3DLOCK_DISCARD))) continue;
            for (unsigned y = 0; y < h; ++y)
                std::memcpy(static_cast<uint8_t*>(dst.pBits) + y * dst.Pitch, pixels.data() + y * w * 4,
                            w * 4);
            texture->UnlockRect(level);
        }
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "FO2VR", "Button prompts: %s (%ux%u)",
                        layout.keyboard ? "keyboard" : "Touch", source->width, source->height);
    }
}
