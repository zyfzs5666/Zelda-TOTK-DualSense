#include "ds5_types.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

static const char *const event_names_en[DS5_EVENT_COUNT] = {
    "Rain", "Horse hoof", "Explosion", "Attack swing", "Weapon hit",
    "Weapon clash", "Shield block", "Damage", "Critical hit", "Special attack",
    "Arrow shot", "Arrow hit", "Footstep", "Jump", "Landing",
    "Swimming", "Climbing", "Gliding", "Thunder", "Native game rumble",
    "Audio impact"
};

static const wchar_t *const event_names_zh[DS5_EVENT_COUNT] = {
    L"雨滴反馈", L"马蹄落地", L"爆炸冲击", L"武器挥动", L"武器命中",
    L"武器碰撞", L"盾牌格挡", L"受到伤害", L"暴击反馈", L"特殊攻击",
    L"弓箭射出", L"弓箭命中", L"脚步反馈", L"跳跃", L"落地",
    L"游泳反馈", L"攀爬反馈", L"滑翔反馈", L"雷电反馈", L"游戏原生振动",
    L"音频冲击增强"
};

static const char *const ground_names_en[] = {
    "unknown", "grass", "stone", "wood", "mud", "snow", "water", "sand", "metal", "rock"
};

void ds5_config_defaults(DS5Config *c)
{
    memset(c, 0, sizeof *c);
    c->magic = DS5_CONFIG_MAGIC;
    c->version = DS5_CONFIG_VERSION;
    c->size = sizeof *c;
    c->master = 1.0f;
    c->left_gain = 1.0f;
    c->right_gain = 1.0f;
    c->smoothing_ms = 9.0f;
    c->max_sustain = 0.82f;
    c->enable_native_bridge = 0;
    c->auto_connect = 1;
    c->auto_load_config = 1;

    for (int i = 0; i < DS5_EVENT_COUNT; i++) {
        c->events[i].enabled = 1;
        c->events[i].intensity = 1.0f;
        c->events[i].texture = 0.55f;
        c->events[i].balance = 0.0f;
    }
    c->events[DS5_EVENT_RAIN].intensity = 0.82f;
    c->events[DS5_EVENT_RAIN].texture = 0.90f;
    c->events[DS5_EVENT_HORSE].intensity = 1.05f;
    c->events[DS5_EVENT_HORSE].texture = 0.66f;
    c->events[DS5_EVENT_EXPLOSION].intensity = 1.25f;
    c->events[DS5_EVENT_EXPLOSION].texture = 0.72f;
    c->events[DS5_EVENT_NATIVE_GAME].intensity = 1.0f;
    c->events[DS5_EVENT_NATIVE_GAME].texture = 0.45f;
    c->events[DS5_EVENT_AUDIO_IMPACT].intensity = 0.95f;
    c->events[DS5_EVENT_AUDIO_IMPACT].texture = 0.60f;

    c->left_trigger.enabled = 1;
    c->left_trigger.mode = DS5_TRIGGER_SHIELD;
    c->left_trigger.force = 0.32f;
    c->left_trigger.start = 0.20f;
    c->left_trigger.end = 0.72f;
    c->left_trigger.curve = 0.65f;

    c->right_trigger.enabled = 1;
    c->right_trigger.mode = DS5_TRIGGER_BOW;
    c->right_trigger.force = 0.75f;
    c->right_trigger.start = 0.0f;
    c->right_trigger.end = 1.0f;
    c->right_trigger.curve = 0.75f;
    c->bow_initial_force = 0.18f;
    c->bow_middle_force = 0.38f;
    c->bow_end_force = 0.60f;
    c->bow_max_force = 0.75f;
    c->bow_tension_strength = 0.72f;
    c->bow_tension_ms = 150.0f;
    for (unsigned i = 0; i < 3; ++i)
        c->motion[i] = (DS5MotionSetting){1, 1.0f, 1.0f, 1.0f, 3.5f};
    c->shock = (DS5ShockSetting){1, 1.0f, 1.0f, 0.60f, 1.0f, 1.0f};
    c->charge = (DS5ChargeSetting){
        1, 1.0f, 0.29f, 0.69f, 45.0f, 68.0f, 147.6f, 177.6f,
        1.0f, 1.0f, 1.0f
    };
    c->combo_gain = c->direction = c->pcm_limit = c->pcm_tone = c->pcm_motion_scale = 1.0f;
    c->combo_enabled = 1;
    c->footstep_grass = c->footstep_rock = c->footstep_other = 1.0f;
    c->foot_pulse = (DS5PulseSetting){1.0f, 1.0f, 1.0f, 0.40f};
    c->menu = (DS5EventSetting){.enabled = 1, .intensity = 1.0f, .texture = 0.35f};
    c->menu_pulse = (DS5PulseSetting){1.0f, 1.0f, 1.0f, 55.0f};
}

static float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

void ds5_bow_trigger_effect(const DS5Config *config, float charge, uint8_t effect[11])
{
    static const unsigned knot_zones[] = {0, 3, 6, 9};
    const float forces[] = {config->bow_initial_force, config->bow_middle_force,
                            config->bow_end_force, config->bow_max_force};
    const float draw = 0.72f + 0.28f * clampf(charge, 0.0f, 1.0f);
    unsigned mask = 0, packed = 0;
    unsigned start_zone = (unsigned)ceilf(clampf(config->right_trigger.start, 0.0f, 1.0f) * 9);
    for (unsigned zone = start_zone; zone < 10; ++zone) {
        unsigned segment = zone < 9 ? zone / 3 : 2;
        float blend = ((float)zone - knot_zones[segment]) / 3.0f;
        blend = blend * blend * (3.0f - 2.0f * blend);
        float force = forces[segment] + (forces[segment + 1] - forces[segment]) * blend;
        unsigned level = (unsigned)lroundf(clampf(force * draw, 0.0f, 1.0f) * 8.0f);
        if (level) {
            mask |= 1u << zone;
            packed |= (level - 1) << (3 * zone);
        }
    }
    memset(effect, 0, 11);
    if (!mask)
        return;
    /* DualSense Feedback (0x21): ten enabled travel zones with three bits per level. */
    effect[0] = 0x21;
    effect[1] = (uint8_t)mask;
    effect[2] = (uint8_t)(mask >> 8);
    for (unsigned i = 0; i < 4; ++i)
        effect[3 + i] = (uint8_t)(packed >> (8 * i));
}

static void range(float *value, float low, float high, float fallback)
{
    if (!isfinite(*value) || *value < low || *value > high)
        *value = fallback;
}

int ds5_config_validate(DS5Config *c)
{
    if (!c || c->magic != DS5_CONFIG_MAGIC || c->version != DS5_CONFIG_VERSION ||
        c->size != sizeof *c)
        return 0;
    DS5Config defaults;
    ds5_config_defaults(&defaults);
    range(&c->master, 0.0f, 2.0f, defaults.master);
    range(&c->left_gain, 0.0f, 2.0f, defaults.left_gain);
    range(&c->right_gain, 0.0f, 2.0f, defaults.right_gain);
    range(&c->smoothing_ms, 2.0f, 40.0f, defaults.smoothing_ms);
    range(&c->max_sustain, 0.3f, 1.0f, defaults.max_sustain);
    for (int i = 0; i < DS5_EVENT_COUNT; i++) {
        DS5EventSetting *e = &c->events[i];
        e->enabled = e->enabled != 0;
        float max_intensity = i == DS5_EVENT_FOOTSTEP ? DS5_FOOTSTEP_MAX_INTENSITY : 2.0f;
        range(&e->intensity, 0.0f, max_intensity, defaults.events[i].intensity);
        range(&e->texture, 0.0f, 1.0f, defaults.events[i].texture);
        range(&e->balance, -1.0f, 1.0f, defaults.events[i].balance);
    }
    const DS5TriggerSetting *t[2] = {&c->left_trigger, &c->right_trigger};
    for (int i = 0; i < 2; i++) {
        DS5TriggerSetting *s = (DS5TriggerSetting *)t[i];
        if (s->mode > DS5_TRIGGER_SHIELD)
            s->mode = DS5_TRIGGER_OFF;
        const DS5TriggerSetting *def = i ? &defaults.right_trigger : &defaults.left_trigger;
        range(&s->force, 0.0f, 1.0f, def->force);
        range(&s->start, 0.0f, 1.0f, def->start);
        range(&s->end, 0.0f, 1.0f, def->end);
        range(&s->curve, 0.0f, 1.0f, def->curve);
        s->start = clampf(s->start, 0.0f, 1.0f);
        s->end = clampf(s->end, s->start, 1.0f);
        s->curve = clampf(s->curve, 0.0f, 1.0f);
        s->enabled = s->enabled != 0;
    }
    range(&c->bow_initial_force, 0.0f, 1.0f, defaults.bow_initial_force);
    range(&c->bow_middle_force, 0.0f, 1.0f, defaults.bow_middle_force);
    range(&c->bow_end_force, 0.0f, 1.0f, defaults.bow_end_force);
    range(&c->bow_max_force, 0.0f, 1.0f, defaults.bow_max_force);
    range(&c->bow_tension_strength, 0.0f, 1.5f, defaults.bow_tension_strength);
    range(&c->bow_tension_ms, 60.0f, 350.0f, defaults.bow_tension_ms);
    c->bow_middle_force = clampf(c->bow_middle_force,
                                 c->bow_initial_force, 1.0f);
    c->bow_end_force = clampf(c->bow_end_force, c->bow_middle_force, 1.0f);
    c->bow_max_force = clampf(c->bow_max_force, c->bow_end_force, 1.0f);
    c->enable_native_bridge = !!c->enable_native_bridge;
    c->combo_enabled = !!c->combo_enabled;
    for (unsigned i = 0; i < 3; ++i) {
        DS5MotionSetting *m = &c->motion[i];
        m->enabled = !!m->enabled;
        range(&m->gain, 0.0f, 2.0f, 1.0f);
        range(&m->response, 0.50f, 1.70f, 1.0f);
        range(&m->frequency, 0.65f, 1.35f, 1.0f);
        range(&m->release_ms, 2.0f, 36.0f, 3.5f);
    }
    c->shock.enabled = !!c->shock.enabled;
    range(&c->shock.gain, 0.0f, 2.5f, defaults.shock.gain);
    range(&c->shock.size_response, 0.0f, 2.0f, defaults.shock.size_response);
    range(&c->shock.spread, 0.0f, 1.0f, defaults.shock.spread);
    range(&c->shock.duration, 0.50f, 1.50f, defaults.shock.duration);
    range(&c->shock.master, 0.0f, 2.0f, defaults.shock.master);
    c->charge.enabled = !!c->charge.enabled;
    range(&c->charge.gain, 0.0f, 2.0f, defaults.charge.gain);
    range(&c->charge.first, 0.0f, 0.85f, defaults.charge.first);
    range(&c->charge.full, 0.0f, 1.2f, defaults.charge.full);
    c->charge.full = fmaxf(c->charge.full, c->charge.first * 1.30f);
    range(&c->charge.first_ms, 25.0f, 120.0f, defaults.charge.first_ms);
    range(&c->charge.full_ms, 25.0f, 150.0f, defaults.charge.full_ms);
    range(&c->charge.first_hz, 70.0f, 185.0f, defaults.charge.first_hz);
    range(&c->charge.full_hz, 70.0f, 200.0f, defaults.charge.full_hz);
    range(&c->charge.hold, 0.0f, 2.0f, defaults.charge.hold);
    range(&c->charge.max_hold, 0.0f, 2.0f, defaults.charge.max_hold);
    range(&c->charge.release, 0.0f, 2.0f, defaults.charge.release);
    range(&c->combo_gain, 0.0f, 2.0f, defaults.combo_gain);
    range(&c->direction, 0.0f, 1.5f, defaults.direction);
    range(&c->pcm_limit, 0.15f, 1.0f, defaults.pcm_limit);
    range(&c->pcm_tone, 0.70f, 1.30f, defaults.pcm_tone);
    range(&c->pcm_motion_scale, 0.50f, 1.50f, defaults.pcm_motion_scale);
    range(&c->footstep_grass, 0.0f, 2.0f, defaults.footstep_grass);
    range(&c->footstep_rock, 0.0f, 2.0f, defaults.footstep_rock);
    range(&c->footstep_other, 0.0f, 2.0f, defaults.footstep_other);
    c->menu.enabled = !!c->menu.enabled;
    range(&c->menu.intensity, 0.0f, DS5_MENU_MAX_INTENSITY, defaults.menu.intensity);
    range(&c->menu.balance, -1.0f, 1.0f, defaults.menu.balance);
    range(&c->menu.texture, 0.0f, 1.0f, defaults.menu.texture);
    DS5PulseSetting *pulse[] = {&c->foot_pulse, &c->menu_pulse};
    for (unsigned i = 0; i < sizeof pulse / sizeof *pulse; ++i) {
        range(&pulse[i]->frequency, 0.65f, 1.50f, 1.0f);
        range(&pulse[i]->duration, 0.50f, 1.50f, 1.0f);
        range(&pulse[i]->onset, 0.50f, 2.00f, 1.0f);
    }
    range(&c->foot_pulse.threshold, 0.1f, 2.0f, defaults.foot_pulse.threshold);
    range(&c->menu_pulse.threshold, 35.0f, 160.0f, defaults.menu_pulse.threshold);
    return 1;
}

int ds5_config_decode(DS5Config *out, const void *data, unsigned bytes)
{
    _Static_assert(offsetof(DS5Config, motion) == DS5_CONFIG_V6_SIZE, "v6 layout");
    _Static_assert(offsetof(DS5Config, foot_pulse) == DS5_CONFIG_V7_SIZE, "v7 layout");
    uint32_t header[3];
    ds5_config_defaults(out);
    if (!data || bytes < sizeof header)
        return 0;
    memcpy(header, data, sizeof header);
    if (header[0] != DS5_CONFIG_MAGIC || header[2] != bytes)
        return 0;
    if ((header[1] == 6 && bytes == DS5_CONFIG_V6_SIZE) ||
        (header[1] == 7 && bytes == DS5_CONFIG_V7_SIZE)) {
        memcpy(out, data, bytes);
        out->size = sizeof *out;
        out->version = DS5_CONFIG_VERSION;
        ds5_config_validate(out);
        return 2;
    }
    if (header[1] != DS5_CONFIG_VERSION || bytes != sizeof *out)
        return 0;
    memcpy(out, data, bytes);
    ds5_config_validate(out);
    return memcmp(out, data, bytes) ? 2 : 1;
}

const char *ds5_event_name_en(DS5EventType event)
{
    return (unsigned)event < DS5_EVENT_COUNT ? event_names_en[event] : "Unknown";
}

const wchar_t *ds5_event_name_zh(DS5EventType event)
{
    return (unsigned)event < DS5_EVENT_COUNT ? event_names_zh[event] : L"未知";
}

const char *ds5_ground_name_en(DS5Ground ground)
{
    return (unsigned)ground < sizeof ground_names_en / sizeof *ground_names_en
               ? ground_names_en[ground]
               : "unknown";
}
