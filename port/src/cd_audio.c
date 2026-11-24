/* XA-ADPCM decoding, as psx-spx documents it. */
#include "cd_audio.h"

#include <string.h>

#include "spu.h"

/*
 * A raw sector: sync and header, then a subheader whose fourth byte is the
 * coding: bit 0 stereo, bit 2 half the sample rate, bit 4 eight bits a
 * sample. The audio follows as 18 sound groups of 128 bytes.
 */
#define SUBHEADER_CODING 19
#define AUDIO_OFFSET 24
#define CODING_STEREO 0x01
#define CODING_HALF_RATE 0x04
#define CODING_8_BIT 0x10
#define FULL_RATE 37800
#define HALF_RATE 18900
#define GROUPS_PER_SECTOR 18
#define GROUP_SIZE 128

/*
 * A sound group: 16 bytes of headers, then 28 words of samples. It has 8
 * sound units of 4-bit samples or 4 of 8-bit ones, each 28 samples long;
 * unit u's header is at byte 4 + u, and its sample s is nibble or byte u of
 * word s. In stereo, even units are left and odd ones right.
 */
#define GROUP_HEADERS_OFFSET 4
#define GROUP_SAMPLES_OFFSET 16
#define SAMPLES_PER_UNIT 28
#define UNITS_4_BIT 8
#define UNITS_8_BIT 4
#define WORD_SIZE 4
#define HEADER_SHIFT_MASK 0xF
#define HEADER_FILTER_SHIFT 4
#define HEADER_FILTER_MASK 0x3
#define SHIFT_MAX 12
#define SHIFT_OF_A_BAD_VALUE 9 /* what the hardware uses for shifts 13 to 15 */

/* The decoded sound waiting to be played: about half a second at the full rate. */
#define QUEUE_FRAMES 0x4000
#define MIX_UNIT 0x80

typedef struct Frame {
    s16 left;
    s16 right;
} Frame;

/* Each filter's weights for the last sample and the one before, in 64ths. */
static const s32 gFilterWeights[4][2] = {
    {0, 0},
    {60, 0},
    {115, -52},
    {98, -55},
};

static Frame gQueue[QUEUE_FRAMES];
static u32 gQueueStart;
static u32 gQueueCount;
static u32 gSampleRate;
/* How far into the next queued frame playback is, in units of 1 / SPU_SAMPLE_RATE of the source's samples. */
static u32 gPosition;
static Frame gLastPlayed;
/* The last two samples decoded for each channel, which the filters use. */
static s32 gHistory[2][2];
static u8 gMix[4];

void CdAudio_Reset(void) {
    gQueueCount = 0;
    gPosition = 0;
    gLastPlayed.left = 0;
    gLastPlayed.right = 0;
    memset(gHistory, 0, sizeof(gHistory));
}

void CdAudio_SetMix(u8 left_to_left, u8 left_to_right, u8 right_to_right, u8 right_to_left) {
    gMix[0] = left_to_left;
    gMix[1] = left_to_right;
    gMix[2] = right_to_right;
    gMix[3] = right_to_left;
}

static s16 CdAudio_Clamp16(s32 value) {
    if (value > 0x7FFF) {
        return 0x7FFF;
    }
    return value < -0x8000 ? -0x8000 : value;
}

/* Decodes a sound unit's 28 samples, through the filter with its channel's history. */
static void CdAudio_DecodeUnit(const u8 *group, u32 unit, s32 is_8_bit, s32 *history, s16 *output) {
    u8 header = group[GROUP_HEADERS_OFFSET + unit];
    s32 shift = header & HEADER_SHIFT_MASK;
    s32 filter = (header >> HEADER_FILTER_SHIFT) & HEADER_FILTER_MASK;
    u32 i;

    if (shift > SHIFT_MAX) {
        shift = SHIFT_OF_A_BAD_VALUE;
    }
    for (i = 0; i < SAMPLES_PER_UNIT; i++) {
        const u8 *word = &group[GROUP_SAMPLES_OFFSET + i * WORD_SIZE];
        s32 raw;
        s32 sample;

        if (is_8_bit) {
            raw = (s16)(word[unit] << 8);
        } else {
            u8 byte = word[unit / 2];

            raw = (s16)((unit % 2 ? byte >> 4 : byte & 0xF) << 12);
        }
        sample = (raw >> shift)
               + ((history[0] * gFilterWeights[filter][0] + history[1] * gFilterWeights[filter][1] + 32) >> 6);
        history[1] = history[0];
        history[0] = CdAudio_Clamp16(sample);
        output[i] = history[0];
    }
}

static void CdAudio_Queue(s16 left, s16 right) {
    Frame *frame;

    if (gQueueCount == QUEUE_FRAMES) {
        /* More has been decoded than played: drop the oldest, to keep up. */
        gQueueStart = (gQueueStart + 1) % QUEUE_FRAMES;
        gQueueCount--;
    }
    frame = &gQueue[(gQueueStart + gQueueCount) % QUEUE_FRAMES];
    frame->left = left;
    frame->right = right;
    gQueueCount++;
}

static void CdAudio_DecodeStereoGroup(const u8 *group, u32 units, s32 is_8_bit) {
    s16 left[SAMPLES_PER_UNIT];
    s16 right[SAMPLES_PER_UNIT];
    u32 unit;
    u32 i;

    for (unit = 0; unit < units; unit += 2) {
        CdAudio_DecodeUnit(group, unit, is_8_bit, gHistory[0], left);
        CdAudio_DecodeUnit(group, unit + 1, is_8_bit, gHistory[1], right);
        for (i = 0; i < SAMPLES_PER_UNIT; i++) {
            CdAudio_Queue(left[i], right[i]);
        }
    }
}

static void CdAudio_DecodeMonoGroup(const u8 *group, u32 units, s32 is_8_bit) {
    s16 samples[SAMPLES_PER_UNIT];
    u32 unit;
    u32 i;

    for (unit = 0; unit < units; unit++) {
        CdAudio_DecodeUnit(group, unit, is_8_bit, gHistory[0], samples);
        for (i = 0; i < SAMPLES_PER_UNIT; i++) {
            CdAudio_Queue(samples[i], samples[i]);
        }
    }
}

void CdAudio_DecodeSector(const u8 *sector) {
    u8 coding = sector[SUBHEADER_CODING];
    u32 group;

    s32 is_8_bit = coding & CODING_8_BIT;
    u32 units = is_8_bit ? UNITS_8_BIT : UNITS_4_BIT;

    gSampleRate = coding & CODING_HALF_RATE ? HALF_RATE : FULL_RATE;
    for (group = 0; group < GROUPS_PER_SECTOR; group++) {
        const u8 *sound_group = &sector[AUDIO_OFFSET + group * GROUP_SIZE];

        if (coding & CODING_STEREO) {
            CdAudio_DecodeStereoGroup(sound_group, units, is_8_bit);
        } else {
            CdAudio_DecodeMonoGroup(sound_group, units, is_8_bit);
        }
    }
}

void CdAudio_NextSample(s32 *left, s32 *right) {
    s32 disc_left;
    s32 disc_right;

    if (gQueueCount == 0) {
        *left = 0;
        *right = 0;
        return;
    }
    /* Between the last frame played and the next, as far as the position has come. */
    disc_left = gLastPlayed.left + (gQueue[gQueueStart].left - gLastPlayed.left) * (s32)gPosition / SPU_SAMPLE_RATE;
    disc_right = gLastPlayed.right + (gQueue[gQueueStart].right - gLastPlayed.right) * (s32)gPosition / SPU_SAMPLE_RATE;
    *left = (disc_left * gMix[0] + disc_right * gMix[3]) / MIX_UNIT;
    *right = (disc_right * gMix[2] + disc_left * gMix[1]) / MIX_UNIT;

    gPosition += gSampleRate;
    while (gPosition >= SPU_SAMPLE_RATE && gQueueCount > 0) {
        gPosition -= SPU_SAMPLE_RATE;
        gLastPlayed = gQueue[gQueueStart];
        gQueueStart = (gQueueStart + 1) % QUEUE_FRAMES;
        gQueueCount--;
    }
}
