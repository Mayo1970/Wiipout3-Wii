#define _GNU_SOURCE
#include "file_writer.h"

#include <SDL3/SDL.h>
#include <gccore.h>
#include <string.h>

#include "../../include/wipe/card_image.h"
#include "../../include/wipe/file_replace.h"
#include "profile.h"

enum {
    CARDS = 2,
    PATH_BYTES = 96,
    SETTINGS_BYTES = 2048,
    TRIAL_BYTES = 1 << 20,
    WRITER_STACK = 32 << 10,
    WRITER_PRIORITY = 48, /* below G and the window, so it only gets their idle time */
};

typedef enum { JOB_CARD_1, JOB_CARD_2, JOB_SETTINGS, JOB_TRIAL, JOBS } Job;

static uint8_t card_images[CARDS][MC_SIZE], card_copy[MC_SIZE], trial_file[TRIAL_BYTES];
static char settings_text[SETTINGS_BYTES];
static struct {
    char path[PATH_BYTES];
    void *data;
    size_t size;
    bool pending, failed;
} jobs[JOBS] = {
    [JOB_CARD_1] = {.data = card_images[0]},
    [JOB_CARD_2] = {.data = card_images[1]},
    [JOB_SETTINGS] = {.data = settings_text},
    [JOB_TRIAL] = {.data = trial_file},
};
static Job busy = JOBS;
static SDL_Mutex *lock;
static SDL_Condition *changed;
static bool started;
static lwp_t writer;
static uint8_t writer_stack[WRITER_STACK] __attribute__((aligned(32)));

static bool write_file(const char *path, const void *data, size_t size)
{
    char tmp[PATH_BYTES + 4];
    snprintf(tmp, sizeof tmp, "%s.new", path);
    FILE *f = fopen(tmp, "wb");
    bool ok = f && fwrite(data, 1, size, f) == size;
    if (f && fclose(f)) ok = false;
    if (ok) ok = ship_file_replace(tmp, path);
    if (!ok) remove(tmp);
    SYS_Report("WIIPOUT3: %s %s\n", ok ? "saved" : "cannot save", path);
    return ok;
}

static Job next_job(void)
{
    Job job = 0;
    while (job < JOBS && !jobs[job].pending) job++;
    return job;
}

static void *writer_main(void *arg)
{
    (void)arg;
    profile_background_thread();
    SDL_LockMutex(lock);
    for (;;) {
        const Job job = next_job();
        if (job == JOBS) {
            SDL_WaitCondition(changed, lock);
            continue;
        }
        char path[PATH_BYTES];
        strcpy(path, jobs[job].path);
        const size_t size = jobs[job].size;
        // A new save may change the data during the write. Only a trial waits for its buffer.
        const void *data = job == JOB_TRIAL ? trial_file : memcpy(card_copy, jobs[job].data, size);
        jobs[job].pending = false;
        busy = job;
        SDL_UnlockMutex(lock);
        const bool ok = write_file(path, data, size);
        SDL_LockMutex(lock);
        jobs[job].failed = !ok;
        busy = JOBS;
        SDL_BroadcastCondition(changed);
    }
    return NULL;
}

bool file_writer_start(void)
{
    if (started) return true;
    if (!lock) lock = SDL_CreateMutex();
    if (!changed) changed = SDL_CreateCondition();
    started = lock && changed &&
              LWP_CreateThread(&writer, writer_main, NULL, writer_stack, sizeof writer_stack, WRITER_PRIORITY) == 0;
    return started;
}

/* `data` is NULL when the job's buffer already holds it. */
static bool queue(Job job, const char *path, const void *data, size_t size)
{
    if (strlen(path) >= PATH_BYTES) return false;
    if (started) SDL_LockMutex(lock);
    if (data) memcpy(jobs[job].data, data, size);
    strcpy(jobs[job].path, path);
    jobs[job].size = size;
    bool ok;
    if (started) {
        ok = !jobs[job].failed;
        jobs[job].pending = true;
        SDL_BroadcastCondition(changed);
        SDL_UnlockMutex(lock);
    } else {
        ok = write_file(path, jobs[job].data, size);
    }
    return ok;
}

void file_writer_flush(void)
{
    if (!started) return;
    SDL_LockMutex(lock);
    for (Job job = 0; job < JOBS; job++) jobs[job].pending |= jobs[job].failed;
    SDL_BroadcastCondition(changed);
    while (busy != JOBS || next_job() != JOBS) SDL_WaitCondition(changed, lock);
    SDL_UnlockMutex(lock);
}

void file_writer_card_add(unsigned slot, const char *path, const uint8_t *image)
{
    if (slot >= CARDS || strlen(path) >= PATH_BYTES) return;
    memcpy(card_images[slot], image, MC_SIZE);
    strcpy(jobs[JOB_CARD_1 + slot].path, path);
}

static int card_slot(const char *path)
{
    for (int slot = 0; slot < CARDS; slot++)
        if (!strcmp(jobs[JOB_CARD_1 + slot].path, path)) return slot;
    return -1;
}

/* Only G changes an image after the start, so its own reads need no lock. */
bool file_writer_card_read(const char *path, uint8_t *image)
{
    const int slot = card_slot(path);
    if (slot < 0) return mc_read(path, image);
    memcpy(image, card_images[slot], MC_SIZE);
    return true;
}

bool file_writer_card_save(const char *path, const uint8_t *image)
{
    const int slot = card_slot(path);
    return slot < 0 ? mc_save(path, image) : queue(JOB_CARD_1 + slot, path, image, MC_SIZE);
}

bool file_writer_settings(const char *path, const char *text, size_t size)
{
    return size <= SETTINGS_BYTES && queue(JOB_SETTINGS, path, text, size);
}

void file_writer_trial_wait(void)
{
    if (!started) return;
    SDL_LockMutex(lock);
    while (busy == JOB_TRIAL || jobs[JOB_TRIAL].pending) SDL_WaitCondition(changed, lock);
    SDL_UnlockMutex(lock);
}

FILE *file_writer_trial_open(void)
{
    file_writer_trial_wait();
    // A failed trial must not be retried with the next one's data.
    jobs[JOB_TRIAL].failed = false;
    return fmemopen(trial_file, sizeof trial_file, "wb");
}

bool file_writer_trial_close(FILE *f, const char *path, bool ok)
{
    if (!f) return false;
    if (fflush(f)) ok = false;
    const long size = ftell(f);
    if (fclose(f)) ok = false;
    return ok && size > 0 && queue(JOB_TRIAL, path, NULL, (size_t)size);
}
