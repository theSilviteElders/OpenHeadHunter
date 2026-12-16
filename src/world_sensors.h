/* world_sensors.h -- (1739) two per-level registries the DC walks once a
 * frame: API[588]'s trip wires and API[219]'s push boxes. */
#ifndef WORLD_SENSORS_H
#define WORLD_SENSORS_H
struct GameObject;
void world_sensors_reset(void);
int  trip_wire_add(const float from[3], const float to[3]);      /* -> index; -1 = full */
void push_box_add(int object, float len_x, float len_z);
void trip_wires_tick(void);                                      /* FUN_8c0988c0 */
/* FUN_8c03f7ac for one figure; 1 when it was moved */
int  push_boxes_apply(struct GameObject *figure);
int  push_box_count(void);
#endif
