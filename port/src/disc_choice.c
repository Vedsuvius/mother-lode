#include "disc_choice.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "boot.h"
#include "disc_image.h"
#include "platform.h"
#include "port.h"
#include "product.h"
#include "settings.h"

/* What SYSTEM.CNF boots on Mega Man Legends 2's disc: the North American release's, SLUS-01140. */
#define GAME_EXECUTABLE "SLUS_011.40"
#define PROBLEM_SIZE 512
#define MESSAGE_SIZE (PLATFORM_PATH_SIZE + PROBLEM_SIZE)
/* How long to wait between looks at whether the player has answered the file dialog. */
#define DIALOG_POLL_MS 10

/* What the file dialog's callback, which may run on a thread of its own, tells the main thread. */
typedef struct Answer {
    SDL_AtomicInt answered;
    s32 failed;                    /* the dialog couldn't be shown */
    char path[PLATFORM_PATH_SIZE]; /* the file chosen, or empty if the player cancelled */
} Answer;

static const SDL_DialogFileFilter gFilters[] = {
    {"Disc images (CUE, CHD, BIN, ISO, IMG)", "cue;chd;bin;iso;img"},
};

/* Opens a disc image and checks that it is Mega Man Legends 2's. Returns FALSE, with the reason, if not. */
static s32 DiscChoice_OpenGame(const char *path, char *problem) {
    char name[BOOT_NAME_SIZE];

    if (!DiscImage_Open(path, problem, PROBLEM_SIZE)) {
        return FALSE;
    }
    if (Boot_FindExecutableName(name) && strcmp(name, GAME_EXECUTABLE) == 0) {
        return TRUE;
    }
    DiscImage_Close();
    snprintf(problem, PROBLEM_SIZE,
             "That isn't Mega Man Legends 2's disc. The port plays the North American release, SLUS-01140.");
    return FALSE;
}

static void DiscChoice_Tell(const char *path, const char *problem, const char *advice) {
    char message[MESSAGE_SIZE];

    snprintf(message, sizeof(message), "%s\n\n%s%s", path, problem, advice);
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, PRODUCT_TITLE, message, NULL);
}

static void SDLCALL DiscChoice_OnAnswer(void *userdata, const char *const *files, int filter) {
    Answer *answer = userdata;

    answer->failed = files == NULL;
    if (files != NULL && files[0] != NULL) {
        SDL_strlcpy(answer->path, files[0], sizeof(answer->path));
    }
    SDL_SetAtomicInt(&answer->answered, TRUE);
}

/* Asks the player for the disc image in a file dialog. Returns FALSE if they cancel. */
static s32 DiscChoice_Ask(char *path) {
    Answer answer = {0};
    SDL_PropertiesID properties = SDL_CreateProperties();
    SDL_Event event;

    SDL_SetPointerProperty(properties, SDL_PROP_FILE_DIALOG_FILTERS_POINTER, (void *)gFilters);
    SDL_SetNumberProperty(properties, SDL_PROP_FILE_DIALOG_NFILTERS_NUMBER, SDL_arraysize(gFilters));
    SDL_SetStringProperty(properties, SDL_PROP_FILE_DIALOG_TITLE_STRING, "Choose Mega Man Legends 2's disc image");
    SDL_ShowFileDialogWithProperties(SDL_FILEDIALOG_OPENFILE, DiscChoice_OnAnswer, &answer, properties);
    SDL_DestroyProperties(properties);
    /* The answer can come through SDL's events, so they are taken while waiting. */
    while (!SDL_GetAtomicInt(&answer.answered)) {
        while (SDL_PollEvent(&event)) {
        }
        SDL_Delay(DIALOG_POLL_MS);
    }
    if (answer.failed) {
        Port_Fatal("can't show a dialog to choose the disc image (%s): start the port with the image's path",
                   SDL_GetError());
    }
    strcpy(path, answer.path);
    return path[0] != '\0';
}

void DiscChoice_Change(void) {
    char problem[PROBLEM_SIZE];
    char path[PLATFORM_PATH_SIZE];

    while (DiscChoice_Ask(path)) {
        if (DiscChoice_OpenGame(path, problem)) {
            DiscImage_Close();
            Settings_SetDiscImage(path);
            return;
        }
        DiscChoice_Tell(path, problem, "");
    }
}

void DiscChoice_Open(const char *argument) {
    char problem[PROBLEM_SIZE];
    char path[PLATFORM_PATH_SIZE];

    if (argument != NULL) {
        if (!DiscChoice_OpenGame(argument, problem)) {
            Port_Fatal("%s: %s", argument, problem);
        }
        return;
    }
    if (gSettings.disc_image[0] != '\0') {
        if (DiscChoice_OpenGame(gSettings.disc_image, problem)) {
            return;
        }
        DiscChoice_Tell(gSettings.disc_image, problem, "\n\nChoose the disc image again.");
    }
    while (DiscChoice_Ask(path)) {
        if (DiscChoice_OpenGame(path, problem)) {
            Settings_SetDiscImage(path);
            return;
        }
        DiscChoice_Tell(path, problem, "");
    }
    exit(EXIT_SUCCESS);
}
