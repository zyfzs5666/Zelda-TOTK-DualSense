#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <windows.h>
#include <initguid.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <ksmedia.h>

#include "ds5_audio.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

struct DS5Audio {
    DS5Controller *controller;
    HANDLE stop;
    HANDLE thread;
    volatile LONG available;
    volatile LONG level_milli;
    volatile LONG gameplay;
    volatile LONG landing_milli;
    volatile LONG landing_until_lo;
    volatile LONG landing_until_hi;
};

static float clamp01(float v)
{
    return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
}

enum { GAME_AUDIO_HISTORY = 40, GAME_AUDIO_FOOT_WINDOW_MS = 26 };
typedef struct {
    uint64_t time;
    float low, mid, high;
} GameAudioFrame;

static struct {
    SRWLOCK lock;
    GameAudioFrame frames[GAME_AUDIO_HISTORY];
    unsigned next;
    unsigned rate;
    float low, middle, dc;
    float baseline[3];
    uint64_t latest;
} game_audio = {.lock = SRWLOCK_INIT};

uint64_t ds5_audio_clock_ms(void)
{
    LARGE_INTEGER counter, frequency;
    QueryPerformanceCounter(&counter);
    QueryPerformanceFrequency(&frequency);
    return (uint64_t)(counter.QuadPart / frequency.QuadPart) * 1000u +
           (uint64_t)(counter.QuadPart % frequency.QuadPart) * 1000u / frequency.QuadPart;
}

void ds5_audio_game_block(const void *data, unsigned frames, unsigned channels,
                          unsigned rate, int float32)
{
    if (!data || !frames || frames > rate / 12 || !channels || channels > 8 ||
        rate < 22050 || rate > 192000 || !TryAcquireSRWLockExclusive(&game_audio.lock))
        return;

    const uint64_t now = ds5_audio_clock_ms();
    if (game_audio.rate != rate || now - game_audio.latest > 500) {
        memset(game_audio.frames, 0, sizeof game_audio.frames);
        memset(game_audio.baseline, 0, sizeof game_audio.baseline);
        game_audio.low = game_audio.middle = game_audio.dc = 0.0f;
        game_audio.rate = rate;
    }
    const float hp = 140.0f / (rate + 140.0f);
    const float lo = 1131.0f / (rate + 1131.0f);
    const float hi = 7540.0f / (rate + 7540.0f);
    const unsigned block = rate / 200;
    for (unsigned first = 0; first < frames; first += block) {
        unsigned end = first + block < frames ? first + block : frames;
        float energy[3] = {0};
        for (unsigned i = first; i < end; ++i) {
            unsigned sample = i * channels;
            float left = float32 ? ((const float *)data)[sample] :
                                    ((const int16_t *)data)[sample] / 32768.0f;
            float value = left;
            if (channels >= 2) {
                float right = float32 ? ((const float *)data)[sample + 1] :
                                         ((const int16_t *)data)[sample + 1] / 32768.0f;
                value = (left + right) * 0.5f;
            }
            if (!isfinite(value))
                value = 0.0f;
            game_audio.dc += hp * (value - game_audio.dc);
            value -= game_audio.dc;
            game_audio.low += lo * (value - game_audio.low);
            game_audio.middle += hi * (value - game_audio.middle);
            float mid = game_audio.middle - game_audio.low;
            float high = value - game_audio.middle;
            energy[0] += game_audio.low * game_audio.low;
            energy[1] += mid * mid;
            energy[2] += high * high;
        }
        float excess[3];
        for (unsigned band = 0; band < 3; ++band) {
            float rms = sqrtf(energy[band] / (end - first));
            float baseline = game_audio.baseline[band];
            excess[band] = fmaxf(0.0f, rms - 1.15f * baseline);
            game_audio.baseline[band] += (rms - baseline) * 0.035f;
        }
        const uint64_t lag = (uint64_t)(frames - end) * 1000 / rate;
        game_audio.frames[game_audio.next] = (GameAudioFrame){
            now >= lag ? now - lag : 0, excess[0], excess[1], excess[2]
        };
        game_audio.next = (game_audio.next + 1) % GAME_AUDIO_HISTORY;
    }
    game_audio.latest = now;
    ReleaseSRWLockExclusive(&game_audio.lock);
}

int ds5_audio_game_recent(uint64_t now)
{
    AcquireSRWLockShared(&game_audio.lock);
    uint64_t latest = game_audio.latest;
    ReleaseSRWLockShared(&game_audio.lock);
    return latest && (latest >= now || now - latest < 150);
}

int ds5_audio_contact_features(uint64_t contact, DS5FootAudio *audio)
{
    float peak = 0.0f, sound = 0.0f, peak_weight = 0.0f;
    float peak_brightness = 0.0f;
    unsigned count = 0;
    AcquireSRWLockShared(&game_audio.lock);
    for (unsigned i = 0; i < GAME_AUDIO_HISTORY; ++i) {
        const GameAudioFrame *frame = &game_audio.frames[i];
        if (!frame->time || frame->time + 18 < contact ||
            frame->time > contact + GAME_AUDIO_FOOT_WINDOW_MS)
            continue;
        float energy = frame->low + frame->mid + frame->high;
        const float delta = frame->time >= contact ? (float)(frame->time - contact) :
                                                      (float)(contact - frame->time);
        float weight = 1.0f - 0.45f * delta / GAME_AUDIO_FOOT_WINDOW_MS;
        sound += energy;
        ++count;
        if (energy * weight > peak_weight) {
            peak_weight = energy * weight;
            peak = energy;
            peak_brightness = (0.50f * frame->mid + frame->high) / energy;
        }
    }
    ReleaseSRWLockShared(&game_audio.lock);
    if (!count || peak < 0.0040f)
        return 0;
    audio->impact = clamp01(peak * 15.0f);
    audio->brightness = clamp01(peak_brightness * 1.45f);
    audio->sustain = clamp01((sound / (count * peak) - 0.15f) * 1.7f);
    return 1;
}


static float sample_at(const BYTE *data, UINT frames, UINT channels, UINT bits,
                       WORD tag, UINT frame, UINT channel)
{
    (void)frames;
    UINT index = frame * channels + channel;
    if (tag == WAVE_FORMAT_IEEE_FLOAT || bits == 32) {
        float v;
        memcpy(&v, data + (size_t)index * 4, sizeof v);
        return v;
    }
    if (bits == 16) {
        int16_t v;
        memcpy(&v, data + (size_t)index * 2, sizeof v);
        return v / 32768.0f;
    }
    if (bits == 24) {
        const BYTE *p = data + (size_t)index * 3;
        int32_t v = (int32_t)((uint32_t)p[0] << 8 | (uint32_t)p[1] << 16 |
                              (uint32_t)p[2] << 24) >> 8;
        return v / 8388608.0f;
    }
    if (bits == 32) {
        int32_t v;
        memcpy(&v, data + (size_t)index * 4, sizeof v);
        return (float)((double)v / 2147483648.0);
    }
    return 0.0f;
}

static int endpoint_changed(IMMDeviceEnumerator *enumerator, IMMDevice *current)
{
    IMMDevice *selected = NULL;
    LPWSTR before = NULL, after = NULL;
    int changed = FAILED(IMMDeviceEnumerator_GetDefaultAudioEndpoint(
                      enumerator, eRender, eMultimedia, &selected)) ||
                  FAILED(IMMDevice_GetId(current, &before)) ||
                  FAILED(IMMDevice_GetId(selected, &after)) ||
                  wcscmp(before, after) != 0;
    CoTaskMemFree(before);
    CoTaskMemFree(after);
    if (selected)
        IMMDevice_Release(selected);
    return changed;
}

static void capture_endpoint(DS5Audio *audio, IMMDeviceEnumerator *enumerator)
{
    IMMDevice *device = NULL;
    IAudioClient *client = NULL;
    IAudioCaptureClient *capture = NULL;
    WAVEFORMATEX *format = NULL;
    HANDLE samples = NULL;
    int started = 0;
    HRESULT hr = IMMDeviceEnumerator_GetDefaultAudioEndpoint(
        enumerator, eRender, eMultimedia, &device);
    if (SUCCEEDED(hr))
        hr = IMMDevice_Activate(device, &IID_IAudioClient, CLSCTX_ALL, NULL,
                                (void **)&client);
    if (SUCCEEDED(hr))
        hr = IAudioClient_GetMixFormat(client, &format);
    if (SUCCEEDED(hr)) {
        samples = CreateEventW(NULL, FALSE, FALSE, NULL);
        DWORD flags = AUDCLNT_STREAMFLAGS_LOOPBACK |
                      AUDCLNT_STREAMFLAGS_EVENTCALLBACK;
        hr = IAudioClient_Initialize(client, AUDCLNT_SHAREMODE_SHARED, flags,
                                    2000000, 0, format, NULL);
        if (FAILED(hr)) {
            flags = AUDCLNT_STREAMFLAGS_LOOPBACK;
            hr = IAudioClient_Initialize(client, AUDCLNT_SHAREMODE_SHARED, flags,
                                        2000000, 0, format, NULL);
        }
        if (SUCCEEDED(hr) && samples)
            IAudioClient_SetEventHandle(client, samples);
    }
    if (SUCCEEDED(hr))
        hr = IAudioClient_GetService(client, &IID_IAudioCaptureClient,
                                     (void **)&capture);
    if (SUCCEEDED(hr))
        hr = IAudioClient_Start(client);
    if (SUCCEEDED(hr)) {
        InterlockedExchange(&audio->available, 1);
        started = 1;
    }

    UINT channels = format ? format->nChannels : 2;
    /* In the quad layout, front channels carry game audio and rear
       channels may carry this project's own haptic output. */
    UINT capture_channels = channels;
    if (channels == 4 && format->wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
        format->cbSize >= sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX) &&
        ((const WAVEFORMATEXTENSIBLE *)format)->dwChannelMask == KSAUDIO_SPEAKER_QUAD)
        capture_channels = 2;
    UINT bits = format ? format->wBitsPerSample : 32;
    UINT rate = format ? format->nSamplesPerSec : 48000;
    WORD tag = format ? format->wFormatTag : WAVE_FORMAT_IEEE_FLOAT;
    float alpha = 1.0f - expf(-2.0f * 3.14159265f * 120.0f / rate);
    float low_state[2] = {0, 0};
    float slow_low = 0.0f, slow_high = 0.0f, envelope = 0.0f;
    uint64_t last_send = 0;
    uint64_t check_default_at = GetTickCount64() + 1000;
    while (started && SUCCEEDED(hr)) {
        if (WaitForSingleObject(audio->stop, 8) == WAIT_OBJECT_0)
            break;
        uint64_t tick = GetTickCount64();
        if (tick >= check_default_at) {
            if (endpoint_changed(enumerator, device))
                break;
            check_default_at = tick + 1000;
        }
        if (samples)
            WaitForSingleObject(samples, 0);
        UINT32 packet = 0;
        while (SUCCEEDED(hr = IAudioCaptureClient_GetNextPacketSize(capture, &packet)) &&
               packet) {
            BYTE *data = NULL;
            UINT32 frames = 0;
            DWORD flags = 0;
            hr = IAudioCaptureClient_GetBuffer(capture, &data, &frames, &flags, NULL, NULL);
            if (FAILED(hr))
                break;
            if (frames) {
                float low_energy = 0.0f, high_energy = 0.0f;
                UINT count = frames > 2048 ? 2048 : frames;
                if (flags & AUDCLNT_BUFFERFLAGS_SILENT) {
                    for (int ch = 0; ch < 2; ch++)
                        low_state[ch] *= 0.92f;
                } else {
                    for (UINT i = 0; i < count; i++) {
                        float mono = 0.0f, left = 0.0f, right = 0.0f;
                        UINT ch = capture_channels ? capture_channels : 1;
                        for (UINT k = 0; k < ch; k++) {
                            float s = sample_at(data, frames, channels, bits, tag, i, k);
                            mono += s;
                            if (k == 0) left = s;
                            if (k == 1) right = s;
                        }
                        mono /= ch;
                        low_state[0] += alpha * (left - low_state[0]);
                        low_state[1] += alpha * (right - low_state[1]);
                        float low = (low_state[0] + low_state[1]) * 0.5f;
                        float high = mono - low;
                        low_energy += low * low;
                        high_energy += high * high;
                    }
                }
                float low_rms = sqrtf(low_energy / (float)(count ? count : 1));
                float high_rms = sqrtf(high_energy / (float)(count ? count : 1));
                slow_low += (low_rms - slow_low) * 0.025f;
                slow_high += (high_rms - slow_high) * 0.04f;
                float onset = fmaxf(0.0f, low_rms - slow_low * 1.35f - 0.0015f);
                float detail = fmaxf(0.0f, high_rms - slow_high * 1.25f - 0.0025f);
                float low_amp = clamp01(powf(onset * 7.0f, 0.62f));
                float high_amp = clamp01(powf(detail * 6.0f, 0.55f));
                envelope = fmaxf(low_amp, high_amp);
                InterlockedExchange(&audio->level_milli, (LONG)(envelope * 1000));
                uint64_t now = GetTickCount64();
                uint64_t landing_until =
                    ((uint64_t)(uint32_t)InterlockedCompareExchange(
                         &audio->landing_until_hi, 0, 0) << 32) |
                    (uint32_t)InterlockedCompareExchange(&audio->landing_until_lo, 0, 0);
                float landing = now < landing_until
                                    ? InterlockedCompareExchange(&audio->landing_milli, 0, 0) / 1000.0f
                                    : 0.0f;
                int active = landing > 0.0f
                                 ? (low_amp > 0.018f || high_amp > 0.018f)
                                 : (low_amp > 0.105f || high_amp > 0.20f);
                if (InterlockedCompareExchange(&audio->gameplay, 0, 0) && active &&
                    now - last_send >= 22) {
                    float scale = landing > 0.0f ? landing : 1.0f;
                    ds5_controller_audio_haptic(audio->controller,
                                                fminf(1.0f, low_amp * 1.10f * scale),
                                                fminf(1.0f, high_amp * 0.85f * scale),
                                                55u + (uint32_t)(low_amp * 85.0f * scale));
                    last_send = now;
                }
            }
            hr = IAudioCaptureClient_ReleaseBuffer(capture, frames);
            if (FAILED(hr))
                break;
        }
    }

    if (client && started)
        IAudioClient_Stop(client);
    if (capture)
        IAudioCaptureClient_Release(capture);
    if (client)
        IAudioClient_Release(client);
    if (format)
        CoTaskMemFree(format);
    if (samples)
        CloseHandle(samples);
    if (device)
        IMMDevice_Release(device);
    InterlockedExchange(&audio->available, 0);
    InterlockedExchange(&audio->level_milli, 0);
}

static DWORD WINAPI audio_thread(LPVOID parameter)
{
    DS5Audio *audio = parameter;
    if (FAILED(CoInitializeEx(NULL, COINIT_MULTITHREADED)))
        return 0;
    IMMDeviceEnumerator *enumerator = NULL;
    if (SUCCEEDED(CoCreateInstance(&CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL,
                                   &IID_IMMDeviceEnumerator, (void **)&enumerator))) {
        do {
            capture_endpoint(audio, enumerator);
        } while (WaitForSingleObject(audio->stop, 1000) == WAIT_TIMEOUT);
        IMMDeviceEnumerator_Release(enumerator);
    }
    CoUninitialize();
    return 0;
}

DS5Audio *ds5_audio_create(DS5Controller *controller)
{
    if (!controller)
        return NULL;
    DS5Audio *audio = calloc(1, sizeof *audio);
    if (!audio)
        return NULL;
    audio->controller = controller;
    audio->stop = CreateEventW(NULL, TRUE, FALSE, NULL);
    InterlockedExchange(&audio->level_milli, 0);
    if (!audio->stop) {
        free(audio);
        return NULL;
    }
    audio->thread = CreateThread(NULL, 0, audio_thread, audio, 0, NULL);
    if (!audio->thread) {
        CloseHandle(audio->stop);
        free(audio);
        return NULL;
    }
    return audio;
}

void ds5_audio_destroy(DS5Audio *audio)
{
    if (!audio)
        return;
    SetEvent(audio->stop);
    WaitForSingleObject(audio->thread, INFINITE);
    CloseHandle(audio->thread);
    CloseHandle(audio->stop);
    free(audio);
}

int ds5_audio_available(DS5Audio *audio)
{
    return audio ? InterlockedCompareExchange(&audio->available, 0, 0) : 0;
}

float ds5_audio_level(DS5Audio *audio)
{
    return audio ? InterlockedCompareExchange(&audio->level_milli, 0, 0) / 1000.0f : 0;
}

void ds5_audio_set_gameplay(DS5Audio *audio, int gameplay)
{
    if (audio)
        InterlockedExchange(&audio->gameplay, gameplay != 0);
}

void ds5_audio_set_landing_boost(DS5Audio *audio, float boost, uint32_t millis)
{
    if (!audio)
        return;
    uint64_t until = GetTickCount64() + millis;
    InterlockedExchange(&audio->landing_milli,
                        (LONG)(fmaxf(0.0f, fminf(2.0f, boost)) * 1000.0f));
    InterlockedExchange(&audio->landing_until_hi, (LONG)(until >> 32));
    InterlockedExchange(&audio->landing_until_lo, (LONG)(uint32_t)until);
}
