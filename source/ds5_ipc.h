#pragma once

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "ds5_types.h"
#include "ds5_controller.h"

#define DS5_IPC_MAGIC 0x50533444u /* "DS4P" */
#define DS5_IPC_VERSION 4u
#define DS5_IPC_CAP_BATTERY 1u
#define DS5_IPC_COMMANDS 256

typedef enum {
    DS5_IPC_NONE = 0,
    DS5_IPC_EVENT,
    DS5_IPC_NATIVE,
    DS5_IPC_STOP,
    DS5_IPC_HORSE,
    DS5_IPC_TEST,
    DS5_IPC_TRIGGER_OVERRIDE,
    DS5_IPC_AUDIO,
    DS5_IPC_ATTACK,
    DS5_IPC_ALL_OFF,
    DS5_IPC_BOW_TENSION,
    DS5_IPC_TEST_RAIN,
    DS5_IPC_SWIM_DASH,
    DS5_IPC_FEEDBACK
} DS5IPCCommandType;

typedef struct {
    int type;
    int event;
    int ground;
    int foot;
    int right;
    float strength;
    float distance;
    float speed;
    uint16_t low;
    uint16_t high;
    uint32_t millis;
    uint8_t trigger[11];
    uint8_t reserved[5];
    DS5FeedbackEvent feedback;
} DS5IPCCommand;

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t size;
    uint32_t capabilities;
    volatile LONG heartbeat_lo;
    volatile LONG heartbeat_hi;
    volatile LONG config_sequence;
    DS5Config config;
    DS5GameContext context;
    volatile LONG status_sequence;
    DS5Status status;
    volatile LONG command_read;
    volatile LONG command_write;
    DS5IPCCommand commands[DS5_IPC_COMMANDS];
} DS5IPC;

typedef struct {
    HANDLE mapping;
    HANDLE mutex;
    HANDLE event;
    DS5IPC *shared;
} DS5IPCClient;

DS5IPC *ds5_ipc_create_server(HANDLE *mutex, HANDLE *wake_event);
DS5IPCClient *ds5_ipc_open_client(void);
int ds5_ipc_wait_ready(DWORD timeout_ms);
void ds5_ipc_close_client(DS5IPCClient *client);
int ds5_ipc_heartbeat_fresh(const DS5IPC *shared, int max_age_ms);
void ds5_ipc_touch_heartbeat(DS5IPC *shared);
int ds5_ipc_push_command(DS5IPC *shared, HANDLE mutex, HANDLE wake_event,
                         const DS5IPCCommand *command);
int ds5_ipc_pop_command(DS5IPC *shared, HANDLE mutex, DS5IPCCommand *command);
