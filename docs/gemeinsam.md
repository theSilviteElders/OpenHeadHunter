# Nur gemeinsam machbar

Stand 2026-11-13, nach todo.md (1309). Hier steht, was sich allein nicht klären lässt: Du spielst das Original in
Flycast (oder den Port), ich lese mit. Erledigtes bitte abhaken und mit der todo.md-Nummer des Ergebnisses versehen.

**Messweg Flycast** (erprobt in (1065), (1168), (1277)):
- Flycast läuft, ich lese den Speicher über `/proc/<pid>/mem`, ungepuffert.
- RAM-Basis = Fundstelle der 1ST_READ.BIN-Signatur im 32-MB-Block; DC-Adresse A → Basis + (A − 0x8c000000).
- Werkzeuge: `.claude/work/flycast_walk/dcrec.py`, `.claude/work/jack_bones.py`.
- Vorher den Autosave sichern.

Motorrad-Satz: Basis 0x8c2e156c, also satz+X = 0x8c2e156c + X.

## Motorrad (Lizenztests LICENCE_*, S14_FA)

- [ ] **Federung und Hüpfer** (1307)–(1309). Du fährst eine Lizenzstrecke mit Kuppen, ich lese jedes Bild mit:
  - Einfederung hinten satz+0x68 = **0x8c2e15d4**, vorn satz+0x64 = **0x8c2e15d0**;
  - Luftflaggen vorn satz+0x16c = 0x8c2e16d8 und hinten satz+0x170 = 0x8c2e16dc;
  - Radgeschwindigkeit hinten satz+0x90..0x98 = 0x8c2e15fc..0x8c2e1604.
  - Ziel: die Einfederung beim Aufsetzen nachrechnen (dafür fehlt der Stapelwert S[0xf8]) und zählen, ob das Original an Kuppen abhebt.
  - Danach lassen sich die Hüpfer im Port beseitigen und die Funken hinten bauen, ebenso Schutzblech (Knochen 2) und Schwinge (Knochen 4), die der Einfederung folgen (1314).
- [ ] **Frontaler Wandtreffer** (1298). Du fährst mit über 40 km/h gerade gegen eine Wand.
  - Erwartung nach dem ROM: Das Motorrad steht sofort (Tempo 0) und ein Rüttler kommt.
  - Mitlesen: Tempo 0x8c2e1584.
- [ ] **Richtung des Lenkerschlags** (1301). Du fährst mit über 50 km/h schräg (etwa 45°) gegen eine Wand.
  - Gefragt: In welche Richtung reißt der Lenker? Mitlesen: Riegel satz+0x30 = 0x8c2e159c (+1/−1) und Lenkwinkel satz+0x24 = 0x8c2e1590.
  - Im Port hängt die Richtung an einer ungeprüften Vorzeichenwahl.
- [ ] **Schleifklang nach dem Schrammen** (1300). Du schrammst an einer Wand entlang und fährst dann frei weiter.
  - Gefragt: Läuft `BIKE_SCRAPE_LOOP` weiter? Laut ROM setzt nichts die Lautstärke zurück.
- [ ] **Seiten der Fahrzeughülle** (1297). Die 9-Punkt-Hülle ist leicht unsymmetrisch (−38 gegen +28).
  - Ein Streifkontakt links und einer rechts, dabei die Endlage mitlesen: Objektmatrix *0x8c2e1570 + 8.
- [ ] **Richtungspfeil im Lizenzrennen** (1318). Im Original ein Bild mit dem Pfeil: Liegt er oben über der Bildmitte und wird von unten gesehen (Port) oder anders? Im Port mit `HH_RACE_ARROW_UP=-100` gegenprüfen.
- [ ] **Probefahrt im Port** über die Rampe in S14_FA (`--ahf-index 52`, Rampe bei x 8650 z −32600): Sprung, Landung, Nickwinkel, Hüpfer ansehen. Mit `HH_BIKE_AIR_ROM=0` zum Vergleich.

## Held

- [ ] **Außenecke im Labor mit gezogener Waffe** (1278)/(1279).
  - Stelle: Laborkorridor S05_LAB, Außenecke bei x ≈ −6500, z ≈ 530, Blick nach −x.
  - Gefragt: Bleibt Jack im Original hängen, wenn man mit gezogener Waffe in die Ecke drückt?
- [ ] **Seitwärtstempo** (1134). Du gehst seitwärts mit gehaltenem R, ich lese Phase ctx+0x2c und Lage ctx+0x50 des Heldenkontexts mit.
  - Der Port nimmt 150 E/s (Faktor 1,25 aus POS2), geschätzt.

## Gegner

- [ ] **Gegnerhöhe KI+0x30c** (1285). Ein Gegner läuft über unebenen Boden oder eine Treppe.
  - Mitlesen: Objekt-y gegen KI+0x30c (KI-Objekt = gegner+0x20).
  - Statisch hat das Feld keinen Leser. Gefragt: Folgt die Höhe diesem Feld, und gibt es eine Sturzschwelle?

## Klang

- [ ] **Vorbeizischen gegnerischer Kugeln** (1099)/(1113).
  - Das Original greift wahrscheinlich in die falsche Klanggruppe (Literal 11 statt Belegungsnummer).
  - Live: Eintrag 11 von 0x8c2c1690 gegen G_8c2400b0 lesen, während Kugeln an Jack vorbeifliegen, und hinhören.

## Bild und Licht (zuerst prüfen, ob durch (1187) ff. schon erledigt)

- [ ] **Port dunkler als das Original** (1142).
  - Dieselbe Stelle im Original aufnehmen (Villa-Bar, Jack am Start von S05_LAB), dann Pixel gegen Pixel mit `HH_CAM_AT` im Port.
  - Offen sind dort die Offsetfarbe und LMAP (Lightmaps, im Port übersprungen).
- [ ] **Jacks Licht +30 %** (1186). Spielstand `villa_1156_mansion2.state`; die Intensitäten lesen, die FUN_8c01047c für Jacks Rückenecken ablegt (Ziel r4).

## Spielstand-Flaggen

- [ ] **Tischmarken / LOAT-Dreiecke an der Villa-Bar** (1180)/(1199).
  - Sie fehlen im Original vermutlich, weil der Spielstand weiter ist.
  - Live: die Bits von Bank 0x30 (sowie 48/64) im Flaggenfeld des Spielstands lesen.

## Bombenkoffer S52: Nahkamera und Tasten (1325) -- ERLEDIGT (1328), ohne Original geklärt (Gleitdrehung; Tasten an den Symbolbildern)
- **Was:** Im Original eine Bombe in den Kanälen (S52_BOMB_SEWER_*) öffnen und das Merkspiel spielen. Dabei auf zwei Dinge achten:
  1. Wohin schaut die Kamera, nachdem der Deckel aufgeht (Nahansicht auf das Tastenfeld)? Ein Bild davon genügt.
  2. Welche Pad-Tasten erzeugen welches Symbol? Der Port nimmt den Grundsatz an: A, B, X, Y, R, L, dann Kreuz links/unten/rechts/oben.
- **Warum:** Im Port zeigt die Nahkamera (Fach 19) nur Boden; das Spiel selbst läuft. Starten im Port: `HH_BOMB_FORCE=30 --ahf-index 30`; Ziffern 0–9 oder Pad.

## Gedrehte Requisiten gegen das Original (1327)
- **Was:** Im Original in S48_HQ_2 (Wolfpack HQ F2) den Sicherungskasten-Schalter und die Fenster ansehen und ein Bild machen.
- **Warum:** (1327) dreht alle DYNO-Props mit Knoten anders als vorher, belegt am Bombenkoffer. Ein zweiter Beleg an einem asymmetrischen Prop schließt einen Zufall aus. Port-Vergleich: `HH_DYNO_ROOT_OLD=1` = alt.

## Ramirez in der Bank (Archiv 24) beobachten

Ramirez (Verhaltensklasse 2) erhält im Port in 30 s ohne Eingriff kein Ziel. Laut Profil kennt er nur Holdground, also einen Wechsel zwischen zwei Ruheclips. Im Original wäre zu sehen: Was tut Ramirez, wenn Jack ihn bemerkt oder auf ihn schießt? Bleibt er sitzen, steht er auf, flieht er? Danach entscheidet sich, ob FUN_8c06e2f4 (sein Klassentakt) gebaut werden muss.

## MAP-Reiter des Pausenmenüs (1334)

Bitte im Original ein Bild vom MAP-Reiter machen, am besten in der Mall-Oberetage (F2) und an einer Stelle, die man im Port wiederfindet. Der Port zeigt jetzt den Grundriss der aktuellen Etage mit Jack in der Fenstermitte und Norden oben, Zoom 1. Abzugleichen: Lage der Karte im Fenster, Maßstab, wie Jack markiert ist, und was die Pfeile/IN/OUT bewirken (Etage wechseln? verschieben? zoomen?).
