#include "cd_drive.h"

#include <string.h>

#include "cd_audio.h"
#include "disc_image.h"
#include "interrupts.h"
#include "port.h"
#include "psyq/libds.h"

/* The commands the game gives, besides those libds.h names. */
#define COMMAND_NOP 0x01

/* The status byte. */
#define STATUS_MOTOR_ON 0x02
#define STATUS_READING 0x20

/* Mode bits besides those libds.h names. */
#define MODE_WHOLE_SECTOR DslModeSize1

/*
 * A position on the disc is minutes, seconds and sectors in BCD, 75 sectors
 * a second, counted from 2 seconds before the first sector.
 */
#define SECTORS_PER_SECOND 75
#define SECONDS_PER_MINUTE 60
#define PREGAP_SECTORS 150
#define POSITION_MINUTE 0
#define POSITION_SECOND 1
#define POSITION_SECTOR 2

/*
 * GetlocP's result, which unlike the others doesn't start with the status:
 * the track and index, then the position in the track and on the disc.
 */
#define GETLOCP_TRACK 0
#define GETLOCP_INDEX 1
#define GETLOCP_RELATIVE 2
#define GETLOCP_ABSOLUTE 5
/* The disc's data is all in its first track, which starts at its first sector. */
#define FIRST_TRACK 1
#define FIRST_INDEX 1

/* A raw sector: its sync, then a 4-byte header, then (Mode 2) a subheader of file, channel, submode and coding. */
#define SYNC_SIZE 12
#define SUBHEADER_FILE 16
#define SUBHEADER_CHANNEL 17
#define SUBHEADER_SUBMODE 18
#define DATA_OFFSET 24
#define SUBMODE_AUDIO 0x04

typedef enum Activity {
    ACTIVITY_IDLE,
    ACTIVITY_READING,     /* ReadN: every sector goes to the CPU */
    ACTIVITY_STREAMING    /* ReadS: XA audio sectors play, the rest go to the CPU */
} Activity;

static Activity gActivity;
static s32 gMotorOn;
static u8 gMode;
static u32 gLba;            /* where the head is: the next sector it reads */
static u32 gTarget;         /* where Setloc last pointed */
static s32 gTargetPending;  /* whether the next read or seek goes there */
static u8 gFilterFile;      /* the XA audio that plays, with the filter on */
static u8 gFilterChannel;
static u8 gSector[DISC_RAW_SECTOR_SIZE];
static u32 gSectorReadPosition; /* how much of it has been read, as from the drive's data FIFO */
static void (*gSectorHandler)(void);
static s32 (*gGameCanTake)(void); /* see CdDrive_SetDataGate */

static u8 CdDrive_ToBcd(u32 value) {
    return value / 10 * 16 + value % 10;
}

static u32 CdDrive_FromBcd(u8 value) {
    return (value >> 4) * 10 + (value & 0xF);
}

void CdDrive_LbaToPosition(u32 lba, u8 *position) {
    u32 sector = lba + PREGAP_SECTORS;

    position[POSITION_MINUTE] = CdDrive_ToBcd(sector / SECTORS_PER_SECOND / SECONDS_PER_MINUTE);
    position[POSITION_SECOND] = CdDrive_ToBcd(sector / SECTORS_PER_SECOND % SECONDS_PER_MINUTE);
    position[POSITION_SECTOR] = CdDrive_ToBcd(sector % SECTORS_PER_SECOND);
}

static u32 CdDrive_PositionToLba(const u8 *position) {
    u32 seconds = CdDrive_FromBcd(position[POSITION_MINUTE]) * SECONDS_PER_MINUTE
                + CdDrive_FromBcd(position[POSITION_SECOND]);

    return seconds * SECTORS_PER_SECOND + CdDrive_FromBcd(position[POSITION_SECTOR]) - PREGAP_SECTORS;
}

u8 CdDrive_Status(void) {
    u8 status = gMotorOn ? STATUS_MOTOR_ON : 0;

    if (gActivity != ACTIVITY_IDLE) {
        status |= STATUS_READING;
    }
    return status;
}

/* Whether the drive, reading data, waits for the game to have room for the next sector (CdDrive_SetDataGate). */
static s32 CdDrive_WaitsForGame(void) {
    return gActivity == ACTIVITY_READING && gGameCanTake != NULL && !gGameCanTake();
}

/* The drive's interrupt while it reads: the next sector has arrived. */
static void CdDrive_OnSector(void) {
    if (CdDrive_WaitsForGame()) {
        return;
    }
    DiscImage_ReadRawSector(gLba, gSector);
    gSectorReadPosition = CdDrive_SendsHeaders() ? SYNC_SIZE : DATA_OFFSET;
    gLba++;

    /*
     * While streaming with XA audio on, audio sectors go to the SPU, not the
     * CPU; with the filter on, only those of the file and channel it picks.
     */
    if (gActivity == ACTIVITY_STREAMING && (gMode & DslModeRT) && (gSector[SUBHEADER_SUBMODE] & SUBMODE_AUDIO)) {
        if (!(gMode & DslModeSF)
            || (gSector[SUBHEADER_FILE] == gFilterFile && gSector[SUBHEADER_CHANNEL] == gFilterChannel)) {
            CdAudio_DecodeSector(gSector);
        }
        return;
    }
    if (gSectorHandler != NULL) {
        gSectorHandler();
    }
}

static void CdDrive_StartReading(Activity activity) {
    double speed = gMode & DslModeSpeed ? 2 : 1;

    if (gTargetPending) {
        gLba = gTarget;
        gTargetPending = FALSE;
    }
    CdAudio_Reset();
    gActivity = activity;
    gMotorOn = TRUE;
    Interrupts_SetHandler(INTERRUPT_CD_SECTOR, CdDrive_OnSector);
    Interrupts_StartTimer(INTERRUPT_CD_SECTOR, SECTORS_PER_SECOND * speed);
}

/* Stopping silences the drive's audio at once: it holds only a few sectors' worth. */
static void CdDrive_StopReading(void) {
    gActivity = ACTIVITY_IDLE;
    Interrupts_StopTimer(INTERRUPT_CD_SECTOR);
    CdAudio_Reset();
}

static void CdDrive_GetPosition(u8 *result) {
    /* The head is past the sector last read. */
    u32 lba = gLba > 0 ? gLba - 1 : 0;

    result[GETLOCP_TRACK] = CdDrive_ToBcd(FIRST_TRACK);
    result[GETLOCP_INDEX] = CdDrive_ToBcd(FIRST_INDEX);
    CdDrive_LbaToPosition(lba, &result[GETLOCP_RELATIVE]);
    CdDrive_LbaToPosition(lba, &result[GETLOCP_ABSOLUTE]);
}

void CdDrive_Init(void) {
    CdDrive_StopReading();
    gMotorOn = TRUE;
    gMode = 0;
    gLba = 0;
    gTargetPending = FALSE;
}

u8 CdDrive_Run(u8 command, const u8 *parameters, u8 *result) {
    memset(result, 0, CD_RESULT_SIZE);
    switch (command) {
    case COMMAND_NOP:
        break;
    case DslSetloc:
        gTarget = CdDrive_PositionToLba(parameters);
        gTargetPending = TRUE;
        break;
    case DslSetmode:
        gMode = parameters[0];
        break;
    case DslSetfilter:
        gFilterFile = parameters[0];
        gFilterChannel = parameters[1];
        break;
    case DslReadN:
        CdDrive_StartReading(ACTIVITY_READING);
        break;
    case DslReadS:
        CdDrive_StartReading(ACTIVITY_STREAMING);
        break;
    case DslSeekL:
        CdDrive_StopReading();
        if (gTargetPending) {
            gLba = gTarget;
            gTargetPending = FALSE;
        }
        gMotorOn = TRUE;
        break;
    case DslPause:
        CdDrive_StopReading();
        break;
    case DslStop:
        CdDrive_StopReading();
        gMotorOn = FALSE;
        break;
    case DslGetlocP:
        CdDrive_GetPosition(result);
        return DslComplete;
    default:
        Port_Fatal("CD command 0x%02X isn't in the port", command);
    }
    result[0] = CdDrive_Status();
    return DslComplete;
}

void CdDrive_SetSectorHandler(void (*handler)(void)) {
    gSectorHandler = handler;
}

s32 CdDrive_SendsHeaders(void) {
    return gMode & MODE_WHOLE_SECTOR;
}

void CdDrive_ReadSector(void *destination, u32 size) {
    if (size > DISC_RAW_SECTOR_SIZE - gSectorReadPosition) {
        Port_Fatal("0x%X bytes read from a sector with 0x%X left", size, DISC_RAW_SECTOR_SIZE - gSectorReadPosition);
    }
    memcpy(destination, &gSector[gSectorReadPosition], size);
    gSectorReadPosition += size;
}

void CdDrive_SetDataGate(s32 (*game_can_take)(void)) {
    gGameCanTake = game_can_take;
}

s32 CdDrive_ReadNextSectorNow(void) {
    if (gActivity != ACTIVITY_READING || CdDrive_WaitsForGame()) {
        return FALSE;
    }
    return Interrupts_RaiseNow(INTERRUPT_CD_SECTOR);
}
