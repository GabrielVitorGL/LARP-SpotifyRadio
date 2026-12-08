#pragma once
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cwchar>
#include <string>
#include "ModuleDirectory.h"

namespace spotify_radio {
struct SpatialSettings {
    float interior = 0.65f, exterior = 0.55f, range = 35.0f, cutoff = 2300.0f;
    float radioVolume = 1.0f, dialogue = 0.48f, cinematic = 0.35f;
    float targetRms = 0.126f, fadeMs = 170.0f;

    static SpatialSettings load(HMODULE module = nullptr) {
        SpatialSettings settings;
        const auto directory = moduleDirectory(module);
        if (directory.empty()) return settings;
        const auto file = directory + L"SpotifyRadio.ini";
        const auto value = [&](const wchar_t* key, float fallback, float min, float max) {
            wchar_t raw[64]{};
            GetPrivateProfileStringW(L"Spatial", key, L"", raw, 64, file.c_str());
            wchar_t* end = nullptr;
            const float parsed = std::wcstof(raw, &end);
            if (end == raw || !std::isfinite(parsed)) return fallback;
            while (*end == L' ' || *end == L'\t') ++end;
            return *end && *end != L';' ? fallback : std::clamp(parsed, min, max);
        };
        settings.interior = value(L"InteriorVolume", settings.interior, 0, 2);
        settings.exterior = value(L"ExteriorVolume", settings.exterior, 0, 2);
        settings.range = value(L"MaxDistance", settings.range, 3, 150);
        settings.cutoff = value(L"ExteriorCutoffHz", settings.cutoff, 300, 20000);
        settings.radioVolume = value(L"RadioVolume", settings.radioVolume, 0, 1);
        settings.dialogue = value(L"DialogueVolume", settings.dialogue, 0, 1);
        settings.cinematic = value(L"CinematicVolume", settings.cinematic, 0, 1);
        settings.targetRms = value(L"TargetRms", settings.targetRms, 0, 0.25f);
        settings.fadeMs = value(L"TransitionMs", settings.fadeMs, 30, 1500);
        return settings;
    }
};
}
