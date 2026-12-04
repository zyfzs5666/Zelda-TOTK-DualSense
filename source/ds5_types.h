#pragma once

#include <stdint.h>

#define DS5_CONFIG_MAGIC 0x44533548u /* "DS5H" */
#define DS5_CONFIG_VERSION 8u
#define DS5_CONFIG_V6_SIZE 452u
#define DS5_CONFIG_V7_SIZE 616u
#define DS5_EVENT_COUNT 21
#define DS5_FOOTSTEP_MAX_INTENSITY 4.0f
#define DS5_MENU_MAX_INTENSITY 5.0f

typedef enum {
    DS5_EVENT_RAIN = 0,
    DS5_EVENT_HORSE,
    DS5_EVENT_EXPLOSION,
    DS5_EVENT_ATTACK_SWING,
    DS5_EVENT_WEAPON_HIT,
    DS5_EVENT_WEAPON_CLASH,
    DS5_EVENT_SHIELD_BLOCK,
    DS5_EVENT_DAMAGE,
    DS5_EVENT_CRITICAL,
    DS5_EVENT_SPECIAL_ATTACK,
    DS5_EVENT_ARROW_SHOT,
    DS5_EVENT_ARROW_HIT,
    DS5_EVENT_FOOTSTEP,
    DS5_EVENT_JUMP,
    DS5_EVENT_LAND,
    DS5_EVENT_SWIM,
    DS5_EVENT_CLIMB,
    DS5_EVENT_GLIDE,
    DS5_EVENT_THUNDER,
    DS5_EVENT_NATIVE_GAME,
    DS5_EVENT_AUDIO_IMPACT
} DS5EventType;

typedef enum {
    DS5_TRIGGER_OFF = 0,
    DS5_TRIGGER_CONTINUOUS = 1,
    DS5_TRIGGER_BOW = 2,
    DS5_TRIGGER_SECTION_EXPERIMENTAL = 3,
    DS5_TRIGGER_SHIELD = 4
} DS5TriggerMode;

typedef enum {
    DS5_GROUND_UNKNOWN = 0,
    DS5_GROUND_GRASS,
    DS5_GROUND_STONE,
    DS5_GROUND_WOOD,
    DS5_GROUND_MUD,
    DS5_GROUND_SNOW,
    DS5_GROUND_WATER,
    DS5_GROUND_SAND,
    DS5_GROUND_METAL,
    DS5_GROUND_ROCK
} DS5Ground;

typedef enum {
    DS5_ATTACK_RIGHT_TO_LEFT = -1,
    DS5_ATTACK_THRUST = 0,
    DS5_ATTACK_LEFT_TO_RIGHT = 1,
    DS5_ATTACK_VERTICAL = 2
} DS5AttackDirection;

typedef struct {
    float impact;
    float brightness;
    float sustain;
} DS5FootAudio;

typedef enum {
    DS5_MENU_OPEN,
    DS5_MENU_CLOSE,
    DS5_MENU_PAGE,
    DS5_MENU_FOCUS,
    DS5_MENU_EQUIP,
    DS5_MENU_UNEQUIP,
    DS5_MENU_CONFIRM,
    DS5_MENU_CANCEL,
    DS5_MENU_MAP_CURSOR,
    DS5_MENU_CUE_COUNT
} DS5MenuCue;

typedef enum {
    DS5_FEEDBACK_GENERIC,
    DS5_FEEDBACK_FOOT,
    DS5_FEEDBACK_MENU,
    DS5_FEEDBACK_SWIM_DASH
} DS5FeedbackKind;

typedef struct {
    uint64_t time_us;
    DS5FeedbackKind kind;
    DS5EventType type;
    unsigned detail; /* menu cue, or player action for a contact */
    int ground;
    float strength;
    float direction; /* -1 left, +1 right */
    float speed;
    float distance;
    int has_audio;
    DS5FootAudio audio;
} DS5FeedbackEvent;

typedef struct {
    uint8_t enabled;
    uint8_t reserved[3];
    float intensity; /* 0..2 */
    float texture;   /* 0..1 */
    float balance;   /* -1 left .. +1 right */
} DS5EventSetting;

typedef struct {
    float frequency;
    float duration;
    float onset;
    float threshold; /* m/s for footsteps, milliseconds between repeatable UI cues */
} DS5PulseSetting;

typedef struct {
    uint8_t enabled;
    uint8_t mode;
    uint8_t reserved[2];
    float force;  /* 0..1 */
    float start;  /* 0..1 */
    float end;    /* 0..1 */
    float curve;  /* 0 linear-ish .. 1 strongly eased */
} DS5TriggerSetting;

typedef struct {
    uint32_t enabled;
    float gain, response, frequency, release_ms;
} DS5MotionSetting;

typedef struct {
    uint32_t enabled;
    float gain, size_response, spread, duration, master;
} DS5ShockSetting;

typedef struct {
    uint32_t enabled;
    float gain, first, full, first_ms, full_ms, first_hz, full_hz;
    float hold, max_hold, release;
} DS5ChargeSetting;

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t size;
    uint32_t reserved0;
    float master;      /* 0..2 */
    float left_gain;   /* 0..2 */
    float right_gain;  /* 0..2 */
    float smoothing_ms;/* 2..40 */
    float max_sustain; /* 0.3..1 */
    DS5EventSetting events[DS5_EVENT_COUNT];
    DS5TriggerSetting left_trigger;
    DS5TriggerSetting right_trigger;
    float bow_initial_force;  /* start of the draw */
    float bow_middle_force;   /* half charge */
    float bow_end_force;      /* near full charge */
    float bow_max_force;      /* full charge */
    float bow_tension_strength;
    float bow_tension_ms;
    uint32_t enable_native_bridge;
    uint32_t auto_connect;
    uint32_t auto_load_config;
    uint32_t reserved1;
    DS5MotionSetting motion[3];
    DS5ShockSetting shock;
    DS5ChargeSetting charge;
    float combo_gain, direction, pcm_limit, pcm_tone, pcm_motion_scale;
    uint32_t combo_enabled;
    float footstep_grass, footstep_rock, footstep_other;
    DS5PulseSetting foot_pulse;
    DS5EventSetting menu;
    DS5PulseSetting menu_pulse;
} DS5Config;

typedef struct {
    int rain_level;       /* 0..100, set from the game's real weather state */
    int rain_sheltered;   /* indoors, under a roof or otherwise protected */
    int rain_underwater;  /* ordinary rain texture is disabled */
    int horse_mounted;
    float horse_speed;    /* metres/second, optional diagnostic value */
    int horse_gait;       /* 0 idle, 1 walk, 2 trot, 3 gallop */
} DS5GameContext;

void ds5_config_defaults(DS5Config *config);
int ds5_config_validate(DS5Config *config);
/* 0 invalid, 1 current, 2 migrated or repaired. */
int ds5_config_decode(DS5Config *config, const void *data, unsigned bytes);
void ds5_bow_trigger_effect(const DS5Config *config, float charge, uint8_t effect[11]);

const char *ds5_event_name_en(DS5EventType event);
const wchar_t *ds5_event_name_zh(DS5EventType event);
const char *ds5_ground_name_en(DS5Ground ground);
