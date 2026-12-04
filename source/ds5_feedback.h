#pragma once
#include "ds5_types.h"

#define DS5_FEEDBACK_MAX_AGE_US 80000ull

typedef struct {
    float stamp;
    int down;
} DS5FootState;

typedef struct {
    uint64_t owner;
    uint64_t records[2];
    DS5FootState feet[2];
} DS5FootTracker;

typedef enum {
    DS5_GAIT_SLOW,
    DS5_GAIT_WALK,
    DS5_GAIT_RUN,
    DS5_GAIT_SPRINT
} DS5Gait;

DS5Gait ds5_feedback_gait(float speed);
DS5Ground ds5_feedback_ground(uint32_t material, uint32_t submaterial);
unsigned ds5_feedback_contacts(DS5FootTracker *tracker, uint64_t owner,
                               const uint64_t records[2], const DS5FootState feet[2],
                               int ground_motion);
int ds5_feedback_fresh(const DS5FeedbackEvent *event, uint64_t now_us,
                       uint64_t connected_since_us);

typedef struct {
    uint64_t session;
    uint64_t page;
    uint64_t focus;
    uint64_t dialog;
    unsigned choice; /* recent input edge, consumed only by a real dialog transition */
    int map_valid;
    float map_position[2];
    uint32_t equipped[3];
    unsigned equipment_valid;
} DS5MenuState;

typedef struct {
    DS5MenuState previous;
    int seeded;
    float map_origin[2];
} DS5MenuTracker;

/* Returns one semantic cue for a coherent snapshot. Dialog/page changes own
   their focus changes. A missing focus during transitions is not a move. */
int ds5_feedback_menu(DS5MenuTracker *tracker, const DS5MenuState *state,
                      DS5FeedbackEvent *event);
int ds5_feedback_menu_repeat(unsigned cue);
