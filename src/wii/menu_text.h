/* The menu rows that G sends as glyph outlines instead of drawing them into its picture. */
#ifndef SHIP_WII_MENU_TEXT_H
#define SHIP_WII_MENU_TEXT_H

#include <stdbool.h>

#include "../../include/wipe/link.h"

/* False when there is no memory for the glyph texture. */
bool menu_text_init(void);
/* Draws frame's rows over its picture at x, y, w, h in the EFB, with the window's GX state set. */
void menu_text_draw(const LinkFrame *frame, const LinkMenu *menu, float x, float y, float w, float h);

#endif
