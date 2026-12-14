// IDirectInputEffect subset used by FlatOut 2. All guest pointers are
// 32-bit, even when the OpenXR runtime is built for arm64.
constexpr std::array<uint8_t,16> squareGuid{
    0x22,0x1c,0x54,0x13,0x33,0x8e,0xd0,0x11,0x9a,0xd0,0x00,0xa0,0xc9,0xa0,0x6e,0x35};

bool impactParameters(InputObject::Impact& effect, uint32_t params, uint32_t flags) {
    if (!params || read32(params) != 56) return false;
    // 0x55BF10 combines nearby hits, then requests two 75 ms cycles.
    // Road texture also uses GUID_Square, but runs indefinitely.
    if ((flags & 1) && read32(params + 8) != quest::touch::ImpactHaptics::duration.count()) return false;
    if (flags & 0x100) { // DIEP_TYPESPECIFICPARAMS
        const uint32_t periodic = read32(params + 48);
        if (!periodic || read32(params + 44) != 16 || read32(periodic + 12) != 75000) return false;
        effect.magnitude = read32(periodic);
    }
    if (flags & 4) effect.gain = read32(params + 16);
    return true;
}

void createImpactEffect(uint32_t pad) {
    const uint32_t output = arg(3);
    if (!output || arg(4)) { ret(diInvalid, 5); return; }
    write32(output, 0);
    // Touch has no steering resistance, spring or damper.
    InputObject::Impact effect{pad};
    if (!inputGuidEquals(arg(1), squareGuid) || !impactParameters(effect, arg(2), 0x105)) {
        ret(0x80004001, 5);
        return;
    }
    const uint32_t handle = createInputObject(5);
    inputObjects.at(handle).impact = effect;
    write32(output, handle);
    ret(0, 5);
}

void sendFeedbackCommand(InputObject& pad, uint32_t command) {
    switch (command) {
    case 0x10: case 8: pad.actuators = true; break;
    case 0x20: case 4: pad.actuators = false; [[fallthrough]];
    case 1: case 2: quest::touch::impacts.stop(); break;
    default: ret(diInvalid, 2); return;
    }
    ret(0, 2);
}

void impactEffectMethod(InputObject::Impact& effect, uint32_t self, uint32_t method) {
    auto& impacts = quest::touch::impacts;
    switch (method) {
    case 6: // SetParameters. The game changes magnitude, then calls Start.
        if (!impactParameters(effect, arg(1), arg(2))) { ret(diInvalid, 3); return; }
        if (!(arg(2) & 0x20000000)) { ret(0, 3); return; }
        [[fallthrough]];
    case 7: { // Start
        const auto pad = inputObjects.find(effect.pad);
        if (pad == inputObjects.end() || !pad->second.acquired) { ret(diNotAcquired, 3); return; }
        if (pad->second.actuators)
            impacts.start(self, effect.magnitude, effect.gain, pad->second.forceGain);
        ret(0, 3);
        return;
    }
    case 8: case 11: // Stop, Unload
        impacts.stop(self);
        ret(0, 1);
        return;
    case 9: // GetEffectStatus
        if (!arg(1)) { ret(diInvalid, 2); return; }
        write32(arg(1), impacts.playing(self));
        ret(0, 2);
        return;
    case 10: ret(0, 1); return; // Download
    default: throw GuestStop("Unexpected DirectInput effect method " + std::to_string(method));
    }
}
