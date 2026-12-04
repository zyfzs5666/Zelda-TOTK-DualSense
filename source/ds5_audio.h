#pragma once

#include "ds5_controller.h"

typedef struct DS5Audio DS5Audio;

/* The game playback stream contributes features only. */
uint64_t ds5_audio_clock_ms(void);
void ds5_audio_game_block(const void *data, unsigned frames, unsigned channels,
                          unsigned rate, int float32);
int ds5_audio_game_recent(uint64_t now);
int ds5_audio_contact_features(uint64_t contact, DS5FootAudio *audio);

DS5Audio *ds5_audio_create(DS5Controller *controller);
void ds5_audio_destroy(DS5Audio *audio);
int ds5_audio_available(DS5Audio *audio);
float ds5_audio_level(DS5Audio *audio);
void ds5_audio_set_gameplay(DS5Audio *audio, int gameplay);
void ds5_audio_set_landing_boost(DS5Audio *audio, float boost, uint32_t millis);
