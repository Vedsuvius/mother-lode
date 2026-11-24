/*
 * The SPU, following psx-spx's description of the hardware: its registers,
 * ADPCM decoding, ADSR envelopes, volume sweeps, pitch modulation, noise,
 * interpolation, reverb, mixing and its interrupt. Where psx-spx leaves out
 * how values are rounded, the port rounds as DuckStation does. The code is
 * the port's own: where it names another emulator, it follows what that
 * emulator found the hardware does.
 */
#include "spu.h"

#include "cd_audio.h"
#include "interrupts.h"
#include "port.h"

#include <string.h>

#define SPU_RAM_SIZE 0x80000
#define VOICE_COUNT 24

/* Register offsets. Each voice has 16 bytes of registers, one voice after another from 0. */
#define VOICE_REGISTERS_SIZE 0x10
#define VOICE_REGISTERS_END (VOICE_COUNT * VOICE_REGISTERS_SIZE)
#define VOICE_VOLUME_LEFT 0x0
#define VOICE_VOLUME_RIGHT 0x2
#define VOICE_PITCH 0x4
#define VOICE_START_ADDRESS 0x6
#define VOICE_ADSR_LOW 0x8
#define VOICE_ADSR_HIGH 0xA
#define VOICE_ENVELOPE 0xC
#define VOICE_REPEAT_ADDRESS 0xE
#define MAIN_VOLUME_LEFT 0x180
#define MAIN_VOLUME_RIGHT 0x182
#define REVERB_OUTPUT_VOLUME 0x184 /* EVOLL, then EVOLR */
#define KEY_ON_LOW 0x188
#define KEY_ON_HIGH 0x18A
#define KEY_OFF_LOW 0x18C
#define KEY_OFF_HIGH 0x18E
#define PITCH_MODULATION_LOW 0x190
#define PITCH_MODULATION_HIGH 0x192
#define NOISE_ON_LOW 0x194
#define NOISE_ON_HIGH 0x196
#define REVERB_ON_LOW 0x198
#define REVERB_ON_HIGH 0x19A
#define END_FLAGS_LOW 0x19C
#define END_FLAGS_HIGH 0x19E
#define REVERB_BUFFER_START 0x1A2 /* ESA */
#define IRQ_ADDRESS 0x1A4
#define TRANSFER_ADDRESS 0x1A6
#define TRANSFER_FIFO 0x1A8
#define CONTROL 0x1AA
#define STATUS 0x1AE
#define CD_VOLUME_LEFT 0x1B0
#define CD_VOLUME_RIGHT 0x1B2
#define MAIN_CURRENT_VOLUME_LEFT 0x1B8
#define MAIN_CURRENT_VOLUME_RIGHT 0x1BA
#define VOICE_CURRENT_VOLUMES 0x200 /* each voice's left volume as it is now, then its right */
#define VOICE_CURRENT_VOLUMES_SIZE 0x4
#define VOICE_CURRENT_VOLUMES_END (VOICE_CURRENT_VOLUMES + VOICE_COUNT * VOICE_CURRENT_VOLUMES_SIZE)
#define REGISTER_SPACE_SIZE 0x400

/*
 * The reverb's settings, with psx-spx's names. Addresses are offsets from
 * the reverb's current place in its buffer, in ADDRESS_UNITs. Where a
 * setting is a pair, the left channel's comes first and the right's
 * follows it, REVERB_RIGHT on.
 */
#define REVERB_APF1_DISTANCE 0x1C0     /* dAPF1 */
#define REVERB_APF2_DISTANCE 0x1C2     /* dAPF2 */
#define REVERB_REFLECTION_VOLUME 0x1C4 /* vIIR */
#define REVERB_COMB1_VOLUME 0x1C6      /* vCOMB1 */
#define REVERB_COMB2_VOLUME 0x1C8      /* vCOMB2 */
#define REVERB_COMB3_VOLUME 0x1CA      /* vCOMB3 */
#define REVERB_COMB4_VOLUME 0x1CC      /* vCOMB4 */
#define REVERB_WALL_VOLUME 0x1CE       /* vWALL */
#define REVERB_APF1_VOLUME 0x1D0       /* vAPF1 */
#define REVERB_APF2_VOLUME 0x1D2       /* vAPF2 */
#define REVERB_SAME_SIDE_TARGET 0x1D4  /* mLSAME, mRSAME */
#define REVERB_COMB1_SOURCE 0x1D8      /* mLCOMB1, mRCOMB1 */
#define REVERB_COMB2_SOURCE 0x1DC      /* mLCOMB2, mRCOMB2 */
#define REVERB_SAME_SIDE_SOURCE 0x1E0  /* dLSAME, dRSAME */
#define REVERB_OTHER_SIDE_TARGET 0x1E4 /* mLDIFF, mRDIFF */
#define REVERB_COMB3_SOURCE 0x1E8      /* mLCOMB3, mRCOMB3 */
#define REVERB_COMB4_SOURCE 0x1EC      /* mLCOMB4, mRCOMB4 */
#define REVERB_OTHER_SIDE_SOURCE 0x1F0 /* dLDIFF, dRDIFF */
#define REVERB_APF1_TARGET 0x1F4       /* mLAPF1, mRAPF1 */
#define REVERB_APF2_TARGET 0x1F8       /* mLAPF2, mRAPF2 */
#define REVERB_INPUT_VOLUME 0x1FC      /* vLIN, vRIN */
#define REVERB_RIGHT 0x2

/* A pair of registers holds a bit for each voice: voices 0 to 15 in the low one, 16 to 23 in the high. */
#define VOICES_IN_LOW_REGISTER 16

/* Addresses in SPU RAM are given in units of 8 bytes. */
#define ADDRESS_UNIT 8

/* CONTROL's bits. */
#define CONTROL_UNMUTED 0x4000
#define CONTROL_CD_AUDIO_ON 0x1
#define CONTROL_CD_AUDIO_REVERB 0x4
#define CONTROL_IRQ_ENABLED 0x40
#define CONTROL_REVERB_WRITES 0x80 /* without it the reverb still plays its buffer, but stops writing to it */
#define CONTROL_NOISE_STEP_SHIFT 8
#define CONTROL_NOISE_SHIFT_SHIFT 10
/* STATUS shows the low bits of CONTROL as the mode the SPU is in, and whether it has raised its interrupt. */
#define STATUS_MODE_MASK 0x3F
#define STATUS_IRQ_FLAG 0x40

/*
 * A volume register: with bit 15 clear, a fixed volume, halved in the 15
 * bits below. With it set, a sweep, which moves the volume a little each
 * sample as an envelope phase moves its level: bit 14 exponential, bit 13
 * decreasing, bit 12 a negative phase, and bits 6-0 the rate.
 */
#define VOLUME_SWEEP 0x8000
#define SWEEP_EXPONENTIAL 0x4000
#define SWEEP_DECREASING 0x2000
#define SWEEP_NEGATIVE_PHASE 0x1000
#define SWEEP_RATE_MASK 0x7F
#define VOLUME_MIN -0x8000
#define VOLUME_MAX 0x7FFF

/* Pitch: 0x1000 plays a voice's samples at 44.1 kHz; the SPU plays no faster than 0x3FFF. */
#define PITCH_UNIT 0x1000
#define PITCH_MAX 0x3FFF
/*
 * Pitch modulation scales a voice's pitch by the output of the voice
 * before it, offset by this: from nothing at its lowest to twice the pitch
 * at its highest. Voice 0 has no voice before it, so its bit does nothing.
 */
#define MODULATION_OFFSET 0x8000
#define VOICE_0_BIT 0x1

/*
 * ADPCM: 16-byte blocks of 28 samples, each block a header byte (bits 0-3
 * the shift, bits 4-6 the filter), a flags byte, then the samples' 4-bit
 * values, low nibble first.
 */
#define BLOCK_SIZE 16
#define SAMPLES_PER_BLOCK 28
#define BLOCK_HEADER_SIZE 2
#define SHIFT_MASK 0xF
#define SHIFT_MAX 12
#define SHIFT_OF_A_BAD_VALUE 9 /* what the hardware uses for shifts 13 to 15 */
#define FILTER_SHIFT 4
#define FILTER_MASK 0x7
#define FILTER_COUNT 5
#define FLAG_LOOP_END 0x1    /* go to the repeat address after this block */
#define FLAG_LOOP_REPEAT 0x2 /* ...and keep playing; without it the voice stops */
#define FLAG_LOOP_START 0x4  /* this block becomes the repeat address */

/*
 * Voices interpolate between samples along a gaussian curve, through a
 * window of four: the sample playing and the three before it, which can be
 * the last of the block before. A phase between samples is the top 8 bits
 * of the pitch counter's 12.
 */
#define INTERPOLATION_WINDOW 4
#define SAMPLES_KEPT (INTERPOLATION_WINDOW - 1)
#define GAUSSIAN_PHASES 0x100
#define GAUSSIAN_PHASE_SHIFT 4
/* A voice keyed on starts its first block a window in, past the zeros it keeps (as DuckStation has it). */
#define KEY_ON_SAMPLE_INDEX SAMPLES_KEPT

/* Envelope levels and the rates they move at. */
#define LEVEL_MAX 0x7FFF
#define LEVEL_EXPONENTIAL_SLOWDOWN 0x6000 /* exponential attacks slow down above this */
#define SLOWDOWN_FACTOR 4
#define RATE_SHIFT_UNSCALED 11
#define SUSTAIN_LEVEL_UNIT 0x800
#define INCREASE_STEP_BASE 7  /* steps 0 to 3 give +7 to +4 */
#define DECREASE_STEP_BASE -8 /* steps 0 to 3 give -8 to -5 */

/* The noise generator's clock, from CONTROL's bits: 0x20000 >> shift, counted down by 4 + step a sample. */
#define NOISE_TIMER_BASE 0x20000
#define NOISE_STEP_BASE 4

/*
 * The reverb runs at half the rate, 22.05 kHz, both channels on every
 * other sample as Mednafen has it (psx-spx has them take turns). Its input
 * and output are resampled through a 39-tap FIR filter, whose taps are in
 * 0x8000ths; the middle one is a half. They are 0 but for the middle one
 * and every other one from the first.
 */
#define REVERB_VOLUME_ONE 0x8000
#define CHANNEL_LEFT 0
#define CHANNEL_RIGHT 1
#define CHANNEL_COUNT 2
#define REVERB_FILTER_TAPS 39
#define REVERB_FILTER_MIDDLE ((REVERB_FILTER_TAPS - 1) / 2)
#define REVERB_FILTER_SHIFT 15
#define REVERB_HISTORY 64 /* above REVERB_FILTER_TAPS; a power of 2, so u32 positions wrap past 0 correctly */
#define HALFWORDS_PER_ADDRESS_UNIT (ADDRESS_UNIT / sizeof(u16))

typedef enum EnvelopePhase {
    PHASE_OFF,
    PHASE_ATTACK,
    PHASE_DECAY,
    PHASE_SUSTAIN,
    PHASE_RELEASE
} EnvelopePhase;

/* A volume as the SPU has it now: as its register set it, and moved on since by the register's sweep, if any. */
typedef struct CurrentVolume {
    s32 level;      /* VOLUME_MIN to VOLUME_MAX */
    s32 sweep_wait; /* samples until the sweep next moves the level */
} CurrentVolume;

typedef struct Voice {
    u32 address;        /* the block playing, in bytes */
    u32 repeat_address; /* in bytes */
    u32 pitch_counter;  /* how far into the current sample, in PITCH_UNITs */
    s16 samples[SAMPLES_KEPT + SAMPLES_PER_BLOCK]; /* the block's, after the last few of the block before */
    u32 sample_index;   /* where the interpolation window starts */
    s16 history[2];     /* the last two decoded, which the filters use */
    u8 block_flags;
    EnvelopePhase phase;
    s32 level;
    s32 envelope_wait;  /* samples until the envelope next moves */
    CurrentVolume volumes[CHANNEL_COUNT];
} Voice;

/* How an envelope phase moves the level. */
typedef struct EnvelopeRate {
    s32 exponential;
    s32 decreasing;
    s32 shift;
    s32 step;
} EnvelopeRate;

/*
 * A reverb channel's last samples at 44.1 kHz, for the resampling filter.
 * Each is kept twice, REVERB_HISTORY apart, so that the filter's window is
 * always in one piece, which the compiler can then vectorize.
 */
typedef struct ReverbChannel {
    s16 input[2 * REVERB_HISTORY];
    s16 output[2 * REVERB_HISTORY]; /* the reverb's output, with a 0 between each sample of it */
} ReverbChannel;

static u8 gRam[SPU_RAM_SIZE];
static u16 gRegisters[REGISTER_SPACE_SIZE / sizeof(u16)];
static Voice gVoices[VOICE_COUNT];
static CurrentVolume gMainVolumes[CHANNEL_COUNT];
static u32 gEndFlags;
static s32 gIrqFlag; /* the SPU has raised its interrupt, and the game hasn't yet acknowledged it */
static u32 gTransferAddress;
static s32 gNoiseTimer;
static s16 gNoiseLevel;
static ReverbChannel gReverbChannels[CHANNEL_COUNT];
static u32 gReverbHistoryPosition;
static u32 gReverbBufferStart;    /* in halfwords */
static u32 gReverbBufferPosition; /* in halfwords from its start */

static const s16 gReverbFilter[REVERB_FILTER_TAPS] = {
    -0x0001, 0, 0x0002, 0, -0x000A, 0, 0x0023, 0, -0x0067, 0, 0x010A, 0, -0x0268, 0, 0x0534, 0, -0x0B90, 0, 0x2806,
    0x4000,
    0x2806, 0, -0x0B90, 0, 0x0534, 0, -0x0268, 0, 0x010A, 0, -0x0067, 0, 0x0023, 0, -0x000A, 0, 0x0002, 0, -0x0001,
};

/*
 * The hardware's interpolation curve, as psx-spx lists it, in 0x8000ths. At each phase, the window's samples from the oldest
 * take the weights at GAUSSIAN_PHASES - 1 - phase, 2 * GAUSSIAN_PHASES - 1
 * - phase, GAUSSIAN_PHASES + phase and phase.
 */
static const s16 gGaussianWeights[2 * GAUSSIAN_PHASES] = {
    -0x0001, -0x0001, -0x0001, -0x0001, -0x0001, -0x0001, -0x0001, -0x0001,
    -0x0001, -0x0001, -0x0001, -0x0001, -0x0001, -0x0001, -0x0001, -0x0001,
    0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0001,
    0x0001, 0x0001, 0x0001, 0x0002, 0x0002, 0x0002, 0x0003, 0x0003,
    0x0003, 0x0004, 0x0004, 0x0005, 0x0005, 0x0006, 0x0007, 0x0007,
    0x0008, 0x0009, 0x0009, 0x000A, 0x000B, 0x000C, 0x000D, 0x000E,
    0x000F, 0x0010, 0x0011, 0x0012, 0x0013, 0x0015, 0x0016, 0x0018,
    0x0019, 0x001B, 0x001C, 0x001E, 0x0020, 0x0021, 0x0023, 0x0025,
    0x0027, 0x0029, 0x002C, 0x002E, 0x0030, 0x0033, 0x0035, 0x0038,
    0x003A, 0x003D, 0x0040, 0x0043, 0x0046, 0x0049, 0x004D, 0x0050,
    0x0054, 0x0057, 0x005B, 0x005F, 0x0063, 0x0067, 0x006B, 0x006F,
    0x0074, 0x0078, 0x007D, 0x0082, 0x0087, 0x008C, 0x0091, 0x0096,
    0x009C, 0x00A1, 0x00A7, 0x00AD, 0x00B3, 0x00BA, 0x00C0, 0x00C7,
    0x00CD, 0x00D4, 0x00DB, 0x00E3, 0x00EA, 0x00F2, 0x00FA, 0x0101,
    0x010A, 0x0112, 0x011B, 0x0123, 0x012C, 0x0135, 0x013F, 0x0148,
    0x0152, 0x015C, 0x0166, 0x0171, 0x017B, 0x0186, 0x0191, 0x019C,
    0x01A8, 0x01B4, 0x01C0, 0x01CC, 0x01D9, 0x01E5, 0x01F2, 0x0200,
    0x020D, 0x021B, 0x0229, 0x0237, 0x0246, 0x0255, 0x0264, 0x0273,
    0x0283, 0x0293, 0x02A3, 0x02B4, 0x02C4, 0x02D6, 0x02E7, 0x02F9,
    0x030B, 0x031D, 0x0330, 0x0343, 0x0356, 0x036A, 0x037E, 0x0392,
    0x03A7, 0x03BC, 0x03D1, 0x03E7, 0x03FC, 0x0413, 0x042A, 0x0441,
    0x0458, 0x0470, 0x0488, 0x04A0, 0x04B9, 0x04D2, 0x04EC, 0x0506,
    0x0520, 0x053B, 0x0556, 0x0572, 0x058E, 0x05AA, 0x05C7, 0x05E4,
    0x0601, 0x061F, 0x063E, 0x065C, 0x067C, 0x069B, 0x06BB, 0x06DC,
    0x06FD, 0x071E, 0x0740, 0x0762, 0x0784, 0x07A7, 0x07CB, 0x07EF,
    0x0813, 0x0838, 0x085D, 0x0883, 0x08A9, 0x08D0, 0x08F7, 0x091E,
    0x0946, 0x096F, 0x0998, 0x09C1, 0x09EB, 0x0A16, 0x0A40, 0x0A6C,
    0x0A98, 0x0AC4, 0x0AF1, 0x0B1E, 0x0B4C, 0x0B7A, 0x0BA9, 0x0BD8,
    0x0C07, 0x0C38, 0x0C68, 0x0C99, 0x0CCB, 0x0CFD, 0x0D30, 0x0D63,
    0x0D97, 0x0DCB, 0x0E00, 0x0E35, 0x0E6B, 0x0EA1, 0x0ED7, 0x0F0F,
    0x0F46, 0x0F7F, 0x0FB7, 0x0FF1, 0x102A, 0x1065, 0x109F, 0x10DB,
    0x1116, 0x1153, 0x118F, 0x11CD, 0x120B, 0x1249, 0x1288, 0x12C7,
    0x1307, 0x1347, 0x1388, 0x13C9, 0x140B, 0x144D, 0x1490, 0x14D4,
    0x1517, 0x155C, 0x15A0, 0x15E6, 0x162C, 0x1672, 0x16B9, 0x1700,
    0x1747, 0x1790, 0x17D8, 0x1821, 0x186B, 0x18B5, 0x1900, 0x194B,
    0x1996, 0x19E2, 0x1A2E, 0x1A7B, 0x1AC8, 0x1B16, 0x1B64, 0x1BB3,
    0x1C02, 0x1C51, 0x1CA1, 0x1CF1, 0x1D42, 0x1D93, 0x1DE5, 0x1E37,
    0x1E89, 0x1EDC, 0x1F2F, 0x1F82, 0x1FD6, 0x202A, 0x207F, 0x20D4,
    0x2129, 0x217F, 0x21D5, 0x222C, 0x2282, 0x22DA, 0x2331, 0x2389,
    0x23E1, 0x2439, 0x2492, 0x24EB, 0x2545, 0x259E, 0x25F8, 0x2653,
    0x26AD, 0x2708, 0x2763, 0x27BE, 0x281A, 0x2876, 0x28D2, 0x292E,
    0x298B, 0x29E7, 0x2A44, 0x2AA1, 0x2AFF, 0x2B5C, 0x2BBA, 0x2C18,
    0x2C76, 0x2CD4, 0x2D33, 0x2D91, 0x2DF0, 0x2E4F, 0x2EAE, 0x2F0D,
    0x2F6C, 0x2FCC, 0x302B, 0x308B, 0x30EA, 0x314A, 0x31AA, 0x3209,
    0x3269, 0x32C9, 0x3329, 0x3389, 0x33E9, 0x3449, 0x34A9, 0x3509,
    0x3569, 0x35C9, 0x3629, 0x3689, 0x36E8, 0x3748, 0x37A8, 0x3807,
    0x3867, 0x38C6, 0x3926, 0x3985, 0x39E4, 0x3A43, 0x3AA2, 0x3B00,
    0x3B5F, 0x3BBD, 0x3C1B, 0x3C79, 0x3CD7, 0x3D35, 0x3D92, 0x3DEF,
    0x3E4C, 0x3EA9, 0x3F05, 0x3F62, 0x3FBD, 0x4019, 0x4074, 0x40D0,
    0x412A, 0x4185, 0x41DF, 0x4239, 0x4292, 0x42EB, 0x4344, 0x439C,
    0x43F4, 0x444C, 0x44A3, 0x44FA, 0x4550, 0x45A6, 0x45FC, 0x4651,
    0x46A6, 0x46FA, 0x474E, 0x47A1, 0x47F4, 0x4846, 0x4898, 0x48E9,
    0x493A, 0x498A, 0x49D9, 0x4A29, 0x4A77, 0x4AC5, 0x4B13, 0x4B5F,
    0x4BAC, 0x4BF7, 0x4C42, 0x4C8D, 0x4CD7, 0x4D20, 0x4D68, 0x4DB0,
    0x4DF7, 0x4E3E, 0x4E84, 0x4EC9, 0x4F0E, 0x4F52, 0x4F95, 0x4FD7,
    0x5019, 0x505A, 0x509A, 0x50DA, 0x5118, 0x5156, 0x5194, 0x51D0,
    0x520C, 0x5247, 0x5281, 0x52BA, 0x52F3, 0x532A, 0x5361, 0x5397,
    0x53CC, 0x5401, 0x5434, 0x5467, 0x5499, 0x54CA, 0x54FA, 0x5529,
    0x5558, 0x5585, 0x55B2, 0x55DE, 0x5609, 0x5632, 0x565B, 0x5684,
    0x56AB, 0x56D1, 0x56F6, 0x571B, 0x573E, 0x5761, 0x5782, 0x57A3,
    0x57C3, 0x57E2, 0x57FF, 0x581C, 0x5838, 0x5853, 0x586D, 0x5886,
    0x589E, 0x58B5, 0x58CB, 0x58E0, 0x58F4, 0x5907, 0x5919, 0x592A,
    0x593A, 0x5949, 0x5958, 0x5965, 0x5971, 0x597C, 0x5986, 0x598F,
    0x5997, 0x599E, 0x59A4, 0x59A9, 0x59AD, 0x59B0, 0x59B2, 0x59B3,
};

/* Each ADPCM filter's weights for the last sample and the one before, in 64ths. */
static const s32 gFilterWeights[FILTER_COUNT][2] = {
    {0, 0},
    {60, 0},
    {115, -52},
    {98, -55},
    {122, -60},
};

static u16 Spu_Register(u32 offset) {
    return gRegisters[offset / sizeof(u16)];
}

static u16 Spu_VoiceRegister(u32 voice, u32 offset) {
    return Spu_Register(voice * VOICE_REGISTERS_SIZE + offset);
}

static s32 Spu_Clamp(s32 value, s32 low, s32 high) {
    if (value > high) {
        return high;
    }
    return value < low ? low : value;
}

static s16 Spu_Clamp16(s32 value) {
    return Spu_Clamp(value, -0x8000, 0x7FFF);
}

/*
 * The SPU has just read or written `address` in its RAM: it raises its
 * interrupt if that is the interrupt's address, while the interrupt is
 * enabled and not raised already.
 */
static void Spu_Accessed(u32 address) {
    u32 irq_address = Spu_Register(IRQ_ADDRESS) * ADDRESS_UNIT;

    if ((Spu_Register(CONTROL) & CONTROL_IRQ_ENABLED) && !gIrqFlag && address % SPU_RAM_SIZE == irq_address) {
        gIrqFlag = TRUE;
        Interrupts_Request(INTERRUPT_SPU);
    }
}

/* A voice reads a block whole, which spans two address units. */
static void Spu_BlockAccessed(u32 address) {
    Spu_Accessed(address);
    Spu_Accessed(address + ADDRESS_UNIT);
}

/*
 * The interrupt was enabled, or its address moved: as DuckStation finds
 * the hardware does, the SPU raises it at once if the transfer address, or
 * a block a voice is playing, is there already.
 */
static void Spu_CheckAccessesInProgress(void) {
    u32 index;

    Spu_Accessed(gTransferAddress);
    for (index = 0; index < VOICE_COUNT; index++) {
        Spu_BlockAccessed(gVoices[index].address);
    }
}

static void Spu_DecodeBlock(Voice *voice) {
    const u8 *block = &gRam[voice->address % SPU_RAM_SIZE];
    s32 shift = block[0] & SHIFT_MASK;
    s32 filter = (block[0] >> FILTER_SHIFT) & FILTER_MASK;
    s32 last;
    s32 before_last;
    s32 i;

    Spu_BlockAccessed(voice->address);
    if (shift > SHIFT_MAX) {
        shift = SHIFT_OF_A_BAD_VALUE;
    }
    if (filter >= FILTER_COUNT) {
        filter = FILTER_COUNT - 1;
    }
    voice->block_flags = block[1];
    if (voice->block_flags & FLAG_LOOP_START) {
        voice->repeat_address = voice->address;
    }

    memmove(voice->samples, &voice->samples[SAMPLES_PER_BLOCK], SAMPLES_KEPT * sizeof(s16));
    /* Each sample's filter waits on the one before: kept in the voice, it would wait on a store and a reload too. */
    last = voice->history[0];
    before_last = voice->history[1];
    for (i = 0; i < SAMPLES_PER_BLOCK; i++) {
        u8 byte = block[BLOCK_HEADER_SIZE + i / 2];
        s32 nibble = i % 2 ? byte >> 4 : byte & 0xF;
        s32 sample = (s16)(nibble << 12) >> shift;

        sample += (last * gFilterWeights[filter][0] + before_last * gFilterWeights[filter][1] + 32) >> 6;
        before_last = last;
        last = Spu_Clamp16(sample);
        voice->samples[SAMPLES_KEPT + i] = last;
    }
    voice->history[0] = last;
    voice->history[1] = before_last;
    voice->sample_index = 0;
}

/*
 * Each phase moves at its own rate from its first sample: the hardware
 * restarts the envelope's wait when the phase changes, so a slow phase's
 * long wait doesn't hold up the next one.
 */
static void Spu_EnterPhase(Voice *voice, EnvelopePhase phase) {
    voice->phase = phase;
    voice->envelope_wait = 0;
}

/* After a block's last sample: on to the next block, or back to the repeat address. */
static void Spu_FinishBlock(Voice *voice, u32 index) {
    if (voice->block_flags & FLAG_LOOP_END) {
        gEndFlags |= 1 << index;
        voice->address = voice->repeat_address;
        if (!(voice->block_flags & FLAG_LOOP_REPEAT)) {
            /* The hardware puts the voice into release with its level at 0: it falls silent at once. */
            Spu_EnterPhase(voice, PHASE_OFF);
            voice->level = 0;
        }
    } else {
        voice->address += BLOCK_SIZE;
    }
    Spu_DecodeBlock(voice);
}

static void Spu_KeyOn(u32 index) {
    Voice *voice = &gVoices[index];

    voice->address = Spu_VoiceRegister(index, VOICE_START_ADDRESS) * ADDRESS_UNIT;
    voice->pitch_counter = 0;
    memset(voice->samples, 0, sizeof(voice->samples));
    voice->history[0] = 0;
    voice->history[1] = 0;
    Spu_EnterPhase(voice, PHASE_ATTACK);
    voice->level = 0;
    gEndFlags &= ~(1 << index);
    Spu_DecodeBlock(voice);
    voice->sample_index = KEY_ON_SAMPLE_INDEX;
}

static void Spu_KeyOff(u32 index) {
    if (gVoices[index].phase != PHASE_OFF) {
        Spu_EnterPhase(&gVoices[index], PHASE_RELEASE);
    }
}

/* Keys voices on or off: `bits` has a bit for each voice from `first`. */
static void Spu_KeyVoices(u32 bits, u32 first, void (*key)(u32 index)) {
    u32 i;

    for (i = 0; first + i < VOICE_COUNT && bits >> i; i++) {
        if (bits & (1 << i)) {
            key(first + i);
        }
    }
}

static EnvelopeRate Spu_IncreasingRate(s32 exponential, u32 rate_bits) {
    EnvelopeRate rate = {exponential, FALSE, rate_bits >> 2, INCREASE_STEP_BASE - (s32)(rate_bits & 3)};

    return rate;
}

static EnvelopeRate Spu_DecreasingRate(s32 exponential, u32 rate_bits) {
    EnvelopeRate rate = {exponential, TRUE, rate_bits >> 2, DECREASE_STEP_BASE + (s32)(rate_bits & 3)};

    return rate;
}

/*
 * The rate of a voice's envelope phase, from its ADSR registers. A rate is
 * a shift (5 bits) and a step (2 bits); decay and release have only a shift,
 * with the fastest step. In the low register: bit 15 an exponential attack,
 * bits 14-8 the attack rate, bits 7-4 the decay shift, bits 3-0 the sustain
 * level. In the high: bit 15 an exponential sustain, bit 14 a decreasing
 * one, bits 12-6 the sustain rate, bit 5 an exponential release, bits 4-0
 * the release shift.
 */
static EnvelopeRate Spu_PhaseRate(u32 index, EnvelopePhase phase) {
    u16 low = Spu_VoiceRegister(index, VOICE_ADSR_LOW);
    u16 high = Spu_VoiceRegister(index, VOICE_ADSR_HIGH);

    switch (phase) {
    case PHASE_ATTACK:
        return Spu_IncreasingRate(low >> 15, (low >> 8) & 0x7F);
    case PHASE_DECAY:
        return Spu_DecreasingRate(TRUE, ((low >> 4) & 0xF) << 2);
    case PHASE_SUSTAIN:
        if (high & 0x4000) {
            return Spu_DecreasingRate(high >> 15, (high >> 6) & 0x7F);
        }
        return Spu_IncreasingRate(high >> 15, (high >> 6) & 0x7F);
    default:
        return Spu_DecreasingRate((high >> 5) & 1, (high & 0x1F) << 2);
    }
}

/*
 * Whether an envelope moves this sample, counting down its wait. The wait
 * is counted before the rate is worked out, which only a move needs.
 */
static s32 Spu_EnvelopeMoves(s32 *wait) {
    if (*wait > 1) {
        (*wait)--;
        return FALSE;
    }
    return TRUE;
}

/*
 * How many samples an envelope that has just moved waits to move again,
 * from its level before the move. A rate's shift sets how often: up to 11,
 * every sample; above, every so many samples. An exponential increase
 * waits four times as long once its level is high.
 */
static s32 Spu_EnvelopeWait(EnvelopeRate rate, s32 level) {
    s32 samples_between = 1 << (rate.shift > RATE_SHIFT_UNSCALED ? rate.shift - RATE_SHIFT_UNSCALED : 0);

    if (rate.exponential && !rate.decreasing && level > LEVEL_EXPONENTIAL_SLOWDOWN) {
        samples_between *= SLOWDOWN_FACTOR;
    }
    return samples_between;
}

/*
 * How far an envelope moves when it does: its rate's step, scaled up below
 * shift 11, and for an exponential decrease in proportion to the level.
 */
static s32 Spu_EnvelopeStep(EnvelopeRate rate, s32 level) {
    s32 step = rate.step << (rate.shift < RATE_SHIFT_UNSCALED ? RATE_SHIFT_UNSCALED - rate.shift : 0);

    if (rate.exponential && rate.decreasing) {
        step = (step * level) >> 15;
    }
    return step;
}

/* Moves a voice's envelope one sample on, and on to the next phase at the end of one. */
static void Spu_StepEnvelope(Voice *voice, u32 index) {
    EnvelopeRate rate;
    s32 sustain_level;

    if (!Spu_EnvelopeMoves(&voice->envelope_wait)) {
        return;
    }
    rate = Spu_PhaseRate(index, voice->phase);
    sustain_level = ((Spu_VoiceRegister(index, VOICE_ADSR_LOW) & 0xF) + 1) * SUSTAIN_LEVEL_UNIT;
    voice->envelope_wait = Spu_EnvelopeWait(rate, voice->level);
    voice->level = Spu_Clamp(voice->level + Spu_EnvelopeStep(rate, voice->level), 0, LEVEL_MAX);

    if (voice->phase == PHASE_ATTACK && voice->level == LEVEL_MAX) {
        Spu_EnterPhase(voice, PHASE_DECAY);
    } else if (voice->phase == PHASE_DECAY && voice->level <= sustain_level) {
        Spu_EnterPhase(voice, PHASE_SUSTAIN);
    } else if (voice->phase == PHASE_RELEASE && voice->level == 0) {
        Spu_EnterPhase(voice, PHASE_OFF);
    }
}

/* A volume register written: a fixed volume takes effect at once, and a sweep starts from the volume as it is. */
static void Spu_SetVolume(CurrentVolume *volume, u16 value) {
    if (!(value & VOLUME_SWEEP)) {
        volume->level = (s16)(value << 1);
    }
    volume->sweep_wait = 0;
}

/*
 * Whether a sweep's phase is negative, which flips its step's sign, so
 * that the volume moves the other way, through and below 0. psx-spx finds
 * the phase has no effect on an exponential decrease.
 */
static s32 Spu_SweepIsNegative(u16 value) {
    u16 exponential_decrease = SWEEP_EXPONENTIAL | SWEEP_DECREASING;

    return (value & SWEEP_NEGATIVE_PHASE) && (value & exponential_decrease) != exponential_decrease;
}

/* A sweep moves at the rates an envelope phase does, with the same steps. */
static EnvelopeRate Spu_SweepRate(u16 value) {
    s32 exponential = (value & SWEEP_EXPONENTIAL) != 0;
    u32 rate_bits = value & SWEEP_RATE_MASK;
    EnvelopeRate rate;

    if (value & SWEEP_DECREASING) {
        rate = Spu_DecreasingRate(exponential, rate_bits);
    } else {
        rate = Spu_IncreasingRate(exponential, rate_bits);
    }
    if (Spu_SweepIsNegative(value)) {
        rate.step = ~rate.step;
    }
    return rate;
}

/*
 * Moves a volume one sample on along its register's sweep, if it has one.
 * An increase runs on to whichever end of the range it moves towards, and
 * a decrease stops at 0 from either side, as DuckStation finds the
 * hardware does.
 */
static void Spu_StepVolume(CurrentVolume *volume, u16 value) {
    EnvelopeRate rate;
    s32 level;

    if (!(value & VOLUME_SWEEP) || !Spu_EnvelopeMoves(&volume->sweep_wait)) {
        return;
    }
    rate = Spu_SweepRate(value);
    volume->sweep_wait = Spu_EnvelopeWait(rate, volume->level);
    level = volume->level + Spu_EnvelopeStep(rate, volume->level);
    if (!rate.decreasing) {
        volume->level = Spu_Clamp(level, VOLUME_MIN, VOLUME_MAX);
    } else if (Spu_SweepIsNegative(value)) {
        volume->level = Spu_Clamp(level, VOLUME_MIN, 0);
    } else {
        volume->level = Spu_Clamp(level, 0, VOLUME_MAX);
    }
}

/* The noise generator: a shift register, clocked at the rate CONTROL sets. */
static void Spu_StepNoise(void) {
    u16 control = Spu_Register(CONTROL);
    s32 step = NOISE_STEP_BASE + ((control >> CONTROL_NOISE_STEP_SHIFT) & 3);
    s32 shift = (control >> CONTROL_NOISE_SHIFT_SHIFT) & 0xF;
    u16 level = gNoiseLevel;
    u32 parity;

    gNoiseTimer -= step;
    if (gNoiseTimer >= 0) {
        return;
    }
    gNoiseTimer += NOISE_TIMER_BASE >> shift;
    parity = ((level >> 15) ^ (level >> 12) ^ (level >> 11) ^ (level >> 10) ^ 1) & 1;
    gNoiseLevel = (s16)(level << 1 | parity);
}

/* A reverb volume or coefficient: signed, in 0x8000ths. */
static s32 Spu_ReverbVolume(u32 offset) {
    return (s16)Spu_Register(offset);
}

/*
 * The reverb rounds as Mednafen and DuckStation found the hardware does:
 * each product is taken at twice its size, two are added, and the sum is
 * halved and saturated. Its terms are psx-spx's.
 */
static s32 Spu_Twice(s32 value, s32 volume) {
    return (value * volume) >> 14;
}

static s32 Spu_Half(s32 twice) {
    return Spu_Clamp16(twice >> 1);
}

/*
 * A position in the reverb's buffer, in halfwords from its start, wrapped
 * around to fall within it: the buffer runs from its start to the end of
 * RAM. A position is mostly less than a buffer's length outside it, so the
 * remainder, a slow division, is rarely needed.
 */
static s32 Spu_WrapInReverbBuffer(s32 position) {
    s32 buffer_size = SPU_RAM_SIZE / sizeof(u16) - gReverbBufferStart;

    if (position < -buffer_size || position >= 2 * buffer_size) {
        position %= buffer_size;
    }
    if (position < 0) {
        position += buffer_size;
    } else if (position >= buffer_size) {
        position -= buffer_size;
    }
    return position;
}

/* Where in SPU RAM the reverb address register at `offset` points, moved on by `halfwords`. */
static u32 Spu_ReverbAddress(u32 offset, s32 halfwords) {
    s32 distance = (s32)(Spu_Register(offset) * HALFWORDS_PER_ADDRESS_UNIT) + halfwords;

    return (gReverbBufferStart + Spu_WrapInReverbBuffer((s32)gReverbBufferPosition + distance)) * sizeof(u16);
}

static s32 Spu_ReverbRead(u32 offset, s32 halfwords) {
    u32 address = Spu_ReverbAddress(offset, halfwords);

    return (s16)(gRam[address] | gRam[address + 1] << 8);
}

static void Spu_ReverbWrite(u32 offset, s16 sample) {
    u32 address = Spu_ReverbAddress(offset, 0);

    if (Spu_Register(CONTROL) & CONTROL_REVERB_WRITES) {
        gRam[address] = sample;
        gRam[address + 1] = sample >> 8;
    }
}

/*
 * A reflection: what comes in (twice its size), plus what was read at
 * `source` through the walls, blended into what `target` held a sample before.
 */
static void Spu_ReverbReflect(u32 target, u32 source, s32 input_twice) {
    s32 volume = Spu_ReverbVolume(REVERB_REFLECTION_VOLUME);
    s32 reflected = Spu_Half(input_twice + Spu_Twice(Spu_ReverbRead(source, 0), Spu_ReverbVolume(REVERB_WALL_VOLUME)));
    s32 before = Spu_ReverbRead(target, -1);

    Spu_ReverbWrite(target, Spu_Half(Spu_Twice(reflected, volume) + Spu_Twice(before, REVERB_VOLUME_ONE - volume)));
}

/* A comb filter's echo, twice its size: what was read at `source`, at its volume. */
static s32 Spu_ReverbComb(u32 source, u32 volume) {
    return Spu_Twice(Spu_ReverbRead(source, 0), Spu_ReverbVolume(volume));
}

static s32 Spu_AllPassDistance(u32 offset) {
    return -(s32)(Spu_Register(offset) * HALFWORDS_PER_ADDRESS_UNIT);
}

/* One channel's step of the reverb: its output from its input, before the output volume. */
static s32 Spu_ReverbStep(u32 channel, s32 input) {
    u32 side = channel * REVERB_RIGHT;
    u32 other_side = (channel ^ 1) * REVERB_RIGHT;
    s32 input_twice = Spu_Twice(input, Spu_ReverbVolume(REVERB_INPUT_VOLUME + side));
    s32 early_echoes_twice;
    s32 apf1_volume = Spu_ReverbVolume(REVERB_APF1_VOLUME);
    s32 apf2_volume = Spu_ReverbVolume(REVERB_APF2_VOLUME);
    s32 apf1_delayed;
    s32 apf2_delayed;
    s32 apf1_input;
    s32 apf2_input;

    Spu_ReverbReflect(REVERB_SAME_SIDE_TARGET + side, REVERB_SAME_SIDE_SOURCE + side, input_twice);
    Spu_ReverbReflect(REVERB_OTHER_SIDE_TARGET + side, REVERB_OTHER_SIDE_SOURCE + other_side, input_twice);

    /* Early echoes, from four comb filters. */
    early_echoes_twice = Spu_ReverbComb(REVERB_COMB1_SOURCE + side, REVERB_COMB1_VOLUME) +
                         Spu_ReverbComb(REVERB_COMB2_SOURCE + side, REVERB_COMB2_VOLUME) +
                         Spu_ReverbComb(REVERB_COMB3_SOURCE + side, REVERB_COMB3_VOLUME) +
                         Spu_ReverbComb(REVERB_COMB4_SOURCE + side, REVERB_COMB4_VOLUME);

    /* The late reverb: two all-pass filters, one into the other. */
    apf1_delayed = Spu_ReverbRead(REVERB_APF1_TARGET + side, Spu_AllPassDistance(REVERB_APF1_DISTANCE));
    apf2_delayed = Spu_ReverbRead(REVERB_APF2_TARGET + side, Spu_AllPassDistance(REVERB_APF2_DISTANCE));
    apf1_input = Spu_Half(early_echoes_twice + Spu_Twice(apf1_delayed, -apf1_volume));
    apf2_input = Spu_Clamp16(apf1_delayed +
                             ((Spu_Twice(apf1_input, apf1_volume) + Spu_Twice(apf2_delayed, -apf2_volume)) >> 1));
    Spu_ReverbWrite(REVERB_APF1_TARGET + side, apf1_input);
    Spu_ReverbWrite(REVERB_APF2_TARGET + side, apf2_input);
    return Spu_Clamp16(apf2_delayed + ((apf2_input * apf2_volume) >> 15));
}

static void Spu_ReverbRemember(s16 *history, u32 position, s16 sample) {
    history[position] = sample;
    history[position + REVERB_HISTORY] = sample;
}

/* The last REVERB_FILTER_TAPS samples of a history, up to `position`, oldest first. */
static const s16 *Spu_ReverbWindow(const s16 *history, u32 position) {
    return &history[position + REVERB_HISTORY - (REVERB_FILTER_TAPS - 1)];
}

/* The resampling filter's middle tap alone, over the history up to `position`; unshifted. */
static s32 Spu_ReverbFilterMiddle(const s16 *history, u32 position) {
    return gReverbFilter[REVERB_FILTER_MIDDLE] * Spu_ReverbWindow(history, position)[REVERB_FILTER_MIDDLE];
}

/* The resampling filter over the history up to `position`; unshifted. */
static s32 Spu_ReverbFilter(const s16 *history, u32 position) {
    const s16 *window = Spu_ReverbWindow(history, position);
    s32 sum = 0;
    u32 tap;

    for (tap = 0; tap < REVERB_FILTER_TAPS; tap++) {
        sum += gReverbFilter[tap] * window[tap];
    }
    return sum;
}

/*
 * Takes one 44.1 kHz sample of reverb input for each channel, and gives
 * back the reverb's output, after its volume. Every other sample, each
 * channel downsamples its input and runs a step of the reverb, and the
 * reverb's buffer moves on; every sample, both upsample their output.
 */
static void Spu_Reverb(const s32 input[CHANNEL_COUNT], s32 output[CHANNEL_COUNT]) {
    u32 position = gReverbHistoryPosition++ % REVERB_HISTORY;
    s32 stepping = position % 2;
    u32 channel;

    for (channel = 0; channel < CHANNEL_COUNT; channel++) {
        ReverbChannel *history = &gReverbChannels[channel];
        s32 upsampled;

        Spu_ReverbRemember(history->input, position, Spu_Clamp16(input[channel]));
        Spu_ReverbRemember(history->output, position, 0);
        if (stepping) {
            s32 downsampled = Spu_Clamp16(Spu_ReverbFilter(history->input, position) >> REVERB_FILTER_SHIFT);

            Spu_ReverbRemember(history->output, position, Spu_ReverbStep(channel, downsampled));
        }
        /*
         * Doubled, since every other sample the filter takes in is a 0. Between
         * the reverb's steps, each tap that isn't 0 but the middle one falls on
         * one of those 0s, so the middle one is taken alone.
         */
        if (stepping) {
            upsampled = Spu_ReverbFilter(history->output, position);
        } else {
            upsampled = Spu_ReverbFilterMiddle(history->output, position);
        }
        upsampled = Spu_Clamp16(upsampled >> (REVERB_FILTER_SHIFT - 1));
        output[channel] = (upsampled * Spu_ReverbVolume(REVERB_OUTPUT_VOLUME + channel * REVERB_RIGHT)) >> 15;
    }
    if (stepping) {
        gReverbBufferPosition = Spu_WrapInReverbBuffer(gReverbBufferPosition + 1);
    }
}

static u32 Spu_VoiceBits(u32 low_offset, u32 high_offset) {
    return Spu_Register(low_offset) | Spu_Register(high_offset) << VOICES_IN_LOW_REGISTER;
}

/*
 * The voice's sound at its place between samples. Each weighted sample is
 * rounded to twice its size, and the sum halved, as DuckStation found the
 * hardware does.
 */
static s32 Spu_Interpolate(const Voice *voice) {
    const s16 *window = &voice->samples[voice->sample_index];
    u32 phase = voice->pitch_counter >> GAUSSIAN_PHASE_SHIFT;

    return (((window[0] * gGaussianWeights[GAUSSIAN_PHASES - 1 - phase]) >> 14) +
            ((window[1] * gGaussianWeights[2 * GAUSSIAN_PHASES - 1 - phase]) >> 14) +
            ((window[2] * gGaussianWeights[GAUSSIAN_PHASES + phase]) >> 14) +
            ((window[3] * gGaussianWeights[phase]) >> 14)) >> 1;
}

/*
 * How far a voice moves on through its samples this sample, in
 * PITCH_UNITs: its pitch, or with its pitch modulated, its pitch scaled by
 * `modulator`, the output of the voice before it. A pitch from 0x8000 up
 * counts as negative here, as on the hardware.
 */
static u32 Spu_VoiceStep(u32 index, s32 modulated, s32 modulator) {
    u32 step = Spu_VoiceRegister(index, VOICE_PITCH);

    if (modulated) {
        step = (u16)(((s16)step * (Spu_Clamp16(modulator) + MODULATION_OFFSET)) >> 15);
    }
    return step > PITCH_MAX ? PITCH_MAX : step;
}

/* A voice's next sample, before its volume: its sound, through its envelope. It then moves on by `step`. */
static s32 Spu_PlayVoice(Voice *voice, u32 index, s32 is_noise, u32 step) {
    s32 sound = is_noise ? gNoiseLevel : Spu_Interpolate(voice);
    s32 output = (sound * voice->level) >> 15;

    voice->pitch_counter += step;
    while (voice->pitch_counter >= PITCH_UNIT) {
        voice->pitch_counter -= PITCH_UNIT;
        if (++voice->sample_index == SAMPLES_PER_BLOCK) {
            Spu_FinishBlock(voice, index);
        }
    }
    if (voice->phase != PHASE_OFF) {
        Spu_StepEnvelope(voice, index);
    }
    return output;
}

/*
 * Whether a voice plays. A voice that has stopped runs on, silent, on the
 * hardware. The port runs it only while the interrupt is enabled, when it
 * could reach the interrupt's address, as DuckStation does.
 */
static s32 Spu_VoicePlays(const Voice *voice) {
    return voice->phase != PHASE_OFF || (Spu_Register(CONTROL) & CONTROL_IRQ_ENABLED);
}

/* The voices that play, a bit for each. */
static u32 Spu_VoicesToPlay(void) {
    u32 voices = 0;
    u32 index;

    for (index = 0; index < VOICE_COUNT; index++) {
        if (Spu_VoicePlays(&gVoices[index])) {
            voices |= 1 << index;
        }
    }
    return voices;
}

/*
 * Plays the next sample of each of `voices`, adding them to the mix, and
 * those with reverb on to the reverb's input too. Returns the voices to
 * play the sample after: these, without any that stopped. Voices start, and
 * the interrupt is enabled, only by register writes, which come between mixes.
 */
static u32 Spu_MixVoices(u32 voices, s32 *left, s32 *right, s32 reverb_input[CHANNEL_COUNT]) {
    u32 noise_voices = Spu_VoiceBits(NOISE_ON_LOW, NOISE_ON_HIGH);
    u32 reverb_voices = Spu_VoiceBits(REVERB_ON_LOW, REVERB_ON_HIGH);
    u32 modulated_voices = Spu_VoiceBits(PITCH_MODULATION_LOW, PITCH_MODULATION_HIGH) & ~VOICE_0_BIT;
    u32 voices_after = voices;
    u32 remaining;
    s32 previous_output = 0;

    for (remaining = voices; remaining != 0; remaining &= remaining - 1) {
        u32 index = __builtin_ctz(remaining);
        Voice *voice = &gVoices[index];
        u32 step;
        s32 output;
        s32 voice_left;
        s32 voice_right;

        /* Pitch modulation takes the output of the voice before, which is 0 if it didn't play. */
        if (index == 0 || !(voices & (1 << (index - 1)))) {
            previous_output = 0;
        }
        step = Spu_VoiceStep(index, modulated_voices & (1 << index), previous_output);
        output = Spu_PlayVoice(voice, index, noise_voices & (1 << index), step);
        previous_output = output;
        voice_left = (output * voice->volumes[CHANNEL_LEFT].level) >> 15;
        voice_right = (output * voice->volumes[CHANNEL_RIGHT].level) >> 15;
        Spu_StepVolume(&voice->volumes[CHANNEL_LEFT], Spu_VoiceRegister(index, VOICE_VOLUME_LEFT));
        Spu_StepVolume(&voice->volumes[CHANNEL_RIGHT], Spu_VoiceRegister(index, VOICE_VOLUME_RIGHT));
        *left += voice_left;
        *right += voice_right;
        if (reverb_voices & (1 << index)) {
            reverb_input[CHANNEL_LEFT] += voice_left;
            reverb_input[CHANNEL_RIGHT] += voice_right;
        }
        if (!Spu_VoicePlays(voice)) {
            voices_after &= ~(1 << index);
        }
    }
    return voices_after;
}

void Spu_Mix(s16 *samples, u32 frame_count) {
    u32 voices = Spu_VoicesToPlay();
    u32 frame;

    for (frame = 0; frame < frame_count; frame++) {
        s32 left = 0;
        s32 right = 0;
        s32 reverb_input[CHANNEL_COUNT] = {0, 0};
        s32 reverb_output[CHANNEL_COUNT];
        s32 cd_left;
        s32 cd_right;

        Spu_StepNoise();
        voices = Spu_MixVoices(voices, &left, &right, reverb_input);
        /* Muting silences the voices, but not the CD drive's audio or the reverb's echo. */
        if (!(Spu_Register(CONTROL) & CONTROL_UNMUTED)) {
            left = 0;
            right = 0;
            reverb_input[CHANNEL_LEFT] = 0;
            reverb_input[CHANNEL_RIGHT] = 0;
        }
        /* The drive's audio plays on whether the SPU takes it in or not. */
        CdAudio_NextSample(&cd_left, &cd_right);
        if (Spu_Register(CONTROL) & CONTROL_CD_AUDIO_ON) {
            cd_left = (cd_left * (s16)Spu_Register(CD_VOLUME_LEFT)) >> 15;
            cd_right = (cd_right * (s16)Spu_Register(CD_VOLUME_RIGHT)) >> 15;
            left += cd_left;
            right += cd_right;
            if (Spu_Register(CONTROL) & CONTROL_CD_AUDIO_REVERB) {
                reverb_input[CHANNEL_LEFT] += cd_left;
                reverb_input[CHANNEL_RIGHT] += cd_right;
            }
        }
        /* The reverb joins the mix before the main volume, as DuckStation has it; psx-spx doesn't say. */
        Spu_Reverb(reverb_input, reverb_output);
        left += reverb_output[CHANNEL_LEFT];
        right += reverb_output[CHANNEL_RIGHT];
        samples[frame * 2] = Spu_Clamp16((Spu_Clamp16(left) * gMainVolumes[CHANNEL_LEFT].level) >> 15);
        samples[frame * 2 + 1] = Spu_Clamp16((Spu_Clamp16(right) * gMainVolumes[CHANNEL_RIGHT].level) >> 15);
        Spu_StepVolume(&gMainVolumes[CHANNEL_LEFT], Spu_Register(MAIN_VOLUME_LEFT));
        Spu_StepVolume(&gMainVolumes[CHANNEL_RIGHT], Spu_Register(MAIN_VOLUME_RIGHT));
    }
}

u16 Spu_ReadRegister(u32 offset) {
    if (offset < VOICE_REGISTERS_END) {
        u32 index = offset / VOICE_REGISTERS_SIZE;

        switch (offset % VOICE_REGISTERS_SIZE) {
        case VOICE_ENVELOPE:
            return gVoices[index].level;
        case VOICE_REPEAT_ADDRESS:
            return gVoices[index].repeat_address / ADDRESS_UNIT;
        }
    }
    if (offset >= VOICE_CURRENT_VOLUMES && offset < VOICE_CURRENT_VOLUMES_END) {
        u32 index = (offset - VOICE_CURRENT_VOLUMES) / VOICE_CURRENT_VOLUMES_SIZE;
        u32 channel = (offset - VOICE_CURRENT_VOLUMES) % VOICE_CURRENT_VOLUMES_SIZE / sizeof(u16);

        return gVoices[index].volumes[channel].level;
    }
    switch (offset) {
    case END_FLAGS_LOW:
        return gEndFlags;
    case END_FLAGS_HIGH:
        return gEndFlags >> VOICES_IN_LOW_REGISTER;
    case STATUS:
        return (Spu_Register(CONTROL) & STATUS_MODE_MASK) | (gIrqFlag ? STATUS_IRQ_FLAG : 0);
    case MAIN_CURRENT_VOLUME_LEFT:
        return gMainVolumes[CHANNEL_LEFT].level;
    case MAIN_CURRENT_VOLUME_RIGHT:
        return gMainVolumes[CHANNEL_RIGHT].level;
    }
    return Spu_Register(offset);
}

void Spu_WriteRegister(u32 offset, u16 value) {
    if (offset >= REGISTER_SPACE_SIZE) {
        Port_Fatal("SPU register 0x%X doesn't exist", offset);
    }
    gRegisters[offset / sizeof(u16)] = value;

    if (offset < VOICE_REGISTERS_END) {
        u32 index = offset / VOICE_REGISTERS_SIZE;

        switch (offset % VOICE_REGISTERS_SIZE) {
        case VOICE_VOLUME_LEFT:
            Spu_SetVolume(&gVoices[index].volumes[CHANNEL_LEFT], value);
            break;
        case VOICE_VOLUME_RIGHT:
            Spu_SetVolume(&gVoices[index].volumes[CHANNEL_RIGHT], value);
            break;
        case VOICE_ENVELOPE:
            gVoices[index].level = value & LEVEL_MAX;
            break;
        case VOICE_REPEAT_ADDRESS:
            gVoices[index].repeat_address = value * ADDRESS_UNIT;
            break;
        }
        return;
    }
    switch (offset) {
    case MAIN_VOLUME_LEFT:
        Spu_SetVolume(&gMainVolumes[CHANNEL_LEFT], value);
        break;
    case MAIN_VOLUME_RIGHT:
        Spu_SetVolume(&gMainVolumes[CHANNEL_RIGHT], value);
        break;
    case KEY_ON_LOW:
        Spu_KeyVoices(value, 0, Spu_KeyOn);
        break;
    case KEY_ON_HIGH:
        Spu_KeyVoices(value, VOICES_IN_LOW_REGISTER, Spu_KeyOn);
        break;
    case KEY_OFF_LOW:
        Spu_KeyVoices(value, 0, Spu_KeyOff);
        break;
    case KEY_OFF_HIGH:
        Spu_KeyVoices(value, VOICES_IN_LOW_REGISTER, Spu_KeyOff);
        break;
    case TRANSFER_ADDRESS:
        gTransferAddress = value * ADDRESS_UNIT;
        Spu_Accessed(gTransferAddress);
        break;
    case REVERB_BUFFER_START:
        gReverbBufferStart = value * HALFWORDS_PER_ADDRESS_UNIT;
        gReverbBufferPosition = 0;
        break;
    case TRANSFER_FIFO:
        Spu_WriteData(&value, 1);
        break;
    case IRQ_ADDRESS:
        Spu_CheckAccessesInProgress();
        break;
    case CONTROL:
        /* The game acknowledges the interrupt by disabling it. */
        if (!(value & CONTROL_IRQ_ENABLED)) {
            gIrqFlag = FALSE;
        } else {
            Spu_CheckAccessesInProgress();
        }
        break;
    }
}

/* A transfer reaches the interrupt's address as it moves on to it, as DuckStation has it. */
void Spu_WriteData(const u16 *data, u32 count) {
    while (count-- > 0) {
        u16 value = *data++;

        gRam[gTransferAddress % SPU_RAM_SIZE] = value;
        gRam[(gTransferAddress + 1) % SPU_RAM_SIZE] = value >> 8;
        gTransferAddress += sizeof(u16);
        Spu_Accessed(gTransferAddress);
    }
}

void Spu_ReadData(u16 *data, u32 count) {
    while (count-- > 0) {
        *data++ = gRam[gTransferAddress % SPU_RAM_SIZE] | gRam[(gTransferAddress + 1) % SPU_RAM_SIZE] << 8;
        gTransferAddress += sizeof(u16);
        Spu_Accessed(gTransferAddress);
    }
}
