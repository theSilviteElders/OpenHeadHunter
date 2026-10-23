#ifndef HH_KEYCARD_VIGNETTE_H
#define HH_KEYCARD_VIGNETTE_H

/* (997) API[261] -- die AMCO-Kartenleser-Vignette.
 *
 * ROM: FUN_8c0254e4 poppt (C, B, A, p4, text, p6), loest A/B/C ueber
 * FUN_8c0567f8 auf und ruft FUN_8c092668(p6, text, p4, A, B, C):
 *   Block 0x8c247484.. (p6, p4, Kamera, Zaehler, Text, A, B, C), Modus 0x10,
 *   verschachtelte Schleife FUN_8c04efe0, danach alter Modus.
 *   Rueckgabe 1, wenn G_8c247504 == 1 -- das schreibt niemand: immer 0.
 * Tick FUN_8c092726 (Modus 0x10), Bildzaehler G_8c247490:
 *   Bild 21 und A != 0:
 *     FUN_8c073a3a(60)                         blockierend warten (Modus 0x11)
 *     Klang 0x2b/0 HQ\AmcoCardInsert an A, Reichweite 0..1000
 *     FUN_8c082b48(p6)                         Hinweissymbol
 *     FUN_8c073a3a(15); Klang 1 AmcoCardScan
 *     FUN_8c073a3a(30); Klang 2 AmcoAccessLight, Klang 3 AmcoElecBolt2
 *     B->sichtbar = 0; A->sichtbar = 1
 *   Bild 71: Ende.
 * Text, p4 und C werden gespeichert, aber nie gelesen ("THIS TEXT
 * SHOULDN'T POP UP!!" in S27_HQ_1_AS.ASB).
 *
 * PORT: das rufende Skript haelt an (Muster choice_menu.c), der Ablauf
 * zaehlt in Takten zu 1/30 s (wie API[426]).  HH_API261=0 = alter Stummel. */

struct asb_script;

int  keycard_vignette_start(struct asb_script *s, int icon, int obj_a, int obj_b);
int  keycard_vignette_blocks(struct asb_script *s);

#endif
