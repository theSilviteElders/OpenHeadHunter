# Sega Dreamcast – Dateiformate, Header & Algorithmen

> Referenz für alle gängigen Dateiformate der Sega Dreamcast (1998–2007)

---

## 1. Disc-Image-Formate

### GDI – GD-ROM Image Descriptor
- **Extension:** `.gdi`
- **Typ:** Plaintext-Descriptor
- **Beschreibung:** Listet alle Tracks eines GD-ROM-Abbilds mit Pfaden zu den zugehörigen `.bin`- und `.raw`-Dateien.
- **Struktur:**
  ```
  Zeile 1:   Gesamtanzahl der Tracks (z. B. "20")
  Zeile 2+:  [Track-Nr] [Start-LBA] [Typ] [Sektorgröße] [Dateiname] [Offset]
  ```
- **Hinweis:** Alle GD-ROMs haben mindestens 3 Tracks:
  - Track 1 → CD-ROM-Datentrack (Low-Density, ISO9660)
  - Track 2 → Audiowarnung (Red Book)
  - Track 3+ → High-Density Spieldaten (1,2 GiB, nur mit spez. Hardware lesbar)

### BIN / RAW – Rohe Track-Daten
- **Extension:** `.bin`, `.raw`
- **Typ:** Binäre Rohdaten
- **Beschreibung:** Enthält die eigentlichen Sektordaten der Tracks; werden vom GDI-Deskriptor referenziert.
- **Sektorgröße:** 2048 Byte (Daten) oder 2352 Byte (Audio/Raw-Mode)

### CDI – DiscJuggler Image
- **Extension:** `.cdi`
- **Typ:** Proprietäres Disc-Image (DiscJuggler)
- **Beschreibung:** Alternatives Disc-Image-Format; enthält Header mit Track-Layout, häufig für MIL-CD-Homebrews genutzt.

---

## 2. Grafik- & Texturformate (PowerVR / CLX2)

### PVR – PowerVR Texture
- **Extension:** `.pvr`
- **Typ:** Binäre Textur
- **Hardware:** PowerVR2 (CLX2) GPU

#### Header-Struktur
```
Optional: GBIX-Block (16 Byte, wenn vorhanden)
  [0x00–0x03]  "GBIX"          – Magic (4 Byte)
  [0x04–0x07]  Länge           – i. d. R. 0x08
  [0x08–0x0F]  Global Index    – 64-Bit-Textur-ID

Pflicht: PVRT-Block
  [0x00–0x03]  "PVRT"          – Magic (4 Byte)
  [0x04–0x07]  Datengröße      – Byte (ohne diesen Header)
  [0x08]       Pixelformat     – Byte
  [0x09]       Datentyp        – Byte
  [0x0A–0x0B]  Breite          – 16-Bit (Vielfaches von 8 od. PoT)
  [0x0C–0x0D]  Höhe            – 16-Bit
```

#### Pixelformate (Byte 0x08)
| Wert | Format      |
|------|-------------|
| 0x00 | ARGB1555    |
| 0x01 | RGB565      |
| 0x02 | ARGB4444    |
| 0x03 | YUV422      |
| 0x04 | BUMP        |
| 0x05 | 4-BPP Palettiert |
| 0x06 | 8-BPP Palettiert |

#### Datentypen (Byte 0x09)
| Wert  | Typ                        |
|-------|----------------------------|
| 0x01  | Square Twiddled            |
| 0x02  | Square Twiddled + Mipmap   |
| 0x03  | VQ (Vector Quantization)   |
| 0x04  | VQ + Mipmap                |
| 0x05  | 8-BPP CLUT Twiddled        |
| 0x06  | 4-BPP CLUT Twiddled        |
| 0x09  | Rectangle                  |
| 0x0B  | Rectangular Stride         |
| 0x0D  | Rectangular Twiddled       |
| 0x10  | Small VQ                   |
| 0x11  | Small VQ + Mipmap          |

#### Algorithmen
- **Twiddling (Morton/Z-Order-Kurve):** Bits der X- und Y-Koordinaten werden interleaved; verbessert Textur-Cache-Kohärenz. Power-of-two-Dimensionen erforderlich.
- **VQ (Vector Quantization):** Verlustbehaftete Kompression; Textur wird in 2×2-Blöcke partitioniert und durch einen Codebuch-Eintrag (256 Einträge à 32 Byte) repräsentiert. Spart bis zu 6× Videospeicher.
- **Mipmap:** Vorgenerierte Skalierungen (½, ¼ … bis 1×1) direkt in der Datei gespeichert.

### PVM – PVR Multi-Texture Archive
- **Extension:** `.pvm`
- **Typ:** Archiv (Container für mehrere PVR-Texturen)
- **Header:**
  ```
  [0x00–0x03]  "PVMH"  – Magic
  [0x04–0x07]  Anzahl Einträge
  Danach:      Dateinamen-Tabelle + verkettete PVR-Blöcke
  ```

### PVP – PVR Palette
- **Extension:** `.pvp`
- **Typ:** Farbpalette (CLUT)
- **Beschreibung:** Enthält bis zu 256 Farben für palettierte PVR-Texturen; Formate: RGB565, ARGB1555, ARGB4444, ARGB8888.

### DTEX / DPAL – Homebrew-Texturformat (texconv)
- **Extension:** `.dtex`, `.dpal`
- **Header DPAL:**
  ```c
  char id[4];    // "DPAL"
  int numcolors; // Anzahl Farben
  // gefolgt von numcolors × uint32 ARGB8888-Werten
  ```

---

## 3. 3D-Modellformate (Ninja Engine)

### NJ – Ninja Chunk (binär)
- **Extension:** `.nj`
- **Typ:** Binäres 3D-Modell (SEGA Ninja-Engine)
- **Magic:** `"NJCM"` (Chunk Model) / `"NJTL"` (Texture List)
- **Struktur:** Chunk-basiert; jeder Chunk hat 4-Byte-ID + 4-Byte-Länge, gefolgt von Geometriedaten (Vertices, Normals, Polygone, Material-Infos).

### NJA – Ninja ASCII
- **Extension:** `.nja`
- **Typ:** Text-basiertes 3D-Modell (editierbar)
- **Beschreibung:** Menschenlesbares Äquivalent zu `.nj`; enthält NJCM- und NJTL-Blöcke als ASCII-Text; wurde mit dem offiziellen SEGA Ninja-SDK erzeugt.

### NJM – Ninja Motion (Animation)
- **Extension:** `.njm`
- **Typ:** Animationsdaten zur Ninja-Engine
- **Beschreibung:** Keyframe-Animationen für NJ-Modelle (Translation, Rotation, Scale je Node).

---

## 4. Audioformate

### ADX – CRI ADX Audio
- **Extension:** `.adx`
- **Typ:** Verlustbehaftetes Audio (Streaming)
- **Entwickler:** CRI Middleware
- **Header:**
  ```
  [0x00–0x01]  0x8000        – Magic Marker
  [0x02–0x03]  Daten-Offset  – Start der Audiodaten (Big-Endian)
  [0x04]       Encoding-Typ  – 0x03 = Standard ADX, 0x04 = Exponential Scaling
  [0x05]       Blockgröße    – Bytes pro Kanal pro Frame (typ. 18)
  [0x06]       Bits/Sample   – typ. 4
  [0x07]       Kanalanzahl
  [0x08–0x0B]  Samplerate    – Hz (Big-Endian uint32)
  [0x0C–0x0F]  Gesamt-Samples
  [0x10–0x11]  Highpass-Freq – Hz (typ. 500)
  [0x12]       Version
  [0x13]       Flags
  ```
- **Algorithmus:** ADPCM-Variante; 4 Bit/Sample, 18-Byte-Frames pro Kanal; kein psychoakustisches Modell; Loop-Pointer im Header ermöglicht nahtloses Loopen.

### AHX – CRI AHX (Sprachkompression)
- **Extension:** `.ahx`
- **Typ:** MPEG-2 Audio Layer 2-Variante (Mono, für Sprache optimiert)
- **Container:** Oft in AFS-Archiven gebündelt.

### AFS – CRI Audio File System
- **Extension:** `.afs`
- **Typ:** Archiv-Container (ähnlich Tarball)
- **Header:**
  ```
  [0x00–0x03]  "AFS\0"  – Magic
  [0x04–0x07]  Dateianzahl (uint32 LE)
  Danach:      Tabelle aus [Offset, Größe] je 8 Byte pro Datei
  ```

---

## 5. Executable & Boot-Formate

### 1ST_READ.BIN – Hauptprogramm
- **Extension:** `.bin`
- **Typ:** SH-4-Executable (unverschlüsselt oder scrambled)
- **Beschreibung:** Das Spiel-Binary; muss bei MIL-CD-Boots gescrambled sein (XOR-basiertes Scrambling-Verfahren gegen Boot-Exploits).

### IP.BIN – Initial Program / Boot-Sektor
- **Extension:** `.bin`
- **Typ:** 16-sektoriger Boot-Record (ISO9660 Volume Descriptor Bereich)
- **Struktur (Auszug):**
  ```
  [0x000–0x009]  "SEGA SEGAKATANA" – Hardware-ID
  [0x010–0x029]  Maker-ID
  [0x030–0x037]  Produktnummer
  [0x038–0x03F]  Produktversion
  [0x040–0x04F]  Releasedatum
  [0x050–0x05F]  Bootdateiname    – z. B. "1ST_READ.BIN"
  [0x060–0x06F]  Geräte-Info      – "GD-ROM"
  [0x070–0x07F]  Regionen         – "JUE" (Japan/US/Europa)
  [0x080–0x08F]  Peripherie-Flags
  ```

---

## 6. VMU-Formate (Visual Memory Unit)

### VMS – VMU Save Data
- **Extension:** `.vms`
- **Typ:** Spielstand oder VMU-Minispiel
- **Header (bei Minispielen):**
  ```
  [0x000–0x00F]  Beschreibung (ASCII, 16 Byte)
  [0x010–0x02F]  Kurzbeschreibung (32 Byte)
  [0x030–0x049]  Anwendungsname (16 Byte)
  [0x04A–0x04B]  Icon-Anzahl (uint16 LE)
  [0x04C–0x04D]  Animationsgeschwindigkeit (uint16 LE)
  [0x04E–0x04F]  Eyecatch-Typ
  [0x050–0x051]  CRC16-Prüfsumme
  [0x052–0x055]  Datengröße
  [0x056–0x05F]  Reserviert
  Danach:        Icon-Paletten (16 Farben ARGB1555) + Icon-Bitmap-Daten
  ```

### VMI – VMU Metadata / Descriptor
- **Extension:** `.vmi`
- **Typ:** Header-Deskriptor zu einer `.vms`-Datei
- **Größe:** 108 Byte (fest)
- **Struktur:**
  ```
  [0x00–0x0F]  Copyright-String
  [0x10–0x13]  Erstellungsdatum (BCD)
  [0x14–0x15]  VMI-Version (uint16 LE)
  [0x16–0x17]  Dateinummer
  [0x18–0x27]  Ressourcenname (VMS-Dateiname ohne Ext., 16 Byte)
  [0x28–0x3F]  Beschreibung (24 Byte)
  [0x40–0x43]  Kopier-URL (32 Byte)
  [0x44–0x45]  Dateimode-Flags
  [0x46–0x47]  Reserviert
  [0x48–0x49]  Dateityp (0x0000 = Daten, 0x0001 = Game)
  [0x4A–0x4B]  Icon-Anzahl
  [0x4C–0x4F]  Dateigröße der VMS
  ```

### DCI – Nexus/Dream Connector Image
- **Extension:** `.dci`
- **Typ:** Kombiniertes VMI+VMS-Image (ein einzelnes Datei-Binärarchiv)
- **Beschreibung:** Kapselt VMI-Header + VMS-Inhalt in einer Datei; kann in VMI/VMS konvertiert werden.

---

## 7. Archivformate

### AFS – CRI Archive File System
(siehe Audio-Sektion oben)

### PAK / DAT / BIN (spielspezifisch)
- Viele Spiele nutzen eigene, undokumentierte Container-Formate mit einfachen Datei-Tabellen (Offset + Größe); kein einheitlicher Standard.

---

## 8. Netzwerk / Sonstiges

### SFD – Sofdec Video
- **Extension:** `.sfd`
- **Typ:** MPEG-1/MPEG-2-Videostream mit interleaved ADX-Audio
- **Entwickler:** CRI Middleware
- **Beschreibung:** Multiplexed-Container; Video (MPEG-1 Layer) + Audio (ADX); wurde für Spielvideos auf der Dreamcast verwendet.

### MIL-CD – Music Interactive Live-CD
- **Typ:** Erweitertes Mixed-Mode-CD-Format (SEGA-proprietär)
- **Beschreibung:** Erlaubte Enhanced-Multimedia-Wiedergabe; enthielt Boot-Exploit-Sicherheitslücke, über die unsignierte Homebrew-Software gestartet werden konnte.

---

## Übersichtstabelle

| Format | Ext.       | Kategorie    | Magic / Signatur       | Kompression     |
|--------|------------|--------------|------------------------|-----------------|
| GDI    | `.gdi`     | Disc-Image   | Plaintext              | –               |
| BIN/RAW| `.bin/.raw`| Disc-Track   | –                      | –               |
| CDI    | `.cdi`     | Disc-Image   | Proprietär (DiscJuggler)| –              |
| PVR    | `.pvr`     | Textur       | `PVRT` / `GBIX`        | VQ (lossy)      |
| PVM    | `.pvm`     | Textur-Arch. | `PVMH`                 | –               |
| NJ     | `.nj`      | 3D-Modell    | `NJCM` / `NJTL`        | –               |
| NJA    | `.nja`     | 3D-Modell    | ASCII-Text             | –               |
| NJM    | `.njm`     | Animation    | –                      | –               |
| ADX    | `.adx`     | Audio        | `0x8000`               | ADPCM (4 bit)   |
| AHX    | `.ahx`     | Audio        | –                      | MPEG-2 Layer 2  |
| AFS    | `.afs`     | Archiv       | `AFS\0`                | –               |
| SFD    | `.sfd`     | Video        | MPEG-Header            | MPEG-1/2 + ADX  |
| 1ST_READ| `.bin`    | Executable   | SH-4-Code              | optional XOR    |
| IP.BIN | `.bin`     | Boot         | `SEGA SEGAKATANA`      | –               |
| VMS    | `.vms`     | VMU-Save     | Eigener Icon-Header    | –               |
| VMI    | `.vmi`     | VMU-Meta     | –                      | –               |
| DCI    | `.dci`     | VMU-Archive  | –                      | –               |

---

*Quellen: dreamcast.wiki, dcemulation.org, ikaruga.dashgl.com, fabiensanglard.net, Wikipedia (GD-ROM, ADX, VMU)*
