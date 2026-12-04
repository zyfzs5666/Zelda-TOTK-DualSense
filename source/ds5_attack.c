#include "ds5_attack.h"

#include <math.h>
#include <string.h>

static float limit(float x, float low, float high)
{
    return fminf(high, fmaxf(low, x));
}

static float dot(const float a[3], const float b[3])
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

DS5WeaponKind ds5_attack_weapon_kind(const char *name)
{
    if (!strncmp(name, "Weapon_Spear_", 12))
        return DS5_WEAPON_SPEAR;
    if (!strncmp(name, "Weapon_Lsword_", 14))
        return DS5_WEAPON_TWO_HAND;
    if (!strncmp(name, "Weapon_Sword_", 13))
        return DS5_WEAPON_ONE_HAND;
    return DS5_WEAPON_UNKNOWN;
}

bool ds5_attack_pose_valid(const DS5AttackPose *pose)
{
    for (unsigned i = 0; i < 3; ++i) {
        if (!isfinite(pose->origin[i]) ||
            !(fabsf(dot(pose->rotation[i], pose->rotation[i]) - 1.0f) < 0.08f))
            return false;
        for (unsigned j = 0; j < i; ++j)
            if (!(fabsf(dot(pose->rotation[i], pose->rotation[j])) < 0.08f))
                return false;
    }
    return true;
}

static void weapon_point(const DS5AttackSample *sample, float relative[3])
{
    /* The actor's local +Z points along the held weapon. The lever arm is
       representative of its class, rather than a measured collider extent. */
    static const float lever[] = {0.0f, 0.75f, 1.10f, 1.45f};
    for (unsigned i = 0; i < 3; ++i)
        relative[i] = sample->held.origin[i] - sample->player.origin[i] +
                      sample->held.rotation[i][2] * lever[sample->kind];
}

static void project_motion(const DS5AttackPose *player, const float world[3],
                           float local[3])
{
    /* TotK has +Y up and character +Z forward. Forward cross up is right.
       Project into facing space so camera yaw is irrelevant. */
    for (unsigned i = 0; i < 3; ++i) {
        float axis[3] = {player->rotation[0][i], player->rotation[1][i],
                         player->rotation[2][i]};
        local[i] = dot(world, axis) * (i == 0 ? -1.0f : 1.0f);
    }
}

static bool aerial_strike(int verb)
{
    return verb == 131 || verb == 132 || verb == 259;
}

static void estimate_shockwave(DS5AttackTracker *t, const DS5AttackSample *s, bool slam)
{
    /* Unitless footprint estimate from motion. The recorded heavy finisher
       covers more ground than a standing jump. The ground-sweep reach is
       measured from the player to a point on the equipped weapon. */
    float reach = limit((t->impact_reach - 0.45f) / 2.35f, 0.0f, 1.0f);
    float down = limit(t->peak_down_speed / 34.0f, 0.0f, 1.0f);
    float drop = slam ? 0.0f : limit((t->airborne_height - s->player.origin[1]) / 5.0f,
                                     0.0f, 1.0f);
    t->impact_size = limit((slam ? 0.51f : 0.12f) + 0.27f * reach +
                           0.22f * down + 0.31f * drop, 0.0f, 1.0f);
    t->impact_spread = limit(0.18f + 0.54f * t->impact_size + 0.20f * reach,
                             0.0f, 1.0f);
    /* The footprint already accounts for drop and downward speed. Keep the
       direct contact term modest so it cannot erase the spread difference. */
    float contact = fmaxf(down, fminf(t->speed / 40.0f, 1.0f) * 0.65f);
    t->cue_strength = 0.90f + 0.14f * contact + 0.035f * drop;
}

static void update_cue(DS5AttackTracker *t, const DS5AttackSample *s, bool continuing,
                       bool closing_window, float weapon_height)
{
    t->cue = DS5_ATTACK_CUE_NONE;
    if (aerial_strike(s->verb)) {
        if (!t->airborne_seen)
            t->airborne_height = s->player.origin[1];
        t->airborne_height = fmaxf(t->airborne_height, s->player.origin[1]);
        t->airborne_seen |= !s->floor_contact;
        if (s->floor_contact && t->airborne_seen && !t->jump_impact_seen) {
            t->jump_impact_seen = true;
            t->cue = DS5_ATTACK_CUE_JUMP_IMPACT;
            estimate_shockwave(t, s, false);
        }
    } else {
        t->airborne_seen = t->jump_impact_seen = false;
    }

    if (s->verb == 136 && s->kind == DS5_WEAPON_TWO_HAND && !t->slam_contact_seen) {
        t->slam_top_y = fmaxf(t->slam_top_y, weapon_height);
        float descent = t->slam_top_y - weapon_height;
        /* AtCollision opens with the blade overhead. The tracked point
           approaches the floor after the downswing, within that window.
           Its clearance includes error from the class-based lever arm. */
        bool near_floor = weapon_height <= 0.35f && descent >= 0.65f;
        if ((s->collision_window && near_floor) ||
            (closing_window && descent >= 0.65f)) {
            t->slam_contact_seen = true;
            t->cue = DS5_ATTACK_CUE_CHARGE_IMPACT;
            estimate_shockwave(t, s, true);
        }
    }
    if (s->verb != 67 || !continuing)
        t->charge_stage = 0;

    if (s->verb == 67 && s->kind != DS5_WEAPON_TWO_HAND &&
        s->charge_windup && !s->collision_window) {
        unsigned stage = s->charge_full ? 2 : s->charge_first ? 1 : 0;
        if (stage > t->charge_stage) {
            t->charge_stage = stage;
            t->charge = stage * 0.5f;
            t->cue = stage == 2 ? DS5_ATTACK_CUE_CHARGE_FULL : DS5_ATTACK_CUE_CHARGE_FIRST;
            t->cue_strength = 1.0f;
        }
    }
}

void ds5_attack_update(DS5AttackTracker *t, const DS5AttackSample *s)
{
    DS5AttackSample prev = t->previous;
    t->previous = *s;
    if (!s->graph || !s->weapon) {
        uint64_t last_id = t->strike;
        memset(t, 0, sizeof *t);
        t->strike = last_id;
        return;
    }

    bool continuing = prev.graph && prev.actor == s->actor && prev.weapon == s->weapon;
    bool rewound = s->frame + 0.75f < prev.frame;
    /* The body action and the animation graph can publish on adjacent game
       ticks. A pre-swing graph and the following swing belong to one strike,
       including when the verb still reports 67 at the graph transition. */
    bool basic_attack = s->verb == 67 || s->verb == 129;
    bool same_aerial_action = aerial_strike(prev.verb) && aerial_strike(s->verb) &&
                             !t->jump_impact_seen;
    bool preparation_transition = basic_attack && t->seen_prepare && !t->window_seen;
    bool new_strike = !continuing ||
                      ((prev.graph != s->graph || rewound) &&
                       !preparation_transition && !same_aerial_action);
    if (new_strike) {
        t->strike++;
        t->combo = continuing ? t->combo + 1 : 1;
        t->started_us = s->time_us;
        t->window_seen = false;
        t->ready_seen = false;
        t->seen_prepare = false;
        t->charge = prev.verb == 67 && s->verb == 136 && continuing ? t->charge : 0.0f;
        t->charge_start_frame = -1.0f;
        t->last_pose_us = 0;
        t->impact_reach = t->peak_down_speed = 0.0f;
        t->slam_top_y = -INFINITY;
        t->slam_contact_seen = false;
        if (!continuing) {
            memset(t->velocity, 0, sizeof t->velocity);
            t->speed = t->acceleration = 0.0f;
            t->airborne_seen = t->jump_impact_seen = false;
        }
    }
    bool prepare = s->verb == 67 && !s->collision_window && !t->window_seen;
    t->seen_prepare |= basic_attack && !s->collision_window && !t->window_seen;

    float world[3];
    weapon_point(s, world);
    project_motion(&s->player, world, t->position);
    float dt = t->last_pose_us && s->time_us > t->last_pose_us
                   ? (s->time_us - t->last_pose_us) * 1e-6f : 0.0f;
    float difference[3];
    for (unsigned i = 0; i < 3; ++i)
        difference[i] = world[i] - t->last_point[i];
    bool moved = dot(difference, difference) > 0.000004f;
    if (dt >= 0.003f && dt <= 0.075f && moved) {
        float local[3];
        project_motion(&s->player, difference, local);
        float raw_speed = sqrtf(dot(local, local)) / dt;
        float mix = 1.0f - expf(-dt / 0.012f);
        float old_speed = t->speed;
        if (raw_speed <= 100.0f)
            for (unsigned i = 0; i < 3; ++i)
                t->velocity[i] += mix * (local[i] / dt - t->velocity[i]);
        t->speed = sqrtf(dot(t->velocity, t->velocity));
        t->acceleration = (t->speed - old_speed) / dt;
        t->last_pose_us = s->time_us;
        memcpy(t->last_point, world, sizeof world);
    } else if (!t->last_pose_us || dt > 0.045f) {
        if (!continuing || dt > 0.045f) {
            memset(t->velocity, 0, sizeof t->velocity);
            t->speed = t->acceleration = 0.0f;
        }
        t->last_pose_us = s->time_us;
        memcpy(t->last_point, world, sizeof world);
    }

    bool first_window = s->collision_window && !t->window_seen;
    t->window_seen |= s->collision_window;
    if (s->charge >= 0.0f)
        t->charge = limit(s->charge, 0.0f, 1.0f);
    else if (prepare && s->charge_windup && s->kind == DS5_WEAPON_TWO_HAND) {
        /* The observed heavy windup enters its active window at frame 38.
           Use its animation marker and live frame as a visual progress estimate. */
        const float heavy_active_frame = 38.0f;
        if (t->charge_start_frame < 0.0f)
            t->charge_start_frame = s->frame;
        t->charge = limit((s->frame - t->charge_start_frame) /
                              fmaxf(1.0f, heavy_active_frame - t->charge_start_frame),
                          0.0f, 1.0f);
    }
    if (aerial_strike(s->verb) || s->verb == 136) {
        t->impact_reach = fmaxf(t->impact_reach, hypotf(t->position[0], t->position[2]));
        t->peak_down_speed = fmaxf(t->peak_down_speed, -t->velocity[1]);
    }
    bool closing_window = continuing && prev.graph == s->graph && prev.verb == 136 &&
                          prev.collision_window && !s->collision_window;
    update_cue(t, s, continuing, closing_window, world[1]);
    bool ready = s->kind == DS5_WEAPON_TWO_HAND && !t->ready_seen &&
                 (s->charge_ready || (first_window && t->charge > 0.9f));
    t->ready_seen |= ready;

    float speed = t->speed;
    float accel = limit(t->acceleration / 650.0f, 0.0f, 1.0f);
    float movement = limit((speed - 1.0f) / (s->kind == DS5_WEAPON_SPEAR ? 13.0f : 22.0f),
                           0.0f, 1.0f);
    float level = 0.0f;
    if (s->collision_window) {
        t->phase = first_window || (movement < 0.5f && accel > 0.25f)
                       ? DS5_ATTACK_ACCELERATE : DS5_ATTACK_ACTIVE;
        level = powf(movement, 0.78f) * (0.64f + 0.24f * accel + 0.24f * t->charge) +
                (ready ? 0.14f : 0.0f);
    } else if (t->window_seen) {
        t->phase = DS5_ATTACK_RECOVER;
        /* A residual of the previous sounding motion, smoothed at PCM rate. */
        level = 0.0f;
    } else if (prepare && t->charge > 0.01f) {
        t->phase = DS5_ATTACK_CHARGE;
        level = 0.035f + 0.23f * t->charge * t->charge + (ready ? 0.16f : 0.0f);
    } else {
        t->phase = DS5_ATTACK_PREPARE;
        level = (s->pre_attack ? 0.082f : 0.043f) * movement;
    }

    float denom = fmaxf(4.0f, speed);
    float horizontal = t->velocity[0] / denom;
    float vertical = t->velocity[1] / denom;
    float depth = t->velocity[2] / denom;
    float thrust = s->kind == DS5_WEAPON_SPEAR ? fmaxf(0.0f, depth) : 0.0f;
    float pan = limit((0.67f * t->position[0] + 0.48f * horizontal) *
                          (1.0f - 0.84f * thrust), -0.86f, 0.86f);
    if (t->phase == DS5_ATTACK_CHARGE)
        pan *= 0.48f;
    t->signal.kind = s->kind;
    t->signal.combo = t->combo;
    t->signal.phase = t->phase;
    t->signal.charge = t->charge;
    t->signal.charged_release = s->verb == 136 ||
                                (s->verb == 67 && s->collision_window && t->charge > 0.0f);
    t->signal.level[0] = level * sqrtf(0.5f * (1.0f - pan));
    t->signal.level[1] = level * sqrtf(0.5f * (1.0f + pan));
    t->signal.frequency = limit((s->kind == DS5_WEAPON_TWO_HAND ? 68.0f : 90.0f) +
                                 45.0f * movement + 25.0f * vertical +
                                 16.0f * depth + 25.0f * thrust, 52.0f, 178.0f);
    t->signal.harmonic = limit(0.10f + 0.30f * fmaxf(0.0f, -vertical) +
                                0.20f * thrust + 0.12f * accel, 0.0f, 0.58f);
    t->signal.phase_offset = (0.32f * vertical - 0.22f * depth) * (1.0f - thrust);
}
