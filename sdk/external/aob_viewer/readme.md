# AOB Viewer

Standalone OpenGL 3.3 model viewer for Headhunter `.AOB` files.

## Build

From `pc_port/`:
```sh
make aob_viewer        # only the viewer
make                   # headhunter + aob_viewer
```

## Usage

```sh
./aob_viewer <path/to/file.AOB>

# Examples
./aob_viewer dump/analyse/JACK.AOB
./aob_viewer dump/analyse/JACKHALFACTION.AOB
```

## Controls

| Input | Action |
|-------|--------|
| Left-drag | Orbit camera |
| Right-drag | Pan up/down |
| Scroll | Zoom |
| W | Toggle wireframe overlay |
| R | Reset camera |
| ESC / Q | Quit |

## Supported AOB variants

- No-header (raw tag stream at byte 0)
- Standard `DOWM` header + entry table
- `DOWMAP01.PVR` header + 363-entry offset table
