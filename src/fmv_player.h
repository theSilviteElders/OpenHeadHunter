#ifndef HH_FMV_PLAYER_H
#define HH_FMV_PLAYER_H

/* fmv_player.c -- the story movies, API[438] (todo.md 630).
 *
 * Ground truth: FUN_8c09e904(name) sets the 60-Hz flag, game mode 4
 * (FUN_8c073870), vsync 1, builds "Scene%s.4xm" and drives the native 4XM
 * decoder cluster FUN_8c11e30c/9d2/bac/be0/ca4/b32/360 until the file ends
 * or the abort hook fires, then restores vsync 2 and the previous mode. The
 * call BLOCKS the script: nothing else in the game runs while a movie plays.
 *
 * The files sit in MOVIES/ next to AHFDATA/ on the GD-ROM (26 on cd1,
 * SCENE0.4XM .. SCENE45.4XM), RIFF 4XM, decodable by stock FFmpeg -- so
 * this port plays them the way asset_debug does: `ffmpeg` as a child
 * process, raw RGB frames and s16le audio through two pipes, the picture
 * clocked to the audio device (docs/formats.md, MOVIES; todo.md 598 for
 * the shorter-audio-than-video trap).
 *
 * What is mirrored: the blocking (the calling script waits, see
 * asb_script_is_blocked), the full-screen picture with its aspect kept,
 * the sound, and an abort on the confirm/cancel buttons. Not mirrored: the
 * mode switch and the AICA upload -- neither has a meaning here. Without
 * ffmpeg/ffprobe on the PATH the call logs once and returns at once, which
 * is also what HH_FMV=0 does (the control arm). */

/* 0 = playing (the caller should block), -1 = could not start. */
int  fmv_player_start(const char *scene_name);
/* (2029) FUN_8c09e904 returns when the film is over: nothing else runs under
 * it.  1 = the level must stand still.  HH_FMV_WORLD_RUNS=1 = alt. */
int  fmv_player_freezes(void);
void fmv_player_stop(void);
int  fmv_player_playing(void);
void fmv_player_tick(void);          /* per frame: pumps the pipes */
void fmv_player_init(void);          /* overlay hook, idempotent */
int  fmv_player_frames_shown(void);

#endif /* HH_FMV_PLAYER_H */
