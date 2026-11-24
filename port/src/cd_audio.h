#ifndef CD_AUDIO_H
#define CD_AUDIO_H

#include "common.h"

/*
 * The CD drive's audio, which feeds the SPU's CD input: XA-ADPCM sectors
 * decoded, resampled to the SPU's 44.1 kHz, and mixed between the speakers
 * as DsMix sets. The hardware resamples with a 7-tap filter; the port
 * interpolates linearly.
 */

/* Forgets what is playing: done when the drive starts streaming somewhere new. */
void CdAudio_Reset(void);

/* Decodes a raw XA audio sector and queues its sound. */
void CdAudio_DecodeSector(const u8 *sector);

/*
 * How much of each of the disc's channels goes to each speaker, out of 0x80:
 * left to left, left to right, right to right, right to left.
 */
void CdAudio_SetMix(u8 left_to_left, u8 left_to_right, u8 right_to_right, u8 right_to_left);

/* The next sample of the drive's audio at 44.1 kHz; silence once what was decoded has run out. */
void CdAudio_NextSample(s32 *left, s32 *right);

#endif /* CD_AUDIO_H */
