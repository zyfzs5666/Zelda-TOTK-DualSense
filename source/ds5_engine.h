#pragma once

#include <stdint.h>

#include "ds5_types.h"
#include "ds5_attack.h"

typedef struct DS5Engine DS5Engine;

DS5Engine *ds5_engine_create(uint64_t seed);
void ds5_engine_destroy(DS5Engine *engine);
void ds5_engine_set_config(DS5Engine *engine, const DS5Config *config);
void ds5_engine_get_config(const DS5Engine *engine, DS5Config *config);

void ds5_engine_trigger(DS5Engine *engine, DS5EventType event, float strength,
                        float distance, int ground);
void ds5_engine_attack(DS5Engine *engine, DS5AttackDirection direction,
                       float strength);
void ds5_engine_attack_motion(DS5Engine *engine, const DS5AttackSignal *signal,
                              uint64_t now_us);
void ds5_engine_attack_cue(DS5Engine *engine, DS5AttackCue cue, float strength,
                           float radius_proxy, float spread_proxy, uint64_t now_us);
void ds5_engine_bow_tension(DS5Engine *engine, float strength,
                            uint32_t millis);
void ds5_engine_bow_hold(DS5Engine *engine, float strength, uint64_t now_us);
void ds5_engine_swim_dash(DS5Engine *engine, float strength);
void ds5_engine_foot_contact(DS5Engine *engine, int right, float speed, int ground,
                             const DS5FootAudio *audio);
int ds5_engine_feedback(DS5Engine *engine, const DS5FeedbackEvent *event, uint64_t now_us);
void ds5_engine_clear_feedback(DS5Engine *engine);
void ds5_engine_horse_contact(DS5Engine *engine, int foot, float speed, int ground);
void ds5_engine_native_rumble(DS5Engine *engine, uint16_t low, uint16_t high,
                              uint32_t millis);
void ds5_engine_audio_haptic(DS5Engine *engine, float low, float high,
                             uint32_t millis);
void ds5_engine_stop(DS5Engine *engine);
void ds5_engine_set_context(DS5Engine *engine, const DS5GameContext *context);
void ds5_engine_get_context(const DS5Engine *engine, DS5GameContext *context);

/* Advances the engine to now_us. Outputs are 0..255 per voice-coil actuator. */
void ds5_engine_update(DS5Engine *engine, uint64_t now_us, uint8_t *left,
                       uint8_t *right);

int ds5_engine_active_voices(const DS5Engine *engine);
float ds5_engine_rain_rate(const DS5Engine *engine);


#define DS5_PCM_RATE 48000u
#define DS5_PCM_CHANNELS 4u
// Verified interleaved frame indices, counted from zero.
#define DS5_PCM_LEFT_INDEX 2u
#define DS5_PCM_RIGHT_INDEX 3u

typedef struct {
    float input[2];
    float output[2];
    DS5AttackSignal attack;
    float attack_phase;
} DS5PCMFilter;

void ds5_engine_copy(DS5Engine *destination, const DS5Engine *source);
void ds5_engine_render_pcm(const DS5Engine *engine, uint64_t now_us, float *samples,
                           unsigned frames, DS5PCMFilter *filter);
void ds5_engine_test_rumble(DS5Engine *engine, uint16_t left, uint16_t right,
                            uint32_t millis);
