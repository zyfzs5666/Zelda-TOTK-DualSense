#include "ds5_feedback.h"
#include <math.h>
#include <string.h>

DS5Gait ds5_feedback_gait(float speed)
{
    if (speed < 1.35f) return DS5_GAIT_SLOW;
    if (speed < 3.0f) return DS5_GAIT_WALK;
    if (speed < 6.2f) return DS5_GAIT_RUN;
    return DS5_GAIT_SPRINT;
}

DS5Ground ds5_feedback_ground(uint32_t material, uint32_t submaterial)
{
    if (material == 7 && submaterial == 0)
        return DS5_GROUND_ROCK;
    if (material == 2 && submaterial == 36)
        return DS5_GROUND_GRASS;
    return DS5_GROUND_UNKNOWN;
}

unsigned ds5_feedback_contacts(DS5FootTracker *t, uint64_t owner,
                               const uint64_t records[2], const DS5FootState feet[2],
                               int ground_motion)
{
    if (!owner || !records[0] || !records[1] ||
        !isfinite(feet[0].stamp) || !isfinite(feet[1].stamp)) {
        *t = (DS5FootTracker){0};
        return 0;
    }
    unsigned mask = 0;
    if (t->owner == owner && !memcmp(t->records, records, sizeof t->records) &&
        ground_motion) {
        for (unsigned side = 0; side < 2; ++side) {
            /* The stamped down transition can arrive after a skipped up
               sample. Equal stamps include the game's transient flag clear. */
            if (feet[side].down && feet[side].stamp > t->feet[side].stamp)
                mask |= 1u << side;
        }
        if (mask == 3 && feet[0].stamp == feet[1].stamp)
            mask = 0; /* synchronized animation reset */
    }
    t->owner = owner;
    memcpy(t->records, records, sizeof t->records);
    memcpy(t->feet, feet, sizeof t->feet);
    return mask;
}

int ds5_feedback_fresh(const DS5FeedbackEvent *e, uint64_t now_us,
                       uint64_t connected_since_us)
{
    if (!e->time_us)
        return 1; /* controller previews and legacy queued events */
    return connected_since_us && e->time_us >= connected_since_us &&
           e->time_us <= now_us && now_us - e->time_us <= DS5_FEEDBACK_MAX_AGE_US;
}

int ds5_feedback_menu_repeat(unsigned cue)
{
    return cue == DS5_MENU_FOCUS || cue == DS5_MENU_MAP_CURSOR;
}

int ds5_feedback_menu(DS5MenuTracker *t, const DS5MenuState *s,
                      DS5FeedbackEvent *event)
{
    DS5MenuState prev = t->previous;
    t->previous = *s;
    if (!prev.map_valid || !s->map_valid || prev.session != s->session)
        memcpy(t->map_origin, s->map_position, sizeof t->map_origin);
    if (!t->seeded) {
        t->seeded = 1;
        return 0;
    }
    for (unsigned index = 0; index < 3; ++index) {
        unsigned bit = 1u << index;
        if (!(s->equipment_valid & bit) && (prev.equipment_valid & bit)) {
            t->previous.equipment_valid |= bit;
            t->previous.equipped[index] = prev.equipped[index];
        }
    }
    DS5MenuCue cue;
    float direction = 0.0f;
    unsigned slot = 0;
    if (s->session || prev.session) {
        for (; slot < 3; ++slot)
            if ((s->equipment_valid & prev.equipment_valid & (1u << slot)) &&
                s->equipped[slot] != prev.equipped[slot])
                break;
    } else {
        slot = 3;
    }
    if (slot < 3)
        cue = s->equipped[slot] ? DS5_MENU_EQUIP : DS5_MENU_UNEQUIP;
    else if (!!s->session != !!prev.session)
        cue = s->session ? DS5_MENU_OPEN : DS5_MENU_CLOSE;
    else if (s->session != prev.session || (s->session && s->page != prev.page))
        cue = DS5_MENU_PAGE;
    else if (s->dialog != prev.dialog) {
        if (!s->choice)
            return 0;
        cue = s->choice == 1 ? DS5_MENU_CONFIRM : DS5_MENU_CANCEL;
    } else if (s->session && s->focus && prev.focus && s->focus != prev.focus)
        cue = DS5_MENU_FOCUS;
    else if (s->map_valid && !s->dialog) {
        float dx = s->map_position[0] - t->map_origin[0];
        float dy = s->map_position[1] - t->map_origin[1];
        if (dx * dx + dy * dy < 64.0f)
            return 0;
        memcpy(t->map_origin, s->map_position, sizeof t->map_origin);
        cue = DS5_MENU_MAP_CURSOR;
        direction = dx / sqrtf(dx * dx + dy * dy);
    } else
        return 0;
    *event = (DS5FeedbackEvent){
        .kind = DS5_FEEDBACK_MENU, .detail = cue, .strength = 1.0f,
        .direction = direction
    };
    if (slot < 3)
        event->direction = slot == 0 ? 0.65f : slot == 2 ? -0.65f : 0.0f;
    return 1;
}
