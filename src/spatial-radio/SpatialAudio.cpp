#include <windows.h>
#include <audioclient.h>
#include <audiopolicy.h>
#include <audioclientactivationparams.h>
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>
#include <xaudio2.h>
#include <wrl.h>
#include <cstdio>
#include <cmath>
#include <array>
#include <algorithm>
#include <vector>
#include <string_view>
#include <tlhelp32.h>
#include "SpatialMix.h"
#include "SpatialBridge.h"
#include "SpatialProcessor.h"

using Microsoft::WRL::ComPtr;
using Microsoft::WRL::RuntimeClass;
using Microsoft::WRL::RuntimeClassFlags;
using Microsoft::WRL::ClassicCom;

class Completion final : public RuntimeClass<RuntimeClassFlags<ClassicCom>,
    IActivateAudioInterfaceCompletionHandler, Microsoft::WRL::FtmBase> {
public:
    HANDLE event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HRESULT result = E_PENDING;
    ComPtr<IAudioClient> client;
    ~Completion() { if (event) CloseHandle(event); }
    HRESULT STDMETHODCALLTYPE ActivateCompleted(IActivateAudioInterfaceAsyncOperation* operation) override {
        ComPtr<IUnknown> device;
        HRESULT activation = E_FAIL;
        const HRESULT status = operation->GetActivateResult(&activation, &device);
        result = FAILED(status) ? status : activation;
        if (SUCCEEDED(result)) result = device.As(&client);
        SetEvent(event);
        return S_OK;
    }
};

bool checkMutedCapture(IAudioClient* capture, IMMDeviceEnumerator* devices, const wchar_t* sink = nullptr) {
    ComPtr<IMMDevice> endpoint;
    ComPtr<IAudioClient> render;
    const HRESULT endpointStatus = sink ? devices->GetDevice(sink, &endpoint)
                                        : devices->GetDefaultAudioEndpoint(eRender, eMultimedia, &endpoint);
    if (FAILED(endpointStatus) ||
        FAILED(endpoint->Activate(__uuidof(IAudioClient), CLSCTX_INPROC_SERVER, nullptr,
                                 reinterpret_cast<void**>(render.GetAddressOf())))) return false;
    WAVEFORMATEX format{WAVE_FORMAT_PCM, 2, 44100, 176400, 4, 16, 0};
    constexpr DWORD convert = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
    GUID session{};
    CoCreateGuid(&session);
    HRESULT status = render->Initialize(AUDCLNT_SHAREMODE_SHARED, convert, 2000000, 0, &format, &session);
    if (SUCCEEDED(status)) status = capture->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK,
                                                      2000000, 0, &format, nullptr);
    std::printf("PCM stream initialization=%08lx\n", status);
    if (FAILED(status)) return false;
    ComPtr<IAudioRenderClient> writer;
    ComPtr<IAudioCaptureClient> reader;
    ComPtr<ISimpleAudioVolume> volume;
    if (FAILED(render->GetService(IID_PPV_ARGS(&writer))) || FAILED(capture->GetService(IID_PPV_ARGS(&reader))) ||
        FAILED(render->GetService(IID_PPV_ARGS(&volume)))) return false;
    UINT32 capacity = 0;
    if (FAILED(render->GetBufferSize(&capacity)) || !capacity) return false;
    if (FAILED(capture->Start())) return false;
    if (FAILED(render->Start())) {
        capture->Stop();
        return false;
    }
    unsigned phase = 0;
    bool audibleCapture = false;
    constexpr BOOL muteStates[]{FALSE, TRUE};
    for (BOOL muted : muteStates) {
        if (sink && muted) break;
        double energy = 0;
        unsigned packets = 0;
        if (FAILED(volume->SetMute(muted, nullptr))) break;
        for (unsigned step=0; step<65; ++step) {
            UINT32 padding = 0;
            BYTE* data = nullptr;
            if (SUCCEEDED(render->GetCurrentPadding(&padding)) && padding <= capacity) {
                const auto queued = capacity-padding;
                if (queued && SUCCEEDED(writer->GetBuffer(queued, &data))) {
                    auto* pcm = reinterpret_cast<short*>(data);
                    for (UINT32 i=0; i<queued; ++i) {
                        const auto sample = static_cast<short>(64.0 * std::sin(phase++ * (6.283185307179586 / 100.0)));
                        pcm[2*i]=pcm[2*i+1]=sample;
                    }
                    writer->ReleaseBuffer(queued, 0);
                }
            }
            UINT32 frames = 0;
            while (SUCCEEDED(reader->GetNextPacketSize(&frames)) && frames) {
                DWORD flags = 0;
                if (FAILED(reader->GetBuffer(&data, &frames, &flags, nullptr, nullptr))) break;
                if (step >= 20) {
                    ++packets;
                    if (!(flags & AUDCLNT_BUFFERFLAGS_SILENT) && data) {
                        const auto* pcm = reinterpret_cast<const short*>(data);
                        for (UINT32 i=0;i<2*frames;++i) energy += double(pcm[i])*pcm[i];
                    }
                }
                if (FAILED(reader->ReleaseBuffer(frames))) break;
            }
            Sleep(10);
        }
        std::printf("Session muted=%d packets=%u captured energy=%.0f\n", muted, packets, energy);
        if (!muted) audibleCapture = packets && energy > 1000000.0;
    }
    render->Stop();
    capture->Stop();
    return audibleCapture;
}

DWORD spotifyParent(DWORD first, DWORD second) {
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return 0;
    std::vector<std::pair<DWORD, DWORD>> parents;
    PROCESSENTRY32W process{};
    process.dwSize = sizeof(process);
    for (BOOL more = Process32FirstW(snapshot, &process); more; more = Process32NextW(snapshot, &process)) {
        if (!_wcsicmp(process.szExeFile, L"Spotify.exe")) {
            parents.emplace_back(process.th32ProcessID, process.th32ParentProcessID);
        }
    }
    CloseHandle(snapshot);
    const auto root = [&](DWORD pid) {
        for (size_t depth = 0; depth < parents.size(); ++depth) {
            auto current = std::find_if(parents.begin(), parents.end(), [pid](const auto& entry) {
                return entry.first == pid;
            });
            if (current == parents.end()) return DWORD{0};
            auto parent = std::find_if(parents.begin(), parents.end(), [current](const auto& entry) {
                return entry.first == current->second;
            });
            if (parent == parents.end()) return pid;
            pid = parent->first;
        }
        return DWORD{0};
    };
    const DWORD rootPid = root(first);
    return rootPid == root(second) ? rootPid : 0;
}

DWORD spotifySession(IMMDevice* endpoint, HRESULT& failure) {
    ComPtr<IAudioSessionManager2> manager;
    ComPtr<IAudioSessionEnumerator> sessions;
    failure = endpoint->Activate(__uuidof(IAudioSessionManager2), CLSCTX_INPROC_SERVER, nullptr,
                                 reinterpret_cast<void**>(manager.GetAddressOf()));
    if (SUCCEEDED(failure)) failure = manager->GetSessionEnumerator(&sessions);
    if (FAILED(failure)) return 0xffffffff;
    int count = 0;
    failure = sessions->GetCount(&count);
    if (FAILED(failure)) return 0xffffffff;
    DWORD result = 0;
    for (int i = 0; i < count; ++i) {
        ComPtr<IAudioSessionControl> session;
        ComPtr<IAudioSessionControl2> process;
        DWORD pid = 0, size = MAX_PATH;
        wchar_t path[MAX_PATH]{};
        AudioSessionState state{};
        if (FAILED(sessions->GetSession(i, &session)) || FAILED(session->GetState(&state)) ||
            state != AudioSessionStateActive || FAILED(session.As(&process)) ||
            FAILED(process->GetProcessId(&pid)) || !pid) continue;
        const HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!handle) continue;
        const BOOL found = QueryFullProcessImageNameW(handle, 0, path, &size);
        CloseHandle(handle);
        if (!found) continue;
        const wchar_t* slash = wcsrchr(path, L'\\');
        if (slash && _wcsicmp(slash + 1, L"Spotify.exe") == 0) {
            result = result && result != pid ? spotifyParent(result, pid) : pid;
            if (!result) return 0xffffffff;
        }
    }
    return result;
}

#include "AudioRouting.h"

HRESULT openProcessCapture(DWORD pid, ComPtr<IAudioClient>& capture) {
    AUDIOCLIENT_ACTIVATION_PARAMS params{};
    params.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
    params.ProcessLoopbackParams = {pid, PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE};
    PROPVARIANT args{};
    args.vt = VT_BLOB;
    args.blob = {sizeof(params), reinterpret_cast<BYTE*>(&params)};
    auto completion = Microsoft::WRL::Make<Completion>();
    if (!completion || !completion->event) return E_OUTOFMEMORY;
    ComPtr<IActivateAudioInterfaceAsyncOperation> operation;
    HRESULT status = ActivateAudioInterfaceAsync(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, __uuidof(IAudioClient),
                                                  &args, completion.Get(), &operation);
    if (SUCCEEDED(status))
        status = WaitForSingleObject(completion->event, 5000) == WAIT_OBJECT_0 ? completion->result : E_ABORT;
    if (SUCCEEDED(status)) capture = completion->client;
    return status;
}

int checkSpotifyRoute(AudioRouting& routing, SpatialBridge* spatial, HANDLE game, int& previousStatus,
                      std::wstring& checkedSink, bool& sinkCaptures) {
    ComPtr<IMMDeviceEnumerator> devices;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&devices)))) return 1;
    const auto endpoints = routing.inspect(*devices.Get());
    if (!endpoints.sessionsComplete) {
        if (previousStatus != 4) std::printf("Spatial Spotify disabled: endpoint sessions could not be verified (%08lx).\n",
                                            endpoints.scanError);
        previousStatus = 4;
        return 3;
    }
    if (!routing.releaseIfDifferent(endpoints.sink)) return 3;
    if (endpoints.output.empty() || endpoints.sink.empty()) {
        if (previousStatus != 3)
            std::printf("Spatial Spotify disabled: no verified silent output. If Spotify is assigned to a separate "
                        "physically silent output, close LARP and run the audio setup step in README.txt.\n");
        previousStatus = 3;
        return 3;
    }
    if (endpoints.otherProcess || !endpoints.targetProcess) {
        if (endpoints.otherProcess && !endpoints.targetProcess && routing.autoRouting()) {
            if (checkedSink != endpoints.sink) {
                checkedSink = endpoints.sink;
                ComPtr<IAudioClient> capture;
                sinkCaptures = SUCCEEDED(openProcessCapture(GetCurrentProcessId(), capture)) &&
                    checkMutedCapture(capture.Get(), devices.Get(), endpoints.sink.c_str());
                if (!sinkCaptures) std::printf("Muted endpoint did not preserve process capture. Spotify route unchanged.\n");
            }
            const auto confirmed = routing.inspect(*devices.Get());
            if (sinkCaptures && confirmed.sessionsComplete && confirmed.sink == endpoints.sink &&
                confirmed.otherProcess == endpoints.otherProcess && !confirmed.targetProcess &&
                WaitForSingleObject(game, 0) == WAIT_TIMEOUT) {
                routing.redirect(endpoints.otherProcess, endpoints.sink);
            }
        }
        if (previousStatus != 2)
            std::printf("Waiting for an exclusive Spotify session on the silent endpoint.\n");
        previousStatus = 2;
        return 3;
    }
    const DWORD spotify = endpoints.targetProcess;
    previousStatus = 0;
    ComPtr<IXAudio2> audio;
    IXAudio2MasteringVoice* master = nullptr;
    HRESULT status = XAudio2Create(&audio);
    if (SUCCEEDED(status)) status = audio->CreateMasteringVoice(&master, 2, 44100, 0, endpoints.output.c_str());
    if (FAILED(status)) {
        std::printf("Could not open the main Windows output for XAudio2 (%08lx).\n", status);
        return 4;
    }
    WAVEFORMATEX format{WAVE_FORMAT_PCM, 2, 44100, 176400, 4, 16, 0};
    IXAudio2SourceVoice* source = nullptr;
    status = audio->CreateSourceVoice(&source, &format);
    unsigned captured = 0, submitted = 0;
    double energy = 0;
    if (SUCCEEDED(status)) {
        ComPtr<IAudioClient> capture;
        status = openProcessCapture(spotify, capture);
        ComPtr<IAudioCaptureClient> reader;
        if (SUCCEEDED(status)) status = capture->Initialize(AUDCLNT_SHAREMODE_SHARED,
            AUDCLNT_STREAMFLAGS_LOOPBACK, 2000000, 0, &format, nullptr);
        if (SUCCEEDED(status)) status = capture->GetService(IID_PPV_ARGS(&reader));
        if (SUCCEEDED(status)) status = capture->Start();
        if (SUCCEEDED(status)) status = source->Start();
        if (SUCCEEDED(status)) std::printf("Spatial Spotify active: verified alternate source and main Windows output.\n");
        std::array<std::array<short, 16384>, 4> buffers{};
        spotify_radio::StereoGain previous{};
        spotify_radio::SpatialProcessor processor(spatial ? spotify_radio::SpatialSettings::load()
                                                          : spotify_radio::SpatialSettings{});
        bool receiverMuted = false;
        const HANDLE spotifyProcess = OpenProcess(SYNCHRONIZE, FALSE, spotify);
        for (unsigned step = 0; SUCCEEDED(status) &&
             (game ? WaitForSingleObject(game, 0) == WAIT_TIMEOUT : step < 650); ++step) {
            const bool powerOff = spatial &&
                (InterlockedCompareExchange(&spatial->mode, 0, 0) & receiverOffMode) != 0;
            if (powerOff != receiverMuted) {
                source->SetVolume(powerOff ? 0.0f : 1.0f);
                receiverMuted = powerOff;
            }
            if (spotifyProcess && WaitForSingleObject(spotifyProcess, 0) != WAIT_TIMEOUT) break;
            if (step % 15 == 0) {
                const auto current = routing.inspect(*devices.Get());
                if (!current.sessionsComplete || current.sink != endpoints.sink || current.output != endpoints.output ||
                    current.targetProcess != spotify || current.otherProcess) status = E_ABORT;
                if (FAILED(status)) break;
            }
            UINT32 frames = 0;
            while (SUCCEEDED(reader->GetNextPacketSize(&frames)) && frames) {
                BYTE* data = nullptr;
                DWORD flags = 0;
                status = reader->GetBuffer(&data, &frames, &flags, nullptr, nullptr);
                if (FAILED(status)) break;
                ++captured;
                XAUDIO2_VOICE_STATE voice{};
                source->GetState(&voice, XAUDIO2_VOICE_NOSAMPLESPLAYED);
                auto& pcm = buffers[submitted % buffers.size()];
                if (voice.BuffersQueued < 3 && frames <= pcm.size()/2) {
                    const auto gain = spatial ? currentSpatial(*spatial) : spotify_radio::spatialGain(
                        {step < 325 ? -5.0f : 5.0f, 2, 0}, {}, {}, {1,0,0}, false, true);
                    const bool silent = !data || (flags & AUDCLNT_BUFFERFLAGS_SILENT);
                    const auto* input = reinterpret_cast<const short*>(data);
                    if (spatial) {
                        if (!processor.render(silent ? nullptr : input, pcm.data(), frames, gain,
                                              InterlockedCompareExchange(&spatial->mode, 0, 0))) {
                            reader->ReleaseBuffer(frames);
                            continue;
                        }
                    } else for (UINT32 frame = 0; frame < frames; ++frame) {
                        const float mono = silent ? 0.0f : (float(input[2*frame]) + input[2*frame+1]) * 0.5f;
                        energy += mono * mono;
                        const float mix = float(frame + 1) / frames;
                        const float left = previous.left + (gain.left - previous.left) * mix;
                        const float right = previous.right + (gain.right - previous.right) * mix;
                        pcm[2*frame] = static_cast<short>(mono * left * 0.15f);
                        pcm[2*frame+1] = static_cast<short>(mono * right * 0.15f);
                    }
                    previous = gain;
                    XAUDIO2_BUFFER buffer{};
                    buffer.AudioBytes = frames * 4;
                    buffer.pAudioData = reinterpret_cast<const BYTE*>(pcm.data());
                    if (SUCCEEDED(source->SubmitSourceBuffer(&buffer))) ++submitted;
                }
                reader->ReleaseBuffer(frames);
            }
            Sleep(10);
        }
        if (spotifyProcess) CloseHandle(spotifyProcess);
        if (capture) capture->Stop();
        source->DestroyVoice();
    }
    master->DestroyVoice();
    std::printf("Spotify WASAPI -> XAudio2: hr=%08lx capture=%u output=%u energy=%.0f\n",
                status, captured, submitted, energy);
    return SUCCEEDED(status) && submitted && (spatial || energy > 0) ? 0 : 5;
}

bool checkSpatialProcessor() {
    using namespace spotify_radio;
    const auto config = SpatialSettings::load();
    const auto left = spatialGain({-3, 0, 0}, {}, {}, {1, 0, 0}, false, true, config.range);
    const auto right = spatialGain({3, 0, 0}, {}, {}, {1, 0, 0}, false, true, config.range);
    const auto distant = spatialGain({config.range * 0.8f, 0, 0}, {}, {}, {1, 0, 0}, false, true, config.range);
    if (!(left.left > left.right && right.right > right.left && distant.right < right.right)) return false;
    if (spatialGain({config.range, 0, 0}, {}, {}, {1, 0, 0}, false, true, config.range).right != 0) return false;

    std::array<short, 882> input{}, output{};
    for (size_t i = 0; i < input.size(); i += 2) {
        input[i] = 32767;
        input[i + 1] = -32767;
    }
    auto stressSettings = config;
    stressSettings.interior = 2;
    stressSettings.radioVolume = 1;
    SpatialProcessor processor(stressSettings);
    if (processor.render(input.data(), output.data(), 441, {}, 1)) return false;
    if (!processor.render(input.data(), output.data(), 441, {1, 1}, 1) ||
        std::abs(output[0]) >= std::abs(output[880])) return false;
    for (int block = 0; block < 200; ++block) {
        if (!processor.render(input.data(), output.data(), 441, {1, 1}, 1)) return false;
        if (std::any_of(output.begin(), output.end(), [](short sample) { return std::abs(sample) > 30802; })) return false;
    }
    if (!(output[880] > 0 && output[881] < 0)) return false;
    for (int block = 0; block < 360; ++block) {
        if (!processor.render(input.data(), output.data(), 441, {}, 0)) return true;
    }
    return false;
}

int main(int argc, char** argv) {
    const auto directory = moduleDirectory();
    if (directory.empty()) return 1;
    const auto logPath = directory + L"SpotifySpatialAudio.log";
    FILE* output = nullptr;
    if (_wfreopen_s(&output, logPath.c_str(), L"w", stdout)) return 1;
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc == 2 && std::string_view(argv[1]) == "--self-test-spatial") {
        const bool verified = checkSpatialProcessor();
        std::printf("Spatial DSP: stereo direction, distance, peak limit and fade: %s\n", verified ? "PASS" : "FAIL");
        return verified ? 0 : 1;
    }
    if (FAILED(RoInitialize(RO_INIT_MULTITHREADED))) return 1;
    const auto ini = directory + L"SpotifyRadio.ini";
    if (argc == 2 && std::string_view(argv[1]) == "--probe-mixer") {
        ComPtr<IMMDeviceEnumerator> devices;
        ComPtr<IAudioClient> capture;
        if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
                                       IID_PPV_ARGS(&devices))) &&
            SUCCEEDED(openProcessCapture(GetCurrentProcessId(), capture))) checkMutedCapture(capture.Get(), devices.Get());
        capture.Reset();
        devices.Reset();
        RoUninitialize();
        return 0;
    }
    const auto option = argc == 2 ? std::string_view(argv[1]) : std::string_view{};
    if (option == "--probe-route" || option == "--list-endpoints" || option == "--confirm-silent-route") {
        int result = 1;
        {
            AudioRouting routing(ini.c_str(), false);
            ComPtr<IMMDeviceEnumerator> devices;
            if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
                                           IID_PPV_ARGS(&devices)))) {
                result = 0;
                if (option == "--list-endpoints") AudioRouting::listEndpoints(*devices.Get());
                else if (option == "--confirm-silent-route") {
                    result = routing.confirmAssignedRoute(*devices.Get(), ini.c_str()) ? 0 : 3;
                }
                else {
                    const auto endpoints = routing.inspect(*devices.Get());
                    std::printf("ManualRoute=%d Output=%d verifiedSilentEndpoint=%d SpotifyOnSink=%d otherSpotify=%d policyAvailable=%d renderDevices=%u sessionsComplete=%d scanError=%08lx\n",
                        !routing.autoRouting(), !endpoints.output.empty(), !endpoints.sink.empty(), endpoints.targetProcess != 0,
                        endpoints.otherProcess != 0, routing.activatePolicy(), endpoints.renderDevices, endpoints.sessionsComplete,
                        endpoints.scanError);
                }
            }
        }
        RoUninitialize();
        return result;
    }
    if (argc != 2) return 2;
    const auto pid = static_cast<DWORD>(std::strtoul(argv[1], nullptr, 10));
    const HANDLE game = OpenProcess(SYNCHRONIZE, FALSE, pid);
    wchar_t name[70]{};
    swprintf_s(name, L"Local\\LarpSpotifySpatial-%lu", pid);
    const HANDLE mapping = OpenFileMappingW(FILE_MAP_WRITE, FALSE, name);
    auto* spatial = mapping ? static_cast<SpatialBridge*>(MapViewOfFile(mapping, FILE_MAP_WRITE, 0, 0,
                                                                         sizeof(SpatialBridge))) : nullptr;
    if (game && spatial) {
        SetLastError(ERROR_SUCCESS);
        const HANDLE owner = CreateMutexW(nullptr, TRUE, L"Local\\LarpSpotifyAudioRouteOwner");
        if (owner && GetLastError() != ERROR_ALREADY_EXISTS) {
            AudioRouting routing(ini.c_str());
            int previousStatus = 0;
            std::wstring checkedSink;
            bool sinkCaptures = false;
            while (WaitForSingleObject(game, 0) == WAIT_TIMEOUT) {
                checkSpotifyRoute(routing, spatial, game, previousStatus, checkedSink, sinkCaptures);
                if (WaitForSingleObject(game, 2000) != WAIT_TIMEOUT) break;
            }
        }
        if (owner) CloseHandle(owner);
    }
    if (spatial) UnmapViewOfFile(spatial);
    if (mapping) CloseHandle(mapping);
    if (game) CloseHandle(game);
    const int result = (game && spatial) ? 0 : 3;
    RoUninitialize();
    return result;
}
