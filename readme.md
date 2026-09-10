# PC Port


```shell
make -j4 && ./headhunter
```

```shell
make -j$(nproc) && ./headhunter 2>&1
```

```shell
cd Headhunter/pc_port && mkdir build && cd build && cmake .. && make
```

## Werkzeuge

`make -j$(nproc)` baut neben `./headhunter` auch die Sichtgeräte. Die
brauchen kein laufendes Spiel — sie sehen sich je ein Stück der Daten an.

### `asset_debug` — die drei Asset-Familien in einem Fenster

```shell
./asset_debug                                        # Modus 0, Übersicht
./asset_debug --mode 1 --pick JACKHALFACTION         # gezielt eine Datei
./asset_debug --selftest                             # ohne Fenster, druckt Messwerte
```

In jedem Modus blättert `SPACE` vor und `BACKSPACE` zurück.

| Modus | Inhalt | Tasten |
|-------|--------|--------|
| 0 | Übersicht, lädt nichts | `0` `1` `2` `3` wechseln den Modus |
| 1 | Modell (`.AOB`) + Animation (`.AOA`/`.AIA`) | `A` Animation laden/anhalten · `←` `→` Clip wechseln · `L` Lichtquelle · `R` Kamera · Maus ziehen/Rad |
| 2 | Klang (`.ADP`), Wellenform + Abspielmarke | `R` nochmal abspielen |
| 3 | Film (`.4XM`), Bild und Ton | `W` Wiederholung an/aus (Vorgabe: an) · `R` von vorn |

Gelesen wird aus `assets/`; die Filme liegen nicht dort, sondern im
GD-ROM-Dateisystem (`…/MOVIES/*.4XM`) und werden über die konfigurierten
Archivwurzeln gefunden. Wiedergabe des Films über `ffmpeg` als Unterprozess —
zur Laufzeit müssen `ffmpeg` und `ffprobe` vorhanden sein, eine
Bauabhängigkeit entsteht daraus nicht. Ausführlich in `CLAUDE.md`, Herleitung
in `todo.md (597)`.

### Die übrigen

```shell
./aob_viewer "…/DATEI.AOB"          # eigenständiger AOB-Prüfer (eigener Parser)
./pvr_to_ppm "…/DATEI.PVR" out.ppm  # Textur mit dem Dekoder des Spiels ansehen
./aob_preview ARCHIV.AHF "OBJECT\FOO.AOB" /tmp/x   # ein Modell durch den SPIEL-Renderer
./adp_walk  VERZEICHNIS             # Korpusprobe .ADP
./aoa_walk  VERZEICHNIS             # Korpusprobe .AOA
./aob_walk  VERZEICHNIS             # Korpusprobe .AOB
./acm_walk  VERZEICHNIS             # Korpusprobe .ACM
./txt_walk  VERZEICHNIS             # Korpusprobe .TXT
```

`aob_viewer` und `asset_debug` benutzen den **eigenständigen** Leser unter
`sdk/external/aob_viewer/`, `aob_preview` dagegen den des Spiels — die
Doppelung ist Absicht: der eine beantwortet „was steht in der Datei", der
andere „was zeichnet das Spiel daraus".
