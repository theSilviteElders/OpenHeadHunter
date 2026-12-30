# Zuordnung der SDK- und Laufzeitfunktionen (CD 1, ab 0x8c120000)

Stand 2026-12-30, todo (2022). `tools/count_functions.py` nannte hier 644 von 1545 Funktionen unbekannt. Drei Quellen lösen das auf:

1. **Linkerkarte** `docs/sdk_linkmap.csv` aus `tools/sdk_linkmap.py`: Das Spiel ist mit dem **Katana SDK R10.1** gelinkt. Die Baustempel im ROM (Audio64 May 16 2000 17:18:37, Shinobi Mar 02 2000 14:42:43, kamui2 Oct 25 1999 14:51:45, ADXT Mar 07 2000 19:35:16) stimmen sekundengenau mit den Bibliotheken `Lib/Mwerks/*.elf.lib` überein. Die Namen sind deshalb abgelesen, nicht geraten: jede Sektion wird byteweise im ROM gesucht, die Relokationen nennen die nächsten Namen. Spalte `proof`: `reloc` = von einer anderen Stelle aus bestätigt, `bytes` = nur über die Bytes. Mehrere Namen mit `|` sind doppelt gelinkte Hüllen (`asin` und `asinf` sind Byte für Byte gleich).
2. **Lokale Funktionen** (`static`) in einer erkannten Sektion haben im ELF kein Symbol. Die Karte nennt Objekt und Versatz (`kind` = `local`).
3. **Der Rest** gehört zu keiner SDK-Bibliothek und ist unten von Hand gelesen.

Weicht ein Ghidra-Name (`FID_conflict`, `r11.lib…`) von der Karte ab, gilt die Karte. Beispiele: 0x8c17c080 ist `_kmyIsEnabledASyncCopy`, nicht `_kmyGetCurrentDisplayMode`; 0x8c121672 `_acDspInstallOutputMixer`, nicht `_acDspInstallProgram`; 0x8c1760f2 `_LSC_FsClose`, nicht `_gdFsClose`.

## Zu kurz für die Bytesuche

| Adresse | Aufgabe |
|---|---|
| `0x8c124110` | `_abs` (sh4nlfzn, abs.obj; steht in der Linkreihenfolge vor `_acos`) |
| `0x8c15a860` | `_kmEndStrip` (kamui2, `return 0`; zwischen `_kmChangeStrip…` und `_kmSetVertex`) |
| `0x8c1583d0` `0x8c1583d8` | Modul an-/abmelden (`_ovMdlEntryTbl` / `_ovMdlDeleteTbl`) |
| `0x8c12d448` | Sprungstück zu `free` (8c016b4a) |
| `0x8c1583e0` | Startcode: bss löschen, Daten aus dem ROM-Bereich umkopieren |

## Filmspieler für `.4XM`

Eine zugekaufte C++-Bibliothek, kein Teil des SDK. Der Port braucht sie nicht: `src/fmv_player.c` lässt ffmpeg dekodieren, dessen `4xm.c` denselben Aufbau hat (rechts die Entsprechung, soweit es eine gibt).

Virtuelle Tabelle bei 0x8c1582a0, 32 Einträge zu {Zeiger, this-Versatz}. Spielerobjekt: `+0x20` RIFF-Leser, `+0x1c` Spurliste, `+0x78` Bildnummer, `+0xa0` Bildrate.

### Spieler (GD-ROM-Klasse und Basisklasse)

| Adresse | Aufgabe |
|---|---|
| `0x8c124c28` `0x8c124c58` `0x8c124c6e` `0x8c124c96` `0x8c124cba` | GD-ROM-Klasse: Felder, Konstruktor, Destruktoren |
| `0x8c124ccc` | Datei öffnen: Ringpuffer, erstes Lesen, `RIFF 4XMV` und `LIST MOVI` suchen |
| `0x8c124f1c` | Datei schließen, Puffer frei |
| `0x8c124fa0` | zurück an den Anfang: neu lesen, wartende Teilbilder verwerfen |
| `0x8c12519c` | Zeit und Zähler nullen, dann 8c127580 |
| `0x8c1251c8` | Laufzeit in Sekunden (`_syTmrGetCount`) |
| `0x8c12521c` | nachladen: Ringpuffer mit `_gdFsReqRd32` auffüllen |
| `0x8c12538c` | nächstes Bild, danach bei Bedarf nachladen |
| `0x8c1253cc` | Textur übertragen (Cache schreiben, `_kmLoadTexturePart`) |
| `0x8c125422` `0x8c125472` | Spielerobjekt anlegen / freigeben |
| `0x8c126f9a` `0x8c126fc0` `0x8c126fd2` `0x8c12703e` | Basisklasse: Felder, Konstruktor, Destruktoren |
| `0x8c127050` | `HNFO`-Block lesen (`std_`, Bildrate) |
| `0x8c127152` | Bildspur `VTRK` anlegen (Größe, zwei Bildpuffer) |
| `0x8c1272d8` | Tonspur `STRK` anlegen |
| `0x8c127446` | Liste `TRK_`: je Eintrag Bild- oder Tonspur |
| `0x8c1274b0` | Kopf `HEAD` lesen: `HNFO` und `TRK_` (ffmpeg `fourxm_read_header`) |
| `0x8c127580` | Zähler und Statistik nullen |
| `0x8c1275c0` | öffnen aus dem Speicher statt von der Disc |
| `0x8c1276a4` | alles freigeben |
| `0x8c12771c` `0x8c12772a` `0x8c127766` `0x8c1279a0` | Kopfsatz; Spuren einer Art zählen; Spur nach Nummer; Spur nach Kennung |
| `0x8c1277ae` `0x8c1277f0` `0x8c12780a` | Angaben einer Spur |
| `0x8c127824` `0x8c12788e` | Bild weiterzählen; ist das nächste Bild fällig? |
| `0x8c127926` `0x8c127960` `0x8c127976` | Spur an / aus / Zustand |
| `0x8c1279f4` | Schlüsselbild `ifrm`: Vorspann per Huffman, dann Makroblöcke (ffmpeg `decode_i_frame`) |
| `0x8c127aec` | Differenzbild, danach Bildpuffer tauschen |
| `0x8c127b50` | Tonblock in den Spurpuffer dekodieren |
| `0x8c127c08` | Teilbild `cfrm` sammeln und nach dem letzten Teil dekodieren (ffmpeg `cfrm`) |
| `0x8c127d80` | ein Bild (`FRAM`) abarbeiten: `ifrm`, `pfrm`, `cfrm`, `snd_` (ffmpeg `fourxm_read_packet`) |
| `0x8c128058` `0x8c12816c` | Bild ausgeben; Ton abholen |
| `0x8c128158` `0x8c1281f8` `0x8c12838e` `0x8c12886e` | einfache Leser |
| `0x8c1281fe` `0x8c128318` | Statistik; Pause ein/aus mit Zeitausgleich |

### RIFF-Leser und Liste

| Adresse | Aufgabe |
|---|---|
| `0x8c1283cc` `0x8c1283f4` `0x8c12841a` `0x8c12842a` | Konstruktor, Destruktor, Puffer setzen, schließen |
| `0x8c128448` `0x8c1284c0` | aus dem Ringpuffer lesen / überspringen |
| `0x8c12850e` | Blockkopf lesen (`LIST` und `RIFF` mit Unterart) |
| `0x8c12858c` `0x8c1287ba` | Art und Länge des Blocks |
| `0x8c128590` `0x8c12861c` | in den Block hinein / hinaus |
| `0x8c1286e2` `0x8c128786` | nächster Block; Block einer Art suchen |
| `0x8c1287be` `0x8c128844` | Daten zusammenhängend holen (Kopie nur beim Umbruch) / freigeben |
| `0x8c1283a6` `0x8c12d44e` `0x8c12d45a` `0x8c12d484` `0x8c12d6a0` `0x8c12d78e` | Feldliste zu 20 Byte: anhängen, anlegen, freigeben, vergrößern, suchen, enthalten? |

### Spuren

| Adresse | Aufgabe |
|---|---|
| `0x8c129544` `0x8c129564` `0x8c1295c8` | Spur-Basisklasse |
| `0x8c1295f0` `0x8c12961c` `0x8c129688` `0x8c1296ac` `0x8c129538` | Bildspur: Konstruktor, Destruktoren, Kopfsatz |
| `0x8c1296d4` `0x8c129704` `0x8c129744` `0x8c129768` `0x8c12953e` | Tonspur: Konstruktor, Destruktoren, Kopfsatz |

### Ton (ADPCM)

| Adresse | Aufgabe |
|---|---|
| `0x8c129ce0` `0x8c129d9c` | Dekodierer anlegen (0 = roh, 1 = 4 Bit, 2 = 2 Bit) / freigeben |
| `0x8c129920` `0x8c129bcc` | Tabellen 89×16 und 89×4 rechnen |
| `0x8c129894` `0x8c129b48` | 4-Bit- und 2-Bit-ADPCM, Schrittweite 0..88 |
| `0x8c12a2da` | Block dekodieren, ein oder zwei Kanäle |

### Bild

| Adresse | Aufgabe |
|---|---|
| `0x8c12bc5c` | umgekehrte DCT 8×8 (ffmpeg `idct`) |
| `0x8c12b02c` `0x8c12b614` | YUV 4:2:0 nach RGB565 / RGB888 je Makroblock (ffmpeg `idct_put`; 8c12b614 ohne Aufrufer) |
| `0x8c12c7cc` | ein Makroblock 16×16: Koeffizienten, Zickzack, sechs DCT (ffmpeg `decode_i_mb`) |
| `0x8c12cc24` | Koeffizienten lesen (ffmpeg `decode_i_block`) |
| `0x8c12ca0c` `0x8c12ca6a` `0x8c12cac0` `0x8c12cb16` | Bitleser: anfangen, n Bits, ausrichten, Vorzeichen ergänzen (ffmpeg `get_xbits`) |
| `0x8c12cf9e` `0x8c12d02e` `0x8c12d112` | Huffman: Häufigkeiten lesen, Baum bauen, Codes vergeben (ffmpeg `read_huffman_tables`) |
| `0x8c12d240` `0x8c12d284` `0x8c12d3a8` | Huffman: Bit, Zeichen, ganzer Vorspann |
| `0x8c12d8a8` | Bewegungsvektoren nach Abstand sortieren, 256 auswählen (ffmpeg `init_mv`) |
| `0x8c12da00` | Differenzbild einrichten (ffmpeg `decode_p_frame`) |
| `0x8c1855c0` `0x8c185602` | Assembler: Einsprung mit eigenem Stapel; Schleife über die Blöcke |
| `0x8c1853d8` | Block 16×16 als Einstieg in die Teilung |
| `0x8c1850b0` `0x8c184d4c` `0x8c184a04` `0x8c184bb8` `0x8c184804` `0x8c184334` `0x8c184464` `0x8c1845bc` `0x8c1846f8` `0x8c1840c4` `0x8c184194` `0x8c18426c` `0x8c183d40` `0x8c183dd8` `0x8c183f00` `0x8c183f98` | Block kopieren, eine Routine je Blockform (ffmpeg `decode_p_block`): Bit für Bit teilen (waagerecht oder senkrecht) oder mit Bewegungsvektor kopieren; große rufen die nächstkleineren |
