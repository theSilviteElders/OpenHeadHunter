# Zukünftige Features

Wünsche des Nutzers für spätere Ausbaustufen, nicht für den laufenden ROM-Abgleich. Jeder Punkt mit Datum der Aufnahme.

## Spieldaten direkt aus Disc-Abbildern lesen (aufgenommen 2026-12-04)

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

**Schritte:**
1. Installer aus entpackten Disc-Ordnern (`dump_v2/cd1`, `cd2`): `data/`, `discN/`, `archives/`, Prüfsummen, Konfliktprüfung. Aufruf `./headhunter --install <disc-ordner> [<disc-ordner>] [--install-dir <ziel>]`.
2. Port liest aus `install/`: Archivsuche über die Inhaltslisten aus `data/`, `mods/` davor; alte Pfade als Rückfall. Prüfen: Regression + refshots pixelgleich.
3. Abbildleser: GDI, dann CUE/BIN, dann CHD (libchdr optional, Make-Schalter).
4. Mod-Liste in `headhunter.cfg` (Reihenfolge, an/aus).
