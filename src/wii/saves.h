/* Memory cards, time trials and the settings file, in apps/wiipout3/ on the drive that has the game data. */
#ifndef SHIP_WII_SAVES_H
#define SHIP_WII_SAVES_H

#include "host.h"

/* Gives G its cards and trial folder through the environment and reads the settings.
 * Call it before G starts; without it G has no card. */
void saves_open(const char *drive);
/* For HostPlatform.options. */
HostOptions *saves_options(void);
/* An option changed: the file is written once the changes stop. */
void saves_options_changed(void);
/* Call once per field. */
void saves_tick(void);
/* Writes a change that still waits, and waits for every save to reach the SD card. Call it before the console goes off or the app ends. */
void saves_flush(void);

#endif
