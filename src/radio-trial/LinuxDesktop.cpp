#include "DesktopState.h"

#include <array>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>

namespace {
std::wstring bridgeDirectory() {
    const auto size = GetEnvironmentVariableW(L"SPOTIFY_RADIO_LINUX_DIR", nullptr, 0);
    if (!size) return {};
    std::wstring path(size, L'\0');
    const auto length = GetEnvironmentVariableW(L"SPOTIFY_RADIO_LINUX_DIR", path.data(), size);
    if (!length || length >= size) return {};
    path.resize(length);
    return path + L"\\";
}

bool writePause(const std::wstring& directory, LONG status) {
    const auto temporary = directory + L"pause.tmp";
    FILE* file = nullptr;
    if (_wfopen_s(&file, temporary.c_str(), L"wb")) return false;
    const int written = std::fputc('0' + status, file);
    return !std::fclose(file) && written != EOF &&
        MoveFileExW(temporary.c_str(), (directory + L"pause").c_str(), MOVEFILE_REPLACE_EXISTING);
}

void readMetadata(const std::wstring& path, DesktopBridge& bridge, std::string& previous) {
    FILE* file = nullptr;
    if (_wfopen_s(&file, path.c_str(), L"rb")) return;
    std::array<char, 2 * textCapacity> bytes{};
    const auto size = std::fread(bytes.data(), 1, bytes.size(), file);
    std::fclose(file);
    const std::string_view metadata(bytes.data(), size);
    const auto separator = metadata.find('\0');
    if (separator >= textCapacity || metadata.size() - separator - 1 >= textCapacity ||
        metadata == previous) return;

    previous.assign(metadata);
    InterlockedIncrement(&bridge.sequence);
    bridge.titleSize = static_cast<uint32_t>(separator);
    bridge.artistSize = static_cast<uint32_t>(size - separator - 1);
    std::memcpy(bridge.title, bytes.data(), bridge.titleSize + 1);
    std::memcpy(bridge.artist, bytes.data() + separator + 1, bridge.artistSize);
    bridge.artist[bridge.artistSize] = '\0';
    InterlockedIncrement(&bridge.sequence);
}
}

int wmain(int argc, wchar_t** argv) {
    if (argc != 2) return 2;
    const auto directory = bridgeDirectory();
    if (directory.empty()) return 2;
    const auto pid = std::wcstoul(argv[1], nullptr, 10);
    const auto game = OpenProcess(SYNCHRONIZE, FALSE, pid);
    const auto name = L"Local\\LarpSpotifyRadio-" + std::to_wstring(pid);
    const auto mapping = OpenFileMappingW(FILE_MAP_WRITE, FALSE, name.c_str());
    auto* bridge = mapping ? static_cast<DesktopBridge*>(
        MapViewOfFile(mapping, FILE_MAP_WRITE, 0, 0, sizeof(DesktopBridge))) : nullptr;
    const bool valid = game && bridge && bridge->magic == 0x53505231;
    if (valid) {
        LONG previousPause = -1;
        std::string previousMetadata;
        const auto metadata = directory + L"metadata";
        while (WaitForSingleObject(game, 0) == WAIT_TIMEOUT) {
            const auto pause = InterlockedCompareExchange(&bridge->pauseStatus, 0, 0);
            if (pause != previousPause && writePause(directory, pause)) previousPause = pause;
            readMetadata(metadata, *bridge, previousMetadata);
            WaitForSingleObject(game, 100);
        }
    }
    if (bridge) UnmapViewOfFile(bridge);
    if (mapping) CloseHandle(mapping);
    if (game) CloseHandle(game);
    return valid ? 0 : 3;
}
