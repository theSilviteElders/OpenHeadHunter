# AOB Brute Force

## Problem
Das Wire und die Texture von "/pc_port/assets/ANGELA_F1/OBJECT/GRENADES/GRENADE.AOB"
passen nicht. das Wire zeigt zu viele spikes und die strukltur sieht kaputt aus

## Idee

1. Suche online nach einem passenden AOB Algorithmus. Wenn du keinen findest, dann mache 2.
2. Mache ein AOB Brute Force.


### AOB Brute Force

Generiere alle möglichen Kombinationen von Kanten durch (anhand von vertex).
Preferiere nahe Punkte zu fernen Punkten.

Strukturen die wahrscheinlich zusammen gehören:
vertex bennen ich hier nach dem label
```
28 <-> 27 <-> 32 <-> 26 <-> 25 <-> 24 <-> 31 <-> 30 <-> 29 <-> 28

54 <-> 45 <-> 44 <-> 53

19 <-> 18  <->17 <-> 16 <-> 23 <-> 22 <-> 21 <-> 20 <-> 19 
```


## Gut zu testen

```bash
./aob_viewer "assets/ANGELA_F1/OBJECT/ITEMS/ITEM_ADRENALINE_ANGIND.AOB"

./aob_viewer "/home/robino/Coding/Reverse Engineering/Headhunter/pc_port/assets/HIGHPOLY/OBJECT/HIGHPOLY/H_ADRENALINE.AOB"


./aob_viewer "/home/robino/Coding/Reverse Engineering/Headhunter/pc_port/assets/ANGELA_F1/OBJECT/GRENADES/GRENADE.AOB"
./aob_viewer "/home/robino/Coding/Reverse Engineering/Headhunter/pc_port/assets/HERO/OBJECT/JACK/JACKHALFACTION.AOB"
```

## ITEM_ADRENALINE_ANGIND.AOB ist eine Dose

siehe: 
- /home/robino/Coding/Reverse Engineering/Headhunter/compare/adrenalin_1.png
- /home/robino/Coding/Reverse Engineering/Headhunter/compare/adrenalin_2.png
- /home/robino/Coding/Reverse Engineering/Headhunter/compare/adrenalin_3.png
