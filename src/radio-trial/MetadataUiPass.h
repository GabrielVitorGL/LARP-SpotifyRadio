// The game supplies its live registry to the layout pass. Keep only slot
// numbers from property notifications and resolve them anew in that pass.
constexpr uintptr_t passRva = 0x530d5e0;
using LayoutPass = void (*)(uintptr_t);
LayoutPass originalPass = nullptr;
std::atomic<LONG> pendingSequence{0};

void queueTrackChange(const DesktopBridge& bridge, bool enabled) {
    static LONG lastSequence = 0;
    static bool wasEnabled = false;
    const bool stayedEnabled = enabled && wasEnabled;
    wasEnabled = enabled;
    if (!stayedEnabled) pendingSequence.store(0, std::memory_order_relaxed);

    const LONG sequence = bridge.sequence;
    if (!sequence || (sequence & 1) || sequence == lastSequence) return;
    const bool queued = stayedEnabled && lastSequence;
    char message[120]{};
    std::snprintf(message, sizeof(message), "[SpotifyMetadataDiag] Bridge seq=%ld selectedAndOn=%d layoutQueued=%d",
        sequence, enabled, queued);
    logLine(message);
    if (queued) pendingSequence.store(sequence, std::memory_order_release);
    lastSequence = sequence;
}

uintptr_t liveText(uintptr_t registry, uint32_t count, uint32_t index, uint32_t expectedName) {
    uintptr_t widget = 0, table = 0;
    uint32_t scope = 0, name = 0, actualIndex = 0;
    if (index >= count || !read(registry + index * sizeof(uintptr_t), widget) || !widget ||
        !read(widget, table) || table != gameBase + textClass ||
        !read(widget + 0x80, scope) || scope != screenId ||
        !read(widget + 0x134, name) || name != expectedName ||
        !read(widget + 0x130, actualIndex) || actualIndex != index) return 0;
    return widget;
}

void refreshTrack(uintptr_t context, LONG sequence) {
    traceUi(UiEvent::LayoutSeen, sequence, "native layout pass");
    uint32_t count = 0;
    uintptr_t registry = 0;
    if (!read(context + 0x12e4, count) || !read(context + 0x12e8, registry) || !registry) {
        traceUi(UiEvent::LayoutRegistry, sequence, "layout registry unavailable");
        return;
    }
    const auto label = liveText(registry, count, mediaIndex.load(std::memory_order_relaxed), mediaTitle);
    if (!label || !rawEquals(label, spotifyLabel, true)) {
        traceUi(UiEvent::LayoutLabel, sequence, label ? "layout label differs" : "layout label unresolved");
        return;
    }
    const auto title = liveText(registry, count, titleIndex.load(std::memory_order_relaxed), songTitle);
    const auto artist = liveText(registry, count, artistIndex.load(std::memory_order_relaxed), artistName);
    uint32_t style = 0;
    if (!title || !artist || !read(title + 0x12c, style) || style == radioOffStyle) {
        traceUi(UiEvent::LayoutWidgets, sequence, "layout missing text widgets or radio off");
        return;
    }

    char titleValue[textCapacity]{}, artistValue[textCapacity]{};
    if (!readMetadata(true, titleValue, sequence) || !readMetadata(false, artistValue, sequence)) {
        traceUi(UiEvent::LayoutMetadata, sequence, "layout bridge snapshot unavailable");
        return;
    }
    LONG expected = sequence;
    if (receiverOff.load(std::memory_order_relaxed) ||
        !pendingSequence.compare_exchange_strong(expected, 0, std::memory_order_acq_rel)) return;
    applyText(title, titleValue);
    applyText(artist, artistValue);
    char message[128]{};
    std::snprintf(message, sizeof(message), "[SpotifyMetadataPreview] Track change seq=%ld title=%d artist=%d.",
        sequence, rawEquals(title, titleValue), rawEquals(artist, artistValue));
    logLine(message);
}

void layoutPass(uintptr_t context) {
    originalPass(context);
    const LONG sequence = pendingSequence.load(std::memory_order_acquire);
    if (sequence && !settingText) refreshTrack(context, sequence);
}

bool installUiPass(uintptr_t base) {
    constexpr uint8_t prologue[]{0x56,0x57,0x53,0x48,0x83,0xec,0x20,0x8b};
    constexpr uint8_t callSite[]{0x48,0x89,0xf1,0xe8,0xe6,0x01,0x00,0x00};
    constexpr uint8_t tableRead[]{0x48,0x8b,0x86,0xe8,0x12,0x00,0x00,0x48,0x8b,0x0c,0xf8};
    const uintptr_t site = base + passRva;
    if (site % alignof(LONG64) || !matches(site, prologue) ||
        !matches(base + 0x530d3f2, callSite) || !matches(base + 0x530d61d, tableRead)) return false;

    const auto allocateNear = reinterpret_cast<decltype(&VirtualAlloc2)>(
        GetProcAddress(GetModuleHandleW(L"KernelBase.dll"), "VirtualAlloc2"));
    if (!allocateNear) return false;
    MEM_ADDRESS_REQUIREMENTS range{};
    range.LowestStartingAddress = reinterpret_cast<void*>((site - 0x70000000ull + 0xffffull) & ~0xffffull);
    range.HighestEndingAddress = reinterpret_cast<void*>((site + 0x70000000ull) | 0xffffull);
    MEM_EXTENDED_PARAMETER parameter{};
    parameter.Type = MemExtendedParameterAddressRequirements;
    parameter.Pointer = &range;
    constexpr size_t pageSize = 4096;
    auto* relay = static_cast<uint8_t*>(allocateNear(GetCurrentProcess(), nullptr, pageSize,
        MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE, &parameter, 1));
    if (!relay) return false;

    // RIP-relative indirect jumps preserve all registers at both entry points.
    constexpr uint8_t jump[]{0xff,0x25,0x00,0x00,0x00,0x00};
    constexpr size_t entrySize = 7;
    constexpr size_t trampolineOffset = 32;
    auto* trampoline = relay + trampolineOffset;
    const auto callback = reinterpret_cast<uintptr_t>(&layoutPass);
    const uintptr_t resume = site + entrySize;
    std::memcpy(relay, jump, sizeof(jump));
    std::memcpy(relay + sizeof(jump), &callback, sizeof(callback));
    std::memcpy(trampoline, prologue, entrySize);
    std::memcpy(trampoline + entrySize, jump, sizeof(jump));
    std::memcpy(trampoline + entrySize + sizeof(jump), &resume, sizeof(resume));
    DWORD protection = 0;
    if (!VirtualProtect(relay, pageSize, PAGE_EXECUTE_READ, &protection) ||
        !FlushInstructionCache(GetCurrentProcess(), relay, pageSize) ||
        !VirtualProtect(reinterpret_cast<void*>(site), sizeof(prologue), PAGE_EXECUTE_READWRITE, &protection)) {
        VirtualFree(relay, 0, MEM_RELEASE);
        return false;
    }

    originalPass = reinterpret_cast<LayoutPass>(trampoline);
    uint8_t redirected[]{0xe9,0,0,0,0,0x90,0x90,prologue[entrySize]};
    const auto delta = static_cast<LONG>(reinterpret_cast<intptr_t>(relay) - static_cast<intptr_t>(site + 5));
    std::memcpy(redirected + 1, &delta, sizeof(delta));
    LONG64 before = 0, after = 0;
    std::memcpy(&before, prologue, sizeof(before));
    std::memcpy(&after, redirected, sizeof(after));
    const bool installed = InterlockedCompareExchange64(
        reinterpret_cast<volatile LONG64*>(site), after, before) == before;
    DWORD unused = 0;
    VirtualProtect(reinterpret_cast<void*>(site), sizeof(prologue), protection, &unused);
    if (installed) {
        FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(site), sizeof(prologue));
        logLine("[SpotifyMetadataPreview] Track-change refresh installed.");
    } else {
        VirtualFree(relay, 0, MEM_RELEASE);
    }
    return installed;
}
