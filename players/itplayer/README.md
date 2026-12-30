# IT player

A player for Impulse Tracker modules (.it) on the SPU. Convert a song with the `itconv` tool from PCSX-Redux, which writes two files: the song (patterns, instruments and sample headers, kept in main RAM while playing) and the samples (SPU ADPCM, uploaded by `IT_Load` and freeable afterwards). `itplayer.h` documents the song file format and the API; itconv's README lists what a song can use.

A song can have up to 64 pattern channels. They share the SPU's voices: a note takes one when it starts, and New Note Actions can leave it one in the background when the channel goes on to its next note. When all are taken, the quietest background note is cut for the new one, or the quietest note if none is in the background. `IT_Load` takes the number of voices the song can use, and leaves the others alone for sound effects.

The player runs the volume, panning and pitch envelopes, fadeout and vibratos once per tick. Sustain loops, which the SPU doesn't have, are done by moving a voice's repeat address at the key off. All the effects of the tracker are there, except for its resonant filter, which the SPU has nothing for.

In exchange, a song's MIDI macros can drive what the tracker doesn't have: noise, pitch modulation from the channel on the left, reverb, and the SPU's own ADSR envelopes.

The demo plays `song.psit` and `song.smp`, polled from timer 1 the same way as the other players' demos. The song is original, samples included, and under this repository's license; `make-demo-song.py` writes it, and says how to convert it.
