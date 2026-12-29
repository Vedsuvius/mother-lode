/*
 * The port's releases are on GitHub, each under its version as a tag. The
 * page of the latest redirects to its tag's, so asking where it redirects
 * to gives the latest version, without GitHub's API and its hourly limit.
 * A release holds the program for each platform (update_platform.h) and
 * SHA256SUMS, the checksum of each as sha256sum writes them, made when the
 * release is built (the Makefile's checksums). A download that doesn't
 * match its checksum, cut short or changed on the way, isn't installed.
 * The checksum comes from the same page as the program, so it shows the
 * download is whole, not who made it.
 */
#include "update.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "platform.h"
#include "product.h"
#include "program.h"
#include "sha256.h"
#include "update_platform.h"

#define RELEASES_URL "https://github.com/Vedsuvius/mother-lode/releases"
#define CHECKSUMS_NAME "SHA256SUMS"
/* A version is three numbers with dots between, which is all a tag taken as one may hold. */
#define VERSION_NUMBERS 3
#define VERSION_CHARACTERS "0123456789."
#define VERSION_SIZE 32
#define NAME_SIZE 128
#define URL_SIZE 256
#define PROBLEM_SIZE 256
/* A line of SHA256SUMS: a checksum, two spaces, a file's name. */
#define CHECKSUMS_LINE_SIZE (SHA256_TEXT_SIZE + NAME_SIZE)
/* The check gives up after this long, in seconds: without a network it would otherwise wait on one. */
#define CHECK_SECONDS "5"
/* A download gives up if no connection is made in this long, in seconds. */
#define CONNECT_SECONDS "10"
/* And if it then comes slower than this many bytes a second for this many seconds. */
#define STALLED_BYTES_PER_SECOND "1000"
#define STALLED_SECONDS "30"

static UpdateState gState = UPDATE_NOT_CHECKED;
/* curl, while it checks or downloads. */
static SDL_Process *gFetching;
static char gVersion[VERSION_SIZE];
static char gProblem[PROBLEM_SIZE];
/* The download: the folder it goes to, the release's name, and where it and the checksums are kept. */
static char gWorkFolder[PLATFORM_PATH_SIZE];
static char gReleaseName[NAME_SIZE];
static char gReleasePath[PLATFORM_PATH_SIZE];
static char gChecksumsPath[PLATFORM_PATH_SIZE];

static void Update_RemoveTree(const char *path);

static SDL_EnumerationResult SDLCALL Update_RemoveEntry(void *userdata, const char *folder, const char *name) {
    char path[PLATFORM_PATH_SIZE];

    snprintf(path, sizeof(path), "%s%s", folder, name);
    Update_RemoveTree(path);
    return SDL_ENUM_CONTINUE;
}

/* Deletes a file, or a folder and all that is in it. What can't be deleted is left for the next time. */
static void Update_RemoveTree(const char *path) {
    SDL_PathInfo info;

    if (SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_DIRECTORY) {
        SDL_EnumerateDirectory(path, Update_RemoveEntry, NULL);
    }
    SDL_RemovePath(path);
}

void Update_Init(void) {
    char folder[PLATFORM_PATH_SIZE];

    if (UpdatePlatform_WorkFolder(folder, sizeof(folder))) {
        Update_RemoveTree(folder);
    }
}

static s32 Update_ParseVersion(const char *text, u32 *numbers) {
    char extra;

    return strspn(text, VERSION_CHARACTERS) == strlen(text)
        && sscanf(text, "%u.%u.%u%c", &numbers[0], &numbers[1], &numbers[2], &extra) == VERSION_NUMBERS;
}

/* Whether a version is later than the port's own. */
static s32 Update_IsNewer(const u32 *numbers) {
    static const u32 own_numbers[] = {PRODUCT_VERSION_NUMBERS};
    u32 i;

    for (i = 0; i < VERSION_NUMBERS; i++) {
        if (numbers[i] != own_numbers[i]) {
            return numbers[i] > own_numbers[i];
        }
    }
    return FALSE;
}

/*
 * curl writes where the latest release's page redirects to, and nothing
 * if it couldn't ask. The page's own text, which says only that it has
 * moved, goes nowhere.
 */
void Update_StartCheck(void) {
    const char *arguments[] = {"curl", "--silent", "--max-time", CHECK_SECONDS, "--output", UpdatePlatform_NullDevice(),
                               "--write-out", "%{redirect_url}", RELEASES_URL "/latest", NULL};

    gFetching = Program_Start(arguments, TRUE);
    gState = gFetching != NULL ? UPDATE_CHECKING : UPDATE_CHECK_FAILED;
}

/* The redirect ends with the latest release's tag, after its last slash. */
static void Update_FinishCheck(void) {
    char *redirect = SDL_ReadProcess(gFetching, NULL, NULL);
    const char *tag = redirect != NULL ? strrchr(redirect, '/') : NULL;
    u32 numbers[VERSION_NUMBERS];

    if (tag == NULL || !Update_ParseVersion(tag + 1, numbers)) {
        gState = UPDATE_CHECK_FAILED;
    } else if (Update_IsNewer(numbers)) {
        snprintf(gVersion, sizeof(gVersion), "%s", tag + 1);
        gState = UPDATE_AVAILABLE;
    } else {
        gState = UPDATE_UP_TO_DATE;
    }
    SDL_free(redirect);
}

__attribute__((format(printf, 1, 2))) static void Update_Fail(const char *format, ...) {
    va_list arguments;

    va_start(arguments, format);
    vsnprintf(gProblem, sizeof(gProblem), format, arguments);
    va_end(arguments);
    gState = UPDATE_FAILED;
}

void Update_StartDownload(void) {
    char checksums_url[URL_SIZE];
    char release_url[URL_SIZE];
    const char *arguments[] = {"curl", "--silent", "--fail", "--location", "--connect-timeout", CONNECT_SECONDS,
                               "--speed-limit", STALLED_BYTES_PER_SECOND, "--speed-time", STALLED_SECONDS,
                               "--output", gChecksumsPath, checksums_url, "--output", gReleasePath, release_url, NULL};

    if (!UpdatePlatform_WorkFolder(gWorkFolder, sizeof(gWorkFolder))) {
        Update_Fail("This copy can't update itself. Version %s is at github.com/Vedsuvius/mother-lode.", gVersion);
        return;
    }
    if (!SDL_CreateDirectory(gWorkFolder)) {
        Update_Fail("Can't write to the folder " PRODUCT_TITLE " is in. Version %s is at "
                    "github.com/Vedsuvius/mother-lode.",
                    gVersion);
        return;
    }
    UpdatePlatform_ReleaseName(gVersion, gReleaseName, sizeof(gReleaseName));
    snprintf(gReleasePath, sizeof(gReleasePath), "%s%s", gWorkFolder, gReleaseName);
    snprintf(gChecksumsPath, sizeof(gChecksumsPath), "%s" CHECKSUMS_NAME, gWorkFolder);
    snprintf(release_url, sizeof(release_url), RELEASES_URL "/download/%s/%s", gVersion, gReleaseName);
    snprintf(checksums_url, sizeof(checksums_url), RELEASES_URL "/download/%s/" CHECKSUMS_NAME, gVersion);
    gFetching = Program_Start(arguments, FALSE);
    if (gFetching == NULL) {
        Update_Fail("Can't download version %s: curl couldn't be started.", gVersion);
        return;
    }
    gState = UPDATE_DOWNLOADING;
}

/*
 * The checksum SHA256SUMS lists for the release downloaded. Its lines are
 * sha256sum's: the checksum, a space, a space or an asterisk, and the
 * file's name.
 */
static s32 Update_ListedChecksum(char *checksum) {
    FILE *file = Platform_OpenFile(gChecksumsPath, "r");
    char line[CHECKSUMS_LINE_SIZE];
    char name[NAME_SIZE];
    s32 found = FALSE;

    if (file == NULL) {
        return FALSE;
    }
    while (!found && fgets(line, sizeof(line), file) != NULL) {
        found = sscanf(line, "%64[0-9a-f]%*[ *]%127s", checksum, name) == 2 && strcmp(name, gReleaseName) == 0;
    }
    fclose(file);
    return found;
}

static s32 Update_DownloadIsWhole(void) {
    char listed[SHA256_TEXT_SIZE];
    char downloaded[SHA256_TEXT_SIZE];

    return Update_ListedChecksum(listed) && Sha256_OfFile(gReleasePath, downloaded) && strcmp(listed, downloaded) == 0;
}

static void Update_FinishDownload(void) {
    if (!Update_DownloadIsWhole()) {
        Update_Fail("Version %s didn't download whole. Check the network and try again.", gVersion);
        return;
    }
    if (!UpdatePlatform_Install(gWorkFolder, gReleaseName)) {
        Update_Fail("Version %s couldn't be put in place of this one, which is as it was.", gVersion);
        return;
    }
    UpdatePlatform_Restart();
}

void Update_Poll(void) {
    if (gFetching == NULL || !SDL_WaitProcess(gFetching, false, NULL)) {
        return;
    }
    if (gState == UPDATE_CHECKING) {
        Update_FinishCheck();
    } else {
        Update_FinishDownload();
    }
    SDL_DestroyProcess(gFetching);
    gFetching = NULL;
}

UpdateState Update_State(void) {
    return gState;
}

const char *Update_Version(void) {
    return gVersion;
}

u64 Update_DownloadedBytes(void) {
    SDL_PathInfo info;

    return SDL_GetPathInfo(gReleasePath, &info) ? info.size : 0;
}

const char *Update_Problem(void) {
    return gProblem;
}
