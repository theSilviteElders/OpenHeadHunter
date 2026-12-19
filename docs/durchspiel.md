# Durchspiel-Liste Disc 1

Maßstab für „vollständig“: jedes cd1-Level in Spielreihenfolge **startet**, ist **lösbar**, und der **Übergang** zum nächsten klappt. Die Liste wird laufend gepflegt; der Fortschritt ist der Anteil der Zeilen mit drei Haken.

Stand 2026-11-26, kopflose Vorprüfung (`.claude/work/durchspiel.sh`: 90 s je Archiv, offscreen, 60-Hz-Schritt, ohne FMV, Jack untätig).

- **Start ✔** heißt: kein Absturz, Skript geladen, kein Stapelunterlauf, Heldentakt bzw. Szene läuft.
- **Untätig 90 s:** „Tod“ heißt, Jack starb in 90 s, ohne dass jemand die Steuerung berührt hat. Das kann im Original genauso sein; im Zweifel gemeinsam prüfen.
- **Lösbar** und die meisten **Übergänge** brauchen echtes Spielen, also gemeinsame Sitzungen (oder spätere kopflose Wegproben).
- **Reihenfolge:** aus den Levelwechseln der Skripte (API[229]/[232]) abgeleitet. Bei den Mall-Teilen und den Motorradstrecken ist sie nur grob, weil die Skripte dort mehrere Ausgänge haben.

| Nr | Index | Archiv | Art | Start | Untätig 90 s | Ausgänge laut Skript | Übergang | Lösbar |
|---:|---:|---|---|:---:|:---:|---|---|---|
| 1 | 49 | S01_04_MOVIE | zu Fuß (mit Szenen) | ✔ | – | S05_LAB (Zone 1) | ✔ kopflos: Zone 1 → S05_LAB | offen |
| 2 | 11 | S05_LAB | zu Fuß | ✔ | – | S06_13_MOVIE | ✔ kopflos: Tür DOOR_LAB_KUK → S06_13_MOVIE; ✔ gespielt 2026-11-28 | ✔ gespielt 2026-11-28 (4 Tode, 37 Treffer gegen Jack) |
| 3 | 50 | S06_13_MOVIE | Film/Szene | ✔ | – | ANGELA_F1 | ✔ kopflos; ✔ gespielt 2026-11-28 | ✔ gespielt 2026-11-28 |
| 4 | 10 | ANGELA_F1 | zu Fuß | ✔ | – | S14_AP_OUT, S36_AP_OUT | ✔ kopflos: Kartenschloss → S14_AP_OUT; ✔ gespielt 2026-11-28 (Aufzug → SCENE18 → S14_AP_OUT) | ✔ gespielt 2026-11-28 nach (1413) Schlüsselkarte, (1414) Türachse |
| 5 | 51 | S14_AP_OUT | Motorrad (Ankunft) | ✔ | – | S14_FA (Starttor API[516]) | ✔ kopflos: Tor Zone 161 → S14_FA | offen |
| 6 | 52 | S14_FA | Motorrad | ✔ | – | LEILA_Office, S14_AP_OUT (Tor) | ✔ kopflos: Tor Zone 161/163 → S14_AP_OUT; LEILA erst mit Punkteziel | offen |
| 7 | 32 | LEILA_OFFICE | Büro (Hub) | ✔ | – | S14/21/26/31/36/47_FA, VrMenu | ✔ kopflos: Black_Guardian/Dispenser → S21_FA, ActionObject → S14_FA, VrMenu | offen |
| 8 | 54 | S21_FA | Motorrad | ✔ | – | S21_AP_OUT, S22_GS, S27_HQ_1, LEILA_Office | ✔ kopflos: Zone 105 → S22_GS, Zone 104 → S27_HQ_1 (Halt + Knopf) | offen |
| 9 | 53 | S21_AP_OUT | Motorrad (Ankunft) | ✔ | – | S21_FA | ✔ kopflos: Tor Zone 161 → S21_FA | offen |
| 10 | 12 | S22_GS | zu Fuß | ✔ | Tod (Bild ≈ 3710, ≈ 62 s, mit Feuertakt (1525); vgl. (1399)) | S23_MOVIE | ✔ kopflos (1439): Amco-Keycard (ITEM 6, Objekt 425) in Zone 203 aufheben, Meldung bestätigen → S23_MOVIE → S26_FA | offen |
| 11 | 55 | S23_MOVIE | Film/Szene | ✔ | – | S26_FA | ✔ kopflos | ✔ Film ohne Spielteil, Übergang kopflos bestätigt (2026-12-03) |
| 12 | 57 | S26_FA | Motorrad | ✔ | – | S26_AP_OUT, S27_HQ_1, LEILA_Office | ✔ kopflos: Zone 104 → S27_HQ_1 | offen |
| 13 | 56 | S26_AP_OUT | Motorrad (Ankunft) | ✔ | – | S26_FA | ✔ kopflos: Tor Zone 161 → S26_FA | offen |
| 14 | 13 | S27_HQ_1 | zu Fuß | ✔ | – | S27_HQ_2/3, S21_FA | ✔ kopflos: Aufzug (Objekt 319) → S27_HQ_2, nur mit Flagge (96,12) | offen |
| 15 | 14 | S27_HQ_2 | zu Fuß | ✔ | – | S27_HQ_1/3 | ✔ kopflos: Aufzug (Objekt 407) → S27_HQ_1 (runter) / S27_HQ_3 (hoch) | offen |
| 16 | 15 | S27_HQ_3 | zu Fuß | ✔ | – | S28_30_HQ_4, S27_HQ_1/2 | ✔ kopflos: Tür 15 → S28_30_HQ_4 | offen |
| 17 | 16 | S28_30_HQ_4 | zu Fuß | ✔ | – | S31_FA | ✔ kopflos: Tür 254 (Tür-Nr. 1) → S31_FA, nur mit Flagge (96,16) | offen |
| 18 | 59 | S31_FA | Motorrad | ✔ | – | S31_AP_OUT, LEILA_Office | ✔ kopflos: Tor Zone 161/163 → S31_AP_OUT; LEILA erst mit Punkteziel | offen |
| 19 | 58 | S31_AP_OUT | Motorrad (Ankunft) | ✔ | – | S31_FA | ✔ kopflos: Tor Zone 161 → S31_FA | offen |
| 20 | 62 | S36_FA | Motorrad | ✔ | – | S36_AP_OUT, S37_39_MALL_SEWER, ANGELA_F1, LEILA_Office | ✔ kopflos: Tor Zone 161/163 → S36_AP_OUT | offen |
| 21 | 60 | S36_AP_OUT | Motorrad (Ankunft) | ✔ | – | S36_BA, ANGELA_F1 | ✔ kopflos: Zone 100 → ANGELA_F1 | offen |
| 22 | 61 | S36_BA | Motorrad | ✔ | – | S37_39_MALL_SEWER | ✔ kopflos: Zone 253 → MALL_SEWER (nur mit Flagge 134:0) | offen |
| 23 | 20 | S37_39_MALL_SEWER | zu Fuß | ✔ | – | MALL_GAR, MALL_BAS(_B) | ✔ kopflos (1440): Leiter DYNO 1 (Objekt 419, Blick 270°) → MALL_GAR; Leiter DYNO 4 (Objekt 422) mit (96,19) → MALL_BAS, mit (96,19)+(96,32) → MALL_BAS_B | offen |
| 24 | 19 | S37_39_MALL_GAR | zu Fuß | ✔ | – | MALL_SEWER, MALL_STAIRS | ✔ kopflos (1440): Gullydeckel DYNO 6 (Objekt 666) → MALL_SEWER; Tür E3_MALLGAR_DOOR_02 (Objekt 653) mit (96,24) → MALL_STAIRS | offen |
| 25 | 23 | S37_39_MALL_STAIRS | zu Fuß | ✔ | – | MALL_MF, MALL_BAS(_B), MALL_GAR, MALL_SF(_B) | ✔ kopflos: Türen 02/03/04 → MALL_MF/BAS/GAR | offen |
| 26 | 17 | S37_39_MALL_MF | zu Fuß | ✔ | Tod (Bild 512: seit (1533) durch Gun_Attack-Hiebe der zwei Wachen auf 80/108, vorher MP5-Feuer). Auch der Übergang aus MALL_STAIRS (Tür 02, Objekt 167) setzt Jack auf (3863, 931, 20526), 37 neben einer MP5-Wache; die Wachen schießen ab Bild 532. Live prüfen. | MALL_SHOP, MALL_STAIRS(_B), MALL_BAS | ✔ kopflos: Tür 06 → MALL_STAIRS | offen |
| 27 | 22 | S37_39_MALL_SHOP | zu Fuß | ✔ | Tod (Bild 3090 ≈ 52 s, seit (1510)–(1512)) | MALL_MF, MALL_MUSIC, MALL_SF(_B) | ✔ kopflos: Tür 05 → MALL_MF | offen |
| 28 | 64 | S37_39_MALL_MUSIC | zu Fuß | ✔ | – | MALL_SHOP | ✔ kopflos: Tür 01 → MALL_SHOP | offen |
| 29 | 21 | S37_39_MALL_SF | zu Fuß | ✔ | – | MALL_SHOP, MALL_STAIRS(_B) | ✔ kopflos: Türen 20/21 → MALL_SHOP, Tür 01 → MALL_STAIRS | offen |
| 30 | 18 | S37_39_MALL_BAS | zu Fuß | ✔ | Tod | MALL_SEWER(_B), MALL_STAIRS(_B) | ✔ kopflos: Tür 05 → MALL_STAIRS | offen |
| 31 | 63 | S37_39_MALL_BAS_B | zu Fuß | ✔ | – | MALL_SEWER(_B), MALL_STAIRS(_B) | ✔ kopflos: Tür 05 → MALL_STAIRS | offen |
| 32 | 65 | S37_39_MALL_SEWER_B | zu Fuß | ✔ | – | SXX_MALL_SEWER, MALL_BAS(_B), MALL_GAR | ✔ kopflos: Zone 100 → SXX_MALL_SEWER | offen |
| 33 | 66 | S37_39_MALL_SF_B | zu Fuß | ✔ | – | MALL_SHOP, MALL_STAIRS(_B) | ✔ kopflos: Tür 21 → MALL_SHOP, Tür 01 → MALL_STAIRS_B | offen |
| 34 | 67 | S37_39_MALL_STAIRS_B | zu Fuß | ✔ | – | MALL_SF_B, MALL_MF, … | ✔ kopflos: Türen 02/03 → MALL_MF/BAS_B | offen |
| 35 | 80 | SXX_MALL_SEWER | zu Fuß | ✔ | – | S41_46_BANK | ✔ kopflos (1441): ActionObject (Objekt 349, (4950, 85, 30044)) benutzen → S41_46_BANK | offen |
| 36 | 24 | S41_46_BANK | zu Fuß | ✔ | – | S47_BA | ✔ kopflos (1441): ActionObject (Objekt 634, (−5320, 817, 220)) → BANKHACK fehlerfrei gespielt (`HH_BANKHACK_AUTO=play`) → S47_BA | offen |
| 37 | 69 | S47_BA | Motorrad | ✔ | – | S47_AP_OUT, LEILA_Office | ✔ kopflos: Tor Zone 161 → S47_AP_OUT, Zone 151/171 → S47_FA | offen |
| 38 | 68 | S47_AP_OUT | Motorrad (Ankunft) | ✔ | – | S47_FA | ✔ kopflos: Tor Zone 161 → S47_FA | offen |
| 39 | 25 | S47_FA | Motorrad | ✔ | – | S48_HQ_1, S47_AP_OUT, LEILA_Office | ✔ kopflos: Zone 104 → S48_HQ_1 (nur mit Flagge 134:13) | offen |
| 40 | 26 | S48_HQ_1 | zu Fuß | ✔ | – | S48_HQ_4 | ✔ kopflos (1441): DYNO 8 ActionObject (Objekt 210, Blick 180°) mit (96,35) → S48_HQ_4; die Flagge setzt DYNO 7 E3_HQ_1_Spak nach Ja/Nein (API[470]) | offen |
| 41 | 29 | S48_HQ_4 | zu Fuß | ✔ | Tod (Bild 879 ≈ 15 s, Feuertakt (1525); Wachen mit Profil 1,0 feuern schnell) | S48_HQ_3 | ✔ kopflos: Tür 02 → S48_HQ_3 | offen |
| 42 | 28 | S48_HQ_3 | zu Fuß | ✔ | – | S48_HQ_2, S48_HQ_4, S50_51_MOVIE | ✔ kopflos: Aufzug (Objekt 566) → S48_HQ_2, nur mit Flagge (96,36) | offen |
| 43 | 27 | S48_HQ_2 | zu Fuß | ✔ | – | S48_HQ_3 | ✔ kopflos (1443): Aufzugsschalter DYNO 4 (Objekt 972) mit (96,36), Stockwerksmenü Antwort 3 (`HH_IMODE_KEYS="....u....u....c"`) → S48_HQ_3; A20 ist die DYNO-Kennung, kein Spielstand | offen |
| 44 | 70 | S50_51_MOVIE | Film/Szene | ✔ | – | S52_FA | ✔ kopflos (≈ 165 s) | ✔ Film ohne Spielteil, Übergang kopflos bestätigt (2026-12-03) |
| 45 | 78 | S52_FA | Motorrad | ✔ | – | S52_BOMB_SEWER_1/4/5/6 | ✔ kopflos: Zone 251 → Bomb_Sewer_1 (Schritt 1) | offen |
| 46 | 30 | S52_BOMB_SEWER_1 | zu Fuß | ✔ | – | S52_FA | ✔ kopflos: ActionObject → S52_FA | offen |
| 47 | 72 | S52_BA | Motorrad | ✔ | – | S52_BOMB_SEWER_1/2/3 | ✔ kopflos: Tor Zone 161 → S52_AP_OUT, Zone 151/171 → S52_FA | offen |
| 48 | 73 | S52_BOMB_SEWER_2 | zu Fuß | ✔ | – | S52_BA | ✔ kopflos: ActionObject → S52_BA | offen |
| 49 | 74 | S52_BOMB_SEWER_3 | zu Fuß | ✔ | – | S52_BA | ✔ kopflos: ActionObject → S52_BA | offen |
| 50 | 75 | S52_BOMB_SEWER_4 | zu Fuß | ✔ | – | S52_FA | ✔ kopflos: Zone 10 → S52_FA | offen |
| 51 | 76 | S52_BOMB_SEWER_5 | zu Fuß | ✔ | – | S52_FA | ✔ kopflos: ActionObject → S52_FA | offen |
| 52 | 77 | S52_BOMB_SEWER_6 | zu Fuß | ✔ | – | S65_MOVIE, S52_FA | ✔ kopflos (1444): Bombenkiste DYNO 2 (Objekt 115) benutzen, mit laufender Bombenkette (Flagge (188,0), Werte 4/5 = Zeitgeber, 6 = 5) → S65_MOVIE | offen |
| 53 | 71 | S52_AP_OUT | Motorrad (Ankunft) | ✔ | – | S52_FA | ✔ kopflos: Tor Zone 161 → S52_FA | offen |
| 54 | 79 | S65_MOVIE | Film/Szene | ✔ | – | Disc-Ende (API[596]) | ✔ Disc-Ende (1395) | ✔ Film ohne Spielteil, Übergang kopflos bestätigt (2026-12-03) |

## Lizenztests (über LEILA_OFFICE / VR-Menü)

| Index | Archiv | Start | Untätig 90 s | Lösbar |
|---:|---|:---:|:---:|---|
| 33 | LICENCE_A01 | ✔ | – | offen |
| 34 | LICENCE_A02 | ✔ | – | offen |
| 35 | LICENCE_A03 | ✔ | – | offen |
| 36 | LICENCE_A04 | ✔ | – | offen |
| 37 | LICENCE_AA01 | ✔ | – | offen |
| 38 | LICENCE_AA02 | ✔ | – | offen |
| 39 | LICENCE_AA03 | ✔ | – | offen |
| 40 | LICENCE_AA04 | ✔ | – | offen |
| 41 | LICENCE_B01 | ✔ | – | offen |
| 42 | LICENCE_B02 | ✔ | – | offen |
| 43 | LICENCE_B03 | ✔ | – | offen |
| 44 | LICENCE_B04 | ✔ | – | offen |
| 45 | LICENCE_C01 | ✔ | – | C1 live gefahren (gemeinsam.md) |
| 46 | LICENCE_C02 | ✔ | – | offen |
| 47 | LICENCE_C03 | ✔ | – | offen |
| 48 | LICENCE_C04 | ✔ | – | offen |

## Keine eigenen Level

7 BEACHAREA, 8 FACTORYAREA, 9 RACE (gemeinsame Gebiete der Motorradstrecken), 31 5060HZ (Menü). Index 7 starb untätig und ging ins Hauptmenü; als eigenes Level aber nicht spielbar.

## Kopflose Wegproben (todo (1403)–(1410))

- **Zonen** (`HH_ZONE_GOTO`): Jack direkt in jede Ereignis-9-Zone der Fußlevel, 137 Proben. Ausgänge über Zonen sind selten: S01_04 Zone 1, MALL_SEWER_B Zone 100.
- **Türen, Aufzüge, Schalter** (`HH_USE_GOTO`): Jack vor jedes benutzbare Objekt, dann E; 258 Proben, Gegner aus.
  - 26 Ausgänge bestätigt, in der Tabelle oben eingetragen.
  - 45-mal fand die Geste vom Standplatz kein Ziel; diese Objekte sind ungeprüft, nicht durchgefallen.
- **37 Tode**, alle „kein GBSP-Boden“: Der Standplatz der Probe lag über einem Schacht oder Aufzug. Stichprobe S27_HQ_2 Objekt 418: Jack fiel schon vor dem Tastendruck. Das ist ein Artefakt der Probe.
- **(1405) Wiederholung** der 103 offenen Fälle mit acht Richtungen (statischer Boden nahe der Objekthöhe, freie Sicht): keine Tode mehr, 37-mal „kein Standplatz“ (Objekt im Aufzugsschacht), neuer Ausgang S27_HQ_3 Tür 15 → S28_30_HQ_4. In S22 greift die Geste erst nach der Eingangsszene (Probe ab Bild 3950): 10 von 13 Türen getroffen, kein Ausgang, wie erwartet (S22 endet über S23_MOVIE).
- **(1406) Motorradstrecken** (`HH_ZONE_GOTO` + `HH_BIKE_TEST=10` Dauerbremse + `HH_CONFIRM_FROM` Bestätigen im Wechsel): Die Ausgänge sind Ereignis-9-Zonen; die meisten verlangen Tempo < 0,1 (API[212]) und Taste 2 (API[92]) nach dem Hinweissymbol (API[346]). 7 Ausgänge bestätigt (Tabelle). Nicht ausgelöst, wie vom Skript verlangt:
  - **Zone 106 → LEILA_Office** (S14/21/26/31/36/47_FA): nur bei erreichtem Punkteziel (API[109]); also erst nach gefahrenem Rennen.
  - **S52-Bomben** (API[455] = Schritt): FA 251/254/253/250 → Sewer 1/4/5/6 bei Schritt 1/4/5/6, BA 252/253 → Sewer 2/3 bei Schritt 2/3. Kopflos ist der Schritt 0 bzw. 1, darum ging nur Sewer 1. Den Schritt tragen API[458]/[459] über die Levelwechsel (nummerierte Flaggen 4–6, Tor (0xbc,0)); die Kette ist nur durchgespielt prüfbar.
  - **Flaggen:** S47_FA Zone 104 braucht (134,13), S36_BA Zone 253 braucht (134,0); mit `HH_CONDFLAG` gesetzt wechseln beide.
  - **Zone 103 → *_AP_OUT** (S21/26/31/36/47_FA, S47_BA) und **Zone 3 → *_FA** (S21/26/47/52_AP_OUT): Diese Zonen gibt es in den Triggerbäumen nicht (FactoryArea 41 Zonen, F_HILLS 15 Zonen; auch kein Blatt ohne bestätigten Punkt, `HH_ZONE_LIST_RAW=1`). Ereignis 9 hat nur diesen einen Erzeuger (`tools/asb_event_catalog.py`: ROM 1, ASB 0, PPF 0), die Zweige sind also tot. **(1407)** Der echte Weg zwischen Flughafen und FA ist das **Starttor** (API[518] → API[516] mit Szenenname): Zone 161 in *_AP_OUT, Zone 161/163 in *_FA.
- **(1407) Starttore:** Zwei Port-Fehler verhinderten die Probe. (1) Der GBSP-Wächterknoten `count-1` war kein leeres Blatt, der Radprofil-Abstieg lief im Kreis und das Spiel fror ein. (2) Der Szenenname kommt aus einer Skriptvariable und verlor beim STORE die obere Zeigerhälfte. Nach beiden Korrekturen alle 79 Torproben (37, Abbruch wegen Speichermangel, ein `headhunter` belegt ≈ 4,6 GB; Rest mit 3 parallel). Gewechselt: S14/S21/S26/S31_AP_OUT Zone 161 → *_FA; S14/S21/S26/S47_FA Zone 161 und 163 → *_AP_OUT. Die Zonen 151/153/155/171/174/181 (Rennen 150/151/170/171/216) öffnen kopflos nichts. Dazu S31/S36/S52_FA 161/163 → *_AP_OUT, S36/S47/S52_AP_OUT 161 → *_FA, S36/S47/S52_BA 161 → *_AP_OUT und 151/171 → *_FA.
  - **Dritter Port-Fehler:** Nach der Ankunft in S31/S36/S47_FA fiel Jack ins Leere und das Spiel ging ins Hauptmenü. Das FA-Archiv hat kein eigenes .ASW; der Levelwechsel ließ F_HILLS samt GBSP-Boden des Flughafens stehen, und API[56] hielt die Welt für geladen. Jetzt wird ein .ASW, das nicht im aktuellen Archiv liegt, ersetzt (`HH_ASW_STALE_OLD=1` = alt). Nach der Korrektur kommen alle sechs Fälle ohne Tod an.
- **(1409) Fußlevel-Nachlese:** S52_BOMB_SEWER_4 Zone 10 → S52_FA wechselt sofort (die Zonenprobe (1403) hatte den Fall in der Jobliste, aber kein Ergebnis abgelegt). S28_30_HQ_4: Ausgang ist Ereignis 15 an Tür-Nr. 1 (Objekt 254) und braucht Flagge (96,16). Dabei gefunden: Der Held war dort das übernommene Modell Jack_Wet mit 2 Clips, ohne Türanimation, und daneben stand ein zweiter Jack (Bilder `hq4_wet_1409_alt.png` / `_neu.png`).
- **(1410) Aufzüge** (`HH_USE_GOTO` + `HH_IMODE_KEYS="....u....c"` bzw. `d`): Das Stockwerksmenü (API[472], „Go to which floor?“) liest die Taste über interaction_mode, nicht über API[92]; `HH_IMODE_KEYS` bedient es. S27_HQ_2 → HQ_1/HQ_3 ohne Bedingung; S27_HQ_1 → HQ_2 mit (96,12); S48_HQ_3 → S48_HQ_2 mit (96,36). S48_HQ_2: **berichtigt (1441)/(1443)** – A20 ist die DYNO-Kennung des benutzten Objekts; Schalter DYNO 4/10 mit (96,36) öffnen das Menü, Antwort 3 → S48_HQ_3.
- **(1410) Die 8 offenen Level und was ihr Ausgang laut Skript verlangt** (`.claude/work/exit_cond.py`):
  - S22_GS → S23_MOVIE: Ereignis 6 mit ITEM 6 (Amco-Keycard) in Zone 203, Flagge (96,8) frei (S22_GS_AS.ASB @1699..1788); kopflos bestätigt (1439).
  - S37_39_MALL_GAR → MALL_SEWER (DYNO 6, Zustand A36) / → MALL_STAIRS (Tür 4, Flagge (96,24)); die Geste fand dort keinen Kandidaten.
  - S37_39_MALL_SEWER → GAR / BAS (Ereignis 15, Tür 1; BAS mit (96,32)). Mit (96,32) fand die Geste an 6 von 7 Objekten vom Standplatz aus kein Ziel (−1); ungeprüft, nicht durchgefallen.
  - SXX_MALL_SEWER → S41_46_BANK (Ereignis 6, DYNO-Vergleich).
  - S41_46_BANK → S47_BA: BANKHACK-Rätsel gelöst (A28 == 2, (988)).
  - S48_HQ_1 → S48_HQ_4: Tür 8 mit Flagge (96,35); mit Flagge 7 von 8 Objekten „Ziel −1“.
  - S48_HQ_2 → S48_HQ_3: Aufzug, Zustand A20 == 10.
  - S52_BOMB_SEWER_6 → S65_MOVIE: Bombenrätsel (API[454], Ereignis 6 Arg 1 == 2); → S52_FA über Tür DYNO 0.
- **Nicht geprüft:** Ausgänge, die an Bedingungen hängen (Ziel erfüllt, Schlüssel, Flagge). Eine Tür ohne Wechsel ist also kein Fehler.

## Zusammenfassung der Vorprüfung

- **Start:** 70 von 70 ✔ (kein einziger Absturz; Fehlermeldungen in 19/20 waren Fehlalarme: „Terrorist“ enthält „error“).
- **Untätig gestorben:** 18 S37_39_MALL_BAS, 29 S48_HQ_4 (in 90 s), außerdem 12 S22_GS nach ≈ 57 s Spielzeit, schon in der Eingangsszene (todo (1399)/(1400)).
- **Übergang kopflos bestätigt:** seit (1444) alle 54 Level in Spielreihenfolge. Die Vorprüfung selbst schaffte 46 (Filmszenen 50, 55, 70, Disc-Ende 79 und die Wegproben); (1439)–(1444) ergänzten die übrigen 8. 49 wechselt nur, wenn Jack Zone 1 betritt (Ereignis 9 → Zeitgeber → Ereignis 0 → S05_LAB).
- **Lösbar:** noch keine Zeile geprüft. Für Samstag: mit den ersten Leveln in Spielreihenfolge anfangen (S01_04 → S05_LAB → ANGELA_F1 → S14 …).
