#include "ds5_ipc.h"

#include <stdlib.h>
#include <string.h>

#define DS5_IPC_MAP L"Local\\TotKDualSenseHapticsV4"
#define DS5_IPC_MUTEX L"Local\\TotKDualSenseHapticsMutexV4"
#define DS5_IPC_EVENT L"Local\\TotKDualSenseHapticsEventV4"

DS5IPC *ds5_ipc_create_server(HANDLE *mutex, HANDLE *wake_event)
{
    HANDLE map = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0,
                                    sizeof(DS5IPC), DS5_IPC_MAP);
    if (!map)
        return NULL;
    DS5IPC *shared = MapViewOfFile(map, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0,
                                   sizeof(DS5IPC));
    if (!shared) {
        CloseHandle(map);
        return NULL;
    }
    HANDLE m = CreateMutexW(NULL, FALSE, DS5_IPC_MUTEX);
    HANDLE e = CreateEventW(NULL, FALSE, FALSE, DS5_IPC_EVENT);
    if (!m || !e) {
        if (m) CloseHandle(m);
        if (e) CloseHandle(e);
        UnmapViewOfFile(shared);
        CloseHandle(map);
        return NULL;
    }
    memset(shared, 0, sizeof *shared);
    shared->magic = DS5_IPC_MAGIC;
    shared->version = DS5_IPC_VERSION;
    shared->size = sizeof *shared;
    shared->capabilities = DS5_IPC_CAP_BATTERY;
    ds5_config_defaults(&shared->config);
    ds5_ipc_touch_heartbeat(shared);
    if (mutex)
        *mutex = m;
    else
        CloseHandle(m);
    if (wake_event)
        *wake_event = e;
    else
        CloseHandle(e);
    /* The mapping stays alive for the process lifetime. The caller owns it. */
    return shared;
}

DS5IPCClient *ds5_ipc_open_client(void)
{
    HANDLE map = OpenFileMappingW(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, DS5_IPC_MAP);
    if (!map)
        return NULL;
    DS5IPC *shared = MapViewOfFile(map, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0,
                                   sizeof(DS5IPC));
    if (!shared) {
        CloseHandle(map);
        return NULL;
    }
    if (shared->magic != DS5_IPC_MAGIC || shared->version != DS5_IPC_VERSION ||
        shared->size != sizeof *shared || !ds5_ipc_heartbeat_fresh(shared, 3000)) {
        UnmapViewOfFile(shared);
        CloseHandle(map);
        return NULL;
    }
    DS5IPCClient *client = calloc(1, sizeof *client);
    if (!client) {
        UnmapViewOfFile(shared);
        CloseHandle(map);
        return NULL;
    }
    client->mapping = map;
    client->shared = shared;
    client->mutex = CreateMutexW(NULL, FALSE, DS5_IPC_MUTEX);
    client->event = CreateEventW(NULL, FALSE, FALSE, DS5_IPC_EVENT);
    if (!client->mutex || !client->event) {
        ds5_ipc_close_client(client);
        return NULL;
    }
    return client;
}

int ds5_ipc_wait_ready(DWORD timeout_ms)
{
    ULONGLONG deadline = GetTickCount64() + timeout_ms;
    for (;;) {
        DS5IPCClient *client = ds5_ipc_open_client();
        if (client) {
            ds5_ipc_close_client(client);
            return 1;
        }
        ULONGLONG now = GetTickCount64();
        if (now >= deadline)
            return 0;
        ULONGLONG remaining = deadline - now;
        Sleep(remaining < 100 ? (DWORD)remaining : 100);
    }
}

void ds5_ipc_close_client(DS5IPCClient *client)
{
    if (!client)
        return;
    if (client->mutex)
        CloseHandle(client->mutex);
    if (client->event)
        CloseHandle(client->event);
    if (client->shared)
        UnmapViewOfFile(client->shared);
    if (client->mapping)
        CloseHandle(client->mapping);
    free(client);
}

int ds5_ipc_heartbeat_fresh(const DS5IPC *shared, int max_age_ms)
{
    if (!shared)
        return 0;
    int64_t last = ((int64_t)shared->heartbeat_hi << 32) |
                   (uint32_t)shared->heartbeat_lo;
    int64_t now = (int64_t)GetTickCount64();
    return last > 0 && now >= last && now - last <= max_age_ms;
}

void ds5_ipc_touch_heartbeat(DS5IPC *shared)
{
    if (!shared)
        return;
    uint64_t now = GetTickCount64();
    InterlockedExchange(&shared->heartbeat_hi, (LONG)(now >> 32));
    InterlockedExchange(&shared->heartbeat_lo, (LONG)(uint32_t)now);
}

int ds5_ipc_push_command(DS5IPC *shared, HANDLE mutex, HANDLE wake_event,
                         const DS5IPCCommand *command)
{
    if (!shared || !command)
        return 0;
    DWORD wait = mutex ? WaitForSingleObject(mutex, 100) : WAIT_OBJECT_0;
    if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED)
        return 0;
    LONG write = InterlockedCompareExchange(&shared->command_write, 0, 0);
    LONG read = InterlockedCompareExchange(&shared->command_read, 0, 0);
    LONG next = (write + 1) % DS5_IPC_COMMANDS;
    int ok = 0;
    if (next != read) {
        shared->commands[write] = *command;
        InterlockedExchange(&shared->command_write, next);
        ok = 1;
    }
    if (mutex)
        ReleaseMutex(mutex);
    if (ok && wake_event)
        SetEvent(wake_event);
    return ok;
}

int ds5_ipc_pop_command(DS5IPC *shared, HANDLE mutex, DS5IPCCommand *command)
{
    if (!shared || !command)
        return 0;
    DWORD wait = mutex ? WaitForSingleObject(mutex, 100) : WAIT_OBJECT_0;
    if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED)
        return 0;
    LONG read = InterlockedCompareExchange(&shared->command_read, 0, 0);
    LONG write = InterlockedCompareExchange(&shared->command_write, 0, 0);
    int ok = 0;
    if (read != write) {
        *command = shared->commands[read];
        InterlockedExchange(&shared->command_read, (read + 1) % DS5_IPC_COMMANDS);
        ok = 1;
    }
    if (mutex)
        ReleaseMutex(mutex);
    return ok;
}
