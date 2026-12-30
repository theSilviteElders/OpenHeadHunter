# Zukünftige Features

Wünsche des Nutzers für spätere Ausbaustufen, nicht für den laufenden ROM-Abgleich. Jeder Punkt mit Datum der Aufnahme.

## Spieldaten direkt aus Disc-Abbildern lesen (aufgenommen 2026-12-04)

**ABGELÖST (2026-12-14)** durch das Installationsverzeichnis unten: Statt zur Laufzeit liest `./headhunter --install` die Abbilder (GDI, CUE/BIN, CHD) einmalig, (1664)–(1667). Der Abschnitt bleibt als Hintergrund stehen.

**Heute:** Der Port liest nur entpackte Dateien. Die Suchpfade stehen in `src/paths.c` (`dump_v2/cd1/AHFDATA/`, `dump/…`, `assets/`), dazu kommt die Pfadauflösung der Konfig-Suite.

**Wunsch:** Die Spieldaten direkt aus dem Abbild der GD-ROM lesen, ohne vorheriges Entpacken:

| Format | Inhalt | Anmerkung |
|---|---|---|
| **BIN + CUE** | Rohspuren (2352 Byte/Sektor) mit CUE-Spurliste | Sektor-Kopf/EDC abziehen (Mode 1/2) |
| **BIN/RAW + GDI** | GD-ROM-Spurliste (Dreamcast-Standard) | Datenbereich ab LBA 45000 (High-Density-Spur 3) |
| **CHD** | komprimiertes MAME-Abbild | über [libchdr](https://github.com/rtissera/libchdr) (BSD-3-Clause), Hunks → Sektoren |

**Bausteine im Arbeitsbereich:**
- `rusty-gdi-tools/` (Rust) und `gditools3/` (Python) parsen bereits GDI-Spuren und ISO 9660 (`gdi`, `cdimage`, `iso9660`). Sie sind die Vorlage für einen kleinen C-Leser.
- Die Dateinamen-Normalisierung (Groß/Klein, `AHFDATA_`-Präfix) aus `ahf_manager.c` sollte gleich bleiben.

**Grobe Schritte:**
1. Eine Schicht „virtuelles Dateisystem“: `open/read/seek` auf Pfade im Abbild. Die Dateizugriffe in `ahf_fileio.c` und `paths.c` laufen dann über diese Schicht.
2. Sektorleser je Format: CUE, GDI, CHD.
3. ISO-9660-Verzeichnisleser über die Datenspur (GD-ROM: Primärdeskriptor in der HD-Spur).
4. Wahl des Abbilds über `headhunter.cfg` (z. B. `disc1_image=…`) bzw. die Konfig-Suite; entpackte Verzeichnisse bleiben als Rückfall.
5. libchdr als optionale Abhängigkeit (Make-Schalter), damit der Bau ohne sie weiter geht.

**Prüfen:** Alle 70 Archive von cd1 starten aus dem Abbild genauso wie aus `dump_v2` (Durchspielliste, `tools/reg.sh`). Die Dateien müssen byte-gleich sein.

## Installationsverzeichnis mit Mod-Unterstützung (beschlossen 2026-12-14, ersetzt das direkte Lesen oben)

**Entscheidung des Nutzers:** Die Spieldaten werden einmal in ein lokales Installationsverzeichnis gebracht, damit auch Mods funktionieren. Die Disc-Abbilder liest nur noch der Installer, nicht das Spiel. Quellen: GDI (+BIN/RAW), CUE/BIN, CHD. Ort: neben dem Programm (`install/`). Umfang: Disc 1 und 2.

**Messung, die die Form bestimmt hat** (beide Discs, 113 Archive):
- 48 067 Archiveinträge, aber nur 10 931 verschiedene Pfade.
- Kein Pfad kommt mit unterschiedlichem Inhalt vor, kein Dateiname in zwei Ordnern.
- 478 MB in Archiven, ohne Doppelungen 191 MB.
- Die Originalpfade sind schon nach Art geordnet (`HEADHUNTER\TEXTURE\HQ\…`, `HEADHUNTER\OBJECT\ENEMIES\…`, `HEADHUNTER\LOCALE\GERMAN\…`).

**Form:** entpackt, aber in der **Originalstruktur** und ohne Doppelungen. Kein Umsortieren nach `/models`, `/textures`: Skripte und Levels nennen ihre Dateien mit Originalpfaden, und eine Übersetzungstabelle wäre eine neue Fehlerquelle.

```
install/
  data/HEADHUNTER/…      alle Archivinhalte einmal + lose Disc-Dateien (Pfade in GROSSBUCHSTABEN, '/')
  data/STREAMS/…         lose Disc-Dateien (Sprache/Musik), MOVIES/ (Videos) usw.
  disc1/, disc2/         Dateien im Wurzelverzeichnis der Disc (1ST_READ.BIN, IP.BIN, …), je Disc verschieden
  archives/cd1/X.lst     je Archiv die Einträge in Originalreihenfolge (Level-Ladeeinheit bleibt erhalten)
  mods/<name>/…          lose Dateien mit gleichen Pfaden überdecken data/
  install.txt            Quellen, Zählerstände, Prüfsummen
```

**Regeln aus Schritt 1** (gebaut 2026-12-14, todo (1664)):
- **Lose Disc-Datei schlägt Archiveintrag.** Einziger Fall: `HEADHUNTER\LOCALE\DATABASE_CAPTIONS.CSV` und `STRING_COLLECTION.CSV` liegen lose auf beiden Discs und in `HEADHUNTER.AHF`, mit verschiedenem Text. Das ROM liest nur die Disc-Fassung (`FUN_8c07b3b8` setzt `_DAT_8c147b6c` = 0, `FUN_8c0a1ff8` geht dann über `gdFs`). Die Archivfassungen liegen unverändert unter `install/shadowed/cdN/HEADHUNTER.AHF/…`.
- **Namen:** ASCII-Buchstaben groß, Trenner `/`, Latin-1-Bytes als UTF-8 (einziger Fall: `TEXTURE/LAB/FOAJé_FAKE_2D.PVR`). Die `.lst` führen den Originalnamen in Originalschreibweise (UTF-8).
- **7 Archiveinträge haben Größe 0:** Sie werden als leere Dateien installiert.
- **Quelle muss das Disc-Layout haben:** `dump_v2/cdN` ja. `dump/cdN/data` nein, dort ist `HEADHUNTER/` plattgedrückt (`LOCALE/` statt `HEADHUNTER/LOCALE/`) und `IP.BIN` fehlt; das ROM verlangt aber `Headhunter\Texture\Icons\…`.
- **Größe:** `data/` 1,5 GB, davon 191 MB Archivinhalte; der Rest sind Videos (`MOVIES/`, 476 MB je Disc) und Sprachströme (`STREAMS/`).
- **Disc 1 und 2:** `1ST_READ.BIN`, `IP.BIN` und `AUDIO64.DRV` liegen trotzdem je Disc getrennt in `discN/`; heute sind beide Fassungen gleich.

**Schritte:**
1. Installer aus entpackten Disc-Ordnern (`dump_v2/cd1`, `cd2`): `data/`, `discN/`, `archives/`, Prüfsummen, Konfliktprüfung. Aufruf `./headhunter --install <disc-ordner> [<disc-ordner>] [--install-dir <ziel>]`. **ERLEDIGT (1664).**
2. Port liest aus `install/`: Archivsuche über die Inhaltslisten aus `data/`, `mods/` davor; alte Pfade als Rückfall. Prüfen: Regression + refshots pixelgleich. **ERLEDIGT (1665):** `src/vfs.c`. Mods liegen schon jetzt als `install/mods/<name>/<pfad>` (Groß/Klein egal, alphabetisch, der erste gewinnt). `HH_INSTALL=0` schaltet auf den alten Weg.
3. Abbildleser: GDI, dann CUE/BIN, dann CHD (libchdr optional, Make-Schalter). **ERLEDIGT (1666):** `src/disc_image.c` liest GDI und CUE/BIN selbst (Sektoren + ISO 9660). CHD geht über `chdman extractcd` (MAME-Werkzeuge) in ein temporäres GDI im Zielordner; libchdr ist nicht nötig, solange chdman da ist. `./headhunter --install "Disc 1.gdi" "Disc 2.gdi"` (oder `.cue`/`.chd`).
4. Mod-Liste in `headhunter.cfg` (Reihenfolge, an/aus). **ERLEDIGT (1667).**

**Bedienung (Stand 1667):**
```
./headhunter --install "all_images/…(Disc 1 of 2)[!].chd" "all_images/…(Disc 2 of 2)[!].chd"   # oder .gdi/.cue/Ordner
./headhunter                       # liest automatisch aus install/, falls vorhanden
./headhunter --print-config        # zeigt Installation und Mods mit Status
```
- Ein Mod ist ein Ordner `install/mods/<name>/` mit Dateien unter den Originalpfaden, z. B. `install/mods/meinmod/HEADHUNTER/TEXTURE/JACK/JACK_BODY_NEW.PVR`. Groß/Klein ist egal.
- `headhunter.cfg`:
  - `mods=a;b` gibt den Vorrang vor (der erste gewinnt).
  - `-name` schaltet einen Mod ab, `-*` alle nicht genannten.
  - Nicht genannte Mods folgen alphabetisch. Leer heißt alle alphabetisch.
  - Auf der Kommandozeile: `--mods "…"`.
- `install_dir=` (bzw. `--install-dir`) legt einen anderen Ort fest. `HH_INSTALL=0` schaltet auf die alten Pfade (`dump_v2/`, `assets/`).

## Launcher und Einstellungsmenü mit recomp-ui (aufgenommen 2026-12-30)

**Wunsch:** `git@github.com:RetroPortingToolKit/recomp-ui.git` später in den Port einbauen.

**Was es ist** (README und `recomp_ui.cmake`, Stand Commit `f2e2632a`, 2026-12-29; noch nicht ausprobiert): gemeinsamer Starter und Einstellungsmenü für portierte Konsolenspiele auf Basis von Dear ImGui, mit einer C-Schnittstelle. MIT-Lizenz, Schriften unter SIL OFL.

**Was dafür spricht:**
- Ein Profil für Dreamcast ist schon da (`src/dreamcast/dreamcast_profile.h`).
- Es läuft mit SDL2 und OpenGL, beides nutzt der Port schon.
- Es ersetzt das Bearbeiten von `headhunter.cfg` von Hand: Auflösung, Tastenbelegung, Gamepad, Mods.

**Mögliche Aufteilung:**
1. Starter vor dem Spiel: Disc-Abbilder wählen und installieren (heute `--install`), Einstellungen, Mod-Liste mit Reihenfolge (`mods=`), Spielstart.
2. Menü im laufenden Spiel für Bild, Ton und Steuerung. Das Pausenmenü des Originals bleibt, wie es ist.

**Vorher zu klären:**
- Der Port baut mit `make` in C11. recomp-ui bringt CMake mit und braucht wegen Dear ImGui einen C++-Compiler. Nötig sind also eigene Makefile-Regeln, am besten abschaltbar, damit der heutige Bau ohne Zusatz weiter geht.
- Der ImGui-Teil zeichnet mit OpenGL 3. Verträgt sich das mit dem GL-Kontext und dem Zustand in `sdk/impl/kamui2.c`?
- Einbindung als Git-Submodul oder feste Kopie mit festgehaltenem Commit.
- `headhunter.cfg` bleibt die einzige Quelle der Einstellungen; der Starter liest und schreibt sie über `config.c`.
- Die Testläufe (offscreen, `--ahf-index`, `HH_*`) müssen den Starter überspringen (`--no-launcher`).
