#ifndef AUDIO_H
#define AUDIO_H

/*
 * The sound: the SPU's mix, made in step with the host's clock and played
 * through the host's audio output.
 */
void Audio_Init(void);

/*
 * Mixes the sound up to now. Done before every SPU register access, so that
 * a change to the SPU takes effect at the moment it is made.
 */
void Audio_CatchUp(void);

/* Plays the sound mixed so far. */
void Audio_Update(void);

#endif /* AUDIO_H */
