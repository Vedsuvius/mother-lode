#include "capture.h"

#include <stdio.h>
#include <string.h>

#include "gl.h"
#ifdef DEVELOPMENT
#include "interpolation.h"
#include "memory.h"
#endif
#include "menu_font.h"
#include "platform.h"
#include "product.h"

/* How long a capture's notice shows, in seconds. */
#define NOTICE_SECONDS 3.0
/* Room for a capture's folder's name, and for its notice, which can carry a path in SDL's error. */
#define NAME_SIZE 32
#define NOTICE_SIZE (PLATFORM_PATH_SIZE + 64)
/* The bytes of a pixel of the picture as read. */
#define PICTURE_PIXEL_BYTES 4

static char gFolder[PLATFORM_PATH_SIZE];
static char gSettingsPath[PLATFORM_PATH_SIZE];
static s32 gAsked;
static SDL_Surface *gNotice;
/* When the notice went up, in Platform_Seconds' time. */
static double gNoticeStart;

void Capture_Init(const char *folder, const char *settings_path) {
    snprintf(gFolder, sizeof(gFolder), "%s", folder);
    snprintf(gSettingsPath, sizeof(gSettingsPath), "%s", settings_path);
}

void Capture_Ask(void) {
    gAsked = TRUE;
}

/* The local time, to the millisecond, as a name that sorts as the time does. */
static bool Capture_Name(char *name) {
    SDL_Time now;
    SDL_DateTime time;

    if (!SDL_GetCurrentTime(&now) || !SDL_TimeToDateTime(now, &time, true)) {
        return false;
    }
    snprintf(name, NAME_SIZE, "%04d-%02d-%02d_%02d-%02d-%02d-%03d", time.year, time.month, time.day, time.hour,
             time.minute, time.second, time.nanosecond / (s32)SDL_NS_PER_MS);
    return true;
}

/*
 * The picture's pixels, read from its texture: its rows run from the top,
 * as video memory's do. Their alpha is the mask bit, which is left out.
 */
static bool Capture_WritePicture(const char *path, const GpuFrame *frame, const GpuDisplay *display) {
    s32 width = display->width * frame->scale;
    s32 height = display->height * frame->scale;
    SDL_Surface *picture = SDL_CreateSurface(width, height, SDL_PIXELFORMAT_RGBX32);
    GLuint framebuffer;
    bool written;

    if (picture == NULL) {
        return false;
    }
    gGl.GenFramebuffers(1, &framebuffer);
    gGl.BindFramebuffer(GL_READ_FRAMEBUFFER, framebuffer);
    gGl.FramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, frame->texture, 0);
    gGl.PixelStorei(GL_PACK_ALIGNMENT, PICTURE_PIXEL_BYTES);
    gGl.PixelStorei(GL_PACK_ROW_LENGTH, picture->pitch / PICTURE_PIXEL_BYTES);
    gGl.ReadPixels(frame->x * frame->scale, frame->y * frame->scale, width, height, GL_RGBA, GL_UNSIGNED_BYTE,
                   picture->pixels);
    gGl.PixelStorei(GL_PACK_ROW_LENGTH, 0);
    gGl.DeleteFramebuffers(1, &framebuffer);
    written = SDL_SavePNG(picture, path);
    SDL_DestroySurface(picture);
    return written;
}

#ifdef DEVELOPMENT
/* The PS1's memory and video memory. Only development builds save them, as they hold the game's code and data. */
static bool Capture_WriteMemory(const char *folder) {
    static u16 vram[VRAM_WIDTH * VRAM_HEIGHT];
    char path[PLATFORM_PATH_SIZE];

    snprintf(path, sizeof(path), "%sram.bin", folder);
    if (!SDL_SaveFile(path, Memory_HostAddress(RAM_ADDRESS), RAM_SIZE)) {
        return false;
    }
    snprintf(path, sizeof(path), "%svram.bin", folder);
    Gpu_StoreImage(0, 0, VRAM_WIDTH, VRAM_HEIGHT, vram);
    return SDL_SaveFile(path, vram, sizeof(vram));
}
#endif

/*
 * Takes a capture, its folder's path left in `folder`, stopping at the first
 * of its files that fails, with SDL's error saying why.
 */
static bool Capture_Take(char *folder, const GpuFrame *frame, const GpuDisplay *display) {
    /* The host's, which the captures folder's path ends with. */
    char separator = gFolder[strlen(gFolder) - 1];
    char name[NAME_SIZE];
    char path[PLATFORM_PATH_SIZE];

    if (!Capture_Name(name)) {
        return false;
    }
    snprintf(folder, PLATFORM_PATH_SIZE, "%s%s%c", gFolder, name, separator);
    if (!SDL_CreateDirectory(folder)) {
        return false;
    }
    snprintf(path, sizeof(path), "%spicture.png", folder);
    if (!Capture_WritePicture(path, frame, display)) {
        return false;
    }
#ifdef DEVELOPMENT
    if (!Capture_WriteMemory(folder)) {
        return false;
    }
    snprintf(path, sizeof(path), "%striangles.txt", folder);
    if (!Interpolation_WriteShown(path)) {
        return false;
    }
#endif
    snprintf(path, sizeof(path), "%ssettings.ini", folder);
    if (!SDL_CopyFile(gSettingsPath, path)) {
        return false;
    }
    snprintf(path, sizeof(path), "%sversion.txt", folder);
    return SDL_SaveFile(path, PRODUCT_VERSION, strlen(PRODUCT_VERSION));
}

static void Capture_ShowNotice(const char *text) {
    SDL_DestroySurface(gNotice);
    gNotice = MenuFont_Label(text);
    gNoticeStart = Platform_Seconds();
}

void Capture_TakeIfAsked(const GpuFrame *frame, const GpuDisplay *display) {
    char folder[PLATFORM_PATH_SIZE];
    char notice[NOTICE_SIZE];

    if (!gAsked) {
        return;
    }
    gAsked = FALSE;
    if (Capture_Take(folder, frame, display)) {
        snprintf(notice, sizeof(notice), "Captured to %s", folder);
    } else {
        snprintf(notice, sizeof(notice), "Capture failed: %s", SDL_GetError());
    }
    Capture_ShowNotice(notice);
}

SDL_Surface *Capture_Notice(void) {
    if (gNotice == NULL || Platform_Seconds() - gNoticeStart >= NOTICE_SECONDS) {
        return NULL;
    }
    return gNotice;
}
