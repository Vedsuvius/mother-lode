#include "saves.h"

#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "bridge.h"
#include "game_state.h"
#include "memcard.h"
#include "memory.h"
#include "memory_card.h"
#include "menu.h"
#include "message.h"
#include "message_text.h"
#include "native.h"
#include "platform.h"
#include "save_files.h"
#include "symbols.h"

/* The game's save files on a card, numbered from 0 by their last character (the game's gSaveName), and its first. */
#define CARD_SAVES_PATTERN "BASLUS-01140-DASH2?"
#define CARD_SAVE_NUMBER_INDEX 18
#define FIRST_CARD_SAVE "BASLUS-01140-DASH20"

/*
 * The stages' overlays load from here, above the title's (DEMO.BIN): the
 * save screens' messages are in a stage's overlay, the load screen's in
 * the title's.
 */
#define STAGE_OVERLAYS 0x800E7000

/*
 * The game's own messages (D_8006C758), among them three that speak only
 * of the card: that it is being checked, and not to take it out while
 * the game loads or saves, which it does at once.
 */
#define GAME_MESSAGES 0x8006C758
static const s32 gCardOnlyMessages[] = {10, 15, 18};
/*
 * Two more ask after the list, each with Yes first: "Overwrite existing
 * data?" and "Load this data?". The port asks before saving over a save
 * itself (Saves_ConfirmOverwrite), and picking a save to load says yes,
 * so both are answered Yes.
 */
static const s32 gQuestionsAnsweredYes[] = {20, 27};

/* Opcode 57 has the player pick one of the choices that follow, or cancel; opcode 69 writes a save's summary. */
#define OPCODE_CHOOSE 57
#define OPCODE_SAVE_SUMMARY 69
/*
 * The card question, offering "MEMORY CARD slot 1", "MEMORY CARD slot 2"
 * and "Cancel", the prompt over it, and the name of the slot over the
 * list all name a memory card slot; no other message does.
 */
#define CARD_SLOT_TEXT "MEMORY CARD slot"
#define CARD_CHOICES 3
/* The list offers the card's saves, each written from its summary, and Cancel. */
#define LIST_CHOICES (CARD_SAVES + 1)
/* Opcode 69's operand for the save the window's unk6F numbers: -1, as a byte. */
#define PICKED_SAVE 0xFF

/*
 * The answers: the card in slot 1 or Cancel, after the two slots; the
 * card's first save, or Cancel, after the saves; and Yes to a question.
 */
#define ANSWER_SLOT_1 0
#define ANSWER_NO_SLOT 2
#define ANSWER_FIRST_SAVE 0
#define ANSWER_NO_SAVE CARD_SAVES
#define ANSWER_YES 0

/* Card_StartWriteSave's file when it couldn't start, and what Card_FinishTransfer returns (the game's CARD_RESULT_). */
#define NO_FILE (-1)
#define TRANSFER_UNDER_WAY 0
#define TRANSFER_DONE 1

/* Where in a save the game finds its summary (SaveSummary), and the one it gives a place on the card with none. */
static const u32 gSummaryUnknownOffsets[] = {0x128, 0x129, 0x12E};
#define SUMMARY_PLACE_OFFSET 0x12F
#define SUMMARY_PLAY_TIME_OFFSET 0x138
#define PLACE_NO_SAVE 26 /* gPlaceNames's "No save data" */
/* gPlaceNames spells this place Carlbania; everywhere else the game has Calbania, as the list does. */
#define PLACE_CALBANIA 12
#define CALBANIA_NAME "Calbania"
#define NO_PLAY_TIME (-1)

/* Where in a save the game finds its records of finished games, kept in D_8009C7F8 while it runs. */
#define RECORD_SHORTEST_TIME_OFFSET 0x130
#define RECORD_HARDEST_OFFSET 0x134
#define RECORD_CLEAR_COUNT_OFFSET 0x136

/* What Logos_ReadRecords returns once it has looked through a card's saves. */
#define LOGOS_NO_SAVES 1
#define LOGOS_FOUND_SAVES 2

/* Play times are counted in frames, and shown as hours, minutes and seconds of two digits each. */
#define FRAMES_PER_SECOND 60
#define SECONDS_PER_MINUTE 60
#define SECONDS_PER_HOUR 3600
#define PLAY_TIME_MOST (100 * SECONDS_PER_HOUR * FRAMES_PER_SECOND - 1)

/* A save's line: its number and its place, with its play time in the values' column. */
#define NUMBER_COLUMNS 2
#define TIME_SIZE 9
#define LINE_SIZE (MENU_COLUMNS + 1)
/* A description, as much of one as the menu shows. */
#define DESCRIPTION_SIZE (MENU_DESCRIPTION_LINES * MENU_COLUMNS + 1)
#define PLACE_NAME_SIZE 32
/* A line for each save, and one for a new save. */
#define LINES_MOST (SAVE_FILES_MOST + 1)
/* The number of no save: picking the line that says there are none picks none. */
#define NO_SAVE 0

static const MenuPrompts gLoadPrompts = {NULL, "load", "cancel"};
static const MenuPrompts gSavePrompts = {NULL, "save", "cancel"};
static const MenuPrompts gNoSavesPrompts = {NULL, NULL, "back"};
static const MenuPrompts gOverwritePrompts = {NULL, "choose", "back"};

/* The port's question before saving over a save offers Yes, then No. */
#define OVERWRITE_YES 0
#define OVERWRITE_CHOICES 2

static const char *const gMonths[] = {"January", "February", "March", "April", "May", "June", "July",
                                      "August", "September", "October", "November", "December"};

static u32 gStartWriteAddress;
static u32 gFinishTransferAddress;
/* The game's card, its summaries of the card's saves, its message flags, and its names of places. */
static CardState *gGameCard;
static SaveSummary *gGameSummaries;
static u32 *gGameMessageFlags;
static const u16 *gGamePlaceNames;
/* Where the game keeps the records of finished games. */
static Unk8009C7F8 *gGameSettings;

/* The save the card's first save is from, or for a new save will be: the one picked last. */
static u32 gNumber;
/* Whether the game is writing the card's first save. */
static s32 gWriting;
/* Whether the player backed out of the list, and the card question it goes back to is to be cancelled. */
static s32 gBackingOut;
/* Where a memory card file is read in from while there are no saves. */
static char gOldCardPath[PLATFORM_PATH_SIZE];

static char gLabels[LINES_MOST][LINE_SIZE];
static char gDescriptions[LINES_MOST][DESCRIPTION_SIZE];
static char gValues[LINES_MOST][TIME_SIZE];
static MenuChoice gChoices[LINES_MOST];
static u32 gLineNumbers[LINES_MOST];

static u16 Saves_Read16(const u8 *bytes) {
    return bytes[0] | bytes[1] << 8;
}

static u32 Saves_Read32(const u8 *bytes) {
    return bytes[0] | bytes[1] << 8 | bytes[2] << 16 | (u32)bytes[3] << 24;
}

/* Message `number` of a table of them, which starts with each one's offset from it. */
static const u8 *Saves_Message(u32 messages, s32 number) {
    const u16 *offsets = Memory_HostAddress(messages);

    return (const u8 *)offsets + offsets[number];
}

/* Whether `bytes` are in the message, before its end. */
static s32 Saves_Contains(const u8 *message, const u8 *bytes, u32 length) {
    for (; *message != MESSAGE_END; message++) {
        if (memcmp(message, bytes, length) == 0) {
            return TRUE;
        }
    }
    return FALSE;
}

static s32 Saves_NamesCardSlot(const u8 *message) {
    u8 text[sizeof(CARD_SLOT_TEXT)];

    MessageText_Encode(CARD_SLOT_TEXT, text);
    return Saves_Contains(message, text, strlen(CARD_SLOT_TEXT));
}

static s32 Saves_IsCardQuestion(const u8 *message) {
    const u8 choose[] = {MESSAGE_OPCODE_PREFIX, OPCODE_CHOOSE, CARD_CHOICES};

    return Saves_Contains(message, choose, sizeof(choose));
}

static s32 Saves_IsList(const u8 *message) {
    const u8 choose[] = {MESSAGE_OPCODE_PREFIX, OPCODE_CHOOSE, LIST_CHOICES};
    const u8 first_summary[] = {MESSAGE_OPCODE_PREFIX, OPCODE_SAVE_SUMMARY, 0};

    return Saves_Contains(message, choose, sizeof(choose)) && Saves_Contains(message, first_summary, sizeof(first_summary));
}

/* The summary of the save picked, under the list: opcode 69 for the save the window's unk6F numbers. */
static s32 Saves_IsPickedSummary(const u8 *message) {
    const u8 picked_summary[] = {MESSAGE_OPCODE_PREFIX, OPCODE_SAVE_SUMMARY, PICKED_SAVE};

    return Saves_Contains(message, picked_summary, sizeof(picked_summary));
}

/* Makes it seem that the player picked choice `answer` in the window: the game reads it from gMessageFlags. */
static void Saves_SetAnswer(s32 window, u32 answer) {
    u32 shift = window * MESSAGES_PICKED_BITS;

    *gGameMessageFlags = (*gGameMessageFlags & ~(MESSAGES_PICKED_MASK << shift)) | answer << shift;
}

/* Puts a save on the card as its first save file, or with NULL leaves it without one. */
static void Saves_PutOnCard(const u8 *data) {
    MemoryCardFile file;
    u32 entry = 0;

    MemoryCard_DeleteFile(MEMORY_CARD_PORT_1, FIRST_CARD_SAVE);
    if (data == NULL) {
        return;
    }
    MemoryCard_CreateFile(MEMORY_CARD_PORT_1, FIRST_CARD_SAVE, 1);
    MemoryCard_FindFile(MEMORY_CARD_PORT_1, FIRST_CARD_SAVE, &entry, &file);
    MemoryCard_Write(MEMORY_CARD_PORT_1, &file, 0, data, SAVE_FILE_SIZE);
}

/*
 * Makes the game's record of the card's saves, which it made as it listed
 * them, show the card as it now is: with the save as its only one, as its
 * screens list it, or with NULL none.
 */
static void Saves_ShowOnCard(const u8 *data) {
    SaveSummary *summary = &gGameSummaries[ANSWER_FIRST_SAVE];
    u32 i;

    gGameCard->saves = data != NULL ? 1 << ANSWER_FIRST_SAVE : 0;
    if (data == NULL) {
        memset(summary->unk0, 0, sizeof(summary->unk0));
        summary->place = PLACE_NO_SAVE;
        summary->play_time = NO_PLAY_TIME;
        return;
    }
    for (i = 0; i < SDL_arraysize(gSummaryUnknownOffsets); i++) {
        summary->unk0[i] = data[gSummaryUnknownOffsets[i]];
    }
    summary->place = data[SUMMARY_PLACE_OFFSET];
    summary->play_time = Saves_Read32(&data[SUMMARY_PLAY_TIME_OFFSET]);
}

/* The name of a place: gPlaceNames starts with each name's offset, so the first counts them. */
static void Saves_PlaceName(u8 place, char *name, u32 size) {
    if (place >= gGamePlaceNames[0] / sizeof(u16)) {
        snprintf(name, size, "?");
        return;
    }
    if (place == PLACE_CALBANIA) {
        snprintf(name, size, CALBANIA_NAME);
        return;
    }
    MessageText_Decode((const u8 *)gGamePlaceNames + gGamePlaceNames[place], name, size);
}

static void Saves_PlayTime(s32 frames, char *text, u32 size) {
    s32 seconds;

    if (frames < 0) {
        snprintf(text, size, "--:--:--");
        return;
    }
    seconds = MIN(frames, PLAY_TIME_MOST) / FRAMES_PER_SECOND;
    snprintf(text, size, "%02d:%02d:%02d", seconds / SECONDS_PER_HOUR, seconds % SECONDS_PER_HOUR / SECONDS_PER_MINUTE,
             seconds % SECONDS_PER_MINUTE);
}

/* A line of the list, with a value for the values' column, or NULL. */
static void Saves_AddLine(s32 line, u32 number, const char *label, const char *value, const char *description) {
    snprintf(gLabels[line], LINE_SIZE, "%s", label);
    snprintf(gValues[line], TIME_SIZE, "%s", value != NULL ? value : "");
    snprintf(gDescriptions[line], DESCRIPTION_SIZE, "%s", description);
    gChoices[line].label = gLabels[line];
    gChoices[line].value = value != NULL ? gValues[line] : NULL;
    gChoices[line].description = gDescriptions[line];
    gLineNumbers[line] = number;
}

/* A save's line: its number, where it was made, its play time, and when it was written below. */
static void Saves_AddSaveLine(s32 line, u32 number, const u8 *data) {
    char place[PLACE_NAME_SIZE];
    char time[TIME_SIZE];
    char label[LINE_SIZE];
    char description[DESCRIPTION_SIZE];
    SDL_DateTime written;

    Saves_PlaceName(data[SUMMARY_PLACE_OFFSET], place, sizeof(place));
    Saves_PlayTime(Saves_Read32(&data[SUMMARY_PLAY_TIME_OFFSET]), time, sizeof(time));
    snprintf(label, sizeof(label), "%*u  %s", NUMBER_COLUMNS, number, place);
    if (SDL_TimeToDateTime(SaveFiles_WrittenAt(number), &written, true)) {
        snprintf(description, sizeof(description), "Saved on %d %s %d at %02d:%02d.", written.day,
                 gMonths[written.month - 1], written.year, written.hour, written.minute);
    } else {
        description[0] = '\0';
    }
    Saves_AddLine(line, number, label, time, description);
}

/*
 * Lists the save files to pick from, and when saving a new one after
 * them, starting at save `start`, or else the new one; returns the number
 * of the save picked, or NO_SAVE if none was. With no saves to load, the
 * list says so, and where a memory card file is read in from.
 */
static u32 Saves_Pick(s32 saving, u32 start) {
    u8 data[SAVE_FILE_SIZE];
    char label[LINE_SIZE];
    char description[DESCRIPTION_SIZE];
    const MenuPrompts *prompts = saving ? &gSavePrompts : &gLoadPrompts;
    u32 new_number = NO_SAVE;
    s32 count = 0;
    s32 first = -1;
    s32 picked;
    u32 number;

    for (number = 1; number <= SAVE_FILES_MOST; number++) {
        if (!SaveFiles_Exists(number)) {
            new_number = new_number != NO_SAVE ? new_number : number;
            continue;
        }
        if (!SaveFiles_Read(number, data)) {
            continue;
        }
        if (number == start) {
            first = count;
        }
        Saves_AddSaveLine(count++, number, data);
    }
    if (saving && new_number != NO_SAVE) {
        snprintf(label, sizeof(label), "%*u  New save", NUMBER_COLUMNS, new_number);
        snprintf(description, sizeof(description), "Saves in a new file, number %u.", new_number);
        first = first >= 0 ? first : count;
        Saves_AddLine(count++, new_number, label, NULL, description);
    }
    if (!saving && count == 0) {
        snprintf(description, sizeof(description), "Put a PS1 memory card file at %s and choose Continue again.",
                 gOldCardPath);
        Saves_AddLine(count++, NO_SAVE, "No saves yet", NULL, description);
        prompts = &gNoSavesPrompts;
    }
    if (count == 0) {
        return NO_SAVE;
    }
    picked = Menu_Pick(saving ? "Save Game" : "Load Game", prompts, gChoices, count, MAX(first, 0));
    return picked == MENU_CANCELLED ? NO_SAVE : gLineNumbers[picked];
}

/* The save written last, or NO_SAVE if there are none. */
static u32 Saves_Newest(void) {
    SDL_Time newest = 0;
    u32 found = NO_SAVE;
    u32 number;

    for (number = 1; number <= SAVE_FILES_MOST; number++) {
        if (SaveFiles_Exists(number) && SaveFiles_WrittenAt(number) >= newest) {
            newest = SaveFiles_WrittenAt(number);
            found = number;
        }
    }
    return found;
}

/* Asks on the menu's panel before saving over a save, starting at Yes as the game's own question does. */
static s32 Saves_ConfirmOverwrite(u32 number) {
    char title[LINE_SIZE];
    static const MenuChoice choices[OVERWRITE_CHOICES] = {{"Yes", "Previous save data will be lost.", NULL},
                                                          {"No", "Goes back to the list.", NULL}};

    snprintf(title, sizeof(title), "Overwrite save %u?", number);
    return Menu_Pick(title, &gOverwritePrompts, choices, OVERWRITE_CHOICES, OVERWRITE_YES) == OVERWRITE_YES;
}

/*
 * The save picked from the list to load or to save in, or NO_SAVE if none
 * was. A load starts at the save written last, a save at the one picked
 * last. Saving over a save asks first, and No goes back to the list, at
 * that save.
 */
static u32 Saves_PickFromList(s32 saving) {
    u32 number = Saves_Pick(saving, saving ? gNumber : Saves_Newest());

    while (saving && number != NO_SAVE && SaveFiles_Exists(number) && !Saves_ConfirmOverwrite(number)) {
        number = Saves_Pick(saving, number);
    }
    return number;
}

/*
 * Each save the old card file has goes to a file numbered as the game
 * numbers it on the card, from 1, if the file is a whole card's image.
 * The card is left freshly formatted.
 */
static void Saves_Import(void) {
    u8 data[SAVE_FILE_SIZE];
    MemoryCardFile file;
    u32 entry = 0;

    if (MemoryCard_LoadImage(MEMORY_CARD_PORT_1, gOldCardPath)) {
        while (MemoryCard_FindFile(MEMORY_CARD_PORT_1, CARD_SAVES_PATTERN, &entry, &file)) {
            MemoryCard_Read(MEMORY_CARD_PORT_1, &file, 0, data, SAVE_FILE_SIZE);
            SaveFiles_Write(file.name[CARD_SAVE_NUMBER_INDEX] - '0' + 1, data);
        }
    }
    MemoryCard_Init();
}

/* The game's records of finished games become the best of its own and every save's. */
static void Saves_ReadRecords(void) {
    u8 data[SAVE_FILE_SIZE];
    u32 number;

    for (number = 1; number <= SAVE_FILES_MOST; number++) {
        if (!SaveFiles_Read(number, data)) {
            continue;
        }
        gGameSettings->shortest_clear_time =
            MIN((u32)gGameSettings->shortest_clear_time, Saves_Read32(&data[RECORD_SHORTEST_TIME_OFFSET]));
        gGameSettings->hardest_cleared =
            MAX((u16)gGameSettings->hardest_cleared, Saves_Read16(&data[RECORD_HARDEST_OFFSET]));
        gGameSettings->clear_count =
            MAX((u16)gGameSettings->clear_count, Saves_Read16(&data[RECORD_CLEAR_COUNT_OFFSET]));
    }
}

/* With no saves, the old card file's are read in, if it is there. */
static void Saves_ImportIfNone(void) {
    if (Saves_Newest() == NO_SAVE) {
        Saves_Import();
        Saves_ReadRecords();
    }
}

/*
 * In place of Logos_ReadRecords, with which the boot logos look through a
 * card's saves for the records: they come from the save files, as the card
 * has none on it until a save screen opens. Without them New Game would
 * never offer the difficulties a finished game unlocks.
 */
static u32 Saves_ReadRecordsForLogos(void) {
    Saves_ImportIfNone();
    Saves_ReadRecords();
    return Saves_Newest() != NO_SAVE ? LOGOS_FOUND_SAVES : LOGOS_NO_SAVES;
}

/*
 * The card question is answered with slot 1, and the card the game is
 * about to look at holds a save, if there is one, so that the load screen
 * goes on to its list; with no saves, the old card file's are read in
 * first, if it is there. Backing out of the list, the game asks it again,
 * which is answered with Cancel, and the screen closes.
 */
static void Saves_AnswerCardQuestion(s32 window) {
    u8 data[SAVE_FILE_SIZE];
    u32 newest;

    if (gBackingOut) {
        gBackingOut = FALSE;
        Saves_SetAnswer(window, ANSWER_NO_SLOT);
        return;
    }
    Saves_ImportIfNone();
    newest = Saves_Newest();
    Saves_PutOnCard(newest != NO_SAVE && SaveFiles_Read(newest, data) ? data : NULL);
    Saves_SetAnswer(window, ANSWER_SLOT_1);
}

static void Saves_AnswerList(s32 window, s32 saving) {
    u8 data[SAVE_FILE_SIZE];
    u32 number = Saves_PickFromList(saving);
    const u8 *picked;

    if (number == NO_SAVE) {
        gBackingOut = TRUE;
        Saves_SetAnswer(window, ANSWER_NO_SAVE);
        return;
    }
    gNumber = number;
    picked = SaveFiles_Read(number, data) ? data : NULL;
    Saves_PutOnCard(picked);
    Saves_ShowOnCard(picked);
    Saves_SetAnswer(window, ANSWER_FIRST_SAVE);
}

/* Whether a message is one of the game's own, one of `count` numbers. */
static s32 Saves_IsGameMessage(u32 messages, s32 number, const s32 *numbers, u32 count) {
    u32 i;

    if (messages != GAME_MESSAGES) {
        return FALSE;
    }
    for (i = 0; i < count; i++) {
        if (number == numbers[i]) {
            return TRUE;
        }
    }
    return FALSE;
}

/*
 * The card question, the list and the questions after it are answered.
 * The card question's prompt, the slot's name over the list, the
 * messages that speak only of the card and the summary of the save
 * picked are left out: there is no card, and the port's list showed the
 * save, numbered as its file is.
 */
s32 Saves_TakeMessage(s32 window, u32 messages, s32 number) {
    const u8 *message;

    if (window < 0 || messages == 0) {
        return FALSE;
    }
    if (Saves_IsGameMessage(messages, number, gCardOnlyMessages, SDL_arraysize(gCardOnlyMessages))) {
        return TRUE;
    }
    if (Saves_IsGameMessage(messages, number, gQuestionsAnsweredYes, SDL_arraysize(gQuestionsAnsweredYes))) {
        Saves_SetAnswer(window, ANSWER_YES);
        return TRUE;
    }
    message = Saves_Message(messages, number);
    if (Saves_NamesCardSlot(message)) {
        if (Saves_IsCardQuestion(message)) {
            Saves_AnswerCardQuestion(window);
        }
        return TRUE;
    }
    if (Saves_IsList(message)) {
        Saves_AnswerList(window, messages >= STAGE_OVERLAYS);
        return TRUE;
    }
    return Saves_IsPickedSummary(message);
}

/* As Card_StartWriteSave, which returns the file it is writing. */
static u32 Saves_StartWrite(void) {
    s32 file = Bridge_CallReplaced(gStartWriteAddress);

    gWriting = file != NO_FILE;
    return file;
}

/* The save the game has written on the card goes to its file. */
static void Saves_Keep(void) {
    u8 data[SAVE_FILE_SIZE];
    MemoryCardFile file;
    u32 entry = 0;

    MemoryCard_FindFile(MEMORY_CARD_PORT_1, FIRST_CARD_SAVE, &entry, &file);
    MemoryCard_Read(MEMORY_CARD_PORT_1, &file, 0, data, SAVE_FILE_SIZE);
    SaveFiles_Write(gNumber, data);
}

/* As Card_FinishTransfer, which returns how a transfer ended, once it has: a save written well is kept. */
static u32 Saves_FinishTransfer(void) {
    u32 result = Bridge_CallReplaced(gFinishTransferAddress);

    if (gWriting && result != TRANSFER_UNDER_WAY) {
        if (result == TRANSFER_DONE) {
            Saves_Keep();
        }
        gWriting = FALSE;
    }
    return result;
}

void Saves_Init(const char *folder, const char *old_card_path) {
    snprintf(gOldCardPath, sizeof(gOldCardPath), "%s", old_card_path);
    SaveFiles_Init(folder);
    gStartWriteAddress = Symbols_AddressOf("Card_StartWriteSave");
    gFinishTransferAddress = Symbols_AddressOf("Card_FinishTransfer");
    gGameCard = Memory_HostAddress(Symbols_AddressOf("gCard"));
    gGameSummaries = Memory_HostAddress(Symbols_AddressOf("gSaveSummaries"));
    gGameMessageFlags = Memory_HostAddress(Symbols_AddressOf("gMessageFlags"));
    gGamePlaceNames = Memory_HostAddress(Symbols_AddressOf("gPlaceNames"));
    gGameSettings = Memory_HostAddress(Symbols_AddressOf("D_8009C7F8"));
    Native_Register(Symbols_AddressOf("Logos_ReadRecords"), NATIVE_FUNCTION(Saves_ReadRecordsForLogos));
    Native_Register(gStartWriteAddress, NATIVE_FUNCTION(Saves_StartWrite));
    Native_Register(gFinishTransferAddress, NATIVE_FUNCTION(Saves_FinishTransfer));
}
