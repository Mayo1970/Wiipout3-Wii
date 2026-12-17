/* wiipout3-replay ASSETS DEMO: replays one recording on a G thread of this
 * process, with the host core the Wii runs. Exit 0 when every check matches. */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>

#include "host.h"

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

int main(int argc, char **argv)
{
    if (argc != 3) {
        fprintf(stderr, "usage: %s ASSETS DEMO.dmo\n", argv[0]);
        return 2;
    }
    char err[256];
    Demo *demo = demo_load(argv[2], err, sizeof err);
    if (!demo) {
        fprintf(stderr, "%s\n", err);
        return 1;
    }
    pthread_t thread;
    HostPlatform platform = {&thread, spawn, join, exit_requested, frame_wait, report, NULL, NULL};
    bool matched = false;
    const char *error = host_run(&platform, argv[1], demo, &matched);
    demo_close(demo);
    if (error) return 1;
    return matched ? 0 : 1;
}
