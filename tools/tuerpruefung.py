#!/usr/bin/env python3
"""tuerpruefung.py <Ausgabeordner> [Disc 1|2] [Teil] [Teile] -- faehrt die echten
Leveluebergaenge der Skripte ab und haelt Jacks Ort gegen die verlangte Lage.

Quelle: alle Paare API[234] (Eingangslage) + API[229] (Levelwechsel) mit festen
Werten.  Jeder Uebergang bekommt 50 Bilder; gemeldet wird, was mehr als 60
Einheiten, 260 in der Hoehe oder 25 Grad danebenliegt.  SEK=<s> je Lauf
(Vorgabe 50), CORES (Vorgabe 14,15).  Stumm, ohne Fenster, eigener
Spielstandordner; headhunter.cfg wird nur gelesen.  Siehe todo (1921)."""
import glob, os, re, subprocess, sys

if len(sys.argv) < 2: sys.exit(__doc__)
os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
P = os.path.abspath(sys.argv[1]); disc = int(sys.argv[2]) if len(sys.argv) > 2 else 1
teil = int(sys.argv[3]) if len(sys.argv) > 3 else 0; teile = int(sys.argv[4]) if len(sys.argv) > 4 else 3
os.makedirs(P + '/saves', exist_ok=True)
LAST = ['taskset', '-c', os.environ.get('CORES', '14,15'), 'nice', '-n', '19']

def sammeln():
    S = {}
    for p in glob.glob('install/assets_view/*/SCRIPT/*.ASB'): S.setdefault(os.path.basename(p)[:-4].upper(), p)
    out = []
    for k in sorted(S):
        if not k.startswith(('S', 'LEILA', 'ANGELA')): continue
        o = subprocess.run(LAST + [sys.executable, 'tools/inspect_asb.py', S[k]], capture_output=True, text=True, errors='replace').stdout.split('\n')
        st = {int(m[1]): m[2] for l in o for m in [re.search(r"d2\+(\d+)\s*: '([^']*)'", l)] if m}
        for i, l in enumerate(o):
            if not re.search(r'CALL_API +234 ', l) or i + 2 >= len(o) or not re.search(r'CALL_API +229 ', o[i + 2]): continue
            if not all('PUSH' in x for x in o[i - 5:i]): continue
            v = [re.search(r'; (\S+)', x)[1] for x in o[i - 5:i]]; m = re.search(r'ADDR_B +\S+ +; (\d+)', o[i + 1])
            if m and st.get(int(m[1])): out.append(' '.join([k, st[int(m[1])].upper()] + v))
    return out

liste = P + '/tueren.txt'
if not os.path.exists(liste): open(liste, 'w').write('\n'.join(sammeln()) + '\n')
da = {f[:-4].upper() for f in os.listdir(f'install/archives/cd{disc}')}
seen, L = set(), []
for l in open(liste):
    q, z, cam, x, y, zz, g = l.split()
    if z not in da or (disc == 2 and not z.startswith(('SXX', 'S8', 'S69'))) or z in ('S52_FA', 'S92_MOVIE') or 'BOMB' in z: continue
    if (z, x, y, zz) in seen: continue
    seen.add((z, x, y, zz)); L.append((z, float(x), float(y), float(zz), float(g), cam, q))
T = L[teil::teile]
cfg = open('headhunter.cfg').read()
for k, v in (('window_width', 320), ('window_height', 240), ('vsync', 0), ('max_fps', 60)): cfg = re.sub(rf'(?m)^{k}=.*', f'{k}={v}', cfg)
open(P + '/tuer.cfg', 'w').write(cfg)
env = dict(os.environ, SDL_VIDEODRIVER='offscreen', ALSOFT_DRIVERS='null', SDL_AUDIODRIVER='dummy', HH_FMV='0', HH_SAVE_DIR=P + '/saves',
           HH_FIXED_DT='60', HH_GOD='1', HH_HERO_POS_EVERY='20', HH_LEVEL_CHANGE=';'.join(f'50:{t[0]}@{t[1]:g},{t[2]:g},{t[3]:g},{t[4]:g},{t[5]}' for t in T))
log = f'{P}/tuer_{disc}_{teil}.log'
with open(log, 'w') as f:
    subprocess.run(LAST + ['timeout', os.environ.get('SEK', '50'), './headhunter', '--config', P + '/tuer.cfg', '--scene', '1', '--ahf-index',
                    '70' if disc == 2 else '13', '--discs', str(disc), '--gamepad', '0'], stdout=f, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL, env=env)
i = tot = bad = k = 0; soll = None
for l in open(log, errors='replace'):
    m = re.search(r"level change: '.*?' -> '(\w+)'", l)
    if m:
        soll = None; k = 0
        if i < len(T) and T[i][0] == m[1].upper(): soll = T[i]; i += 1
        continue
    m = re.search(r'\[hero\] Bild \d+: \((-?\d+), (-?\d+), (-?\d+)\) Gier (-?\d+)', l)
    if m and soll:
        k += 1
        if k != 2: continue
        x, y, z, g = (int(m[j]) for j in range(1, 5)); tot += 1
        d = ((x - soll[1]) ** 2 + (z - soll[3]) ** 2) ** .5; dg = (g - soll[4] + 180) % 360 - 180
        if d > 60 or abs(y - soll[2]) > 260 or abs(dg) > 25:
            bad += 1; print(f'  {soll[6]} -> {soll[0]}: Soll ({soll[1]:.0f}, {soll[2]:.0f}, {soll[3]:.0f}) {soll[4]:.0f}, Ist ({x}, {y}, {z}) {g}: Abstand {d:.0f}, Drehung {dg:.0f}')
print(f'Disc {disc}, Teil {teil} von {teile}: {len(T)} Uebergaenge, {i} erreicht, {tot} geprueft, {bad} abweichend')
