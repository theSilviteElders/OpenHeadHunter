#ifndef HH_INSTALL_H
#define HH_INSTALL_H

/* Installationsverzeichnis (docs/features.md, "Installationsverzeichnis mit
 * Mod-Unterstuetzung").  Schritt 1: aus entpackten Disc-Ordnern
 * (dump_v2/cd1, dump_v2/cd2) wird
 *
 *   <ziel>/data/HEADHUNTER/...   jeder Archiveintrag EINMAL, Originalpfad,
 *                                GROSSBUCHSTABEN, '/' als Trenner
 *   <ziel>/data/<lose Datei>     lose Disc-Dateien unterhalb von Ordnern
 *   <ziel>/discN/<datei>         Dateien im Disc-Wurzelverzeichnis
 *   <ziel>/archives/cdN/X.lst    je Archiv die Eintraege in Originalreihenfolge
 *   <ziel>/install.txt           Quellen, Zaehler, Pruefsummen
 *
 * Zwei Quellen mit gleichem Pfad und verschiedenem Inhalt sind ein Fehler
 * (gemessen 2026-12-14: kommt in den Archiven beider Discs nicht vor).
 *
 * argv: die Disc-Ordner; ziel NULL = "install".  Rueckgabe 0 = in Ordnung. */
int install_run(int n_src, char **src, const char *ziel);

/* Kommandozeile: erkennt "--install <ordner>... [--install-dir <ziel>]".
 * Rueckgabe -1 = kein Installationsaufruf, sonst der Rueckgabewert fuer
 * main(). */
int install_main(int argc, char **argv);

#endif
