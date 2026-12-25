/* LCD display stretch (panel scaling) of the Tecra 8200 through its video BIOS. See stretch.c. */
#ifndef STRETCH_H
#define STRETCH_H

/* 1 = modes smaller than the panel fill it, 0 = centered at their own size, -1 = the call
 * failed (nothing was changed). */
int stretch_get(void);
int stretch_set(int on);

#endif
