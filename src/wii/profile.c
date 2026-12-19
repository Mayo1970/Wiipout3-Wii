/* The ledger's clock excludes the music worker's CPU time, which is reported per field instead. */
#include "profile.h"

#ifdef WIIPOUT3_PROFILE

#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/machine/processor.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../../include/wipe/link.h"

size_t __real_fread(void *ptr, size_t size, size_t count, FILE *file);

static uint64_t slots[PROFILE_SLOTS], worker_ticks, worker_field_ticks, worker_mark;
static uint64_t ledger_mark;
static uint32_t prims;
static ProfileSlot current = PROFILE_GAME;
static bool worker_running, finish_reported;
static lwp_t worker_thread;

/* Interrupts off: the worker can preempt G between reading the clock and the worker total. */
static uint64_t ledger_now(void)
{
    u32 level;
    _CPU_ISR_Disable(level);
    const uint64_t now = gettime() - worker_ticks;
    _CPU_ISR_Restore(level);
    return now;
}

static void charge(uint64_t now)
{
    if (!ledger_mark) ledger_mark = now;
    slots[current] += now - ledger_mark;
    ledger_mark = now;
}

ProfileSlot profile_enter(ProfileSlot slot)
{
    charge(ledger_now());
    const ProfileSlot previous = current;
    current = slot;
    return previous;
}

void profile_prim(void)
{
    ++prims;
}

void profile_worker_begin(void)
{
    u32 level;
    _CPU_ISR_Disable(level);
    worker_thread = LWP_GetSelf();
    worker_mark = gettime();
    worker_running = true;
    _CPU_ISR_Restore(level);
}

void profile_worker_end(void)
{
    u32 level;
    _CPU_ISR_Disable(level);
    const uint64_t ran = gettime() - worker_mark;
    worker_ticks += ran;
    worker_field_ticks += ran;
    worker_running = false;
    _CPU_ISR_Restore(level);
}

/* Wraps fread so the worker's SD card waits do not count as its decode time. */
size_t __wrap_fread(void *ptr, size_t size, size_t count, FILE *file);
size_t __wrap_fread(void *ptr, size_t size, size_t count, FILE *file)
{
    const bool worker = worker_running && LWP_GetSelf() == worker_thread;
    if (worker) profile_worker_end();
    const size_t n = __real_fread(ptr, size, count, file);
    if (worker) profile_worker_begin();
    return n;
}

/* The worker's CPU time since the last call. */
static uint64_t take_worker_ticks(void)
{
    u32 level;
    _CPU_ISR_Disable(level);
    const uint64_t ticks = worker_field_ticks;
    worker_field_ticks = 0;
    _CPU_ISR_Restore(level);
    return ticks;
}

void profile_field(const LinkFrame *frame)
{
    charge(ledger_now());
    const uint64_t worker = take_worker_ticks();
    /* An eliminated player never counts as a finish, but the results menu comes up. */
    if ((frame->finishes || (frame->game_flags & LINK_GAME_RESULTS_MENU)) && !finish_reported) {
        finish_reported = true;
        SYS_Report("WIIPOUT3_PROFILE finish\n");
    }
    /* The pause menu's picture is not race time; the countdown on the grid is. */
    const bool counts = frame->phase == PHASE_RACE && !frame->loading && !finish_reported && !frame->pause_picture;
    if (counts) {
        char line[512];
        int at = snprintf(line, sizeof line, "WIIPOUT3_PROFILE %u", (unsigned)frame->frame);
        for (unsigned i = 0; i < PROFILE_SLOTS; ++i)
            at += snprintf(line + at, sizeof line - (size_t)at, " %u", (unsigned)ticks_to_microsecs(slots[i]));
        snprintf(line + at, sizeof line - (size_t)at, " %u %u\n",
                 (unsigned)ticks_to_microsecs(worker), (unsigned)prims);
        SYS_Report("%s", line);
    }
    memset(slots, 0, sizeof slots);
    prims = 0;
    /* Restart after the print so the report is not charged to any slot. */
    ledger_mark = ledger_now();
}

#endif
