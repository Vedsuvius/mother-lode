/* The host's audio output, through an SDL audio stream that feeds the default playback device. */
#include "audio_output.h"

#include <SDL3/SDL.h>

#include "port.h"

#define CHANNELS 2
#define FRAME_SIZE (CHANNELS * sizeof(s16))
/* Silence queued first, so that a late vblank doesn't leave the device with nothing to play: 46 ms. */
#define LEAD_IN_FRAMES 2048
/* With more than this still to play, about a fifth of a second, the port is ahead of the device: new sound is dropped. */
#define QUEUED_FRAMES_MAX 8192

static SDL_AudioStream *gStream;

void AudioOutput_Open(u32 sample_rate) {
    static const s16 lead_in[LEAD_IN_FRAMES * CHANNELS];
    SDL_AudioSpec format = {SDL_AUDIO_S16, CHANNELS, sample_rate};

    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        Port_Fatal("can't start SDL's audio (%s)", SDL_GetError());
    }
    gStream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &format, NULL, NULL);
    if (gStream == NULL) {
        Port_Fatal("can't open the audio output (%s)", SDL_GetError());
    }
    AudioOutput_Write(lead_in, LEAD_IN_FRAMES);
    /* A stream's device starts paused. */
    SDL_ResumeAudioStreamDevice(gStream);
}

void AudioOutput_Write(const s16 *samples, u32 frame_count) {
    if (SDL_GetAudioStreamQueued(gStream) > (int)(QUEUED_FRAMES_MAX * FRAME_SIZE)) {
        return;
    }
    SDL_PutAudioStreamData(gStream, samples, frame_count * FRAME_SIZE);
}
