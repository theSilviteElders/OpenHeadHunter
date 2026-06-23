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

/* Stop and delete all AL sources + buffers (call before loading a new level). */
void pos_audio_clear_sources(void);

/* Returns 1 if OpenAL was initialised successfully. */
int  pos_audio_enabled(void);

#endif
