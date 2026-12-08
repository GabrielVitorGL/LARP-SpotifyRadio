namespace metadata_preview {
constexpr uintptr_t textClass = 0x61a2c90;
constexpr uintptr_t updateRva = 0x22b8850;
constexpr uintptr_t setterRva = 0xb84d20;
constexpr uintptr_t dispatchReturn = 0x2a2239a;
constexpr uint32_t screenId = 0x2c790e9c;
constexpr uint32_t mediaTitle = 0xf73ec61a;
constexpr uint32_t songTitle = 0x9809dd82;
constexpr uint32_t artistName = 0x9cd9cb41;
constexpr uint32_t textProperty = 0xb5a7cd47;
constexpr uint32_t rawProperty = 0x6844ca32;
constexpr uint32_t styleProperty = 0xb90f95b4;
// The prefab binds this style to the false branch of _isAudioEnabled.
constexpr uint32_t radioOffStyle = 0x44fe7615;
using Update = void (*)(uintptr_t, const uint32_t*);
using SetRaw = void (*)(uintptr_t, const char*);

uintptr_t gameBase = 0;
Update original = nullptr;
SetRaw setRaw = nullptr;
volatile LONG reported = 0;
std::atomic<const DesktopBridge*> desktop{nullptr};
std::atomic<bool> receiverOff{false};
std::atomic<uint32_t> mediaIndex{UINT32_MAX}, titleIndex{UINT32_MAX}, artistIndex{UINT32_MAX};
thread_local bool settingText = false;
thread_local bool spotifyBatch = false;
thread_local ULONGLONG labelTime = 0;
thread_local bool offInBatch = false;

bool rawEquals(uintptr_t widget, const char* expected, bool ignoreCase = false) {
    uintptr_t raw = 0;
    if (!read(widget + 0x190, raw) || !raw) return false;
    for (size_t i = 0;; ++i) {
        char ch = 0;
        if (!read(raw + i, ch) ||
            (ch != expected[i] &&
             !(ignoreCase && ((ch >= 'A' && ch <= 'Z' && ch + ('a' - 'A') == expected[i]) ||
                              (ch >= 'a' && ch <= 'z' && ch - ('a' - 'A') == expected[i]))))) return false;
        if (!ch) return true;
    }
}

bool readMetadata(bool isTitle, char (&value)[textCapacity], LONG expected = 0) {
    const DesktopBridge* bridge = desktop.load(std::memory_order_acquire);
    if (!bridge) return false;
    const LONG sequence = bridge->sequence;
    if (!sequence || (sequence & 1) || (expected && expected != sequence)) return false;
    MemoryBarrier();
    const uint32_t length = isTitle ? bridge->titleSize : bridge->artistSize;
    if (length >= sizeof(value)) return false;
    std::memcpy(value, isTitle ? bridge->title : bridge->artist, length);
    value[length] = '\0';
    MemoryBarrier();
    return bridge->sequence == sequence;
}

void reportOnce(LONG bit, const char* message) {
    if (!(InterlockedOr(&reported, bit) & bit)) logLine(message);
}

void applyText(uintptr_t widget, const char* value) {
    if (rawEquals(widget, value)) return;
    const bool wasSetting = settingText;
    settingText = true;
    setRaw(widget, value);
    settingText = wasSetting;
}

#include "MetadataUiPass.h"

void update(uintptr_t widget, const uint32_t* property) {
    if (settingText || reinterpret_cast<uintptr_t>(_ReturnAddress()) != gameBase + dispatchReturn ||
        (*property != rawProperty && *property != textProperty &&
         *property != styleProperty)) {
        original(widget, property);
        return;
    }

    uint32_t scope = 0, name = 0;
    uintptr_t vtable = 0;
    if (!read(widget + 0x134, name) ||
        (name != mediaTitle && name != songTitle && name != artistName) ||
        !read(widget, vtable) || vtable != gameBase + textClass ||
        !read(widget + 0x80, scope) || scope != screenId) {
        original(widget, property);
        return;
    }

    if (name == mediaTitle && *property == rawProperty) {
        spotifyBatch = rawEquals(widget, "Spotify Radio", true);
        labelTime = GetTickCount64();
        offInBatch = false;
        if (spotifyBatch) reportOnce(1, "[SpotifyMetadataPreview] Native Spotify Radio label observed.");
    }
    uint32_t index = 0;
    if (read(widget + 0x130, index)) {
        auto& destination = name == mediaTitle ? mediaIndex : name == songTitle ? titleIndex : artistIndex;
        destination.store(index, std::memory_order_relaxed);
    }
    if (name == mediaTitle || *property == rawProperty) {
        original(widget, property);
        return;
    }

    // Keep station identity on the dispatching thread, without retaining widgets.
    const auto now = GetTickCount64();
    const bool preview = spotifyBatch && now - labelTime <= 100;
    original(widget, property);
    if (!preview) return;
    if (name == songTitle) {
        uint32_t style = 0;
        if (!read(widget + 0x12c, style)) return;
        offInBatch = style == radioOffStyle;
    }
    // Style supplies radio state only. Let the game's binding finish before
    // writing metadata in the original title and artist Text notifications.
    if (*property != textProperty || offInBatch ||
        receiverOff.load(std::memory_order_relaxed)) return;
    char value[textCapacity]{};
    if (!readMetadata(name == songTitle, value)) return;

    applyText(widget, value);
    if (*value && rawEquals(widget, value)) {
        if (name == songTitle) reportOnce(2, "[SpotifyMetadataPreview] Native title accepted GSMTC text.");
        else reportOnce(4, "[SpotifyMetadataPreview] Native artist accepted GSMTC text.");
    }
}

bool install(uintptr_t base) {
    constexpr uint8_t dispatch[]{0xff,0x90,0x68,0x01,0x00,0x00};
    constexpr uint8_t updater[]{0x56,0x48,0x83,0xec,0x30,0x8b,0x02,0x3d,0x31,0xca,0x44,0x68};
    constexpr uint8_t setter[]{0x56,0x48,0x83,0xec,0x20,0x48,0x89,0xce,0xe8,0x23,0x03,0,0};
    constexpr uint8_t styleLookup[]{0x48,0x89,0xce,0x8b,0x89,0x2c,0x01,0,0};
    if (!replacementStation || !matches(base + dispatchReturn - sizeof(dispatch), dispatch) ||
        !matches(base + updateRva, updater) || !matches(base + setterRva, setter) ||
        !matches(base + 0x669f9b, styleLookup)) return false;

    const uintptr_t slotAddress = base + textClass + 0x168;
    uintptr_t current = 0;
    if (!read(slotAddress, current) || current != base + updateRva) return false;
    auto* slot = reinterpret_cast<void* volatile*>(slotAddress);
    DWORD protection = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(slotAddress), sizeof(*slot), PAGE_READWRITE, &protection)) return false;

    gameBase = base;
    original = reinterpret_cast<Update>(current);
    setRaw = reinterpret_cast<SetRaw>(base + setterRva);
    void* expected = reinterpret_cast<void*>(current);
    const bool installed = InterlockedCompareExchangePointer(slot, reinterpret_cast<void*>(&update), expected) == expected;
    DWORD temporary = 0;
    VirtualProtect(reinterpret_cast<void*>(slotAddress), sizeof(*slot), protection, &temporary);
    if (installed) logLine("[SpotifyMetadataPreview] Native UIText update installed.");
    return installed;
}
}
