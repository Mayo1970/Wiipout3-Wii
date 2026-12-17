#include "disc_import.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    if (argc != 3) {
        fprintf(stderr, "usage: wiipout3-data IMAGE OUTDIR\n");
        return 2;
    }

    DiscImport job;
    memset(&job, 0, sizeof job);
    job.lock = SDL_CreateMutex();
    if (!job.lock) {
        fprintf(stderr, "wiipout3-data: SDL_CreateMutex: %s\n", SDL_GetError());
        return 1;
    }

    const bool ok = disc_import(&job, argv[1], argv[2]);
    if (!ok)
        fprintf(stderr, "wiipout3-data: %s\n", job.error);
    SDL_DestroyMutex(job.lock);
    if (!ok)
        return 1;
    printf("wiipout3-data: assets written to %s\n", argv[2]);
    return 0;
}
