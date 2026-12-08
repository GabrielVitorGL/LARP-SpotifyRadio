#pragma once

inline void logMixFormat(IMMDeviceEnumerator& devices, const std::wstring& id, const char* label) {
    ComPtr<IMMDevice> endpoint;
    ComPtr<IAudioClient> client;
    WAVEFORMATEX* format = nullptr;
    if (SUCCEEDED(devices.GetDevice(id.c_str(), &endpoint)) &&
        SUCCEEDED(endpoint->Activate(__uuidof(IAudioClient), CLSCTX_INPROC_SERVER, nullptr,
            reinterpret_cast<void**>(client.GetAddressOf()))) &&
        SUCCEEDED(client->GetMixFormat(&format)) && format) {
        std::printf("[diag] %s_mix hz=%lu channels=%u bits=%u tag=%04x\n",
            label, format->nSamplesPerSec, format->nChannels, format->wBitsPerSample, format->wFormatTag);
    }
    CoTaskMemFree(format);
}

struct AudioDiagnostics {
    struct Counts {
        unsigned packets = 0, submitted = 0, silent = 0, discontinuities = 0;
        unsigned timestampErrors = 0, jumps = 0, queueEmpty = 0, queueMax = 0;
        unsigned quiet = 0, queueFull = 0, oversized = 0, submitErrors = 0, captureErrors = 0;
        UINT64 droppedFrames = 0, gapFrames = 0, maxLoopUs = 0, maxRouteUs = 0, maxBridgeMs = 0;
    } count;

    AudioDiagnostics() {
        LARGE_INTEGER value{};
        QueryPerformanceFrequency(&value);
        frequency = static_cast<UINT64>(value.QuadPart);
        start = previousLoop = lastReport = now();
        initialCpu = sampleCpu();
    }

    static UINT64 now() {
        LARGE_INTEGER value{};
        QueryPerformanceCounter(&value);
        return static_cast<UINT64>(value.QuadPart);
    }

    UINT64 micros(UINT64 elapsed) const { return frequency ? elapsed * 1000000 / frequency : 0; }

    void beginLoop(SpatialBridge* spatial) {
        const auto current = now();
        count.maxLoopUs = (std::max)(count.maxLoopUs, micros(current - previousLoop));
        previousLoop = current;
        if (spatial) {
            const auto tick = static_cast<ULONGLONG>(InterlockedCompareExchange64(&spatial->tick, 0, 0));
            if (tick) count.maxBridgeMs = (std::max)(count.maxBridgeMs, GetTickCount64() - tick);
        }
    }

    void packet(UINT64 position, UINT32 frames, DWORD flags) {
        ++count.packets;
        if (flags & AUDCLNT_BUFFERFLAGS_SILENT) ++count.silent;
        if (flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY) ++count.discontinuities;
        if (flags & AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR) {
            ++count.timestampErrors;
            havePosition = false;
            return;
        }
        if (havePosition && position != expectedPosition) {
            ++count.jumps;
            if (position > expectedPosition) count.gapFrames += position - expectedPosition;
        }
        expectedPosition = position + frames;
        havePosition = true;
    }

    void queued(UINT32 buffers, bool powerOff) {
        count.queueMax = (std::max)(count.queueMax, buffers);
        const auto current = now();
        if (hasOutput && !powerOff && !buffers && micros(current - lastOutput) < 250000) ++count.queueEmpty;
    }

    void accepted() {
        ++count.submitted;
        hasOutput = true;
        lastOutput = now();
    }

    void report(bool final = false) {
        const auto current = now();
        if (!final && micros(current - lastReport) < 5000000) return;
        SYSTEMTIME clock{};
        GetLocalTime(&clock);
        const auto cpu = sampleCpu();
        const UINT64 total = cpu.system - initialCpu.system;
        const auto elapsedUs = micros(current - lastReport);
        const double systemPercent = cpu.system >= initialCpu.system && cpu.idle >= initialCpu.idle &&
            total && cpu.idle - initialCpu.idle <= total ? 100.0 * (total - (cpu.idle - initialCpu.idle)) / total : -1.0;
        const double helperPercent = cpu.helper >= initialCpu.helper && elapsedUs
            ? 10.0 * (cpu.helper - initialCpu.helper) / elapsedUs : -1.0;
        std::printf("[diag %02u:%02u:%02u.%03u +%llu ms] "
            "packets=%u submitted=%u silent=%u discontinuity=%u timestampErrors=%u positionJumps=%u gapFrames=%llu "
            "queueEmpty=%u maxQueued=%u queueFull=%u oversized=%u droppedFrames=%llu intentionalQuiet=%u "
            "submitErrors=%u captureErrors=%u maxLoopUs=%llu maxRouteUs=%llu maxBridgeAgeMs=%llu "
            "systemCpuPct=%.1f helperCpuPctOfOneCore=%.1f\n",
            clock.wHour, clock.wMinute, clock.wSecond, clock.wMilliseconds, micros(current - start) / 1000,
            count.packets, count.submitted, count.silent, count.discontinuities, count.timestampErrors,
            count.jumps, count.gapFrames, count.queueEmpty, count.queueMax, count.queueFull,
            count.oversized, count.droppedFrames, count.quiet, count.submitErrors, count.captureErrors,
            count.maxLoopUs, count.maxRouteUs, count.maxBridgeMs, systemPercent, helperPercent);
        count = {};
        lastReport = current;
        initialCpu = cpu;
    }

private:
    struct CpuTimes { UINT64 system = 0, idle = 0, helper = 0; };

    static CpuTimes sampleCpu() {
        const auto ticks = [](FILETIME x) {
            return (static_cast<UINT64>(x.dwHighDateTime) << 32) | x.dwLowDateTime;
        };
        CpuTimes sample;
        FILETIME idle{}, kernel{}, user{}, created{}, exited{};
        if (GetSystemTimes(&idle, &kernel, &user)) {
            sample.system = ticks(kernel) + ticks(user);
            sample.idle = ticks(idle);
        }
        if (GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) {
            sample.helper = ticks(kernel) + ticks(user);
        }
        return sample;
    }

    CpuTimes initialCpu;
    UINT64 frequency = 0, start = 0, lastReport = 0, previousLoop = 0;
    UINT64 expectedPosition = 0, lastOutput = 0;
    bool havePosition = false, hasOutput = false;
};
