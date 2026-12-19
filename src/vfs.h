#ifndef HH_VFS_H
#define HH_VFS_H

/* Installationsverzeichnis, Schritt 2: der Port liest aus install/
 * (docs/features.md, todo (1665)).
 *
 * Aktiv, wenn <install>/install.txt existiert (<install> = $HH_INSTALL_DIR,
 * sonst "install", sonst "../install"), HH_INSTALL nicht "0" ist und
 * headhunter.cfg weder ahf_roots noch asset_roots setzt.  Dann gilt:
 *
 *   Archive      paths_ahf_root() = <install>/archives/cd1/, .../cd2/; ein
 *                Archiv X.AHF ist dort X.lst und wird von vfs_archive_open()
 *                aus data/ zusammengesetzt -- gleiche Eintraege, gleiche
 *                Reihenfolge, gleiche Bytes.
 *   assets/      paths_asset_root() = "@install", ein VIRTUELLER Baum
 *                <ARCHIV>/<pfad ohne HEADHUNTER\>, genau das, was
 *                tools/unpack_ahf.py frueher nach assets/ schrieb.  Nur die
 *                hh_*-Funktionen unten kennen ihn.
 *   Disc-Ordner  paths_disc_dir() = <install>/data/ (STREAMS/, MOVIES/ ...).
 *   Mods         <install>/mods/<name>/<pfad> verdeckt data/<pfad>; Pfade
 *                ohne Ruecksicht auf Gross/Klein, Mods alphabetisch, der
 *                erste gewinnt.
 *
 * Ohne Installation laufen alle hh_*-Funktionen unveraendert auf die
 * Systemfunktionen durch. */

#include <stdio.h>
#include <stddef.h>
#include <dirent.h>
#include <sys/stat.h>
#include "ahf_archive.h"

/* Nur Programme, die vfs_want() vor dem ersten Pfadzugriff rufen, nutzen
 * die Installation: headhunter (main.c), asset_debug (seit (1670), Listen
 * ueber hh_opendir, Laden ueber install/assets_view) und scene_preview bei
 * einem blossen Archivnamen.  Alle anderen bleiben beim alten Weg. */
void        vfs_want(void);
/* Werte aus headhunter.cfg (paths.c reicht sie durch, damit vfs.o ohne
 * config.o linkt); vor vfs_init().  NULL/"" = Vorgabe. */
void        vfs_configure(const char *install_dir, const char *mods);
/* Mod-Bericht: i-ter Mod in Vorrangreihenfolge, auch abgeschaltete. */
int         vfs_mod_info(int i, const char **name, int *active, int *files);
void        vfs_init(void);               /* aus paths_init(), vor den Wurzeln */
int         vfs_active(void);
const char *vfs_install_dir(void);        /* NULL, wenn nicht aktiv */
const char *vfs_view_root(void);          /* "@install" (ein Pfadbestandteil!) */
int         vfs_mod_count(void);

/* X.lst -> Archiv; NULL bei Fehler.  ahf_close() gibt es frei. */
ahf_archive_t *vfs_archive_open(const char *lst_path);

/* Echter Dateipfad fuer einen Pfad, den hh_fopen() oeffnen wuerde (fuer
 * Werkzeuge ausserhalb, z. B. ffmpeg).  0 = nicht gefunden. */
int vfs_real_path(const char *path, char *out, size_t cap);

/* Ersatz fuer popen("find <root> -iname '*<ext>'"): alle Dateien unter root
 * mit der Endung (ohne Gross/Klein), eine je Zeile, in einer temporaeren
 * Datei; mit fclose() schliessen.  Kennt auch den virtuellen Baum. */
FILE *vfs_find_stream(const char *root, const char *ext);

typedef struct HhDir HhDir;
FILE          *hh_fopen(const char *path, const char *mode);
HhDir         *hh_opendir(const char *path);
struct dirent *hh_readdir(HhDir *d);
int            hh_closedir(HhDir *d);
int            hh_stat(const char *path, struct stat *st);

#endif
