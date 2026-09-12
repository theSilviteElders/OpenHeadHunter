#!/usr/bin/env python3
"""stale_refusals.py -- Absagen suchen, die ein inzwischen GEBAUTES Teilsystem nennen.

todo.md (559)/(560). Das wiederkehrende Muster dieses Projekts: ein Handler
in `asb_api.c` bekommt die Absage „no such system exists on this port", das
Teilsystem wird spaeter gebaut, und die Absage bleibt stehen. `API[291]` hat
so 64 Aufrufstellen lang als inert gegolten, obwohl `src/map_hud.c` seine
Tabelle woertlich fuehrt -- samt der drei DC-Adressen.

Der Rueckweg wird hier mechanisch: fuer jeden INERTEN Handler, dessen
Kommentar eine „gibt es hier nicht"-Absage enthaelt, nachsehen, ob ein Modul
unter `src/` dazu passt -- ueber den Dateinamen ODER ueber ein Stichwort.
Die Stichwortkarte ist noetig, weil die Absagen in Prosa stehen: `API[590]`
sagt „no mini-boss/spider subsystem", das Modul heisst `spider_pool.c`.

Ein Treffer ist ein VERDACHT, kein Befund. Die Absage kann aus einem anderen
Grund weiter gelten -- gemessen an den zehn Treffern von (560):

    API[291]  map_hud       WIRKLICH VERALTET -> verdrahtet (559)
    API[ 51]  object_type   gilt: die EMPFANGENDE Haelfte fehlt wirklich
    API[432]  acm_play      gilt anders: die Arbeit macht API[433] mit
    API[590]  spider_pool   gilt: die Begegnung liegt nur auf cd2

Also: drei von vier Treffern waren keine Fundstellen. Das Werkzeug grenzt
ein, es entscheidet nicht.

Aufruf:  python3 tools/stale_refusals.py [--all]
         (`--all` zeigt auch Handler ohne Modultreffer)
"""
import glob
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
API_C = os.path.join(ROOT, 'src', 'asb_api.c')

# Prosa der Absagen -> Modul, das es inzwischen gibt. Der Dateinamens-Treffer
# allein reicht nicht: die Absagen beschreiben das Teilsystem, sie nennen es
# nicht beim Modulnamen.
KEYWORDS = [
    (r'spider|mini-boss',                 'spider_pool'),
    (r'shadow[- ]volume|modifier volume', 'shadow_volume'),
    (r'\bmap\b|minimap|map-tab',          'map_hud'),
    (r'pedestrian|crowd',                 'ped_path'),
    (r'traffic',                          'traffic'),
    (r'rigid[- ]body',                    'rigid_body'),
    (r'screen[- ]fade|fade system',       'screen_fade'),
    (r'radar',                            'hud_radar'),
    (r'grid[- ]placement|push[- ]grid',   'push_grid'),
    (r'door table|door registry',         'agd_loader'),
    (r'cutscene',                         'acm_play'),
    (r'sound[- ]emitter',                 'positional_audio'),
    (r'searchlight',                      'searchlight'),
    (r'projectile',                       'projectile'),
    (r'mine[- ]pool',                     'mine_pool'),
    (r'puzzle',                           'seq_puzzle'),
    (r'inventory|resource ui',            'inventory'),
    (r'indicator',                        'indicator'),
    (r'licence|license',                  'licence'),
    (r'document',                         'document_db'),
    (r'glow|lightmap',                    'glow_pool'),
    (r'\bfog\b',                          'lighting'),
    # (626): zwei Absagen, die keinen Modulnamen trugen und deshalb hier
    # durchfielen -- "object-transform system" (object.c dreht seit der
    # ROM-Drehung) und "enemy-roster system" (API[173] legt seit 2026-08-24
    # Objekte an, die Liste heisst g_enemy_spawns in asb_api.c).
    (r'transform',                        'object'),
    (r'enemy[- ]roster|enemy[- ]record|enemy[- ]table', 'level_spawns'),
    (r'hud[- ]gauge|hud system|\bhud\b', 'hud_gauge'),
    (r'menu',                             'pause_menu'),
    (r'objective',                        'objectives'),
    (r'head[- ]tracking|dynamic head',    'object'),
]

REFUSAL = re.compile(
    r"(no such [^.]{0,60}exists on this port"
    # (631): "No radar HUD exists on this port" fiel durch, weil das Hauptwort
    # nicht in der Liste stand -- jetzt jedes "no ... exists on this port".
    r"|no [a-z/ +-]{0,50}exists on this port"
    r"|isn't modeled on this port|not modeled on this port"
    r"|dieser Port hat kein|kein[a-z]* [^.]{0,40}(?:auf diesem Port|in diesem Port))",
    re.I)

# Was Balken 3 als "tut etwas" zaehlt -- dieselbe Regel wie progress_bars.py:
# alles ausser reinem pop/push/void.
INERT_BODY = re.compile(
    r'^\s*(?:asb_pop_\w+\s*\([^;]*\);|asb_push_\w+\s*\(\s*s\s*,\s*[-0-9.f]+\s*\);'
    r'|\(void\)\s*s\s*;|for\s*\([^)]*\)\s*asb_pop_\w+\([^;]*\);|\{|\}|)\s*$')


def handlers():
    src = open(API_C, encoding='utf-8', errors='replace').read()
    pat = re.compile(r'^static void api_(\d+)\(asb_script_t \*s\)(.*?)(?=^static void api_\d|\Z)',
                     re.S | re.M)
    for m in pat.finditer(src):
        idx = int(m.group(1))
        region = m.group(2)
        body = re.sub(r'/\*.*?\*/', '', region, flags=re.S)
        end = re.search(r'^\}', body, re.M)
        body = body[:end.start()] if end else body
        yield idx, region, body


def is_inert(body):
    for line in body.split('\n'):
        if not INERT_BODY.match(line):
            return False
    return True


def main():
    show_all = '--all' in sys.argv
    modules = {os.path.basename(f)[:-2] for f in glob.glob(os.path.join(ROOT, 'src', '*.c'))}
    rows = []
    for idx, region, body in handlers():
        m = REFUSAL.search(region)
        if not m or not is_inert(body):
            continue
        named = sorted({mo for mo in modules if len(mo) > 5 and mo in region})
        for rx, mod in KEYWORDS:
            if mod in modules and re.search(rx, m.group(0), re.I):
                if mod not in named:
                    named.append(mod)
        # Ein bereits ausgesprochener `INERT:`-Grund heisst: geprueft.
        checked = 'INERT:' in region
        # Der Absagetext geht ueber Zeilen und Kommentarsterne -- ohne das
        # Glaetten zerfaellt die Tabelle genau bei den langen Faellen.
        txt = re.sub(r'\s*\n\s*\*?\s*', ' ', m.group(0)).strip()
        rows.append((idx, named, checked, txt[:56]))

    hit = [r for r in rows if r[1]]
    print('%d inerte Handler mit einer "gibt es hier nicht"-Absage; '
          '%d davon nennen ein gebautes Modul' % (len(rows), len(hit)))
    print()
    print('%-9s %-9s %-28s %s' % ('API', 'geprueft', 'passendes Modul', 'Absage'))
    for idx, named, checked, txt in (rows if show_all else hit):
        print('API[%3d]  %-9s %-28s %s'
              % (idx, 'ja' if checked else '--', ','.join(named) or '-', txt))
    return 0


if __name__ == '__main__':
    sys.exit(main())
