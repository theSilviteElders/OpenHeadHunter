# Zuordnung der letzten unbenannten Spielfunktionen (CD 1)

Stand 2026-12-29, todo (1974). `tools/count_functions.py --unknown` nannte unter 0x8c120000 noch 324 Funktionen, die nirgends im Quelltext oder in der Dokumentation standen. Alle sind im Ghidra-Rumpf gelesen und hier mit ihrer Aufgabe eingetragen.

- **(?)** = Aufgabe aus Rumpf und Rufer erschlossen, nicht bis ins Letzte nachgerechnet.
- **ohne Aufrufer** = im ROM weder als Sprungziel noch als Adresse zu finden, also tot.
- „Port“ steht nur dort, wo Spielverhalten daran hängt. Rechenhilfen, Speicher, VMU- und Filmtreiber löst der Port mit eigenen Mitteln.
- Die SDK-Funktionen ab 0x8c120000 (646 unbenannte) sind nicht Teil dieser Liste.

## Rechenhilfen: Kopien derselben Funktion je Quelldatei

| Adresse | Aufgabe |
|---|---|
| `0x8c019518` `0x8c02ba5c` `0x8c038f88` `0x8c03f6e0` `0x8c05ee74` `0x8c065c52` `0x8c069e60` `0x8c06cebc` `0x8c06f5fc` `0x8c0a76d4` `0x8c0fee3a` | clamp(lo, hi, *p) |
| `0x8c01d9b0` `0x8c05de4c` `0x8c05eea4` `0x8c06200c` `0x8c063390` `0x8c065c82` `0x8c068e2c` `0x8c069e90` `0x8c06ceec` `0x8c07b998` | Winkel auf −π..π falten (±2π) |
| `0x8c0d2798` `0x8c0fee6a` | clamp(±grenze, *p) |
| `0x8c06f5c8` `0x8c0fee06` | Vorzeichen: −1, 0, 1 |
| `0x8c03e26c` `0x8c0a32c0` `0x8c0a32fc` | Vektor kopieren |
| `0x8c040f62` `0x8c06f7fc` | Vektor a −= b (8c06f7fc danach weiter in 8c06f842) |
| `0x8c09af9c` `0x8c0a0eb0` | Vektor a += b |
| `0x8c0a0eec` | Vektor a −= b |
| `0x8c0a0f28` | zweiter Vektor des Sechserpaars (+0xc) += |
| `0x8c0a0f6a` | zweiter Vektor des Sechserpaars −= |
| `0x8c0a0e70` `0x8c0a0e90` | Sechserpaar addieren / abziehen (beide Hälften) |
| `0x8c0a0e38` | Sechserpaar nullen |
| `0x8c0a80d6` | 2D-Vektor += |
| `0x8c0a8176` | 2D-Vektor negieren |
| `0x8c06f77e` | Vektor · Skalar |
| `0x8c0f26d0` `0x8c0fed1c` | Sinus und Kosinus zugleich (8c0fed1c über die SH-4-Tabelle fsca) |
| `0x8c0d9b68` `0x8c0d9c58` | Gewichtskurven der Spline-Kamera, stückweise über −2..2 (System ohne Aufrufer, (1332)) |
| `0x8c0100ce` | Punktfeld mit der aktuellen Matrix transformieren, 1/z (Rufer 8c0c3fa4) |
| `0x8c010e0c` | jeden vierten Float ab +0xc skalieren |
| `0x8c0111ba` | Verschiebung (m[3], m[7], m[11]) von Matrix zu Matrix kopieren |
| `0x8c01167c` | Quaternion normieren |
| `0x8c0116a2` | Quaternion konjugieren (Vektorteil negieren) |
| `0x8c0ade02` | Vektor mit Quaternion drehen: q·v·q* |
| `0x8c011f3c` | einen Wert über r1 speichern (Bruchstück, kein eigener Aufbau) |
| `0x8c0a7b24` | Abstand zweier Punkte |
| `0x8c0a7754` `0x8c0a7bd6` | Wert bzw. Vektor je Takt um Schritt·dt an ein Ziel heranführen |
| `0x8c0a7b60` | Lage einer Kugel zu einer Ebene: 0 davor, 1 dahinter, 4 schneidend |
| `0x8c077cde` | Schnittpunkt einer Strecke mit einer Kante in xz, y mitgerechnet |
| `0x8c09782c` | Punkt-in-Dreieck in xz |
| `0x8c0cd4fa` | Punkt um eine Lage verschieben und mit der transponierten Drehung in den Objektraum bringen |
| `0x8c09ae04` | Aufruf von 8c09a69c mit Vektor statt drei Werten |
| `0x8c09b24c` | 3×3-Matrix elementweise neu zusammensetzen (Starrkörper) |
| `0x8c0a523a` | Starrkörper: Strecke gegen Fläche, Anteil und Punkt (?) |
| `0x8c0a4112` | Starrkörper: Kräfte und Zähler nullen, Flagge 1 |
| `0x8c0a4136` | Starrkörper: Eckpunkte für beide Zustände neu rechnen (8c0a61fc) |
| `0x8c0eca20` | zwei 16-Bit-Zufallszahlen zu 32 Bit |
| `0x8c0eca58` | a + b − 2 |
| `0x8c1139bc` `0x8c113a14` `0x8c113a6c` | min(r,g,b), max(r,g,b), RGB → Farbton/Helligkeit/Sättigung (Rufer 8c113514) |
| `0x8c098e2c` `0x8c098e84` `0x8c098edc` | Gier bzw. Richtung zwischen zwei Matrixlagen (Hüllen um 8c098b88 / 8c098d44) |
| `0x8c0cf4e0` | BSP-Abstieg: Punkt → Blatt (Knoten 0x14, Blatt 8 Byte) |

## Gegner

| Adresse | Aufgabe |
|---|---|
| `0x8c0debbe` | Unterziel 35 Synchronize: wartet, bis alle beteiligten Warteschlangen dieselbe Marke erreichen |
| `0x8c0decde` | Unterziel 36 Stand_up: hinlegen/hinsetzen (Clip 54) und aufstehen (Clip 56), Zustand gegner+0x4c44 |
| `0x8c0dee56` | Unterziel 37 Sleep: Clip 55 in Schleife, n Takte, gegner+0xd = 0x17 |
| `0x8c0deec8` | Unterziel 38 Feel_Door: Tür abtasten (Clip), ausrichten, hingehen |
| `0x8c0df1ec` | Unterziel 43 Get_To_Last_Seen_Hero_Position: Go_To und Get_To zum Alarmort 0x8c235588 |
| `0x8c0de478` | Unterziel 18 Reaction: n Takte warten |
| `0x8c0de736` | Unterziel 24 Wait_Other_Anim: ai+0x12c |
| `0x8c0de74e` | Unterziel 25 Wait_Other_UB_Anim: ai+0x13c == 0 |
| `0x8c05da34` `0x8c0df33c` | Unterziel 51 EMPTY_SUBGOAL_QUES / 52: alle vier Warteschlangen leeren (52 nur mit Bedingung) |
| `0x8c0dff24` | Unterziel ohne Arbeit, sofort fertig |
| `0x8c0e0208` | Unterziel 68/69: Farbanimation der Vertices an/aus (8c114af4) |
| `0x8c0e0260` | Unterziel 70 MaintainPositionXZ: x und z festhalten |
| `0x8c0e059c` | Erzeuger von Unterziel 10 Get_Within_Range (Ablauf n·G + 0,5) |
| `0x8c01fb8c` | Ramirez-Ziel 29 (Chickenrun); steht in keinem Profil |
| `0x8c057fea` | blendet Gegner aus, deren Feld +4 gesetzt ist, sobald sie nicht im Bild sind. **Wirkungslos:** kein Setzer gefunden; in 103 Gegnersätzen aus Spielständen (58 liegend) ist +4 stets 0 |
| `0x8c05d5b2` | Go_To: Frist von 2 s setzen, wenn keine läuft |
| `0x8c05b910` | gegner+0x144 lesen (Ziel fertig) |
| `0x8c056d94` `0x8c06bf10` `0x8c092cd8` `0x8c0b388c` | Zähler von Subsystemen beim Levelaufbau nullen (Gegnerfeld, Profile, …) |
| `0x8c061584` | Adam 2: Clipsatz wählen, 2/2/3 Kanone, 4/4/5 Laser. Port: `asb_adam2_clip` (1724) |
| `0x8c05eef4` | Adam 2: Gewicht weich an ein Ziel, mit dt |
| `0x8c060dd4` | blendet fünf Körperteile eines Bosses aus (8c0fb3c0 = Teilsichtbarkeit) |
| `0x8c06e502` | Höhenwinkel der Waffe, Klassen 2–4: Mündung zum Boden unter Jack. Port: (1712) |
| `0x8c0fa84e` | Kopfdrehung je Takt annähern (dt) |
| `0x8c0fec82` | lädt beim Anlegen der KI drei Klanggruppen (8c0741b8): 34 `Enemies_Hit1..5`, 13, 47 `Enemies_BodyFall4` und `AirLossAndSnapNeck`. Der Port lädt Klänge nach Namen |
| `0x8c01dcba` | gewichtete Zufallswahl aus einer Wahrscheinlichkeitsliste |
| `0x8c0e62de` `0x8c0e6398` | doppelt verkettete Liste: vorderstes Element / Element umhängen (Wahrnehmungssätze) |
| `0x8c0ff10c` | Heldenfeld 0x8c2e2614 = 0 |
| `0x8c11ca7c` `0x8c11cffc` `0x8c11d012` `0x8c11d0e8` | Adam 2/3: Zugriff auf Körperteil-Objekte (0x8c30f5a8 ff.); 8c11cffc blendet dabei ein Teil aus |

## Fußgänger (im Spiel tot, (1208))

| Adresse | Aufgabe |
|---|---|
| `0x8c0a3294` `0x8c0a3320` `0x8c0a340c` `0x8c0a345c` `0x8c0a34c0` | Lage auf den Boden, Seite zur Kamera, Gier, Bodenhöhe, Liste der Sichtbaren |

## Aufbau, Abbau und Grundzustand

| Adresse | Aufgabe |
|---|---|
| `0x8c0170b4` | Tabelle 0..3 und vier Zähler vorbelegen (System offen) |
| `0x8c0169c8` | 200 Texturplätze freigeben |
| `0x8c016b2c` | Speicher-Rückruf, liefert 0 |
| `0x8c048680` | Kistengitter: 30 Gitter mit je 6 Startkisten aus dem ROM (0x8c1492a4) in den Laufzeitsatz |
| `0x8c03a2dc` | 17 Kameraplätze: Flagge 1, Gewicht 1,0 |
| `0x8c03fedc` | Zeiger auf 0x8c25f3a0, Zähler 0 |
| `0x8c052cb4` | Zustand 0x8c23059c (0x113c Byte) löschen |
| `0x8c053fb4` | zwei Pools löschen: 60 Sätze zu 0x44, 40 Sätze zu 0x48 |
| `0x8c04c4b4` | GD-Fehler −23/−33 → Flagge 0x8c151d68 |
| `0x8c0dc8b0` | Hauptskript laden, sonst „Error loading main script“ |
| `0x8c0cebec` | Skript nach Namen suchen, Index oder −1 |
| `0x8c0ce9d8` `0x8c0ce9e8` | Skriptzahlen setzen (0x8c151d3c, 0x8c151d40) |
| `0x8c0ce91a` `0x8c0dc13a` `0x8c0a10bc` `0x8c059ba0` `0x8c05b986` `0x8c04bfe0` `0x8c0914ce` `0x8c0915ec` `0x8c090ac0` `0x8c090aca` `0x8c090ace` `0x8c090c26` `0x8c090c34` `0x8c0cddf4` `0x8c0dd356` `0x8c11ac3c` `0x8c11e398` | leere Funktionen |
| `0x8c0a0190` `0x8c0a27cc` `0x8c0d0082` | geben fest 1 bzw. 0 zurück |
| `0x8c02cc44` | aufgelaufene Klangdateien laden (8c02c628), Zähler 0 |
| `0x8c09ce94` `0x8c0a1906` `0x8c0a83ac` | je einen Zähler nullen |
| `0x8c07b75e` | zwei Textlisten freigeben: 59 Meldungen, 174 Einträge |
| `0x8c07ae1c` `0x8c07af4e` | Streuspeicher mit 31 Fächern anlegen / leeren (Texte) |
| `0x8c09bd10` `0x8c09bdb6` | Speicherstapel: alles abbauen / auf Tiefe n (ohne Aufrufer) |
| `0x8c11e360` | drei Texturen eines Filmspielers freigeben |
| `0x8c0fa2fc` | 16 Motorrad-Klangsätze zurücksetzen (8c0d4b9c) |

## Behälter und Speicher

| Adresse | Aufgabe |
|---|---|
| `0x8c020114` `0x8c0200c4` | Zeigerliste anlegen / anhängen |
| `0x8c0a1bf4` `0x8c0a1c2c` | Liste (n·4) anlegen / freigeben |
| `0x8c0eab08` | Liste im Levelspeicher anlegen |
| `0x8c0a1114` `0x8c0a1158` | Feld: Eintrag i entfernen / Wert entfernen |
| `0x8c0a1664` | Wert in der Inventarliste 0x8c24dab8 suchen |
| `0x8c09b578` `0x8c09b5b4` | Kantenliste (0x30 je Satz) anlegen / freigeben |
| `0x8c09bf1c` `0x8c0ece7c` `0x8c0dd244` | Puffer freigeben |
| `0x8c0dd204` | Textpuffer anlegen |
| `0x8c0dd25c` `0x8c0dd37a` | Textlänge; Länge + 1 |
| `0x8c0a1f12` | realloc |
| `0x8c0303ee` `0x8c03044e` `0x8c030560` `0x8c0305ba` | BitArray: anlegen, freigeben, Bit setzen, löschen |
| `0x8c0dae24` | Kopf einer Spurliste füllen |
| `0x8c095f1a` | 24-Byte-Eintrag anhängen (ohne Aufrufer) |
| `0x8c0a04aa` | Dreieckspunkte in drei Reihen umkopieren |
| `0x8c0b6f24` `0x8c0b6f4e` `0x8c0b6f7c` | nächste vorberechnete Zufallszahl aus drei Ringen zu 1024 (Partikel) |

## Texte, Zahlen, Skript- und Profilleser

| Adresse | Aufgabe |
|---|---|
| `0x8c02b1bc` | Text in Großbuchstaben kopieren |
| `0x8c06c66c` `0x8c06c6ce` | Profilleser: Leerraum überspringen; Wort lesen und überspringen |
| `0x8c06ccf0` `0x8c06cd4c` | ist ganze Zahl / ist Kommazahl |
| `0x8c0721bc` | nächste Zeile |
| `0x8c031e3c` | Bombentimer: Minuten und Sekunden als Ziffern zeichnen |
| `0x8c08600a` | Name der Zieltextdatei eines Eintrags |
| `0x8c08d25e` | 31 Zieltexte zurücksetzen |
| `0x8c09dba6` | Pfad: „\\“ → „/“ |
| `0x8c09dc08` | Datum als Text (ohne Aufrufer) |
| `0x8c0dd44c` | formatierter Text in 1-KB-Puffer (ohne Aufrufer) |
| `0x8c0dd060` | Division (ohne Aufrufer) |
| `0x8c0a83cc` `0x8c0a84c2` `0x8c021e94` | benannte Punkte (Satz 0x40): Punkt +0x28 bzw. +4+n·12 nach Namen; Skripthülle ohne Aufrufer |

## Eingabe, Menü, Anzeige

| Adresse | Aufgabe |
|---|---|
| `0x8c08d36c` `0x8c08d384` `0x8c08d3cc` `0x8c08d87a` `0x8c08dc74` `0x8c08dca8` `0x8c08e73c` | Eingabegerät: Hüllen, Satz anlegen/freigeben, Zeit seit letzter Eingabe, Tastenbelegungsliste |
| `0x8c0914d2` | Pad anerkannt: alle Pflichttasten, nicht die Angel |
| `0x8c0915f8` `0x8c091ce0` | Pad lesen: Anschluss 0..3 → 0, 6, 12, 18 |
| `0x8c08fd44` `0x8c08fe30` | Tastenwiederholung und Zuordnung (ohne Aufrufer) |
| `0x8c0a8e42` | ist virtuelle Taste 0x2c oder 0x2d gedrückt |
| `0x8c091e04` `0x8c091fdc` | Blendgleichung → Kamui-Wert; Hülle |
| `0x8c0816da` | Fenstermeldung: 2 s stehen lassen, dann schließen |
| `0x8c0a8a28` `0x8c0a8aa8` | Farbcode-Rätsel: Zustand nullen, Dauer = int(10·dt); Ringzähler weiter (tot: `API[396]` ruft kein Skript) |
| `0x8c0e2e68` `0x8c0e2ec4` | Bild-/Ringpuffer eines Modells spiegeln: je Ring die Randpunkte kopieren (?) |
| `0x8c047c34` `0x8c047d32` | Lebensleiste: Größe / Schalter setzen |
| `0x8c048576` | Leiste setzen (ohne Aufrufer) |
| `0x8c11ad18` `0x8c11ad5a` | Pausenmenü: Eintrag → Zeile (4/4/4/Rest) / Spalte |
| `0x8c11c5ae` | Dokumentliste: aufgeklappte Abschnitte schließen (?) |
| `0x8c04bd1c` `0x8c04bd28` `0x8c04bd4a` | Zieltextliste: Anzahl, Feld +0x10, Zeiger |
| `0x8c0e5e76` | zehn Schaltflächen einfärben (ohne Aufrufer) |

## Zeichnen

| Adresse | Aufgabe |
|---|---|
| `0x8c0923f0` | Material „ConstantColor“ anlegen |
| `0x8c090a82` `0x8c090c10` | Kamui-Szene: Puffer weiterzählen; Durchgang beenden |
| `0x8c071ac6` | Nebel-/Hintergrundfarbe, mit Nachtsichtbrille nur Grün. Port: Farbmaske in `kamui2.c` (1137) |
| `0x8c0cf988` `0x8c0cf9ae` | Treffereffekte `ParticleSystem\\Hit_Fx`: Ring aus 30 Objekten, nächstes / anlegen |
| `0x8c07e810` | Animationsliste: Eintrag setzen, sonst „IAnimationList too small“ |
| `0x8c0cde30` | Zustand 2 setzen |
| `0x8c0cddfe` | Randfarbe zur Zeitmessung (ohne Aufrufer) |
| `0x8c112ef4` | Texturfolge: Bildnummer modulo Anzahl |
| `0x8c070e90` | Texturübertragung: beide Warteschlangen abarbeiten |
| `0x8c07147c` `0x8c07154c` | Zeitmesser: starten / Wert |
| `0x8c0a019a` `0x8c0a029e` `0x8c01ffbc` `0x8c0a01e0` | Mikrosekundenuhr und Hüllen |
| `0x8c11d1cc` | Satz aus elf Werten füllen, beim Start für 0x8c230550 (?) |
| `0x8c0d92b0` | Geschoss: Verschiebung ins Objekt |

## Ton

| Adresse | Aufgabe |
|---|---|
| `0x8c053d58` `0x8c053e30` | Lautstärke / Reichweite nach Figur und Klangname (Tabelle 0x8c14b044, 6 Figuren) |
| `0x8c02e180` | Lautstärke 0..1 → Hardwarewert |
| `0x8c02e1bc` | mehrere Stimmen stoppen |
| `0x8c02e1e8` | Datei in den Tonspeicher laden |
| `0x8c03221a` | acSystemShutdown (ohne Aufrufer) |
| `0x8c0d28fc` `0x8c0d2944` | 16 Stimmen: Liste leeren / Platz für neue Stimme (niedrigste Priorität weicht) |
| `0x8c0d5dc0` | alle 16 Stimmen anhalten |
| `0x8c0d50fa` | Zeiger der Klanggruppe setzen |
| `0x8c0d5c0c` | Schalter 0x8c151d8c |
| `0x8c0d6cb8` `0x8c0d7938` | Klangsatz (0x5c): Feld +0x4a…, Zustand 10 setzen |
| `0x8c0d74cc` | Hülle (ohne Aufrufer) |
| `0x8c09f584` `0x8c09f648` | Musikblende: läuft sie / Auftrag 0x11 abschicken |
| `0x8c0af8e6` | acht Musikspuren nach Priorität und Alter ordnen (ohne Aufrufer) |

## Memory Card (VMU)

| Adresse | Aufgabe |
|---|---|
| `0x8c09c238` `0x8c09c2c4` `0x8c09c2dc` `0x8c09c3ee` `0x8c09c43c` `0x8c09c450` `0x8c09c700` `0x8c09cb7c` `0x8c09cb9e` `0x8c09cbb4` `0x8c09cbd2` | Hüllen des Spiels um 8c116…8c118…: anlegen, warten, Zustand, Spielstände lesen, Platz prüfen |
| `0x8c116c18` | Speicherplatz prüfen: Systemdatei und Spielstand, freie Blöcke |
| `0x8c116ea4` `0x8c118394` | ist die Karte belegt / bereit |
| `0x8c1173b8` `0x8c1173da` | auf das Ende warten / läuft ein Auftrag |
| `0x8c117572` `0x8c1176a0` `0x8c118184` | Rückrufe anmelden; Fortschritt; Karte eingesteckt |
| `0x8c1180a6` `0x8c118108` `0x8c1181e8` | CRC prüfen / eintragen / lesen |
| `0x8c118018` | Datei: stimmt das Datum mit dem gemerkten überein |
| `0x8c118150` | Karte abmelden |
| `0x8c118234` `0x8c118280` `0x8c1182cc` | Blöcke einer Datei; Dateigröße; Blockgröße |
| `0x8c118296` | buGetFileInfo |
| `0x8c1182e2` `0x8c118726` | freie Blöcke; reichen sie |
| `0x8c118302` `0x8c11831c` `0x8c11836c` | letzten Fehler lesen / setzen; buStat |
| `0x8c1184bc` | acht Spielstände einlesen (H_HUNTER.001…) |
| `0x8c118768` | Karte wählen, Systemdatei vorhanden? |
| `0x8c118bdc` `0x8c118c2a` | Zeile eines Spielstands zeichnen; Anzahl |
| `0x8c11785c` `0x8c117c78` | Spielstand schreiben / Klangdatei lesen (ohne Aufrufer) |

## Filme (Sofdec)

| Adresse | Aufgabe |
|---|---|
| `0x8c11e3a2` `0x8c11e410` `0x8c11e580` `0x8c11e9d2` `0x8c11eb32` `0x8c11ebac` `0x8c11ebe0` | Bildgröße 640×480, bis 16 Tonspuren, Texturen anlegen, öffnen, schließen, Spurzahl, Spur stoppen |
| `0x8c11ffa0` `0x8c11ffa6` | Sprungstücke zu 8c125422 / 8c125472 (Spielerobjekt anlegen / freigeben) |
| `0x8c11fcc6` `0x8c11fcde` `0x8c11fcf6` `0x8c11fd6e` `0x8c11fd86` `0x8c11fe5a` `0x8c11fe76` `0x8c11fe98` | virtuelle Aufrufe des Spielerobjekts (+0, +8, +0x10, +0x38, +0x40, +0x70, +0x78, +0x80) |

## Sonstiges

| Adresse | Aufgabe |
|---|---|
| `0x8c08ed34` | fragt 0x8c14dae0 ab (Rufer: Fehlerbildschirm 8c04ca44) (?) |

## Ähnlichkeit mit umgesetzten Funktionen (2022)

`tools/similar_functions.py` vergleicht jede Spielfunktion, die der Port nicht zitiert (837), mit den umgesetzten: Form (Befehlsdreier ohne Register und Versätze) und Daten (Konstanten, Globale, Strukturversätze, Gerufene).

- **139 sind nahezu Kopien** (Form ≥ 0,9, ab 12 Befehlen). Die nicht zum Skript-API gehörenden sind fast alle Helfer, die der Compiler je Modul neu erzeugt hat, zum Beispiel Winkel falten (8c0fa63a, 14-mal), auf einen Bereich begrenzen (8c0fa5dc, 18-mal; 8c0f2778), einen Wert heranführen (8c0e4190), Sinus und Kosinus (8c038f10). Ihre Wirkung hat der Port unter der Adresse der Schwester.
- Gleiche Form heißt nicht gleiche Wirkung: Bei den wirkungslosen API-Handlern stimmt nur das Abholen der Argumente überein (Datenähnlichkeit 0,05 bis 0,3).
- **Oberkörper der Gegnerklassen 1..6** (8c06ae24, 8c06d9fc, 8c0698bc, 8c05e8c8, 8c05faf8, 8c062a00): Schwestern von 8c067100 ohne WIGGLE. 1, 2 und 5 mischen die Zielclips über die Teile 0..34, 3 und 4 kennen nur den Überlagerungsclip (Teile 0..14), 6 hat gar keinen Clip. Port: 5 seit (1724), 1 und 2 seit (2022).
- **Klassentakte** 2, 3, 4, 6 (8c06e2f4, 8c069c40, 8c05ec4c, 8c062dec): kein `+0xbc`, also kein Zielen; Waffenart 0 (2, 3, 4); Trefferzucken jeden Takt gelöscht. Die Schicht `+0x248` (Clip `+0x24c`) steigt nur bei `+0x334` oder `+0x338`, und die setzt niemand: tot. Port: (2023).

Von Ghidra nie angelegt, jetzt benannt:

| Adresse | Aufgabe |
|---|---|
| `0x8c053cd0` | Takt von Spielmodus 21: Decal-Testmenü der Entwickler |
| `0x8c0ce1fc` | Discprüfung (`_syBtCheckDisc`, dann `_gdFsReinit`); auf dem PC ohne Gegenstück |

## Durchsicht der 422 nicht umgesetzten Funktionen mit umgesetztem Rufer (2023)

- **59** sind in Form und Daten gleich mit einer umgesetzten Funktion.
- **363** nach Beschreibung und Rufer sortiert. Der größte Teil ist Unterbau, den der PC ersetzt (Speicher, VMU, GD-ROM, Klangtreiber, Texturen, Debug), oder Rechenhilfe.
- Rund **65**, an denen Verhalten hängen kann, sind neu im ROM gelesen. **Lücken: 4**, alle in (2023) geschlossen. Die übrigen hat der Port unter anderem Namen, oder sie sind tot.

| Adresse | Befund |
|---|---|
| `0x8c0fdf52` (Rumpf), Klassentakte | Schmerzlaut hängt nur an der Klasse 0..2, nicht am Zuckclip; Klassen 1..6 zucken nicht; Klasse 0 spiegelt die Gangphase |
| `0x8c0fb6f0` 0x8c0fbd00 | eine gemeinsame Gangphase `ai+0x30`, im Stand 0,85 |
| `0x8c0f0f1c` | Ampeln beim Verkehrsstart: Richtung 0 grün, übrige rot |
| `0x8c05eda2` `0x8c061320` `0x8c063040` `0x8c069d96` `0x8c06bcd4` `0x8c06e574` | Cliptabelle je Bossklasse anlegen (8c0991b0) und Eintrag 0 setzen (8c0bdaac) |
| `0x8c11ffd4` | `_a64FileInit` |
| `0x8c0b6faa` | leere Funktion (Partikel) |
| `0x8c0cdd74` | Randzeichen und Zähler beim Warten auf die Disc |
| `0x8c0ccae0` | Partikel 3D + ausgerichtet; Port: `pfx_align3d()` |
