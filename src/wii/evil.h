/* The .evil file: the whole assets folder in one file, read through the "evil:" device. */
#ifndef SHIP_WII_EVIL_H
#define SHIP_WII_EVIL_H

/* The assets root once a file is mounted. */
#define EVIL_ROOT "evil:"

typedef enum { EVIL_MISSING, EVIL_DAMAGED, EVIL_MOUNTED } EvilStatus;

/* Mount one file only. Its index stays in memory until the app ends. */
EvilStatus evil_mount(const char *path);

#endif
