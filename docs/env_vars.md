# HH_*-Umgebungsvariablen des Ports

Erzeugt von `tools/env_vars.py` aus jedem `getenv("HH_...")` in `src/` und `sdk/impl/`;
der Kommentar ist der, der im Code neben der Abfrage steht. 249 Variablen.

| Variable | Fundstelle | Kommentar im Code |
|---|---|---|
| `HH_ACM_FORCE` | `src/acm_play.c:274` | (450) `HH_ACM_FORCE=<name>` startet einmalig die so benannte, bereits geladene Szene. Nur zum Hinsehen: welche Cutscene ein Level tatsaechlich ausloest, haengt am Skriptverlauf, und die FX-Spuren stecken in Szenen, di… |
| `HH_ACM_SHOTS` | `src/acm_play.c:259` | (446) Nur zum Hinsehen: `HH_ACM_SHOTS=<n>` legt alle n Bilder einer laufenden Szene ein Bild ab (Verzeichnis aus `headhunter.cfg`s `screenshot_dir`). Ohne die Variable passiert nichts. Ein Abspieler, der nur Zaehler v… |
| `HH_AGD_TEST` | `src/agd_loader.c:1649` | Round-trip check for the two lookup directions, gated on HH_AGD_TEST=1 like the projectile/rigid-body/mine self-tests. It is the only way to see the lookups exercised on real data: the shipped scripts call API[344]/[3… |
| `HH_AI_TRACE` | `src/asb_api.c:10527` |  |
| `HH_ALERT_TEST` | `src/hud_radar.c:1232` | ------------------------------------------------------------------ |
| `HH_ALERT_TRACE` | `src/hud_radar.c:198` |  |
| `HH_AMA_TEST` | `src/ama_loader.c:361` |  |
| `HH_ANIMSLOT_TEST` | `src/anim_slot_check.c:56` |  |
| `HH_ANIMSTATE_TEST` | `src/anim_state.c:279` | HH_ANIMSTATE_TEST="<frame>:<object name>:<state>,..." -- a transition from the outside, for a headless look at the queue (frames = calls). |
| `HH_API170_TEST` | `src/asb_api.c:25932` |  |
| `HH_API185_NOTELL` | `src/asb_api.c:11499` | the control: HH_API185_NOTELL=1 |
| `HH_API185_TEST` | `src/asb_api.c:11491` | (779) HH_API185_TEST=<tick>:<x>:<z> -- tells every enemy the hero stands at (x, floor, z) and prints each enemy's distance to it then and 300 ticks later. |
| `HH_API570_TEST` | `src/asb_api.c:26136` | (755) HH_API570_TEST="<gegnerindex>[:<melden>]" laesst den Handler einmal laufen. Die 13 Aufrufstellen des Korpus liegen alle hinter Flaggenpruefungen tief in geskripteten Folgen (API[572]/unlock_room, API[273], API[4… |
| `HH_ASB_ENEMIES` | `src/asb_api.c:10890` | ABSCHALTBAR, standardmaessig AN. `game_main.c` hat einen aelteren, heuristischen Gegner-Spawner (er durchsucht die .PPF-Dateien und raet die Position per sscanf, Hoehe fest 624.0f). Seit todo.md (320) spawnt dieser We… |
| `HH_ASW_ALPA` | `src/aob_loader.c:2546` | Der `param4 != 0xff`-Term, den der Kommentar oben als "not modelled" fuehrt: `FUN_8c0c3fa4` erzwingt bei einer Objekt- deckkraft ungleich 255 den durchscheinenden Weg, gleich ob die Textur Alpha hat. Quelle ist `.ASW`… |
| `HH_ASW_COLA` | `src/asw_loader.c:874` | HH_ASW_COLA=0 stellt den alten 4-Byte-Sprung her. |
| `HH_ASW_COLA_DUMP` | `src/asw_loader.c:1042` |  |
| `HH_ASW_GAP` | `src/asw_loader.c:2986` | (395) Verschluckt dieser Aufruf Marken? Alles zwischen `offset` und `after` hat der Hauptlauf nie gesehen. Zaehlen, was dort an OBJS/OBJE steht -- und beim ersten Fall auch, WORAUF der Vorwaertsscan am Anfang von pars… |
| `HH_ASW_GRIND` | `src/asw_loader.c:3599` | (395) Wo faengt ein Blindlauf an? Aufeinanderfolgende `default`-Treffer bilden eine Strecke, auf der die Schleife in 4-Byte-Schritten ueber Nutzdaten laeuft und jede Marke verfehlt, die nicht zufaellig auf ihrem Raste… |
| `HH_ASW_INMA_DBG` | `src/asw_loader.c:3270`, `src/asw_loader.c:3306` | Welche Marke hat den Unterschilder-Lauf gestoppt? |
| `HH_ASW_INMA_GEO` | `src/asw_loader.c:3291` | (425) `INMA`-Saetze tragen ihre Geometrie SELBST -- gemessen ueber drei Level: 4 von 4, 7 von 7, 203 von 203 haben hinter dem `MATR` ein `SURF` und ein `POIN`, waehrend `INOB` in 0 von 12, 0 von 33, 0 von 1302 eines h… |
| `HH_ASW_INOB` | `src/asw_loader.c:3397` | (395) `inob_size` ist KEINE Bytezahl. ROM-Beleg: `FUN_8c0bade4` Fall 1 (INOB ist Eintrag 1 der 27er-Tabelle bei 0x8c13d8c4) liest genau `fread(dst, 2, 1, f)`, setzt zwei Flaggen und laeuft in DERSELBEN Tag-Schleife we… |
| `HH_ASW_LMAP` | `src/asw_loader.c:502` | HH_ASW_LMAP=0 stellt die alte, geratene Laenge wieder her -- die Kontrollseite der Messung in (395). |
| `HH_ASW_LODFILE` | `src/asw_loader.c:2635` |  |
| `HH_ASW_LODGRP` | `src/asw_loader.c:3999`, `src/asw_loader.c:4034` | (417) Woher kommt die Verschiebung um eins? Die ersten Registereintraege ausdrucken -- steht ganz vorn einer, den der DC nicht anlegt? |
| `HH_ASW_LODNAME` | `src/asw_loader.c:2000` |  |
| `HH_ASW_LODO` | `src/asw_loader.c:3914` | (409) Anwenden ist **standardmaessig aus**, und das ist kein Zoegern, sondern eine Notwendigkeit: das Teilen setzt voraus, dass `objman_clear()`/`objman_remove()` das `model_shared`-Bit pruefen, und diese beiden Stell… |
| `HH_ASW_LODO_NAMES` | `src/asw_loader.c:3923` |  |
| `HH_ASW_NOMATR` | `src/asw_loader.c:697` | `HH_ASW_NOMATR=1`: die MATR-Drehung NICHT anwenden. Grund zum Messen: der DC-Zeichenpfad (FUN_8c0c3b34 -> FUN_8c0cb494 -> FUN_8c0c3fa4) enthaelt **null** `ftrv` und **null** `frchg`, waehrend die SDK-Schicht 33 bzw. 3… |
| `HH_ASW_SUBPOS` | `src/asw_loader.c:741` | VORGABE BLEIBT DER ABZUG. Ihn wegzulassen ist NICHT die Loesung -- gemessen an FACTORYAREA: Level (Kollision)  x +-74662  y -4138..4090 mit Abzug          x -64332..56496   y -12358..45597 ohne Abzug         x -122353… |
| `HH_ASW_SUNL` | `src/asw_loader.c:2847` | Zero-payload marker. In the ROM (FUN_8c0bc854, the .ASW world loader) SUNL is a one-shot flag: the LGTS that follows it becomes a global, name-addressable light rather than an ordinary one. The distinction only matter… |
| `HH_ASW_TRACE` | `src/asw_loader.c:2813` | (395) Rohspur des Hauptlaufs: welche Marke sieht er an welchem Offset? HH_ASW_TRACE=<hex_von>:<hex_bis> begrenzt das Fenster. |
| `HH_ASW_UVAN` | `src/asw_loader.c:815` | HH_ASW_UVAN=0 stellt das alte Aussteigen her. |
| `HH_ASW_UVFIX` | `src/asw_loader.c:1004` | Dasselbe tun wie der DC: jeden UV-Index auf 0 setzen. Ohne das zeigen die aus SIND gelesenen Indizes in eine leere Tabelle. Die INOB-Ausnahme des ROMs ergibt sich hier von selbst -- der INOB-Zweig in `asw_load` ruft `… |
| `HH_AVT_TEST` | `src/avt_loader.c:170` |  |
| `HH_BIKE_TEST` | `src/bike.c:115`, `src/bike.c:255`, `src/bike.c:349` … | (734) Das Posenfeld ist ein 3x3: Haltung x Drehung x NEIGUNG. Bisher nahm der Port nur sechs der zwanzig geladenen Posen -- die Neigungsachse blieb ungenutzt, obwohl alle neun Namen je Haltung als `.AIA` neben dem Mod… |
| `HH_BIKE_TIER` | `src/bike.c:378`, `src/bike.c:379` | the story tier (flag 12) the gates compare against |
| `HH_BSPGCOL_TEST` | `src/asw_loader.c:4585` | `HH_BSPGCOL_TEST=1` -- belegt, dass der Cache dieselben Farben liefert wie die Rechnung je Bild. Ein Cache, der schneller ist und anders aussieht, ist keine Beschleunigung, sondern ein Bug mit guter Messung. |
| `HH_CALL_API` | `src/game_main.c:1995` | HH_CALL_API=<n> ruft EINEN Handler direkt auf. Kein erfundener Aufrufort: manche APIs haben ihre einzige Aufrufstelle in `HEADHUNTER.ASB`, dem Bootskript, das dieser Port nie laedt (todo.md 493) -- und ein Handler, de… |
| `HH_CAM8` | `src/camera_script.c:510` | (710) on by default -- 65 of the 107 scene-registry spawns arrive on slot 8, it is the DC's on-foot follow camera; HH_CAM8=0 opts out |
| `HH_CAMCOL` | `src/camera_script.c:598` | HH_FLOOR_PROBE="<x>:<z>": every _col polygon a vertical through that XZ crosses (+5000..-5000), once, at frame 300 { static int fr3 = 0, done = 0; const char *e = getenv("HH_FLOOR_PROBE"); float px, pz; if (e && !done… |
| `HH_CAMSCRIPT_FORCE` | `src/camera_script.c:531` | HH_CAMSCRIPT_FORCE="<frame>:<slot>" -- select a CAMS slot from the outside, for a look at a camera no zone of the test run reaches |
| `HH_CAMSCRIPT_TRACE` | `src/asb_api.c:1957`, `src/camera_script.c:170`, `src/camera_script.c:205` … | (710) FUN_8c09568c's tail: after the hero (mode 5) or the bike (mode 6) is placed on the arrival transform, FUN_8c0339e4(slot 8, 0) puts the mode-13 camera's anchor straight behind him, then FUN_8c037520 selects the r… |
| `HH_CAMSWITCH_TEST` | `sdk/impl/camera.c:827` |  |
| `HH_CAM_NO_LAG` | `src/game_main.c:1239` | The lagged target, DC style: per 60 Hz frame 5 % of the way. |
| `HH_CAM_TEST` | `src/asb_vm.c:2263` |  |
| `HH_CAM_TRACE` | `src/game_main.c:1274`, `src/game_main.c:1286` | The boom against the `_cam` layer. float sp = sinf(g_cam.pitch), cp = cosf(g_cam.pitch); float dir[3] = { cp * sinf(g_cam.yaw), sp, cp * cosf(g_cam.yaw) }; float boom_len = bike_active() ? 450.0f : CHASE_BOOM;      /*… |
| `HH_CLIPSLOT_LOG` | `src/asb_api.c:5948` | DC: pops 3 ints (id, value, mode) and dispatches on `mode` (`0`/`1`/`2`) to one of `FUN_8c099200(value,id,0)`/ `FUN_8c0991b0(value,id)`/`FUN_8c099160(value,id)`. Two of these 3 target functions (`FUN_8c099160`/`FUN_8c… |
| `HH_CLIPSLOT_TEST` | `src/object_type.c:417` | HH_CLIPSLOT_TEST=1 -- die Anmeldung und ihre Grenzen. Der Test prueft ausdruecklich, dass die drei Arten sich NICHT gegenseitig ueberschreiben: sie liegen auf der DC in drei getrennten Feldern (`+0x18`/`+0x40`/`+0x20`… |
| `HH_COLA_NAMES` | `src/asw_loader.c:3738` | Und die uebrigen? Ein Namensverzeichnis, damit "34 von 101" nicht als "der Rest ist unbekannt" stehenbleibt. |
| `HH_COLA_SELFTEST` | `src/asw_loader.c:3652` | (398) Selbsttest der Farbbank: HH_COLA_SELFTEST=<stufe> wendet die Zeile an und druckt WERTE -- die Farbe vorher, die erwartete Farbe aus der Bank und die Farbe nachher. Drei Zahlen, die sich widersprechen koennen; ei… |
| `HH_COLA_TRACE` | `src/asb_api.c:19543`, `src/asb_api.c:19570`, `src/asb_api.c:22848` | DC: pops 1 float, forwards it to FUN_8c113154 — one of 2 near- identical ~900-line siblings (with API[407] below) that iterate every active object re-blending each vertex's packed ARGB color toward a target, reading a… |
| `HH_COND_FLAG_TRACE` | `src/asb_api.c:2657` | (757) HH_COND_FLAG_TRACE=1 -- gebaut, um zu belegen, dass API[202] nach der Korrektur keine Flaggen mehr schreibt. Ein Schreiber ohne Spur laesst sich nicht abzaehlen. |
| `HH_CRATE_GRID` | `src/asb_api.c:17087` | Control switch for the measurement in todo.md: HH_CRATE_GRID=0 keeps the pops and the log line but leaves the object where the script spawned it -- which for every one of the 55 sites is (0,0,0). |
| `HH_CRATE_PROBE` | `src/asb_api.c:17117` | HH_CRATE_PROBE=1 appends where the level's floor is under the cell the ROM names. Three sources, because they disagree: the .ACT `_col` tree by straight-down ray, that same tree's nearest upward-facing polygon in XZ, … |
| `HH_CRATE_TEST` | `src/crate_push.c:258`, `src/push_grid.c:124` | HH_CRATE_TEST="<grid>:<entry>:<+x\|-x\|+z\|-z>[:pull]" -- the hero set before the crate at display frame 60, the button at 90, the stick from 120 to 420, the button again at 450. |
| `HH_CULL` | `sdk/impl/kamui2.c:837` | (657) HH_CULL=<0..3> overrides every context's mode, for the measurement of what the DC's default -- KM_CULLCW (3) in the strip context FUN_8c091ef0 builds at 0x8c2473f4, the template every renderer's header inherits … |
| `HH_CURVE_DUMP` | `src/positional_audio.c:730` | Rampen zuerst: die Lautstaerke dieses Bildes soll die neue sein, nicht die des vorigen. |
| `HH_CW_DIGITS` | `src/asb_vm.c:2524` |  |
| `HH_CW_TEST` | `src/asb_vm.c:2516` |  |
| `HH_DIE_TEST` | `src/player_death.c:105` | HH_DIE_TEST=<frame>: kill the hero at that frame (headless check of the whole chain); HH_DIE_TEST_PICK=<frame>: confirm the menu then. |
| `HH_DIE_TEST_PICK` | `src/player_death.c:106` | HH_DIE_TEST=<frame>: kill the hero at that frame (headless check of the whole chain); HH_DIE_TEST_PICK=<frame>: confirm the menu then. |
| `HH_DISTMODEL` | `src/positional_audio.c:139` | LINEAR, nicht die Voreinstellung. `FUN_8c0d707c` rechnet `gain * (max - d) / (max - ref)`, innen und aussen geklemmt -- das ist Wort fuer Wort AL_LINEAR_DISTANCE_CLAMPED mit Rolloff 1. Die Voreinstellung AL_INVERSE_DI… |
| `HH_DOCDB_TEST` | `src/document_db.c:405` |  |
| `HH_DOCSCREEN` | `src/document_screen.c:355` |  |
| `HH_DOCSCREEN_TEST` | `src/document_screen.c:388` |  |
| `HH_DOC_TEST` | `src/asb_vm.c:1513` | HH_DOC_TEST=<frame>: the document database and the chapter loadout, printed as values. The control arm is HH_DOC_TIER=<n>, which sets numbered flag 12 before calling FUN_8c11b1bc's port -- each tier grants a DIFFERENT… |
| `HH_DOC_TIER` | `src/asb_vm.c:1552` | --- the chapter loadout --- |
| `HH_DT_TEST` | `src/asb_vm.c:1747` | HH_DT_TEST=<Bild>: die Zeitspanne aus API[527]. Kontrollarm gegen die Wanduhr: die Summe der gelieferten Zeitschritte ueber N Bilder muss der tatsaechlich vergangenen Zeit entsprechen. Ein Wert in TICKS statt Sekunden… |
| `HH_ELEVATOR_TEST` | `src/interaction_mode.c:464` | HH_ELEVATOR_TEST="<Bilder>:<Etage>" -- kopflos gibt es keine Eingabe, und ohne eine Wahl ist nicht zu sehen, welche Etage das Skript zurueckbekommt. |
| `HH_EMITTER_TRACE` | `src/positional_audio.c:379` | Mostly quiet: the script emitters fire far too often for per-call logging, and a missing ADP is routine (this port only has one AHF open at a time, so cross-archive sounds simply are not there). The first few are logg… |
| `HH_ENEMY_ALERT_TEST` | `src/enemy_alert.c:70` | HH_ENEMY_ALERT_TEST=1: die Kette ohne Spielzustand nachrechnen. Die zwei Anhebungen sind das Einzige, was an ihr schiefgehen kann, und (662) hat genau daran eine verloren -- also wird genau das geprueft und der Wert g… |
| `HH_ENEMY_ALERT_TRACE` | `src/enemy_alert.c:14` |  |
| `HH_ENEMY_FREEZE_TEST` | `src/asb_api.c:10580` | (772) HH_ENEMY_FREEZE_TEST="start:len" -- API[495](-1) in tick `start`, API[496] in tick `start+len`; prints the first live enemy's position and animation time before, during and after. |
| `HH_ENEMY_HEAD_TEST` | `src/enemy_head.c:86` | HH_ENEMY_HEAD_TEST="<dx>:<dy>:<dz>" -- every enemy looks at a point that far from his own feet instead of at whatever the AI picked (the check that bone 6 really is the head on the enemy rigs, the twin of head_look.c'… |
| `HH_ENEMY_HEAD_TRACE` | `src/enemy_head.c:79` | FUN_8c0fe728 only acts when the selector CHANGES |
| `HH_ENEMY_HIT_TEST` | `src/asb_api.c:10714` | HH_ENEMY_HIT_TEST=N: from frame 120 on, one 25-point hit per second on enemy N (default 0) until it dies -- the whole chain above without a shot being fired, since nothing in this port shoots at enemies yet. |
| `HH_EVENT0_EVERY_FRAME` | `src/game_main.c:3027` | (633): event 0 is the scheduled-timer expiry (FUN_8c0cef40, API[0]..[3]), delivered by asb_manager_tick_timers() with the queued arguments. The per-frame broadcast below was an early-port invention; with scripts now p… |
| `HH_EVENT_DEFERRED` | `src/asb_fire.c:24` | The strong definition is asb_vm.c's (705); this one keeps the file linkable against a VM without it (the handler then stops at a sleep). |
| `HH_EVENT_TRACE` | `src/asb_vm.c:480`, `src/asb_vm.c:1180` | Always update event_arg0 so linear scripts (jtable_count=0) receive zone-state and other per-frame args via EVENT_ARG opcode. event_arg1 is only overwritten when a jump-table handler fires or when api_162 explicitly d… |
| `HH_FADE` | `src/asb_vm.c:1878`, `src/asb_vm.c:1878`, `src/positional_audio.c:725` | Rampen zuerst: die Lautstaerke dieses Bildes soll die neue sein, nicht die des vorigen. |
| `HH_FADE_TEST` | `src/asb_vm.c:1886`, `src/screen_fade.c:167` | HH_FADE_TEST=<frames> starts a fade-OUT to opaque black that many frames into the run (default 240), so the ordering above can be verified headlessly -- with the fade last, the radar and the map must disappear behind … |
| `HH_FAKE_SOLDIER_TEST` | `src/fake_soldier.c:361` |  |
| `HH_FILTER_OVERRIDE` | `src/game_init.c:159` | Optional starting value for the texture-filter A/B override, so the comparison can be driven from a script as well as from the T key (0 = per-surface/correct, 1 = force bilinear, 2 = force point). |
| `HH_FIRE_EVENT` | `src/game_main.c:3044` | HH_FIRE_EVENT="0x1e" oder "0x18,7" -- feuert die genannten Ereignisse EINMAL an die Levelskripte, je eines pro Bild in der angegebenen Reihenfolge. Kein erfundener Aufrufort: mehrere Systeme (Scheinwerfer 553-556, die… |
| `HH_FIRE_TEST` | `src/player_fire.c:136` | (724) the DC's aim assist (weapon_table.c): a target whose lateral offset from the aim line stays inside the distance ramp wins over one that is merely inside the cone.  Used to PREFER, never to reject -- what FUN_8c1… |
| `HH_FIRE_TRACE` | `src/player_fire.c:120`, `src/player_fire.c:193` | (724) the DC's aim assist (weapon_table.c): a target whose lateral offset from the aim line stays inside the distance ramp wins over one that is merely inside the cone.  Used to PREFER, never to reject -- what FUN_8c1… |
| `HH_FIXED_DT` | `sdk/impl/kamui2.c:1510` | `HH_FIXED_DT=<bilder je sekunde>` -- die Bildzeit NICHT von der Uhr nehmen, sondern fest. Warum das noetig war (todo.md 556): ein Bildvergleich zur Pruefung einer Renderaenderung war in diesem Projekt gar nicht moegli… |
| `HH_FLOOR_PROBE` | `src/camera_script.c:563` | HH_FLOOR_PROBE="<x>:<z>": every _col polygon a vertical through that XZ crosses (+5000..-5000), once, at frame 300 |
| `HH_FMV` | `src/fmv_player.c:156` |  |
| `HH_FMV_TEST` | `src/fmv_player.c:270` | HH_FMV_TEST=<name> starts Scene<name>.4xm on the first tick, without a script: every shipped call sits in an event branch (S05_LAB's '07_08' behind event 3 of a sequence), so this is the only passive route to the deco… |
| `HH_FOCUS_NOBLOCK` | `src/asb_api.c:14932` | FUN_8c0a6e7c's own prologue: snapshot the live camera slot (`_DAT_8c25ab90 = _DAT_8c2055d0`) and take the player's control (0x8c0a71fa). Both are undone when the sequence ends. |
| `HH_FOCUS_TEST` | `src/asb_vm.c:1330` |  |
| `HH_FOCUS_TRACE` | `src/asb_api.c:14942` |  |
| `HH_FOLLOW_TEST` | `src/follow_job.c:77` | ------------------------------------------------------------------ |
| `HH_FOOTSTEP_TRACE` | `src/asb_api.c:18891`, `src/footsteps.c:73` | DC: pops (tier, material) and forwards to FUN_8c076fc4, a trivial one-line indexed-array setter (`table[index] = value`) writing the 13-slot block at 0x8c240168 (memset to 0 by FUN_8c074160/API[374], i.e. cleared per … |
| `HH_FPS` | `sdk/impl/kamui2.c:1627` | `HH_FPS=<sekunden>` -- alle N Sekunden Bildrate und Bildzeit melden. Es gab bisher KEINE Messung dafuer; "es ruckelt" liess sich deshalb nicht von "es ist gedeckelt" unterscheiden. Die Zahlen kommen VOR dem Bildratend… |
| `HH_FRUSTUM_TEST` | `sdk/impl/camera.c:1011` | HH_FRUSTUM_TEST=1 -- prueft die sechs Ebenen gegen bekannte Punkte. Ein Sichtbarkeitstest ist die eine Optimierung, die GEOMETRIE VERSCHWINDEN LAESST, wenn sie falsch ist. Deshalb nicht nur "es ist schneller", sondern… |
| `HH_GAUGE_TEST` | `src/hud_gauge.c:246` | ---- self-test --------------------------------------------------------- |
| `HH_GLOW_TEST` | `src/glow_pool.c:242` |  |
| `HH_HEAD_AXES` | `src/head_look.c:260` | HH_HEAD_AXES="<pitch axis><yaw axis>[<order>]" -- the head bone's local axes for nodding and turning (x/y/z, a leading '-' flips), order 'p' = apply before the keyframe, default after. |
| `HH_HEAD_LOOK_TEST` | `src/head_look.c:130` | HH_HEAD_LOOK_TEST="<dx>:<dy>:<dz>" -- a fixed world point that far from the hero's feet instead of the LOAT table (the axis check) |
| `HH_HEAD_LOOK_TRACE` | `src/head_look.c:125` |  |
| `HH_HERO_BODY` | `src/hero_body.c:13` |  |
| `HH_HERO_BODY_TRACE` | `src/hero_body.c:43` |  |
| `HH_HERO_GOTO` | `src/game_main.c:2441` | HH_HERO_GOTO="<frame>:<x>:<y>:<z>[:yaw]" -- put the hero down there (708: a zone's camera, headless). |
| `HH_HERO_HIT_TRACE` | `src/hero_hit.c:37` |  |
| `HH_HERO_INPUT_TRACE` | `src/game_main.c:2498` | HH_HERO_INPUT_TRACE=1: tempo, run factor and speed every 15th frame while moving |
| `HH_HERO_STEALTH` | `src/hero_stealth.c:96` |  |
| `HH_HERO_STEALTH_TEST` | `src/hero_stealth.c:105` | HH_HERO_STEALTH_TEST=<Bild>: einmal alle Gegner mit Entfernung und Gierdifferenz ausdrucken und in diesem Bild die Taste druecken -- kopflos gibt es sonst weder Eingabe noch Messwerte. |
| `HH_HERO_STEALTH_TRACE` | `src/hero_stealth.c:98` |  |
| `HH_HERO_TURN_TRACE` | `src/hero_turn.c:91` | 0x8c10732a: the steer value is what the turn ACHIEVED, measured against 6 degrees a frame, low-passed with 0.5 * G. { float d = wrap_pi(yaw - cur_yaw) / (STEER_UNIT * g); if (d >  1.0f) d =  1.0f; if (d < -1.0f) d = -… |
| `HH_HERO_WALL` | `src/hero_wall.c:82` | -B zuerst, wie der DC. |
| `HH_HERO_WALL_TEST` | `src/hero_wall.c:93` | HH_HERO_WALL_TEST=1: einmal alle 16 Richtungen messen -- eine Sonde, die WERTE druckt, statt nur „nichts gefunden". |
| `HH_HERO_WALL_TRACE` | `src/hero_wall.c:84` |  |
| `HH_IMODE_ANSWER` | `src/interaction_mode.c:422` |  |
| `HH_IMODE_AUTO` | `src/interaction_mode.c:419` |  |
| `HH_IMODE_KEYS` | `src/interaction_mode.c:347` | NUR FUER MESSUNGEN, standardmaessig aus -- dieselbe Bauart wie HH_PI_SCRIPT in puzzle_input.c. HH_IMODE_KEYS="ddc" spielt pro Bild ein Zeichen ein: u/d/l/r Richtung, c bestaetigen, x abbrechen, 0-9 Ziffer, '.' ein Bil… |
| `HH_IMODE_TEST` | `src/asb_vm.c:2351` |  |
| `HH_INDICATOR_TEST` | `src/indicator.c:159` | HH_INDICATOR_TEST=<frame>: drive the pool from outside and print what every slot holds, frame by frame. Values, not a verdict -- the alpha ramp, the slot allocation, the pool-full refusal and the release-on-fade-out a… |
| `HH_INV_TEST` | `src/asb_vm.c:1438` | HH_INV_TEST=<frame>: run the ROM's own add/remove rules against real ids and print the resulting VALUES. The control arm is HH_INV_TIER=<n>, which sets numbered flag 12 -- the progression tier FUN_8c08f758 branches on… |
| `HH_INV_TIER` | `src/asb_vm.c:1446` |  |
| `HH_ITEM_VIS_TRACE` | `src/asb_api.c:28046` |  |
| `HH_IUI_SHOT` | `src/interaction_ui.c:368` | HH_IUI_SHOT=<Pfad>: ein Bild je Zustand wegschreiben. Die Ueberlagerungs- haken laufen laut kamui2.h unmittelbar VOR der Aufnahme, also ist das, was hier landet, genau das, was der Spieler saehe. |
| `HH_IUI_TEST` | `src/interaction_ui.c:326` | HH_IUI_TEST=<Bild>: die Modale von aussen aufziehen und Bild fuer Bild ausgeben, WIE VIELE Teile wirklich durch hud_sprite_draw gegangen sind. Das ist der Unterschied zwischen "verdrahtet" und "sichtbar" -- ein Satz, … |
| `HH_KEYS` | `sdk/impl/kamui2.c:179` | HH_KEYS="<frame>:<key>[:<frames>],..." -- headless key presses by SDL scancode name ("V", "Return", "W"), held for <frames> (default 1) from the given poll; the test aid for anything a key does |
| `HH_KMPHASE` | `sdk/impl/kamui2.c:1467` | `HH_KMPHASE=<sekunden>` -- die Unterphasen von `kmRender()` melden. `HH_PHASE` (src/scene_manager.c) hat gezeigt, dass zwei Drittel des Bildes WEDER im Aktualisieren NOCH im Zeichnen der Szene liegen; hier steht der R… |
| `HH_LAYER_PROBE` | `src/camera_script.c:545` | HH_LAYER_PROBE=<frame>: how far do the _col and the _cam layer sit from the hero, in eight directions at waist height -- for the question whether a _cam wall can lie INSIDE the hero |
| `HH_LEILA_HELP_TEST` | `src/leila_help.c:321` | HH_LEILA_HELP_TEST=1: den Umbruch nachrechnen. Geprueft wird nicht die Zeilenzahl, sondern dass KEIN WORT VERLOREN GEHT -- genau daran ist die erste Fassung gescheitert, und im Bild war es nur zu sehen, weil der Satz … |
| `HH_LEILA_HELP_TRACE` | `src/leila_help.c:31` |  |
| `HH_LICENCE_GOTO` | `src/licence_test.c:181` | HH_LICENCE_GOTO="<frame>:<x>:<y>:<z>" -- put the hero down there (a headless check of a finish zone: the on-foot tests end on event 9 with their exit zone, see todo (705)). |
| `HH_LICENCE_TEST` | `src/licence_test.c:198` | HH_LICENCE_TEST="<frame>:<key>,..." keys u/d/a/b (30 Hz frames) |
| `HH_LIC_DONE` | `src/asb_vm.c:1597` |  |
| `HH_LIC_TEST` | `src/asb_vm.c:1589` | HH_LIC_TEST=<frame>: the licence progression and the two selection rings. The control arm is HH_LIC_DONE=<n>, the number of TRAINING licences per group that are marked completed. At 2 nothing may promote and nothing m… |
| `HH_LOAT_SUPPRESS` | `src/loat_marker.c:323` | The suppression gate has no driver on this port yet (it is a game-mode signal on the DC), so it is also the one arm of the behaviour that a measurement cannot reach otherwise -- hence the override. |
| `HH_LOAT_TEST` | `src/loat_marker.c:161` | HH_LOAT_TEST=<frame> prints, once, what every point resolved to. Values, not a verdict -- a pass/fail line here would hide exactly the numbers that say whether the cull, the projection or the fade is the thing misbeha… |
| `HH_LOCO_TRACE` | `src/game_main.c:2588`, `src/hero_trace.c:18` | Not under WASD control this frame (e.g. previewing a clip via M/N with no movement keys held) but a WALK/RUN-classed clip is actively playing -- nudge forward along the player's current facing so the clip doesn't visi… |
| `HH_MAPRESET_TEST` | `src/map_hud.c:724` | `HH_MAPRESET_TEST=1` -- prueft `API[291]` (`map_hud_reset`) eigenstaendig. Warum getrennt von `map_hud_selftest()`: der laeuft erst, wenn ein Skript eine Karte registriert hat (`g_map_count > 0`). Beim Kaltstart laeuf… |
| `HH_MAP_REVEAL` | `src/map_hud.c:113` | HH_MAP_REVEAL=1 reveals everything. Not a cheat: an unexplored map is correctly blank, so without this there is no way to tell "the reveal gate works" apart from "the mesh does not draw" -- the two look identical on s… |
| `HH_MAP_SHOW` | `src/map_hud.c:705` |  |
| `HH_MAP_TEST` | `src/map_hud.c:409` |  |
| `HH_MEM_PEAK` | `src/game_main.c:2104` | (707) objman_update_all() used to be called HERE as well as after the movement block below -- every clip advanced 2/60 s per 60-Hz frame, i.e. 60 clip frames a second against the DC's 30 (one tick per 30-Hz frame, the… |
| `HH_MINE_TEST` | `src/mine_pool.c:209` | The DC runs FUN_8c09d2e8 every frame from FUN_8c04d830 -- the update that includes the proximity trigger.  This port has the hook but not that logic; for now it only carries the self-test. HH_MINE_TEST=1 lays a mine a… |
| `HH_MIRROR_CENSUS` | `src/asw_loader.c:3336` | (658) HH_MIRROR_CENSUS=1: placements whose 3x3 has a negative determinant are MIRRORED instances -- the candidates for the mirrored "NO PARKING" of (657). |
| `HH_MORPHANIM_TEST` | `src/morph_anim.c:194` | HH_MORPHANIM_TEST=1 -- prueft den Taktgeber, nicht noch einmal das Format. Der Test baut sich seinen eigenen Satz statt eine Datei zu laden: eine Spur, zehn Bilder, Gewicht = Bildnummer * 10 %. Damit ist die erwartete… |
| `HH_MORPH_TEST` | `src/aob_loader.c:3410` |  |
| `HH_MSGBOX_AUTO` | `src/ui_text.c:700` |  |
| `HH_MSGBOX_NOBLOCK` | `src/asb_api.c:508` | The control arm.  Without a way to switch the suspension OFF, a run that shows one box open per level proves nothing -- the script might simply never have reached the call twice. |
| `HH_MSGBOX_TEST` | `src/asb_vm.c:1283` |  |
| `HH_MSGBOX_TRACE` | `src/asb_api.c:570` |  |
| `HH_MUSIC_A` | `src/asb_vm.c:2215` |  |
| `HH_MUSIC_B` | `src/asb_vm.c:2216` |  |
| `HH_MUSIC_FADE` | `src/music_fade.c:17` | Je Kanal das Tripel aus 0x8c24d888 / 0x8c24d894. static struct { float cur, target, step; } g_ch[MUSIC_FADE_CHANNELS] = { { 1.0f, 1.0f, 0.0f }, { 1.0f, 1.0f, 0.0f } }; static float g_base        = 1.0f;   /* 0x8c24d85… |
| `HH_MUSIC_FADE_TRACE` | `src/music_fade.c:24` |  |
| `HH_MUSIC_TEST` | `src/asb_vm.c:2206` | asb_shot_hook() ist nach kamui2.c gewandert, direkt vor den Buffer-Tausch -- dort feuert es in JEDER Szene. Siehe todo (357). |
| `HH_NAV_BROKEN` | `src/enemy_nav.c:145` | FUN_8c01f100/FUN_8c01f2ba's form.  FUN_8c01e5d2's inline "exactly two of four" agrees with it for every u != v, which is all the A* asks; the two differ only for u == v, where this one lets a repair of a degenerate (x… |
| `HH_NAV_LOG` | `src/asb_api.c:10397` |  |
| `HH_NO_CHASE` | `src/game_main.c:1228` | 72 (0x8c205978) is added to the vec3 at 0x8c2e1a70 = hero context 0x8c2e1a14 + 0x5c.  (666) Its initialisers: FUN_8c10bf4c (hero reset) writes (pos.x, ground(pos) + 80 [0x8c10bff4], pos.z), FUN_8c100c7c (possess) writ… |
| `HH_NO_CULL` | `sdk/impl/camera.c:354` | `HH_NO_CULL=1` schaltet die Sichtbarkeitspruefung ab. Zwei Zwecke: der Bildvergleich braucht ein Referenzbild OHNE Kullung, und wer je ein fehlendes Objekt sieht, kann in einem Lauf pruefen, ob es an dieser Pruefung l… |
| `HH_NO_MIRROR` | `sdk/impl/kamui2.c:1177` | (661) The world is LEFT-HANDED and this port's camera is GL's right-handed look-at, so every 3D frame came out as the mirror image of the Dreamcast's: signs painted on walls read backwards from their front ("NO PARKIN… |
| `HH_OBJECTIVES_TEST` | `src/objectives.c:356` |  |
| `HH_OBJNAME_TEST` | `src/obj_by_name.c:140` | Je Bild, nicht einmal beim Levelstart. Die Objekte, um die es geht, entstehen aus der `.AGD`, und die laeuft nicht zwangslaeufig schon im ersten Bild -- eine Zaehlung in `level_scene_init()` haette denselben Fehler ge… |
| `HH_OBJ_TWEEN` | `src/obj_tween.c:32` |  |
| `HH_OBJ_TWEEN_TEST` | `src/obj_tween.c:166` | HH_OBJ_TWEEN_TEST="<art>:<objekt>:<dx>:<dy>:<dz>:<verzoegerung>:<bilder>" legt beim ersten Takt eine Spur an. Der Grund dafuer ist nicht Bequemlich- keit: die 16 Drehungen des Korpus laufen beim bloßen Betreten eines … |
| `HH_OBJ_TWEEN_TRACE` | `src/obj_tween.c:39` |  |
| `HH_OBJ_USE` | `src/obj_use.c:136` |  |
| `HH_OBJ_USE_TEST` | `src/obj_use.c:188` | HH_OBJ_USE_TEST=<Bild>: einmal alle Kandidaten ausdrucken. Kopflos gibt es weder Eingabe noch Messwerte, und ein Ziel, das man nicht sieht, laesst sich nicht von "kein Ziel" unterscheiden. |
| `HH_OBJ_USE_TRACE` | `src/obj_use.c:138` |  |
| `HH_OCCL` | `src/asb_vm.c:1841`, `src/asb_vm.c:1841`, `src/positional_audio.c:720` | Anheftung (API[371]/[372], siehe positional_audio.h). Die erste Zahl entscheidet, ob der Weg im Lauf ueberhaupt betreten wird; die dritte, ob am Ende wirklich etwas mitgezogen wird. extern void asb_emitter_owner_stats… |
| `HH_OCCL_DUMP` | `src/positional_audio.c:729` | Rampen zuerst: die Lautstaerke dieses Bildes soll die neue sein, nicht die des vorigen. |
| `HH_OPTIONS_TEST` | `src/menu_options.c:176` |  |
| `HH_PARTICLE_FX` | `src/particle_fx.c:28` | Ein `AOBModel` ist 0,7 MB. Ein statisches Feld mit 24 davon waeren 17 MB, die ein Level ohne Partikel genauso bezahlt -- also je Name eines anlegen, wenn er zum ersten Mal gebraucht wird. typedef struct { char      na… |
| `HH_PARTICLE_FX_TEST` | `src/particle_fx.c:245` | HH_PARTICLE_FX_TEST=1: die Abschaltregel mit Werten AUS DEM KORPUS nachrechnen. Noetig, weil die vier in S05_LAB gestarteten Emitter alle die getippte Unendlichkeit 99999 tragen -- der lebende Pfad loest dort also nie… |
| `HH_PARTICLE_FX_TRACE` | `src/particle_fx.c:35` |  |
| `HH_PATROL_HALT` | `src/patrol_halt.c:18` | patrol_halt.c -- siehe patrol_halt.h fuer die ROM-Grundlage. #include <stdio.h> #include <stdlib.h> #include "patrol_halt.h" #include "agd_loader.h" static struct { int path;                              /* AgdFile.pa… |
| `HH_PATROL_HALT_TRACE` | `src/patrol_halt.c:25` |  |
| `HH_PAUSEMENU_ANCHOR` | `src/pause_menu.c:352` | `HH_PAUSEMENU_ANCHOR=<einheiten>` haelt den Anker fest, damit sich ein Bild MITTEN im Schiebevorgang aufnehmen laesst. Ohne das waere der Anker beim Aufnahmebild laengst 0 -- acht Bilder, und die Aufnahme steht bei 60. |
| `HH_PAUSEMENU_FORCE` | `src/pause_menu.c:333` | `HH_PAUSEMENU_FORCE=1` -- das Menue ohne Spielmodus 2 zeigen. Es LAEDT dabei auch: der erste Anlauf zeichnete nichts, weil der Schalter nur das Zeichnen erzwang, `API[289]` beim Kaltstart aber nie feuert und der Selbs… |
| `HH_PAUSEMENU_NOTEXT` | `src/pause_menu.c:824` |  |
| `HH_PAUSEMENU_ONLY` | `src/pause_menu.c:965` | HH_PAUSEMENU_ONLY=<index> -- nur dieses eine Widget zeichnen. Die Kontrolle, die (575) und (578) gefehlt hat: dreimal wurde ein Stufenwechsel gegen ein Vollbild gemessen, und dreimal lagen alle Unterschiede im selben … |
| `HH_PAUSEMENU_SUB` | `src/pause_menu.c:355` | (679) `HH_PAUSEMENU_SUB=0..3` the DATA sub-page when forcing |
| `HH_PAUSEMENU_TAB` | `src/pause_menu.c:346` | `HH_PAUSEMENU_TAB=0..3` waehlt beim Erzwingen den Reiter -- ohne das zeigt der Schalter immer nur DATA, und die Reitermaske waere nicht zu sehen, also auch nicht zu widerlegen. |
| `HH_PAUSEMENU_TEST` | `src/pause_menu.c:1527` | HH_PAUSEMENU_TEST=1. Der Test prueft ZWEI Dinge getrennt: die Tabelle (die aus dem ROM gezogen ist und ohne Archiv stimmen muss) und das Laden (das ein Archiv mit `OBJECT/INGAMEMENU/` braucht). Ohne die Trennung wuerd… |
| `HH_PAUSEMENU_TEXTGRID` | `src/pause_menu.c:822` |  |
| `HH_PAUSEMENU_TIER` | `src/pause_menu.c:415` | ── Die Lizenztafel: `FUN_8c0877f6` ────────────────────────────────── (575). Der STAT-Zeichner `FUN_8c087998` ruft bei `0x8c087ab8` per `bsr` die Funktion `FUN_8c0877f6`. Die zeichnet nichts -- sie schreibt in `obj+0x… |
| `HH_PHASE` | `src/scene_manager.c:72` | `HH_PHASE=<sekunden>` -- Aktualisieren und Zeichnen getrennt messen. Ohne die Variable kostet es einen Vergleich. Zusammen mit `HH_FPS` (sdk/impl/kamui2.c) beantwortet es die Frage, die "es ruckelt" offen laesst: welc… |
| `HH_PI_SCRIPT` | `src/puzzle_input.c:41` | NUR FUER MESSUNGEN. Ein kopfloser Lauf hat keine Tastatur, also kann ohne das hier nie gezeigt werden, ob die Verdrahtung ueberhaupt traegt. HH_PI_SCRIPT="ddc" spielt pro Bild ein Zeichen ein: u/d Zeiger rauf/runter, … |
| `HH_PM_KEYS` | `src/pause_menu.c:1450` | (679) The SAVE sub-page, FUN_8c0866a4's `DAT_8c14da20 == 2` arm: savegame_frame + savegame_bottom, the list FUN_8c09c714(108, 141, anchor, cursor, 1) with the "Empty Slot" row (122) after the files, the cursor widget … |
| `HH_PROJ_TEST` | `src/projectile.c:69`, `src/projectile.c:605` | HH_PROJ_TEST=1 also turns on a per-hit trace.  Ordinary world hits are silent otherwise -- a rifle burst would drown the log -- but they are the majority case, so without this the self-test below proves only that a sl… |
| `HH_PROMPT_TEST` | `src/use_prompt.c:270` | HH_PROMPT_TEST=<frame>: drive all three show variants and print the slide, the alpha and which icon each slot resolved to, frame by frame. |
| `HH_PSYS_DEBUG` | `src/aob_loader.c:2207` | One line per model that carries emitters, gated on HH_PSYS_DEBUG so a normal run stays quiet. Used to validate the PSYS walk over the whole corpus. |
| `HH_RACEGATE_TEST` | `src/race_gate.c:137` |  |
| `HH_RACE_TEST` | `src/race_track.c:128`, `src/race_track.c:256` | FUN_8c077d9c: the ground under a point, from the level's GBSP ground list (asw_ground_probe, (695)); then the .ACT surface straight below, then the nearest walkable .ACT polygon.  The point's own y when there is none … |
| `HH_RADAR_SHOW` | `src/hud_radar.c:732` | HH_RADAR_SHOW forces the radar on (1) or off (0); unset leaves the script's own mode/state alone. Added 2026-08-20 as the CONTROL SURFACE for headless verification, and the first thing it did was overturn a wrong conc… |
| `HH_RADIO_TEST` | `src/asb_api.c:27015` | (462) Die zweite Zahl ist die DAUER der Meldung in Sekunden. Ueber alle zwoelf Aufrufstellen des Korpus gegen den letzten Zeitstempel der jeweiligen `.TXT` gehalten: zehnmal genau +1, zweimal +0, nie etwas anderes -- … |
| `HH_RAT_TRACE` | `src/rat_pool.c:296` |  |
| `HH_RB_TEST` | `src/rigid_body.c:395` | HH_RB_TEST=1 loads the real DSO_GRENADE.ASB once a level's collision tree is up.  Nothing in this port throws a grenade yet, and all three scripts that use this family (DSO_GRENADE, DECOY, DSO_XMUSTCAN) are on-demand … |
| `HH_RB_TRACE` | `src/rigid_body.c:55` | HH_RB_TRACE=1 logs pool activity.  Off by default: DSO_GRENADE.ASB pushes up to 100 bounding vertices per definition in a loop, so a per-vertex line would bury the log. |
| `HH_RES_SCOPE_TEST` | `src/asb_api.c:1154` | HH_RES_SCOPE_TEST=1 -- der Geltungsbereich an der einen Stelle geprueft, an der die Tabelle nachweislich leer ist: unmittelbar nach ihrem eigenen Loeschen. Die drei Skripte, die API[96]/[97] wirklich rufen (MAINMENU, … |
| `HH_ROOM_REPLACE_TEST` | `src/asb_api.c:25953` |  |
| `HH_ROOM_SPAWN_TEST` | `src/room_spawn.c:43` | FUN_8c06e9b0: `if (maske == 0) -1; else zufall % anzahl`. Der GANZE Wert entscheidet, nicht Bit 0 -- siehe Kopf. |
| `HH_ROOT_TRACE` | `src/root_motion.c:84` | The clip looped: the tail of the old pass, then the new one. |
| `HH_SAT_SELFTEST` | `src/asw_loader.c:3779` | (413) Selbsttest des Kontrasts. Vier Werte, und zwei davon muessen klemmen: +100 % treibt den hellsten Kanal auf 255 und den dunkelsten auf 0, -100 % zieht alle drei auf den Grauwert zusammen. |
| `HH_SAVE_AT` | `src/game_main.c:2733` | (678) A save from the outside: F5 writes slot 1 (the pause menu's DATA/SAVE page is the DC's way; this is the control), HH_SAVE_AT=<display frame> does the same headless. |
| `HH_SCRIPT_STATE` | `src/asb_vm.c:536` | HH_SCRIPT_STATE=<Namensteil> -- eine Zeile je Bild ueber den Zustand genau eines Skripts. Nur zum Messen. |
| `HH_SEARCHLIGHT_TEST` | `src/searchlight.c:567` |  |
| `HH_SEQ` | `src/asb_api.c:336` | `HH_SEQ=0` schaltet den Sequenzweg ab -- der Kontrollarm, der zeigt, was ohne ihn passiert waere. |
| `HH_SEQ_GUESS` | `src/asb_vm.c:2584` | Guess relative to the current position (1). The API takes a 1-based index and subtracts one, so pass what a script would pass. |
| `HH_SEQ_PARK_TEST` | `src/seq_puzzle.c:46` | HH_SEQ_PARK_TEST=1 -- the park/restore round trip, checked at construction time (the one moment the record is provably fresh, so the probe cannot disturb a run in progress; it puts the record back afterwards). It has … |
| `HH_SHADOW_TEST` | `src/asb_vm.c:2154`, `src/shadow_volume.c:178` |  |
| `HH_SHOOT_TEST` | `src/asb_api.c:12639` | (776) HH_SHOOT_TEST=<tick>[:<name part>] -- ten hits, ten ticks apart, on the first object with linked scripts (or the first whose name contains <name part>), damage 10, the hero as shooter, through the object-hit not… |
| `HH_SHOT` | `sdk/impl/kamui2.c:1676` | `HH_SHOT="<bild>:<pfad>"` -- ein Bild aufnehmen, gleich welche Szene laeuft. Der Haken sass frueher in `asb_vm.c`s Bildtakt und feuerte damit NUR in der Levelszene; `--scene 0` erzeugte gar kein Bild, und genau deshal… |
| `HH_SKILLPOINT_TEST` | `src/skillpoint_hud.c:317` | HH_SKILLPOINT_TEST=<score>: seed the counter with a real score so the panel has something to roll to, and print what each wheel actually resolves to for the first 40 frames. A value of 1 only prints. |
| `HH_SKILLPOINT_TICK` | `src/skillpoint_hud.c:322` | HH_SKILLPOINT_TEST=<score>: seed the counter with a real score so the panel has something to roll to, and print what each wheel actually resolves to for the first 40 frames. A value of 1 only prints. |
| `HH_SKINCULL` | `src/object.c:839` | (708) NOT culled: this path's strips come out wound the other way round from aob_loader.c's (S05_LAB's floors and ceilings vanish under mode 2, Jack's face under mode 1) -- a handedness question in the LINK matrices t… |
| `HH_SOFT_RESET` | `src/game_main.c:2754` | (674) The soft reset, FUN_8c0d1230 (from FUN_8c04ceac every frame): A+B+X+Y+Start held together -- DAT_8c151d64 = 1 so the title starts at PRESS START, then _syBtExit().  Here: the same title, through the level change… |
| `HH_SPAWN_TRACE` | `src/asb_api.c:3289`, `src/asb_api.c:3323` | (699) The type's model may sit in another archive than the open one (JackOnBike / BikeJack in RACE.AHF for the licence levels): swap it in for the load, as ui_marker.c and race_track.c do. |
| `HH_SPIDER_TEST` | `src/spider_pool.c:773` | Merkzettel fuer den Toetungsrueckruf im Test. |
| `HH_STICK` | `sdk/impl/kamui2.c:205` | HH_STICK="<frame>:<frames>:<x>:<y>[:<right trigger>],..." -- the left stick (and the right trigger) held from the given poll for that many polls; y = up is positive here, the SDL sign is applied.  (716): the test aid … |
| `HH_STRIPCULL` | `sdk/impl/kamui2.c:1873` | HH_STRIPCULL=<n> substitutes the object renderers' mode (a measurement aid) |
| `HH_TEXA_TEST` | `src/aob_loader.c:3227` |  |
| `HH_TEXT_TEST` | `src/ui_text.c:418` | HH_TEXT_TEST=1 stages a known subtitle and forces subtitles on, so the text layer can be seen headlessly at all. Everything in this file is script- or cutscene-driven, so on a bare level start it draws nothing -- and … |
| `HH_TEX_TRACE` | `src/aob_loader.c:2329` | HH_TEX_TRACE=1: a surface that will draw untextured (white) |
| `HH_TIMER_PER_FRAME` | `src/asb_vm.c:1209` | (677) The DC's whole game tick, FUN_8c04efe0 -- timer service FUN_8c0cef40, script executor, the 2D passes -- runs once per LOGIC tick at fps >> 1 = 30 (NTSC) / 25 (PAL) a second; FUN_8c0ceecc converts the scripts' se… |
| `HH_TITLE_DUMP` | `src/title_screen.c:215` |  |
| `HH_TITLE_MASK` | `src/title_screen.c:145` | HH_TITLE_MASK=<bits>: show exactly these widgets (W_* order), whatever the state -- the control for a screenshot of one layer. |
| `HH_TITLE_TEST` | `src/title_screen.c:286` | HH_TITLE_TEST="<frame>:<key>,..." -- the pad from the outside, for a headless walk through the states: keys s(tart) a b u(p) d(own) l(eft) r(ight), frames are this screen's own 30-Hz ticks. |
| `HH_TRAFFIC_FWD` | `src/traffic.c:237` | Vorwaerts ist **-z**, und das ist fuer diesen Port belegt, nicht angenommen: `mat4_look_at` (sh4math.c) setzt `m[2] = -f[0]`, `m[6] = -f[1]`, `m[10] = -f[2]` -- Zeile 2 der Rotation ist minus die Blickrichtung, ein Pu… |
| `HH_TRAFFIC_LEN3D` | `src/traffic.c:564` | Die Laenge misst das ROM in der BODENEBENE (`FUN_8c0a8198`, zwei `fsub` und ein `fmul`+`fmac`), nicht dreidimensional. Die erste Fassung hier nahm alle drei Achsen -- auf einer geneigten Strasse faehrt ein Fahrzeug da… |
| `HH_TRAFFIC_OFF` | `src/asb_vm.c:1799`, `src/traffic.c:402` | Kontrollarm des Selbsttests: derselbe Lauf, aber ohne Fahrzeuge. Steht hier und nicht im Selbsttest, damit wirklich der GANZE Pfad ausfaellt und nicht nur die Ausgabe. |
| `HH_TRAFFIC_ONLY` | `src/asb_vm.c:2132` | A/B-Probe: `HH_TRAFFIC_ONLY=1` schaltet in DIESEM Bild alles ab, was kein Fahrzeug ist. Erscheint der Verkehr danach im Bild, war er vorher verdeckt -- und das Bild zeigte eine Flaeche vor der Linse, nicht ein fehlend… |
| `HH_TRAFFIC_RING` | `src/traffic.c:108` | Der Ring aus (346)/(352)/(353): nachsetzen, wo eine Strasse den Rand des NAH-Trapezes kreuzt, abwerfen, wenn ein Fahrzeug das FERNE verlaesst. `HH_TRAFFIC_RING=0` faellt auf das alte Verhalten zurueck (zufaelliger Pol… |
| `HH_TRAFFIC_TEST` | `src/asb_vm.c:1790` | Verkehr: die Zahlen, nicht das Urteil. `HH_TRAFFIC_TEST=<bild>` druckt bei diesem Bild Strassenzahl, gesetzte Fahrzeuge, deren Positionen und die gezeichneten Schattenvierecke. `HH_TRAFFIC_OFF=1` ist der KONTROLLARM: … |
| `HH_UIMARKER_LOG` | `src/ui_marker.c:21` | `HH_UIMARKER_LOG=1` -- jeden Aufsatz und jedes Entfernen melden. Ohne das laesst sich "die APIs feuern nicht" nicht von "sie feuern und das Modul schweigt" unterscheiden -- genau der Fehlschluss aus (559), wo eine Pro… |
| `HH_UIMARKER_TEST` | `src/ui_marker.c:119` | ------------------------------------------------------------------ |
| `HH_USE_TEST` | `src/asb_api.c:8511` | (741) HH_USE_TEST="<Bild>:<Objektnummer>" -- Ereignis 6 ist der Kanal "ein Objekt wurde BENUTZT"; ohne eine Benutzungsgeste im Port gibt es keinen anderen Weg, den Handler bei instr 190 wirklich laufen zu lassen. Nur … |
| `HH_VCOL_SELFTEST` | `src/asw_loader.c:3832` |  |
| `HH_VIDEO_TEST` | `src/video_mode.c:35` |  |
| `HH_VRMENU_DUMP` | `src/vr_menu.c:307` | (683) the score bytes: FUN_8c09c322 reads the system file when no record is pending, then the loop over the 16 licences |
| `HH_VRMENU_MASK` | `src/vr_menu.c:131` | HH_VRMENU_MASK=<bits>: only these widgets, whatever the page |
| `HH_VRMENU_TEST` | `src/vr_menu.c:381` | (683) the score bytes: FUN_8c09c322 reads the system file when no record is pending, then the loop over the 16 licences if (arg) licence_sync_scores(g.from_title); fprintf(stderr, "[vrmenu] page 0: %d widgets%s\n", g.… |
| `HH_VR_TEST` | `src/vr_status.c:58` | ------------------------------------------------------------------ |
| `HH_VTX` | `sdk/impl/kamui2.c:1078` | Messsonde (`HH_VTX=1`): zaehlt je Kontext, wie viele Vertices ankommen, wie viele verworfen werden und in welchem Wertebereich sie liegen. Sie beantwortet die Frage aus todo (357) -- kommen aus der Levelszene ueberhau… |
| `HH_VTX_AT` | `sdk/impl/kamui2.c:1103`, `sdk/impl/kamui2.c:1120` | Messsonde (`HH_VTX=1`): zaehlt je Kontext, wie viele Vertices ankommen, wie viele verworfen werden und in welchem Wertebereich sie liegen. Sie beantwortet die Frage aus todo (357) -- kommen aus der Levelszene ueberhau… |
| `HH_WALK_TEST` | `src/game_main.c:2457` | HH_WALK_TEST=1: hold W from frame 150 to 450 (headless check of footsteps, run clip and facing). |
| `HH_WEAPON_TEST` | `src/player_fire.c:133` | (724) the DC's aim assist (weapon_table.c): a target whose lateral offset from the aim line stays inside the distance ramp wins over one that is merely inside the cone.  Used to PREFER, never to reject -- what FUN_8c1… |
| `HH_YIELD_FALLTHROUGH` | `src/asb_vm.c:569` | (633) A script that reached YIELD is PARKED until an event dispatch puts its PC on a handler again. That is FUN_8c0dc278's whole model: FUN_8c0ce44c looks the event up in the jump table, the loop runs to the next 0x15… |
| `HH_ZONE_FIND` | `src/asb_api.c:25554` | Per-frame ambience-zone event dispatcher -- the other half of FUN_8c04ec14 (see asb_room_check_triggers just below for its room-trigger half). Ground-truthed by reading FUN_8c04ec14 in full: iVar1 = FUN_8c0457d8(DAT_8… |
| `HH_ZONE_TRACE` | `src/asb_api.c:25569` |  |
