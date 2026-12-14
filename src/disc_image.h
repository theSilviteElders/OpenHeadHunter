#ifndef HH_DISC_IMAGE_H
#define HH_DISC_IMAGE_H

/* GD-ROM-/CD-Abbild lesen (Installationsverzeichnis Schritt 3, todo (1666)).
 *
 *   .gdi        Spurliste "nr lba typ sektorgroesse datei versatz"
 *   .cue        FILE/TRACK/INDEX; "REM HIGH-DENSITY AREA" beginnt bei
 *               LBA 45000 (GD-ROM, Redump-Schreibweise)
 *   .chd        ueber chdman (extractcd -> temporaeres .gdi), wenn installiert
 *
 * Datenspuren mit 2352 Byte/Sektor (Mode 1: Nutzdaten ab +16, Mode 2
 * Form 1: ab +24) oder 2048 Byte.  Das ISO-9660-Dateisystem liegt im
 * High-Density-Bereich (Primaerdeskriptor = Spurbeginn + 16); seine LBAs
 * sind absolut (Headhunter: Wurzel bei 45020).  IP.BIN = die ersten 16
 * Sektoren dieser Spur, kein Eintrag im Dateisystem. */

#include <stddef.h>
#include <stdint.h>

typedef struct DiscImage DiscImage;

typedef struct {
    char     path[512];      /* "STREAMS/E2HQ01.ADP", '/' als Trenner, Disc-Schreibweise */
    uint32_t lba;            /* absolut */
    uint32_t size;
} DiscFile;

/* NULL bei Fehler (Meldung auf stderr). */
DiscImage *disc_open(const char *path);
void       disc_close(DiscImage *d);

/* Alle Dateien des Dateisystems, Verzeichnisse vor ihrem Inhalt, je
 * Verzeichnis in Dateisystem-Reihenfolge. */
int             disc_file_count(const DiscImage *d);
const DiscFile *disc_file(const DiscImage *d, int i);

/* Liest size Bytes ab der absoluten LBA (Nutzdaten).  0 = in Ordnung. */
int disc_read(DiscImage *d, uint32_t lba, uint32_t size, unsigned char *out);

/* Die 16 Sektoren IP.BIN (32 KiB).  0 = in Ordnung. */
int disc_read_ip_bin(DiscImage *d, unsigned char out[32768]);

/* Kurzbeschreibung fuer Meldungen, z. B. "GDI, 3 Spuren, Daten ab LBA 45000" */
const char *disc_describe(const DiscImage *d);

#endif
