#pragma once
#include <windows.h>
#include <cstdint>
#include <cstddef>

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

