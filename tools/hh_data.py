"""Gemeinsame Datenpfade der Python-Werkzeuge (todo (1670)).

Quelle ist das Installationsverzeichnis aus `./headhunter --install`
(docs/features.md): `install/data/` (alle Dateien, Schluessel in ASCII-
Grossbuchstaben), `install/archives/cdN/<ARCHIV>.lst` (Inhaltslisten),
`install/discN/` (1ST_READ.BIN, IP.BIN, AUDIO64.DRV).  Ohne Installation
fallen alle Funktionen auf die alten Orte zurueck (`dump_v2/`, `assets/`).

    import hh_data
    hh_data.rom_path()          # .../install/disc1/1ST_READ.BIN
    hh_data.assets_root()       # .../install/assets_view  (wie assets/)
    hh_data.disc_archives(1)    # {'S22_GS', 'HERO', ...}
    for name, disc, entries in hh_data.iter_archives(1):
        for path, size, read in entries: data = read()

Die Ansicht `install/assets_view/<ARCHIV>/<Pfad ohne HEADHUNTER\\>` besteht
aus Symlinks nach `data/` und hat denselben Aufbau wie das fruehere
`assets/` (tools/unpack_ahf.py): 113 Archive, Archive beider Discs, bei
gleichem Namen gewinnt cd1 -- wie `src/vfs.c`.  Sie wird beim ersten Aufruf
gebaut und neu gebaut, wenn `install.txt` sich aendert.  Mods zaehlen hier
nicht: die Werkzeuge untersuchen die Originaldaten.
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)                 # pc_port/
_VIEW = 'assets_view'


def install_dir():
    """Installationsverzeichnis oder None.  $HH_INSTALL_DIR geht vor;
    HH_INSTALL=0 schaltet wie im Port auf die alten Pfade."""
    if os.environ.get('HH_INSTALL') == '0':
        return None
    cands = [os.environ.get('HH_INSTALL_DIR'),
             os.path.join(ROOT, 'install'), os.path.join(ROOT, '..', 'install')]
    for c in cands:
        if c and os.path.isfile(os.path.join(c, 'install.txt')):
            return os.path.realpath(c)
    return None


def _first_existing(paths):
    for p in paths:
        if os.path.exists(p):
            return p
    return None


def rom_path(disc=1, name='1ST_READ.BIN'):
    """Pfad einer Wurzeldatei der Disc (1ST_READ.BIN, IP.BIN, AUDIO64.DRV)."""
    inst = install_dir()
    if inst:
        p = os.path.join(inst, 'disc%d' % disc, name)
        if os.path.isfile(p):
            return p
    hh = os.path.dirname(ROOT)
    p = _first_existing([os.path.join(hh, 'dump_v2', 'cd%d' % disc, name),
                         os.path.join(hh, 'dump', 'cd%d' % disc, 'data', name)])
    return p or os.path.join(hh, 'dump_v2', 'cd%d' % disc, name)


def _upper_ascii(s):
    return ''.join(chr(ord(c) - 32) if 'a' <= c <= 'z' else c for c in s)


def data_key(path):
    """Archivpfad (HEADHUNTER\\X\\Y.PVR) -> Schluessel unter data/."""
    return _upper_ascii(path.replace('\\', '/'))


def _lst_files(inst, disc):
    d = os.path.join(inst, 'archives', 'cd%d' % disc)
    if not os.path.isdir(d):
        return []
    return sorted(os.path.join(d, f) for f in os.listdir(d) if f.endswith('.lst'))


def read_lst(lst):
    """-> Liste (index, size, path) in Archivreihenfolge; path mit '\\'."""
    out = []
    with open(lst, encoding='utf-8') as f:
        for line in f:
            if line.startswith('#'):
                continue
            i, sz, p = line.rstrip('\n').split(' ', 2)
            out.append((int(i), int(sz), p))
    return out


def disc_archives(disc=1):
    """Grossgeschriebene Archivnamen der Disc, oder None, wenn unbekannt."""
    inst = install_dir()
    if inst:
        names = {os.path.basename(p)[:-4].upper() for p in _lst_files(inst, disc)}
        if names:
            return names
    hh = os.path.dirname(ROOT)
    for d in (os.path.join(hh, 'dump_v2', 'cd%d' % disc, 'AHFDATA'),
              os.path.join(hh, 'dump', 'cd%d' % disc, 'data', 'AHFDATA')):
        if os.path.isdir(d):
            out = {os.path.splitext(f)[0].upper() for f in os.listdir(d)
                   if f.upper().endswith('.AHF')}
            if out:
                return out
    return None


def iter_archives(disc=1):
    """Je Archiv der Disc: (name, disc, [(path, size, read), ...]).
    read() liefert die Bytes des Eintrags.  Ohne Installation werden die
    .AHF-Dateien aus dump_v2 geparst."""
    inst = install_dir()
    if inst:
        for lst in _lst_files(inst, disc):
            name = os.path.basename(lst)[:-4]
            ents = []
            for _i, sz, p in read_lst(lst):
                full = os.path.join(inst, 'data', data_key(p))
                ents.append((p, sz, (lambda f=full: open(f, 'rb').read())))
            yield name, disc, ents
        return
    import struct
    hh = os.path.dirname(ROOT)
    d = _first_existing([os.path.join(hh, 'dump_v2', 'cd%d' % disc, 'AHFDATA'),
                         os.path.join(hh, 'dump', 'cd%d' % disc, 'data', 'AHFDATA')])
    if not d:
        return
    for f in sorted(os.listdir(d)):
        if not f.upper().endswith('.AHF'):
            continue
        raw = open(os.path.join(d, f), 'rb').read()
        if raw[:4] != b'AHFF':
            continue
        n = struct.unpack_from('<I', raw, 8)[0]
        o, ents = 16, []
        for _ in range(n):
            off, sz, _z = struct.unpack_from('<III', raw, o)
            o += 12
            e = raw.index(b'\0', o)
            p = raw[o:e].decode('latin-1')
            o = (e + 4) & ~3
            ents.append((p, sz, (lambda a=off, b=sz: raw[a:a + b])))
        name = os.path.splitext(f)[0]
        if name.upper().startswith('AHFDATA_'):
            name = name[8:]
        yield name, disc, ents


def _view_rel(path):
    p = path.replace('\\', '/')
    if _upper_ascii(p[:11]) == 'HEADHUNTER/':
        p = p[11:]
    return p


def _build_view(inst, view):
    """Symlinkbaum <view>/<ARCHIV>/<Pfad> -> data/<KEY>, wie vfs.c."""
    import shutil
    tmp = view + '.neu'
    if os.path.isdir(tmp):
        shutil.rmtree(tmp)
    seen, n = set(), 0
    for disc in (1, 2):
        for lst in _lst_files(inst, disc):
            arch = os.path.basename(lst)[:-4]
            if arch.upper() in seen:
                continue                        # cd1 gewinnt (vfs.c)
            seen.add(arch.upper())
            for _i, sz, p in read_lst(lst):
                if sz <= 0:
                    continue                    # wie unpack_ahf / vfs.c
                rel = os.path.join(arch, _view_rel(p))
                dst = os.path.join(tmp, rel)
                if os.path.lexists(dst):
                    continue
                os.makedirs(os.path.dirname(dst), exist_ok=True)
                target = os.path.join(inst, 'data', data_key(p))
                os.symlink(os.path.relpath(target, os.path.dirname(dst)), dst)
                n += 1
    if os.path.isdir(view):
        shutil.rmtree(view)
    os.rename(tmp, view)
    return n


def assets_root():
    """Wurzel des Baums <ARCHIV>/<Pfad> (frueher assets/)."""
    inst = install_dir()
    if not inst:
        return _first_existing([os.path.join(ROOT, 'assets'),
                                os.path.join(ROOT, '..', 'assets')]) or 'assets'
    view = os.path.join(inst, _VIEW)
    stamp = os.path.join(view, '.stempel')
    want = str(os.stat(os.path.join(inst, 'install.txt')).st_mtime_ns)
    have = open(stamp).read() if os.path.isfile(stamp) else None
    if have != want:
        n = _build_view(inst, view)
        with open(stamp, 'w') as f:
            f.write(want)
        print('[hh_data] Ansicht %s gebaut: %d Dateien' % (view, n), file=sys.stderr)
    return view


if __name__ == '__main__':
    print('installation :', install_dir())
    print('rom          :', rom_path())
    print('assets       :', assets_root())
    for d in (1, 2):
        a = disc_archives(d)
        print('cd%d          : %s Archive' % (d, len(a) if a else 'unbekannt'))
