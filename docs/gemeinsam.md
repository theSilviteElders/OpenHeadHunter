# Nur gemeinsam machbar

Stand 2026-11-13, nach todo.md (1309). Hier steht, was sich allein nicht klären lässt: Du spielst das Original in
Flycast (oder den Port), ich lese mit. Erledigtes bitte abhaken und mit der todo.md-Nummer des Ergebnisses versehen.

**Messweg Flycast** (erprobt in (1065), (1168), (1277)):
- Flycast läuft, ich lese den Speicher über `/proc/<pid>/mem`, ungepuffert.
- RAM-Basis = Fundstelle der 1ST_READ.BIN-Signatur im 32-MB-Block; DC-Adresse A → Basis + (A − 0x8c000000).
- Werkzeuge: `.claude/work/flycast_walk/dcrec.py`, `.claude/work/jack_bones.py`.
- Vorher den Autosave sichern.

Motorrad-Satz: Basis 0x8c2e156c, also satz+X = 0x8c2e156c + X.

## ▶ Fahrplan für die nächste Flycast-Sitzung (Stand 2026-12-03, todo (1460), Kamera (1487)–(1501))

**Ablauf:** Geordnet nach dem Weg durchs Spiel; je Station steht, was du tust und was ich mitlese. Einzelheiten stehen in den Abschnitten weiter unten.

**Mitleser:** `.claude/work/flycast_walk/memrec.py`. Er schreibt je Spielbild eine Zeile, wenn sich ein Wert ändert, und löst Zeiger selbst auf (Gegnerfeld, Motorradobjekt).
- `python3 .claude/work/flycast_walk/memrec.py install/disc1/1ST_READ.BIN <s> <datei> <preset …>`
- Voreinstellungen: `wheelie`, `bike`, `punkte`, `tankstelle`, `karte`, `nebel`, `held`, neu seit 2026-12-04 `gegnerfeuer` (Wachen 0–2: Ziel, Munition, Wunsch, Zielgenauigkeit, Wartezähler +0x7c, Profil+0x1c, NG+-Zähler), `jackfeuer` (Feuerwunsch, Gewicht, Nachladen, Pistolensatz 0x8c2e1e3c+0x48) und `kamera` (Auge, Drehung, Platz, Held). Mit `--list` zeigt er die Felder.
- Für die Kurvenhaltung gibt es weiter `bikerec_voll.py` (gleiche Spalten wie `HH_BIKE_REC` im Port).

**Vorher:** Autosave sichern. Ein Spielstand je Station spart Wege; Flycast-Savestates reichen.

| # | Ort | Du tust | Ich lese mit | Klärt |
|---|---|---|---|---|
| 1 | S05_LAB, Laborgang | ~~5 s neben einem Pistolengegner stehen~~ | `held` | **gemessen (1523), gebaut (1525):** Original 0,6–1,1 s je Schuss; Port jetzt 0,67–0,97 s. Bitte im Port gegenfühlen. Offen: NG+-Zähler 0x8c238738 |
| 1 | S05_LAB | Fluchtkorridor ansehen, 2 Bilder | – | Alarmpuls rot/türkis (1357) |
| 1 | S05_LAB | Neben der ersten Wache 10 s stehen, dann mit R hämmern | `gegnerfeuer`, `jackfeuer` | Profilwert +0x1c / NG+ für (1525); Jacks eigene Feuerrate (1415) |
| 1 | S05_LAB | Steuerkreuz drücken, 1 Bild; R mit Ziel, 1 Bild | – | Schnellauswahl (1477), Zielkamera mit Ziel: Jack links im Bild? (1491) |
| 1 | S05_LAB | ~~Seitlich zur Kamera stehen, X drücken; R drücken und loslassen~~ | `held` | **erledigt (1523):** Übergänge 5–6 Bilder, „weich“; wie im Port |
| 1 | S05_LAB | ~~Gegner aufschalten (R), Gegner fällt~~ | – | **erledigt (1523):** Kamera bleibt „in ähnlicher Position“, Jack links vom Gegner wie im Port |
| 1 | S05_LAB, Außenecke x ≈ −6500, z ≈ 530 | ~~Mit gezogener Waffe in die Ecke drücken~~ | `held` | **erledigt (1523):** Original gleitet, kein Hängen, wie der Port |
| 2 | ANGELA_F1 | ~~Adrenalin bei Angela aufheben~~ | – | **erledigt (1523):** Original blendet die Pfeile im Bild nach dem Ausblenden aus, wie der Port |
| 2 | ANGELA_F1, Wohnzimmer (Stelle von `stern_mansion_same_spot.png`) | Jack ruhig stehen lassen, 1 Bild | – | Schattenrichtung auf dem Teppich (1462) |
| 2 | ANGELA_F1, Kamin | ~~Stehen, Kamera drehen, gehen~~ | – | **erledigt (1523):** Kamin im Original aus. Port-Flackern ist ein Fehler; kopflos nicht nachstellbar (1526). Bitte im **Port** zeigen, wann es flackert |
| 3 | S14_AP_OUT, nach dem Aufzug | Gleich nach dem Einblenden stehen bleiben | `bike` (erste Bilder: x, y, z) | Wo steht das Motorrad? (1417) |
| 3 | S14_AP_OUT, gerade ebene Straße | ~~Aus dem Stand Vollgas, nicht lenken~~ (erledigt (1967)–(1969)) | `wheelie` | Wheelie-Dauer, Antrieb bei 30–50 km/h (1376)/(1381) |
| 3 | S14_AP_OUT | ~~Schnelle Links- und Rechtskurven, dann langsames Lenken~~ (gefahren 2026-12-28, (1967)–(1969); Hände am Lenker nicht eigens bestätigt) | `bikerec_voll.py` | Fahrerhaltung, Hände am Lenker (1436) |
| 3 | S14_AP_OUT, Straße runter und wieder hinauf | ~~120–150 km/h bergauf~~ | `bike` | **erledigt (1659):** Original hüpft auch |
| 3 | S14_AP_OUT, freie Fahrt über 150 km/h | ~~Normal fahren~~ | `punkte` | **erledigt (1660):** Zähler schon am Ziel |
| 3 | S14_AP_OUT, Wand | Frontal mit mehr als 40 km/h, schräg mit mehr als 50 km/h, an der Wand entlangschrammen | `bike` | Schleifklang (1300), Hülle (1297); Lenkerschlag-Kurs erledigt (1461) |
| 4 | S22_GS, Levelstart | ~~Nichts drücken, bis die Szene `E2_Gasstation` endet~~ | `tankstelle` | **erledigt 2026-12-28:** Alarm bleibt 0; Gegner 3–8 sind nicht im Spiel (gegner+0 = 0), Port seit (1719) ebenso |
| 4 | S22_GS | ~~Pausenmenü, MAP-Reiter, an zwei Orten~~ | `karte` | **erledigt (1945):** Jack in der Bildschirmmitte |
| 4 | S22_GS | ~~Eine am Boden liegende Dose anschießen~~ | – | **erledigt (1946):** Bodenreibung fehlte im Port |
| 5 | LICENCE C1 | Rennen starten, 1 Bild mit Pfeil | `nebel` (einmal reicht) | Bodenfarbe (1362), Pfeil (1318) |

**Wenn noch Zeit ist:**
- S48_HQ_2: Sicherungskasten, 1 Bild (1327).
- S48_HQ_3: Wann wechseln Türen und Aufzug die Farbe? (1358)
- Bank: Was tut Ramirez bei Beschuss?

## ⚠ ALS NÄCHSTES GEMEINSAM: Motorrad-Fahrerhaltung in Kurven (S14_AP_OUT) — Stand 2026-11-28

**Soll (Nutzer, am Original):** In der Linkskurve neigt sich der Fahrer nach innen (links), in der Rechtskurve nach innen (rechts). Die Hände bleiben dabei am Lenker.

**Verlauf:**
- (1429): Beide Posenachsen L (Turn, Lenker und Hände) und K (Lean, Oberkörper) gespiegelt. Nutzer: schlechter, beim normalen Lenken sind die Hände neben dem Lenker.
- (1430): Nur noch K gespiegelt. Vom Nutzer **noch nicht geprüft**.
- **(1436), 2026-11-30, nach dem Originalvideo des Nutzers:** (1424) und (1429)/(1430) sind widerrufen. Das Motorrad kippte seit (1424) aus der Kurve heraus, und die Spiegelung hatte den Fahrer dazu passend falsch gesetzt. Jetzt neigen sich Motorrad und Jack wie im Original in die Kurve, die Hände bleiben am Lenker (`docs/bike_neigung_1436.png`). **Live-Prüfung steht aus.** Geduckte Haltung bei hohem Tempo: (1445) am Video geprüft, der Port beugt Jack mit dem Tempo vor wie das Original (`docs/bike_haltung_1445.png`); offen nur ein Vergleich bei gleichem Tempo und gleicher Kurve.

**Schalter:** `HH_BIKE_ROLL_1424=1` und `HH_BIKE_POSE_MIRROR=1` = Stand vor (1436).
- **(1437) Motorradkamera nach dem ROM** (Radius 300 bei 30°, Blick Motorrad + 100, Nachlauf über das Tempo): Das Motorrad ist jetzt etwa so groß im Bild wie im Video (`docs/bike_kamera_1437.png`). Beim nächsten Fahren bitte mitprüfen, ob die Kamera in Kurven und beim Bremsen wie im Original nachzieht. `HH_BIKE_CAM_OLD=1` = alt.

**Nächste gemeinsame Schritte:**
1. Port (Index 51) schnelle Links- und Rechtskurven fahren, dazu langsames Lenken: Neigt Jack sich nach innen? Sind die Hände am Lenker?
2. Wenn nicht: Bildserie aus Flycast (`.claude/work/shots/serie/`) gegen den Port bei gleicher Kurve und gleichem Tempo legen. Aufzeichnung mit `HH_BIKE_PITCH_TRACE=2` (Zeilen „Pose L K V Lenk Stick“).

**Werkzeug für den direkten Vergleich (1431), gleiche Spalten in Port und Original** (Tempo, Drehzahl, Gang, Kupplung, Schlupf, Antrieb +0x138, Nick +0x110, Luft vorn/hinten, vy vorn/hinten, Lenkwinkel +0x24, Neigung +0x2c, Rolle +0x118, Vorbeugen +0x6c, Lage):
- Port: `HH_BIKE_REC=.claude/work/play/port_rec.txt ./headhunter … --ahf-index 51`
- Original: `python3 .claude/work/flycast_walk/bikerec_voll.py install/disc1/1ST_READ.BIN 900 .claude/work/flycast_walk/fc_rec.txt` (Flycast läuft, S14_AP_OUT)
- Ablauf: dieselbe Fahrt in beiden (Anfahren mit Vollgas für den Wheelie, dann schnelle Links- und Rechtskurven). Danach Wheelie-Ende (Antrieb +0x138 gegen Tempo) und Fahrerneigung (+0x2c/+0x118 gegen Lenkwinkel) Spalte für Spalte vergleichen.

**Ebenfalls offen am Motorrad:**
- Wheelie-Länge und -Häufigkeit: Port 39 Wheelies mit 0,4–1,4 s, Original 13 mit 0,2–0,6 s. **(1967):** Antrieb bei 50 Hz berichtigt, Beschleunigung und Drehzahl passen; mit der nächsten Portfahrt neu zählen.
- Nickwinkel-Median: Port +0,4°, Original +3,1°. **Behoben in (1968)** (Federwege im Nickwinkel).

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
- [x] **Richtung des Lenkerschlags** (1301), live 2026-11-21 und im Port (1461) übereinstimmend. Du fährst mit über 50 km/h schräg (etwa 45°) gegen eine Wand.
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
  - **Erledigt (1523), 2026-12-04 live:** Das Original gleitet, kein Hängen.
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
  - ~~Offen sind dort die Offsetfarbe und LMAP (Lightmaps, im Port übersprungen).~~ Beides inzwischen geklärt: LMAP sind die Empfänger des Glühens und werden seit (1144) gezeichnet; Offsetfarbe gibt es bei beleuchteten Objekten nicht ((1451), bestätigt (1518)). Der Bildvergleich an derselben Stelle bleibt sinnvoll.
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

## Lichtanimationen (COLA) gegen das Original (1357)/(1358)

- [ ] **Alarmpuls im Laborkorridor** (1357). Im Port pulsiert der Fluchtkorridor in S05_LAB rot/türkis, etwa 3× je Sekunde (`HH_COLA_ANIM=0` = alt, steht türkis). Gefragt: Sieht das Original genauso aus? Ein kurzes Video oder zwei Bilder genügen.
- [x] **Kartenmarker blinken** (1358) — ERLEDIGT (1679), 2026-12-14: Im Original pulsiert nur das Hauptziel (1,2 s, PAL), Jacks Pfeil steht. Port angepasst.
- [ ] **Auslöser 15 in HQ_3** (1358). Türen 17/18, Aufzugsgerät und -knopf in S48_HQ_3 haben Farbbänke, die erst über Auslöser 15 laufen. Gefragt: Wann leuchten/wechseln sie im Original (Aufzug rufen? Tür öffnen?)

## Ergebnisse der Live-Fahrt 2026-11-21 (S14_FA, North District → Wolfpack HQ → Tankstelle)

Aufzeichnung: `.claude/work/flycast_walk/bike_live_20261121_S14.txt` (Satz 0x8c2e156c: +0x18 Tempo, +0x24 Lenkwinkel, +0x30 Riegel, +0x64/+0x68 Federung v/h, +0x90..98, +0x16c/+0x170 Luft v/h, Lage).
- **Abheben: JA.** 18 Luftphasen, viermal beide Räder bis 0,2 s.
  - Kuppe bei 260 s: Tempo 77 → 56 beim Abheben, in der Luft konstant.
  - Die Federung halbiert sich je Bild in der Luft.
  - Aufsetzen: vorn 0,55, dann hinten 0,67; Tempo → 31.
  - Höchste Einfederung 0,824.
- **Frontaler Wandtreffer: bestätigt (1298).**
  - 254/292/329/517/543/554/565 s: Tempo im selben Bild auf 0.
  - Gabel vorn sofort 0,82, Lenker schlägt aus.
- **Lenkerschlag (1301), drei schräge Treffer:**
  - 524,75 s: Riegel −1, Tempo 185 → 57.
  - 525,44 s: +1, 67 → 26.
  - 532,15 s: −1, 157 → 54 → 21.
  - Der Lenkwinkel läuft in Richtung des Riegels auf ±0,25..0,44 und löst nach 3 Bildern; das passt zu 0,8 je Takt im Port.
  - Kurs danach: bei −1 dreht atan2(dz,dx) nach OBEN (−42° → −26°; 159° → 177°), bei +1 nach UNTEN (−47° → −63°).
  - **(1461) Im Port nachgestellt, stimmt:** 7 schräge Treffer im Tunnel S14_AP_OUT. Riegel −1 (6×): Kurs steigt (75 → 99°, 104 → 130°). +1: Kurs fällt (114 → 94°). Tempo danach 21–28.
- Schrammen mit Schleifklang: noch nicht erwischt.

## Ergebnisse Tankstelle 2026-11-21 (S22_GS)

- **MAP** (`<Home-Dir>/Bilder/Flycast/Flycast-2026-11-21 08-42-16.png`): ganzer Grundriss als blaue Fläche, auf die KARTE zentriert, Jack unten; Hauptziel = kleiner oranger Punkt am Eingang. Ebenso North District (08-29-26.png): Straßennetz als Flächen, Jack NICHT in der Mitte, Port ~1,75× zu nah, blaue Ortspunkte + oranger Zielpunkt fehlen im Port, Reiterbeschriftungen fehlen im Port.
- **STAR-Reklame (Werkstatt):** Live gemessen sind vier Bänke mit 2 Zuständen und je 1 Bild Halt, die jedes Spielbild wechseln (PAL 25/s).
  - Eine davon hat eine Farbe für das ganze Objekt, `ffffffff` ↔ `ffcbcbcb`: das leichte, schnelle Flimmern, vom Nutzer bestätigt.
  - Die drei Bänke mit 14 Zuständen (Muster 1/41/1/6/1/35/…, 122 Bilder) gehören zu einem anderen, dort nicht gezeichneten Objekt. Sie stehen, bis es gezeichnet wird: Der Auswerter läuft nur beim Zeichnen.
  - Startstufe beim Laden = 14 (Kopfwort 23).
- **Dosen:** Sie fliegen weg. Live per Matrixsuche im RAM gemessen (`.claude/work/flycast_walk/mat_move_20261121_dosen.txt`):
  - waagrecht etwa 190 E/s, Steighöhe 50–90 E;
  - sie überschlagen sich, prallen von Wand und Boden ab und rollen aus;
  - nach 5–6 s liegen sie still, 100–140 E vom Start entfernt.
  - Der Port gibt 400 E/s plus etwas Auftrieb (projectile.c, eigener Wert): wohl doppelt zu schnell. Nächster Schritt: den Impuls aus dem ROM (FUN_8c0a4168) gegenlesen.

## Heilen und Granaten 2026-11-21 (S22_GS), live

Dateien: `.claude/work/flycast_walk/hero_heal_gren.txt` (Zustand ctx+0x198, HP +0x9c, Rüstung +0xa0, Lage, Granatpool 0x8c24019c) und `bones_heal_gren.txt` (32 Knochenmatrizen je Bild, für den Animationsabgleich).
- **Heilen:** HP 7,13 → 100,00 in EINEM Bild. Der Heldenzustand bleibt 0, es gibt keinen eigenen Heilzustand. Der Port (quick_select.c, `player_hp_heal(max)`) tut dasselbe. ✔
- **Granatwurf:** Heldenzustand 9; drei Würfe, alle auf Pool-Platz 0.
  - Zünder: Takt +0x08 zählt 1 je Spielbild; still ab Takt 50, abgeräumt bei 75. Bei PAL (fps 50) ist das fps bzw. fps + fps/2 = 2 s bzw. 3 s, wie im ROM (FUN_8c07746c). ✔
  - Flug: etwa 32,6 E je Spielbild waagrecht (≈ 815 E/s bei 25/s), kaum Steigung (+2 E). Aufschlag nach ~13 Bildern (~420 E weit), Rückprall auf +21 E.
  - Danach rollt die Granate weiter und ab etwa Takt 25 wieder ein Stück ZURÜCK (Neigung oder Wand), bis sie bei Takt ~50 ruht.
  - Nächster Schritt: Impuls des Helden (0x8c108044/56, normalize(1,1,1)·30) und die Port-Flugbahn gegen diese Zahlen stellen.

- **Langer Wurf** (Datei `hero_gren_lang.txt`, dazwischen Tod und Laden): Es gibt GENAU ZWEI Wurfarten.
  - kurz: Abwurf +13 über Jack, ≈30,5 E/Takt flach;
  - weit: +85, ≈66 E/Takt, leicht steigend.
  - Kein stufenloses Aufladen. Die Abwurfhöhen decken sich mit der Port-Tabelle (THROW_SHORT 19,5 / THROW_LONG 86,7); THROW_LONG gilt, wenn A bei Bild 10 noch gehalten wird.
  - Offen: das Flugtempo im Port gegen 30,5/66 (PAL 25 Takte/s) messen.
- **Aufheben einer Granate** (`hero_pickup.txt`, Bild `Flycast-2026-11-21 09-19-09.png`):
  - Heldenzustand 0 → **6** (Skriptaktion); Jack läuft selbst zum Objekt.
  - Dann etwa 1 s eine **Nahaufnahme** des Gegenstands am Boden (Kamera dicht davor, Umgebung dunkel/unscharf).
  - Unten links eine Tafel mit Namen („RESONATOR GRANATE“) und Symbol.
  - Offen im Port: Gibt es diese Nahkamera und die Tafel? API[259] (FUN_8c0a6e7c, Fokuslage + Modus 0xf) ist nur teilweise gebaut.

## Gegner an der Tankstelle 2026-11-21 (S22_GS, 50 Hz), live

Datei: `.claude/work/flycast_walk/enemy_kampf_20261121.txt`. Feld *0x8c14b0bc, Anzahl *0x8c14b0cc = 9; je Gegner: +0xd Zustand, +0x10 HP, +0x4c8c Alarm, Objektlage, KI+0x30c.
- **Schaden:** HP 40, jeder Pistolentreffer −10, Tod nach 4 Treffern.
- **Zustände:** 11/10 im Wechsel (etwa alle 0,25–0,5 s, mit Waffe in Stellung), 1, nach Treffern kurz 21 bzw. 20.
  - Bei HP 0: Zustand **4** (Sturz), nach 32 Bildern (≈ 1,3 s bei 25/s) Zustand **5** (liegt).
  - Der Alarm springt beim Tod auf 0.
  - Passt zu (1353): 4 = Sturz, 5 = am Boden.
- **Alarm:** 0 → 1 → 2 → 3 innerhalb von etwa 0,5 s nach dem ersten Treffer, für beide Gegner.
- **KI+0x30c (1285):** Beide Gegner standen erhöht (y ≈ 615), KI+0x30c = **527,4** = Bodenhöhe darunter; bei den übrigen 7 Gegnern 0.
  - Nach dem Tod liegen sie bei y = 534,5, sind also vom Podest auf den Boden gefallen.
  - Vermutung: +0x30c = Boden unter dem Gegner, gilt nur im Fall bzw. Sturz. Bitte im Port prüfen.
- **Scorpion + Granaten** (`enemy_scorp_20261121.txt`, `hero_scorp_20261121.txt`):
  - Der Scorpion wirft Gegner **ohne HP-Verlust** um: Gegner 0 bei 10,0 s und Gegner 1 bei 13,9 s, Zustand 4 → nach ~1,3 s 5, HP bleibt 40.
  - Sie **stehen wieder auf**: Zustand 6 → 7 → 1 (Get_Up), steigen aufs Podest zurück (y 535 → 623), Alarm danach 2–3.
  - Liegedauer (Zustand 5 bis 6): Gegner 0 25,6 s, Gegner 1 28,7 s (25 Takte/s). Port: 30·(23..27) Takte bei 30/s = 23–27 s, plus Fallclip. Grob passend; ob die 30 im ROM fest oder fps>>1 ist, bleibt offen.
  - Die vorige Szene („liegt mit 40 HP“) war also ebenfalls eine Betäubung, kein Tod.
  - Granate explodierte bei 44,5 s ohne HP-Wirkung auf Gegner. Gegner 2 starb an 4 Treffern zu je 10 (stehend).
  - Ein Treffer auf einen LIEGENDEN Gegner ist weiter ungetestet: Es wurde keiner registriert.
- **Betäubt + beschossen** (`enemy_betaeubt_20261121.txt`):
  - Gegner 0 liegt 4,9–29,7 s, Gegner 1 8,0–31,9 s (Liegedauer 24,8 bzw. 23,8 s). **HP bleibt die ganze Zeit 40**, obwohl während des Liegens geschossen wurde. Damit ist **(1353) bestätigt**: Liegende Gegner nehmen keinen Schaden.
  - Danach Get_Up (6 → 7 → 1), Alarm sofort 2–3.
  - **Granate** (Wurf bei 33,5 s, Held Zustand 9) traf beide bei 34,40 s gleichzeitig.
    - HP 40 → −11,6 bzw. −30, also 51,6 bzw. 70 Schaden, abhängig vom Abstand; HP darf negativ werden.
    - Beide sofort Zustand 4, 100–250 E weggeschleudert, dann 5.
  - Ein Nachschubgegner erscheint bei 40,2 s erneut in Platz 0 (25389, 623, 13245), wie vorher.
- **Nahkampf = Schleichangriff, Genickgriff von hinten** (`hero_nahkampf1_20261121.txt`, `hero/enemy_nahkampf_20261121.txt`):
  - Held Zustand **5** und Gegner Zustand **22** im selben Bild; beide dauern **3,56 s (89 Takte bei 25/s)**, danach ist Jack in Zustand 0 und läuft normal weiter.
  - Der Gegner liegt dann in Zustand 5 mit unveränderten 40 HP und steht in der beobachteten Zeit (>15 s, wohl dauerhaft) NICHT auf, anders als nach dem Scorpion (~25 s).
  - Während Zustand 5 ist obj+0x180 (Knochenzeiger) ungültig; die Pose läuft vermutlich über ein anderes Objekt.
  - Abgleich mit hero_stealth.c (1009) steht aus.
- **Adrenalin** (`hero_adrenalin_20261121.txt`):
  - Der A-Vorrat ctx+0xa0 springt beim Benutzen von 0 auf **50** (die Voll-Marke ctx+0xa4).
  - Danach sinkt er um **0,032 je Spielbild = 0,8/s** (25 Bilder/s), also nach gut einer Minute leer.
  - Der Port (player_hp.c: +ctx+0xa4, −0,8/(fps/2) je Takt) stimmt damit genau überein. ✔
  - Nebenbei: Der Heldenzustand ctx+0x198 stand in dieser Aufnahme durchgehend auf 5, obwohl Jack frei lief. Nach dem zweiten Genickgriff blieb der Wert offenbar stehen; das deckt sich mit den „20 s Zustand 5“ zuvor. Offen: Ist +0x198 der laufende Zustand oder nur der zuletzt gestartete?
  - Abbau unabhängig von Bewegung und Schießen (0,032 je Bild bei 228 wie bei 1210 E Weg), vom Nutzer so beobachtet. ✔
  - **Menüuhr live bestätigt (1358):** Im Pausenmenü kein Abbau, der Bildzähler läuft aber weiter (1060 → 1265) und springt beim Schließen auf den gesicherten Stand zurück (→ 881). Das ist FUN_8c08a434/FUN_8c08a948, wie im Port gebaut. ✔

## Lizenztest LEILA C1 2026-11-21, live (`bike_live_c1_20261121.txt`)
- ~44 s aktive Fahrt, Höchsttempo 228.
- **Wheelie beim Anfahren** (26 s): Tempo 15 → 80 in 1 s. Das Vorderrad hebt ab (Luft vorn = 1, Federung vorn → 0), hinten auf Anschlag 0,824; nach ~0,5 s setzt vorn wieder auf (0,53).
  - Zählt als „beide Räder in der Luft“ nur bei einem kurzen Hüpfer hinten.
  - Prüfen, ob der Port beim Vollgas aus dem Stand ebenfalls das Vorderrad hebt.
- Ein schräger Wandtreffer bei 24,6 s: Riegel +1, Tempo 153 → 56 → 21. Gleiches Muster wie in S14.
- **Bilder C1** (`Flycast-2026-11-21 09-41-00.png`, `09-41-02.png`) gegen den Port (`docs/port_c1_vergleich_20261121.png`, Index 45, Bild 700):
  - **Pfeil (1318):** Original = großer, gefüllter, halbdurchsichtiger roter Pfeilkörper oben MITTIG (x 50 %, y 5–19 %), Spitze nach unten. Ein waagrechter Pfeil über Augenhöhe, von unten gesehen, der nach vorn zeigt, also wie der Port annimmt. Im Port aber nur ein blasser Umriss, klein, hinter einem Gebäude verdeckt: wohl tiefengeprüft statt als Überlagerung und zu weit weg bzw. zu klein.
  - **Farbe:** Original kräftig blau (VR-Look), Port hell türkis/überstrahlt.
  - **Jack:** im Original nach vorn auf den Tank gebeugt, ohne Brille; im Port aufrecht, mit Nachtsichtbrille. Das Motorrad wirkt im Port teils durchsichtig.
  - **Minikarte oben rechts:** Original zeigt Straßen, Jackmarker und einen roten Checkpoint-Pfeil; Port grauer Keil ohne Straßen.
  - **Start:** Original nach 1 s auf gerader Straße mit 96 km/h vor dem Tor; Port nach 6 s mit 0 km/h auf einem Parkplatz. Startort prüfen.

## Offen für eine nächste Sitzung: MAP-Kamera live mitlesen
FUN_8c08ad90 (Öffnen) setzt: Zoom 0x8c14d79c = 0x8c14d7a0 = 1, Pan 0x8c245f5c/f60 = 0, Mittelpunkt 0x8c245e68[Karte] = Jacks Lage (bei scharfer Bombe genullt). Dann Mittelpunkt *= scale/100, Kamera 2: Ziel = Mittelpunkt, Auge = Mittelpunkt + M(2,67 rad)·v (FUN_8c09a69c/09aee0, FUN_8c033104/0336c4). Der Zeichner FUN_8c08b85c legt den Grundriss bei (−jx·k + pan, jz·k + pan, 1001) ab.
- Warum steht Jack im Original NICHT mittig? Bitte im Original mit offenem MAP-Reiter mitlesen: Kamera 2 (Auge/Ziel), 0x8c245e68.., 0x8c14d7a0, 0x8c245f5c/f60.
- Die Straßen fehlen im Port vermutlich nur, weil sie dort noch nicht aufgedeckt sind (Bank-Flaggen; HH_MAP_REVEAL=1 zum Prüfen).

## Offen: Lizenztest-Farben (todo (1362))
Die Nebelskala ist **statisch geklärt** ((1195), (1456)):
- FOG_DENSITY ist das Register 0xA05F80B8, nicht 0xB4.
- Es steht fest auf 0xf00e = 30720 (`FUN_8c090882`); der Port rechnet damit.
- w ist die Sichttiefe (Nahgrenze w = 1 in `FUN_8c010744`).

Seit (1451) zeigt der Port reine Texturfarbe (0, 169, 247) gegen das Original (0, 112, 189).

Im Original mit laufendem C1 noch lesen:
- die Nebeltabelle 0xA05F8200..0x3FF bzw. die RAM-Kopie 0x8c2371f4, also ob die Werte von API[166] so ankommen;
- FOG_COL_RAM 0xA05F80B0;
- einen Polygonkopf der Straße (Flächenfarbe).

Frage: Ist die Straße mit Sonnenfarbe A getönt, und wie viel Nebel liegt nah der Kamera?

## Offen: Aufheben im Port gegenprüfen (todo (1365)) -- Port-Seite ERLEDIGT (1396)
Kopflos geprüft und nach dem ROM berichtigt: Tafel mit Namen ab dem Kamerabild, Gegenstand danach weg. Bleibt nur der Blick ins Original: Steht die Tafel schon WÄHREND der Nahansicht (Bild `docs/pickup_plate_1396.png`)? Und dauert die Nahansicht ohne Tastendruck etwa 2,6 s (67 Takte bei 50 Hz, berichtigt in (1965)), mit E/A kürzer? **Dauer vom Nutzer bestätigt (2026-12-28).**
Im Port in S22_GS eine Granate aufheben: erscheinen Nahansicht (~1 s) und die Tafel unten links mit Name und Symbol wie im Original (`Flycast-2026-11-21 09-19-09.png`)?

## Ergänzung MAP-Mitte (todo (1368))
Aus den Bildern: Jacks Versatz zur Kartenmitte ändert sich (Nordbezirk +123/+129, Tankstelle +28/+242 Bildpunkte). Live bitte bei offenem MAP-Reiter 0x8c245e68.. (Mittelpunkt je Karte), 0x8c14d7a0 (Zoom), 0x8c245f5c/f60 (Pan) und Jacks Lage mitlesen, an zwei Orten.

## Wheelie-Zuordnung (todo (1370)) -- ERLEDIGT ohne Live-Probe, siehe todo (1375)
Beim nächsten Motorrad-Live-Test bikerec um Satz+0x84..0x98 (beide Radvektoren) erweitern und einen Wheelie aufzeichnen: Welches Rad hat y steigend, welche Luftflagge (+0x16c/+0x170) springt auf 1?

## Dosen: Löserzustand live mitlesen (todo (1373)) -- ERLEDIGT (1946)
Der Port-Löser deckt sich an jeder gelesenen ROM-Stelle. Trotzdem steigt eine am Boden getroffene Port-Dose nur 15 E (Original 88) und fliegt 685 E/s (Original 100–150). Bitte in S22_GS eine **am Boden liegende** Dose mit der Pistole anschießen und dabei mitlesen:
- den Weltsatz: Feld 0x8c14b0bc → Satz i (Schritt 0x4d3c), Körperzeiger +0x24, Kraftlisten +0x80 / +0x120 mit Zählern +0x1c0 / +0x1c4;
- je Takt die beiden Zustandspuffer (+0x1dc + 0xac · Index; v +60, L +72, ω +0x9c);
- den Körper selbst: +0 (w), +4/+24/+44 (Trägheit), +0x34 (e), +0x78 (wach).

Fragen: Welche Stärke kommt in der Kraftliste an? Wie groß ist |ω| nach dem ersten Takt? Wie viele Treffer meldet der erste Takt?
Außerdem: Ist die Dose vor dem Schuss wach? Das Brett, auf dem die Dosen stehen, ist in keiner Kollisionsdatei (siehe (1373)).

## Wheelie-Dauer (todo (1376)/(1377))
Im Original hebt das Vorderrad in C1 bei 23,6 km/h ab und setzt nach ≈ 0,5 s bei 50,8 km/h wieder auf. Im Port bleibt es 2 s oben, bis 114 km/h. Alle gelesenen ROM-Teile stimmen überein.

(1381): Das live gemessene Ende war eine Kuppe (Hinterrad in der Luft, Strecke fällt ab). Bitte darum auf **gerader, ebener** Strecke, ohne zu lenken, mit Vollgas aus dem Stand anfahren und je Takt mitlesen:
- Satz+0x110 (Nick), +0x138 (Antrieb des letzten Takts), +0x84..0x98 (beide Radgeschwindigkeiten), +0x16c/+0x170 (Luftflaggen);
- dazu das Gas (Padachse), falls erreichbar.

Frage: Wie groß ist +0x138 bei 30–50 km/h? Beim Port liegt der Antrieb dort bei 480–520, damit s = 1,18 > 1.

## Wandkamera an einer Außenkante (todo (1394))
S27_HQ_1 (Wolfpack HQ F1): die lange Kistenwand bei z ≈ 0, x −12620..−12220. Bitte im Original mit Y in Deckung gehen (Blick zur Wand nach −z), nach links bis über die Kante bei x ≈ −12620 schieben und ein Bild machen.
Vergleich mit `docs/wallcam_hq1_1394.png`: Im Port steht die Kamera dicht hinter Jack an der Kistenkante. Frage: Wo steht sie im Original (Abstand, Höhe, Seite)?

## Tankstelle: Sehen die Gegner Jack schon in der Eingangsszene? (todo (1399))
Im Port sieht Gegner 3 (Spawn (25117, 624, 14667), Sichtweite 1200 aus der .PPF) Jack am Startanker (25424, 527, 13757) auf 960 Einheiten, gleich beim Übergang in die Szene `E2_Gasstation`. Der Weltalarm geht auf 3, und während der Szene fallen 12 Schüsse. Seit der Zielgenauigkeit (1399) stirbt der untätige Jack noch in der Szene.
- Im Original bitte live beim Levelstart S22_GS mitlesen: Alarm Gegner+0x4c8c aller 9 Gegner, Weltalarm 0x8c235594, Gegner+0xe8/+0xec (Sichtlinie/Kugel) von Gegner 3, Jacks ctx+0x50, und das bis zum Ende der Szene.
- Frage: Bleibt der Alarm im Original während der Szene 0? Wenn ja, was ist anders: Jacks Lage, die Sichtlinie oder ein Tor, das ich nicht gefunden habe?
- (1400) Die Sichtlinie ist im Port nachgerechnet frei. Hauptverdacht: Das ROM fragt Jacks Lage aus ctx+0x50 (0x8c2e1a64), und die ist nach dem Funkspruch vielleicht noch nicht gesetzt. Bitte ctx+0x50..0x58 gleich nach dem Funkspruch (Szenenbeginn) lesen.
- **(1435)/(1438) Stand 2026-11-30:** Gegner 3 sah Jack nur, weil er im Port verkehrt herum stand (behoben). Der ctx+0x50-Verdacht ist widerlegt: Die Szene setzt ctx+0x50 selbst (FUN_8c0ff994). Übrig bleibt Gegner 4. Er patrouilliert in der Szene nach −z und bemerkt Jack an der Szenenlage. Bitte live mitlesen: Lage und Gier von Gegner 4 und sein Alarm +0x4c8c während der Szene `E2_Gasstation`. Läuft er im Original auch los?

## Schnellauswahl (Steuerkreuz) in S05_LAB sieht falsch aus (2026-11-28, Spielsitzung)
Im Port zeigt das Steuerkreuz im Labor nur den Schriftzug „Stimulator Automatic“. Kopflos öffnet das Rad mit 0 Einträgen (`HH_QUICK_TRACE=1`): Die Pistole zählt nach „Neues Spiel“ Bestand 0 (Munition ∞), und die Liste {2, 3, 4, 9, 8, 5, 7, 1, 6, 56, 13} nimmt nur Ids mit Bestand ≠ 0. Später gemeinsam: Was zeigt das Original an derselben Stelle (Symbol/Text, welche Einträge)? **(1476):** Der Bestand stimmt (nur die Pistole, wie im ROM). Dem Port fehlt aber die ganze Grafik des Rads: 7 Modelle `quickselect_*` und das Gegenstandssymbol. **(1477) nachgebaut** nach FUN_8c0ae260 (`docs/quickselect_1477.png`). Bitte beim nächsten Spielen mit dem Original vergleichen: Lage unten links, mittleres Feld mit Glühen, Nachbarfelder, Name darüber.

## Zielkamera (R) zu tief (2026-11-28, Spielsitzung) — **behoben ohne Ziel (1434)**
**(1434):** Der Zweig ohne Aufschaltung rechnet ab der Objektmatrix = Becken (+97,6); der Port nahm die Füße. Das Auge liegt jetzt 98 höher (`docs/zielkamera_1434.png`). Offen bleibt der Zweig MIT Ziel; das Vergleichsbild aus dem Original mit Ziel wäre dafür weiterhin nützlich. **(1481)/(1491) Zweig MIT Ziel gebaut** (`docs/zielkamera_lock_1491.png`): Die Kamera steht 150 hinter Jacks Schulter auf der Linie zum Ziel, über derselben Schulter wie ohne Ziel (Jack links im Bild). Bitte im Original prüfen: Steht Jack mit Ziel auch links im Bild? **(1482)** **(1487)** Kameraknopf X im Stehen: Der Port schwenkt jetzt in einem Bogen um Jack, der weich an- und ausläuft (1495; bei 80° etwa 1/3 s, bei 180° etwa 1/2 s). Bitte im Original ansehen, ob es auch so ein Bogen ist. Und: Wenn das aufgeschaltete Ziel stirbt oder verschwindet, bleibt die Kamera dann noch kurz auf seiner Stelle, oder springt sie sofort hinter Jack? Die ältere Notiz unten ist überholt.
Beim Zielen (R gehalten) steht die Kamera im Port zu tief. Ursache bekannt: Zustand 2 nimmt Platz 4 (Typ 10) mit der allgemeinen Typ-10-Kamera; die eigentliche Zielkamera `FUN_8c035c08` ist nicht nachgebaut (camera_script.c:755). Für den Nachbau bitte ein Vergleichsbild aus dem Original: Jack an fester Stelle (S05_LAB-Gang), R gehalten, kein Ziel, und eins mit Ziel.

## Feuerrate zu hoch, Jack und Gegner (2026-11-28, Spielsitzung)
Der Nutzer: „Man schießt zu schnell, für mich wie für die Gegner.“ S05_LAB-Lauf: Jack 85 Schüsse, Gegner trafen 37-mal, 4 Tode. Port-Seite (ohne Nutzer): Jack schießt je Druck, sobald die Waffe oben ist (player_fire.c, FUN_8c10ee2c-Teil); prüfen, ob der Rückstoß ctx+0x104 senkt und so den nächsten Schuss bremst. Gegner: Takt des Teilziels „Normal Attack“ im ROM lesen. Bitte beim Original schätzen: Schüsse je Sekunde bei Dauerdrücken, und ob Gegner Einzelschüsse oder Salven abgeben.
- **(1415) Jack erledigt:** Ein Schuss fällt erst, wenn der Feuerclip durchgelaufen ist, plus 2 Bilder Sperre. Beim Hämmern sind das 3–4 statt 15 Schuss/s. Im Original bitte gegenprüfen: Kommt Jack beim Hämmern auf etwa 3–4 Schuss/s?
- **Gegner unverändert:** Nach ROM (1096) schießt ein Gegner einmal je Durchlauf seines FIRE_MID-Clips. Bei der Pistole sind das 5 Takte, also bis zu 6 Schuss/s, bei der MP5 Zehnersalven mit 5–15 Takten Pause. Der Zähler ai+0xd0 steigt einmal je KI-Takt, also je Logiktakt; roh belegt in (1472), 0x8c0fda26..2a am Ende von FUN_8c0fb6f0. Bitte im Original zählen: Wie viele Schüsse gibt ein Pistolengegner in S05_LAB in 5 s ab? **(1505) Port zum Vergleich** (S22_GS, untätig): Salven zu 8 Schuss im Abstand von 10–12 Bildern (5–6 Schuss/s), dann ≈ 2,5 s Nachladen; in 5 s etwa 11 Schuss. Im Labor schießt im Port ohne Entdeckung niemand; dort also erst gesehen werden. **(1508):** Seit heute schießt ein Gegner nicht mehr, solange sein letzter Feuerclip läuft (ROM-Sperre). Ein Doppelschuss im Abstand von 4 Bildern beim Zielwechsel entfällt. **(1509)/(1510):** FindHero schießt nicht mehr selbst (im ROM kein Fire). Gegner an Deckungspunkten feuern jetzt im selben Takt wie im offenen Angriff, also deutlich schneller als vorher (alt: alle 40–90 Bilder, neu: alle 10–12). Das geht gegen deinen Eindruck „zu schnell“ und folgt dem ROM. Bitte beim Zählen im Original besonders auf Gegner hinter Deckung achten; Rückweg `HH_AP_FIRE_OLD=1`. **(1512):** In S27_HQ_3 schießt im Port jetzt die Wache, die bei Jacks Ankunft 156 entfernt steht, auf den untätigen Jack (nach ≈ 10 s Nähe); vorher schoss dort niemand. Bitte im Original kurz stehen bleiben und schauen. Rückweg `HH_TARGET_LATCH_OLD=1`. Ebenso MALL_MF: Im Port-Direktstart mähen zwei MP5-Wachen den untätigen Jack in ≈ 8 s nieder. Bitte beim Betreten aus dem Treppenhaus schauen, wo Jack ankommt und wie schnell die Syndikat-Wachen dort reagieren. Der Port setzt ihn auch beim Türübergang auf (3863, 931, 20526), 37 neben eine Wache, 287 über dem Boden darunter.

## ANGELA_F1, Bilder des Nutzers (2026-11-28, Spielsitzung)
1. ~~**Teppich** (Intro-Kamera am runden Tisch): Textur grob gepixelt und verschwommen.~~ **Weitgehend erledigt (1462):** ANGELA_F1 ist die Villa (Index 10). Beim Vergleich an derselben Stelle (`stern_mansion_same_spot.png` ↔ Port) stimmen Raster und Unschärfe des Teppichs, der Port ist am Rand etwas weicher. Offen nur noch: dieselbe Intro-Kamera am runden Tisch im Original.
2. ~~**Untertitel/Ortsname** („After the military, Daddy went into industry“, „Stern Mansion“): durchsichtig, verwaschen, schlecht lesbar.~~ **Erledigt (1463):** Die DC tastet jede Schrift punktweise ab (Flächenwort 0x40), der Port filterte bilinear. Bitte beim nächsten Spielen ansehen, ob die Schrift jetzt lesbar ist.
3. **Tür im Flur**: Jack steht im Türblatt (das Blatt geht durch Kopf und Körper, Schattenstreifen übers Gesicht), die Kamera steckt rechts halb in der Wand. Port-Seite: Türhülle gegen Jack (hero_body.c, (1055)/(1111)) und Kamerakollision.
   - **(1474) kopflos nachgestellt** (`HH_USE_GOTO=200:349:90`, Bild 520, `docs/door05_1474.png`, links alt, rechts neu). Mit der Achse vor (1414) steht Jack neben dem Flügel, und die Kamera steckt rechts in der Wand; das ist wohl dein Bild. Mit (1414) geht Jack ins Zimmer, aber nah vor der Kamera verdeckt eine helle Fläche (wohl der Türflügel) die linke Bildhälfte. Türen stehen nicht in der `_cam`-Schicht. Bitte beim nächsten Spielen an Door_05 hinsehen: Steckt die Kamera noch im Flügel? **(1502) berichtigt:** Die helle Fläche ist die Wandkante der Türöffnung, nicht der Flügel. Türhüllen gehören sehr wohl zur Kamerakollision (Door_05: Flaggen 0x2380). Bitte im Original ansehen, wie nah die Kamera dort an der Kante steht.
4. **Bar/Terrassentür** (`docs/angela_bar_1412.png`) -- **Bodenflächen erledigt (1449):** der Himmel übermalte den durchscheinenden Boden. Ursprünglich: große hellblaue undurchsichtige Flächen auf dem Boden vor dem Fenster (vermutlich Sonnenflecken, die additiv sein müssten), eine halb durchsichtige weiße Scheibe, die schräg vor der Tür in den Raum ragt. Bodenspiegelung (Hocker, Theke) vermutlich richtig.
5. **Kamin** (`docs/angela_kamin_1412.png`, Differenz aus drei Bildern in kurzem Abstand: `docs/angela_kamin_diff_1412.png`): Die Kaminrückwand springt zwischen fast weiß und dunkel (Feuerschein, vermutlich COLA/LMAP mit voller statt sanfter Stärke); **keine Flammen**, nur Scheite. Dazu wechselt ein großer weißlicher Lichtkegel (Fächer) oben rechts stark, dieselbe Art Fläche wie an der Terrassentür. Im Original bitte: Wie sieht der Kamin aus (Flammen? Schein?), und gibt es diesen Lichtkegel?
   - **(1415) Nachstellversuch ohne Nutzer:** Jack per `HH_USE_GOTO=600:353:250` vor dem Kamin, dieselbe Blickrichtung wie im Belegbild. Kopflos (180 Bilder) und im echten Fenster auf der NVIDIA (120 aufeinanderfolgende Bilder): Das Kamininnere bleibt **konstant** bei Helligkeit 18 und flackert nicht. Der Tiefenpuffer hat in beiden Fällen 24 Bit (jetzt im Protokoll: `[kamui2] … Tiefe N Bit`).
   - Den Fächer an der Bar habe ich **nicht sicher zugeordnet**. Im ASW gibt es dort `Spotlight_BAR_04` (Textur `Lamp_spotlight_glow`) und `SH071camera05`. Kopflos ändert er sich schon, wenn die Kamera beim Leerlaufwiegen nur leicht wandert. Das passt zu einer zur Kamera gedrehten Leuchtfläche (Billboard), ist aber nicht geprüft.
   - Flammen- oder Glutobjekte gibt es im ASW nicht (keine PSYS, keine Flammentextur unter ANGELASPLACE).
   - Fürs nächste Mal: **wann** flackert der Kamin? Beim Bewegen der Kamera, beim Gehen, oder auch im Stehen? Am besten die Stelle zeigen, dann nehme ich dort eine Bildfolge auf.
6. ~~**Jack hängt in der Tür E1_ANGELA_Door_05 (Objekt 349)**~~ **erledigt (1414):** Türachse aus dem ersten Unterobjekt. Alt:: Benutzen → `API[248] Tür 2 (Achse 1, Winkel -99999) – bleibt diesseits`, danach **keine Türbewegung** im Protokoll; Jack pendelt zwischen Kartenregion 0 und 2, eine Rolle bringt ihn nur 11 Einheiten weiter. Port-Seite: hero_action_start bei API[248] (Winkel -99999 = ?) und die Türdrehung (FUN_8c055630, (1049)) nachprüfen. Im Original: Öffnet sich diese Tür, und wohin führt sie?

## Spielsitzung 2026-11-28, Teil 2 (ANGELA_F1 → S14_AP_OUT), offen
1. ~~**Motorrad fällt in die Tiefe**~~ **umgangen (1417, Port-Regel)**; Originalposition offen:
   - ANGELA_F1_AS setzt nach dem Aufzug per API[234] den Start (25002, −337, 55041), Gier 62 (Befehl 651–655).
   - In F_HILLS gibt es dort weder GBSP-Boden (`HH_GROUND_SCAN=25002:55041`: 0 Dreiecke) noch einen `_col`-Boden; der nächste liegt 5645 entfernt. Der Port behält die Lage, Jack fällt.
   - Ein Direktstart über die Registry nimmt (25480, 58, 49617) → Boden y 118.
   - Zu klären: Was macht der DC im Motorradmodus (FUN_8c09568c, Modus 6 → Bikematrix) mit diesem Punkt? Liegt die Garage in einer anderen Geometrie?
2. ~~**15 s Schwarzbild** nach dem Aufzug~~ **erledigt (1433):** Die Abblende lag als oberste Schicht über dem Film.
3. ~~**Rote Pfeile** am eingesammelten ITEM_ADRENALINE_ANGIND bleiben stehen~~ **im Port behoben (1519), Begründung berichtigt (1521):** Das Skript schaltet den Blickpunkt direkt nach dem Aufheben per API[269](6) ab. Wie das ROM dabei die Lage-Prüfung verfehlt, ist offen. Bitte im Original prüfen, ob die Pfeile ausgehen.
4. ~~**CutY**: Jack schaut bei der Kartenübergabe nicht zu Angela~~ **erledigt (1432):** Der Held hat in Szenen jetzt Kurs 0, die Pose trägt die Blickrichtung. Gegenprobe an weiteren Szenen mit Jack steht aus.

## Motorrad S14_AP_OUT, Spielsitzung 2026-11-28 (Läufe 16–18)
- **Doppelter Jack:** erledigt (1418).
- **Kamera taucht ab / Sturz durch den Boden:** Lauf 18 ohne Befund (Nutzer: „passiert nicht mehr“).
- **Lenkung unzuverlässig, „zieht nach links“:** **(1661) geschlossen:** Original (1659) und Port (Geradeausfahrt ohne Lenkeingabe, x über 41 000 Einheiten konstant) ziehen beide nicht. Falls es wieder auffällt: Gamepad-Totzone (Port 12 % je Achse, `kamui2.c` gp_axis_norm) prüfen. Aus dem Lageprotokoll von Lauf 18 (alle 2 s):
  - Mit Stick 0 bleibt der Lenkwinkel bei 0 bis −1,3°. Ein Zug im Stick oder im Lenkwinkel ist damit nicht zu sehen.
  - Bei x 21588 → 20111 stand der Stick 4 s auf +1, der Lenkwinkel bei +24°, der Kurs blieb trotzdem 1,40. Danach lief das Motorrad gegen eine Wand. Wahrscheinlich hat es an der Wand entlanggeschliffen; das ist aber nicht belegt.
  - Kopflos bei Fahrt (Stick ±1 ab Bild 500) dreht der Kurs nach beiden Seiten. Die Messung ist wegen Wandkontakt verrauscht.
  - Nächster Schritt: im Original fühlen, wie träge die Lenkung bei Tempo ist. Im Port eine freie, gerade Teststrecke suchen und den Kurs bei ±1 sauber messen; die Schräglage ist im Port nur ein Stand-in.
- **Hände nicht am Lenker:** offen. Die Fahrerposen kommen aus JackOnBike (20 Posen); ob die Hände über Knochen oder eine Lenkerbindung am Griff sitzen, ist ungeprüft.

## Motorrad wippt bei hohem Tempo (S14_AP_OUT, Port-Aufzeichnung Lauf 22) -- ERLEDIGT (1659): Original hüpft auch
- **(1659) Live 2026-12-11** (`.claude/work/flycast_walk/bike_20261211.txt`, 9 min): Das Original hebt bergauf ebenso ab (Luftanteil je 5 s bis 46 %, Nick −0,1..+0,35), bergab ähnlich (15–32 %). Lenkung auf Geraden im Mittel ±0,01, kein Zug nach links. Hände nicht geprüft (kein Bild).
- Aufzeichnung: `HH_BIKE_PITCH_TRACE=2` (je 2 Bilder: Nick, Höhe, Tempo, Federung vorn/hinten, Luft vorn/hinten, Schräglage), Datei `.claude/work/play/run22_wippen.log`.
- **Bergab ruhig:** Federung bleibt voll eingefedert (0,82/0,82), keine Luftphasen, Nick −2…−5°.
- **Bergauf hüpft es:** Ab y −566 aufwärts heben die Räder abwechselnd ab (Luft 1/0, 0/1, 1/1), Nick springt zwischen −3° und +12°. 242 Luftbilder insgesamt.
- Stellen: z. B. (29853, −299, 45630) bei 127 km/h, (24731, 120, 49297) bei 145 km/h, (14592, 393, 61395) bei 193 km/h.
- **Im Original (Flycast) bitte dieselbe Strecke:** vom Start durch die Schranke, die Straße hinunter und wieder hinauf, mit 120–150 km/h. Hüpft das Motorrad bergauf auch, oder liegt es ruhig? Wenn möglich zusätzlich live mitlesen: Satz+0x110 (Nick, (913)) und Satz+0x68 (Hinterradfeder, 0x8c0f7bb0). Der Versatz der Vorderradfeder ist nicht belegt.

## Rote Pfeile bleiben nach dem Aufheben (ANGELA_F1, ITEM_ADRENALINE_ANGIND) -- ERLEDIGT (2036): im Video des Originals ist der Pfeil nach dem Aufheben weg, wie im Port
- Die Pfeile sind die LOAT-Blickpunkte (`loat_marker.c`, ROM FUN_8c082e68). Gezeichnet wird, solange Bank-0x30-Flagge des Punkts gesetzt ist.
- Gelöscht wird sie nur über API[269] (FUN_8c025e34): Das ROM läuft die Gegenstandstabelle (*0x8c150dec..*0x8c150df0) ab und löscht den Punkt nur, wenn KEIN Gegenstandsobjekt (Satz+8 ≠ 0) mehr exakt auf seiner Position steht.
- ANGELA_F1_AS ruft API[269](6) direkt nach API[259] (FUN_8c025448 → FUN_8c0a6e7c, Fokusfolge). Die Fokusfolge versteckt das Objekt am Ende nur (obj+3 = 0, 0x8c0a757c); Satz+8 und Position bleiben. Nach dieser Lesart bliebe der Pfeil **auch im Original** stehen.
- **Im Original bitte prüfen:** Nach dem Aufheben des Adrenalins bei Angela, ist das rote Pfeilsymbol über der Stelle weg? Wenn ja, fehlt im Port noch ein Schritt (z. B. ein Entfernen des Gegenstandsobjekts beim Gutschreiben).

## Punktetafel in der freien Motorradfahrt (todo (1448)) -- ERLEDIGT (1660): Zähler im Original schon am Ziel
- **(1660) Live 2026-12-11:** Anzeige `0x8c149f38` = 250 = Ziel `0x8c149f3c`; über 150 km/h steigen Zuwachs `0x8c149f30` (bis 0,35) und Spitze `0x8c149f2c` wie im Port, die Anzeige bleibt 250. Die Adresse `0x8c20c3b8` unten war falsch (liest −0).
Im Video vom 2026-11-30 erscheint die Punktetafel unten links nie, der Port blendet sie bei über 150 km/h ein. Laut ROM gibt es außerhalb des VR-Teils keine Sperre. Bitte bei der nächsten Motorradfahrt im Original mitlesen: Zählerstand `0x8c20c3b8` (float), Ziel `0x8c149f3c`, Stufe (nummerierte Flagge 12) und Flagge (0xbd,1). Steht der Zähler schon auf dem Ziel, wäre alles erklärt.

- **(1531) Tankstelle, Eröffnungsszene:** Im Port alarmieren sich Gegner 3/4 während der Szene `E2_Gasstation` und erschießen Jack, bevor er steuerbar ist ((1399)/(1400)). Live mit `gegnerfeuer` + Weltalarm 0x8c235594 vom Funkspruch bis zum Ende der Szene aufzeichnen: Bleibt der Alarm im Original 0?

## STAT-Heldenvorschau: Schrittweite der Clipuhr (todo (1643)) -- ERLEDIGT (1657), live bestätigt

- **Du tust:** Im Original zu Fuß das Pausenmenü öffnen, Reiter STAT, 10 s stehen lassen. Dazu je ein Lauf in 60 Hz und, wenn möglich, in 50 Hz.
- **Ich lese mit:** je Spielbild die Phase `0x8c2e1c3c` (float, läuft in [0, 1) und bricht um) und die Gier `0x8c14da94`.
- **Klärt:** um wie viel die Phase je Takt wächst. Ist sie unabhängig vom Clip konstant (Vermutung 50/3600 bei 60 Hz), stellt der Port seine Vorschau-Uhr von Echtzeit auf diesen Schritt um.
- **Dazu (1645):** Ein Bild vom STAT-Reiter **zu Fuß in Wolfpack HQ** (S48_HQ_2/S27_HQ). Der Port zeichnet die Vorschau dort seit (1645) fast schwarz, weil die Figur in der Welt nahe dem Ursprung beleuchtet wird. Zeigt das Original sie hell, ist die Lichtauswahl falsch.

- **(1658) HQ-Bild 2026-12-11** (`Flycast-2026-12-11 18-06-12.png`, Wolfpack HQ F1 = S27_HQ_1): Jack im Original hell, auch im Schatten stehend. Port Index 13 (S27_HQ_1) ebenfalls hell, etwa 20 % dunkler. Die schwarze Vorschau aus (1645) war Index 27 = **S48_HQ_2**, ein anderes Level. **Offen:** S48_HQ_2 im Original (später im Spiel).
- **(1657) Live 2026-12-11 (S22_GS, 50 Hz):** Phase `0x8c2e1c3c` 148 s mitgelesen. Schritt je Takt durchweg 0,016667 = 50/(25·120), 25 Takte/s, 0,417 Durchläufe/s = **2,4 s je Durchlauf**, genau wie (1655). Das HQ-Bild (1645) steht noch aus.
- (1655) **Erledigt aus dem ROM:** Die Uhr läuft mit 2,4 s je Clipdurchlauf, unabhängig von der Cliplänge. Optional zur Bestätigung: Im Original zu Fuß Start drücken, STAT-Reiter, und grob stoppen, wie lange Jacks Standbewegung für einen Durchlauf braucht (erwartet etwa 2,4 s).

## ITEM-Vorschau: Lage gedrehter Gegenstände (todo (1648)) -- ERLEDIGT (1657)
- **(1657) 2026-12-11:** Im Original angesehen; Urteil des Nutzers: „der Item-Reiter sieht sehr gut aus“. Kein Bild, kein pixelgenauer Vergleich.
- Seit (1648) wendet der Port die Knotenmatrizen der Gegenstandsvorschau wie alle anderen Zeichner an (v × M). Das ist aus dem ROM belegt, aber nicht am Bild geprüft.
- **Im Original bitte ein Foto machen:** im Pausenmenü ITEM die Nachtsichtbrille oder den Dietrich auswählen (Auswahl offen, 3D-Vorschau sichtbar). Vergleich: Port mit `HH_PM_GIVE=50 HH_PM_KEYS="2450:;"`.

## Tankstelle (S22_GS): gespiegelte Schrift im Schaufenster (todo (1652) Nachtrag) -- ERLEDIGT (1657): im Original auch da
- **(1657) Live 2026-12-11** (`<Home-Dir>/Bilder/Flycast/Flycast-2026-12-11 17-55-27.png`): Links neben „FOOD“ steht auch im Original spiegelverkehrt „CARWASH“, darunter „Lowest Prices“, in der Tür ein gespiegeltes „OPEN“. Die Keulung des Ports ist also richtig. Im Original ist die Spiegelschrift aber deutlich **blasser** als im Port (Port-Bild aus anderem Abstand, mit Nebel; noch nicht vom selben Standort verglichen).
- **(1944) ERLEDIGT 2026-12-28:** vom selben Standort ist die Schrift gleich blass (`docs/tankstelle_kamera_1944.png`).
- ~~**(1662) Nächste Sitzung:**~~ Im Original an der Tankstelle stehen bleiben und „steht“ sagen. Ich lese Lage und Blickrichtung aus dem Speicher und stelle den Port genauso hin. Das Keulen der Rückseiten ist laut ROM richtig ((1662) Nachtrag 3); der Vergleich klärt, warum die Schrift im Original blasser ist (Glasalpha, Sortierung, Licht?).
- Der Port zeigt im Schaufenster neben „FOOD“ eine spiegelverkehrte Schrift (das ferne Schild von `Outside_Dirtywindow`, durch den Laden gesehen).
- **Im Original bitte ansehen:** an der Tankstelle von der Straße aus auf das Ladenfenster mit „FOOD“ schauen. Ist daneben eine spiegelverkehrte Schrift zu sehen, ist es Absicht. Fehlt sie, keult das Original die ferne Fläche, und der Port hat eine Lücke in der Keulung.

## HQ-Stock E2 (S27_HQ_2): Helligkeit der Objekte (todo (1668) Nachtrag) -- ERLEDIGT (2036): die Sonne des Vorgängerlevels gilt

Das Level hat kein Sonnenlicht. Laut ROM bekommt dort jedes Objekt als Licht 0 die erste Sonne des **zuvor** geladenen Levels, weil die Tabelle beim Wechsel nicht geleert wird. Der Port zeichnet ohne Sonne.
- **Ablauf:** In Flycast über den Aufzug nach E2 fahren, ein Bild von einem Raum mit Möbeln/Figuren machen, Standort notieren. Ich mache dasselbe Bild im Port.
- **Entscheidet:** Wirken die Objekte im Original heller oder anders getönt als im Port? Dann übernehme ich die Sonne des Vorgängerlevels.

## Bank (Ramirez): Tod beim Steuern einer Spinne, dann Continue (todo (1798c)) -- offen

Laut ROM stellt Continue den Modus 29 (Spinne steuern) wieder her, das Bankskript setzt aber im Continue-Ereignis die Spinnen zurück (`API[543]`, Steuerplatz −1). Danach führt im ROM nichts mehr aus Modus 29 heraus. Der Port setzt stattdessen Modus 5 (todo (1787)).
- **Ablauf:** In Flycast in der Bank eine betäubte Spinne benutzen und steuern, Jack von einer anderen Spinne töten lassen (nicht von der eigenen, die setzt vorher Modus 5), Continue wählen.
- **Entscheidet:** Kann man Jack danach wieder bewegen und erscheint das Radar? Wenn ja, fehlt mir eine Stelle im ROM; wenn nein, hat das Original hier eine Sackgasse, und der Port behält seine Abweichung.

## Sewers: Alarmstufe bei langem Alarm (todo (1800) Nachtrag) -- offen

Im Port fällt die Alarmstufe bei einem langen Alarm alle paar Sekunden für 2–3 Bilder von 3 auf 2 und steigt dann wieder. Ein Gegner wechselt dabei kurz von Alerted auf FindHero. Das kann so im ROM stehen, oder es ist ein Fehler der Zielwahl.
- **Ablauf:** In Flycast in den Sewers Alarm auslösen, weglaufen und außer Sicht bleiben, ein bis zwei Minuten warten. Ich lese dabei 0x8c235594 (die Alarmstufe) über den Speicher mit.
- **Entscheidet:** Springt der Wert im Original auch kurz auf 2? Wenn nein, suche ich in der Zielwahl nach dem Fehler.

## Pausenmenü, Database-Seite: Bildvergleich (todo (1811)/(1812)) -- ERLEDIGT, Lage und Schrift bestätigt

**Stand 2026-12-30 (Spielvideo, 3415 s und 3836 s):** Kachel, Schrift, Zeilenlage und Textfeld decken sich mit dem Original, ebenso die ITEM-Seite. Nur die Kachel ist im Original heller: etwa (0, 72, 152) statt (0, 56, 96), der Punkt (175, 231, 255) statt (160, 182, 196). Das Video verschiebt Farben leicht, aber nicht so stark. **Nachtrag:** Doch: Blau zu Grün liegt im Video auch in anderen Szenen 1,2-mal höher als im Port, und der aus dem ROM bekannte Farbwert (180, 34, 10) der Lebensbalken erscheint dort als (210, 41, 0). Die Kachel ist im Port also richtig.

Die Seite ist nach dem ROM gebaut: Liste links, Text rechts, „HOCH“/„RUNTER“ mit X/A darunter, neue Dokumente orange. Es fehlen die Kachel `LEILA_DATA_CAPTION_BG` unter den Überschriften (ihre Lage hängt an Laufzeitwerten) und das weiche Rollen beim Blättern.
- **Ablauf:** In Flycast das Pausenmenü öffnen, DATA → Database, einmal mit zugeklappten Abschnitten und einmal mit einem geöffneten Dokument (ruhig ein neues, ungelesenes) ein Bild machen. Ich mache dieselben Bilder im Port.
- **Entscheidet:** wo genau die Kachel liegt, ob die Schriftgröße passt (`font_small`), und ob das Rollen so auffällt, dass es sich lohnt.

## Tankstelle live 2026-12-28 (S22_GS, 50 Hz): Eingangsszene -- ERLEDIGT; Feuertakt der Zielschützen -- ERLEDIGT (1963)

Aufzeichnung: `.claude/work/flycast_walk/tankstelle_20261228.txt`, Datensätze `gegner_tankstelle_20261228.bin`.
- **Eingangsszene ((1399), (1438), (1531)):** Weltalarm und alle +0x4c8c bleiben 0, Jack behält 100 HP. Nur Gegner 0, 1 und 2 haben gegner+0 = 1. Gegner 3 bis 8 haben 0 und bewegen sich nicht.
- **Port, gleicher Ablauf:** Gegner 3 bis 8 sind seit (1719) ausgeblendet (`rmode=2`), Alarm und Beschuss bleiben aus, das Zielschießen läuft.
- **Zielschießen, Original:** 8 Schüsse je Magazin, Abstand 22–28 Bilder (Mittel 25 = 1,0 s); vom letzten Schuss bis zum ersten des neuen Magazins etwa 99 Bilder (4,0 s).
- **Port bei 50 Hz:** 8 Schüsse, Magazinwechsel 3,97 s (stimmt), Schussabstand 65–80 Bilder zu 1/60 s (Mittel 1,22 s), also rund 5 Takte zu lang. **Behoben in (1963):** 1,00 s.
- **Karte, Ort 1** (`todos/tankstelle_karte.png`, Mitschnitt `feuer_20261228.film`): Zoom 1, Pan 0, Mittelpunkt 0x8c245e68 = (1457,924; 36,274; 772,007) = Jacks Lage (25136,6; 625,4; 13310,5) × 0,058. Jack steht im Bild etwa (+3,5; −18) Einheiten (640er Breite) neben der Fenstermitte.
- **Karte ERLEDIGT (1945):** An beiden Orten steht Jack in der Bildschirmmitte (320, 240); im Port berichtigt. Der im Port dunkle Laden ist kein Fehler: Die Flaggen (Bank 0x98) stammen aus einem früheren Besuch im Spielstand.

## Klänge nach dem ROM umgestellt: bitte anhören (todo (1976)–(1978)) -- offen

Nur nach Werten gebaut, noch nicht gehört. Mit Flycast vergleichen:
- **Schüsse der Gegner** (Tankstelle, `--ahf-index 12`): kräftiger Pistolenschuss statt gedämpfter; auch aus größerer Entfernung laut.
- **Schritte:** Gegner sind in der Nähe lauter zu hören und verstummen früher.
- **Leiter** (S48_HQ_1): zwei Metalltritte und Stoffgeräusche. **Kiste** (Tankstelle): leises Stoffgeräusch beim Greifen und Loslassen.
- **Bombenrätsel** (`--ahf-index 30`): Tempo der Anzeige bei 50 Hz.
- **Wachen bei 50 Hz** (todo (1982), kein Klang): Sie bemerken Jack etwas schneller und halten auf Streife 3 s statt 3,6 s an. Seit (1985) drehen sie sich auch schneller und nehmen die Waffe zügiger hoch.

## Magazinwechsel eines Zielschützen aufnehmen (todo (1984)) -- nicht mehr nötig

Nach 20 Messungen im Port liegt der Originalwert in der Streuung, siehe (1985).

Tankstelle in Flycast, die Zielschützen etwa 20 s ungestört schießen lassen (nicht pausieren), dabei zeichne ich `ai+0x164`, `+0xbc`, `+0xd8`, `+0x324` auf.

## Motorradkamera: neuer Abstand (todo (1986)) -- vom Nutzer bestätigt (2026-12-29), ohne Messvideo

`./headhunter --ahf-index 51 --video-hz 50`: Bei hohem Tempo bleibt die Kamera weiter zurück als bisher. Mit Flycast vergleichen, auch Kurven, Bremsen und Losfahren. Danach dasselbe mit `HH_CAM_FOV=51.28` davor (Bildwinkel des Originals) und entscheiden, ob das die Vorgabe werden soll.

## Gegnergranaten bei 50 Hz (todo (1987)) -- offen

Die Granate verlässt die Hand jetzt später (kurz vor Ende der Wurfbewegung). Mit Flycast vergleichen, falls ein Gegner wirft.

Jacks eigener voller Wurf (2014, 2026-12-29): Granate flog zu früh los, behoben; vom Nutzer bestätigt („viel besser“). Nicht gegen Flycast verglichen.

## Jacks Hände (todo (1989)) -- an der Tankstelle (12) vom Nutzer bestätigt (2026-12-29)

Die Hand umschließt jetzt die Waffe. Ansehen: mit gewechselten Waffen (MP5, Schrotflinte), ohne Waffe und beim Faustschlag.

## Hall und Lautstärke der Raumklänge (todo (1990)) -- in der Kanalisation (20) vom Nutzer bestätigt (2026-12-29)

Mit Flycast vergleichen (DSP ist dort eingeschaltet). Tankstelle (12): Raumklänge jetzt hörbar, dort ohne Hall. Sewers (20): kräftiger Hall. Achten auf: Lautstärke gegen die Musik, Stärke und Länge des Halls.

## Links und rechts beim Raumklang (todo (1991)) -- in der Kanalisation (20) vom Nutzer bestätigt (2026-12-29)

Mit Kopfhörern: Eine Klangquelle im Bild suchen (Getränkeautomat an der Tankstelle) und die Kamera drehen. Der Klang muss auf der Seite liegen, auf der die Quelle im Bild ist. In der Nähe ist der Unterschied zwischen links und rechts klein, das ist im Original auch so.

## Jack auf dem Motorrad (todo (1995)) -- vom Nutzer bestätigt (2026-12-29), ebenso kein Schießen beim Fahren (2013)

`./headhunter --ahf-index 51 --video-hz 50`: Er sitzt jetzt tiefer und weiter vorn. In schnellen Kurven rückt das Becken nach innen, beide Hände bleiben am Lenker. Mit Flycast vergleichen, links und rechts.

## Licht auf Figuren (todo (1994)) -- im HQ (27) und in der Mall-Garage (19) vom Nutzer bestätigt (2026-12-30)

Mall-Garage (19), Kanalisation (20): Figuren nehmen keine Farbe mehr von Lampen anderer Stockwerke oder Räume an. Achten auf plötzliche Helligkeitssprünge beim Gehen, und ob sie im Original an derselben Stelle sind.

## Toter Informant im Auto (todo (1992)) -- vom Nutzer bestätigt (2026-12-29)

Tankstelle (12), brennendes Auto: Er sitzt jetzt am Steuer.

## Statusseite im Pausenmenü (todo (1995), (1996)) -- in der Kanalisation (20) vom Nutzer bestätigt (2026-12-29)

Zu Fuß: Jack ist in jedem Level gleich warm und hell beleuchtet. Auf dem Motorrad: Sitzhaltung in der Vorschau ansehen.

## Horizont in den Freiluftleveln (todo (1998), (2019)) -- in der Stadt (54) vom Nutzer bestätigt (2026-12-30)

Motorradlevel (51, 54) und Tankstelle (12): Das Bild am Horizont war um 180° verdreht. Mit Flycast in dieselbe Richtung schauen und vergleichen, auch beim Drehen.

**30.12.2026, todo (2019):** Richtung am Video vom 29.12. geprüft, stimmt. Dabei Blickwinkel der Stadtkamera (war zu weit) und Verzerrung des Panoramas behoben. Noch vom Nutzer anzusehen: Turm und Häuser so groß wie in Flycast, Horizont beim Drehen im Gleichlauf mit den Häusern, auch im Vollbild.

## Schimmer um Adam (todo (2000)) -- ERLEDIGT: im Spielvideo (18 445 s) ist wie im Port kein auffälliger Schein zu sehen

Disc 2, Index 59: Adam1 hat jetzt einen hellen Schimmer um den Körper. Stärke und Größe mit Flycast vergleichen.

## Geneigte Kameras (todo (2001)) -- offen

**29.12.2026:** Tankstelle (12) vom Nutzer im Port geprüft: „sieht gut aus“. **30.12.2026:** HQ (27) vom Nutzer geprüft, passt sehr gut. HQ (15) und Labor (Disc 2) stehen noch aus.

Über die Hälfte der festen Kameras war leicht schief gestellt gemeint und stand im Port gerade. Beim Spielen auf Stellen achten, die jetzt unerwartet schräg wirken, besonders HQ (15, 27) und Labor (Disc 2).

## Pausenmenü (todo (2002), (2003)) -- offen

STAT ist mit dem Original abgeglichen. Für MAP, CASIO VM und ITEM je einen Spielstand mit geöffnetem Reiter in Flycast anlegen, dann lassen sich auch diese Seiten vergleichen. Außerdem Sonnenbrille oder Nachtsichtgerät aufsetzen: Feld „Objekt“ zeigt das Bild.

## Portalsichtbarkeit (todo (2008)) -- in der Stadt (54) und der Kanalisation (20) vom Nutzer bestätigt (2026-12-29)

Beim Spielen auf Wände, Häuser oder Gegenstände achten, die plötzlich fehlen oder erst spät auftauchen, besonders an Türen und Straßenecken. Gegenprobe mit `HH_PORTAL_OLD=1`.

## Motorrad streift Autos (todo (2009)) -- vom Nutzer bestätigt (2026-12-29)

## Tonhöhe der Klänge (todo (2010)) und Aufhebeklang (todo (2011)) -- in der Kanalisation (20) vom Nutzer bestätigt (2026-12-29)

Gegen Flycast anhören: Jacks Kommentare (Sicherungskasten, verschlossene Türen), Tropfen in der Kanalisation, Türen, Armschwung beim Nahkampf, Angelas Schritte; Klang beim Verschwinden der Gegenstandsbox.

## „Die dritte war da, aber unsichtbar“ (Kanalisation, 2026-12-29) -- behoben in (2012), vom Nutzer bestätigt

Gemeint war die dritte Wache, nicht die Mine. Ursache und Messung in `todo.md` (2012). Bestätigt: Nachrückende Wache sichtbar, alle Getöteten verschwinden, auch durch die Mine.

## Kamera beim Laufen zu Fuß (todo (2015)–(2017)) -- im HQ (27) vom Nutzer bestätigt (2026-12-30)

Die Kamera bleibt beim Laufen näher an Jack als bisher (rund 10 %). In einem langen Gang geradeaus laufen, stehen bleiben, um Ecken biegen und mit Flycast vergleichen. Dazu (2016): gegen eine Wand rollen, das Bild darf nicht mehr zucken. (2017): dicht an einer Wand den Kameraknopf drücken, der Schwenk soll ruhig laufen.

## Gegner nach dem Alarm (todo (2018)) -- vom Nutzer bestätigt (2026-12-30), auch die Postenwache

Mall-Garage (19): Alarm auslösen, verstecken, etwa 40 s warten. Die Gegner zucken mit den Schultern und gehen wieder auf Streife. Wer während des Alarms getötet wird, rückt nach. Im Vergleich mit Flycast ansehen: Wie nah kehrt die Postenwache an ihren Posten zurück?

## Zoomstufen auf dem Motorrad (todo (2020)) -- vom Nutzer bestätigt (2026-12-30)

Stadt (54): X schaltet die Kamera weiter, Start in der mittleren Stufe, dann weit, dann nah. Mit Flycast vergleichen, auch während der Fahrt.

## Motorrad an Säulen, Wänden und Autos (todo (2021)) -- vom Nutzer bestätigt (2026-12-30)

Stadt (54), Parkplatzausfahrt: seitlich an der gelben Säule vorbeirutschen wie in Flycast. Danach Autos und Hausecken aus schrägen Richtungen anfahren.

## Gegnergang, Schmerzlaute, Ampeln (todo (2022)/(2023)) -- offen

- HQ E2 (27): Gegner losgehen, rennen und nach einem Treffer weiterlaufen lassen. Die Beine sollen beim Wechsel nicht mehr springen.  **Vom Nutzer bestätigt (2026-12-30).**
- Greywolf (16): Treffer geben jetzt Schmerzlaute, etwa jeder zweite, höchstens einer je Sekunde. Zielt er sauber mit ruhigem Becken?
- Stadt (54): gleich nach dem Start an einer Ampel stehen; je Richtung brennt nur eine Lampe.

## Genickgriff (todo (2024), (2028)) -- vom Nutzer als besser bestätigt (2026-12-30)

HQ (27), leise von hinten an einen Gegner: Der Arm liegt um den Hals, der Gegner lehnt an Jack. Mit Flycast vergleichen.

## Dach mit Greywolf (todo (2025)) -- bestätigt

`./headhunter --ahf-index 16`:
- Boden: nass mit Flecken, rotem Lichtschein und Spiegelungen?
- Regen: bleibt er beim Laufen, Rollen und Zielen?
- Greywolf: trifft er? Aus großer Entfernung können Schüsse noch etwas zu kurz fallen; mit Flycast vergleichen.

## Film nach Greywolf (todo (2026)) -- Film bestätigt

`./headhunter --ahf-index 16`, Greywolf besiegen: Läuft der Film bis zum Ende, auch wenn man A noch drückt? Filme überspringt man jetzt nur noch mit Start (Tastatur: Return oder Escape).

## Kamera nach Greywolfs Film (todo (2027)) -- erledigt, vom Nutzer bestätigt (2026-12-30)

`./headhunter --ahf-index 16`: Nach dem Film steht die Kamera sofort hinter Jack an der Dachkante, ohne Fahrt.

## Texturen an 35 weiteren Stellen (todo (2025), Nachtrag) -- offen

Beim Spielen darauf achten: Schiffsbrücke (Disc 2), Zweibergs Kamin, Rechnerschrank in der Bank, Strandwasser, Automat im Tankstellenladen. Sie waren vorher weiß, schwarz oder falsch.

## Levelstart in den Bombentunneln (todo (2038)) -- offen

`./headhunter --ahf-index 30` (auch 73, 74, 76, 77): Das Level muss mit der Kamera hinter Jack beginnen, nicht von der Seite.

## Lebensbalken der Bosse (todo (2037)) -- erledigt, vom Nutzer bestätigt (2026-12-30)

Bei Greywolf (Index 16) oder Adam: Der Balken oben verläuft von Rot nach Orange wie Jacks eigener.

## Motorradrennen der Lizenztests (todo (2039)) -- erledigt, vom Nutzer bestätigt (2026-12-30)

`./headhunter --ahf-index 45`: grünes Startgitter um das Motorrad, während des Countdowns kein Losfahren, rote Gitter an den Kontrollpunkten, der Pfeil bleibt auch bei hohem Tempo an seinem Platz.

## Feste Kameras und Rätsel (todo (2040)–(2042)) -- offen

Räume mit festen Kameras zeigten seit heute früh (2019) einen falschen, meist zu großen Ausschnitt; jetzt wie im Original. Beim Spielen auf Räume im HQ und in der Mall achten. Dazu: Bankrätsel (Glaswürfel) und Bombenkoffer (drei Codereihen sichtbar).

## Szenen ohne Waffe in der Hand (todo (2044)) -- offen

In Zwischenszenen in Spielgrafik trägt Jack keine Pistole mehr, danach ist sie wieder da. Test: Mall (Index 17), Lüftungsgitter im Büro öffnen.

## Rauch und Dunst (todo (2045), (2046)) -- offen

- **Bestätigt (2026-12-30):** Mall nach dem Sturm der ACN: dichter weißer Rauch, Laserstrahlen sichtbar; der Text „Das ACN hat den Laden gestürmt“ kommt nach der Kamerafahrt. Test: `HH_CONDFLAG=96:32 ./headhunter --ahf-index 22`
- Treppenhaus der Mall (Index 67) verraucht; Besprechungsraum in HQ F3 (Index 15) mit grauem Dunst unter den Lampen. **Dunst im Besprechungsraum vom Nutzer bestätigt (2026-12-30).** Direkt vor die Tür, Tastenfeld nimmt jede Eingabe an: `HH_CONDFLAG=112:1,112:2,112:8 HH_IMODE_AUTO=30 HH_IMODE_ANSWER=1 HH_HERO_GOTO=300:-10865:1000:-640:-1.57 ./headhunter --ahf-index 15`. Im Spiel: erst Gegnergruppe 8 besiegen, dann Code 1993.

## Radar: Stockwerk auf Treppen (todo (2047)) -- offen

Beim Treppensteigen wechselt die Radarkarte jetzt nach der Hüfthöhe, also etwas früher. Test: `./headhunter --ahf-index 23` (Treppenhaus der Mall), mit dem Original vergleichen.

## Meldungen aus `ahf_27_cam_gegner_cipping.webm` (todo (2048)–(2050)) -- erledigt, vom Nutzer bestätigt (2026-12-30)

Genickgriff aus dem Zielen (2028): vom Nutzer als besser bestätigt (2026-12-30). Bestätigt in 27: Kamera mit X in der Aufzugnische, Gegner im Türrahmen daneben, Tempo beim Rückwärtslaufen mit X.

## Rolltreppe in der Mall (todo (2051)) -- erledigt, vom Nutzer bestätigt (2026-12-30)

Jack soll nicht mehr im Handlauf stecken bleiben. Test: `HH_CONDFLAG=96:32 ./headhunter --ahf-index 22`, auf der Rolltreppe laufen und rollen.

## Kamera vor dem Lampenraum, HQ F3 (todo (2052)) -- erledigt, vom Nutzer bestätigt (2026-12-30)

`./headhunter --ahf-index 15`: aus dem Raum mit der Hängelampe in den Flur laufen, auch nach einem Tod mit „Weiter“. Die Kamera soll bei Jack bleiben.

## Gegner rollen (todo (2054)) -- erledigt, vom Nutzer bestätigt (2026-12-30)

Ausweichrollen der Gegner nach einem Treffer: Richtung und Animation passen zusammen. Test: Kampf im Besprechungsraum (15, Befehl oben) oder Level 27.

## Startbefehl Lüftungsgitter, Mall (Index 17, todo (2044)) -- erledigt, vom Nutzer bestätigt (2026-12-30)

`env HH_HERO_GOTO=300:2420:850:20080:1.57 ./headhunter --ahf-index 17`: Jack steht nach wenigen Sekunden vor dem Gitter, dann A. In der Szene ohne Pistole, danach wieder mit. Noch einmal A führt in den Wartungsgang.

## Startbefehl Greywolf (Index 16, todo (2027), (2037)) -- erledigt, vom Nutzer bestätigt (2026-12-30)

`env HH_ENEMY_HURT_AT=1500:0:40:0 ./headhunter --ahf-index 16`: Szene 18 s, dann Kampf mit vollem Balken; ab Bild 1500 (rund 50 s bei 30 Bildern/s) hat Greywolf nur noch 40 von 300 Leben. Zu prüfen: Verlauf des Balkens, nach dem Film Kamera sofort hinter Jack an der Dachkante.

## Zeitanzeige und Pausenmenü im Rennen (todo (2055)) -- erledigt, vom Nutzer bestätigt (2026-12-30)

`./headhunter --ahf-index 45`: Die Ziffern haben links einen vollständigen schwarzen Rand. Start, mit dem Steuerkreuz auf VERLASSEN, A: Es folgt das L.E.I.L.A-Menü. Dasselbe Kreuz wählt auch nach Jacks Tod zwischen WEITER und VERLASSEN.

## L.E.I.L.A-Menü (todo (2056)) -- vom Nutzer bestätigt (2026-12-30)

`./headhunter --ahf-index 45`, während „3, 2, 1“ Pause, VERLASSEN: Der Countdown steht in der Pause, im Menü bleibt keine Zahl stehen, C/B/A/AAA und 1–4 sind da, A und B ohne schwarze Kästen, die Auswahl pulsiert leicht. A auf einer freigeschalteten Lizenz: Aufgabentext auf Deutsch.

## Lizenztest C-4: Lichtstreifen (todo (2058)) und engere Bombenuhr (todo (2057)) -- beides vom Nutzer bestätigt (2026-12-30)

`./headhunter --ahf-index 48`: Im ersten Gang leuchten an **beiden** Wänden senkrechte Streifen. `./headhunter --ahf-index 78`: Die Ziffern von COUNTDOWN stehen eng beieinander.

## Lizenztest B-4: Türlicht (todo (2059)) -- vom Nutzer bestätigt (2026-12-30)

`./headhunter --ahf-index 44`: Neben der verschlossenen roten Tür leuchtet Jack rot, neben einer entsperrten grün.

## Motorradkamera bei der Ankunft (todo (2061)) -- vom Nutzer bestätigt (2026-12-30)

`./headhunter --ahf-index 54`: Beim Start steht die Kamera etwas weiter weg als bisher, Hinterrad und Auspuff sind zu sehen. X schaltet wie bekannt weiter (weit, nah, mittel). Fährt es sich so wie in Flycast?

## Geparkte Autos am Strand (todo (2062)) -- Geländewagen vom Nutzer bestätigt (2026-12-30)

`./headhunter --ahf-index 72`: Der Geländewagen vor Jack ist dunkelgrau mit rotem Kennzeichen statt knallblau. Fallen beim Fahren noch Autos oder Räder mit falscher Farbe auf?

## Kameraschwenk im Schiffsfrachtraum (todo (2060)) -- offen, braucht Flycast

Disc 2, Übergang vom Schiffsdeck F1 in den Frachtraum („Queen of Hearts B1“), ohne eine Taste zu drücken: Schwenkt die Kamera nach dem Einblenden etwa eine halbe Sekunde, oder steht sie sofort? Ein Savestate kurz vor dem Übergang reicht zum Nachmessen.

## Empfangsdame im L.E.I.L.A-Büro, Polizeiautos (todo (2063)) -- vom Nutzer bestätigt (2026-12-30), Autos wie in Flycast

- `./headhunter --ahf-index 32`: Die Empfangsdame steht hinter der Scheibe und schaut zum Schalter.
- Mall-Garage (19): Die beiden brennenden Polizeiautos hinter dem Gitter stehen anders gedreht als bisher. Mit Flycast vergleichen.

## Bombenuhr im Pausemenü (todo (2064)) -- vom Nutzer bestätigt (2026-12-30)

`./headhunter --ahf-index 78`: Zeit merken, Menü öffnen, einige Sekunden warten, schließen. Die Uhr läuft an derselben Stelle weiter.

## Welt steht im Pausemenü (todo (2065)) -- offen

`./headhunter --ahf-index 54`: Ein fahrendes Auto merken, Menü öffnen, einige Sekunden warten, schließen. Das Auto fährt von derselben Stelle weiter, die Ampeln haben nicht geschaltet.

## Zeitanzeige in den Lizenzprüfungen (todo (2066)) -- offen

`./headhunter --ahf-index 43`: Oben links steht „TIME 00:00“ schon beim Aufblenden. Ebenso beim Rennen (`--ahf-index 45`) während des Countdowns.

## Kamera am Türsturz im Laboruntergeschoss (todo (2066), Nachtrag) -- offen, braucht Flycast

Disc 2, vom Labordom zurück ins Untergeschoss (B1), nach dem Laden nichts drücken: Verdeckt ein Türsturz die Sicht auf Jack, oder ist sie frei? (Nach einer Vergleichsstelle im Video wahrscheinlich original, daher nicht dringend.)

## Meer am Schiffsdeck und Himmel im Nachtdock (todo (2068), (2069)) -- offen

- `./headhunter --discs 2 --ahf-index 74`: Zwischen Hügeln und Meer liegt ein schwarzer Streifen mit feiner blauer Linie.
- Nachtdock (`S69_DN`, nach dem Gladiator im AquaDome): Der Himmel ist glatt dunkeltürkis, ohne Wolken; ferne Kräne verschwinden im Dunst.

## Lebensbalken auf dem Motorrad (todo (2070)) -- offen

Wolfpack-HQ, sich treffen lassen und sofort aufs Motorrad: In der Stadt ist nur der Tacho zu sehen, kein Lebensbalken darüber.

## Waffen in Zwischenszenen (todo (2071)) -- offen

Wolfpack-HQ F3: In der Lauschszene an der Tür hält Jack die Pistole in beiden Händen, beim Treffen mit Greywolf zielt er mit ihr. Greywolf selbst hat dort keine Waffe in der Hand.

## Gespräch auf der Schiffsbrücke (todo (2072)) -- offen

Disc 2, `./headhunter --discs 2 --ahf-index 79`, Brücke betreten: Die zwei Arbeiter stehen einander zugewandt und reden beide mit den Händen.

## Gespräche im Nachthafen (todo (2073)) -- offen

Disc 2, `./headhunter --discs 2 --ahf-index 51`: Die Eingangsszene zeigt zwei maskierte Männer vor dem Lagerhaus, einer mit Pistole.

## Kran am Ende des Nachthafens (todo (2074)) -- offen

Disc 2, Index 51: Wenn Angela in den Container 242 steigt, hebt sich die Kamera zum Kran, und dessen Arm schwenkt nach rechts ins Bild.

## Treffer während einer Szene (todo (2075)) -- offen

Wird Jack angeschossen, während eine Zwischenszene läuft, spielt er die Szene zu Ende und stolpert erst danach. Lebenspunkte verliert er sofort.

## Untertitel in Zwischenszenen (todo (2076)) -- offen

Die Zeilen erscheinen jetzt zusammen mit der Stimme, vorher knapp eine Sekunde zu früh. Gut zu sehen am Anfang von Disc 2, Index 51.

## Start der Motorradprüfungen (todo (2077)) -- offen

Index 41 (B-1), 33 (A-1) und 37 (AAA-1): Jack steht beim Countdown im grünen Gitter, aber nicht mehr in einem grünen Balken. In der C-1 (Index 45) gehört der Balken dazu.

## Start der Lizenzprüfungen (todo (2078)/(2079)) -- offen

Am deutlichsten in der C-4 (Index 48): Jack steht beim Start mitten im Gang und ist zu sehen. Ohne Alarm ist kein Lebensbalken da.

## Adams Kanone und Explosionen (todo (2080)/(2081)) -- offen

- Disc 2, Index 63: Adams Kanone schlägt neben Jack ein, mit Feuerball und Druckwelle, und wirft ihn um.
- Minen und Granaten zeigen beim Zünden jedes Mal einen vollen Feuerball.
- Schüsse auf den Boden schlagen überall sichtbar ein.

## Abspann (todo (2083)) -- offen

Disc 2, Index 33: Überschriften in Groß- und Kleinschreibung („Director of Product Development“).

## Partikelrichtung (todo (2084)) -- offen

- Disc 1, Index 11 (Labor am Spielanfang): Am zweiten Schild strömt rotes Gas quer unter der Decke.
- Schuss aus der Nähe auf eine Wand: Funken und Staub fliegen aus der Wand heraus auf Jack zu.
- Motorrad: Funken beim Schleifen gehen nach beiden Seiten. (Reifenrauch im Bild geprüft, nach hinten.)

## Hilfefenster im Training (todo (2085)) -- offen

Disc 1, Index 49: Der Text im Hilfefenster steht etwas enger als vorher, wie auf der Dreamcast.

## Punktzahl erreicht (todo (2086)) -- offen

Auf dem Motorrad die Punkte des Kapitels voll machen (250, 500, 800, 1300): „LEVEL REACHED! GO TO LEILA!“ erscheint, Radar und Karte zeigen den Weg zu LEILA, und dort sind die nächsten drei Prüfungen wählbar.

## Gegenstand am falschen Ort (todo (2087)) -- offen

Pausemenü, ITEM, z. B. das Wolfpack-Emblem irgendwo benutzen: „Can't use that here“ erscheint gut eine Sekunde, das Menü bleibt offen. An der Stanzmaschine (Disc 1, Index 14) öffnet sich wie bisher die Eingabe.

## Greywolf-Radar (todo (2089)) -- offen

`./headhunter --ahf-index 16`: Nach der Eingangsszene bleibt das Radar blau, ohne DANGER und Störbild; Greywolfs Zeiger ist darauf zu sehen.

## Lizenzstufen (todo (2091)) -- offen

Bei LEILA die drei Trainings einer Stufe bestehen: Danach ist Prüfung 4 im VR-Menü blau und wählbar. Nach bestandener Prüfung steht der Cursor beim nächsten Öffnen in der nächsten Spalte, und das Punkteziel auf dem Motorrad ist das nächsthöhere.

## Granate und Glas (todo (2092)) -- offen

Tankstelle (`./headhunter --ahf-index 12`): eine Granate durch ein Ladenfenster werfen; die Scheibe zerspringt beim Durchflug. Im Kaufhaus (Index 22) prallt sie am Schaufenster ab und zerstört es erst mit der Explosion.

## Dosen an Gegenständen (todo (2093)) -- offen

Eine Dose gegen eine Kiste oder Flaschen schießen oder treten (z. B. `./headhunter --ahf-index 15`): Sie prallt ab, statt hindurchzufliegen. Stehende Dosen bleiben wie bisher stehen.

## Pausemenü, Datenbankseite (todo (2095), (2096)) -- offen

Reiter CASIO VM: „Database“ leuchtet wie die anderen gewählten Unterreiter, und die Zeilen „Leila Files“, „Intelligence“ … sind kräftig blau.

## Überwachungskameras und Scheinwerfer (todo (2098)) -- offen

- Labor-Korridor: `HH_CONDFLAG=96:68,112:71 ./headhunter --discs 2 --ahf-index 61`. Die Kameras werfen einen roten Fleck auf Boden und Wände, der mit dem Strahl wandert; die Decken sind nicht mehr durchgehend rot.
- Schiffsdeck: `./headhunter --discs 2 --ahf-index 74`. Der Lichtkreis wandert über das Deck, die Lampenköpfe drehen sich mit. Wer hineingerät, wird festgehalten.

## Glas im Labor (todo (2099)) -- offen

Labor-Korridor, Mittelraum (D2 61) und Foyer (D2 66): Die Scheiben sind klar getönt, ohne grauen Schleier.

## Gas-Anzeigetafel im Adam-Kampf (todo (2100)) -- offen

`HH_CONDFLAG=96:68 ./headhunter --discs 2 --ahf-index 59`: Benutzt Angela das Pult in der Raummitte, blendet die schwarze Wand darüber aus und zeigt die Tafel mit den Ventilen A und B. Nach dem Öffnen eines Ventils ändert sich dessen Zeile.

## Helligkeit der Nachtsichtbrille (todo (2101)) -- offen

`HH_CONDFLAG=112:71,112:72,189:6 HH_NIGHT_VISION=1 ./headhunter --discs 2 --ahf-index 60`: Das grüne Bild soll deutlich heller sein als mit `HH_NV_SUN_OLD=1`. Es ist noch etwas heller als im Video (bekannt).
