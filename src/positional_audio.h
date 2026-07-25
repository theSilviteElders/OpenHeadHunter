#ifndef HH_POSITIONAL_AUDIO_H
#define HH_POSITIONAL_AUDIO_H

/* 3D positional audio via OpenAL.
   Sources are created from ADP files found in the current AHF archive.
   SDL audio (audio64) continues to handle 2D ambient loops in parallel. */

void pos_audio_init(void);
void pos_audio_shutdown(void);

/* Update listener transform — call each frame after camera_apply().
   Forward and up vectors are passed explicitly so the caller controls orientation. */
void pos_audio_update_listener(float x,  float y,  float z,
                               float fx, float fy, float fz,
                               float ux, float uy, float uz);

/* Load and position a world-sound source.
   wsnd_name  — short dev-build hint (e.g. "Environment\COKE_Loop.wav"); the loader
                strips the dir, uppercases the stem, appends ".ADP" and searches
                the current AHF archive for a case-insensitive suffix match.
   ref_dist   — inner radius (full volume), max_dist — outer radius (silent).
   gain       — overall volume scale.
   loop       — non-zero for looping sources. */
void pos_audio_add_source(const char *wsnd_name,
                           float x, float y, float z,
                           float ref_dist, float max_dist, float gain,
                           int loop);

/* ---------------------------------------------------------------------
 * Script-driven emitters (ASB API[368]/[370]/[371]/[372]/[376]/[377]).
 *
 * The DC keeps a single 0x5c-byte-stride emitter pool that all six
 * registration APIs allocate into; each returns the slot index, which the
 * script stores and later hands to API[369] (stop) or API[375] (free).
 * These three calls are that pool's PC-side equivalent.
 *
 * `world_space` 0 reproduces the DC's non-positional emitter modes (type
 * bytes 9/10, selected when both radii are zero): the source is pinned to
 * the listener so it plays at constant volume regardless of camera.
 *
 * Returns a handle >= 0, or -1 if the sound could not be resolved/played.
 * Handles are only valid until pos_audio_clear_sources(). */
int  pos_audio_emitter_start(const char *wsnd_name,
                             float x, float y, float z,
                             float ref_dist, float max_dist, float gain,
                             int loop, int world_space);

/* API[369]: stop the emitter but leave the slot claimed. */
void pos_audio_emitter_stop(int handle);

/* API[375]: stop and release the slot for reuse. */
void pos_audio_emitter_free(int handle);

/* Stop and delete all AL sources + buffers (call before loading a new level). */
void pos_audio_clear_sources(void);

/* Returns 1 if OpenAL was initialised successfully. */
int  pos_audio_enabled(void);

#endif
