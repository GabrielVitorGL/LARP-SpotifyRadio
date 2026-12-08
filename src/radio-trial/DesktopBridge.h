#include <cstddef>
#include <string>

constexpr size_t textCapacity = 192;
struct DesktopBridge {
    uint32_t magic;
    volatile LONG active;
    volatile LONG64 tick;
    volatile LONG sequence;
    uint32_t titleSize, artistSize;
    volatile LONG pauseStatus;
    char title[textCapacity], artist[textCapacity];
};
static_assert(sizeof(DesktopBridge) == 416 && offsetof(DesktopBridge, title) == 32 &&
              offsetof(DesktopBridge, artist) == 224 && offsetof(DesktopBridge, pauseStatus) == 28);

HMODULE radioModule;

DesktopBridge* startDesktop() {
    wchar_t path[MAX_PATH]{};
    const DWORD length = GetModuleFileNameW(radioModule, path, MAX_PATH);
    if (!length || length >= MAX_PATH) return nullptr;
    const std::wstring modulePath(path, length);
    const auto slash = modulePath.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return nullptr;
    const auto folder = modulePath.substr(0, slash);
    const auto pid = std::to_wstring(GetCurrentProcessId());
    const auto name = L"Local\\LarpSpotifyRadio-" + pid;
    HANDLE mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                        sizeof(DesktopBridge), name.c_str());
    if (!mapping) return nullptr;
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(mapping);
        return nullptr;
    }

    auto* bridge = static_cast<DesktopBridge*>(MapViewOfFile(mapping, FILE_MAP_WRITE, 0, 0,
                                                              sizeof(DesktopBridge)));
    if (!bridge) {
        CloseHandle(mapping);
        return nullptr;
    }

    const auto executable = folder + L"\\SpotifyRadioMetadata.exe";
    auto command = L"\"" + executable + L"\" " + pid;
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    bridge->magic = 0x53505231;
    if (CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                       nullptr, folder.c_str(), &startup, &process)) {
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        // The native station and shared state both live until the game exits.
        return bridge;
    }

    char message[92]{};
    std::snprintf(message, sizeof(message), "[RadioTrial] Spotify helper start failed: Windows %lu.",
                  GetLastError());
    logLine(message);
    UnmapViewOfFile(bridge);
    CloseHandle(mapping);
    return nullptr;
}

void showNowPlaying(const DesktopBridge& bridge, LONG& previous) {
    const LONG sequence = bridge.sequence;
    if (!sequence || (sequence & 1) || sequence == previous) return;
    MemoryBarrier();
    const auto titleSize = bridge.titleSize, artistSize = bridge.artistSize;
    if (titleSize >= textCapacity || artistSize >= textCapacity) return;
    char title[textCapacity]{}, artist[textCapacity]{};
    std::memcpy(title, bridge.title, titleSize);
    std::memcpy(artist, bridge.artist, artistSize);
    MemoryBarrier();
    if (bridge.sequence != sequence) return;
    previous = sequence;
    if (!titleSize) return;

    char notice[420]{};
    std::snprintf(notice, sizeof(notice), "Spotify Radio | %s%s%s",
                  title, artistSize ? " - " : "", artist);
    showNotification(notice);
}
