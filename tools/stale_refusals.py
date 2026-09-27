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
import json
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


def load_corpus_call_counts():
    """(750) docs/api_corpus_calls.md, von tools/api_corpus_calls.py --write.
    (None, None), wenn die Datei fehlt -- die Spalten bleiben dann leer.

    (759) Die Datei traegt ZWEI JSON-Bloecke: erst alle Aufrufe, dann die auf
    cd1 erreichbaren. Der zweite ist der wichtigere: `assets/` enthaelt beide
    Platten, der Katalog des Spiels nur die erste, und ein Eintrag, den nur
    cd2-Skripte rufen, ist hier keine Arbeit. Ein alter Bestand ohne den
    zweiten Block bleibt lesbar -- dann fehlt nur die Spalte."""
    try:
        txt = open(os.path.join(ROOT, 'docs', 'api_corpus_calls.md'),
                   encoding='utf-8').read()
    except OSError:
        return None, None
    blocks = re.findall(r"```json\s*(\{.*?\})\s*```", txt, re.S)
    if not blocks:
        return None, None
    def parse(b):
        try:
            return json.loads(b)
        except ValueError:
            return None
    return parse(blocks[0]), (parse(blocks[1]) if len(blocks) > 1 else None)


def main():
    show_all = '--all' in sys.argv
    modules = {os.path.basename(f)[:-2] for f in glob.glob(os.path.join(ROOT, 'src', '*.c'))}
    # (750) `main` ist ein gewoehnliches englisches Wort ("the main loop") und
    # trifft als Modulname nur Rauschen. Das ist eine benannte Ausnahme, keine
    # Laengenregel -- die hatte `bike`, `music` und `paths` mitgenommen.
    modules -= {'main'}
    rows = []
    for idx, region, body in handlers():
        # (750) ERST GLAETTEN, dann suchen. Zwei der vier Muster arbeiten mit
        # Zeichenklassen (`no [a-z/ +-]{0,50}exists on this port`), und die
        # brechen an jedem Zeilenumbruch samt Kommentarstern. `API[513]`
        # (65 Aufrufe) schreibt "No\n * bike/vehicle system exists on this
        # port" und fiel deshalb still durch -- waehrend `API[51]` mit
        # demselben Satzbau durchkam, weil SEIN Muster `[^.]` benutzt, das
        # auch Umbrueche frisst. Das Glaetten stand schon in der Datei, nur
        # zehn Zeilen zu spaet: es wurde erst fuer die ANZEIGE gemacht.
        flat = re.sub(r'\s*\n\s*\*?\s*', ' ', region)
        m = REFUSAL.search(flat)
        if not m or not is_inert(body):
            continue
        # (750) Frueher: `len(mo) > 5 and mo in region`. Die Laengengrenze
        # sollte Fehltreffer kurzer Namen verhindern und hat dafuer VIER
        # Module ganz unsichtbar gemacht -- `bike`, `main`, `music`, `paths`.
        # `API[513]` (65 Aufrufe) sagt woertlich "No bike/vehicle system
        # exists on this port", und `src/bike.c` gibt es seit (700): die
        # Zeile stand da und wurde nie gezeigt. Statt der Laenge jetzt eine
        # Wortgrenze -- damit trifft `bike` und `bikes` nicht `bikelike`.
        named = sorted({mo for mo in modules
                        if re.search(r'\b%s\b' % re.escape(mo), flat)})
        for rx, mod in KEYWORDS:
            if mod in modules and re.search(rx, m.group(0), re.I):
                if mod not in named:
                    named.append(mod)
        # Ein bereits ausgesprochener `INERT:`-Grund heisst: geprueft.
        checked = 'INERT:' in flat
        # Der Absagetext geht ueber Zeilen und Kommentarsterne -- ohne das
        # Glaetten zerfaellt die Tabelle genau bei den langen Faellen.
        txt = m.group(0).strip()
        rows.append((idx, named, checked, txt[:52]))

    # (750) Die NACHFRAGE dazu. Eine veraltete Absage auf einem Eintrag, den
    # kein Skript ruft, ist keine Arbeit -- erst die Aufrufzahl macht aus der
    # Liste eine Rangfolge. Zahlen aus docs/api_corpus_calls.md
    # (tools/api_corpus_calls.py --write); fehlt die Datei, bleibt die Spalte
    # leer, statt eine Zahl zu erfinden.
    calls, calls_cd1 = load_corpus_call_counts()
    def demand(i):
        return -1 if calls is None else calls.get(str(i), 0)
    def demand_cd1(i):
        return -1 if calls_cd1 is None else calls_cd1.get(str(i), 0)

    hit = [r for r in rows if r[1]]
    print('%d inerte Handler mit einer "gibt es hier nicht"-Absage; '
          '%d davon nennen ein gebautes Modul' % (len(rows), len(hit)))
    if calls is None:
        print('(ohne Aufrufzahlen -- erst '
              '`python3 tools/api_corpus_calls.py --write` laufen lassen)')
    print()
    print('%-9s %-7s %-7s %-9s %-26s %s'
          % ('API', 'Aufrufe', 'aufcd1', 'geprueft', 'passendes Modul', 'Absage'))
    out = rows if show_all else hit
    # (759) Zuerst nach der auf DIESER Platte erreichbaren Nachfrage. Ein
    # Eintrag mit neun Aufrufen, die alle auf cd2 liegen, steht sonst oben in
    # einer Schlange, aus der er nie abgearbeitet werden kann.
    out = sorted(out, key=lambda r: (-demand_cd1(r[0]), -demand(r[0]), r[0]))
    unreachable = 0
    for idx, named, checked, txt in out:
        d, dc = demand(idx), demand_cd1(idx)
        if dc == 0 and d > 0:
            unreachable += 1
        print('API[%3d]  %-7s %-7s %-9s %-26s %s'
              % (idx, '?' if d < 0 else d,
                 '?' if dc < 0 else ('nur cd2' if dc == 0 and d > 0 else dc),
                 'ja' if checked else '--',
                 ','.join(named) or '-', txt))
    if unreachable:
        print('\n%d Eintrag/Eintraege oben werden nur von cd2-Skripten '
              'gerufen und laufen auf dieser Platte nie.' % unreachable)
    return 0


if __name__ == '__main__':
    sys.exit(main())
