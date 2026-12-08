#pragma once
#include <windows.h>
#include <cstdint>
#include <cstring>
#include "SpatialMix.h"

struct SpatialBridge {
    volatile LONG64 tick;
    volatile LONG64 stereo;
    volatile LONG mode;
};

inline constexpr LONG receiverOffMode = 8;

inline void publishSpatial(SpatialBridge& bridge, spotify_radio::StereoGain gain, bool cabin, bool dialogue, bool cinematic,
                           bool receiverOff) {
    LONG64 bits = 0;
    static_assert(sizeof(bits) == sizeof(gain));
    std::memcpy(&bits, &gain, sizeof(bits));
    InterlockedExchange64(&bridge.stereo, bits);
    InterlockedExchange(&bridge.mode, (cabin ? 1 : 0) | (dialogue ? 2 : 0) | (cinematic ? 4 : 0) |
                        (receiverOff ? receiverOffMode : 0));
    InterlockedExchange64(&bridge.tick, static_cast<LONG64>(GetTickCount64()));
}

inline spotify_radio::StereoGain currentSpatial(SpatialBridge& bridge) {
    const auto tick = static_cast<ULONGLONG>(InterlockedCompareExchange64(&bridge.tick, 0, 0));
    if (!tick || GetTickCount64() - tick > 400) return {};
    const LONG64 bits = InterlockedCompareExchange64(&bridge.stereo, 0, 0);
    spotify_radio::StereoGain gain{};
    std::memcpy(&gain, &bits, sizeof(bits));
    return gain;
}
