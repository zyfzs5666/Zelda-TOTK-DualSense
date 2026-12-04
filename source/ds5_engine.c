#include "ds5_engine.h"
#include "ds5_feedback.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define DS5_MAX_VOICES 96
#define DS5_PI 3.14159265358979323846f

enum {
    WAVE_DC = 0,
    WAVE_SINE,
    WAVE_SQUARE,
    WAVE_NOISE,
    WAVE_DECAY,
    WAVE_WATER,
    WAVE_SHOCKWAVE
};

enum {
    GROUP_TRANSIENT = 0,
    GROUP_CONTINUOUS,
    GROUP_RAIN,
    GROUP_NATIVE,
    GROUP_AUDIO,
    GROUP_BOW,
    GROUP_ATTACK_PCM,
    GROUP_DEVICE_TEST,
    GROUP_MENU
};

typedef struct {
    int active;
    int group;
    DS5EventType event;
    uint64_t start_us;
    uint64_t end_us;
    float attack;
    float release;
    float left;
    float right;
    float left_end;
    float right_end;
    float frequency;
    float texture;
    float decay;
    int wave;
    uint32_t priority;
    uint32_t rng;
    float phase;
    float last_noise;
    float spread;
    float impact_front;
    float frequency_scale;
    int feedback;
} Voice;

typedef struct {
    float duration;
    float attack;
    float release;
    float left;
    float right;
    float frequency;
    float decay;
    int wave;
    int group;
    uint32_t priority;
} EventShape;

struct DS5Engine {
    DS5Config config;
    DS5GameContext context;
    Voice voices[DS5_MAX_VOICES];
    DS5AttackSignal attack_motion;
    uint64_t attack_motion_us;
    uint64_t last_update_us;
    uint64_t next_rain_us;
    uint64_t last_menu_repeat_us;
    uint32_t rng;
    uint64_t seed;
    float rain_rate;
    uint8_t output_left;
    uint8_t output_right;
};

static const EventShape shapes[DS5_EVENT_COUNT] = {
    [DS5_EVENT_RAIN] = {.022f, .001f, .020f, .10f, .08f, 47.f, 6.f, WAVE_NOISE, GROUP_RAIN, 15},
    [DS5_EVENT_HORSE] = {.145f, .006f, .120f, .72f, .30f, 24.f, 4.f, WAVE_DECAY, GROUP_TRANSIENT, 62},
    [DS5_EVENT_EXPLOSION] = {.315f, .003f, .300f, 1.00f, .92f, 17.f, 3.f, WAVE_DECAY, GROUP_TRANSIENT, 100},
    [DS5_EVENT_ATTACK_SWING] = {.185f, .006f, .165f, .42f, .68f, 38.f, 2.0f, WAVE_SINE, GROUP_TRANSIENT, 38},
    [DS5_EVENT_WEAPON_HIT] = {.190f, .003f, .160f, .65f, .82f, 36.f, 4.5f, WAVE_DECAY, GROUP_TRANSIENT, 72},
    [DS5_EVENT_WEAPON_CLASH] = {.135f, .001f, .120f, .52f, .90f, 76.f, 7.f, WAVE_SQUARE, GROUP_TRANSIENT, 75},
    [DS5_EVENT_SHIELD_BLOCK] = {.180f, .002f, .155f, .82f, .42f, 31.f, 5.f, WAVE_DECAY, GROUP_TRANSIENT, 78},
    [DS5_EVENT_DAMAGE] = {.235f, .004f, .210f, .88f, .66f, 28.f, 3.8f, WAVE_DECAY, GROUP_TRANSIENT, 86},
    [DS5_EVENT_CRITICAL] = {.280f, .002f, .255f, .92f, 1.00f, 21.f, 3.2f, WAVE_DECAY, GROUP_TRANSIENT, 92},
    [DS5_EVENT_SPECIAL_ATTACK] = {.380f, .010f, .320f, .75f, .95f, 33.f, 2.7f, WAVE_SINE, GROUP_TRANSIENT, 88},
    [DS5_EVENT_ARROW_SHOT] = {.095f, .001f, .085f, .24f, .55f, 66.f, 4.f, WAVE_SQUARE, GROUP_TRANSIENT, 44},
    [DS5_EVENT_ARROW_HIT] = {.155f, .002f, .135f, .44f, .72f, 45.f, 5.f, WAVE_DECAY, GROUP_TRANSIENT, 63},
    [DS5_EVENT_FOOTSTEP] = {.085f, .004f, .075f, .28f, .20f, 29.f, 5.5f, WAVE_DECAY, GROUP_TRANSIENT, 30},
    [DS5_EVENT_JUMP] = {.120f, .018f, .095f, .22f, .30f, 41.f, 2.f, WAVE_SINE, GROUP_TRANSIENT, 28},
    [DS5_EVENT_LAND] = {.180f, .002f, .160f, .72f, .50f, 25.f, 4.2f, WAVE_DECAY, GROUP_TRANSIENT, 58},
    [DS5_EVENT_SWIM] = {.205f, .045f, .140f, .46f, .46f, 33.f, 2.3f, WAVE_WATER, GROUP_CONTINUOUS, 34},
    [DS5_EVENT_CLIMB] = {.160f, .012f, .140f, .20f, .16f, 37.f, 3.0f, WAVE_SQUARE, GROUP_CONTINUOUS, 26},
    [DS5_EVENT_GLIDE] = {.360f, .120f, .210f, .12f, .16f, 19.f, 1.0f, WAVE_NOISE, GROUP_CONTINUOUS, 12},
    [DS5_EVENT_THUNDER] = {.520f, .002f, .470f, 1.00f, .90f, 15.f, 2.2f, WAVE_DECAY, GROUP_TRANSIENT, 98},
    [DS5_EVENT_NATIVE_GAME] = {.250f, .010f, .080f, .46f, .46f, 30.f, 2.5f, WAVE_SINE, GROUP_NATIVE, 50},
    [DS5_EVENT_AUDIO_IMPACT] = {.150f, .003f, .140f, .60f, .60f, 24.f, 3.0f, WAVE_DECAY, GROUP_AUDIO, 68},
};

static uint32_t rng_next(uint32_t *state)
{
    uint32_t x = *state ? *state : 0x6D2B79F5u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

static float rng_unit(uint32_t *state)
{
    return (rng_next(state) >> 8) * (1.0f / 16777216.0f);
}

static float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

DS5Engine *ds5_engine_create(uint64_t seed)
{
    DS5Engine *e = calloc(1, sizeof *e);
    if (!e)
        return NULL;
    e->seed = seed ? seed : 0x9E3779B97F4A7C15ull;
    e->rng = (uint32_t)(e->seed ^ (e->seed >> 32));
    ds5_config_defaults(&e->config);
    e->rain_rate = 0;
    return e;
}

void ds5_engine_destroy(DS5Engine *engine)
{
    free(engine);
}

void ds5_engine_set_config(DS5Engine *engine, const DS5Config *config)
{
    if (!engine || !config)
        return;
    DS5Config copy = *config;
    if (ds5_config_validate(&copy))
        engine->config = copy;
}

void ds5_engine_get_config(const DS5Engine *engine, DS5Config *config)
{
    if (engine && config)
        *config = engine->config;
}

static Voice *alloc_voice(DS5Engine *e, int group, DS5EventType event)
{
    Voice *oldest = NULL;
    for (int i = 0; i < DS5_MAX_VOICES; i++) {
        Voice *v = &e->voices[i];
        if (!v->active) {
            memset(v, 0, sizeof *v);
            v->active = 1;
            v->group = group;
            v->event = event;
            v->rng = rng_next(&e->rng);
            return v;
        }
        if (v->group == group && (v->event == event || group == GROUP_NATIVE) &&
            (!oldest || v->end_us < oldest->end_us))
            oldest = v;
    }
    if (!oldest) {
        float lowest = 1e30f;
        for (int i = 0; i < DS5_MAX_VOICES; i++) {
            Voice *v = &e->voices[i];
            if ((float)v->priority < lowest) {
                lowest = (float)v->priority;
                oldest = v;
            }
        }
    }
    if (!oldest)
        return NULL;
    if (group == GROUP_MENU && oldest->group != GROUP_MENU)
        return NULL;
    memset(oldest, 0, sizeof *oldest);
    oldest->active = 1;
    oldest->group = group;
    oldest->event = event;
    oldest->rng = rng_next(&e->rng);
    return oldest;
}

static void drop_group(DS5Engine *e, int group)
{
    for (int i = 0; i < DS5_MAX_VOICES; i++)
        if (e->voices[i].group == group)
            e->voices[i].active = 0;
}

static float ground_scale(int ground)
{
    switch (ground) {
    case DS5_GROUND_GRASS: return 0.78f;
    case DS5_GROUND_STONE: return 1.05f;
    case DS5_GROUND_WOOD: return 0.92f;
    case DS5_GROUND_MUD: return 0.74f;
    case DS5_GROUND_SNOW: return 0.62f;
    case DS5_GROUND_WATER: return 0.70f;
    case DS5_GROUND_SAND: return 0.66f;
    case DS5_GROUND_METAL: return 1.12f;
    default: return 0.85f;
    }
}

static float ground_frequency(int ground)
{
    switch (ground) {
    case DS5_GROUND_GRASS: return 1.16f;
    case DS5_GROUND_STONE: return 0.88f;
    case DS5_GROUND_WOOD: return 1.02f;
    case DS5_GROUND_MUD: return 1.24f;
    case DS5_GROUND_SNOW: return 1.35f;
    case DS5_GROUND_WATER: return 1.30f;
    case DS5_GROUND_SAND: return 1.28f;
    case DS5_GROUND_METAL: return 0.80f;
    default: return 1.0f;
    }
}

static Voice *trigger_event(DS5Engine *e, DS5EventType event, float strength,
                        float distance, int ground)
{
    if (!e || (unsigned)event >= DS5_EVENT_COUNT || event == DS5_EVENT_RAIN)
        return NULL;
    if (event == DS5_EVENT_ATTACK_SWING) {
        ds5_engine_attack(e, DS5_ATTACK_LEFT_TO_RIGHT, strength);
        return NULL;
    }
    const DS5EventSetting *cfg = &e->config.events[event];
    if (!cfg->enabled)
        return NULL;
    strength = clampf(strength, 0.0f, 2.0f);
    distance = clampf(distance, 0.0f, 1.0f);
    const EventShape *s = &shapes[event];
    Voice *v = alloc_voice(e, s->group, event);
    if (!v)
        return NULL;

    uint64_t now = e->last_update_us;
    float duration = s->duration;
    float l = s->left * strength * cfg->intensity;
    float r = s->right * strength * cfg->intensity;
    float freq = s->frequency;
    float texture = cfg->texture;

    if (event == DS5_EVENT_EXPLOSION || event == DS5_EVENT_THUNDER) {
        float near = 1.0f - distance * distance;
        l *= 0.18f + 0.82f * near;
        r *= 0.18f + 0.82f * near;
        duration *= 0.72f + 0.28f * near;
        freq *= 1.0f + distance * 0.45f;
    } else if (event == DS5_EVENT_HORSE || event == DS5_EVENT_FOOTSTEP) {
        l *= ground_scale(ground);
        r *= ground_scale(ground);
        freq *= ground_frequency(ground);
    }

    l = clampf(l * (1.0f - cfg->balance * 0.55f), 0.0f, 1.5f);
    r = clampf(r * (1.0f + cfg->balance * 0.55f), 0.0f, 1.5f);
    v->start_us = now;
    v->end_us = now + (uint64_t)(duration * 1000000.0f);
    v->attack = s->attack;
    v->release = s->release;
    v->left = l;
    v->right = r;
    v->frequency = freq;
    v->texture = texture;
    v->decay = s->decay;
    v->wave = s->wave;
    v->priority = s->priority;
    return v;
}

void ds5_engine_trigger(DS5Engine *e, DS5EventType event, float strength,
                        float distance, int ground)
{
    trigger_event(e, event, strength, distance, ground);
}

static Voice *swim_dash(DS5Engine *e, float strength)
{
    Voice *v = trigger_event(e, DS5_EVENT_SWIM, strength, 0.0f, DS5_GROUND_WATER);
    if (!v)
        return NULL;
    v->group = GROUP_TRANSIENT;
    v->end_us = v->start_us + 240000;
    v->attack = 0.034f;
    v->release = 0.138f;
    v->left = fminf(v->left * 2.0f, 1.4f);
    v->right = fminf(v->right * 2.0f, 1.4f);
    v->frequency = 35.0f;
    v->wave = WAVE_WATER;
    v->priority = 58;
    return v;
}

void ds5_engine_swim_dash(DS5Engine *e, float strength)
{
    swim_dash(e, strength);
}

typedef struct {
    float strength;
    float frequency;
    float duration;
    float decay;
} FootstepShape;

static const FootstepShape footstep_shapes[] = {
    [DS5_GROUND_UNKNOWN] = {1.00f,   0.0f, .050f, 5.5f},
    [DS5_GROUND_GRASS]   = {0.88f,   3.0f, .043f, 5.8f},
    [DS5_GROUND_STONE]   = {1.18f,   8.0f, .054f, 4.9f},
    [DS5_GROUND_WOOD]    = {1.06f,  -3.0f, .060f, 4.4f},
    [DS5_GROUND_MUD]     = {0.80f, -11.0f, .056f, 5.4f},
    [DS5_GROUND_SNOW]    = {0.75f,  11.0f, .043f, 6.3f},
    [DS5_GROUND_WATER]   = {0.91f,   0.0f, .074f, 5.0f},
    [DS5_GROUND_SAND]    = {0.71f,  -7.0f, .041f, 6.1f},
    [DS5_GROUND_METAL]   = {1.13f,  13.0f, .055f, 4.6f},
    [DS5_GROUND_ROCK]    = {1.06f,  -6.0f, .060f, 5.2f}
};

static int foot_contact(DS5Engine *e, int right, float speed, int ground,
                        const DS5FootAudio *audio, uint64_t now, float strength_scale)
{
    if (!e || (right != 0 && right != 1) || !isfinite(speed) || speed < 0.0f)
        return 0;
    if ((unsigned)ground >= sizeof footstep_shapes / sizeof *footstep_shapes)
        ground = DS5_GROUND_UNKNOWN;
    const FootstepShape *shape = &footstep_shapes[ground];
    float pace = clampf(speed / 7.0f, 0.0f, 1.0f);
    static const float gait_gain[] = {0.77f, 0.91f, 1.0f, 1.12f};
    static const float gait_tone[] = {4.0f, 1.0f, 0.0f, -4.0f};
    DS5Gait gait = ds5_feedback_gait(speed);
    float strength = (0.95f + 0.60f * pace) * shape->strength *
                     gait_gain[gait] * clampf(strength_scale, 0.0f, 2.0f);
    Voice *voice = trigger_event(e, DS5_EVENT_FOOTSTEP, strength, 0.0f, DS5_GROUND_UNKNOWN);
    if (!voice)
        return 0;
    voice->start_us = now;
    voice->feedback = 1;
    const DS5EventSetting *cfg = &e->config.events[DS5_EVENT_FOOTSTEP];
    float amplitude = clampf(shapes[DS5_EVENT_FOOTSTEP].left * strength *
                             cfg->intensity *
                             (1.0f + (right ? cfg->balance : -cfg->balance) * 0.55f),
                             0.0f, 1.5f) * ground_scale(DS5_GROUND_UNKNOWN);
    float surface_gain = ground == DS5_GROUND_GRASS ? e->config.footstep_grass :
                         ground == DS5_GROUND_ROCK ? e->config.footstep_rock :
                         e->config.footstep_other;
    amplitude *= surface_gain;
    float duration = shape->duration + pace * 0.020f;
    if (audio) {
        float impact = clampf(audio->impact, 0.0f, 1.0f);
        float brightness = clampf(audio->brightness, 0.0f, 1.0f);
        float sustain = clampf(audio->sustain, 0.0f, 1.0f);
        /* Texture changes the amount of acoustic shaping. Side comes only
           from the contact event and never from the audio spectrum. */
        const float blend = 0.4f + 0.6f * cfg->texture;
        amplitude *= 0.92f + 0.16f * impact;
        voice->frequency += (brightness - 0.45f) * 55.0f * blend;
        voice->texture = fminf(1.0f, cfg->texture * (0.50f + brightness));
        voice->attack = 0.0015f + 0.005f * sustain;
        duration *= 0.87f + 0.30f * sustain;
        if (brightness > 0.64f) {
            voice->wave = WAVE_NOISE;
            voice->texture *= 0.86f;
        }
    }
    voice->left = right ? 0.0f : amplitude;
    voice->right = right ? amplitude : 0.0f;
    const DS5PulseSetting *pulse = &e->config.foot_pulse;
    voice->frequency += shape->frequency + pace * 9.0f + gait_tone[gait];
    voice->frequency_scale = pulse->frequency;
    voice->decay = shape->decay - pace * 1.8f;
    if (audio)
        voice->decay += (0.55f - clampf(audio->sustain, 0.0f, 1.0f)) * 1.85f;
    duration *= pulse->duration;
    voice->attack *= pulse->onset;
    voice->end_us = voice->start_us + (uint64_t)(duration * 1000000.0f);
    voice->release = duration - voice->attack;
    if (ground == DS5_GROUND_WATER && amplitude > 0.0f) {
        Voice *splash = alloc_voice(e, GROUP_TRANSIENT, DS5_EVENT_FOOTSTEP);
        if (!splash)
            return 1;
        splash->feedback = 1;
        splash->start_us = now + 6500;
        splash->end_us = splash->start_us + 51000;
        splash->attack = 0.005f;
        splash->release = 0.046f;
        splash->left = right ? 0.0f : amplitude * 0.27f;
        splash->right = right ? amplitude * 0.27f : 0.0f;
        splash->frequency = 57.0f + pace * 12.0f;
        splash->frequency_scale = pulse->frequency;
        splash->texture = cfg->texture;
        splash->wave = WAVE_NOISE;
        splash->priority = shapes[DS5_EVENT_FOOTSTEP].priority;
    }
    return 1;
}

void ds5_engine_foot_contact(DS5Engine *e, int right, float speed, int ground,
                             const DS5FootAudio *audio)
{
    if (e)
        foot_contact(e, right, speed, ground, audio, e->last_update_us, 1.0f);
}

static const struct {
    float gain, hz, seconds, decay;
} menu_shapes[DS5_MENU_CUE_COUNT] = {
    [DS5_MENU_OPEN]       = {.21f, 108.f, .046f, 3.0f},
    [DS5_MENU_CLOSE]      = {.16f,  68.f, .044f, 3.6f},
    [DS5_MENU_PAGE]       = {.18f, 120.f, .038f, 2.7f},
    [DS5_MENU_FOCUS]      = {.11f, 145.f, .027f, 3.1f},
    [DS5_MENU_EQUIP]      = {.21f,  84.f, .055f, 2.8f},
    [DS5_MENU_UNEQUIP]    = {.16f,  73.f, .052f, 4.0f},
    [DS5_MENU_CONFIRM]    = {.19f, 113.f, .040f, 2.3f},
    [DS5_MENU_CANCEL]     = {.14f,  77.f, .035f, 3.4f},
    [DS5_MENU_MAP_CURSOR] = {.08f, 105.f, .025f, 3.8f}
};

int ds5_engine_feedback(DS5Engine *e, const DS5FeedbackEvent *event, uint64_t now)
{
    if (!e || !event || !isfinite(event->strength) || event->strength <= 0.0f ||
        !isfinite(event->direction) || !isfinite(event->distance))
        return 0;
    if (event->kind == DS5_FEEDBACK_FOOT) {
        if (event->time_us && event->speed < e->config.foot_pulse.threshold)
            return 0;
        return foot_contact(e, event->direction > 0.0f, event->speed, event->ground,
                            event->has_audio ? &event->audio : NULL, now, event->strength);
    }
    if (event->kind == DS5_FEEDBACK_SWIM_DASH) {
        Voice *v = swim_dash(e, event->strength);
        if (v && event->time_us) {
            v->start_us = now;
            v->end_us = now + 240000;
            v->feedback = 1;
        }
        return v != NULL;
    }
    if (event->kind == DS5_FEEDBACK_GENERIC) {
        Voice *v = trigger_event(e, event->type, event->strength, event->distance, event->ground);
        if (v && event->time_us) {
            v->end_us = now + (v->end_us - v->start_us);
            v->start_us = now;
            v->feedback = 1;
            v->left *= 1.0f - 0.55f * clampf(event->direction, -1.0f, 1.0f);
            v->right *= 1.0f + 0.55f * clampf(event->direction, -1.0f, 1.0f);
        }
        return v != NULL;
    }
    unsigned cue = event->detail;
    if (event->kind != DS5_FEEDBACK_MENU || cue >= DS5_MENU_CUE_COUNT ||
        !e->config.menu.enabled || e->config.menu.intensity == 0.0f)
        return 0;
    const DS5PulseSetting *pulse = &e->config.menu_pulse;
    int repeat = ds5_feedback_menu_repeat(cue);
    uint64_t stamp = event->time_us ? event->time_us : now;
    if (repeat && e->last_menu_repeat_us &&
        (stamp < e->last_menu_repeat_us ||
         stamp - e->last_menu_repeat_us < (uint64_t)(pulse->threshold * 1000.0f)))
        return 0;
    Voice *v = alloc_voice(e, GROUP_MENU, DS5_EVENT_NATIVE_GAME);
    if (!v)
        return 0;
    if (repeat)
        e->last_menu_repeat_us = stamp;
    v->feedback = 1;
    v->priority = repeat ? 4 : 9;
    float seconds = menu_shapes[cue].seconds * pulse->duration;
    v->start_us = now;
    v->end_us = now + (uint64_t)(seconds * 1000000.0f);
    v->attack = .003f * pulse->onset;
    v->release = seconds - v->attack;
    v->frequency = (menu_shapes[cue].hz - 48.0f) / 1.2f;
    v->frequency_scale = pulse->frequency;
    v->texture = e->config.menu.texture;
    v->decay = menu_shapes[cue].decay;
    v->wave = WAVE_DECAY;
    float pan = clampf(e->config.menu.balance + 0.60f * event->direction, -1.0f, 1.0f);
    float gain = menu_shapes[cue].gain * e->config.menu.intensity * clampf(event->strength, 0.0f, 1.0f);
    v->left = gain * (1.0f - 0.75f * pan);
    v->right = gain * (1.0f + 0.75f * pan);
    return 1;
}

void ds5_engine_clear_feedback(DS5Engine *e)
{
    e->last_menu_repeat_us = 0;
    for (unsigned i = 0; i < DS5_MAX_VOICES; ++i)
        if (e->voices[i].feedback)
            e->voices[i].active = 0;
}

void ds5_engine_attack(DS5Engine *e, DS5AttackDirection direction,
                       float strength)
{
    if (!e)
        return;
    const DS5EventSetting *cfg = &e->config.events[DS5_EVENT_ATTACK_SWING];
    if (!cfg->enabled)
        return;
    Voice *v = alloc_voice(e, GROUP_TRANSIENT, DS5_EVENT_ATTACK_SWING);
    if (!v)
        return;
    strength = clampf(strength, 0.0f, 2.0f) * cfg->intensity;
    uint64_t now = e->last_update_us;
    v->start_us = now;
    v->end_us = now + 220000;
    v->attack = 0.004f;
    v->release = 0.200f;
    v->frequency = 34.0f + cfg->texture * 24.0f;
    v->texture = cfg->texture * 0.34f;
    v->decay = 1.8f;
    v->wave = WAVE_SINE;
    v->priority = 45;
    switch (direction) {
    case DS5_ATTACK_RIGHT_TO_LEFT:
        v->left = 0.12f * strength;
        v->right = 0.82f * strength;
        v->left_end = 0.88f * strength;
        v->right_end = 0.10f * strength;
        break;
    case DS5_ATTACK_THRUST:
        v->left = 0.18f * strength;
        v->right = 0.18f * strength;
        v->left_end = 1.00f * strength;
        v->right_end = 1.00f * strength;
        v->end_us = now + 180000;
        v->release = 0.165f;
        break;
    case DS5_ATTACK_VERTICAL:
        v->left = 0.35f * strength;
        v->right = 0.35f * strength;
        v->left_end = 0.92f * strength;
        v->right_end = 0.92f * strength;
        v->frequency = 24.0f;
        v->decay = 2.6f;
        break;
    case DS5_ATTACK_LEFT_TO_RIGHT:
    default:
        v->left = 0.82f * strength;
        v->right = 0.12f * strength;
        v->left_end = 0.10f * strength;
        v->right_end = 0.88f * strength;
        break;
    }
}

void ds5_engine_attack_motion(DS5Engine *e, const DS5AttackSignal *signal,
                              uint64_t now_us)
{
    e->attack_motion = *signal;
    e->attack_motion_us = now_us;
}

void ds5_engine_attack_cue(DS5Engine *e, DS5AttackCue cue, float strength,
                           float radius_proxy, float spread_proxy, uint64_t now_us)
{
    if (cue == DS5_ATTACK_CUE_NONE)
        return;
    bool impact = cue == DS5_ATTACK_CUE_JUMP_IMPACT || cue == DS5_ATTACK_CUE_CHARGE_IMPACT;
    const DS5ShockSetting *shock = &e->config.shock;
    const DS5ChargeSetting *charge = &e->config.charge;
    float gain = impact ? shock->gain * shock->master : charge->gain;
    if (!(impact ? shock->enabled : charge->enabled) || gain <= 0.0f)
        return;
    Voice *v = alloc_voice(e, GROUP_ATTACK_PCM, DS5_EVENT_ATTACK_SWING);
    if (!v)
        return;

    bool full = cue == DS5_ATTACK_CUE_CHARGE_FULL;
    float size = clampf(radius_proxy, 0.0f, 1.0f);
    float scale = exp2f(clampf(3.4f * shock->size_response * (size - 0.40f),
                               -2.0f, 1.5f));
    float duration = impact ? (0.172f + 0.039f * size) * shock->duration :
                              (full ? charge->full_ms : charge->first_ms) * 0.001f;
    float amplitude = gain * clampf(strength, 0.0f, 1.5f) *
                      (impact ? 0.95f * scale : full ? charge->full : charge->first);
    v->spread = impact ? shock->spread * clampf(spread_proxy, 0.0f, 1.0f) : 0.0f;
    if (impact) {
        /* Reserve the stronger onset for the large end of the measured
           footprint range. At zero size response every onset uses one shape. */
        float front = clampf((size - 0.48f) / 0.21f, 0.0f, 1.0f);
        v->impact_front = fminf(shock->size_response, 1.4f) *
                          front * front * (3.0f - 2.0f * front);
    }
    v->start_us = now_us;
    v->end_us = now_us + (uint64_t)(duration * 1000000.0f);
    v->attack = impact ? 0.0038f : 0.003f;
    v->release = duration - v->attack;
    v->frequency = impact ? 88.0f - 22.0f * size : full ? charge->full_hz : charge->first_hz;
    v->decay = impact ? 1.65f : 1.1f;
    v->wave = impact ? WAVE_SHOCKWAVE : WAVE_DECAY;
    v->left = v->right = amplitude;
    v->texture = impact ? 0.70f : full ? 0.78f : 0.6975f;
    v->priority = impact ? 90 : 57;
}

void ds5_engine_bow_tension(DS5Engine *e, float strength, uint32_t millis)
{
    if (!e || strength <= 0.0f)
        return;
    Voice *v = alloc_voice(e, GROUP_TRANSIENT, DS5_EVENT_SPECIAL_ATTACK);
    if (!v)
        return;
    strength = clampf(strength, 0.0f, 1.5f);
    if (!millis)
        millis = 150;
    if (millis < 60)
        millis = 60;
    if (millis > 350)
        millis = 350;
    uint64_t now = e->last_update_us;
    v->start_us = now;
    v->end_us = now + (uint64_t)millis * 1000u;
    v->attack = 0.012f;
    v->release = (float)millis * 0.00065f;
    v->left = 0.025f * strength;
    v->right = 0.16f * strength;
    v->frequency = 96.0f;
    v->texture = 0.62f;
    v->decay = 4.0f;
    v->wave = WAVE_DECAY;
    v->priority = 82;
}

void ds5_engine_bow_hold(DS5Engine *e, float strength, uint64_t now_us)
{
    Voice *voice = NULL;
    for (int i = 0; i < DS5_MAX_VOICES; ++i) {
        if (e->voices[i].active && e->voices[i].group == GROUP_BOW) {
            voice = &e->voices[i];
            break;
        }
    }
    if (strength <= 0.0f) {
        if (voice && voice->end_us > now_us + 12000)
            voice->end_us = now_us + 12000;
        return;
    }
    if (!voice) {
        voice = alloc_voice(e, GROUP_BOW, DS5_EVENT_SPECIAL_ATTACK);
        if (!voice)
            return;
        voice->start_us = now_us;
        voice->attack = 0.045f;
        voice->release = 0.012f;
        voice->wave = WAVE_SINE;
        voice->frequency = 46.0f;
        voice->priority = 46;
    }
    voice->right = 0.105f * clampf(strength, 0.0f, 1.0f);
    voice->end_us = now_us + 95000;
}

void ds5_engine_horse_contact(DS5Engine *e, int foot, float speed, int ground)
{
    if (!e)
        return;
    const DS5EventSetting *cfg = &e->config.events[DS5_EVENT_HORSE];
    if (!cfg->enabled)
        return;
    speed = clampf(speed, 0.0f, 20.0f);
    float strength = clampf(0.38f + speed / 14.0f, 0.38f, 1.35f);
    Voice *v = trigger_event(e, DS5_EVENT_HORSE, strength, 0.0f, ground);
    if (!v)
        return;
    float hoof_strength = v->left + v->right;
    float balance = clampf(cfg->balance + ((foot & 1) ? 0.40f : -0.40f), -1.0f, 1.0f);
    v->left = hoof_strength * (0.50f - balance * 0.40f);
    v->right = hoof_strength * (0.50f + balance * 0.40f);
    v->frequency *= 0.92f + speed * 0.025f;
    v->decay *= 0.92f + speed * 0.018f;
}

static void feedback_rumble(DS5Engine *e, uint16_t low, uint16_t high,
                            uint32_t millis, int group)
{
    if (!e)
        return;
    if (!low && !high) {
        drop_group(e, group);
        return;
    }
    drop_group(e, group);
    Voice *v = alloc_voice(e, group, DS5_EVENT_NATIVE_GAME);
    if (!v)
        return;
    const DS5EventSetting *cfg = &e->config.events[DS5_EVENT_NATIVE_GAME];
    const EventShape *s = &shapes[DS5_EVENT_NATIVE_GAME];
    uint64_t now = e->last_update_us;
    if (!millis)
        millis = 80;
    if (millis > 1000)
        millis = 1000;
    v->start_us = now;
    v->end_us = now + (uint64_t)millis * 1000u;
    v->attack = 0.006f;
    v->release = 0.055f;
    float gain = group == GROUP_NATIVE ? cfg->intensity : 1.0f;
    float texture = group == GROUP_NATIVE ? cfg->texture : 0.45f;
    v->left = (low / 65535.0f) * gain;
    v->right = (high / 65535.0f) * gain;
    v->frequency = s->frequency * (0.75f + texture * 0.75f);
    v->texture = texture * 0.30f;
    v->decay = 2.8f;
    v->wave = WAVE_SINE;
    v->priority = s->priority;
}

void ds5_engine_native_rumble(DS5Engine *e, uint16_t low, uint16_t high,
                              uint32_t millis)
{
    if (e) {
        bool enabled = e->config.enable_native_bridge &&
                       e->config.events[DS5_EVENT_NATIVE_GAME].enabled;
        feedback_rumble(e, enabled ? low : 0, enabled ? high : 0, millis, GROUP_NATIVE);
    }
}

void ds5_engine_test_rumble(DS5Engine *e, uint16_t low, uint16_t high, uint32_t millis)
{
    feedback_rumble(e, low, high, millis, GROUP_DEVICE_TEST);
}

void ds5_engine_audio_haptic(DS5Engine *e, float low, float high,
                             uint32_t millis)
{
    if (!e)
        return;
    const DS5EventSetting *cfg = &e->config.events[DS5_EVENT_AUDIO_IMPACT];
    drop_group(e, GROUP_AUDIO);
    if (!cfg->enabled || !isfinite(low) || !isfinite(high) ||
        (low < 0.002f && high < 0.002f))
        return;
    Voice *v = alloc_voice(e, GROUP_AUDIO, DS5_EVENT_AUDIO_IMPACT);
    if (!v)
        return;
    const EventShape *s = &shapes[DS5_EVENT_AUDIO_IMPACT];
    if (!millis)
        millis = 70;
    if (millis > 500)
        millis = 500;
    low = clampf(low, 0.0f, 1.0f);
    high = clampf(high, 0.0f, 1.0f);
    float bass = low / (low + high);
    float amplitude = clampf((low + 0.45f * high) * cfg->intensity, 0.0f, 1.2f);
    v->start_us = e->last_update_us;
    v->end_us = v->start_us + (uint64_t)millis * 1000u;
    v->attack = 0.002f + bass * 0.003f;
    v->release = (float)millis * 0.00094f;
    v->left = amplitude * (1.0f - cfg->balance * 0.55f);
    v->right = amplitude * (1.0f + cfg->balance * 0.55f);
    v->frequency = 55.0f - 38.0f * bass + 10.0f * cfg->texture;
    v->texture = cfg->texture * (0.90f - 0.35f * bass);
    v->decay = 3.8f - 1.65f * bass;
    v->wave = WAVE_DECAY;
    v->priority = s->priority;
}

void ds5_engine_stop(DS5Engine *e)
{
    if (!e)
        return;
    for (int i = 0; i < DS5_MAX_VOICES; i++)
        e->voices[i].active = 0;
    e->rain_rate = 0;
    e->next_rain_us = 0;
    e->last_menu_repeat_us = 0;
    e->attack_motion_us = 0;
    e->output_left = e->output_right = 0;
}

void ds5_engine_set_context(DS5Engine *e, const DS5GameContext *context)
{
    if (e && context)
        e->context = *context;
}

void ds5_engine_get_context(const DS5Engine *e, DS5GameContext *context)
{
    if (e && context)
        *context = e->context;
}

static float voice_sample(Voice *v, uint64_t now_us)
{
    if (!v->active)
        return 0.0f;
    if (now_us < v->start_us)
        return 0.0f;
    if (now_us >= v->end_us) {
        v->active = 0;
        return 0.0f;
    }
    float elapsed = (now_us - v->start_us) * 1e-6f;
    float duration = (v->end_us - v->start_us) * 1e-6f;
    if (duration <= 0.0f)
        return 0.0f;
    float env = 1.0f;
    if (v->attack > 0.0f && elapsed < v->attack)
        env *= elapsed / v->attack;
    if (v->release > 0.0f) {
        float release_at = duration - v->release;
        if (elapsed > release_at)
            env *= clampf((duration - elapsed) / v->release, 0.0f, 1.0f);
    }
    if (v->wave == WAVE_DECAY || v->event == DS5_EVENT_FOOTSTEP)
        env *= expf(-v->decay * elapsed / duration);

    float wave = 1.0f;
    if (v->frequency > 0.0f) {
        v->phase += v->frequency * 0.005f;
        if (v->phase >= 1.0f)
            v->phase -= floorf(v->phase);
        if (v->wave == WAVE_SINE)
            wave = 0.62f + 0.38f * sinf(v->phase * 2.0f * DS5_PI);
        else if (v->wave == WAVE_SQUARE)
            wave = (sinf(v->phase * 2.0f * DS5_PI) >= 0.0f) ? 1.0f : 0.30f;
        else if (v->wave == WAVE_NOISE) {
            v->last_noise += (rng_unit(&v->rng) * 2.0f - 1.0f) * 0.72f;
            v->last_noise *= 0.56f;
            wave = 0.68f + v->last_noise * 0.50f;
        }
    }
    wave = clampf(1.0f - v->texture + v->texture * wave, 0.0f, 1.2f);
    return env * wave;
}

static float soft_limit(float x)
{
    float a = fabsf(x);
    if (a <= 1.0f)
        return x;
    return (x > 0.0f ? 1.0f : -1.0f) * (1.0f + 0.52f * (1.0f - expf(-(a - 1.0f))));
}

static void schedule_rain(DS5Engine *e, uint64_t now_us)
{
    int level = e->context.rain_level;
    if (level < 0) level = 0;
    if (level > 100) level = 100;
    if (!e->config.events[DS5_EVENT_RAIN].enabled || e->context.rain_sheltered ||
        e->context.rain_underwater || level == 0) {
        if (e->rain_rate > 0.0f)
            drop_group(e, GROUP_RAIN);
        e->rain_rate = 0.0f;
        e->next_rain_us = 0;
        return;
    }
    float normalized = level / 100.0f;
    e->rain_rate = 1.0f + 22.0f * powf(normalized, 1.45f);
    if (!e->next_rain_us || e->next_rain_us > now_us + 1000000ull) {
        e->next_rain_us = now_us +
            (uint64_t)(-logf(1.0f - rng_unit(&e->rng) * 0.9999f) /
                       e->rain_rate * 1000000.0f);
    }
    while (e->next_rain_us <= now_us) {
        Voice *v = alloc_voice(e, GROUP_RAIN, DS5_EVENT_RAIN);
        if (!v)
            break;
        const DS5EventSetting *cfg = &e->config.events[DS5_EVENT_RAIN];
        const EventShape *s = &shapes[DS5_EVENT_RAIN];
        float size = 0.20f + normalized * 0.58f;
        float amp = size * cfg->intensity * (0.50f + rng_unit(&v->rng) * 0.75f);
        v->start_us = e->next_rain_us;
        v->end_us = v->start_us + (uint64_t)((0.010f + rng_unit(&v->rng) * 0.025f) * 1000000.0f);
        v->attack = 0.001f;
        v->release = 0.012f;
        v->left = amp * (rng_unit(&v->rng) < 0.50f ? 1.0f : 0.28f);
        v->right = amp * (v->left > amp * 0.50f ? 0.28f : 1.0f);
        v->frequency = 48.0f + rng_unit(&v->rng) * 58.0f;
        v->texture = clampf(cfg->texture + 0.15f, 0.0f, 1.0f);
        v->decay = 5.0f;
        v->wave = WAVE_NOISE;
        v->priority = s->priority;
        float next = -logf(1.0f - rng_unit(&e->rng) * 0.9999f) / e->rain_rate;
        e->next_rain_us += (uint64_t)(next * 1000000.0f);
        if (e->next_rain_us <= v->start_us)
            e->next_rain_us = v->start_us + 1000ull;
    }
}

void ds5_engine_update(DS5Engine *e, uint64_t now_us, uint8_t *left,
                       uint8_t *right)
{
    if (!e) {
        if (left) *left = 0;
        if (right) *right = 0;
        return;
    }
    if (!e->last_update_us)
        e->last_update_us = now_us;
    float dt = (now_us - e->last_update_us) * 1e-6f;
    if (dt < 0.0f || dt > 0.10f)
        dt = 0.005f;
    e->last_update_us = now_us;
    schedule_rain(e, now_us);

    float transient_l = 0.0f, transient_r = 0.0f;
    float continuous_l = 0.0f, continuous_r = 0.0f;
    float rain_l = 0.0f, rain_r = 0.0f;
    float native_l = 0.0f, native_r = 0.0f;
    float audio_l = 0.0f, audio_r = 0.0f;

    for (int i = 0; i < DS5_MAX_VOICES; i++) {
        Voice *v = &e->voices[i];
        if (v->group == GROUP_ATTACK_PCM) {
            if (v->end_us <= now_us)
                v->active = 0;
            continue;
        }
        float sample = voice_sample(v, now_us);
        if (sample <= 0.0f)
            continue;
        switch (v->group) {
        case GROUP_TRANSIENT:
        case GROUP_DEVICE_TEST:
            {
                float left = v->left;
                float right = v->right;
                if (v->left_end || v->right_end) {
                    float p = (float)(now_us - v->start_us) /
                              (float)(v->end_us - v->start_us);
                    p = clampf(p, 0.0f, 1.0f);
                    left += (v->left_end - left) * p;
                    right += (v->right_end - right) * p;
                }
                transient_l += left * sample;
                transient_r += right * sample;
            }
            break;
        case GROUP_MENU:
            transient_l += 0.40f * v->left * sample;
            transient_r += 0.40f * v->right * sample;
            break;
        case GROUP_CONTINUOUS:
        case GROUP_BOW:
            continuous_l += v->left * sample;
            continuous_r += v->right * sample;
            break;
        case GROUP_RAIN:
            rain_l += v->left * sample;
            rain_r += v->right * sample;
            break;
        case GROUP_NATIVE:
            if (v->left * sample > native_l) native_l = v->left * sample;
            if (v->right * sample > native_r) native_r = v->right * sample;
            break;
        case GROUP_AUDIO:
            audio_l += v->left * sample;
            audio_r += v->right * sample;
            break;
        }
    }

    float sustain_l = continuous_l + rain_l;
    float sustain_r = continuous_r + rain_r;
    float sustain_max = fmaxf(sustain_l, sustain_r);
    if (sustain_max > e->config.max_sustain && sustain_max > 0.0f) {
        float scale = e->config.max_sustain / sustain_max;
        sustain_l *= scale;
        sustain_r *= scale;
    }
    float target_l = transient_l * 0.74f + sustain_l + native_l + audio_l;
    float target_r = transient_r * 0.74f + sustain_r + native_r + audio_r;
    target_l = soft_limit(target_l);
    target_r = soft_limit(target_r);
    target_l = clampf(target_l * e->config.master * e->config.left_gain, 0.0f, 1.0f);
    target_r = clampf(target_r * e->config.master * e->config.right_gain, 0.0f, 1.0f);

    float tau = e->config.smoothing_ms * 0.001f;
    float alpha = tau <= 0.0f ? 1.0f : 1.0f - expf(-dt / tau);
    alpha = clampf(alpha, 0.05f, 1.0f);
    float old_l = e->output_left / 255.0f;
    float old_r = e->output_right / 255.0f;
    float out_l = old_l + (target_l - old_l) * alpha;
    float out_r = old_r + (target_r - old_r) * alpha;
    if (out_l < 0.002f) out_l = 0.0f;
    if (out_r < 0.002f) out_r = 0.0f;
    e->output_left = (uint8_t)lrintf(clampf(out_l, 0.0f, 1.0f) * 255.0f);
    e->output_right = (uint8_t)lrintf(clampf(out_r, 0.0f, 1.0f) * 255.0f);
    if (left) *left = e->output_left;
    if (right) *right = e->output_right;
}

int ds5_engine_active_voices(const DS5Engine *e)
{
    int n = 0;
    if (!e)
        return 0;
    for (int i = 0; i < DS5_MAX_VOICES; i++)
        n += e->voices[i].active != 0;
    return n;
}

float ds5_engine_rain_rate(const DS5Engine *e)
{
    return e ? e->rain_rate : 0.0f;
}

typedef struct {
    const Voice *voice;
    float start;
    float duration;
    float frequency;
} PCMVoice;

static float pcm_carrier(const Voice *v, float phase, float elapsed)
{
    const float fundamental = sinf(phase);
    switch (v->wave) {
    case WAVE_SHOCKWAVE: {
        /* The first wave carries a sharp contact, followed by a lower
           frequency ripple as the shockwave dissipates. */
        float contact = expf(-elapsed / 0.018f);
        float ripple = sinf(phase - (2.0f * DS5_PI * 11.0f) *
                            elapsed * elapsed / (elapsed + 0.036f));
        float onset = v->impact_front * expf(-elapsed / 0.039f);
        /* Add energy across several cycles where the grip actuators
           respond strongly. The original lower carrier carries the tail. */
        float front_phase = phase + (2.0f * DS5_PI * 0.95f) *
                            (1.0f - expf(-elapsed / 0.041f));
        float pressure = (0.80f - 0.21f * contact) * ripple +
                         1.85f * onset * sinf(front_phase);
        return pressure + (0.44f * contact + 0.14f * onset) *
                          v->texture * sinf(2.35f * phase);
    }
    case WAVE_WATER: {
        const float splash = clampf((elapsed - 0.042f) / 0.045f, 0.0f, 1.0f);
        const float ripple = sinf(1.73f * phase) * (0.58f + 0.42f * sinf(0.31f * phase));
        return (1.0f - 0.24f * splash) * fundamental +
               splash * v->texture * 0.38f * ripple;
    }
    case WAVE_SQUARE:
        return (fundamental + v->texture * 0.33f * sinf(3.0f * phase)) * 0.75f;
    case WAVE_NOISE:
        return fundamental * (0.74f + 0.26f * sinf(phase * 0.43f + (v->rng % 7))) +
               v->texture * 0.20f * sinf(phase * 1.73f);
    case WAVE_DECAY:
        return fundamental * 0.80f + v->texture * 0.20f * sinf(2.0f * phase);
    default:
        return fundamental;
    }
}

static void mix_attack_pcm(const DS5AttackSignal *target, DS5PCMFilter *filter,
                           float transient[2], float release_ms)
{
    DS5AttackSignal *a = &filter->attack;
    if (target->level[0] == 0.0f && target->level[1] == 0.0f &&
        a->level[0] < 0.00001f && a->level[1] < 0.00001f) {
        a->level[0] = a->level[1] = 0.0f;
        return;
    }
    if (a->frequency == 0.0f)
        a->frequency = target->frequency;
    const float smoothing = 0.006f; /* Attack and direction tracking at 48 kHz. */
    float release = 3.5f * smoothing / fmaxf(2.0f, release_ms);
    a->frequency += smoothing * (target->frequency - a->frequency);
    a->harmonic += smoothing * (target->harmonic - a->harmonic);
    a->phase_offset += smoothing * (target->phase_offset - a->phase_offset);
    filter->attack_phase += 2.0f * DS5_PI * a->frequency / DS5_PCM_RATE;
    if (filter->attack_phase >= 2.0f * DS5_PI)
        filter->attack_phase -= 2.0f * DS5_PI;
    for (unsigned side = 0; side < 2; ++side) {
        float blend = target->level[side] < a->level[side] ? release : smoothing;
        a->level[side] += blend * (target->level[side] - a->level[side]);
        float phase = filter->attack_phase + (side ? a->phase_offset : 0.0f);
        transient[side] += a->level[side] * ((1.0f - a->harmonic) * sinf(phase) +
                                             a->harmonic * sinf(2.0f * phase));
    }
}

static float compress_menu_pcm(float sample)
{
    const float knee = 0.24f;
    const float headroom = 0.52f;
    float magnitude = fabsf(sample);
    if (magnitude <= knee)
        return sample;
    /* Unity slope at the knee, with progressively less gain on stacked peaks. */
    float excess = magnitude - knee;
    return copysignf(knee + excess / (1.0f + excess / headroom), sample);
}

void ds5_engine_render_pcm(const DS5Engine *e, uint64_t now_us, float *samples,
                           unsigned frames, DS5PCMFilter *filter)
{
    PCMVoice active[DS5_MAX_VOICES];
    unsigned count = 0;
    const float length = frames / (float)DS5_PCM_RATE;
    for (int i = 0; i < DS5_MAX_VOICES; ++i) {
        const Voice *voice = &e->voices[i];
        if (!voice->active || voice->end_us <= now_us)
            continue;
        float start = ((int64_t)voice->start_us - (int64_t)now_us) * 1e-6f;
        if (start >= length)
            continue;
        /* The original frequencies modulate slow HID amplitudes. PCM uses
           a tactile carrier near the independently tested 90 Hz region. */
        active[count++] = (PCMVoice){
            .voice = voice,
            .start = start,
            .duration = (voice->end_us - voice->start_us) * 1e-6f,
            .frequency = clampf(e->config.pcm_tone *
                                (voice->group == GROUP_ATTACK_PCM ? voice->frequency :
                                 48.0f + 1.2f * voice->frequency) *
                                (voice->frequency_scale > 0.0f ? voice->frequency_scale : 1.0f),
                                45.0f, 200.0f)
        };
    }

    const DS5EventSetting *attack_config = &e->config.events[DS5_EVENT_ATTACK_SWING];
    DS5AttackSignal attack = e->attack_motion;
    float intensity = attack_config->enabled ? attack_config->intensity : 0.0f;
    const DS5MotionSetting *motion = &e->config.motion[
        attack.kind >= DS5_WEAPON_ONE_HAND && attack.kind <= DS5_WEAPON_SPEAR ?
        attack.kind - DS5_WEAPON_ONE_HAND : 0];
    intensity *= motion->enabled ? motion->gain : 0.0f;
    if (attack.combo > 1)
        intensity *= e->config.combo_enabled ? e->config.combo_gain : 0.0f;
    if (attack.phase == DS5_ATTACK_CHARGE) {
        const DS5ChargeSetting *charge = &e->config.charge;
        intensity *= charge->enabled ? charge->hold + attack.charge *
                     (charge->max_hold - charge->hold) : 0.0f;
    }
    if (attack.charged_release && e->config.charge.enabled)
        intensity *= e->config.charge.release;

    float power = attack.level[0] * attack.level[0] + attack.level[1] * attack.level[1];
    if (power > 0.0f) {
        float pan = (attack.level[1] * attack.level[1] -
                     attack.level[0] * attack.level[0]) / power;
        pan = clampf(pan * e->config.direction, -1.0f, 1.0f);
        float level = powf(sqrtf(power), 1.0f / (motion->response * e->config.pcm_motion_scale));
        attack.level[0] = level * sqrtf(0.5f * (1.0f - pan));
        attack.level[1] = level * sqrtf(0.5f * (1.0f + pan));
    }
    attack.level[0] *= intensity * (1.0f - 0.6f * attack_config->balance);
    attack.level[1] *= intensity * (1.0f + 0.6f * attack_config->balance);
    attack.frequency = clampf(attack.frequency * motion->frequency * e->config.pcm_tone,
                              42.0f, 210.0f);
    attack.phase_offset *= e->config.direction;
    attack.harmonic *= 0.6f + 0.65f * attack_config->texture;
    DS5AttackSignal release = attack;
    release.level[0] = release.level[1] = 0.0f;

    const float gain[2] = {
        e->config.master * e->config.left_gain,
        e->config.master * e->config.right_gain
    };
    for (unsigned i = 0; i < frames; ++i) {
        const float t = i / (float)DS5_PCM_RATE;
        float transient[2] = {0}, sustain[2] = {0}, menu[2] = {0};
        float motion_mix = 1.0f;
        for (unsigned j = 0; j < count; ++j) {
            const PCMVoice *pcm = &active[j];
            const Voice *v = pcm->voice;
            const float elapsed = t - pcm->start;
            if (elapsed < 0.0f || elapsed >= pcm->duration)
                continue;
            const float attack = fmaxf(v->attack, 0.001f);
            const float release = fmaxf(v->release, 0.002f);
            float envelope = fminf(clampf(elapsed / attack, 0.0f, 1.0f),
                                   clampf((pcm->duration - elapsed) / release, 0.0f, 1.0f));
            if (v->wave == WAVE_DECAY || v->wave == WAVE_SHOCKWAVE ||
                v->event == DS5_EVENT_FOOTSTEP)
                envelope *= expf(-v->decay * elapsed / pcm->duration);
            float phase = 2.0f * DS5_PI * pcm->frequency * elapsed;
            float pressure = envelope * pcm_carrier(v, phase, elapsed);
            float pan = v->left_end || v->right_end ? elapsed / pcm->duration : 0.0f;
            float *mix = v->group == GROUP_CONTINUOUS || v->group == GROUP_RAIN ||
                                 v->group == GROUP_BOW
                             ? sustain : transient;
            if (v->group == GROUP_MENU)
                mix = menu;
            float spread = 0.0f;
            if (v->wave == WAVE_SHOCKWAVE) {
                /* The shockwave takes over contact feedback from the same swing. */
                motion_mix *= 1.0f - 0.76f * envelope;
                float outward = 1.0f - expf(-elapsed / 0.026f);
                spread = v->spread * outward * sinf(2.0f * DS5_PI * 12.0f * elapsed);
            }
            mix[0] += pressure * (v->left + pan * (v->left_end - v->left)) * (1.0f + spread);
            mix[1] += pressure * (v->right + pan * (v->right_end - v->right)) * (1.0f - spread);
        }
        bool fresh = e->attack_motion_us &&
                     now_us + (uint64_t)(i * 1000000ull / DS5_PCM_RATE) <
                         e->attack_motion_us + 65000ull;
        float motion_output[2] = {0};
        mix_attack_pcm(fresh ? &attack : &release, filter, motion_output, motion->release_ms);
        transient[0] += motion_mix * motion_output[0];
        transient[1] += motion_mix * motion_output[1];
        const float max_sustain = e->config.max_sustain;
        float *frame = samples + (size_t)i * DS5_PCM_CHANNELS;
        frame[0] = frame[1] = 0.0f;
        for (unsigned side = 0; side < 2; ++side) {
            float duck = 1.0f / (1.0f + 4.0f * fabsf(transient[side]));
            float input = gain[side] * (transient[side] + duck * compress_menu_pcm(menu[side]) +
                                        clampf(sustain[side], -max_sustain, max_sustain));
            if (!isfinite(input))
                input = 0.0f;
            /* One-pole 18 Hz DC blocker and symmetric soft limiter. */
            float filtered = input - filter->input[side] + 0.997647f * filter->output[side];
            filter->input[side] = input;
            filter->output[side] = fabsf(filtered) < 1e-7f ? 0.0f : filtered;
            float limit = e->config.pcm_limit;
            frame[DS5_PCM_LEFT_INDEX + side] = filtered / (1.0f + fabsf(filtered) / limit);
        }
    }
}

void ds5_engine_copy(DS5Engine *destination, const DS5Engine *source)
{
    *destination = *source;
}
