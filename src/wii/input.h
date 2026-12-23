/* Wii input for both players: Wii Remotes and GameCube ports, merged into the
 * game's pad word and analog axes. Called from the Wii window's frame loop. */
#ifndef SHIP_WII_INPUT_H
#define SHIP_WII_INPUT_H

#include <stdbool.h>

#include "../../include/wipe/link.h"

/* Starts WPAD and PAD; acceleration reports stay on for the tilt brakes. */
void input_init(void);
/* Reads every device once. Call once per field before the other functions. */
void input_scan(void);
/* HOME on either Wii Remote, Classic Controller HOME included. */
bool input_home_pressed(void);
/* GameCube START on port 0, used only on the error screens. */
bool input_start_pressed(void);
/* Fills the pad word and analog axes of `ask` from the last scan, with the pad settings in `ask->wii`. */
void input_fill(const LinkFrame *last, LinkAsk *ask);

#endif
