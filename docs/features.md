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
