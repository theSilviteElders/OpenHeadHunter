# Abgleich mit DCRecomp/HeadHunterRecomp (2026-11-30)

Quelle: https://github.com/DCRecomp/HeadHunterRecomp (MIT), Stand Commit 5fc4e22 (2026-11-26). Geklont nach `.claude/work/ref/` (nicht im Repo).

## Was das Projekt ist
- Statische Rekompilierung SH-4 → C++20 für Windows. Das Spiel wird aus den eigenen Discs (.cdi, MK-5104150 V1.006) gebaut.
- Darunter eine nachgebaute DC-Schicht: Vulkan/Software, AICA-ADPCM, Pad, VMU, FFmpeg-Filme.
- Spiellogik: fast vollständig maschinell übersetzt; `native/game/` enthält nur `angulo.h`.
- Für Spielmechanik (KI, Physik, Formate) gibt es dort also nichts abzugleichen, wohl aber für Funktionsgrenzen und SDK-Zuordnung.
- Stand laut README: Beta; geprüft bis zum ersten spielbaren Bereich.

## Version
Unser `1ST_READ.BIN` (cd1 = cd2, 1 545 024 Byte) hat SHA-256 `20bd0d68…`. Das IP.BIN trägt Region **E** (PAL), gleiche Nummer/Version/Datum (V1.006, 2001-11-16). Ihre Konfiguration nimmt nur die JUE-Hashes `aa585325…`/`2d1ead04…` an. Unsere Discs sind also die europäische Pressung.

## Funktionsmengen
`hh-recomp --analyze-only` unter Linux gebaut (g++ -std=c++20, toml++ v3.4.0), Konfiguration mit unserem Hash. Ergebnis auf dem PAL-Abbild: 4699 Funktionen, 0 tote Enden, 0 Waisen (auf JUE: 4698).

| | Anzahl |
|---|---:|
| Ghidra (`ghidra_output/cd1`) | 4361 |
| Recompiler | 4699 |
| beide | 4182 |
| nur Recompiler | 517 (call 84, pointer 85, data_pointer 317, pointer_table 23, config 7, entry 1) |
| davon auch von `tools/find_missing_functions.py` gefunden | 211 |
| **davon neu für uns** | **306** (`funktionen_nur_recomp_neu.tsv`) |
| nur Ghidra | 179 (bei ihnen 144 unerreicht = vermutlich tot, 35 im Körper einer anderen Funktion) (`funktionen_nur_ghidra.tsv`) |

Vorsicht beim Übernehmen:
- Der Recompiler macht jedes `bsr`-Ziel zur Funktion. Lokale Blöcke mitten in einer Funktion, z. B. 0x8c03ae4a mit Zugriff auf den Stapelrahmen des Aufrufers, erscheinen dort als „call“-Funktion.
- Daneben stehen echte Funde wie 0x8c124120 (Prolog `sts.l pr`) und Thunk-Tabellen im SDK (0x8c161420..).
- Die 317 data_pointer-Funde sind über Zeiger in Daten erreicht, oft Rückrufe; sie verdienen einen Ghidra-Lauf (`ForceAsbApiFunctions`, Skill `ghidra-decompile`).

## SDK-Grenze
`config/fronteiras.toml`: 286 Aufrufziele mit Familie (shinobi 53, cri 13, som 9, kamui 9, runtime_c 4, bios 2, unbekannt 196). Namen stehen nur bei `ADXT_StartFname` (0x8C159536).
- 29 Ziele mit bekannter Familie sind bei uns `FUN_…` oder fehlen ganz (`sdk_grenze_vs_ghidra.tsv`), vor allem Shinobi 0x8c15a860..0x8c15fa52, CRI 0x8c158d82..0x8c159170 und Kamui 0x8c159ace/0x8c15a420.
- Kein Widerspruch zu unseren SDK-Namen gefunden.

## Nebenbefund (HH09)
0x8C08ED16 wartet auf `*0x8C14DAE4 == 0`. Der VBlank-Rückruf 0x8C0CDD74 zählt das je Bild herunter: eine „Pause von N Bildern“, gerufen von 0x8C04CA44 (Fehlerausgabe), 0x8C0954B4 und 0x8C09E904.

## Ghidra-Lauf mit den Funden (2026-11-30)
`FORCE_EXTRA=pc_port/docs/recomp_abgleich/force_extra.txt scripts/force_asb_functions.sh`
- Die Liste enthält 444 Adressen: alle 517 Recompiler-Funde ohne 69 „call“-Ziele ohne Prolog (lokale bsr-Blöcke, würden die umgebende Funktion zerschneiden) und ohne 4 Adressen außerhalb des Abbilds.
- Ergebnis: 4764 Funktionen (vorher 4361), 0 verloren, 0 umbenannt, 0 deutlich geschrumpft. ASB-Tabelle weiter 619/619, 841 benannt.
- 6 Adressen lassen sich nicht anlegen, weil sie in Körpern bestehender Funktionen liegen (darunter 0x8c100c7c).
- **Bei jedem künftigen cd1-Neulauf `FORCE_EXTRA` wieder mitgeben.** Die Ergänzung in `scripts/force_asb_functions.sh` steht außerhalb dieses Repos.

## DreamcastRecompiled (2026-12-19, todo (1792))
`github.com/Duw0ng/DreamcastRecompiled`, MIT, geprüft am Stand acdaaac (2026-10-18). Ein allgemeiner SH-4→C++-Recompiler mit Laufzeit, spielbar nur unter Windows. Headhunter steht dort in der Liste als „Untested“, also ohne Erkenntnisse zum Spiel.
- **Genutzt:** der SH-4-Interpreter als unabhängige Gegenprobe für `recomp/` (`make -C recomp dcrdiff-all`). Die fünf Laufzeitdateien bauen unter Linux mit g++ ohne Änderung.
- **Nicht übernommen:** Grafik und Klang sind laut Quellkommentaren teils Flycast (GPLv2) nachgebildet. Daraus keinen Code ins Repo holen.
- **Nicht ausgewertet:** der Analysator für Funktionsgrenzen (wir haben den Abgleich oben) und das AICA-Modell (Hüllkurven dort selbst nur genähert).
