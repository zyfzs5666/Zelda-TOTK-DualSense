#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "ds5_controller.h"
#include "ds5_ipc.h"
#include "ds5_paths.h"
#include "ds5_audio.h"
#include "ds5_feedback.h"

#include <stdbool.h>
#include <stdarg.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef int (*SDL_RumbleGamepadFn)(void *gamepad, uint16_t low, uint16_t high,
                                   uint32_t millis);
typedef int (*SDL_RumbleGamepadTriggersFn)(void *gamepad, uint16_t left,
                                           uint16_t right, uint32_t millis);
typedef int16_t (*SDL_GetGamepadAxisFn)(void *gamepad, int axis);
typedef int (*InputCameraContextFn)(void);
typedef uint64_t (*InputButtonsLastFn)(void);
typedef int (*InputGameplayActiveFn)(void);
typedef int (*PlayerPositionFn)(float xyz[3]);
typedef struct { uint32_t format; int channels, freq; } GameAudioSpec;
typedef bool (*SDL_PutAudioStreamDataFn)(void *stream, const void *buf, int len);
typedef bool (*SDL_GetAudioStreamFormatFn)(void *stream, GameAudioSpec *src, GameAudioSpec *dst);

static int g_trace;
static wchar_t g_log_path[MAX_PATH];
static HANDLE g_main_thread;
static volatile LONG g_shutdown;
static CRITICAL_SECTION g_log_lock;
static int g_log_lock_ready;
static DS5Controller *g_controller;
static DS5Audio *g_audio;
static DS5IPC *g_ipc;
static HANDLE g_ipc_mutex;
static HANDLE g_ipc_event;
static SDL_RumbleGamepadFn g_real_rumble;
static SDL_RumbleGamepadTriggersFn g_real_trigger_rumble;
static SDL_RumbleGamepadFn *g_rumble_slot;
static SDL_RumbleGamepadTriggersFn *g_trigger_slot;
static SDL_GetGamepadAxisFn g_real_get_axis;
static SDL_PutAudioStreamDataFn g_real_put_audio;
static SDL_PutAudioStreamDataFn *g_put_audio_slot;
static SDL_GetAudioStreamFormatFn g_get_audio_format;
static SDL_GetGamepadAxisFn *g_axis_slot;
static InputCameraContextFn g_input_camera_context;
static InputButtonsLastFn g_input_buttons_last;
static InputGameplayActiveFn g_input_gameplay_active;
static PlayerPositionFn g_player_position;
static volatile LONG g_connected;
static volatile LONG g_right_trigger_axis;
static volatile LONG g_left_trigger_axis;

static volatile LONG g_rumble_seen;
static HANDLE g_event_csv;
static CRITICAL_SECTION g_csv_lock;
static int g_csv_lock_ready;
static DS5Config g_current_config;
static float g_last_player_pos[3];
static uint64_t g_last_player_sample;
static float g_player_speed;
static float g_vertical_speed;
static int g_airborne_action;
static int g_previous_motion_verb = -1;
static uint64_t g_player_actor;
static int g_airborne;
static uint64_t g_airborne_since;
static float g_airborne_peak_y;
static float g_max_fall_speed;
static int g_action_verbs[5] = {-1, -1, -1, -1, -1};
static int g_action_valid;
static int g_action_probe_logged;
static int g_last_bow_bucket = -1;
static int g_last_bow_active;
static uint64_t g_bow_charge_start;
static int g_bow_tension_fired;
static uint64_t g_shield_rise_start;
static int g_shield_active;
static int g_runtime_121;

enum { SURFACE_SWIM_VERB_121 = 97 };

static void bridge_log(const char *format, ...);

static float bridge_clampf(float value, float low, float high)
{
    return value < low ? low : value > high ? high : value;
}

static int guest_read(uint64_t address, void *out, size_t size)
{
    SIZE_T got = 0;
    return address >= 0x10000 &&
           ReadProcessMemory(GetCurrentProcess(), (LPCVOID)(uintptr_t)address,
                             out, size, &got) && got == size;
}

static uint64_t guest_pointer(uint64_t address)
{
    uint64_t value = 0;
    return guest_read(address, &value, sizeof value) ? value : 0;
}

static uint64_t player_actor_121(void)
{
    uint64_t module = guest_pointer(0x7000000000ull + 0x4728538ull);
    uint64_t scene = module ? guest_pointer(module + 0x1e8) : 0;
    int count = 0;
    if (!scene || !guest_read(scene + 0x50, &count, sizeof count) ||
        count < 14 || count > 256)
        return 0;
    uint64_t comps = guest_pointer(scene + 0x58);
    uint64_t resident = comps ? guest_pointer(comps + 13 * 8) : 0;
    if (!resident || !guest_read(resident + 0x20, &count, sizeof count) ||
        count < 1 || count > 64)
        return 0;
    uint64_t links = guest_pointer(resident + 0x28);
    for (int i = 0; links && i < count; i++) {
        uint64_t data = guest_pointer(links + (uint64_t)i * 0x70 + 8);
        uint64_t actor = data ? guest_pointer(data + 0x40) : 0;
        uint64_t name = actor ? guest_pointer(actor + 0x218) : 0;
        char text[7] = {0};
        if (name && guest_read(name, text, 7) && !memcmp(text, "Player", 7))
            return actor;
    }
    return 0;
}

static int read_action_candidate(uint64_t actor, uint64_t component_offset,
                                 int verbs[5], uint64_t *components_out,
                                 uint64_t *as_out)
{
    uint64_t components = guest_pointer(actor + component_offset);
    uint64_t as = components ? guest_pointer(components + 0x158) : 0;
    uint64_t vtable = as ? guest_pointer(as) : 0;
    if (vtable < 0x7000000000ull || vtable >= 0x7100000000ull)
        return 0;
    int score = 0;
    for (int i = 0; i < 5; i++) {
        uint64_t slot = guest_pointer(as + 0x1f0 + (uint64_t)i * 8);
        int verb = -1;
        if (slot && guest_read(slot + 0x28, &verb, sizeof verb)) {
            if (verb == 284)
                guest_read(slot + 0x4c, &verb, sizeof verb);
            if (verb < 0 || verb > 284)
                verb = -1;
            if (verb > 0)
                score++;
        }
        verbs[i] = verb;
    }
    *components_out = components;
    *as_out = as;
    return score;
}

static void sample_action_verbs(void)
{
    static uint64_t sampled_at;
    uint64_t now = GetTickCount64();
    if (sampled_at && now - sampled_at < 7)
        return;
    sampled_at = now;
    uint64_t actor = player_actor_121();
    g_player_actor = actor;
    if (!actor) {
        g_action_valid = 0;
        return;
    }
    int a[5] = {-1, -1, -1, -1, -1};
    int b[5] = {-1, -1, -1, -1, -1};
    uint64_t ca = 0, aa = 0, cb = 0, ab = 0;
    int score228 = read_action_candidate(actor, 0x228, a, &ca, &aa);
    int score220 = read_action_candidate(actor, 0x220, b, &cb, &ab);
    if (!g_action_probe_logged && (score228 || score220)) {
        g_action_probe_logged = 1;
        bridge_log("action probe: actor=%llx +228 comps=%llx as=%llx verbs=%d %d %d %d %d; "
                   "+220 comps=%llx as=%llx verbs=%d %d %d %d %d",
                   (unsigned long long)actor, (unsigned long long)ca,
                   (unsigned long long)aa, a[0], a[1], a[2], a[3], a[4],
                   (unsigned long long)cb, (unsigned long long)ab,
                   b[0], b[1], b[2], b[3], b[4]);
    }
    if (score228 <= 0 && score220 <= 0) {
        g_action_valid = 0;
        return;
    }
    const int *best = score228 > 0 ? a : b;
    g_action_valid = 1;
    memcpy(g_action_verbs, best, sizeof g_action_verbs);
}

static void update_foot_contacts(int menu_open)
{
    enum { FOOT_DOWN = 0x2, FOOT_HAS_COLLISION = 0x20 };
    static DS5FootTracker tracker;
    static uint64_t owner, entries, record[2];
    static unsigned contacts_logged;
    uint64_t component = 0, list = 0;
    int count = 0;
    if (g_player_actor && g_input_gameplay_active && g_input_gameplay_active()) {
        uint64_t components = guest_pointer(g_player_actor + 0x228);
        component = components ? guest_pointer(components + 0x468) : 0;
        if (component && guest_pointer(component + 0x18) == g_player_actor &&
            guest_read(component + 0x28, &count, sizeof count) &&
            count >= 2 && count <= 16)
            list = guest_pointer(component + 0x30);
    }

    if (owner != component || entries != list) {
        owner = component;
        entries = list;
        record[0] = record[1] = 0;
    }
    if (entries && (!record[0] || !record[1])) {
        static const char names[2][8] = {"Ankle_L", "Ankle_R"};
        for (int i = 0; i < count; ++i) {
            uint64_t candidate = guest_pointer(entries + (uint64_t)i * 8);
            char label[8];
            if (!candidate || !guest_read(guest_pointer(candidate), label, sizeof label))
                continue;
            for (unsigned side = 0; side < 2; ++side)
                if (!memcmp(label, names[side], sizeof label))
                    record[side] = candidate;
        }
    }

    struct {
        uint32_t flags;
        float stamp;
        uint32_t reserved[2];
        uint32_t material;
        uint32_t submaterial;
    } foot[2];
    if (!record[0] || !record[1] ||
        !guest_read(record[0] + 0x70, &foot[0], sizeof foot[0]) ||
        !guest_read(record[1] + 0x70, &foot[1], sizeof foot[1]) ||
        !isfinite(foot[0].stamp) || !isfinite(foot[1].stamp)) {
        tracker = (DS5FootTracker){0};
        record[0] = record[1] = 0;
        return;
    }

    DS5FootState feet[2] = {
        {foot[0].stamp, (foot[0].flags & FOOT_DOWN) != 0},
        {foot[1].stamp, (foot[1].flags & FOOT_DOWN) != 0}
    };
    /* The recorded main action for walking and running is 1 at every speed.
       Carry the actual verb for diagnostics and consume edges while in other actions. */
    unsigned contacts = ds5_feedback_contacts(&tracker, owner, record, feet,
        !menu_open && g_action_valid && g_last_player_sample && g_previous_motion_verb == 1);
    if (g_player_speed < g_current_config.foot_pulse.threshold)
        return;
    for (unsigned side = 0; side < 2; ++side) {
        if (!(contacts & (1u << side)))
            continue;
        DS5Ground ground = foot[side].flags & FOOT_HAS_COLLISION ?
            ds5_feedback_ground(foot[side].material, foot[side].submaterial) : DS5_GROUND_UNKNOWN;
        DS5FeedbackEvent event = {
            .time_us = ds5_controller_clock_us(), .kind = DS5_FEEDBACK_FOOT,
            .type = DS5_EVENT_FOOTSTEP, .detail = (unsigned)g_previous_motion_verb,
            .ground = ground, .strength = 1.0f, .direction = side ? 1.0f : -1.0f,
            .speed = g_player_speed
        };
        int queued = ds5_controller_feedback(g_controller, &event);
        if (contacts_logged++ < 300)
            bridge_log("foot contact: t=%llu %s %.2f m/s gait=%u %s %u/%u stamp=%.3f queued=%d",
                       (unsigned long long)event.time_us, side ? "right" : "left",
                       event.speed, (unsigned)ds5_feedback_gait(event.speed),
                       ds5_ground_name_en(ground), foot[side].material, foot[side].submaterial,
                       foot[side].stamp, queued);
    }
}

enum {
    UI_POUCH, UI_PAUSE, UI_MAP, UI_MAP_BG, UI_MAP_OVERLAY, UI_SHORTCUT, UI_SCREEN_COUNT
};

static int sample_menu_121(DS5MenuState *state)
{
    static const uint32_t vtable[UI_SCREEN_COUNT] = {
        0x43e6550, 0x43e4b48, 0x43e24a8, 0x43dd508, 0x43da0d8, 0x43e8330
    };
    const uint64_t main = 0x7000000000ull;
    static uint64_t previous_manager, scan_at, screens[UI_SCREEN_COUNT];
    uint64_t manager = guest_pointer(main + 0x471ae40);
    if (!manager || guest_pointer(manager) != main + 0x45d5278)
        return 0;
    uint64_t now = GetTickCount64();
    if (manager != previous_manager || now >= scan_at) {
        uint32_t count;
        uint64_t list[128];
        uint64_t entries = guest_pointer(manager + 0x10);
        if (!guest_read(manager + 8, &count, sizeof count) || count == 0 ||
            count > sizeof list / sizeof *list ||
            !guest_read(entries, list, count * sizeof *list) ||
            entries != guest_pointer(manager + 0x10))
            return 0;
        uint64_t found[UI_SCREEN_COUNT] = {0};
        for (unsigned i = 0; i < count; ++i) {
            uint64_t tag = guest_pointer(list[i]);
            for (unsigned j = 0; j < UI_SCREEN_COUNT; ++j) {
                if (tag != main + vtable[j])
                    continue;
                if (j == UI_MAP_BG) {
                    char name[sizeof "AppMenuBG_00"];
                    uint64_t layout = guest_pointer(list[i] + 0x28);
                    if (!guest_read(guest_pointer(layout + 0x30), name, sizeof name) ||
                        memcmp(name, "AppMenuBG_00", sizeof name))
                        continue;
                }
                found[j] = list[i];
            }
        }
        memcpy(screens, found, sizeof screens);
        previous_manager = manager;
        scan_at = now + 200;
    }
    uint8_t open[UI_SCREEN_COUNT] = {0};
    for (unsigned i = 0; i < UI_SCREEN_COUNT; ++i) {
        uint8_t status;
        if (screens[i] && !guest_read(screens[i] + 0x16e, &status, sizeof status))
            return 0;
        open[i] = screens[i] && status == 2;
    }
    if (open[UI_MAP] && open[UI_MAP_BG] && open[UI_MAP_OVERLAY])
        state->session = UI_MAP + 1;
    else if (open[UI_PAUSE])
        state->session = UI_PAUSE + 1;
    else if (open[UI_SHORTCUT])
        state->session = UI_SHORTCUT + 1;

    uint64_t box = guest_pointer(manager + 0x3f8);
    uint64_t control = guest_pointer(box + 0x28);
    uint64_t node = guest_pointer(control + 0x58);
    uint64_t focus_screen = guest_pointer(node + 0x20);
    if (state->session && node && focus_screen) {
        uint8_t status = 0;
        if (guest_read(focus_screen + 0x16e, &status, 1) && status == 2 &&
            node == guest_pointer(control + 0x58))
            state->focus = node;
    }
    if (state->session == UI_PAUSE + 1) {
        if (open[UI_POUCH]) {
            uint32_t tab, dialog;
            if (!guest_read(screens[UI_POUCH] + 0x5e4, &tab, sizeof tab) || tab > 32 ||
                !guest_read(screens[UI_POUCH] + 0x574, &dialog, sizeof dialog) || dialog > 1)
                return 0;
            state->page = 1 + tab;
            state->dialog = dialog;
        } else if (state->focus) {
            state->page = focus_screen;
        }
    } else if (state->session == UI_MAP + 1) {
        state->map_valid = guest_read(screens[UI_MAP] + 0x2c8, state->map_position,
                                     sizeof state->map_position) &&
            isfinite(state->map_position[0]) && isfinite(state->map_position[1]);
        state->dialog = state->focus && focus_screen == screens[UI_MAP];
    }

    /* EquipmentUser uses BaseProcLink slots 0 (weapon), 3 (bow), 4 (shield). */
    uint64_t actor = g_player_actor;
    uint64_t equipment = actor ? guest_pointer(guest_pointer(actor + 0x228) + 0x230) : 0;
    if (equipment) {
        static const unsigned slots[] = {0, 3, 4};
        for (unsigned index = 0; index < sizeof slots / sizeof *slots; ++index) {
            uint64_t slot = equipment + 0x20 + slots[index] * 0x18;
            uint64_t link;
            uint32_t id, live_id;
            if (!guest_read(slot + 0x08, &link, sizeof link) ||
                !guest_read(slot + 0x10, &id, sizeof id))
                continue;
            if (link && (!guest_read(link + 0x48, &live_id, sizeof live_id) || live_id != id ||
                         !guest_pointer(link + 0x40)))
                continue;
            state->equipped[index] = link && id != UINT32_MAX ? id : 0;
            state->equipment_valid |= 1u << index;
        }
    }
    return 1;
}

static int update_menu_feedback(void)
{
    static DS5MenuTracker tracker;
    static uint64_t sampled_at, choice_at, last_repeat;
    static uint64_t samples, sample_total, sample_max;
    static uint64_t previous_actor;
    static unsigned last_buttons, choice, logged;
    uint64_t now = ds5_controller_clock_us();
    if (!g_runtime_121 || now - sampled_at < 10000)
        return tracker.previous.session != 0;
    sampled_at = now;
    unsigned buttons = g_input_buttons_last ? (unsigned)g_input_buttons_last() & 3u : 0;
    unsigned pressed = buttons & ~last_buttons;
    last_buttons = buttons;
    if (pressed == 1 || pressed == 2) {
        choice = pressed;
        choice_at = now;
    }
    DS5MenuState state = {0};
    int sampled = sample_menu_121(&state);
    uint64_t elapsed = ds5_controller_clock_us() - now;
    sample_total += elapsed;
    if (elapsed > sample_max)
        sample_max = elapsed;
    if (++samples == 1500)
        bridge_log("menu poll: %llu samples, mean %.1f us, max %llu us on bridge worker",
                   (unsigned long long)samples, (double)sample_total / samples,
                   (unsigned long long)sample_max);
    if (!sampled)
        return tracker.previous.session != 0;
    if (previous_actor != g_player_actor) {
        previous_actor = g_player_actor;
        tracker.previous.equipment_valid = 0;
    }
    if (now - choice_at <= 230000)
        state.choice = choice;
    int dialog_changed = tracker.previous.dialog != state.dialog;
    DS5FeedbackEvent event;
    if (ds5_feedback_menu(&tracker, &state, &event)) {
        event.time_us = now;
        int repeat = ds5_feedback_menu_repeat(event.detail);
        int due = !repeat || now - last_repeat >=
                  (uint64_t)(g_current_config.menu_pulse.threshold * 1000.0f);
        int queued = due && g_current_config.menu.enabled &&
                     ds5_controller_feedback(g_controller, &event);
        if (queued && repeat)
            last_repeat = now;
        if (queued && logged++ < 220)
            bridge_log("menu state: t=%llu cue=%u session=%llu page=%llu focus=%llx dialog=%llu queued=%d",
                       (unsigned long long)now, event.detail, (unsigned long long)state.session,
                       (unsigned long long)state.page, (unsigned long long)state.focus,
                       (unsigned long long)state.dialog, queued);
    }
    if (dialog_changed)
        choice = 0;
    return state.session != 0;
}


__declspec(dllexport) void TotKDualSenseEvent(int event, float strength,
                                              float distance, int ground)
{
    if (g_controller && event >= 0 && event < DS5_EVENT_COUNT)
        ds5_controller_trigger(g_controller, (DS5EventType)event, strength,
                               distance, ground);
}

__declspec(dllexport) void TotKDualSenseHorseContact(int foot, float speed,
                                                     int ground)
{
    if (g_controller)
        ds5_controller_horse_contact(g_controller, foot, speed, ground);
}

__declspec(dllexport) void TotKDualSenseRainState(int level, int sheltered,
                                                  int underwater)
{
    if (!g_controller || !g_ipc)
        return;
    DS5GameContext context;
    ds5_controller_get_context(g_controller, &context);
    context.rain_level = level < 0 ? 0 : level > 100 ? 100 : level;
    context.rain_sheltered = sheltered != 0;
    context.rain_underwater = underwater != 0;
    ds5_controller_set_context(g_controller, &context);
}

__declspec(dllexport) void TotKDualSenseNativeRumble(unsigned low, unsigned high,
                                                     unsigned millis)
{
    if (g_controller)
        ds5_controller_native_rumble(g_controller, (uint16_t)low,
                                     (uint16_t)high, millis);
}

static void bridge_log(const char *format, ...)
{
    if (!g_trace || !g_log_path[0])
        return;

    if (g_log_lock_ready)
        EnterCriticalSection(&g_log_lock);
    HANDLE file = CreateFileW(g_log_path, FILE_APPEND_DATA,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, NULL);
    if (file != INVALID_HANDLE_VALUE) {
        char line[1024];
        SYSTEMTIME st;
        GetLocalTime(&st);
        int n = snprintf(line, sizeof line, "%04u-%02u-%02u %02u:%02u:%02u.%03u ",
                         st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute,
                         st.wSecond, st.wMilliseconds);
        va_list args;
        va_start(args, format);
        int m = vsnprintf(line + n, sizeof line - (size_t)n, format, args);
        va_end(args);
        if (m < 0)
            m = 0;
        n += m;
        if (n > (int)sizeof line - 3)
            n = sizeof line - 3;
        line[n++] = '\r';
        line[n++] = '\n';
        DWORD written = 0;
        WriteFile(file, line, (DWORD)n, &written, NULL);
        CloseHandle(file);
    }
    if (g_log_lock_ready)
        LeaveCriticalSection(&g_log_lock);
}

static void csv_event(unsigned low, unsigned high, unsigned millis, int context)
{
    if (!g_trace || !g_csv_lock_ready)
        return;
    EnterCriticalSection(&g_csv_lock);
    if (!g_event_csv) {
        wchar_t path[MAX_PATH];
        if (!ds5_data_path(path, MAX_PATH, L"ds5_events.csv")) {
            LeaveCriticalSection(&g_csv_lock);
            return;
        }
        g_event_csv = CreateFileW(path, FILE_APPEND_DATA,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                                  OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (g_event_csv == INVALID_HANDLE_VALUE) {
            g_event_csv = NULL;
            LeaveCriticalSection(&g_csv_lock);
            return;
        }
        if (GetFileSize(g_event_csv, NULL) == 0) {
            const char *header =
                "ticks_ms,low,high,millis,context,speed_mps,player_x,player_y,player_z\r\n";
            DWORD written;
            WriteFile(g_event_csv, header, (DWORD)strlen(header), &written, NULL);
        }
    }
    char line[256];
    int n = snprintf(line, sizeof line,
                     "%llu,%u,%u,%u,%d,%.3f,%.3f,%.3f,%.3f\r\n",
                     (unsigned long long)GetTickCount64(), low, high, millis,
                     context, g_player_speed, g_last_player_pos[0],
                     g_last_player_pos[1], g_last_player_pos[2]);
    if (n > 0) {
        DWORD written = 0;
        WriteFile(g_event_csv, line, (DWORD)n, &written, NULL);
    }
    LeaveCriticalSection(&g_csv_lock);
}

static void *find_import(HMODULE module, const char *dll_name, const char *function,
                         void ***slot_out)
{
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)module;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE)
        return NULL;
    IMAGE_NT_HEADERS64 *nt = (IMAGE_NT_HEADERS64 *)((uint8_t *)module + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE ||
        nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC)
        return NULL;
    IMAGE_DATA_DIRECTORY dir =
        nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress || dir.Size < sizeof(IMAGE_IMPORT_DESCRIPTOR))
        return NULL;
    IMAGE_IMPORT_DESCRIPTOR *desc =
        (IMAGE_IMPORT_DESCRIPTOR *)((uint8_t *)module + dir.VirtualAddress);
    for (; desc->Name; desc++) {
        const char *name = (const char *)module + desc->Name;
        if (_stricmp(name, dll_name))
            continue;
        IMAGE_THUNK_DATA64 *orig =
            (IMAGE_THUNK_DATA64 *)((uint8_t *)module +
                                   (desc->OriginalFirstThunk ? desc->OriginalFirstThunk
                                                             : desc->FirstThunk));
        IMAGE_THUNK_DATA64 *iat =
            (IMAGE_THUNK_DATA64 *)((uint8_t *)module + desc->FirstThunk);
        for (; orig->u1.AddressOfData; orig++, iat++) {
            if (IMAGE_SNAP_BY_ORDINAL64(orig->u1.Ordinal))
                continue;
            IMAGE_IMPORT_BY_NAME *entry =
                (IMAGE_IMPORT_BY_NAME *)((uint8_t *)module + orig->u1.AddressOfData);
            if (!strcmp((const char *)entry->Name, function)) {
                *slot_out = (void **)&iat->u1.Function;
                return (void *)iat->u1.Function;
            }
        }
    }
    return NULL;
}

static void patch_slot(void **slot, void *replacement)
{
    DWORD old = 0;
    if (VirtualProtect(slot, sizeof *slot, PAGE_READWRITE, &old)) {
        InterlockedExchangePointer((PVOID volatile *)slot, replacement);
        VirtualProtect(slot, sizeof *slot, old, &old);
        FlushInstructionCache(GetCurrentProcess(), slot, sizeof *slot);
    }
}

static int hook_rumble(void *gamepad, uint16_t low, uint16_t high, uint32_t millis)
{
    if (g_controller && InterlockedCompareExchange(&g_connected, 0, 0)) {
        LONG seen = InterlockedIncrement(&g_rumble_seen);
        if (seen <= 24)
            bridge_log("game rumble #%ld low=%u high=%u ms=%u context=%d",
                       seen, low, high, millis,
                       g_input_camera_context ? g_input_camera_context() : -1);
        csv_event(low, high, millis,
                  g_input_camera_context ? g_input_camera_context() : -1);
        ds5_controller_native_rumble(g_controller, low, high, millis);
    } else if (g_real_rumble) {
        return g_real_rumble(gamepad, low, high, millis);
    }
    return 1;
}

static int hook_trigger_rumble(void *gamepad, uint16_t left, uint16_t right,
                               uint32_t millis)
{
    /* The game's Xbox impulse-trigger path is intentionally not translated to
       DualSense trigger resistance. It is a different semantic channel. */
    if (g_controller && InterlockedCompareExchange(&g_connected, 0, 0))
        return 0;
    return g_real_trigger_rumble
               ? g_real_trigger_rumble(gamepad, left, right, millis)
               : 0;
}

static int16_t hook_get_axis(void *gamepad, int axis)
{
    int16_t value = g_real_get_axis ? g_real_get_axis(gamepad, axis) : 0;
    if (axis == 4) /* SDL_GAMEPAD_AXIS_LEFT_TRIGGER */
        InterlockedExchange(&g_left_trigger_axis, value);
    if (axis == 5) /* SDL_GAMEPAD_AXIS_RIGHT_TRIGGER */
        InterlockedExchange(&g_right_trigger_axis, value);
    return value;
}

static bool hook_put_audio(void *stream, const void *buffer, int length)
{
    static SRWLOCK format_lock = SRWLOCK_INIT;
    static void *last_stream;
    static GameAudioSpec spec;
    static uint64_t checked_at;
    bool ok = g_real_put_audio(stream, buffer, length);
    if (ok && length > 0 && g_get_audio_format &&
        !InterlockedCompareExchange(&g_shutdown, 0, 0) &&
        TryAcquireSRWLockExclusive(&format_lock)) {
        uint64_t now = ds5_audio_clock_ms();
        if (stream != last_stream || !checked_at || now - checked_at > 2000) {
            spec = (GameAudioSpec){0};
            if (!g_get_audio_format(stream, &spec, NULL))
                spec = (GameAudioSpec){0};
            last_stream = stream;
            checked_at = now;
        }
        GameAudioSpec input = spec;
        ReleaseSRWLockExclusive(&format_lock);
        /* SDL3 native little-endian F32 and S16. */
        const int float32 = input.format == 0x8120u;
        if ((float32 || input.format == 0x8010u) &&
            input.channels >= 1 && input.channels <= 8 && input.freq > 0) {
            unsigned stride = (float32 ? sizeof(float) : sizeof(int16_t)) *
                              (unsigned)input.channels;
            if ((unsigned)length % stride == 0)
                ds5_audio_game_block(buffer, (unsigned)length / stride,
                                      (unsigned)input.channels, (unsigned)input.freq, float32);
        }
    }
    return ok;
}

static void install_hooks(HMODULE main_module)
{
    void **slot = NULL;
    void *original = find_import(main_module, "SDL3.dll", "SDL_PutAudioStreamData", &slot);
    HMODULE sdl = GetModuleHandleW(L"SDL3.dll");
    if (original && sdl) {
        g_get_audio_format = (SDL_GetAudioStreamFormatFn)GetProcAddress(sdl, "SDL_GetAudioStreamFormat");
        if (g_get_audio_format) {
            g_real_put_audio = (SDL_PutAudioStreamDataFn)original;
            g_put_audio_slot = (SDL_PutAudioStreamDataFn *)slot;
            patch_slot(slot, (void *)hook_put_audio);
            bridge_log("IAT: observing game SDL audio playback for footstep texture");
        }
    }

    slot = NULL;
    original = find_import(main_module, "SDL3.dll", "SDL_RumbleGamepad", &slot);
    if (!original) {
        bridge_log("IAT: SDL_RumbleGamepad not found");
        return;
    }
    g_real_rumble = (SDL_RumbleGamepadFn)original;
    g_rumble_slot = (SDL_RumbleGamepadFn *)slot;
    patch_slot(slot, (void *)hook_rumble);
    bridge_log("IAT: hooked SDL_RumbleGamepad at %p -> %p", original, hook_rumble);

    slot = NULL;
    original = find_import(main_module, "SDL3.dll", "SDL_RumbleGamepadTriggers", &slot);
    if (original) {
        g_real_trigger_rumble = (SDL_RumbleGamepadTriggersFn)original;
        g_trigger_slot = (SDL_RumbleGamepadTriggersFn *)slot;
        patch_slot(slot, (void *)hook_trigger_rumble);
        bridge_log("IAT: hooked SDL_RumbleGamepadTriggers at %p", original);
    }
    slot = NULL;
    original = find_import(main_module, "SDL3.dll", "SDL_GetGamepadAxis", &slot);
    if (original) {
        g_real_get_axis = (SDL_GetGamepadAxisFn)original;
        g_axis_slot = (SDL_GetGamepadAxisFn *)slot;
        patch_slot(slot, (void *)hook_get_axis);
        bridge_log("IAT: observing SDL_GetGamepadAxis at %p", original);
    }
}

static void remove_hooks(void)
{
    if (g_put_audio_slot && g_real_put_audio)
        patch_slot((void **)g_put_audio_slot, (void *)g_real_put_audio);
    g_put_audio_slot = NULL;
    if (g_rumble_slot && g_real_rumble)
        patch_slot((void **)g_rumble_slot, (void *)g_real_rumble);
    if (g_trigger_slot && g_real_trigger_rumble)
        patch_slot((void **)g_trigger_slot, (void *)g_real_trigger_rumble);
    if (g_axis_slot && g_real_get_axis)
        patch_slot((void **)g_axis_slot, (void *)g_real_get_axis);
    g_rumble_slot = NULL;
    g_trigger_slot = NULL;
    g_axis_slot = NULL;
}

static int function_signature(HMODULE module, uint32_t rva, const uint8_t *sig,
                              size_t size, void **function)
{
    const uint8_t *p = (const uint8_t *)module + rva;
    MEMORY_BASIC_INFORMATION info;
    if (!VirtualQuery(p, &info, sizeof info) || info.AllocationBase != module ||
        info.State != MEM_COMMIT || (info.Protect & (PAGE_NOACCESS | PAGE_GUARD)) ||
        size > info.RegionSize - (size_t)(p - (const uint8_t *)info.BaseAddress))
        return 0;
    for (size_t i = 0; i < size; i++)
        if (__atomic_load_n(&p[i], __ATOMIC_RELAXED) != sig[i])
            return 0;
    *function = (void *)p;
    return 1;
}

static void resolve_runtime_state(HMODULE main_module)
{
    static const uint8_t camera_sig[] = {
        0x56, 0x48, 0x83, 0xec, 0x20, 0x8b, 0x0d, 0x05,
        0x1a, 0x40, 0x01, 0x83, 0xf9, 0xfe, 0x75, 0x14
    };
    static const uint8_t buttons_sig[] = {
        0x48, 0x8b, 0x05, 0x31, 0x27, 0x82, 0x01, 0xc3,
        0x0f, 0x1f, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00
    };
    void *fn = NULL;
    if (function_signature(main_module, 0xc7015f0, camera_sig,
                           sizeof camera_sig, &fn))
        g_input_camera_context = (InputCameraContextFn)fn;
    fn = NULL;
    if (function_signature(main_module, 0xc74b000, buttons_sig,
                           sizeof buttons_sig, &fn))
        g_input_buttons_last = (InputButtonsLastFn)fn;
    static const uint8_t gameplay_sig[] = {
        0x56, 0x48, 0x83, 0xec, 0x20, 0x31, 0xf6, 0x83,
        0x3d, 0xd2, 0x2b, 0x82, 0x01, 0x00, 0x75, 0x1f
    };
    fn = NULL;
    if (function_signature(main_module, 0xc74ab20, gameplay_sig,
                           sizeof gameplay_sig, &fn))
        g_input_gameplay_active = (InputGameplayActiveFn)fn;
    static const uint8_t position_sig[] = {
        0x41, 0x57, 0x41, 0x56, 0x41, 0x54, 0x56, 0x57,
        0x55, 0x53, 0x48, 0x83, 0xec, 0x30, 0x48, 0x8b
    };
    fn = NULL;
    if (function_signature(main_module, 0xc72d8b0, position_sig,
                           sizeof position_sig, &fn))
        g_player_position = (PlayerPositionFn)fn;
    unsigned game_version = 0;
    g_runtime_121 = g_player_position && g_input_buttons_last &&
        guest_read((uintptr_t)main_module + 0xd427778, &game_version, sizeof game_version) &&
        game_version == 121;
    bridge_log("runtime state: camera=%p buttons=%p gameplay=%p position=%p ui121=%d",
               g_input_camera_context, g_input_buttons_last,
               g_input_gameplay_active, g_player_position, g_runtime_121);
}

static void update_game_motion(uint64_t now_us)
{
    if (!g_player_position || (g_input_gameplay_active && !g_input_gameplay_active())) {
        g_last_player_sample = 0;
        g_player_speed = g_vertical_speed = 0.0f;
        g_airborne = 0;
        return;
    }
    if (g_last_player_sample && now_us - g_last_player_sample < 45000)
        return;
    float pos[3];
    if (!g_player_position(pos) || !isfinite(pos[0]) ||
        !isfinite(pos[1]) || !isfinite(pos[2])) {
        g_last_player_sample = 0;
        g_player_speed = g_vertical_speed = 0.0f;
        return;
    }
    if (g_last_player_sample) {
        float dt = (now_us - g_last_player_sample) * 1e-6f;
        float dx = pos[0] - g_last_player_pos[0];
        float dy = pos[1] - g_last_player_pos[1];
        float dz = pos[2] - g_last_player_pos[2];
        float distance = sqrtf(dx * dx + dy * dy + dz * dz);
        if (dt > 0.01f && dt < 0.2f && distance < 12.0f) {
            float vy = dy / dt;
            g_vertical_speed = vy;
            g_player_speed = sqrtf(dx * dx + dz * dz) / dt;
            if (!g_action_valid && !g_airborne && (vy > 1.3f || vy < -1.6f)) {
                g_airborne = 1;
                g_airborne_since = now_us;
                g_airborne_peak_y = fmaxf(pos[1], g_last_player_pos[1]);
                g_max_fall_speed = fmaxf(0.0f, -vy);
                bridge_log("player motion: airborne, vertical speed %.2f m/s", vy);
            }
            if (!g_action_valid && g_airborne) {
                g_airborne_peak_y = fmaxf(g_airborne_peak_y, pos[1]);
                g_max_fall_speed = fmaxf(g_max_fall_speed, -vy);
                float drop = g_airborne_peak_y - pos[1];
                if (now_us - g_airborne_since > 180000ull &&
                    fabsf(vy) < 0.34f && drop > 0.25f) {
                    float height_gain = bridge_clampf(drop / 7.0f, 0.0f, 1.0f);
                    float speed_gain = bridge_clampf(g_max_fall_speed / 12.0f, 0.0f, 1.0f);
                    float boost = 0.42f + height_gain * 1.15f + speed_gain * 0.45f;
                    if (g_audio)
                        ds5_audio_set_landing_boost(g_audio, boost, 320);
                    bridge_log("player motion: landing, drop %.2f m, fall %.2f m/s, audio gain %.2f",
                               drop, g_max_fall_speed, boost);
                    g_airborne = 0;
                    g_max_fall_speed = 0;
                } else if (now_us - g_airborne_since > 5000000ull) {
                    g_airborne = 0;
                    g_max_fall_speed = 0;
                }
            }
        } else {
            g_airborne = g_airborne_action = 0;
            g_previous_motion_verb = -1;
            g_player_speed = g_vertical_speed = 0.0f;
        }
    }
    memcpy(g_last_player_pos, pos, sizeof pos);
    g_last_player_sample = now_us;
    if (g_ipc_mutex && WaitForSingleObject(g_ipc_mutex, 20) == WAIT_OBJECT_0) {
        g_ipc->context.horse_speed = g_player_speed;
        g_ipc->context.horse_mounted =
            g_input_camera_context && g_input_camera_context() == 8;
        ReleaseMutex(g_ipc_mutex);
    }
}

static int is_airborne_verb(int verb)
{
    switch (verb) {
    case 5:   /* Glide */
    case 13:  /* Jump */
    case 15:  /* WallJump */
    case 16:  /* JumpToCeiling */
    case 17:  /* JumpOffCeiling */
    case 19:  /* AirDive */
    case 20:  /* GuideDive */
    case 33:  /* Fall */
    case 131: /* JumpAttack */
    case 173: /* InterruptFall */
    case 259: /* FallAttack */
        return 1;
    default:
        return 0;
    }
}

static void emit_game_event(DS5EventType type, DS5FeedbackKind kind, int verb,
                            float strength, DS5Ground ground)
{
    DS5FeedbackEvent event = {
        .time_us = ds5_controller_clock_us(), .kind = kind, .type = type,
        .detail = (unsigned)verb, .strength = strength, .ground = ground,
        .speed = g_player_speed
    };
    ds5_controller_feedback(g_controller, &event);
}

static void update_jump_feedback(void)
{
    static float peak_y, fastest_fall;
    int verb = g_action_valid && g_last_player_sample ? g_action_verbs[0] : -1;
    int in_air = is_airborne_verb(verb);
    float y = g_last_player_pos[1];
    if (in_air && !g_airborne_action) {
        peak_y = y;
        fastest_fall = 0.0f;
        if (verb == 13 && g_previous_motion_verb >= 0) {
            emit_game_event(DS5_EVENT_JUMP, DS5_FEEDBACK_GENERIC, verb, 0.70f,
                            DS5_GROUND_UNKNOWN);
            bridge_log("jump haptic: takeoff, action %d", verb);
        }
    }
    if (in_air || g_airborne_action) {
        peak_y = fmaxf(peak_y, y);
        fastest_fall = fmaxf(fastest_fall, -g_vertical_speed);
    }
    if (verb == 32 && g_airborne_action &&
        g_previous_motion_verb != 131 && g_previous_motion_verb != 259) {
        float drop = fmaxf(0.0f, peak_y - y);
        float height = bridge_clampf(drop / 6.0f, 0.0f, 1.0f);
        float velocity = bridge_clampf(fastest_fall / 14.0f, 0.0f, 1.0f);
        float strength = 0.38f + 0.75f * height + 0.72f * velocity;
        emit_game_event(DS5_EVENT_LAND, DS5_FEEDBACK_GENERIC, verb, strength,
                        DS5_GROUND_UNKNOWN);
        bridge_log("jump haptic: landing, %.2f m drop, %.2f m/s, strength %.2f",
                   drop, fastest_fall, strength);
    }
    g_airborne_action = in_air;
    g_previous_motion_verb = verb;
}

static int update_swim_feedback(uint64_t now_us)
{
    static uint64_t previous_result;
    static int was_active;
    static int was_dash_down;
    static uint64_t dash_requested_until;
    static uint64_t dash_result;
    static uint64_t dash_expires;
    static float dash_start_speed;
    static float dash_previous_frame;
    enum {
        SWIM_CYCLE_HOLD_FLAG = 1u << 22,
        SWIM_DASH_START_FLAG = 1u << 12,
        SWIM_DASH_PUSH_FLAG = 1u << 4
    };
    uint64_t result = 0;
    uint32_t hold_flags[2] = {0};
    float frame = 0.0f;

    const int dash_down = g_input_buttons_last && (g_input_buttons_last() & (1ull << 1));
    if (g_previous_motion_verb == SURFACE_SWIM_VERB_121) {
        if (dash_down && !was_dash_down)
            dash_requested_until = now_us + 240000;
        /* Follow the body controller used by the game's AS event queries. */
        uint64_t components = guest_pointer(g_player_actor + 0x228);
        uint64_t model = guest_pointer(guest_pointer(components + 0x40) + 0x18);
        uint64_t animation = guest_pointer(model + 0x18);
        int controller_count = 0;
        if (guest_read(animation + 0x18, &controller_count, sizeof controller_count) &&
            controller_count > 0 && controller_count <= 64) {
            uint64_t controller = guest_pointer(guest_pointer(animation + 0x20));
            result = guest_pointer(controller + 0x60);
            if (!guest_read(result + 0x40, hold_flags, sizeof hold_flags) ||
                !guest_read(controller + 0xf8, &frame, sizeof frame) || !isfinite(frame)) {
                result = 0;
                hold_flags[0] = hold_flags[1] = 0;
            }
        }
    } else {
        dash_requested_until = 0;
    }
    was_dash_down = dash_down;

    /* The observed swim loop raises AS hold event 54 once per cycle. */
    int active = (hold_flags[1] & SWIM_CYCLE_HOLD_FLAG) != 0;
    int contact = result && result == previous_result && active && !was_active;
    previous_result = result;
    was_active = active;
    if (dash_result && (result != dash_result || now_us >= dash_expires ||
                        frame + 1.0f < dash_previous_frame))
        dash_result = 0;

    /* Hold event 12 starts the windup. The clip moves to event 4 near frame 18. */
    if (result && dash_requested_until && now_us <= dash_requested_until &&
        (hold_flags[0] & SWIM_DASH_START_FLAG) && frame >= 0.0f && frame <= 4.0f) {
        dash_requested_until = 0;
        dash_result = result;
        dash_expires = now_us + 1100000;
        dash_start_speed = g_player_speed;
    }
    dash_previous_frame = frame;
    int accelerated = frame >= 3.0f && g_player_speed >= 2.6f &&
                      g_player_speed - dash_start_speed >= 0.8f;
    int dash_push = dash_result && (accelerated || (hold_flags[0] & SWIM_DASH_PUSH_FLAG));
    if (dash_push)
        dash_result = 0;
    if (!dash_push && (!contact || dash_result || g_player_speed < 0.25f))
        return 0;

    const float flow = bridge_clampf((g_player_speed - 0.20f) / 2.60f, 0.0f, 1.0f);
    DS5FootAudio audio;
    int matched = ds5_audio_contact_features(ds5_audio_clock_ms(), &audio);
    float strength = (dash_push ? 1.42f : 0.90f) + 0.55f * flow +
                     (matched ? 0.27f * audio.impact : 0.0f);
    emit_game_event(DS5_EVENT_SWIM, dash_push ? DS5_FEEDBACK_SWIM_DASH : DS5_FEEDBACK_GENERIC,
                    SURFACE_SWIM_VERB_121, strength, DS5_GROUND_WATER);
    bridge_log("swim haptic: %s, frame %.2f, %.2f m/s, audio=%s",
               dash_push ? (accelerated ? "dash push acceleration" : "dash push AS event 4")
                         : "AS event 54", frame, g_player_speed,
               matched ? "matched" : "fallback");
    return dash_push;
}

static void update_bow_trigger(void)
{
    int active = 0;
    int full_draw = 0;
    uint8_t effect[11] = {0};
    uint64_t now_us = GetTickCount64() * 1000ull;
    int aiming = 0;
    if (g_input_camera_context && g_input_buttons_last && g_last_player_sample) {
        int context = g_input_camera_context();
        uint64_t buttons = g_input_buttons_last();
        int bow_verb = 0;
        if (g_action_valid) {
            for (int i = 0; i < 5; i++)
                if (g_action_verbs[i] == 59 /*UseBow*/ ||
                    g_action_verbs[i] == 205 /*DrawnBow*/)
                    bow_verb = 1;
        }
        int right_axis = InterlockedCompareExchange(&g_right_trigger_axis, 0, 0);
        aiming = (context == 2 || bow_verb) &&
                 ((buttons & (1ull << 9)) || right_axis > 1200);
        if (aiming && g_current_config.right_trigger.enabled &&
            g_current_config.right_trigger.mode == DS5_TRIGGER_BOW &&
            InterlockedCompareExchange(&g_connected, 0, 0)) {
            if (!g_bow_charge_start)
                g_bow_charge_start = now_us;
            float charge = bridge_clampf((now_us - g_bow_charge_start) / 1100000.0f,
                                         0.0f, 1.0f);
            ds5_bow_trigger_effect(&g_current_config, charge, effect);
            active = 1;
            full_draw = charge >= 1.0f;
            if (!g_bow_tension_fired && full_draw) {
                g_bow_tension_fired = 1;
                ds5_controller_bow_tension(
                    g_controller, g_current_config.bow_tension_strength,
                    (uint32_t)g_current_config.bow_tension_ms);
                bridge_log("bow tension: full charge, strength %.2f, duration %.0f ms",
                           g_current_config.bow_tension_strength,
                           g_current_config.bow_tension_ms);
            }
        }
        static uint64_t last_no_aim_log;
        if ((buttons & (1ull << 9)) && !aiming &&
            now_us - last_no_aim_log > 500000ull) {
            bridge_log("R2 pressed but bow state inactive: context=%d verbs=%d,%d,%d,%d,%d valid=%d",
                       context, g_action_verbs[0], g_action_verbs[1],
                       g_action_verbs[2], g_action_verbs[3],
                       g_action_verbs[4], g_action_valid);
            last_no_aim_log = now_us;
        }
    }
    ds5_controller_set_bow_held(g_controller, full_draw);
    if (!active) {
        g_bow_charge_start = 0;
        g_bow_tension_fired = 0;
    }
    static uint8_t previous_effect[11];
    if (memcmp(previous_effect, effect, sizeof effect) != 0) {
        memcpy(previous_effect, effect, sizeof effect);
        ds5_controller_set_trigger_override(g_controller, 1, active ? effect : NULL);
    }
    int bucket = active ? (int)(bridge_clampf(
        (now_us - g_bow_charge_start) / 1100000.0f, 0.0f, 1.0f) * 10.0f) : -1;
    if (bucket != g_last_bow_bucket) {
        if (active)
            bridge_log("bow trigger: charge=%d%% mode=0x%02x verbs=%d,%d,%d,%d,%d",
                       bucket * 10, effect[0], g_action_verbs[0],
                       g_action_verbs[1], g_action_verbs[2],
                       g_action_verbs[3], g_action_verbs[4]);
        else if (g_last_bow_active)
            bridge_log("bow trigger released");
        g_last_bow_bucket = bucket;
        g_last_bow_active = active;
    }
}

static int is_melee_action(int verb)
{
    switch (verb) {
    case 67:  /* attack preparation and spinning charge */
    case 129: /* tracked basic/combo animation */
    case 131: /* jump attack */
    case 132: /* mounted jump attack */
    case 136: /* charge finisher observed for two-hand weapons */
    case 259: /* fall attack */
        return 1;
    default:
        return 0;
    }
}

static bool sample_melee_pose(DS5AttackSample *sample, char name[64])
{
    uint64_t actor = g_player_actor;
    uint64_t components = guest_pointer(actor + 0x228);
    uint64_t equipment = guest_pointer(components + 0x230);
    uint64_t link = guest_pointer(equipment + 0x28);
    uint64_t weapon = guest_pointer(link + 0x40);
    if (!weapon || !guest_read(guest_pointer(weapon + 0x218), name, 63))
        return false;
    sample->kind = ds5_attack_weapon_kind(name);
    if (sample->kind == DS5_WEAPON_UNKNOWN)
        return false;

    uint64_t model = guest_pointer(guest_pointer(components + 0x40) + 0x18);
    uint64_t animation = guest_pointer(model + 0x18);
    int count = 0;
    if (!guest_read(animation + 0x18, &count, sizeof count) || count < 1 || count > 64)
        return false;
    uint64_t controller = guest_pointer(guest_pointer(animation + 0x20));
    uint64_t graphs = guest_pointer(controller + 0x50);
    uint8_t index = 0xff;
    if (!guest_read(graphs + 0x95, &index, sizeof index) || index >= 4)
        return false;
    uint64_t graph_addr = graphs + 8 + 8 * index;
    uint64_t graph = guest_pointer(graph_addr);
    uint64_t result = guest_pointer(controller + 0x60);
    uint32_t flags[6];
    float verified_frame;
    if (!graph || !result ||
        !guest_read(controller + 0xf8, &sample->frame, sizeof sample->frame) ||
        !isfinite(sample->frame) || sample->frame < 0.0f ||
        !guest_read(result + 0x30, flags, sizeof flags) ||
        !guest_read(actor + 0x2b4, &sample->player, sizeof sample->player) ||
        !guest_read(weapon + 0x2b4, &sample->held, sizeof sample->held) ||
        !ds5_attack_pose_valid(&sample->player) || !ds5_attack_pose_valid(&sample->held) ||
        guest_pointer(equipment + 0x28) != link || guest_pointer(link + 0x40) != weapon ||
        guest_pointer(graph_addr) != graph ||
        !guest_read(controller + 0xf8, &verified_frame, sizeof verified_frame) ||
        sample->frame != verified_frame)
        return false;

    /* After an attack graph exits, verb 129 can persist for one more
       sample. Idle/walk graphs lack the observed melee hold flag. */
    if ((sample->verb == 129 && !(flags[4] & 0x101u)) ||
        (sample->verb == 136 && !(flags[4] & 0x20141u)))
        return true;
    sample->actor = actor;
    sample->weapon = weapon;
    sample->graph = graph;
    sample->charge = -1.0f;
    /* QueryASGetHoldEventAtCollision, QueryASGetHoldEventPreAttack,
       QueryASGetTriggerEventAttackCharge in TotK version 1.2.1. */
    sample->collision_window = (flags[4] & 1u) != 0;
    sample->pre_attack = (flags[5] & (1u << 16)) != 0;
    sample->charge_ready = (flags[0] & (1u << 1)) != 0;
    sample->charge_windup = (flags[5] & (1u << 23)) != 0;
    sample->floor_contact = (flags[5] & (1u << 22)) != 0;
    /* On the charged one-hand sequence, these persist after each
       flash/sound edge, so a render tick can miss the pulse safely. */
    sample->charge_first = (flags[4] & (1u << 4)) != 0;
    sample->charge_full = (flags[4] & (1u << 8)) != 0;
    return true;
}

static void update_attack_action(void)
{
    static DS5AttackTracker tracker;
    static uint64_t last_log_us, last_valid_us;
    static LARGE_INTEGER clock_frequency;
    static const char *const phase_names[] = {
        "idle", "prepare", "charge", "accelerate", "active", "recover"
    };
    if (!clock_frequency.QuadPart)
        QueryPerformanceFrequency(&clock_frequency);
    LARGE_INTEGER tick;
    QueryPerformanceCounter(&tick);
    uint64_t now = (uint64_t)((long double)tick.QuadPart * 1000000.0L /
                              clock_frequency.QuadPart);
    DS5AttackSample sample = {.time_us = now};
    DS5AttackPhase previous = tracker.phase;
    uint64_t last_strike = tracker.strike;
    bool gameplay = g_input_gameplay_active && g_input_gameplay_active() &&
                    g_last_player_sample && g_action_valid;
    char name[64] = {0};
    if (gameplay && is_melee_action(g_action_verbs[0])) {
        sample.verb = g_action_verbs[0];
        if (sample_melee_pose(&sample, name)) {
            last_valid_us = now;
        } else if (tracker.previous.graph && now - last_valid_us < 40000ull) {
            /* A transient mixed frame can be read while the game publishes its
               pose. Keep the existing strike and let its PCM target expire. */
            return;
        }
    }

    if (!sample.graph && !tracker.previous.graph)
        return;
    ds5_attack_update(&tracker, &sample);
    ds5_controller_attack_motion(g_controller, &tracker.signal, tracker.cue,
                                 tracker.cue_strength, tracker.impact_size, tracker.impact_spread);
    if (tracker.cue != DS5_ATTACK_CUE_NONE) {
        static const char *const cue_names[] = {
            "none", "charge-first", "charge-full", "jump-impact", "charge-impact"
        };
        bridge_log("melee cue=%s id=%llu weapon=%s verb=%d frame=%.2f strength=%.2f size_est=%.3f spread_est=%.3f",
                   cue_names[tracker.cue], (unsigned long long)tracker.strike, name,
                   sample.verb, sample.frame, tracker.cue_strength,
                   tracker.cue >= DS5_ATTACK_CUE_JUMP_IMPACT ? tracker.impact_size : 0.0f,
                   tracker.cue >= DS5_ATTACK_CUE_JUMP_IMPACT ? tracker.impact_spread : 0.0f);
    }
    if (tracker.strike != last_strike && previous != DS5_ATTACK_IDLE)
        bridge_log("melee end id=%llu t_us=%llu reason=next-strike",
                   (unsigned long long)last_strike, (unsigned long long)now);
    if (tracker.phase == DS5_ATTACK_IDLE) {
        bridge_log("melee end id=%llu t_us=%llu reason=%s",
                   (unsigned long long)last_strike, (unsigned long long)now,
                   gameplay ? "action-ended-or-pose-lost" : "gameplay-inactive");
        return;
    }
    if (previous != tracker.phase || last_strike != tracker.strike || now - last_log_us >= 45000) {
        DS5Status status;
        ds5_controller_get_status(g_controller, &status);
        bridge_log("melee %s id=%llu combo=%u t_us=%llu start_us=%llu weapon=%s kind=%d "
                   "verb=%d graph=%llx phase=%s frame=%.2f charge=%.2f "
                   "at=%d velocity(R/U/F)=%.2f/%.2f/%.2f speed=%.2f accel=%.1f "
                   "target(L/R)=%.3f/%.3f output(L/R)=%u/%u pcm=%d",
                   last_strike != tracker.strike ? "start" : "update",
                   (unsigned long long)tracker.strike, tracker.combo,
                   (unsigned long long)now, (unsigned long long)tracker.started_us,
                   name, sample.kind, sample.verb, (unsigned long long)sample.graph,
                   phase_names[tracker.phase], sample.frame,
                   tracker.charge, sample.collision_window, tracker.velocity[0],
                   tracker.velocity[1], tracker.velocity[2], tracker.speed,
                   tracker.acceleration, tracker.signal.level[0], tracker.signal.level[1],
                   status.left_output, status.right_output, status.pcm_output);
        last_log_us = now;
    }
}


static void update_shield_trigger(void)
{
    int active = 0;
    uint8_t effect[11] = {0};
    uint64_t now_us = GetTickCount64() * 1000ull;
    if (g_input_buttons_last && g_input_gameplay_active &&
        g_input_gameplay_active() && g_last_player_sample &&
        g_current_config.left_trigger.enabled &&
        g_current_config.left_trigger.mode == DS5_TRIGGER_SHIELD) {
        uint64_t buttons = g_input_buttons_last();
        int left_axis = InterlockedCompareExchange(&g_left_trigger_axis, 0, 0);
        int guard = (buttons & (1ull << 8)) != 0 || left_axis > 1200;
        if (guard) {
            if (!g_shield_rise_start)
                g_shield_rise_start = now_us;
            float rise = bridge_clampf((now_us - g_shield_rise_start) / 180000.0f,
                                       0.0f, 1.0f);
            float force = g_current_config.left_trigger.force *
                          (0.68f + 0.32f * rise);
            effect[0] = 0x01;
            effect[1] = (uint8_t)(g_current_config.left_trigger.start * 255.0f);
            effect[2] = (uint8_t)(force * 255.0f);
            active = 1;
        } else {
            g_shield_rise_start = 0;
        }
    } else {
        g_shield_rise_start = 0;
    }
    if (active != g_shield_active) {
        ds5_controller_set_trigger_override(g_controller, 0, active ? effect : NULL);
        bridge_log("shield trigger: %s verbs=%d,%d,%d,%d,%d",
                   active ? "guard resistance" : "released",
                   g_action_verbs[0], g_action_verbs[1], g_action_verbs[2],
                   g_action_verbs[3], g_action_verbs[4]);
        g_shield_active = active;
    } else if (active) {
        static uint8_t last_force;
        if (effect[2] > last_force + 2 || effect[2] + 2 < last_force) {
            ds5_controller_set_trigger_override(g_controller, 0, effect);
            last_force = effect[2];
        }
    }
}

static void apply_ipc_commands(void)
{
    DS5IPCCommand command;
    for (unsigned i = 0; i < 32 && ds5_ipc_pop_command(g_ipc, g_ipc_mutex, &command); ++i) {
        switch (command.type) {
        case DS5_IPC_FEEDBACK:
            ds5_controller_feedback(g_controller, &command.feedback);
            break;
        case DS5_IPC_EVENT:
            ds5_controller_trigger(g_controller, (DS5EventType)command.event,
                                   command.strength, command.distance, command.ground);
            break;
        case DS5_IPC_NATIVE:
            ds5_controller_native_rumble(g_controller, command.low, command.high,
                                         command.millis);
            break;
        case DS5_IPC_STOP:
            ds5_controller_stop(g_controller);
            break;
        case DS5_IPC_HORSE:
            ds5_controller_horse_contact(g_controller, command.foot, command.speed,
                                         command.ground);
            break;
        case DS5_IPC_TEST_RAIN:
            ds5_controller_test_rain(g_controller, command.event, command.right, command.foot);
            break;
        case DS5_IPC_TEST:
            ds5_controller_play_test(g_controller, (DS5TestEffect)command.event);
            break;
        case DS5_IPC_TRIGGER_OVERRIDE: {
            int all_zero = 1;
            for (int i = 0; i < 11; i++)
                all_zero &= command.trigger[i] == 0;
            ds5_controller_set_trigger_override(g_controller, command.right,
                                                all_zero ? NULL : command.trigger);
            break;
        }
        case DS5_IPC_AUDIO:
            ds5_controller_audio_haptic(g_controller, command.strength,
                                        command.distance, command.millis);
            break;
        case DS5_IPC_ATTACK:
            ds5_controller_attack(g_controller,
                                  (DS5AttackDirection)command.right,
                                  command.strength);
            break;
        case DS5_IPC_ALL_OFF:
            ds5_controller_set_trigger_override(g_controller, 0, NULL);
            ds5_controller_set_trigger_override(g_controller, 1, NULL);
            g_current_config.left_trigger.enabled = 0;
            g_current_config.right_trigger.enabled = 0;
            g_current_config.left_trigger.mode = DS5_TRIGGER_OFF;
            g_current_config.right_trigger.mode = DS5_TRIGGER_OFF;
            ds5_controller_set_config(g_controller, &g_current_config);
            if (WaitForSingleObject(g_ipc_mutex, 50) == WAIT_OBJECT_0) {
                g_ipc->config = g_current_config;
                InterlockedIncrement(&g_ipc->config_sequence);
                ReleaseMutex(g_ipc_mutex);
            }
            ds5_controller_emergency_off(g_controller);
            bridge_log("all haptics and trigger effects released");
            break;
        case DS5_IPC_BOW_TENSION:
            ds5_controller_bow_tension(g_controller, command.strength,
                                       command.millis);
            break;
        case DS5_IPC_SWIM_DASH:
            ds5_controller_swim_dash(g_controller, command.strength);
            break;
        }
    }
}

static DWORD WINAPI bridge_main(LPVOID parameter)
{
    (void)parameter;
    wchar_t trace[2];
    g_trace = GetEnvironmentVariableW(L"TOTK_DS5_TRACE", trace, 2) == 1 && trace[0] == L'1';
    if (g_trace)
        ds5_data_path(g_log_path, MAX_PATH, L"ds5_bridge.log");
    HMODULE main_module = GetModuleHandleW(NULL);
    resolve_runtime_state(main_module);
    void **rumble_slot = NULL;
    if (!g_runtime_121 || !g_input_camera_context || !g_input_gameplay_active ||
        !find_import(main_module, "SDL3.dll", "SDL_RumbleGamepad", &rumble_slot)) {
        bridge_log("Unsupported TotK Recomp layout or game data version");
        return 1;
    }
    bridge_log("bridge thread started; weapon motion PCM enabled");
    g_controller = ds5_controller_create();
    if (!g_controller) {
        bridge_log("cannot create HID controller (another owner may be active)");
        return 1;
    }
    g_ipc = ds5_ipc_create_server(&g_ipc_mutex, &g_ipc_event);
    if (!g_ipc) {
        bridge_log("cannot create shared-memory IPC");
        ds5_controller_destroy(g_controller);
        g_controller = NULL;
        return 1;
    }
    DS5Config config;
    DS5GameContext context;
    ds5_controller_get_config(g_controller, &config);
    ds5_controller_get_context(g_controller, &context);
    g_ipc->config = config;
    g_ipc->context = context;
    g_ipc->config_sequence = 1;
    g_current_config = config;
    g_audio = ds5_audio_create(g_controller);

    install_hooks(main_module);
    LONG config_seen = 1;
    int audio_logged = 0;
    int last_output_mode = -1;
    uint64_t last_audio_log = 0;
    int audio_events_logged = 0;
    uint64_t swim_dash_meter_until = 0;
    unsigned swim_dash_left_peak = 0, swim_dash_right_peak = 0;
    while (!InterlockedCompareExchange(&g_shutdown, 0, 0)) {
        uint64_t tick_us = GetTickCount64() * 1000ull;
        DWORD wait = WaitForSingleObject(g_ipc_event, 5);
        if (wait == WAIT_OBJECT_0 || wait == WAIT_TIMEOUT) {
            LONG config_now = InterlockedCompareExchange(&g_ipc->config_sequence, 0, 0);
            if (config_now != config_seen) {
                if (WaitForSingleObject(g_ipc_mutex, 100) == WAIT_OBJECT_0) {
                    config = g_ipc->config;
                    context = g_ipc->context;
                    ReleaseMutex(g_ipc_mutex);
                    ds5_controller_set_config(g_controller, &config);
                    ds5_controller_set_context(g_controller, &context);
                    g_current_config = config;
                    config_seen = config_now;
                }
            }
            apply_ipc_commands();
        }

        sample_action_verbs();
        update_game_motion(tick_us);
        int menu_open = update_menu_feedback();
        update_jump_feedback();
        if (update_swim_feedback(tick_us)) {
            swim_dash_meter_until = tick_us + 250000;
            swim_dash_left_peak = swim_dash_right_peak = 0;
        }
        update_foot_contacts(menu_open);
        update_bow_trigger();
        update_shield_trigger();
        update_attack_action();
        if (!audio_logged && g_audio && ds5_audio_available(g_audio)) {
            bridge_log("WASAPI loopback capture active for audio impact haptics");
            audio_logged = 1;
        }
        float audio_level = ds5_audio_level(g_audio);
        if (g_audio)
            ds5_audio_set_gameplay(
                g_audio, !menu_open && g_input_gameplay_active && g_input_gameplay_active() &&
                             g_last_player_sample != 0);
        if (audio_level > 0.08f && audio_events_logged < 20 &&
            tick_us - last_audio_log > 500000ull) {
            bridge_log("audio impact: level %.2f -> bass voice", audio_level);
            last_audio_log = tick_us;
            audio_events_logged++;
        }
        DS5Status status;
        ds5_controller_get_status(g_controller, &status);
        if (swim_dash_meter_until) {
            if (status.left_output > swim_dash_left_peak)
                swim_dash_left_peak = status.left_output;
            if (status.right_output > swim_dash_right_peak)
                swim_dash_right_peak = status.right_output;
            if (tick_us >= swim_dash_meter_until) {
                bridge_log("swim dash output: %s, L=%u R=%u",
                           status.pcm_output ? "USB PCM" : "HID",
                           swim_dash_left_peak, swim_dash_right_peak);
                swim_dash_meter_until = 0;
            }
        }
        InterlockedExchange(&g_connected, status.connected != 0);
        int output_mode = status.connected ? 1 + status.pcm_output : 0;
        if (output_mode != last_output_mode) {
            bridge_log("haptic output: %s", output_mode == 2 ? "USB PCM 48 kHz, 4 channels" :
                                           output_mode == 1 ? "HID compatibility" : "disconnected");
            last_output_mode = output_mode;
        }
        if (WaitForSingleObject(g_ipc_mutex, 50) == WAIT_OBJECT_0) {
            g_ipc->status = status;
            InterlockedIncrement(&g_ipc->status_sequence);
            ds5_ipc_touch_heartbeat(g_ipc);
            ReleaseMutex(g_ipc_mutex);
        }
    }

    InterlockedExchange(&g_connected, 0);
    remove_hooks();
    bridge_log("bridge thread stopping");
    ds5_controller_emergency_off(g_controller);
    Sleep(100);
    ds5_audio_destroy(g_audio);
    g_audio = NULL;
    ds5_controller_destroy(g_controller);
    g_controller = NULL;
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(instance);
        InitializeCriticalSection(&g_log_lock);
        g_log_lock_ready = 1;
        InitializeCriticalSection(&g_csv_lock);
        g_csv_lock_ready = 1;
        g_main_thread = CreateThread(NULL, 0, bridge_main, NULL, 0, NULL);
    } else if (reason == DLL_PROCESS_DETACH) {
        if (reserved)
            return TRUE; /* The operating system is terminating the process. */
        InterlockedExchange(&g_shutdown, 1);
        if (g_ipc_event)
            SetEvent(g_ipc_event);
        if (g_main_thread) {
            CloseHandle(g_main_thread);
            g_main_thread = NULL;
        }
        if (g_event_csv)
            CloseHandle(g_event_csv);
        g_event_csv = NULL;
        g_csv_lock_ready = 0;
        DeleteCriticalSection(&g_csv_lock);
        g_log_lock_ready = 0;
        DeleteCriticalSection(&g_log_lock);
    }
    return TRUE;
}
