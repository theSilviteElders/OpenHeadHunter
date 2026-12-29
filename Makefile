CC ?= gcc
CFLAGS ?= -Wall -Wextra -g -O0
ifdef ASB_TRACE
CFLAGS += -DASB_TRACE
endif
CFLAGS += $(shell pkg-config --cflags sdl2 gl)
LDFLAGS += $(shell pkg-config --libs sdl2 gl) -lm -lopenal

SDK_OBJS = \
    sdk/impl/kamui2.o \
    sdk/impl/pvr_texture.o \
    sdk/impl/ahf_archive.o \
    sdk/impl/shinobi.o \
    sdk/impl/audio64.o \
    sdk/impl/adx.o \
    sdk/impl/sofdec.o \
    sdk/impl/sg_mwa.o \
    sdk/impl/sh4_runtime.o \
    sdk/impl/sh4math.o \
    sdk/impl/camera.o \
    sdk/impl/memory.o \
    sdk/impl/adpcm.o

SRC_OBJS = \
    src/main.o \
    src/config.o \
    src/paths.o \
    src/install.o \
    src/disc_image.o \
    src/vfs.o \
    src/game_init.o \
    src/game_main.o \
    src/game_state.o \
    src/ahf_manager.o \
    src/ahf_fileio.o \
    src/aob_loader.o \
    src/scene_manager.o \
    src/object.o \
    src/asw_loader.o \
    src/lighting.o \
    src/aoa_loader.o \
    src/cani_loader.o \
    src/acm_loader.o \
    src/acm_play.o \
    src/font2d.o \
    src/locale.o \
    src/ui_text.o \
    src/hud_radar.o \
    src/act_loader.o \
    src/act_sweep.o \
    src/act_poly_clip.o \
    src/act_vehicle.o \
    src/bike_profile.o \
    src/tracer.o \
    src/lockon_reticle.o \
    src/skidmark.o \
    src/idle_dimmer.o \
    src/apt_loader.o \
    src/ppf_loader.o \
    src/projectile.o \
    src/rigid_body.o \
    src/asb_fire.o \
    src/enemy_directive.o \
    src/enemy_nav.o \
    src/enemy_freeze.o \
    src/hit_record.o \
    src/rat_pool.o \
    src/dc_rng.o \
    src/footsteps.o \
    src/player_death.o \
    src/title_screen.o \
    src/vr_menu.o \
    src/licence_test.o \
    src/list_widget.o \
    src/anim_state.o src/crate_push.o src/race_track.o src/root_motion.o src/bike.o src/game_mode_flags.o src/camera_script.o src/hero_body.o src/world_sensors.o src/hero_input.o src/head_look.o src/hero_turn.o src/hero_gait.o src/hero_wall.o src/hero_target.o src/hero_aim_pose.o src/hero_weapon.o src/quick_select.o src/body_push.o src/hero_gear.o src/hero_hand.o src/aica_reverb.o src/reverb_send.o src/hero_stealth.o src/hero_trace.o src/hero_fuzz.o src/obj_use.o src/music_fade.o src/patrol_halt.o src/obj_tween.o src/enemy_alert.o src/leila_help.o src/room_spawn.o src/particle_fx.o src/enemy_head.o src/weapon_table.o src/hero_hit.o src/rumble.o src/level_flags.o \
    src/save_game.o \
    src/player_fire.o \
    src/mine_pool.o \
    src/grenade_pool.o \
    src/missile_pool.o \
    src/greywolf_cannon.o \
    src/deck_boss.o \
    src/laser_gate.o \
    src/light_anim.o \
    src/adam2_weapons.o src/adam3_finale.o src/adam1_pipes.o \
    src/hero_mine.o \
    src/map_hud.o \
    src/push_grid.o \
    src/asset_index.o \
    src/txt_loader.o \
    src/seq_loader.o \
    src/aad_loader.o \
    src/screen_fade.o \
    src/player_hp.o \
    src/hud_gauge.o \
    src/letterbox.o \
    src/fmv_player.o \
    src/agd_loader.o \
    src/agd_parse.o \
    src/loat_marker.o \
    src/laser_sight.o \
    src/bike_drive.o \
    src/hud_sprite.o \
    src/skillpoint_hud.o \
    src/inventory.o \
    src/document_db.o \
    src/licence.o \
    src/counter_widget.o \
    src/seq_puzzle.o \
    src/spider_pool.o \
    src/spider_view.o \
    src/searchlight.o \
    src/aquadome_fight.o \
    src/glow_pool.o \
    src/glow_draw.o \
    src/vr_status.o \
    src/shadow_volume.o \
    src/race_gate.o \
    src/avt_loader.o \
    src/ama_loader.o \
    src/morph_anim.o \
    src/follow_job.o \
    src/ui_marker.o \
    src/pause_menu.o \
    src/objectives.o \
    src/txt_layout.o \
    src/document_screen.o \
    src/menu_options.o \
    src/anim_slot_check.o \
    src/obj_by_name.o \
    src/fake_soldier.o \
    src/video_mode.o \
    src/interaction_mode.o \
    src/choice_menu.o \
    src/redfight.o \
    src/ship_puzzle.o \
    src/safe_puzzle.o \
    src/end_credits.o \
    src/game_stats.o \
    src/bankhack.o \
    src/bankhack_ui.o \
    src/keycard_vignette.o \
    src/hero_grenade.o \
    src/decoy_pool.o \
    src/hero_crouch.o \
    src/hero_roll.o \
    src/hero_action.o \
    src/hero_stairs.o \
    src/hero_fall.o \
    src/impact_fx.o \
    src/decal.o \
    src/pose_root.o \
    src/hull_world.o \
    src/interaction_ui.o \
    src/punch_grid.o src/radio_screen.o \
    src/puzzle_input.o \
    src/music.o \
    src/object_type.o \
    src/ped_path.o \
    src/traffic.o \
    src/indicator.o \
    src/use_prompt.o \
    src/player_control.o \
    src/positional_audio.o \
    src/asb_vm.o \
    src/asb_api.o \
    src/debug_overlay.o

AOB_VIEWER_DIR  := sdk/external/aob_viewer
AOB_VIEWER_OBJS := \
    $(AOB_VIEWER_DIR)/main.o \
    $(AOB_VIEWER_DIR)/aob_parser.o \
    $(AOB_VIEWER_DIR)/aob_export.o \
    $(AOB_VIEWER_DIR)/aob_anim.o \
    $(AOB_VIEWER_DIR)/renderer.o \
    $(AOB_VIEWER_DIR)/shader.o \
    sdk/impl/pvr_texture.o \
    src/config.o \
    src/paths.o \
    src/vfs.o

.PHONY: all clean

all: headhunter aob_viewer pvr_to_ppm font_preview aob_preview scene_preview aob_walk aoa_walk acm_walk adp_walk asset_debug

headhunter: $(SDK_OBJS) $(SRC_OBJS)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

aob_viewer: $(AOB_VIEWER_OBJS)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

pvr_to_ppm: tools/pvr_to_ppm.o sdk/impl/pvr_texture.o
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

font_preview: tools/font_preview.o src/font2d.o src/vfs.o sdk/impl/pvr_texture.o
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

# Renders one .AOB through the GAME's loader and renderer (not aob_viewer's
# independent pair), so it needs the same object set the game does.
scene_preview: tools/scene_preview.o $(SDK_OBJS) $(filter-out src/main.o,$(SRC_OBJS))
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

aob_preview: tools/aob_preview.o $(SDK_OBJS) $(filter-out src/main.o,$(SRC_OBJS))
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

# aob_walk -- Parserstatistik ueber viele .AOB, ohne Fenster. Haengt an
# denselben Objekten wie aob_preview, weil src/aob_loader.c seinerseits an
# der SDK-Schicht haengt; gestartet wird trotzdem nichts davon.
# aoa_walk -- Parserstatistik ueber viele .AOA, mit dem unabhaengigen Leser
# aus sdk/external/aob_viewer (siehe (436)).
aoa_walk: tools/aoa_walk.o sdk/external/aob_viewer/aob_anim.o sdk/external/aob_viewer/aob_parser.o
	$(CC) $(CFLAGS) -o $@ $^ -lm

# acm_walk -- Vollstaendigkeitsprobe ueber alle .ACM. Haengt nur an
# src/acm_loader.o, kein SDL/GL noetig.
# adp_walk -- Korpusprobe ueber die .ADP-Stroeme, mit dem echten Dekoder.
tools/adp_walk.o: tools/adp_walk.c
	$(CC) $(CFLAGS) -Isdk/include -Isrc -c -o $@ $<

adp_walk: tools/adp_walk.o sdk/impl/audio64.o sdk/impl/adpcm.o sdk/impl/adx.o src/vfs.o
	$(CC) $(CFLAGS) -o $@ $^ $(shell pkg-config --libs sdl2) -lm

# asset_debug -- interaktives Sichtgeraet fuer .AOB/.AOA, .ADP und .4XM
# (todo_2026-10-09.md). Haengt am FREISTEHENDEN Leser aus
# sdk/external/aob_viewer -- der Lader des Spiels kennt nur Archivpfade, nicht
# das entpackte assets/. Der .ADP-Dekoder kommt dagegen aus sdk/impl (derselbe
# Weg, den das Spiel geht); dessen Archivschicht wird im Werkzeug mit
# Attrappen erfuellt, wie in tools/adp_walk.c. Der Film laeuft ueber ffmpeg
# als Unterprozess -- daher keine libav-Bauabhaengigkeit.
tools/asset_debug.o: tools/asset_debug.c $(AOB_VIEWER_HEADERS) $(SDK_HEADERS)
	$(CC) $(CFLAGS) -I$(AOB_VIEWER_DIR) -Isdk/include -Isrc -c -o $@ $<

asset_debug: tools/asset_debug.o \
    $(AOB_VIEWER_DIR)/aob_parser.o $(AOB_VIEWER_DIR)/aob_anim.o \
    $(AOB_VIEWER_DIR)/renderer.o $(AOB_VIEWER_DIR)/shader.o \
    sdk/impl/pvr_texture.o sdk/impl/audio64.o sdk/impl/adpcm.o sdk/impl/adx.o \
    src/config.o src/paths.o src/vfs.o
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

tools/txt_walk.o: tools/txt_walk.c
	$(CC) $(CFLAGS) -Isrc -c -o $@ $<

# txt_walk -- Korpusprobe ueber die Rich-Text-Dokumente. Haengt nur an
# src/txt_loader.o, kein SDL/GL noetig.
txt_walk: tools/txt_walk.o src/txt_loader.o src/vfs.o
	$(CC) $(CFLAGS) -o $@ $^

acm_walk: tools/acm_walk.o src/acm_loader.o src/vfs.o
	$(CC) $(CFLAGS) -o $@ $^

aob_walk: tools/aob_walk.o $(SDK_OBJS) $(filter-out src/main.o,$(SRC_OBJS))
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

SDK_HEADERS := $(wildcard sdk/include/*.h)
SRC_HEADERS := $(wildcard src/*.h)

sdk/impl/%.o: sdk/impl/%.c $(SDK_HEADERS) $(SRC_HEADERS)
	$(CC) $(CFLAGS) -Isdk/include -Isrc -c -o $@ $<

src/%.o: src/%.c $(SRC_HEADERS) $(SDK_HEADERS)
	$(CC) $(CFLAGS) -Isdk/include -c -o $@ $<

AOB_VIEWER_HEADERS := $(wildcard $(AOB_VIEWER_DIR)/*.h)

# -Isrc is only for config.h/paths.h (the shared output-path layer); the
# viewer's parser and renderer stay its own.
$(AOB_VIEWER_DIR)/%.o: $(AOB_VIEWER_DIR)/%.c $(AOB_VIEWER_HEADERS)
	$(CC) $(CFLAGS) -I$(AOB_VIEWER_DIR) -Isrc -c -o $@ $<

tools/pvr_to_ppm.o: tools/pvr_to_ppm.c $(SDK_HEADERS)
	$(CC) $(CFLAGS) -Isdk/include -c -o $@ $<

tools/font_preview.o: tools/font_preview.c $(SRC_HEADERS) $(SDK_HEADERS)
	$(CC) $(CFLAGS) -Isdk/include -Isrc -c -o $@ $<

tools/scene_preview.o: tools/scene_preview.c $(SRC_HEADERS) $(SDK_HEADERS)
	$(CC) $(CFLAGS) $(SDL_CFLAGS) -Isdk/include -Isrc -c -o $@ $<

tools/aob_preview.o: tools/aob_preview.c $(SRC_HEADERS) $(SDK_HEADERS)
	$(CC) $(CFLAGS) -Isdk/include -Isrc -c -o $@ $<

clean:
	rm -f headhunter aob_viewer pvr_to_ppm font_preview aob_preview scene_preview asset_debug $(SDK_OBJS) $(SRC_OBJS) $(AOB_VIEWER_OBJS) tools/pvr_to_ppm.o tools/font_preview.o tools/aob_preview.o tools/scene_preview.o tools/asset_debug.o
