# recomp/ -- statischer SH-4->C-Recompiler als Referenz, und der Pruefstand (1210)

Kein Port. Der Recompiler macht ROM-Funktionen aus `1ST_READ.BIN` als C ausfuehrbar, damit die
handgeschriebene Portierung gegen das ROM **laufen** kann statt nur gelesen zu werden.
Eigenbau nach dem SH-4-Handbuch; kein Code aus anderen Recompilern oder Emulatoren
(Voldorium hat keine freie Lizenz, Flycast ist GPL -- beide nur als Vorbild der Methode).

```sh
make -C recomp bench                         # uebersetzen, bauen, alle Pruefungen
BENCH_BREAK=1 recomp/build/bench <rom>       # Kontrollarm: verfaelschter Port muss ANDERS zeigen
python3 recomp/sh4rec.py --rom <rom> --entries-file recomp/build/entries.txt \
        --extra recomp/extra_entries.txt --out x.c 8c0b6cc4 ...
```

| Datei | Inhalt |
|---|---|
| `sh4rec.py` | Dekodierer (rohe Opcodes), Funktionskoerper per Durchlauf, Aufrufziele rekursiv, Sprungtabellen (`mov.l @(r0,rX)` + `jmp`), Literale gefaltet, eine C-Funktion je ROM-Funktion |
| `sh4rt.h/.c` | CPU-Zustand, 16 MB RAM (0x0c/0x8c/0xac gefaltet), Dispatcher + Haken, FPU mit FPSCR.PR/SZ/FR/RM/DN zur Laufzeit |
| `extra_entries.txt` | Einspruenge, die Ghidra nicht kennt; der Dispatcher nennt fehlende mit Adresse |
| `bench/dcr_diff.cpp` | Gegenprobe der eigenen Uebersetzung am Interpreter von DreamcastRecompiled |
| `bench/bench.c` | Pruefstand: gleiche Zufallseingaben an ROM und Port, groesste Abweichung + Beispiel |

**Bekannte Naeherungen** (in `sh4rt.h` benannt): `fsca` per sin/cos statt Chiptabelle, `fsrra` exakt,
`fipr`/`ftrv` in double summiert.

**Zweite Meinung (1792):** `make -C recomp dcrdiff` (Funktionen des Pruefstands) und `dcrdiff-all`
(alle 4163 uebersetzbaren, rund 2 Minuten mit `DIFF_JOBS=13`) lassen dieselben ROM-Funktionen mit denselben Zufallswerten
durch den Interpreter von DreamcastRecompiled (MIT) laufen und vergleichen alle Register und 16 MB RAM.
Braucht einen Klon: `git clone https://github.com/Duw0ng/DreamcastRecompiled
.claude/work/ref/DreamcastRecompiled` (oder `DCR=<pfad>`); von dort ist nichts uebernommen, nur gelinkt.
`DIFF_BREAK=1` = Kontrollarm. Nach jeder Aenderung an `sh4rec.py`/`sh4rt.c` laufen lassen: Soll ist 0 ANDERS.
Gefunden und berichtigt: Haelftenreihenfolge von `fmov` mit SZ=1, `fmac` mit einer Rundung, `fcmp` mit denormalen
Werten. Beide Seiten naehern `fsca`/`fipr`/`ftrv` gleich an; dazu sagt der Vergleich nichts.

**Modell:** `rts` = C-`return`; Verzoegerungsschlitz nach dem Erfassen von Bedingung/Ziel/PR;
`bra` auf einen anderen Einsprung = Endaufruf; unbekannte `jmp`/`braf`-Ziele ueber ein `switch`
der Koerperadressen, sonst Dispatcher.

## ROM-Formatleser auf echten Dateien (1215)

Zwei Haken in `bench/bench.c` machen die Leser des Spiels lauffaehig: `FUN_8c0a2388` (fread des
Spiels) liest aus einem Host-Puffer, `FUN_8c09bf34` (Zuteiler) teilt aus RAM ab 0x8c900000 zu.
Die Port-Seite schreibt ihr Parse-Ergebnis per Umgebungsvariable aus dem laufenden Spiel
(`HH_TL_DUMP=<datei>`, mit dem Nutzdatenversatz in der Datei); der Pruefstand laesst den ROM-Leser
ab demselben Versatz ueber dieselben Bytes laufen und vergleicht.

```sh
HH_TL_DUMP=$PWD/.claude/work/tl_dump.txt ./headhunter ... --ahf-index 61   # (und 57: FACTORYAREA)
recomp/build/bench <rom> assets .claude/work/tl_dump.txt
```
Kontrollarm: `BENCH_BREAK=1` verschiebt den Leseversatz um 4 Byte.

**Lichter (1216):** `HH_LGTS_DUMP=<datei>` im Spiel (Archive 10, 11, 61), dann
`recomp/build/bench <rom> assets <tl_dump> <lgts_dump>`. Felder ohne bekannten Satzversatz
werden ueber den WERT gesucht (jede Treffstelle zaehlt, die Stelle aller Lichter gewinnt), danach
prueft ein strenger Durchgang alle Lichter inklusive Nullen. `FUN_8c04ca44` (Fehlermeldung des
Spiels) ist ein Haken, der per `longjmp` aus dem Leser springt und die ROM-Meldung zeigt.
Sprungtabellen: neben `mov.l @(r0,rX)`+`jmp` jetzt auch `mova T,r0`+`mov.w @(r0,rX),rN`+`braf rN`.
