#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <windows.h>
#include <initguid.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>
#include <propsys.h>
#include <ksmedia.h>
#include <avrt.h>

#include "ds5_pcm.h"

#include <stdlib.h>

struct DS5PCM {
    HANDLE stop;
    HANDLE changed;
    HANDLE thread;
    SRWLOCK target_lock;
    GUID container;
    int has_target;
    volatile LONG ready;
    volatile LONG enabled;
    DS5PCMRender render;
    void *context;
};

static int matches_container(IMMDevice *device, const GUID *container)
{
    IPropertyStore *properties = NULL;
    if (FAILED(IMMDevice_OpenPropertyStore(device, STGM_READ, &properties)))
        return 0;
    PROPVARIANT value;
    PropVariantInit(&value);
    int match = SUCCEEDED(IPropertyStore_GetValue(properties, &PKEY_Device_ContainerId, &value)) &&
                value.vt == VT_CLSID && value.puuid && IsEqualGUID(value.puuid, container);
    PropVariantClear(&value);
    IPropertyStore_Release(properties);
    return match;
}

static const GUID float_subtype = {
    0x00000003, 0x0000, 0x0010, {0x80, 0, 0, 0xaa, 0, 0x38, 0x9b, 0x71}
};

static int is_quad_float(const WAVEFORMATEX *format)
{
    if (format->wFormatTag != WAVE_FORMAT_EXTENSIBLE ||
        format->cbSize < sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX))
        return 0;
    const WAVEFORMATEXTENSIBLE *ext = (const WAVEFORMATEXTENSIBLE *)format;
    return format->nChannels == DS5_PCM_CHANNELS &&
           format->nSamplesPerSec == DS5_PCM_RATE &&
           format->wBitsPerSample == 32 && format->nBlockAlign == 16 &&
           ext->Samples.wValidBitsPerSample == 32 &&
           ext->dwChannelMask == KSAUDIO_SPEAKER_QUAD &&
           IsEqualGUID(&ext->SubFormat, &float_subtype);
}

static IAudioClient *open_stream(IMMDeviceEnumerator *enumerator,
                                 const GUID *container, HANDLE samples)
{
    IMMDeviceCollection *endpoints = NULL;
    IAudioClient *stream = NULL;
    if (FAILED(IMMDeviceEnumerator_EnumAudioEndpoints(
            enumerator, eRender, DEVICE_STATE_ACTIVE, &endpoints)))
        return NULL;
    UINT count = 0;
    IMMDeviceCollection_GetCount(endpoints, &count);
    for (UINT i = 0; i < count && !stream; i++) {
        IMMDevice *device = NULL;
        IAudioClient *client = NULL;
        WAVEFORMATEX *format = NULL;
        if (FAILED(IMMDeviceCollection_Item(endpoints, i, &device)))
            continue;
        if (matches_container(device, container) &&
            SUCCEEDED(IMMDevice_Activate(device, &IID_IAudioClient, CLSCTX_ALL,
                                         NULL, (void **)&client)) &&
            SUCCEEDED(IAudioClient_GetMixFormat(client, &format)) &&
            is_quad_float(format) &&
            SUCCEEDED(IAudioClient_Initialize(client, AUDCLNT_SHAREMODE_SHARED,
                        AUDCLNT_STREAMFLAGS_EVENTCALLBACK, 200000, 0, format, NULL)) &&
            SUCCEEDED(IAudioClient_SetEventHandle(client, samples))) {
            stream = client;
        }
        CoTaskMemFree(format);
        if (client && client != stream)
            IAudioClient_Release(client);
        IMMDevice_Release(device);
    }
    IMMDeviceCollection_Release(endpoints);
    return stream;
}

static void render_stream(DS5PCM *pcm, IAudioClient *client, HANDLE samples,
                          LARGE_INTEGER frequency)
{
    IAudioRenderClient *output = NULL;
    UINT32 capacity = 0;
    if (FAILED(IAudioClient_GetBufferSize(client, &capacity)) || !capacity ||
        FAILED(IAudioClient_GetService(client, &IID_IAudioRenderClient, (void **)&output)))
        return;

    BYTE *data = NULL;
    HRESULT hr = IAudioRenderClient_GetBuffer(output, capacity, &data);
    if (SUCCEEDED(hr))
        hr = IAudioRenderClient_ReleaseBuffer(output, capacity, AUDCLNT_BUFFERFLAGS_SILENT);
    if (SUCCEEDED(hr))
        hr = IAudioClient_Start(client);
    if (FAILED(hr)) {
        IAudioRenderClient_Release(output);
        return;
    }

    DWORD task_index = 0;
    HANDLE mmcss = AvSetMmThreadCharacteristicsW(L"Pro Audio", &task_index);
    InterlockedExchange(&pcm->ready, 1);
    HANDLE waits[] = {pcm->stop, pcm->changed, samples};
    uint64_t next_us = 0;
    while (WaitForMultipleObjects(3, waits, FALSE, 200) == WAIT_OBJECT_0 + 2) {
        UINT32 queued = 0;
        if (FAILED(IAudioClient_GetCurrentPadding(client, &queued)) || queued > capacity)
            break;
        UINT32 frames = capacity - queued;
        if (!frames)
            continue;
        if (FAILED(IAudioRenderClient_GetBuffer(output, frames, &data)))
            break;
        DWORD flags = AUDCLNT_BUFFERFLAGS_SILENT;
        if (InterlockedCompareExchange(&pcm->enabled, 0, 0)) {
            LARGE_INTEGER stamp;
            QueryPerformanceCounter(&stamp);
            uint64_t now_us = (uint64_t)((long double)stamp.QuadPart * 1000000.0L /
                                         (long double)frequency.QuadPart);
            if (!queued || !next_us)
                next_us = now_us;
            pcm->render(pcm->context, next_us, (float *)data, frames);
            next_us += (uint64_t)frames * 1000000u / DS5_PCM_RATE;
            if (InterlockedCompareExchange(&pcm->enabled, 0, 0))
                flags = 0;
        } else {
            next_us = 0;
        }
        if (FAILED(IAudioRenderClient_ReleaseBuffer(output, frames, flags)))
            break;
    }
    InterlockedExchange(&pcm->ready, 0);
    InterlockedExchange(&pcm->enabled, 0);
    IAudioClient_Stop(client);
    if (mmcss)
        AvRevertMmThreadCharacteristics(mmcss);
    IAudioRenderClient_Release(output);
}

static DWORD WINAPI pcm_thread(LPVOID parameter)
{
    DS5PCM *pcm = parameter;
    if (FAILED(CoInitializeEx(NULL, COINIT_MULTITHREADED)))
        return 0;
    IMMDeviceEnumerator *enumerator = NULL;
    HANDLE samples = CreateEventW(NULL, FALSE, FALSE, NULL);
    LARGE_INTEGER frequency;
    QueryPerformanceFrequency(&frequency);
    HRESULT hr = CoCreateInstance(&CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL,
                                  &IID_IMMDeviceEnumerator, (void **)&enumerator);
    HANDLE waits[] = {pcm->stop, pcm->changed};
    DWORD timeout = 0;
    while (samples && SUCCEEDED(hr) &&
           WaitForMultipleObjects(2, waits, FALSE, timeout) != WAIT_OBJECT_0) {
        AcquireSRWLockShared(&pcm->target_lock);
        GUID container = pcm->container;
        int has_target = pcm->has_target;
        ReleaseSRWLockShared(&pcm->target_lock);
        timeout = has_target ? 1000 : INFINITE;
        if (!has_target)
            continue;
        ResetEvent(samples);
        IAudioClient *client = open_stream(enumerator, &container, samples);
        if (client) {
            render_stream(pcm, client, samples, frequency);
            IAudioClient_Release(client);
            /* A target change can also end the stream after the event was consumed. */
            AcquireSRWLockShared(&pcm->target_lock);
            if (!pcm->has_target || !IsEqualGUID(&container, &pcm->container))
                timeout = 0;
            ReleaseSRWLockShared(&pcm->target_lock);
        }
    }
    if (samples)
        CloseHandle(samples);
    if (enumerator)
        IMMDeviceEnumerator_Release(enumerator);
    CoUninitialize();
    return 0;
}

DS5PCM *ds5_pcm_create(DS5PCMRender render, void *context)
{
    DS5PCM *pcm = calloc(1, sizeof *pcm);
    if (!pcm)
        return NULL;
    InitializeSRWLock(&pcm->target_lock);
    pcm->render = render;
    pcm->context = context;
    pcm->stop = CreateEventW(NULL, TRUE, FALSE, NULL);
    pcm->changed = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (pcm->stop && pcm->changed)
        pcm->thread = CreateThread(NULL, 0, pcm_thread, pcm, 0, NULL);
    if (!pcm->thread) {
        ds5_pcm_destroy(pcm);
        return NULL;
    }
    return pcm;
}

void ds5_pcm_destroy(DS5PCM *pcm)
{
    if (!pcm)
        return;
    if (pcm->thread) {
        SetEvent(pcm->stop);
        WaitForSingleObject(pcm->thread, INFINITE);
        CloseHandle(pcm->thread);
    }
    if (pcm->changed)
        CloseHandle(pcm->changed);
    if (pcm->stop)
        CloseHandle(pcm->stop);
    free(pcm);
}

void ds5_pcm_set_device(DS5PCM *pcm, const GUID *container)
{
    if (!pcm)
        return;
    AcquireSRWLockExclusive(&pcm->target_lock);
    pcm->has_target = container != NULL;
    if (container)
        pcm->container = *container;
    InterlockedExchange(&pcm->ready, 0);
    InterlockedExchange(&pcm->enabled, 0);
    SetEvent(pcm->changed);
    ReleaseSRWLockExclusive(&pcm->target_lock);
}

int ds5_pcm_ready(DS5PCM *pcm)
{
    return pcm && InterlockedCompareExchange(&pcm->ready, 0, 0);
}

void ds5_pcm_enable(DS5PCM *pcm, int enabled)
{
    if (pcm)
        InterlockedExchange(&pcm->enabled, enabled != 0);
}