#define _GNU_SOURCE
/* The ledger's clock excludes the music worker's CPU time, which is reported per field instead. */
#include "profile.h"

#ifdef WIIPOUT3_PROFILE

#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/machine/processor.h>
#include <sdcard/wiisd_io.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "../../include/wipe/link.h"
#include "mem_report.h"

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

/* libfat's SD card, wrapped so that each access is timed. */
extern const DISC_INTERFACE __real___io_wiisd;
DISC_INTERFACE __wrap___io_wiisd;
static lwp_t background[2];
static unsigned background_count;
static uint32_t sd_waits;
static uint64_t sd_ticks;

void profile_background_thread(void)
{
    if (background_count < 2) background[background_count++] = LWP_GetSelf();
}

static bool sd_access(sec_t sector, sec_t count, void *in, const void *out)
{
    const uint64_t start = gettime();
#ifdef WIIPOUT3_SD_DELAY_US
    usleep(WIIPOUT3_SD_DELAY_US);
#endif
    const bool ok = in ? __real___io_wiisd.readSectors(sector, count, in) : __real___io_wiisd.writeSectors(sector, count, out);
    const lwp_t self = LWP_GetSelf();
    for (unsigned i = 0; i < background_count; i++)
        if (background[i] == self) return ok;
    sd_waits++;
    sd_ticks += gettime() - start;
    return ok;
}

static bool sd_read(sec_t sector, sec_t count, void *data) { return sd_access(sector, count, data, NULL); }
static bool sd_write(sec_t sector, sec_t count, const void *data) { return sd_access(sector, count, NULL, data); }

void profile_watch_sd(void)
{
    __wrap___io_wiisd = __real___io_wiisd;
    __wrap___io_wiisd.readSectors = sd_read;
    __wrap___io_wiisd.writeSectors = sd_write;
}

static void report_sd(const LinkFrame *frame)
{
    if (!sd_waits) return;
    SYS_Report("WIIPOUT3_PROFILE_SD frame %u phase %u screen %d loading %u: %u waits, %u us\n", (unsigned)frame->frame,
               (unsigned)frame->phase, (int)frame->screen, (unsigned)frame->loading, (unsigned)sd_waits,
               (unsigned)ticks_to_microsecs(sd_ticks));
    sd_waits = 0;
    sd_ticks = 0;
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

/* Logging costs time, so the rows wait here until the race is over. */
enum { MAX_ROWS = 24576, EXTRA = 3 };
static struct { uint32_t frame; uint16_t us[PROFILE_SLOTS + EXTRA]; } profile_rows[MAX_ROWS];
static uint32_t row_count, missed;

void profile_missed(uint32_t vsyncs)
{
    missed += vsyncs;
}

static uint16_t clip(uint64_t n)
{
    return n < UINT16_MAX ? (uint16_t)n : UINT16_MAX;
}

static void print_rows(void)
{
    for (uint32_t i = 0; i < row_count; ++i) {
        char line[256];
        int at = snprintf(line, sizeof line, "WIIPOUT3_PROFILE %u", (unsigned)profile_rows[i].frame);
        for (unsigned j = 0; j < PROFILE_SLOTS + EXTRA; ++j)
            at += snprintf(line + at, sizeof line - (size_t)at, " %u", profile_rows[i].us[j]);
        SYS_Report("%s\n", line);
    }
    mem_report("finish");
    SYS_Report("WIIPOUT3_PROFILE finish\n");
}

void profile_field(const LinkFrame *frame)
{
    charge(ledger_now());
    const uint64_t worker = take_worker_ticks();
    report_sd(frame);
    /* An eliminated player never counts as a finish, but the results menu comes up. */
    if ((frame->finishes || (frame->game_flags & LINK_GAME_RESULTS_MENU)) && !finish_reported) {
        finish_reported = true;
        print_rows();
    }
    /* The pause menu's picture is not race time; the countdown on the grid is. */
    const bool counts = frame->phase == PHASE_RACE && !frame->loading && !finish_reported && !frame->pause_picture;
    if (counts && row_count < MAX_ROWS) {
        uint16_t *us = profile_rows[row_count].us;
        profile_rows[row_count++].frame = frame->frame;
        for (unsigned i = 0; i < PROFILE_SLOTS; ++i) us[i] = clip(ticks_to_microsecs(slots[i]));
        us[PROFILE_SLOTS] = clip(ticks_to_microsecs(worker));
        us[PROFILE_SLOTS + 1] = clip(missed);
        us[PROFILE_SLOTS + 2] = clip(prims);
    }
    memset(slots, 0, sizeof slots);
    prims = 0;
    missed = 0;
    ledger_mark = ledger_now();
}

#endif
