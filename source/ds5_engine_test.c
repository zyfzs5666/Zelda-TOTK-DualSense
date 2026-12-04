#include "ds5_engine.h"
#include "ds5_feedback.h"

#include <math.h>
#include <stdio.h>
#include <math.h>
#include <string.h>
#include <stdlib.h>

static int failures;

static void expect(int condition, const char *message)
{
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", message);
        failures++;
    }
}

static void test_feedback(void)
{
    DS5FootTracker feet = {0};
    uint64_t records[2] = {10, 20};
    DS5FootState contact[2] = {{8, 1}, {9, 0}};
    expect(!ds5_feedback_contacts(&feet, 1, records, contact, 1), "initial contact seeds");
    contact[1] = (DS5FootState){10, 1};
    expect(ds5_feedback_contacts(&feet, 1, records, contact, 1) == 2, "one right contact");
    expect(!ds5_feedback_contacts(&feet, 1, records, contact, 1), "equal stamp deduplicates");
    contact[1].down = 0;
    expect(!ds5_feedback_contacts(&feet, 1, records, contact, 1), "transient down bit clear");
    contact[1].down = 1;
    expect(!ds5_feedback_contacts(&feet, 1, records, contact, 1), "same stamp down again");
    contact[0] = (DS5FootState){11, 1};
    expect(!ds5_feedback_contacts(&feet, 1, records, contact, 0), "air contact suppressed");
    expect(!ds5_feedback_contacts(&feet, 1, records, contact, 1), "air contact not replayed");
    contact[0].stamp = 12;
    expect(ds5_feedback_contacts(&feet, 1, records, contact, 1) == 1, "next left contact");
    contact[0].stamp = contact[1].stamp = 13;
    expect(!ds5_feedback_contacts(&feet, 1, records, contact, 1), "shared transition stamp");
    expect(!ds5_feedback_contacts(&feet, 2, records, contact, 1), "actor replacement seeds");
    expect(ds5_feedback_ground(2, 36) == DS5_GROUND_GRASS &&
           ds5_feedback_ground(7, 0) == DS5_GROUND_ROCK &&
           ds5_feedback_ground(7, 34) == DS5_GROUND_UNKNOWN, "observed material pairs");
    expect(ds5_feedback_gait(0.8f) == DS5_GAIT_SLOW && ds5_feedback_gait(2.2f) == DS5_GAIT_WALK &&
           ds5_feedback_gait(4.7f) == DS5_GAIT_RUN && ds5_feedback_gait(7) == DS5_GAIT_SPRINT,
           "four speed bands");

    DS5MenuTracker menu = {0};
    DS5MenuState state = {.equipment_valid = 7};
    DS5FeedbackEvent event;
    expect(!ds5_feedback_menu(&menu, &state, &event), "menu initial snapshot is silent");
    state.session = 2;
    state.page = 1;
    state.focus = 10;
    expect(ds5_feedback_menu(&menu, &state, &event) && event.detail == DS5_MENU_OPEN, "menu opened");
    state.choice = 1;
    expect(!ds5_feedback_menu(&menu, &state, &event), "input without UI change is silent");
    state.focus++;
    expect(ds5_feedback_menu(&menu, &state, &event) && event.detail == DS5_MENU_FOCUS, "moved focus");
    state.page++;
    state.focus++;
    expect(ds5_feedback_menu(&menu, &state, &event) && event.detail == DS5_MENU_PAGE, "page owns focus reset");
    state.dialog = 1;
    expect(ds5_feedback_menu(&menu, &state, &event) && event.detail == DS5_MENU_CONFIRM, "real dialog transition");
    state.dialog = 0;
    state.choice = 2;
    expect(ds5_feedback_menu(&menu, &state, &event) && event.detail == DS5_MENU_CANCEL, "real dialog dismissal");
    state.equipped[2] = 100;
    expect(ds5_feedback_menu(&menu, &state, &event) && event.detail == DS5_MENU_EQUIP &&
           event.direction < 0, "observed shield equip");
    state.equipped[2] = 0;
    expect(ds5_feedback_menu(&menu, &state, &event) && event.detail == DS5_MENU_UNEQUIP, "observed unequip");
    state.map_valid = 1;
    expect(!ds5_feedback_menu(&menu, &state, &event), "map baseline");
    state.map_position[0] = 3;
    expect(!ds5_feedback_menu(&menu, &state, &event), "subthreshold map drift");
    state.map_position[0] = 9;
    expect(ds5_feedback_menu(&menu, &state, &event) && event.detail == DS5_MENU_MAP_CURSOR &&
           event.direction > 0, "map accumulates real distance and resolves direction");
    expect(!ds5_feedback_menu(&menu, &state, &event), "held direction at map boundary is silent");

    const uint64_t now = 1000000;
    event.time_us = now - 10000;
    expect(!ds5_feedback_fresh(&event, now, 0), "disconnected event dropped");
    expect(!ds5_feedback_fresh(&event, now, now - 5000), "pre-reconnect event dropped");
    expect(ds5_feedback_fresh(&event, now, now - 30000), "fresh post-connect event");
    expect(!ds5_feedback_fresh(&event, now + 80000, now - 30000), "aged event dropped");

    DS5Engine *engine = ds5_engine_create(5);
    DS5Config config, old, migrated;
    ds5_config_defaults(&config);
    old = config;
    old.version = 7;
    old.size = DS5_CONFIG_V7_SIZE;
    old.footstep_rock = 1.37f;
    old.charge.full = 0.81f;
    expect(ds5_config_decode(&migrated, &old, DS5_CONFIG_V7_SIZE) == 2 &&
           migrated.footstep_rock == 1.37f && migrated.charge.full == 0.81f &&
           migrated.foot_pulse.threshold == config.foot_pulse.threshold &&
           migrated.menu_pulse.threshold == config.menu_pulse.threshold,
           "v7 retains user fields and seeds v8 values");
    config.foot_pulse.threshold = 1.0f;
    config.menu_pulse.threshold = 80;
    config.pcm_limit = 0.36f;
    ds5_engine_set_config(engine, &config);
    event = (DS5FeedbackEvent){.time_us = now, .kind = DS5_FEEDBACK_FOOT, .strength = 1,
                               .direction = -1, .speed = 0.8f, .ground = DS5_GROUND_ROCK};
    expect(!ds5_engine_feedback(engine, &event, now), "live foot threshold");
    event.speed = 2.2f;
    expect(ds5_engine_feedback(engine, &event, now), "above foot threshold");
    event.kind = DS5_FEEDBACK_MENU;
    event.detail = DS5_MENU_FOCUS;
    expect(ds5_engine_feedback(engine, &event, now), "first focus pulse");
    event.time_us = now + 79000;
    expect(!ds5_engine_feedback(engine, &event, now + 79000), "fast repeat limited");
    event.time_us = now + 80000;
    expect(ds5_engine_feedback(engine, &event, now + 80000), "repeat after configured interval");
    event.time_us = now + 2000;
    event.detail = DS5_MENU_CONFIRM;
    expect(ds5_engine_feedback(engine, &event, now + 2000), "semantic confirmation bypasses repeat gate");
    event.kind = DS5_FEEDBACK_GENERIC;
    event.time_us = now;
    event.type = DS5_EVENT_EXPLOSION;
    event.strength = 2;
    expect(ds5_engine_feedback(engine, &event, now), "mixed explosion admitted");
    float frames[480 * DS5_PCM_CHANNELS];
    DS5PCMFilter filter = {0};
    ds5_engine_render_pcm(engine, now, frames, 480, &filter);
    int bounded = 1, speakers_silent = 1;
    for (unsigned i = 0; i < 480; ++i) {
        float *frame = frames + i * DS5_PCM_CHANNELS;
        speakers_silent &= frame[0] == 0 && frame[1] == 0;
        bounded &= fabsf(frame[2]) < config.pcm_limit && fabsf(frame[3]) < config.pcm_limit;
    }
    expect(bounded && speakers_silent, "mixed PCM stays within limit and speaker lanes are silent");
    ds5_engine_clear_feedback(engine);
    expect(!ds5_engine_active_voices(engine), "reconnected device starts without previous pulses");
    ds5_engine_destroy(engine);
}

static void render_feedback_test(const DS5Config *config, DS5FeedbackEvent event,
                                 float *samples, unsigned frames)
{
    DS5Engine *engine = ds5_engine_create(5);
    DS5PCMFilter filter = {0};
    ds5_engine_set_config(engine, config);
    ds5_engine_feedback(engine, &event, 1000000);
    ds5_engine_render_pcm(engine, 1000000, samples, frames, &filter);
    ds5_engine_destroy(engine);
}

static void test_feedback_parameters(void)
{
    enum { FRAMES = 4800 };
    float baseline[FRAMES * DS5_PCM_CHANNELS], updated[FRAMES * DS5_PCM_CHANNELS];
    DS5Config defaults;
    ds5_config_defaults(&defaults);
    for (unsigned menu = 0; menu < 2; ++menu) {
        DS5FeedbackEvent event = {
            .kind = menu ? DS5_FEEDBACK_MENU : DS5_FEEDBACK_FOOT, .detail = DS5_MENU_CONFIRM,
            .strength = 1, .speed = 4.7f, .direction = menu ? 0 : -1,
            .ground = DS5_GROUND_GRASS
        };
        render_feedback_test(&defaults, event, baseline, FRAMES);
        for (unsigned control = 0; control < 6; ++control) {
            DS5Config config = defaults;
            DS5PulseSetting *pulse = menu ? &config.menu_pulse : &config.foot_pulse;
            DS5EventSetting *effect = menu ? &config.menu : &config.events[DS5_EVENT_FOOTSTEP];
            switch (control) {
            case 0: effect->intensity *= 0.3f; break;
            case 1: effect->balance = -0.75f; break;
            case 2: pulse->frequency = 1.4f; break;
            case 3: pulse->duration = 1.4f; break;
            case 4: pulse->onset = 1.8f; break;
            case 5: effect->texture = 0.95f; break;
            }
            render_feedback_test(&config, event, updated, FRAMES);
            float change = 0.0f;
            for (unsigned frame = 0; frame < FRAMES; ++frame) {
                unsigned lane = frame * DS5_PCM_CHANNELS + DS5_PCM_LEFT_INDEX;
                change += fabsf(baseline[lane] - updated[lane]) +
                          fabsf(baseline[lane + 1] - updated[lane + 1]);
            }
            expect(change > 0.01f, menu ? "menu control changes rendered waveform" :
                                         "foot control changes rendered waveform");
        }
    }
}

static void check_menu_pcm(const float *samples, unsigned frames, float limit,
                           float peak[2])
{
    int bounded = 1, speakers_silent = 1;
    peak[0] = peak[1] = 0.0f;
    for (unsigned i = 0; i < frames; ++i) {
        const float *frame = samples + i * DS5_PCM_CHANNELS;
        speakers_silent &= frame[0] == 0.0f && frame[1] == 0.0f;
        for (unsigned side = 0; side < 2; ++side) {
            float value = fabsf(frame[DS5_PCM_LEFT_INDEX + side]);
            bounded &= isfinite(value) && value < limit;
            peak[side] = fmaxf(peak[side], value);
        }
    }
    expect(bounded && speakers_silent, "menu PCM stays below limit on both grips");
}

static void test_menu_gain(void)
{
    static const float gains[] = {0.0f, 1.0f, 2.0f, 3.5f, DS5_MENU_MAX_INTENSITY};
    static const DS5MenuCue cues[] = {
        DS5_MENU_OPEN, DS5_MENU_CLOSE, DS5_MENU_FOCUS, DS5_MENU_PAGE,
        DS5_MENU_CONFIRM, DS5_MENU_EQUIP, DS5_MENU_MAP_CURSOR
    };
    /* Measured with default settings before changing the menu compressor. */
    static const float default_peaks[] = {
        .093790f, .080654f, .044074f, .081053f, .089733f, .110207f, .030306f
    };
    enum { FRAMES = DS5_PCM_RATE / 10 };
    float pcm[FRAMES * DS5_PCM_CHANNELS];
    DS5Config defaults, cfg, decoded;
    ds5_config_defaults(&defaults);
    expect(defaults.menu.intensity == 1.0f, "menu defaults to 100 percent");
    cfg = defaults;
    cfg.menu.intensity = 1.73f;
    expect(ds5_config_decode(&decoded, &cfg, sizeof cfg) == 1 &&
           decoded.menu.intensity == cfg.menu.intensity, "v8 retains saved menu gain");
    cfg.menu.intensity = DS5_MENU_MAX_INTENSITY + 0.01f;
    expect(ds5_config_decode(&decoded, &cfg, sizeof cfg) == 2 &&
           decoded.menu.intensity == 1.0f, "invalid menu gain restores default");

    for (unsigned i = 0; i < sizeof cues / sizeof *cues; ++i) {
        float previous[2] = {0};
        for (unsigned j = 0; j < sizeof gains / sizeof *gains; ++j) {
            cfg = defaults;
            cfg.menu.intensity = gains[j];
            expect(ds5_config_decode(&decoded, &cfg, sizeof cfg) == 1 &&
                   decoded.menu.intensity == gains[j], "menu gain round-trips through config decode");
            DS5FeedbackEvent event = {.kind = DS5_FEEDBACK_MENU, .detail = cues[i], .strength = 1.0f};
            render_feedback_test(&decoded, event, pcm, FRAMES);
            float peak[2];
            check_menu_pcm(pcm, FRAMES, cfg.pcm_limit, peak);
            for (unsigned side = 0; side < 2; ++side) {
                expect(j ? peak[side] > previous[side] + 0.015f : peak[side] == 0.0f,
                       "each menu gain step increases peak, zero is silent");
                if (gains[j] == 1.0f)
                    expect(fabsf(peak[side] - default_peaks[i]) < 0.0002f,
                           "100 percent matches the previous PCM peak");
                previous[side] = peak[side];
            }
        }
    }

    DS5Engine *engine = ds5_engine_create(5);
    cfg = defaults;
    cfg.menu.intensity = DS5_MENU_MAX_INTENSITY;
    cfg.pcm_limit = 0.36f;
    ds5_engine_set_config(engine, &cfg);
    DS5PCMFilter filter = {0};
    const unsigned interval_ms = (unsigned)cfg.menu_pulse.threshold;
    const unsigned interval_frames = DS5_PCM_RATE * interval_ms / 1000u;
    const unsigned gap_start = DS5_PCM_RATE * 42u / 1000u;
    for (unsigned i = 0; i < 5; ++i) {
        uint64_t time = 1000000 + i * interval_ms * 1000ull;
        DS5FeedbackEvent focus = {.kind = DS5_FEEDBACK_MENU, .detail = DS5_MENU_FOCUS,
                                  .strength = 1.0f, .time_us = time};
        ds5_engine_update(engine, time, NULL, NULL);
        expect(ds5_engine_feedback(engine, &focus, time), "each allowed scroll tick produces a pulse");
        focus.time_us += 1000;
        expect(!ds5_engine_feedback(engine, &focus, focus.time_us), "too-fast scroll tick suppressed");
        ds5_engine_render_pcm(engine, time, pcm, interval_frames, &filter);
        float peak[2], gap[2];
        check_menu_pcm(pcm, interval_frames, cfg.pcm_limit, peak);
        check_menu_pcm(pcm + gap_start * DS5_PCM_CHANNELS, interval_frames - gap_start,
                       cfg.pcm_limit, gap);
        expect(peak[0] > 0.1f && peak[1] > 0.1f && gap[0] < 0.01f && gap[1] < 0.01f,
               "rapid scroll pulses have a quiet gap at 500 percent");
    }
    const uint64_t time = 1500000;
    ds5_engine_update(engine, time, NULL, NULL);
    ds5_engine_foot_contact(engine, 1, 5.0f, DS5_GROUND_ROCK, NULL);
    ds5_engine_attack(engine, DS5_ATTACK_RIGHT_TO_LEFT, 2.0f);
    ds5_engine_attack_cue(engine, DS5_ATTACK_CUE_CHARGE_FULL, 1.0f, 0.5f, 0.5f, time);
    DS5FeedbackEvent confirm = {.kind = DS5_FEEDBACK_MENU, .detail = DS5_MENU_CONFIRM, .strength = 1.0f};
    DS5FeedbackEvent equip = {.kind = DS5_FEEDBACK_MENU, .detail = DS5_MENU_EQUIP, .strength = 1.0f};
    expect(ds5_engine_feedback(engine, &confirm, time) && ds5_engine_feedback(engine, &equip, time),
           "overlapping 500 percent menu peaks mixed with game effects");
    ds5_engine_render_pcm(engine, time, pcm, FRAMES, &filter);
    float peak[2];
    check_menu_pcm(pcm, FRAMES, cfg.pcm_limit, peak);
    ds5_engine_destroy(engine);
}

static void advance(DS5Engine *e, uint64_t *now, int steps, uint8_t *left,
                    uint8_t *right)
{
    for (int i = 0; i < steps; i++) {
        *now += 5000;
        ds5_engine_update(e, *now, left, right);
        expect(*left <= 255 && *right <= 255, "output is bounded");
    }
}

static float motion_peak(const float *pcm, unsigned side)
{
    float peak = 0.0f;
    for (unsigned i = 0; i < 480; ++i)
        peak = fmaxf(peak, fabsf(pcm[i * DS5_PCM_CHANNELS + DS5_PCM_LEFT_INDEX + side]));
    return peak;
}

static void test_melee_motion(void)
{
    DS5AttackPose pose = {.rotation = {{1,0,0}, {0,1,0}, {0,0,1}}};
    DS5AttackSample s = {
        .time_us = 100000, .actor = 11, .weapon = 22, .graph = 33,
        .verb = 67, .kind = DS5_WEAPON_TWO_HAND, .charge = -1.0f,
        .player = pose, .held = pose
    };
    DS5AttackTracker tracker = {0};
    ds5_attack_update(&tracker, &s);
    expect(tracker.strike == 1 && tracker.phase == DS5_ATTACK_PREPARE &&
           tracker.signal.level[0] == 0.0f && tracker.signal.level[1] == 0.0f,
           "stationary attack preparation is quiet");
    s.time_us += 16000;
    s.frame = 9.0f;
    s.charge_windup = true;
    ds5_attack_update(&tracker, &s);
    s.time_us += 16000;
    s.frame = 17.0f;
    ds5_attack_update(&tracker, &s);
    float partial = tracker.signal.level[1];
    s.time_us += 16000;
    s.frame = 37.0f;
    ds5_attack_update(&tracker, &s);
    expect(partial > 0.0f && tracker.phase == DS5_ATTACK_CHARGE &&
           tracker.signal.level[1] > partial * 2.0f, "heavy charge ramps with animation");
    s.time_us += 16000;
    s.frame = 38.4f;
    s.collision_window = true;
    s.held.origin[0] = -0.28f;
    ds5_attack_update(&tracker, &s);
    expect(tracker.strike == 1 && tracker.phase == DS5_ATTACK_ACCELERATE &&
           tracker.signal.level[1] > tracker.signal.level[0] &&
           tracker.signal.level[1] > partial * 3.0f, "rightward swing follows the charge");

    s.kind = DS5_WEAPON_ONE_HAND;
    s.frame = 0;
    s.collision_window = s.charge_windup = false;
    s.held = pose;
    memset(&tracker, 0, sizeof tracker);
    ds5_attack_update(&tracker, &s);
    s.time_us += 16000;
    s.graph = 44;
    ds5_attack_update(&tracker, &s);
    s.verb = 129;
    for (unsigned i = 0; i < 24; ++i) {
        s.time_us += 16000;
        ds5_attack_update(&tracker, &s);
    }
    expect(tracker.strike == 1 && tracker.phase == DS5_ATTACK_PREPARE &&
           tracker.signal.level[0] == 0.0f, "finisher holds retain the same strike");
    s.time_us += 16000;
    s.frame = 8;
    s.held.origin[0] = 0.32f;
    s.collision_window = true;
    ds5_attack_update(&tracker, &s);
    expect(tracker.strike == 1 && tracker.signal.level[0] > tracker.signal.level[1],
           "after the hold the same strike swings left");
    s.time_us += 16000;
    s.verb = 67;
    s.frame = 0;
    s.graph = 33;
    s.collision_window = false;
    ds5_attack_update(&tracker, &s);
    expect(tracker.strike == 2 && tracker.combo == 2, "combo attack uses a new identity");
    s.graph = 0;
    ds5_attack_update(&tracker, &s);
    expect(tracker.strike == 2 && tracker.phase == DS5_ATTACK_IDLE &&
           tracker.signal.level[0] == 0.0f && tracker.signal.level[1] == 0.0f,
           "cancel ends the strike and drops the output target");

    DS5AttackTracker turned = {0}, straight = {0};
    s.graph = 44;
    s.verb = 129;
    s.kind = DS5_WEAPON_SPEAR;
    s.held = pose;
    s.collision_window = true;
    DS5AttackSample opposite = s;
    opposite.player.rotation[0][0] = opposite.held.rotation[0][0] = -1.0f;
    opposite.player.rotation[2][2] = opposite.held.rotation[2][2] = -1.0f;
    ds5_attack_update(&straight, &s);
    ds5_attack_update(&turned, &opposite);
    s.time_us += 16000;
    s.held.origin[2] = 0.38f;
    s.frame = 1;
    opposite.time_us = s.time_us;
    opposite.frame = s.frame;
    opposite.held.origin[2] = -0.38f;
    ds5_attack_update(&straight, &s);
    ds5_attack_update(&turned, &opposite);
    expect(straight.velocity[2] > 5.0f &&
           fabsf(straight.signal.level[0] - straight.signal.level[1]) < 0.001f &&
           fabsf(straight.signal.level[0] - turned.signal.level[0]) < 0.001f &&
           fabsf(straight.signal.frequency - turned.signal.frequency) < 0.001f,
           "forward thrust is bilateral and survives a 180 degree turn");

    DS5AttackTracker up = {0}, down = {0};
    s.held = pose;
    ds5_attack_update(&up, &s);
    ds5_attack_update(&down, &s);
    s.time_us += 16000;
    s.frame = 2;
    s.held.origin[1] = 0.30f;
    ds5_attack_update(&up, &s);
    s.held.origin[1] = -0.30f;
    ds5_attack_update(&down, &s);
    expect(up.signal.frequency > down.signal.frequency && down.signal.harmonic > up.signal.harmonic,
           "up and down have distinct carriers and texture");

    DS5Engine *engine = ds5_engine_create(74);
    DS5PCMFilter filter = {0};
    float pcm[480 * DS5_PCM_CHANNELS] = {0};
    DS5AttackSignal signal = {.level = {0.7f, 0.15f}, .frequency = 133.0f, .harmonic = 0.3f};
    ds5_engine_attack_motion(engine, &signal, s.time_us);
    ds5_engine_render_pcm(engine, s.time_us, pcm, 480, &filter);
    expect(motion_peak(pcm, 0) > 3.0f * motion_peak(pcm, 1),
           "attack panning goes to the expected PCM actuator");
    uint8_t left = 0, right = 0;
    ds5_engine_update(engine, s.time_us, &left, &right);
    expect(!left && !right, "motion attack does not enter HID rumble");
    ds5_engine_trigger(engine, DS5_EVENT_WEAPON_HIT, 1.0f, 0.0f, DS5_GROUND_UNKNOWN);
    ds5_engine_render_pcm(engine, s.time_us + 10000, pcm, 480, &filter);
    unsigned clean = 0;
    for (unsigned i = 0; i < 480; ++i) {
        const float *frame = pcm + i * DS5_PCM_CHANNELS;
        clean += frame[0] == 0.0f && frame[1] == 0.0f &&
                 fabsf(frame[2]) < 1.0f && fabsf(frame[3]) < 1.0f;
    }
    expect(clean == 480 && motion_peak(pcm, 1) > 0.05f,
           "mixing motion and impact leaves speaker channels silent and levels bounded");
    for (unsigned i = 0; i < 8; ++i)
        ds5_engine_render_pcm(engine, s.time_us + 300000 + 10000 * i, pcm, 480, &filter);
    expect(motion_peak(pcm, 0) < 0.003f && motion_peak(pcm, 1) < 0.003f,
           "stale motion target fades to silence");
    ds5_engine_destroy(engine);
}


static void test_attack_cues(void)
{
    DS5AttackPose pose = {.rotation = {{1,0,0}, {0,1,0}, {0,0,1}}};
    DS5AttackSample s = {
        .time_us = 100000, .actor = 11, .weapon = 22, .graph = 33,
        .verb = 67, .kind = DS5_WEAPON_ONE_HAND, .charge = -1.0f,
        .player = pose, .held = pose
    };
    DS5AttackTracker tracker = {0};
    ds5_attack_update(&tracker, &s);
    s.time_us += 16000;
    s.charge_windup = s.charge_first = true;
    ds5_attack_update(&tracker, &s);
    expect(tracker.cue == DS5_ATTACK_CUE_CHARGE_FIRST, "first charge stage gives a cue");
    s.time_us += 16000;
    ds5_attack_update(&tracker, &s);
    expect(tracker.cue == DS5_ATTACK_CUE_NONE, "held stage does not repeat");
    s.time_us += 16000;
    s.charge_full = true;
    ds5_attack_update(&tracker, &s);
    expect(tracker.cue == DS5_ATTACK_CUE_CHARGE_FULL && tracker.charge == 1.0f,
           "second charge stage gives its own cue");
    s.time_us += 16000;
    s.charge_windup = false;
    ds5_attack_update(&tracker, &s);
    s.time_us += 16000;
    s.charge_windup = true;
    ds5_attack_update(&tracker, &s);
    expect(tracker.cue == DS5_ATTACK_CUE_NONE, "a transient flag drop does not replay full charge");
    s.time_us += 16000;
    s.weapon++;
    s.kind = DS5_WEAPON_TWO_HAND;
    ds5_attack_update(&tracker, &s);
    expect(tracker.cue == DS5_ATTACK_CUE_NONE, "heavy spin uses no blue charge cue");
    s.time_us += 16000;
    s.verb = 136;
    s.graph++;
    s.held.origin[1] = 1.5f;
    s.charge_windup = false;
    ds5_attack_update(&tracker, &s);
    expect(tracker.cue == DS5_ATTACK_CUE_NONE, "charge release still winds up");
    s.time_us += 16000;
    s.held.origin[1] = 2.3f;
    s.collision_window = true;
    ds5_attack_update(&tracker, &s);
    expect(tracker.cue == DS5_ATTACK_CUE_NONE, "attack window opens above the floor");
    s.time_us += 16000;
    s.held.origin[1] = 1.12f;
    ds5_attack_update(&tracker, &s);
    expect(tracker.cue == DS5_ATTACK_CUE_NONE, "downswing has not reached the floor");
    s.time_us += 16000;
    s.held.origin[1] = 0.23f;
    ds5_attack_update(&tracker, &s);
    expect(tracker.cue == DS5_ATTACK_CUE_CHARGE_IMPACT, "heavy finisher follows the near-floor blade pose");
    s.time_us += 16000;
    ds5_attack_update(&tracker, &s);
    expect(tracker.cue == DS5_ATTACK_CUE_NONE, "heavy finisher emits one shockwave");

    s.graph = 0;
    ds5_attack_update(&tracker, &s);
    s.verb = 131;
    s.graph = 55;
    s.time_us += 16000;
    ds5_attack_update(&tracker, &s);
    expect(tracker.cue == DS5_ATTACK_CUE_NONE, "an airborne swing creates no ground shockwave");
    s.time_us += 16000;
    s.graph++;
    s.floor_contact = true;
    ds5_attack_update(&tracker, &s);
    expect(tracker.cue == DS5_ATTACK_CUE_JUMP_IMPACT, "floor contact creates a landing shockwave");
    s.time_us += 16000;
    ds5_attack_update(&tracker, &s);
    expect(tracker.cue == DS5_ATTACK_CUE_NONE, "the landing cue is issued once");

    DS5Engine *engine = ds5_engine_create(2026);
    DS5PCMFilter filter = {0};
    float pcm[480 * DS5_PCM_CHANNELS];
    ds5_engine_attack_cue(engine, DS5_ATTACK_CUE_CHARGE_IMPACT, 1.1f, 0.85f, 0.7f, s.time_us);
    ds5_engine_render_pcm(engine, s.time_us, pcm, 480, &filter);
    expect(motion_peak(pcm, 0) > 0.1f && motion_peak(pcm, 1) > 0.1f,
           "the leading impact is bilateral");
    ds5_engine_render_pcm(engine, s.time_us + 100000, pcm, 480, &filter);
    expect(motion_peak(pcm, 0) > 0.05f && motion_peak(pcm, 1) > 0.05f,
           "the impact has a decaying shockwave tail");
    uint8_t left = 0, right = 0;
    ds5_engine_update(engine, s.time_us + 100000, &left, &right);
    expect(!left && !right, "shockwaves do not use HID rumble");
    ds5_engine_destroy(engine);
}


static float cue_peak_at(const DS5Config *config, DS5AttackCue cue, float size,
                         float strength, float spread, unsigned blocks)
{
    DS5Engine *engine = ds5_engine_create(34);
    DS5PCMFilter filter = {0};
    float samples[480 * DS5_PCM_CHANNELS];
    ds5_engine_set_config(engine, config);
    ds5_engine_attack_cue(engine, cue, strength, size, spread, 100000);
    float peak = 0.0f;
    for (unsigned i = 0; i < blocks; ++i) {
        ds5_engine_render_pcm(engine, 100000 + i * 10000, samples, 480, &filter);
        peak = fmaxf(peak, motion_peak(samples, 0));
        peak = fmaxf(peak, motion_peak(samples, 1));
    }
    ds5_engine_destroy(engine);
    return peak;
}

static float cue_peak(const DS5Config *config, DS5AttackCue cue, float size)
{
    return cue_peak_at(config, cue, size, 1.0f, 0.7f, 8);
}

static void test_console_gains(void)
{
    DS5Config defaults, config;
    ds5_config_defaults(&defaults);
    float small = cue_peak(&defaults, DS5_ATTACK_CUE_JUMP_IMPACT, 0.22f);
    float large = cue_peak(&defaults, DS5_ATTACK_CUE_JUMP_IMPACT, 0.85f);
    expect(large > 1.17f * small, "footprint changes peak within the same attack type");
    /* Footprints and spread from the standing sword jump and heavy finisher
       captures. Use a lower contact strength for the larger shockwave. */
    float standing = cue_peak_at(&defaults, DS5_ATTACK_CUE_JUMP_IMPACT,
                                 0.517f, 0.99f, 0.561f, 3);
    float finisher = cue_peak_at(&defaults, DS5_ATTACK_CUE_CHARGE_IMPACT,
                                 0.78f, 1.03f, 0.69f, 3);
    expect(finisher > 1.22f * standing,
           "captured heavy finisher has a stronger PCM onset within 30 ms");
    config = defaults;
    config.charge.full_ms = config.charge.first_ms;
    float first = cue_peak(&config, DS5_ATTACK_CUE_CHARGE_FIRST, 0.0f);
    float full = cue_peak(&config, DS5_ATTACK_CUE_CHARGE_FULL, 0.0f);
    expect(full > first * 1.40f, "full charge has a stronger peak at equal duration");
    config.charge.full = 0.02f;
    ds5_config_validate(&config);
    expect(config.charge.full >= 1.30f * config.charge.first, "blue stage ordering is enforced");

    config = defaults;
    config.master = 0.80f;
    config.shock.gain = 1.50f;
    float combined = cue_peak(&config, DS5_ATTACK_CUE_JUMP_IMPACT, 0.22f);
    float raw_default = small / (1.0f - small);
    float raw_combined = combined / (1.0f - combined);
    expect(fabsf(raw_combined / raw_default - 1.20f) < 0.01f,
           "global 80 percent and impact 150 percent multiply to 120 before the limiter");
    expect(fabsf(cue_peak(&config, DS5_ATTACK_CUE_CHARGE_FIRST, 0.0f) -
                 first * (0.80f / (1.0f - 0.20f * first))) < 0.005f,
           "shock gain leaves charge cue gain independent");
    config.pcm_limit = 0.35f;
    config.master = config.shock.master = 2.0f;
    config.shock.gain = 2.50f;
    expect(cue_peak(&config, DS5_ATTACK_CUE_CHARGE_IMPACT, 1.0f) < 0.35f,
           "the final peak respects the PCM ceiling");
    config.shock.enabled = 0;
    expect(cue_peak(&config, DS5_ATTACK_CUE_CHARGE_IMPACT, 1.0f) == 0.0f,
           "shock enable silences only the shock voice");

    config = defaults;
    config.version = 6;
    config.size = DS5_CONFIG_V6_SIZE;
    config.master = 0.77f;
    config.right_trigger.mode = DS5_TRIGGER_BOW;
    config.events[DS5_EVENT_FOOTSTEP].intensity = 2.6f;
    DS5Config decoded;
    expect(ds5_config_decode(&decoded, &config, DS5_CONFIG_V6_SIZE) == 2 &&
           decoded.master == 0.77f && decoded.right_trigger.mode == DS5_TRIGGER_BOW &&
           decoded.events[DS5_EVENT_FOOTSTEP].intensity == 2.6f &&
           decoded.shock.gain == defaults.shock.gain, "v6 preferences migrate to v7");
    config = defaults;
    config.master = NAN;
    config.motion[0].gain = 700.0f;
    expect(ds5_config_decode(&decoded, &config, sizeof config) == 2 &&
           decoded.master == defaults.master && decoded.motion[0].gain == defaults.motion[0].gain,
           "invalid numeric settings safely recover");
    expect(ds5_config_decode(&decoded, &config, 12) == 0 && decoded.master == defaults.master,
           "truncated config leaves safe defaults");
}


int main(void)
{
    DS5Engine *e = ds5_engine_create(0x123456789abcdef0ull);
    expect(e != NULL, "engine creation");
    if (!e)
        return 1;
    DS5Config cfg;
    ds5_config_defaults(&cfg);
    uint8_t bow[11];
    ds5_bow_trigger_effect(&cfg, 1.0f, bow);
    uint32_t zones = bow[1] | ((uint32_t)bow[2] << 8);
    uint32_t force = bow[3] | ((uint32_t)bow[4] << 8) |
                     ((uint32_t)bow[5] << 16) | ((uint32_t)bow[6] << 24);
    expect(bow[0] == 0x21 && zones == 0x3ff &&
           (force & 7u) < ((force >> 27) & 7u),
           "bow resistance increases down the trigger travel");
    cfg.right_trigger.start = 0.8f;
    ds5_bow_trigger_effect(&cfg, 1.0f, bow);
    expect(bow[1] == 0 && bow[2] == 3, "bow start gates the resistance zones");
    cfg.right_trigger.start = 0.0f;
    ds5_bow_trigger_effect(&cfg, 0.95f, bow);
    expect(bow[0] == 0x21, "bow uses resistance while charging");
    ds5_bow_trigger_effect(&cfg, 1.0f, bow);
    expect(bow[0] == 0x21, "full draw retains trigger resistance");
    cfg.smoothing_ms = 2.0f;
    cfg.enable_native_bridge = 1;
    ds5_engine_set_config(e, &cfg);

    uint64_t now = 1000000;
    uint8_t l = 0, r = 0;
    advance(e, &now, 10, &l, &r);

    for (int i = 0; i < 80; ++i) {
        ds5_engine_bow_hold(e, 0.9f, now);
        advance(e, &now, 1, &l, &r);
    }
    float held_pcm[240 * DS5_PCM_CHANNELS];
    DS5PCMFilter held_filter = {0};
    ds5_engine_render_pcm(e, now, held_pcm, 240, &held_filter);
    float held_peak = 0;
    for (unsigned i = 0; i < 240; ++i) {
        const float *frame = held_pcm + i * DS5_PCM_CHANNELS;
        expect(frame[0] == 0 && frame[1] == 0 && frame[DS5_PCM_LEFT_INDEX] == 0,
               "full-draw texture stays on the right actuator");
        held_peak = fmaxf(held_peak, fabsf(frame[DS5_PCM_RIGHT_INDEX]));
    }
    expect(held_peak > 0.05f && ds5_engine_active_voices(e) == 1,
           "held bow sustains one PCM voice past the short onset");
    ds5_engine_bow_hold(e, 0.0f, now);
    advance(e, &now, 4, &l, &r);
    expect(ds5_engine_active_voices(e) == 0, "released bow fades promptly");
    ds5_engine_stop(e);

    ds5_engine_native_rumble(e, 65535, 0, 180);
    advance(e, &now, 10, &l, &r);
    expect(l > r + 20, "left and right are independent");

    ds5_engine_stop(e);
    advance(e, &now, 50, &l, &r);
    expect(l == 0 && r == 0, "stop releases both outputs");

    ds5_engine_trigger(e, DS5_EVENT_EXPLOSION, 1.0f, 0.10f, DS5_GROUND_UNKNOWN);
    advance(e, &now, 8, &l, &r);
    expect(l > 80 && r > 80, "near explosion has a strong impact");
    ds5_engine_trigger(e, DS5_EVENT_EXPLOSION, 1.0f, 0.95f, DS5_GROUND_UNKNOWN);
    advance(e, &now, 8, &l, &r);
    expect(l < 230 && r < 230, "distant explosion is attenuated");

    ds5_engine_stop(e);
    advance(e, &now, 5, &l, &r);
    ds5_engine_trigger(e, DS5_EVENT_ATTACK_SWING, 1.0f, 0.0f,
                       DS5_GROUND_UNKNOWN);
    advance(e, &now, 4, &l, &r);
    expect(l > r + 8, "weapon sweep starts on the left actuator");
    advance(e, &now, 28, &l, &r);
    expect(r > l + 4, "weapon sweep crosses to the right actuator");

    ds5_engine_stop(e);
    DS5GameContext ctx = {0};
    ctx.rain_level = 100;
    ds5_engine_set_context(e, &ctx);
    advance(e, &now, 400, &l, &r);
    expect(ds5_engine_rain_rate(e) > 10.0f, "heavy rain creates stochastic pulses");
    float heavy_rate = ds5_engine_rain_rate(e);
    ctx.rain_level = 10;
    ds5_engine_set_context(e, &ctx);
    advance(e, &now, 30, &l, &r);
    expect(ds5_engine_rain_rate(e) < heavy_rate * 0.25f, "light rain is much sparser");
    ctx.rain_sheltered = 1;
    ds5_engine_set_context(e, &ctx);
    advance(e, &now, 10, &l, &r);
    expect(ds5_engine_rain_rate(e) == 0.0f, "shelter disables rain texture");

    ctx.rain_sheltered = 0;
    ctx.rain_level = 0;
    ds5_engine_set_context(e, &ctx);
    ds5_engine_stop(e);
    for (int i = 0; i < DS5_EVENT_COUNT; i++) {
        if (i == DS5_EVENT_RAIN)
            continue;
        ds5_engine_trigger(e, (DS5EventType)i, 1.0f, 0.0f, DS5_GROUND_STONE);
        advance(e, &now, 3, &l, &r);
    }
    expect(ds5_engine_active_voices(e) > 0, "event pool accepts gameplay effects");

    ds5_engine_stop(e);
    ds5_engine_test_rumble(e, 65535, 0, 180);
    DS5PCMFilter filter = {0};
    float frames[480 * DS5_PCM_CHANNELS];
    ds5_engine_render_pcm(e, now + 10000, frames, 480, &filter);
    unsigned silent = 0;
    float min_left = 0.0f, max_left = 0.0f;
    for (unsigned i = 0; i < 480; ++i) {
        const float *frame = frames + i * DS5_PCM_CHANNELS;
        silent += frame[0] == 0.0f && frame[1] == 0.0f && frame[3] == 0.0f;
        if (frame[2] < min_left) min_left = frame[2];
        if (frame[2] > max_left) max_left = frame[2];
    }
    expect(silent == 480, "left PCM keeps right and the speaker channels silent");
    expect(min_left < -0.15f && max_left > 0.15f, "left PCM is a bipolar waveform");

    for (int side = 0; side < 2; ++side) {
        ds5_engine_stop(e);
        ds5_engine_foot_contact(e, side, 4.5f, DS5_GROUND_STONE, NULL);
        memset(&filter, 0, sizeof filter);
        ds5_engine_render_pcm(e, now + 5000, frames, 480, &filter);
        unsigned other_silent = 0, audible = 0;
        for (unsigned i = 0; i < 480; ++i) {
            const float *frame = frames + i * DS5_PCM_CHANNELS;
            other_silent += frame[0] == 0.0f && frame[1] == 0.0f &&
                            frame[3 - side] == 0.0f;
            audible += frame[2 + side] > 0.02f;
        }
        expect(other_silent == 480 && audible > 0, "foot contact drives its own PCM channel");
    }

    const float settings[] = {0.0f, 1.0f, DS5_FOOTSTEP_MAX_INTENSITY};
    float peaks[3] = {0};
    for (unsigned setting = 0; setting < sizeof settings / sizeof settings[0]; ++setting) {
        ds5_engine_stop(e);
        cfg.events[DS5_EVENT_FOOTSTEP].intensity = settings[setting];
        ds5_engine_set_config(e, &cfg);
        ds5_engine_foot_contact(e, 0, 4.5f, DS5_GROUND_UNKNOWN, NULL);
        memset(&filter, 0, sizeof filter);
        ds5_engine_render_pcm(e, now + 5000, frames, 480, &filter);
        for (unsigned i = 0; i < 480; ++i)
            peaks[setting] = fmaxf(peaks[setting], fabsf(frames[i * DS5_PCM_CHANNELS + 2]));
    }
    expect(peaks[0] == 0.0f && peaks[2] > 1.5f * peaks[1] && peaks[2] < 1.0f,
           "footstep control mutes and boosts the PCM waveform");

    cfg.events[DS5_EVENT_FOOTSTEP].intensity = 1.0f;
    ds5_engine_set_config(e, &cfg);
    static const struct { int ground; float speed; } steps[] = {
        {DS5_GROUND_GRASS, 2.0f}, {DS5_GROUND_ROCK, 2.0f},
        {DS5_GROUND_ROCK, 7.0f}, {DS5_GROUND_WATER, 2.0f}
    };
    float energies[sizeof steps / sizeof *steps] = {0};
    for (unsigned sample = 0; sample < sizeof steps / sizeof *steps; ++sample) {
        ds5_engine_stop(e);
        ds5_engine_foot_contact(e, 0, steps[sample].speed, steps[sample].ground, NULL);
        memset(&filter, 0, sizeof filter);
        for (unsigned offset = 0; offset < 90; offset += 10) {
            ds5_engine_render_pcm(e, now + offset * 1000, frames, 480, &filter);
            for (unsigned i = 0; i < 480; ++i) {
                const float *frame = frames + i * DS5_PCM_CHANNELS;
                float left = frame[DS5_PCM_LEFT_INDEX];
                energies[sample] += left * left;
                expect(frame[DS5_PCM_RIGHT_INDEX] == 0.0f,
                       "surface texture stays on the active foot channel");
            }
        }
    }
    expect(energies[0] < energies[1], "grass pulse is lighter than rock at walking speed");
    expect(energies[1] < energies[2], "running pulse has more energy than walking");
    expect(energies[3] > 0.0f, "water produces a mixed pulse and splash");

    DS5FootAudio dark = {.impact = 0.6f, .brightness = 0.18f, .sustain = 0.45f};
    DS5FootAudio bright = {.impact = 0.6f, .brightness = 0.86f, .sustain = 0.45f};
    float reference[480 * DS5_PCM_CHANNELS];
    ds5_engine_stop(e);
    ds5_engine_foot_contact(e, 1, 4.5f, DS5_GROUND_ROCK, &dark);
    memset(&filter, 0, sizeof filter);
    ds5_engine_render_pcm(e, now + 5000, reference, 480, &filter);
    ds5_engine_stop(e);
    ds5_engine_foot_contact(e, 1, 4.5f, DS5_GROUND_ROCK, &bright);
    memset(&filter, 0, sizeof filter);
    ds5_engine_render_pcm(e, now + 5000, frames, 480, &filter);
    float shape_difference = 0.0f;
    unsigned right_only = 0;
    for (unsigned i = 0; i < 480; ++i) {
        unsigned frame = i * DS5_PCM_CHANNELS;
        shape_difference += fabsf(reference[frame + DS5_PCM_RIGHT_INDEX] -
                                   frames[frame + DS5_PCM_RIGHT_INDEX]);
        right_only += frames[frame] == 0.0f && frames[frame + 1] == 0.0f &&
                      frames[frame + DS5_PCM_LEFT_INDEX] == 0.0f;
    }
    expect(shape_difference > 5.0f && right_only == 480,
           "audio features shape the right foot independently at fixed impact");

    ds5_engine_stop(e);
    ds5_engine_audio_haptic(e, 0.0f, 0.8f, 90);
    memset(&filter, 0, sizeof filter);
    ds5_engine_render_pcm(e, now + 8000, frames, 480, &filter);
    unsigned centered = 0;
    float peak = 0.0f;
    for (unsigned i = 0; i < 480; ++i) {
        const float *frame = frames + i * DS5_PCM_CHANNELS;
        centered += frame[DS5_PCM_LEFT_INDEX] == frame[DS5_PCM_RIGHT_INDEX];
        peak = fmaxf(peak, fabsf(frame[DS5_PCM_LEFT_INDEX]));
    }
    expect(centered == 480 && peak > 0.05f,
           "a bright non-spatial impact has energy in both actuators");

    ds5_engine_stop(e);
    ds5_engine_trigger(e, DS5_EVENT_SWIM, 0.85f, 0.0f, DS5_GROUND_WATER);
    memset(&filter, 0, sizeof filter);
    ds5_engine_render_pcm(e, now + 22000, frames, 480, &filter);
    float swim_peak[2] = {0};
    unsigned swim_silent_speakers = 0;
    for (unsigned i = 0; i < 480; ++i) {
        const float *frame = frames + i * DS5_PCM_CHANNELS;
        swim_peak[0] = fmaxf(swim_peak[0], fabsf(frame[DS5_PCM_LEFT_INDEX]));
        swim_peak[1] = fmaxf(swim_peak[1], fabsf(frame[DS5_PCM_RIGHT_INDEX]));
        swim_silent_speakers += frame[0] == 0.0f && frame[1] == 0.0f;
    }
    expect(swim_peak[0] > 0.05f && swim_peak[1] > 0.05f && swim_silent_speakers == 480,
           "surface swimming produces a pulse on both actuators");
    ds5_engine_stop(e);
    ds5_engine_swim_dash(e, 1.42f);
    memset(&filter, 0, sizeof filter);
    ds5_engine_render_pcm(e, now + 42000, frames, 480, &filter);
    float dash_peak[2] = {0};
    unsigned dash_silent_speakers = 0;
    for (unsigned i = 0; i < 480; ++i) {
        const float *frame = frames + i * DS5_PCM_CHANNELS;
        dash_peak[0] = fmaxf(dash_peak[0], fabsf(frame[DS5_PCM_LEFT_INDEX]));
        dash_peak[1] = fmaxf(dash_peak[1], fabsf(frame[DS5_PCM_RIGHT_INDEX]));
        dash_silent_speakers += frame[0] == 0.0f && frame[1] == 0.0f;
    }
    expect(dash_peak[0] > 2.0f * swim_peak[0] && dash_peak[1] > 2.0f * swim_peak[1] &&
           dash_silent_speakers == 480,
           "swim dash opens with a stronger impact on both actuators");
    advance(e, &now, 50, &l, &r);
    expect(ds5_engine_active_voices(e) == 0, "swim dash pulse expires without refresh");

    ds5_engine_stop(e);
    ds5_engine_trigger(e, DS5_EVENT_EXPLOSION, 0.8f, 0.2f, DS5_GROUND_UNKNOWN);
    memset(&filter, 0, sizeof filter);
    ds5_engine_render_pcm(e, now + 8000, reference, 480, &filter);
    ds5_engine_horse_contact(e, 1, 6.5f, DS5_GROUND_WOOD);
    memset(&filter, 0, sizeof filter);
    ds5_engine_render_pcm(e, now + 8000, frames, 480, &filter);
    float added_left = 0.0f, added_right = 0.0f;
    unsigned protected_frames = 0;
    for (unsigned i = 0; i < 480; ++i) {
        unsigned frame = i * DS5_PCM_CHANNELS;
        float left_sample = frames[frame + DS5_PCM_LEFT_INDEX];
        float right_sample = frames[frame + DS5_PCM_RIGHT_INDEX];
        added_left += fabsf(left_sample - reference[frame + DS5_PCM_LEFT_INDEX]);
        added_right += fabsf(right_sample - reference[frame + DS5_PCM_RIGHT_INDEX]);
        protected_frames += frames[frame] == 0.0f && frames[frame + 1] == 0.0f &&
                            fabsf(left_sample) < 1.0f && fabsf(right_sample) < 1.0f;
    }
    expect(added_right > added_left && protected_frames == 480,
           "a right hoof adds a separate voice during a mixed explosion");

    ds5_engine_stop(e);
    ctx.rain_level = 85;
    ds5_engine_set_context(e, &ctx);
    float rain_peak[2] = {0};
    memset(&filter, 0, sizeof filter);
    for (unsigned block = 0; block < 160; ++block) {
        advance(e, &now, 1, &l, &r);
        ds5_engine_render_pcm(e, now, frames, 240, &filter);
        for (unsigned i = 0; i < 240; ++i) {
            const float *frame = frames + i * DS5_PCM_CHANNELS;
            rain_peak[0] = fmaxf(rain_peak[0], fabsf(frame[DS5_PCM_LEFT_INDEX]));
            rain_peak[1] = fmaxf(rain_peak[1], fabsf(frame[DS5_PCM_RIGHT_INDEX]));
        }
    }
    expect(rain_peak[0] > 0.05f && rain_peak[1] > 0.05f,
           "rain generates PCM micro-pulses on both sides");
    ctx.rain_sheltered = 1;
    ds5_engine_set_context(e, &ctx);
    advance(e, &now, 1, &l, &r);
    expect(ds5_engine_active_voices(e) == 0 && ds5_engine_rain_rate(e) == 0.0f,
           "shelter silences active rain voices");

    test_melee_motion();
    test_attack_cues();
    test_console_gains();
    test_feedback();
    test_feedback_parameters();
    test_menu_gain();
    ds5_engine_destroy(e);
    if (!failures)
        puts("All haptic engine tests passed.");
    return failures ? 1 : 0;
}
