#pragma once

#include <windows.h>
#include "ds5_engine.h"

typedef struct DS5PCM DS5PCM;
typedef void (*DS5PCMRender)(void *context, uint64_t now_us, float *samples, unsigned frames);

DS5PCM *ds5_pcm_create(DS5PCMRender render, void *context);
void ds5_pcm_destroy(DS5PCM *pcm);
void ds5_pcm_set_device(DS5PCM *pcm, const GUID *container);
int ds5_pcm_ready(DS5PCM *pcm);
void ds5_pcm_enable(DS5PCM *pcm, int enabled);