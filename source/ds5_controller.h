#pragma once

#include <stddef.h>
#include <stdint.h>
#include <wchar.h>

#include "ds5_types.h"
#include "ds5_attack.h"

typedef enum {
    DS5_TEST_LEFT = 0,
    DS5_TEST_RIGHT,
    DS5_TEST_BOTH,
    DS5_TEST_LOW_PULSES,
    DS5_TEST_HIGH_DETAIL,
    DS5_TEST_RAIN,
    DS5_TEST_HORSE,
    DS5_TEST_EXPLOSION,
    DS5_TEST_FOOTSTEP,
    DS5_TEST_BOW,
    DS5_TEST_SHOCK_SMALL,
    DS5_TEST_SHOCK_LARGE,
    DS5_TEST_CHARGE_FIRST,
    DS5_TEST_CHARGE_FULL,
    DS5_TEST_TRIGGER_L2,
    DS5_TEST_TRIGGER_R2,
    DS5_TEST_TRIGGER_BOTH,
    DS5_TEST_FOOTSTEP_GROUND
} DS5TestEffect;

typedef enum {
    DS5_BATTERY_UNKNOWN = 0,
    DS5_BATTERY_DISCHARGING,
    DS5_BATTERY_CHARGING,
    DS5_BATTERY_FULL
} DS5BatteryState;

typedef struct {
    uint8_t percent;
    uint8_t state;
} DS5Battery;

typedef struct {
    int connected;
    int usb;
    int improved_vibration;
    int firmware_version;
    int input_report_size;
    int output_report_size;
    int feature_report_size;
    int reconnect_count;
    uint64_t reports_sent;
    uint8_t left_output;
    uint8_t right_output;
    DS5Battery battery;
    int active_voices;
    int pcm_output;
    uint32_t last_win32_error;
    char last_error[160];
    wchar_t product[128];
    wchar_t manufacturer[128];
    wchar_t path[512];
} DS5Status;

/* Battery status fits the two padding bytes in the V4 shared status layout. */
_Static_assert(offsetof(DS5Status, active_voices) == offsetof(DS5Status, left_output) + 4,
               "DS5Status must preserve the V4 IPC layout");

typedef struct DS5Controller DS5Controller;

DS5Controller *ds5_controller_create(void);
void ds5_controller_destroy(DS5Controller *controller);
void ds5_controller_close_panel(DS5Controller *controller);

void ds5_controller_get_config(DS5Controller *controller, DS5Config *config);
void ds5_controller_set_config(DS5Controller *controller, const DS5Config *config);
void ds5_controller_get_context(DS5Controller *controller, DS5GameContext *context);
void ds5_controller_set_context(DS5Controller *controller, const DS5GameContext *context);
void ds5_controller_get_status(DS5Controller *controller, DS5Status *status);
int ds5_controller_is_external(DS5Controller *controller);

void ds5_controller_trigger(DS5Controller *controller, DS5EventType event,
                            float strength, float distance, int ground);
void ds5_controller_attack_motion(DS5Controller *controller,
                                  const DS5AttackSignal *signal, DS5AttackCue cue,
                                  float cue_strength, float size, float spread);
void ds5_controller_attack(DS5Controller *controller,
                           DS5AttackDirection direction, float strength);
void ds5_controller_bow_tension(DS5Controller *controller, float strength,
                                uint32_t millis);
void ds5_controller_set_bow_held(DS5Controller *controller, int held);
void ds5_controller_swim_dash(DS5Controller *controller, float strength);
uint64_t ds5_controller_clock_us(void);
int ds5_controller_feedback(DS5Controller *controller, const DS5FeedbackEvent *event);
void ds5_controller_foot_contact(DS5Controller *controller, int right,
                                 float speed, int ground, const DS5FootAudio *audio);
void ds5_controller_horse_contact(DS5Controller *controller, int foot,
                                  float speed, int ground);
void ds5_controller_native_rumble(DS5Controller *controller, uint16_t low,
                                  uint16_t high, uint32_t millis);
void ds5_controller_audio_haptic(DS5Controller *controller, float low,
                                 float high, uint32_t millis);
void ds5_controller_stop(DS5Controller *controller);
void ds5_controller_emergency_off(DS5Controller *controller);
void ds5_controller_play_test(DS5Controller *controller, DS5TestEffect effect);
void ds5_controller_test_rain(DS5Controller *controller, int level, int sheltered,
                              int underwater);

/* Dynamic trigger override, used by the game bridge for a drawn bow. Pass an
 * empty array to release. right=0 left, right=1 right. */
void ds5_controller_set_trigger_override(DS5Controller *controller, int right,
                                         const uint8_t effect[11]);

int ds5_controller_config_path(wchar_t *path, int capacity);
int ds5_controller_config_save(DS5Controller *controller);
int ds5_controller_config_load(DS5Controller *controller);
int ds5_controller_config_read(const wchar_t *path, DS5Config *config);
int ds5_controller_config_write(const wchar_t *path, const DS5Config *config);
