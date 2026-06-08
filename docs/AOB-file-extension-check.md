# .AOB Datei – Header-Analyse & Erkennung

## Was ist eine .AOB Datei?

**.AOB** steht für **Audio Object** – ein Format das ursprünglich von **DVD-Audio** kommt, aber auch auf manchen Dreamcast-Spielen vorkommt.

Auf einem Dreamcast-Spiel enthält eine `.AOB` Datei typischerweise:
- **Audiodaten** (Musik, Soundeffekte, Sprachausgabe)
- Manchmal in einem proprietären, komprimierten Format gepackt
- Kann auch Teil eines **Video-Streams** (FMV-Cutscenes) sein

---

## Magic Bytes – die ersten Bytes entscheiden alles

Öffne die Datei in einem Hex-Editor (z.B. **HxD**, **ImHex**, **wxHexEditor**) und schau dir die **ersten 4–16 Bytes** an.

---

## Audio-Header

| Format | Magic Bytes (Hex) | ASCII | Erkennungszeichen |
|---|---|---|---|
| **MP3** | `FF FB` / `FF F3` / `FF F2` | — | Erste 2 Bytes |
| **MP3 mit ID3** | `49 44 33` | `ID3` | ID3-Tag vorne |
| **WAV** | `52 49 46 46` | `RIFF` | + `57 41 56 45` = `WAVE` |
| **OGG Vorbis** | `4F 67 67 53` | `OggS` | Typisch für Spiele |
| **FLAC** | `66 4C 61 43` | `fLaC` | — |
| **AIFF** | `46 4F 52 4D` | `FORM` | + `41 49 46 46` = `AIFF` |
| **ADX (Sega!)** | `80 00` | — | Sega-eigenes Format, häufig auf Dreamcast |

> ⚠️ **ADX** ist das häufigste Audioformat auf Dreamcast-Spielen!

---

## Video-Header

| Format | Magic Bytes (Hex) | ASCII | Hinweis |
|---|---|---|---|
| **SFD (Sega Film)** | `46 49 4C 4D` | `FILM` | Dreamcast-typisches FMV-Format |
| **MPEG-1/2** | `00 00 01 BA` | — | Pack Start Code |
| **MPEG Video** | `00 00 01 B3` | — | Sequence Header |
| **AVI** | `52 49 46 46` | `RIFF` | + `41 56 49 20` = `AVI ` |
| **Sofdec** | `53 4F 46 44` | `SOFD` | Sega Sofdec Video, sehr häufig |

> ⚠️ **SFD / Sofdec** sind die häufigsten Videoformate auf dem Dreamcast!

---

## Binary / Tag-Stream-Header

| Format | Magic Bytes (Hex) | ASCII | Hinweis |
|---|---|---|---|
| **DVD-Audio AOB** | `00 00 01 BA` | — | MPEG Program Stream |
| **IFF Container** | `46 4F 52 4D` | `FORM` | Generischer Container |
| **Proprietär/unbekannt** | `00 00 00 xx` | — | Oft Spiel-spezifischer Header |
| **Nullbytes am Anfang** | `00 00 00 00` | — | Padding oder verschlüsselt |

---

## Praktische Vorgehensweise

**1. Hex-Editor öffnen und erste 16 Bytes notieren:**
```
Offset  00 01 02 03 04 05 06 07 08 09 0A 0B 0C 0D 0E 0F
00000000: 80 00 00 24 03 12 04 00 00 00 00 00 00 00 00 00
```

**2. Mit `file`-Befehl (Linux/Mac) prüfen:**
```bash
file deinedatei.aob
```

**3. Mit FFmpeg analysieren:**
```bash
ffprobe -v debug deinedatei.aob 2>&1 | head -50
```

**4. Mit Python schnell auslesen:**
```python
with open("datei.aob", "rb") as f:
    header = f.read(16)
    print(header.hex())
    print(header)
```

---

## Für Dreamcast gilt speziell

Die wahrscheinlichsten Formate sind:

| Priorität | Magic Bytes | Format | Typ |
|---|---|---|---|
| 1 | `80 00` | ADX Audio | Audio |
| 2 | `46 49 4C 4D` | SFD/FILM | Video |
| 3 | `53 4F 46 44` | Sofdec | Video |
| 4 | `00 00 01 BA` | MPEG Stream | Video/Audio |

---

## Tools zum Auslesen & Manipulieren

| Tool | Verwendung |
|---|---|
| **VGMToolbox** | Speziell für Spielaudio, erkennt viele Formate |
| **foobar2000** + Plugins | Kann viele Audio-Containerformate abspielen |
| **Audacity** | Raw-Import möglich (wenn Format bekannt) |
| **FFmpeg** | `ffmpeg -i datei.aob output.wav` versuchen |
| **HxD / ImHex** | Hex-Editor zum Header analysieren |

---

> 💡 **Tipp:** Wenn du die ersten 16 Bytes (als Hex) zeigst, lässt sich das Format genau bestimmen!