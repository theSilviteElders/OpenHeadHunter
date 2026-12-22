/* rumble.h -- the vibration pack, after FUN_8c1154c0 / FUN_8c115414. (1164) */
#ifndef RUMBLE_H
#define RUMBLE_H

/* FUN_8c1154c0(power, duration): power -7..7 (sign = the DC's direction,
 * only |power| matters here), duration in quarter seconds (the ROM's expiry
 * is duration*15/2 frames at 30/s). A request replaces the running one only
 * if it is stronger or the running one has expired. */
void rumble_request(int power, int duration);

/* FUN_8c115574: the options page's VIBRATION row (1 = on). */
void rumble_set_enabled(int on);
int  rumble_enabled(void);
int  rumble_present(void);   /* (1802) FUN_8c115584 */
void rumble_stop(void);   /* (1686) */

#endif
