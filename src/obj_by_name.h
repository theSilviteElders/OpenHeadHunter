/* obj_by_name.h -- "welches Objekt ist das?", beantwortet ueber einen Namen
 * auf der Geometrie. Siehe src/obj_by_name.c. */
#ifndef OBJ_BY_NAME_H
#define OBJ_BY_NAME_H

/* Erstes lebendes Objekt, dessen Modell eine Untermasche dieses Namens
 * traegt. Rueckgabe ist der Objektindex (der Griff, den die Skripte
 * benutzen), oder -1. */
int obj_find_by_submesh_name(const char *name);

/* Sonde: HH_OBJNAME_TEST=<name>, je Bild aufgerufen. */
void obj_by_name_check(void);

#endif
