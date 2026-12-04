#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <setupapi.h>
#include <hidsdi.h>
#include <hidpi.h>

#include "ds5_controller.h"
#include "ds5_engine.h"
#include "ds5_feedback.h"
#include "ds5_hid_output.h"
#include "ds5_ipc.h"
#include "ds5_paths.h"
#include "ds5_pcm.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DS5_VID 0x054Cu
#define DS5_PID_STANDARD 0x0CE6u
#define DS5_PID_EDGE 0x0DF2u
#define DS5_CONTROL_INTERVAL_US 5000ull
#define DS5_RESCAN_MS 1000ull
#define DS5_BATTERY_POLL_US 1000000ull

enum {
    CMD_FEEDBACK,
    CMD_NATIVE,
    CMD_STOP,
    CMD_HORSE,
    CMD_TEST,
    CMD_AUDIO,
    CMD_ATTACK,
    CMD_ALL_OFF,
    CMD_BOW_TENSION,
    CMD_SWIM_DASH
};

typedef struct {
    int type;
    float strength;
    float distance;
    int ground;
    int foot;
    float speed;
    uint16_t low;
    uint16_t high;
    uint32_t millis;
    DS5TestEffect test;
    int direction;
    DS5GameContext test_context;
    DS5FeedbackEvent feedback;
} Command;

typedef struct {
    HANDLE handle;
    HANDLE battery_handle;
    OVERLAPPED battery_read;
    uint64_t next_battery_poll;
    uint8_t battery_report[78];
    int battery_read_pending;
    HIDP_CAPS caps;
    int firmware;
    int improved;
    int reports;
    int pcm_output;
    unsigned output_sequence;
} Device;

typedef struct {
    int active;
    DS5TestEffect kind;
    int step;
    uint64_t next_us;
    uint64_t end_us;
    DS5GameContext test_context;
} Sequence;

struct DS5Controller {
    CRITICAL_SECTION lock;
    HANDLE stop_event;
    HANDLE thread;
    HANDLE owner_mutex;
    DS5IPCClient *ipc;
    int external;
    DS5Engine *engine;
    DS5Engine *pcm_snapshot;
    DS5PCM *pcm;
    DS5PCMFilter pcm_filter;
    volatile LONG pcm_peaks;
    SRWLOCK engine_lock;
    DS5Config config;
    DS5GameContext context;
    DS5Status status;
    Command queue[128];
    int queue_head;
    int queue_tail;
    Sequence sequence;
    uint8_t trigger_override[2][11];
    int trigger_override_on[2];
    volatile LONG bow_held;
    volatile LONG shutting_down;
};

static int ipc_send(DS5Controller *c, const DS5IPCCommand *command)
{
    return c && c->ipc
               ? ds5_ipc_push_command(c->ipc->shared, c->ipc->mutex, c->ipc->event,
                                      command)
               : 0;
}

static int send_report(DS5Controller *c, Device *device, uint8_t left,
                       uint8_t right);

static int write_effect(Device *device, uint8_t *effect, DWORD length)
{
    uint8_t bluetooth[DS5_BT_EFFECT_SIZE];
    if (device->caps.InputReportByteLength != 64 && length == DS5_BT_EFFECT_SIZE) {
        ds5_bt_effect_report(bluetooth, effect, device->output_sequence++);
        effect = bluetooth;
        DWORD written = 0;
        return WriteFile(device->handle, effect, length, &written, NULL) && written == length;
    }
    if (HidD_SetOutputReport(device->handle, effect, length))
        return 1;
    DWORD written = 0;
    return WriteFile(device->handle, effect, length, &written, NULL) && written == length;
}

static int send_quiet_report(DS5Controller *c, Device *device)
{
    (void)c;
    if (!device || !device->handle || device->handle == INVALID_HANDLE_VALUE)
        return 0;
    uint8_t report[128] = {0};
    DWORD len = device->caps.OutputReportByteLength;
    if (len < 48 || len > sizeof report)
        len = 48;
    report[0] = 0x02;
    report[1] = device->pcm_output ? 0x0C : (device->improved ? 0x0E : 0x0D);
    report[2] = 0x40;
    if (!device->pcm_output && device->improved)
        report[39] = 0x04;
    return write_effect(device, report, len);
}

static int send_lights_off(Device *device)
{
    if (!device || !device->handle || device->handle == INVALID_HANDLE_VALUE)
        return 0;
    uint8_t report[128] = {0};
    DWORD len = device->caps.OutputReportByteLength;
    if (len < 48 || len > sizeof report)
        len = 48;
    report[0] = 0x02;
    report[1] = 0x00;
    report[2] = 0x14; /* lightbar and player-indicator control */
    report[44] = 0x00;
    report[45] = 0x00;
    report[46] = 0x00;
    report[47] = 0x00;
    return write_effect(device, report, len);
}

uint64_t ds5_controller_clock_us(void)
{
    LARGE_INTEGER frequency;
    LARGE_INTEGER count;
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&count);
    return (uint64_t)((long double)count.QuadPart * 1000000.0L /
                      (long double)frequency.QuadPart);
}

static uint64_t now_us(void)
{
    return ds5_controller_clock_us();
}

static int config_path(wchar_t *path, int capacity)
{
    return ds5_data_path(path, capacity, L"ds5_config.bin");
}

int ds5_controller_config_path(wchar_t *path, int capacity)
{
    return config_path(path, capacity);
}

int ds5_controller_config_write(const wchar_t *path, const DS5Config *config)
{
    wchar_t temp[MAX_PATH];
    int length = swprintf(temp, MAX_PATH, L"%ls.%lu.%lu.tmp", path,
                         GetCurrentProcessId(), GetCurrentThreadId());
    if (length <= 0 || length >= MAX_PATH)
        return 0;
    HANDLE f = CreateFileW(temp, GENERIC_WRITE, 0, NULL, CREATE_NEW,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return 0;
    DWORD written = 0;
    int ok = WriteFile(f, config, sizeof *config, &written, NULL) &&
             written == sizeof *config;
    ok = ok && FlushFileBuffers(f);
    CloseHandle(f);
    if (!ok || !MoveFileExW(temp, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(temp);
        return 0;
    }
    return 1;
}

int ds5_controller_config_read(const wchar_t *path, DS5Config *config)
{
    ds5_config_defaults(config);
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return GetLastError() == ERROR_FILE_NOT_FOUND ? -1 : 0;
    uint8_t bytes[sizeof *config + 1];
    DWORD read = 0;
    int ok = ReadFile(f, bytes, sizeof bytes, &read, NULL);
    CloseHandle(f);
    return ok ? ds5_config_decode(config, bytes, read) : 0;
}

static int load_config_path(DS5Config *config)
{
    wchar_t path[MAX_PATH];
    if (!config_path(path, MAX_PATH))
        return 0;
    int result = ds5_controller_config_read(path, config);
    if (result != -1)
        return result > 0;

    wchar_t directory[MAX_PATH], legacy[MAX_PATH];
    if (ds5_module_directory(directory, MAX_PATH, (const void *)&config_path) &&
        swprintf(legacy, MAX_PATH, L"%lsds5_config.bin", directory) > 0)
        ds5_controller_config_read(legacy, config);
    ds5_controller_config_write(path, config);
    return 1;
}

static void set_win_error(DS5Controller *c, const char *prefix, DWORD error)
{
    EnterCriticalSection(&c->lock);
    c->status.last_win32_error = error;
    snprintf(c->status.last_error, sizeof c->status.last_error, "%s (Win32 %lu)",
             prefix, (unsigned long)error);
    LeaveCriticalSection(&c->lock);
}

static void close_device(DS5Controller *c, Device *device, int keep_identity)
{
    if (!device->handle || device->handle == INVALID_HANDLE_VALUE)
        return;
    if (device->battery_handle) {
        if (device->battery_read_pending) {
            DWORD bytes;
            CancelIoEx(device->battery_handle, &device->battery_read);
            GetOverlappedResult(device->battery_handle, &device->battery_read, &bytes, TRUE);
        }
        CloseHandle(device->battery_handle);
    }
    ds5_pcm_set_device(c->pcm, NULL);
    send_quiet_report(c, device);
    CloseHandle(device->handle);
    memset(device, 0, sizeof *device);
    device->handle = INVALID_HANDLE_VALUE;
    EnterCriticalSection(&c->lock);
    c->status.connected = 0;
    c->status.pcm_output = 0;
    c->status.left_output = 0;
    c->status.right_output = 0;
    c->status.battery = (DS5Battery){0};
    c->status.active_voices = 0;
    if (!keep_identity)
        c->status.path[0] = 0;
    LeaveCriticalSection(&c->lock);
}

static int open_device(DS5Controller *c, Device *device)
{
    GUID guid;
    HidD_GetHidGuid(&guid);
    HDEVINFO set = SetupDiGetClassDevsW(&guid, NULL, NULL,
                                       DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE)
        return 0;

    int found = 0;
    for (DWORD index = 0; !found; index++) {
        SP_DEVICE_INTERFACE_DATA ifd = {.cbSize = sizeof ifd};
        if (!SetupDiEnumDeviceInterfaces(set, NULL, &guid, index, &ifd)) {
            DWORD error = GetLastError();
            if (error != ERROR_NO_MORE_ITEMS)
                set_win_error(c, "HID enumeration failed", error);
            break;
        }
        DWORD needed = 0;
        SetupDiGetDeviceInterfaceDetailW(set, &ifd, NULL, 0, &needed, NULL);
        if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || needed < sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W))
            continue;
        SP_DEVICE_INTERFACE_DETAIL_DATA_W *detail = calloc(1, needed);
        if (!detail)
            break;
        detail->cbSize = sizeof *detail;
        SP_DEVINFO_DATA info = {.cbSize = sizeof info};
        if (!SetupDiGetDeviceInterfaceDetailW(set, &ifd, detail, needed, NULL, &info)) {
            free(detail);
            continue;
        }
        HANDLE h = CreateFileW(detail->DevicePath, GENERIC_READ | GENERIC_WRITE,
                               FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                               OPEN_EXISTING, 0, NULL);
        if (h == INVALID_HANDLE_VALUE) {
            free(detail);
            continue;
        }
        HIDD_ATTRIBUTES attrs = {.Size = sizeof attrs};
        PHIDP_PREPARSED_DATA preparsed = NULL;
        HIDP_CAPS caps;
        if (!HidD_GetAttributes(h, &attrs) || attrs.VendorID != DS5_VID ||
            (attrs.ProductID != DS5_PID_STANDARD && attrs.ProductID != DS5_PID_EDGE) ||
            !HidD_GetPreparsedData(h, &preparsed) || !preparsed ||
            HidP_GetCaps(preparsed, &caps) != HIDP_STATUS_SUCCESS ||
            caps.OutputReportByteLength < 48) {
            if (preparsed)
                HidD_FreePreparsedData(preparsed);
            CloseHandle(h);
            free(detail);
            continue;
        }

        wchar_t product[128] = L"DualSense Wireless Controller";
        wchar_t manufacturer[128] = L"Sony Interactive Entertainment";
        HidD_GetProductString(h, product, sizeof product);
        HidD_GetManufacturerString(h, manufacturer, sizeof manufacturer);
        uint8_t firmware[64] = {0};
        firmware[0] = 0x20;
        int fw = 0;
        if (HidD_GetFeature(h, firmware, sizeof firmware))
            fw = firmware[44] | (firmware[45] << 8);

        device->handle = h;
        device->caps = caps;
        device->firmware = fw;
        device->improved = fw == 0 || fw >= 0x0224;

        if (caps.InputReportByteLength == 64 || caps.InputReportByteLength == 78) {
            /* A separate input queue allows overlapped reads alongside synchronous output. */
            HANDLE input = CreateFileW(detail->DevicePath, GENERIC_READ,
                                       FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                                       OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
            if (input != INVALID_HANDLE_VALUE) {
                device->battery_handle = input;
                HidD_SetNumInputBuffers(input, 2);
            }
        }

        EnterCriticalSection(&c->lock);
        if (c->status.product[0])
            c->status.reconnect_count++;
        c->status.connected = 1;
        c->status.usb = caps.InputReportByteLength == 64;
        c->status.improved_vibration = device->improved;
        c->status.firmware_version = fw;
        c->status.input_report_size = caps.InputReportByteLength;
        c->status.output_report_size = caps.OutputReportByteLength;
        c->status.feature_report_size = caps.FeatureReportByteLength;
        c->status.last_win32_error = 0;
        c->status.last_error[0] = 0;
        wcsncpy(c->status.product, product,
                sizeof c->status.product / sizeof *c->status.product - 1);
        wcsncpy(c->status.manufacturer, manufacturer,
                sizeof c->status.manufacturer / sizeof *c->status.manufacturer - 1);
        wcsncpy(c->status.path, detail->DevicePath,
                sizeof c->status.path / sizeof *c->status.path - 1);
        LeaveCriticalSection(&c->lock);

        send_lights_off(device);
        Sleep(20);
        send_quiet_report(c, device);
        /* The render endpoint must share this exact USB device container. */
        const DEVPROPKEY container_key = {
            {0x8c7ed206, 0x3f8a, 0x4827, {0xb3, 0xab, 0xae, 0x9e, 0x1f, 0xae, 0xfc, 0x6c}}, 2
        };
        GUID container;
        DEVPROPTYPE type = 0;
        if (caps.InputReportByteLength == 64 && caps.OutputReportByteLength == 48 &&
            SetupDiGetDevicePropertyW(set, &info, &container_key, &type,
                (BYTE *)&container, sizeof container, NULL, 0) && type == DEVPROP_TYPE_GUID) {
            ds5_pcm_set_device(c->pcm, &container);
        }
        HidD_FreePreparsedData(preparsed);
        free(detail);
        found = 1;
    }
    SetupDiDestroyDeviceInfoList(set);
    return found;
}

static DS5Battery decode_battery_report(const uint8_t *report, DWORD bytes)
{
    uint8_t status;
    /* Full Bluetooth reports have an extra header byte before the USB payload. */
    if (bytes == 64 && report[0] == 0x01)
        status = report[53];
    else if (bytes == 78 && report[0] == 0x31)
        status = report[54];
    else
        return (DS5Battery){0};

    unsigned power_state = status >> 4;
    if (power_state == 2)
        return (DS5Battery){100, DS5_BATTERY_FULL};
    if (power_state > 1)
        return (DS5Battery){0};

    /* The low nibble gives a 10-point range. Display its midpoint. */
    unsigned level = status & 0x0F;
    return (DS5Battery){level < 10 ? level * 10 + 5 : 100,
                        power_state ? DS5_BATTERY_CHARGING : DS5_BATTERY_DISCHARGING};
}

static void poll_battery(DS5Controller *c, Device *device, uint64_t now)
{
    if (!device->battery_handle || now < device->next_battery_poll)
        return;
    device->next_battery_poll = now + DS5_BATTERY_POLL_US;

    DWORD bytes = 0;
    BOOL ok;
    if (device->battery_read_pending) {
        ok = GetOverlappedResult(device->battery_handle, &device->battery_read, &bytes, FALSE);
        device->battery_read_pending = !ok && GetLastError() == ERROR_IO_INCOMPLETE;
    } else {
        /* This input handle has only one outstanding operation. */
        device->battery_read = (OVERLAPPED){0};
        ok = ReadFile(device->battery_handle, device->battery_report,
                      device->caps.InputReportByteLength, &bytes, &device->battery_read);
        if (!ok && GetLastError() == ERROR_IO_PENDING) {
            device->battery_read_pending = 1;
            return;
        }
    }

    DS5Battery battery = ok ? decode_battery_report(device->battery_report, bytes)
                            : (DS5Battery){0};
    EnterCriticalSection(&c->lock);
    c->status.battery = battery;
    LeaveCriticalSection(&c->lock);
}

static int command_push(DS5Controller *c, const Command *command)
{
    int ok = 0;
    EnterCriticalSection(&c->lock);
    int next = (c->queue_tail + 1) % (int)(sizeof c->queue / sizeof *c->queue);
    if (next != c->queue_head) {
        c->queue[c->queue_tail] = *command;
        c->queue_tail = next;
        ok = 1;
    }
    LeaveCriticalSection(&c->lock);
    return ok;
}

static int command_pop(DS5Controller *c, Command *command)
{
    int ok = 0;
    EnterCriticalSection(&c->lock);
    if (c->queue_head != c->queue_tail) {
        *command = c->queue[c->queue_head];
        c->queue_head = (c->queue_head + 1) %
                        (int)(sizeof c->queue / sizeof *c->queue);
        ok = 1;
    }
    LeaveCriticalSection(&c->lock);
    return ok;
}

static void apply_command(DS5Controller *c, const Command *cmd, uint64_t now,
                          uint64_t connected_since)
{
    switch (cmd->type) {
    case CMD_FEEDBACK:
        if (ds5_feedback_fresh(&cmd->feedback, now, connected_since))
            ds5_engine_feedback(c->engine, &cmd->feedback, now);
        break;
    case CMD_NATIVE:
        ds5_engine_native_rumble(c->engine, cmd->low, cmd->high, cmd->millis);
        break;
    case CMD_STOP:
        ds5_engine_stop(c->engine);
        c->sequence.active = 0;
        break;
    case CMD_HORSE:
        ds5_engine_horse_contact(c->engine, cmd->foot, cmd->speed, cmd->ground);
        break;
    case CMD_TEST:
        c->sequence.active = 1;
        c->sequence.kind = cmd->test;
        c->sequence.test_context = cmd->test_context;
        c->sequence.step = 0;
        c->sequence.next_us = now;
        c->sequence.end_us = now + 5000000ull;
        break;
    case CMD_AUDIO:
        ds5_engine_audio_haptic(c->engine, cmd->strength, cmd->distance,
                                cmd->millis);
        break;
    case CMD_ATTACK:
        ds5_engine_attack(c->engine, (DS5AttackDirection)cmd->direction,
                          cmd->strength);
        break;
    case CMD_ALL_OFF:
        EnterCriticalSection(&c->lock);
        memset(c->trigger_override, 0, sizeof c->trigger_override);
        memset(c->trigger_override_on, 0, sizeof c->trigger_override_on);
        c->config.left_trigger.enabled = 0;
        c->config.right_trigger.enabled = 0;
        c->config.left_trigger.mode = DS5_TRIGGER_OFF;
        c->config.right_trigger.mode = DS5_TRIGGER_OFF;
        LeaveCriticalSection(&c->lock);
        ds5_engine_stop(c->engine);
        c->sequence.active = 0;
        break;
    case CMD_BOW_TENSION:
        ds5_engine_bow_tension(c->engine, cmd->strength, cmd->millis);
        break;
    case CMD_SWIM_DASH:
        ds5_engine_swim_dash(c->engine, cmd->strength);
        break;
    default:
        break;
    }
}

static void run_sequence(DS5Controller *c, uint64_t now)
{
    Sequence *s = &c->sequence;
    if (!s->active)
        return;
    if (s->kind == DS5_TEST_LEFT || s->kind == DS5_TEST_RIGHT ||
        s->kind == DS5_TEST_BOTH) {
        if (s->step == 0) {
            uint16_t l = s->kind == DS5_TEST_RIGHT ? 0 : s->kind == DS5_TEST_LEFT ? 65535 : 43000;
            uint16_t r = s->kind == DS5_TEST_LEFT ? 0 : s->kind == DS5_TEST_RIGHT ? 65535 : 60000;
            ds5_engine_test_rumble(c->engine, l, r, 900);
            s->step = 1;
            s->end_us = now + 900000;
        }
        if (now >= s->end_us)
            s->active = 0;
        return;
    }
    if (now < s->next_us)
        return;

    if (s->kind >= DS5_TEST_TRIGGER_L2 && s->kind <= DS5_TEST_TRIGGER_BOTH) {
        if (now >= s->end_us)
            s->active = 0;
    } else if (s->kind >= DS5_TEST_SHOCK_SMALL && s->kind <= DS5_TEST_CHARGE_FULL) {
        static const DS5AttackCue cues[] = {
            DS5_ATTACK_CUE_JUMP_IMPACT, DS5_ATTACK_CUE_CHARGE_IMPACT,
            DS5_ATTACK_CUE_CHARGE_FIRST, DS5_ATTACK_CUE_CHARGE_FULL
        };
        unsigned test = s->kind - DS5_TEST_SHOCK_SMALL;
        ds5_engine_attack_cue(c->engine, cues[test], 1.0f,
                              test ? 0.83f : 0.26f, test ? 0.80f : 0.39f, now);
        s->active = 0;
    } else if (s->kind == DS5_TEST_BOW) {
        DS5Config config;
        ds5_controller_get_config(c, &config);
        if (now >= s->end_us || !config.right_trigger.enabled ||
            config.right_trigger.mode != DS5_TRIGGER_BOW) {
            s->active = 0;
            return;
        }
        if (!s->step && s->end_us - now <= 3900000ull) {
            ds5_engine_bow_tension(c->engine, config.bow_tension_strength,
                                   (uint32_t)config.bow_tension_ms);
            s->step = 1;
        }
    } else if (s->kind == DS5_TEST_LOW_PULSES) {
        ds5_engine_test_rumble(c->engine, 55000, 4000, 105);
        s->step++;
        s->next_us = now + 225000;
        if (s->step >= 6) s->active = 0;
    } else if (s->kind == DS5_TEST_HIGH_DETAIL) {
        ds5_engine_test_rumble(c->engine, 2500, 48000, 42);
        s->step++;
        s->next_us = now + 78000;
        if (s->step >= 12) s->active = 0;
    } else if (s->kind == DS5_TEST_RAIN) {
        if (now >= s->end_us) {
            s->active = 0;
            return;
        }
        DS5GameContext context;
        ds5_engine_get_context(c->engine, &context);
        context.rain_level = s->test_context.rain_level;
        context.rain_sheltered = s->test_context.rain_sheltered;
        context.rain_underwater = s->test_context.rain_underwater;
        ds5_engine_set_context(c->engine, &context);
    } else if (s->kind == DS5_TEST_HORSE) {
        static const int ground[] = {DS5_GROUND_GRASS, DS5_GROUND_STONE,
                                     DS5_GROUND_WOOD, DS5_GROUND_MUD};
        ds5_engine_horse_contact(c->engine, s->step, 6.5f,
                                 ground[(s->step / 2) % 4]);
        s->step++;
        s->next_us = now + 340000;
        if (s->step >= 8) s->active = 0;
    } else if (s->kind == DS5_TEST_FOOTSTEP || s->kind == DS5_TEST_FOOTSTEP_GROUND) {
        int ground = s->kind == DS5_TEST_FOOTSTEP ? DS5_GROUND_UNKNOWN :
                     s->step < 2 ? DS5_GROUND_GRASS : DS5_GROUND_ROCK;
        static const float preview_speed[] = {0.8f, 2.2f, 4.7f, 7.0f};
        DS5FeedbackEvent event = {
            .kind = DS5_FEEDBACK_FOOT, .type = DS5_EVENT_FOOTSTEP, .strength = 1.0f,
            .ground = ground, .direction = s->step % 2 ? 1.0f : -1.0f,
            .speed = s->kind == DS5_TEST_FOOTSTEP ? preview_speed[s->step] : 3.5f
        };
        ds5_engine_feedback(c->engine, &event, now);
        s->step++;
        s->next_us = now + 350000;
        if (s->step >= 4)
            s->active = 0;
    } else if (s->kind == DS5_TEST_EXPLOSION) {
        ds5_engine_trigger(c->engine, DS5_EVENT_EXPLOSION, 1.2f,
                           s->step == 0 ? 0.08f : 0.62f, DS5_GROUND_UNKNOWN);
        s->step++;
        s->next_us = now + 700000;
        if (s->step >= 2) s->active = 0;
    }
}

static void fill_trigger(uint8_t effect[11], const DS5TriggerSetting *setting,
                         const uint8_t *override)
{
    memset(effect, 0, 11);
    if (override && (override[0] || override[1] || override[2])) {
        memcpy(effect, override, 11);
        return;
    }
    if (!setting || !setting->enabled || setting->mode == DS5_TRIGGER_OFF)
        return;
    uint8_t start = (uint8_t)lrintf(setting->start * 255.0f);
    uint8_t force = (uint8_t)lrintf(setting->force * 255.0f);
    uint8_t end = (uint8_t)lrintf(setting->end * 255.0f);
    if (setting->mode == DS5_TRIGGER_CONTINUOUS) {
        effect[0] = 0x01;
        effect[1] = start;
        effect[2] = force;
    } else if (setting->mode == DS5_TRIGGER_SECTION_EXPERIMENTAL) {
        effect[0] = 0x02;
        effect[1] = start;
        effect[2] = end;
    }
}

static int send_report(DS5Controller *c, Device *device, uint8_t left,
                       uint8_t right)
{
    uint8_t report[128] = {0};
    DWORD len = device->caps.OutputReportByteLength;
    if (len < 48 || len > sizeof report)
        len = 48;
    report[0] = 0x02;
    uint8_t left_trigger[11] = {0}, right_trigger[11] = {0};
    if (device->reports > 0) {
        EnterCriticalSection(&c->lock);
        fill_trigger(left_trigger, &c->config.left_trigger,
                     c->trigger_override_on[0] ? c->trigger_override[0] : NULL);
        fill_trigger(right_trigger, &c->config.right_trigger,
                     c->trigger_override_on[1] ? c->trigger_override[1] : NULL);
        DS5TestEffect test = c->sequence.kind;
        if (c->sequence.active && test >= DS5_TEST_TRIGGER_L2 && test <= DS5_TEST_TRIGGER_BOTH) {
            DS5TriggerSetting left = c->config.left_trigger;
            DS5TriggerSetting right = c->config.right_trigger;
            left.mode = right.mode = DS5_TRIGGER_CONTINUOUS;
            left.enabled = test != DS5_TEST_TRIGGER_R2;
            right.enabled = test != DS5_TEST_TRIGGER_L2;
            if (c->config.right_trigger.mode == DS5_TRIGGER_BOW)
                right.force = c->config.bow_max_force;
            if (left.enabled) fill_trigger(left_trigger, &left, NULL);
            if (right.enabled) fill_trigger(right_trigger, &right, NULL);
        }
        if (c->sequence.active && c->sequence.kind == DS5_TEST_BOW &&
            c->config.right_trigger.enabled && c->config.right_trigger.mode == DS5_TRIGGER_BOW) {
            float charge = (float)(now_us() - c->sequence.next_us) / 1100000.0f;
            ds5_bow_trigger_effect(&c->config, charge, right_trigger);
        }
        LeaveCriticalSection(&c->lock);
    }
    /* Always carry the hardware-verified trigger-enable bits. Some otherwise
       valid reports without them leave the previous trigger effect latched. */
    report[1] = device->pcm_output ? 0x0C : (device->improved ? 0x0E : 0x0D);
    report[2] = 0x40;
    if (!device->pcm_output && device->improved)
        report[39] = 0x04;
    report[3] = device->pcm_output ? 0 : right;
    report[4] = device->pcm_output ? 0 : left;
    memcpy(report + 11, right_trigger, 11);
    memcpy(report + 22, left_trigger, 11);

    if (!write_effect(device, report, len))
        return 0;
    device->reports++;
    EnterCriticalSection(&c->lock);
    c->status.reports_sent++;
    LeaveCriticalSection(&c->lock);
    return 1;
}

static void render_pcm(void *context, uint64_t now, float *samples, unsigned frames)
{
    DS5Controller *c = context;
    AcquireSRWLockShared(&c->engine_lock);
    ds5_engine_copy(c->pcm_snapshot, c->engine);
    ReleaseSRWLockShared(&c->engine_lock);
    ds5_engine_render_pcm(c->pcm_snapshot, now, samples, frames, &c->pcm_filter);
    float left = 0.0f, right = 0.0f;
    for (unsigned i = 0; i < frames; ++i) {
        left = fmaxf(left, fabsf(samples[i * DS5_PCM_CHANNELS + DS5_PCM_LEFT_INDEX]));
        right = fmaxf(right, fabsf(samples[i * DS5_PCM_CHANNELS + DS5_PCM_RIGHT_INDEX]));
    }
    InterlockedExchange(&c->pcm_peaks, lrintf(left * 255.0f) |
                        (lrintf(right * 255.0f) << 8));
}

static DWORD WINAPI controller_thread(LPVOID parameter)
{
    DS5Controller *c = parameter;
    c->pcm_snapshot = ds5_engine_create(1);
    if (c->pcm_snapshot)
        c->pcm = ds5_pcm_create(render_pcm, c);
    Device device = {.handle = INVALID_HANDLE_VALUE};
    uint64_t next_scan = 0;
    uint64_t next_report = 0;
    uint64_t connected_since = 0;
    uint8_t sent_left = 255, sent_right = 255;
    while (!InterlockedCompareExchange(&c->shutting_down, 0, 0)) {
        uint64_t now = now_us();
        AcquireSRWLockExclusive(&c->engine_lock);
        EnterCriticalSection(&c->lock);
        DS5Config config = c->config;
        DS5GameContext context = c->context;
        LeaveCriticalSection(&c->lock);
        ds5_engine_set_config(c->engine, &config);
        ds5_engine_set_context(c->engine, &context);
        Command cmd;
        for (unsigned i = 0; i < 128 && command_pop(c, &cmd); ++i)
            apply_command(c, &cmd, now_us(), connected_since);
        run_sequence(c, now);
        int bow_held = InterlockedCompareExchange(&c->bow_held, 0, 0) ||
                       (c->sequence.active && c->sequence.kind == DS5_TEST_BOW && c->sequence.step);
        ds5_engine_bow_hold(c->engine,
            bow_held && config.right_trigger.enabled && config.right_trigger.mode == DS5_TRIGGER_BOW
                ? config.bow_tension_strength : 0.0f, now);

        uint8_t left = 0, right = 0;
        ds5_engine_update(c->engine, now, &left, &right);
        int voices = ds5_engine_active_voices(c->engine);
        ReleaseSRWLockExclusive(&c->engine_lock);
        EnterCriticalSection(&c->lock);
        LONG peaks = InterlockedCompareExchange(&c->pcm_peaks, 0, 0);
        int use_pcm = device.pcm_output && ds5_pcm_ready(c->pcm);
        c->status.left_output = use_pcm ? (uint8_t)peaks : left;
        c->status.right_output = use_pcm ? (uint8_t)(peaks >> 8) : right;
        c->status.active_voices = voices;
        LeaveCriticalSection(&c->lock);

        if (!device.handle || device.handle == INVALID_HANDLE_VALUE) {
            if (now >= next_scan) {
                next_scan = now + DS5_RESCAN_MS * 1000ull;
                if (open_device(c, &device)) {
                    connected_since = now_us();
                    AcquireSRWLockExclusive(&c->engine_lock);
                    ds5_engine_clear_feedback(c->engine);
                    ReleaseSRWLockExclusive(&c->engine_lock);
                }
                sent_left = sent_right = 255;
                next_report = 0;
            }
        } else {
            poll_battery(c, &device, now);
            int pcm_ready = ds5_pcm_ready(c->pcm);
            int changed = pcm_ready != device.pcm_output ||
                          (!pcm_ready && (left != sent_left || right != sent_right));
            if (changed || now >= next_report) {
                device.pcm_output = pcm_ready;
                if (!send_report(c, &device, left, right)) {
                    DWORD error = GetLastError();
                    set_win_error(c, "DualSense output failed", error);
                    close_device(c, &device, 0);
                    connected_since = 0;
                    AcquireSRWLockExclusive(&c->engine_lock);
                    ds5_engine_clear_feedback(c->engine);
                    ReleaseSRWLockExclusive(&c->engine_lock);
                    next_scan = now + DS5_RESCAN_MS * 1000ull;
                } else {
                    if (!pcm_ready)
                        InterlockedExchange(&c->pcm_peaks, 0);
                    ds5_pcm_enable(c->pcm, pcm_ready);
                    EnterCriticalSection(&c->lock);
                    c->status.pcm_output = pcm_ready;
                    LeaveCriticalSection(&c->lock);
                    sent_left = left;
                    sent_right = right;
                    next_report = now + 40000;
                }
            }
        }
        WaitForSingleObject(c->stop_event, 5);
    }

    ds5_pcm_destroy(c->pcm);
    c->pcm = NULL;
    ds5_engine_destroy(c->pcm_snapshot);
    c->pcm_snapshot = NULL;
    if (device.handle && device.handle != INVALID_HANDLE_VALUE) {
        for (int i = 0; i < 3; i++) {
            send_quiet_report(c, &device);
            Sleep(35);
        }
        close_device(c, &device, 0);
    }
    return 0;
}

DS5Controller *ds5_controller_create(void)
{
    DS5IPCClient *ipc = ds5_ipc_open_client();
    DS5Controller *c = calloc(1, sizeof *c);
    if (!c)
        return NULL;
    InitializeCriticalSection(&c->lock);
    InitializeSRWLock(&c->engine_lock);
    if (ipc) {
        c->ipc = ipc;
        c->external = 1;
        if (WaitForSingleObject(ipc->mutex, 100) == WAIT_OBJECT_0) {
            c->config = ipc->shared->config;
            c->context = ipc->shared->context;
            c->status = ipc->shared->status;
            ReleaseMutex(ipc->mutex);
        } else {
            ds5_config_defaults(&c->config);
        }
        return c;
    }
    c->owner_mutex = CreateMutexW(NULL, FALSE, L"Local\\TotKDualSenseHidOwnerV1");
    DWORD owner_wait = c->owner_mutex ? WaitForSingleObject(c->owner_mutex, 0)
                                      : WAIT_FAILED;
    if (owner_wait != WAIT_OBJECT_0 && owner_wait != WAIT_ABANDONED) {
        if (c->owner_mutex)
            CloseHandle(c->owner_mutex);
        DeleteCriticalSection(&c->lock);
        free(c);
        return NULL;
    }
    c->engine = ds5_engine_create((uint64_t)GetTickCount64() ^ (uintptr_t)c);
    c->stop_event = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!c->engine || !c->stop_event) {
        if (c->engine)
            ds5_engine_destroy(c->engine);
        if (c->stop_event)
            CloseHandle(c->stop_event);
        ReleaseMutex(c->owner_mutex);
        CloseHandle(c->owner_mutex);
        DeleteCriticalSection(&c->lock);
        free(c);
        return NULL;
    }
    ds5_config_defaults(&c->config);
    DS5Config persisted;
    if (load_config_path(&persisted))
        c->config = persisted;
    c->thread = CreateThread(NULL, 0, controller_thread, c, 0, NULL);
    if (!c->thread) {
        CloseHandle(c->stop_event);
        ds5_engine_destroy(c->engine);
        ReleaseMutex(c->owner_mutex);
        CloseHandle(c->owner_mutex);
        DeleteCriticalSection(&c->lock);
        free(c);
        return NULL;
    }
    return c;
}

static int start_local_replacement(DS5Controller *c)
{
    c->owner_mutex = CreateMutexW(NULL, FALSE, L"Local\\TotKDualSenseHidOwnerV1");
    DWORD owner_wait = c->owner_mutex ? WaitForSingleObject(c->owner_mutex, 0)
                                      : WAIT_FAILED;
    if (owner_wait != WAIT_OBJECT_0 && owner_wait != WAIT_ABANDONED) {
        if (c->owner_mutex)
            CloseHandle(c->owner_mutex);
        c->owner_mutex = NULL;
        return 0;
    }
    c->engine = ds5_engine_create((uint64_t)GetTickCount64() ^ (uintptr_t)c);
    c->stop_event = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!c->engine || !c->stop_event) {
        if (c->engine) {
            ds5_engine_destroy(c->engine);
            c->engine = NULL;
        }
        if (c->stop_event) {
            CloseHandle(c->stop_event);
            c->stop_event = NULL;
        }
        ReleaseMutex(c->owner_mutex);
        CloseHandle(c->owner_mutex);
        c->owner_mutex = NULL;
        return 0;
    }
    c->external = 0;
    c->thread = CreateThread(NULL, 0, controller_thread, c, 0, NULL);
    if (!c->thread) {
        CloseHandle(c->stop_event);
        c->stop_event = NULL;
        ds5_engine_destroy(c->engine);
        c->engine = NULL;
        ReleaseMutex(c->owner_mutex);
        CloseHandle(c->owner_mutex);
        c->owner_mutex = NULL;
        return 0;
    }
    return 1;
}

/*
 * The game process owns the HID thread while its bridge heartbeat is alive.
 * Once the game exits, its shared mapping can remain mapped by the GUI. The
 * stale mapping must not keep the control panel in a dead external mode.
 */
static int recover_from_stale_bridge(DS5Controller *c)
{
    if (!c->external || !c->ipc ||
        ds5_ipc_heartbeat_fresh(c->ipc->shared, 3000))
        return 0;
    DS5IPCClient *stale = c->ipc;
    c->ipc = NULL;
    c->external = 0;
    ds5_ipc_close_client(stale);
    EnterCriticalSection(&c->lock);
    memset(&c->status, 0, sizeof c->status);
    c->status.last_win32_error = ERROR_DEVICE_NOT_CONNECTED;
    strncpy(c->status.last_error, "game bridge exited; reopening local HID",
            sizeof c->status.last_error - 1);
    LeaveCriticalSection(&c->lock);
    return start_local_replacement(c);
}

static void destroy_controller(DS5Controller *c, int release_remote)
{
    if (!c)
        return;
    if (c->external) {
        if (release_remote) {
            DS5IPCCommand off = {.type = DS5_IPC_ALL_OFF};
            ipc_send(c, &off);
            Sleep(100);
        }
        ds5_ipc_close_client(c->ipc);
        DeleteCriticalSection(&c->lock);
        free(c);
        return;
    }
    InterlockedExchange(&c->shutting_down, 1);
    SetEvent(c->stop_event);
    WaitForSingleObject(c->thread, INFINITE);
    CloseHandle(c->thread);
    CloseHandle(c->stop_event);
    ds5_engine_destroy(c->engine);
    ReleaseMutex(c->owner_mutex);
    CloseHandle(c->owner_mutex);
    DeleteCriticalSection(&c->lock);
    free(c);
}

void ds5_controller_destroy(DS5Controller *c)
{
    destroy_controller(c, 1);
}

void ds5_controller_close_panel(DS5Controller *c)
{
    destroy_controller(c, 0);
}

void ds5_controller_get_config(DS5Controller *c, DS5Config *config)
{
    if (!c || !config)
        return;
    if (c->external) {
        if (WaitForSingleObject(c->ipc->mutex, 100) == WAIT_OBJECT_0) {
            *config = c->ipc->shared->config;
            ReleaseMutex(c->ipc->mutex);
        } else {
            *config = c->config;
        }
        return;
    }
    EnterCriticalSection(&c->lock);
    *config = c->config;
    LeaveCriticalSection(&c->lock);
}

void ds5_controller_set_config(DS5Controller *c, const DS5Config *config)
{
    if (!c || !config)
        return;
    DS5Config copy = *config;
    if (!ds5_config_validate(&copy))
        return;
    if (c->external) {
        c->config = copy;
        if (WaitForSingleObject(c->ipc->mutex, 100) == WAIT_OBJECT_0) {
            c->ipc->shared->config = copy;
            InterlockedIncrement(&c->ipc->shared->config_sequence);
            ReleaseMutex(c->ipc->mutex);
            SetEvent(c->ipc->event);
        }
        return;
    }
    EnterCriticalSection(&c->lock);
    c->config = copy;
    LeaveCriticalSection(&c->lock);
}

void ds5_controller_get_context(DS5Controller *c, DS5GameContext *context)
{
    if (!c || !context)
        return;
    if (c->external) {
        if (WaitForSingleObject(c->ipc->mutex, 100) == WAIT_OBJECT_0) {
            *context = c->ipc->shared->context;
            ReleaseMutex(c->ipc->mutex);
        } else {
            *context = c->context;
        }
        return;
    }
    EnterCriticalSection(&c->lock);
    *context = c->context;
    LeaveCriticalSection(&c->lock);
}

void ds5_controller_set_context(DS5Controller *c, const DS5GameContext *context)
{
    if (!c || !context)
        return;
    if (c->external) {
        c->context = *context;
        if (WaitForSingleObject(c->ipc->mutex, 100) == WAIT_OBJECT_0) {
            c->ipc->shared->context = *context;
            InterlockedIncrement(&c->ipc->shared->config_sequence);
            ReleaseMutex(c->ipc->mutex);
            SetEvent(c->ipc->event);
        }
        return;
    }
    EnterCriticalSection(&c->lock);
    c->context = *context;
    LeaveCriticalSection(&c->lock);
}

void ds5_controller_get_status(DS5Controller *c, DS5Status *status)
{
    if (!c || !status)
        return;
    if (c->external)
        recover_from_stale_bridge(c);
    if (c->external) {
        memset(status, 0, sizeof *status);
        if (WaitForSingleObject(c->ipc->mutex, 100) == WAIT_OBJECT_0) {
            *status = c->ipc->shared->status;
            if (!(c->ipc->shared->capabilities & DS5_IPC_CAP_BATTERY))
                status->battery = (DS5Battery){0};
            ReleaseMutex(c->ipc->mutex);
        }
        if (!ds5_ipc_heartbeat_fresh(c->ipc->shared, 3000)) {
            status->connected = 0;
            status->battery = (DS5Battery){0};
            strncpy(status->last_error, "game bridge heartbeat lost",
                    sizeof status->last_error - 1);
        }
        return;
    }
    EnterCriticalSection(&c->lock);
    *status = c->status;
    LeaveCriticalSection(&c->lock);
}

int ds5_controller_is_external(DS5Controller *c)
{
    return c ? c->external : 0;
}

void ds5_controller_swim_dash(DS5Controller *c, float strength)
{
    if (!c)
        return;
    if (c->external) {
        DS5IPCCommand ipc = {.type = DS5_IPC_SWIM_DASH, .strength = strength};
        ipc_send(c, &ipc);
    } else {
        Command cmd = {.type = CMD_SWIM_DASH, .strength = strength};
        command_push(c, &cmd);
    }
}

void ds5_controller_trigger(DS5Controller *c, DS5EventType event,
                            float strength, float distance, int ground)
{
    DS5FeedbackEvent feedback = {.type = event, .strength = strength,
                                 .distance = distance, .ground = ground};
    ds5_controller_feedback(c, &feedback);
}

int ds5_controller_feedback(DS5Controller *c, const DS5FeedbackEvent *event)
{
    if (!c)
        return 0;
    if (c->external) {
        DS5IPCCommand ipc = {.type = DS5_IPC_FEEDBACK, .feedback = *event};
        return ipc_send(c, &ipc);
    }
    Command cmd = {.type = CMD_FEEDBACK, .feedback = *event};
    return command_push(c, &cmd);
}

void ds5_controller_foot_contact(DS5Controller *c, int right, float speed,
                                 int ground, const DS5FootAudio *audio)
{
    if (right == 0 || right == 1) {
        DS5FeedbackEvent event = {.kind = DS5_FEEDBACK_FOOT, .type = DS5_EVENT_FOOTSTEP,
                                  .direction = right ? 1.0f : -1.0f, .strength = 1.0f,
                                  .speed = speed, .ground = ground, .has_audio = audio != NULL};
        if (audio)
            event.audio = *audio;
        ds5_controller_feedback(c, &event);
    }
}

void ds5_controller_horse_contact(DS5Controller *c, int foot, float speed,
                                  int ground)
{
    Command cmd = {.type = CMD_HORSE, .foot = foot, .speed = speed, .ground = ground};
    if (!c)
        return;
    if (c->external) {
        DS5IPCCommand ipc = {.type = DS5_IPC_HORSE, .foot = foot,
                             .speed = speed, .ground = ground};
        ipc_send(c, &ipc);
    } else {
        command_push(c, &cmd);
    }
}

void ds5_controller_native_rumble(DS5Controller *c, uint16_t low,
                                  uint16_t high, uint32_t millis)
{
    Command cmd = {.type = CMD_NATIVE, .low = low, .high = high, .millis = millis};
    if (!c)
        return;
    if (c->external) {
        DS5IPCCommand ipc = {.type = DS5_IPC_NATIVE, .low = low, .high = high,
                             .millis = millis};
        ipc_send(c, &ipc);
    } else {
        command_push(c, &cmd);
    }
}

void ds5_controller_audio_haptic(DS5Controller *c, float low, float high,
                                 uint32_t millis)
{
    if (!c)
        return;
    if (c->external) {
        DS5IPCCommand ipc = {.type = DS5_IPC_AUDIO, .strength = low,
                             .distance = high, .millis = millis};
        ipc_send(c, &ipc);
    } else {
        Command cmd = {.type = CMD_AUDIO, .strength = low, .distance = high,
                       .millis = millis};
        command_push(c, &cmd);
    }
}

void ds5_controller_attack_motion(DS5Controller *c, const DS5AttackSignal *signal,
                                  DS5AttackCue cue, float cue_strength, float size, float spread)
{
    if (!c || c->external)
        return;
    AcquireSRWLockExclusive(&c->engine_lock);
    uint64_t now = now_us();
    ds5_engine_attack_motion(c->engine, signal, now);
    ds5_engine_attack_cue(c->engine, cue, cue_strength, size, spread, now);
    ReleaseSRWLockExclusive(&c->engine_lock);
}

void ds5_controller_attack(DS5Controller *c, DS5AttackDirection direction,
                           float strength)
{
    if (!c)
        return;
    if (c->external) {
        DS5IPCCommand ipc = {.type = DS5_IPC_ATTACK,
                             .right = (int)direction, .strength = strength};
        ipc_send(c, &ipc);
    } else {
        Command cmd = {.type = CMD_ATTACK, .direction = (int)direction,
                       .strength = strength};
        command_push(c, &cmd);
    }
}

void ds5_controller_set_bow_held(DS5Controller *c, int held)
{
    if (c && !c->external)
        InterlockedExchange(&c->bow_held, held != 0);
}

void ds5_controller_bow_tension(DS5Controller *c, float strength,
                                uint32_t millis)
{
    if (!c)
        return;
    if (c->external) {
        DS5IPCCommand ipc = {.type = DS5_IPC_BOW_TENSION,
                             .strength = strength, .millis = millis};
        ipc_send(c, &ipc);
    } else {
        Command cmd = {.type = CMD_BOW_TENSION, .strength = strength,
                       .millis = millis};
        command_push(c, &cmd);
    }
}

void ds5_controller_stop(DS5Controller *c)
{
    Command cmd = {.type = CMD_STOP};
    if (!c)
        return;
    if (c->external) {
        DS5IPCCommand ipc = {.type = DS5_IPC_STOP};
        ipc_send(c, &ipc);
    } else {
        command_push(c, &cmd);
    }
}

void ds5_controller_emergency_off(DS5Controller *c)
{
    if (!c)
        return;
    if (c->external) {
        DS5IPCCommand command = {.type = DS5_IPC_ALL_OFF};
        ipc_send(c, &command);
    } else {
        Command command = {.type = CMD_ALL_OFF};
        command_push(c, &command);
    }
}

void ds5_controller_test_rain(DS5Controller *c, int level, int sheltered, int underwater)
{
    if (!c)
        return;
    if (c->external) {
        DS5IPCCommand ipc = {.type = DS5_IPC_TEST_RAIN, .event = level,
                             .right = sheltered, .foot = underwater};
        ipc_send(c, &ipc);
    } else {
        Command cmd = {.type = CMD_TEST, .test = DS5_TEST_RAIN,
                       .test_context = {.rain_level = level, .rain_sheltered = sheltered,
                                        .rain_underwater = underwater}};
        command_push(c, &cmd);
    }
}

void ds5_controller_play_test(DS5Controller *c, DS5TestEffect effect)
{
    if (effect == DS5_TEST_RAIN) {
        ds5_controller_test_rain(c, 82, 0, 0);
        return;
    }
    Command cmd = {.type = CMD_TEST, .test = effect};
    if (!c)
        return;
    if (c->external) {
        DS5IPCCommand ipc = {.type = DS5_IPC_TEST, .event = effect};
        ipc_send(c, &ipc);
    } else {
        command_push(c, &cmd);
    }
}

void ds5_controller_set_trigger_override(DS5Controller *c, int right,
                                         const uint8_t effect[11])
{
    if (!c || (right != 0 && right != 1))
        return;
    if (c->external) {
        DS5IPCCommand ipc = {.type = DS5_IPC_TRIGGER_OVERRIDE, .right = right};
        if (effect)
            memcpy(ipc.trigger, effect, 11);
        ipc_send(c, &ipc);
        return;
    }
    EnterCriticalSection(&c->lock);
    if (effect) {
        memcpy(c->trigger_override[right], effect, 11);
        c->trigger_override_on[right] = 1;
    } else {
        memset(c->trigger_override[right], 0, 11);
        c->trigger_override_on[right] = 0;
    }
    LeaveCriticalSection(&c->lock);
}

int ds5_controller_config_save(DS5Controller *c)
{
    if (!c)
        return 0;
    DS5Config config;
    ds5_controller_get_config(c, &config);
    wchar_t path[MAX_PATH];
    return config_path(path, MAX_PATH) && ds5_controller_config_write(path, &config);
}

int ds5_controller_config_load(DS5Controller *c)
{
    DS5Config config;
    if (!c || !load_config_path(&config))
        return 0;
    ds5_controller_set_config(c, &config);
    return 1;
}
