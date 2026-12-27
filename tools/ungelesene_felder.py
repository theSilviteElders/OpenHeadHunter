#!/usr/bin/env python3
"""Felder der Lader-Strukturen, die ausserhalb ihres Laders niemand benutzt (1938).
  tools/ungelesene_felder.py [header ...]      Vorgabe: alle src/*_loader.h, *_parse.h
Ein ungelesenes Feld ist ein Hinweis auf verschlucktes Verhalten, kein Beweis."""
import re, sys, glob, os
top = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
hs = sys.argv[1:] or sorted(glob.glob(top + '/src/*_loader.h') + glob.glob(top + '/src/*_parse.h') + glob.glob(top + '/src/hero_ppf*.h'))
code = {f: re.sub(r'/\*.*?\*/|//[^\n]*', '', open(f, encoding='utf-8', errors='replace').read(), flags=re.S)
        for f in glob.glob(top + '/src/*.c')}
for h in hs:
    t = re.sub(r'/\*.*?\*/|//[^\n]*', '', open(h, encoding='utf-8', errors='replace').read(), flags=re.S)
    own = h[:-2] + '.c'
    for m in re.finditer(r'typedef struct\s*\w*\s*\{(.*?)\}\s*(\w+)\s*;', t, re.S):
        un = []
        for d in m[1].split(';'):
            for n in re.findall(r'(\w+)\s*(?:\[[^\]]*\]\s*)*(?=,|$)', d.strip()):
                if n in ('int', 'float', 'char'): continue
                r = re.compile(r'(?:->|\.)' + n + r'\b')
                if not any(r.search(c) for f, c in code.items() if f != own):
                    un.append(n + ('' if own in code and len(r.findall(code[own])) > 1 else '*'))
        if un: print('%-24s %-22s %s' % (os.path.basename(h), m[2], ' '.join(un)))
