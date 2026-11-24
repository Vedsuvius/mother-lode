#ifndef AUDIO_OUTPUT_H
#define AUDIO_OUTPUT_H

#include "common.h"

/* The host's audio output, for 16-bit stereo samples. */
void AudioOutput_Open(u32 sample_rate);

/* Queues samples, left and right in turn, to play after those already queued. */
void AudioOutput_Write(const s16 *samples, u32 frame_count);

#endif /* AUDIO_OUTPUT_H */
