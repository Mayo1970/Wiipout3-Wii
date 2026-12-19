#ifndef SHIP_SAVE_ORDER_H
#define SHIP_SAVE_ORDER_H

#include <stddef.h>
#include <stdint.h>
#include "player_profile.h"
#include "recording.h"
#include "time_trial.h"

/* Save files hold PlayStation little-endian structures. Each function converts one in place,
 * in either direction, and does nothing on a little-endian host. */
static inline void ship_save_order(void *data, size_t width, size_t count)
{
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    uint8_t *bytes = data;
    for (; count; --count, bytes += width)
        for (size_t i = 0; i < width / 2; ++i) {
            const uint8_t byte = bytes[i];
            bytes[i] = bytes[width - 1 - i];
            bytes[width - 1 - i] = byte;
        }
#else
    (void)data; (void)width; (void)count;
#endif
}

/* The part of the profile that a save carries: best[0] and best[1], not the rest. */
static inline void ship_save_order_profile(void *profile)
{
    uint8_t *bytes = profile;
    const size_t records = sizeof ((PlayerProfile *)0)->records / sizeof(RecordEntry);
    for (size_t i = 0; i < records; ++i)
        ship_save_order(bytes + i * sizeof(RecordEntry) + offsetof(RecordEntry, time), 4, 1);
    for (size_t i = 0; i < 8; ++i)
        ship_save_order(bytes + offsetof(PlayerProfile, best) + i * sizeof(BestRound) + offsetof(BestRound, time), 4, 1);
}

/* The header of a recording, without its stream pointer. */
static inline void ship_save_order_recording(void *recording)
{
    uint8_t *bytes = recording;
    ship_save_order(bytes, 4, 4);
    ship_save_order(bytes + offsetof(Recording, mode), 2, 3);
    ship_save_order(bytes + offsetof(Recording, clock), 4, 1);
    ship_save_order(bytes + offsetof(Recording, offsets), 4, 32);
}

static inline void ship_save_order_pose(ShipTrialPose *pose)
{
    ship_save_order(pose, 4, 5);
    ship_save_order(pose->angle, 2, 4);
}

#endif
