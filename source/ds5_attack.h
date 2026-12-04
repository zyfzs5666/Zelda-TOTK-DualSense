#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    DS5_WEAPON_UNKNOWN,
    DS5_WEAPON_ONE_HAND,
    DS5_WEAPON_TWO_HAND,
    DS5_WEAPON_SPEAR
} DS5WeaponKind;

typedef enum {
    DS5_ATTACK_IDLE,
    DS5_ATTACK_PREPARE,
    DS5_ATTACK_CHARGE,
    DS5_ATTACK_ACCELERATE,
    DS5_ATTACK_ACTIVE,
    DS5_ATTACK_RECOVER
} DS5AttackPhase;

typedef enum {
    DS5_ATTACK_CUE_NONE,
    DS5_ATTACK_CUE_CHARGE_FIRST,
    DS5_ATTACK_CUE_CHARGE_FULL,
    DS5_ATTACK_CUE_JUMP_IMPACT,
    DS5_ATTACK_CUE_CHARGE_IMPACT
} DS5AttackCue;

typedef struct {
    float origin[3];
    float rotation[3][3];
} DS5AttackPose;

typedef struct {
    uint64_t time_us, actor, weapon, graph;
    int verb;
    DS5WeaponKind kind;
    float frame;
    float charge; /* -1 when the game value is unavailable */
    bool collision_window, pre_attack, charge_ready, charge_windup;
    bool floor_contact, charge_first, charge_full;
    DS5AttackPose player, held;
} DS5AttackSample;

typedef struct {
    float level[2], frequency, harmonic, phase_offset;
    DS5WeaponKind kind;
    DS5AttackPhase phase;
    unsigned combo;
    bool charged_release;
    float charge;
} DS5AttackSignal;

typedef struct {
    DS5AttackSample previous;
    DS5AttackSignal signal;
    uint64_t strike, started_us, last_pose_us;
    unsigned combo;
    DS5AttackPhase phase;
    float position[3], velocity[3], last_point[3], speed, acceleration, charge;
    float charge_start_frame;
    bool window_seen, ready_seen, seen_prepare;
    bool airborne_seen, jump_impact_seen;
    unsigned charge_stage;
    DS5AttackCue cue;
    float cue_strength, impact_size, impact_spread;
    float airborne_height, peak_down_speed, impact_reach;
    float slam_top_y;
    bool slam_contact_seen;
} DS5AttackTracker;

DS5WeaponKind ds5_attack_weapon_kind(const char *name);
bool ds5_attack_pose_valid(const DS5AttackPose *pose);
void ds5_attack_update(DS5AttackTracker *tracker, const DS5AttackSample *sample);
