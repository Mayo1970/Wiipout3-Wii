/* wiipout3-replay ASSETS DEMO [DIR NAME@FRAME...]: replays one recording on a G thread
 * with the host core the Wii runs; shots go to DIR/NAME.ppm. Exit 0 when every check matches. */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "host.h"
#include "shots.h"

static ShotList shots;
static const char *shot_dir;
static bool shot_failed;

static bool spawn(void *ctx, void *(*entry)(void *), void *arg)
{
    pthread_t *thread = ctx;
    pthread_attr_t attr;
    if (pthread_attr_init(&attr)) return false;
    pthread_attr_setstacksize(&attr, 16u << 20);
    const int error = pthread_create(thread, &attr, entry, arg);
    pthread_attr_destroy(&attr);
    return error == 0;
}

static void join(void *ctx)
{
    pthread_join(*(pthread_t *)ctx, NULL);
}

static bool exit_requested(void *ctx)
{
    (void)ctx;
    return false;
}

static void frame_wait(void *ctx)
{
    (void)ctx;
}

static void report(void *ctx, const char *line)
{
    (void)ctx;
    fputs(line, stdout);
    fflush(stdout);
}

static void present(void *ctx, const LinkFrame *frame, const uint8_t *rgb, const LinkMenu *menu)
{
    (void)ctx;
    (void)menu;
    const Shot *shot = shots_due(&shots, frame->frame, rgb != NULL);
    if (!shot) return;
    char path[1024];
    snprintf(path, sizeof path, "%s/%s.ppm", shot_dir, shot->name);
    FILE *f = fopen(path, "wb");
    if (!f || fprintf(f, "P6\n%u %u\n255\n", frame->width, frame->height) < 0 ||
        fwrite(rgb, 3, (size_t)frame->width * frame->height, f) != (size_t)frame->width * frame->height)
        shot_failed = true;
    if (f && fclose(f)) shot_failed = true;
    printf("WIIPOUT3_SHOT %s frame %u %ux%u\n", shot->name, frame->frame, frame->width, frame->height);
}

int main(int argc, char **argv)
{
    if (argc != 3 && argc < 5) {
        fprintf(stderr, "usage: %s ASSETS DEMO.dmo [DIR NAME@FRAME...]\n", argv[0]);
        return 2;
    }
    if (argc >= 5) {
        char spec[1024] = "";
        for (int i = 4; i < argc; i++) {
            if (strlen(spec) + strlen(argv[i]) + 2 > sizeof spec) return 2;
            strcat(strcat(spec, argv[i]), " ");
        }
        if (!shots_parse(&shots, spec)) {
            fprintf(stderr, "bad shot list: %s\n", spec);
            return 2;
        }
        shot_dir = argv[3];
    }
    char err[256];
    Demo *demo = demo_load(argv[2], err, sizeof err);
    if (!demo) {
        fprintf(stderr, "%s\n", err);
        return 1;
    }
    pthread_t thread;
    HostPlatform platform = {&thread, spawn, join, exit_requested, frame_wait, report, NULL,
                            shot_dir ? present : NULL};
    bool matched = false;
    const char *error = host_run(&platform, argv[1], demo, &matched);
    demo_close(demo);
    if (error) return 1;
    if (shot_dir && (shot_failed || !shots_finished(&shots))) {
        fprintf(stderr, "shots: %s\n", shot_failed ? "cannot write a shot" : "the replay ended before every shot");
        return 1;
    }
    return matched ? 0 : 1;
}
