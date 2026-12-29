/*
 * The window, through SDL, with an OpenGL context to draw the picture into
 * it, which it presents at the monitor's own refreshes, as often as the fps
 * cap allows, or without vsync as often as it can (Window_Poll). It
 * starts filling the screen if the settings say so, and otherwise at a
 * size that suits the screen. In a development build, its title says
 * how the GPU is drawing, and how many of a frame's corners it found in the
 * frame before (corner_match.h), and F2 switches to the GPU's other
 * renderer, to compare them. The window follows the settings menu's
 * (menu.h) changes. CAPTURE_KEY (input.h) takes a capture (capture.h).
 */
#include "window.h"

#include <math.h>
#include <stdlib.h>
#ifdef DEVELOPMENT
#include <stdio.h>
#include <string.h>
#endif

#include <SDL3/SDL.h>

#include "capture.h"
#ifdef DEVELOPMENT
#include "corner_match.h"
#include "fps_counter.h"
#endif
#include "gl.h"
#include "gpu.h"
#include "input.h"
#include "platform.h"
#include "port.h"
#include "settings.h"

/* The PS1's usual picture size: a window starts at the largest whole number of times it that fits the screen well. */
#define PICTURE_WIDTH 320
#define PICTURE_HEIGHT 240
/* How much of the screen a window may start out taking, in each direction, as a fraction. */
#define SCREEN_SHARE_NUMERATOR 4
#define SCREEN_SHARE_DENOMINATOR 5
/*
 * OpenGL 4.0's core profile, which every desktop GPU of the last decade
 * has, the Steam Deck's included: 4.0 for shading each sample on its own,
 * for supersampling.
 */
#define OPENGL_MAJOR_VERSION 4
#define OPENGL_MINOR_VERSION 0
/* SDL_GL_SetSwapInterval's settings for swapping at the monitor's next vblank, with vsync, or at once. */
#define SWAP_AT_VBLANK 1
#define SWAP_AT_ONCE 0
/* The refresh rate taken for a monitor SDL can't tell one for, in pictures a second. */
#define USUAL_REFRESH_RATE 60.0f
/*
 * How long before the monitor's vblank to start drawing its picture: longer
 * than drawing it usually takes (about 0.01 ms), and than the port goes
 * between polls (a native routine can run for most of a millisecond).
 */
#define DRAW_LEAD_SECONDS 0.003

/*
 * The least time between pictures each fps cap allows, in seconds: none for
 * the game's own frames, each shown at every refresh until the next, for as
 * many as the monitor shows, or for no cap.
 */
static const double gFpsCapIntervals[FPS_CAP_COUNT] = {
    [FPS_CAP_60] = 1.0 / 60,
    [FPS_CAP_144] = 1.0 / 144,
    [FPS_CAP_165] = 1.0 / 165,
};

static SDL_Window *gWindow;
static void (*gDraw)(s32 width, s32 height);
/* Whether the pointer stays shown on the whole screen (Window_KeepPointer). */
static s32 gPointerKept;
/* The settings the window was last made to follow. */
static s32 gShownFullscreen;
static s32 gShownWidescreen;
static s32 gShownVsync;
/* When to start drawing the monitor's next picture (Window_Poll), in Platform_Seconds' time. */
static double gNextDrawSeconds;
/* The vblank an fps cap's next picture is due at, kept from picture to picture (Window_NextDrawSeconds). */
static double gCapVBlank;
/* When the last swap started and ended, in Platform_Seconds' time. */
static double gSwapStartSeconds;
static double gSwapEndSeconds;

/* Draws the picture and shows it. */
static void Window_Draw(void) {
    s32 width;
    s32 height;

    Window_SizeInPixels(&width, &height);
    gDraw(width, height);
    gSwapStartSeconds = Platform_Seconds();
    SDL_GL_SwapWindow(gWindow);
    gSwapEndSeconds = Platform_Seconds();
#ifdef DEVELOPMENT
    FpsCounter_NoteIdle(gSwapEndSeconds - gSwapStartSeconds);
#endif
}

/*
 * Redraws the window as soon as it needs it. While it is being dragged or
 * resized on Windows, SDL waits inside a loop of Windows' own and only
 * calls event watchers like this one, so this is what keeps it drawn then.
 */
static bool SDLCALL Window_OnEvent(void *unused, SDL_Event *event) {
    if (event->type == SDL_EVENT_WINDOW_EXPOSED) {
        Window_Draw();
    }
    return true;
}

#ifdef DEVELOPMENT
#define SWITCH_RENDERER_KEY SDL_SCANCODE_F2
#define TITLE_SIZE 128

static const char *gTitle;

/*
 * The title says which renderer draws, at what resolution, how anti-aliased,
 * and how many corners were found again. It is set only when that changes.
 */
static void Window_ShowTitle(void) {
    static char shown[TITLE_SIZE];
    char title[TITLE_SIZE];

    snprintf(title, sizeof(title), "%s (%s renderer, %ux resolution%s, %ux %s, %u%% of corners found again)", gTitle,
             Gpu_RendererName(), Gpu_ResolutionScale(),
             gSettings.resolution_scale == RESOLUTION_SCALE_AUTOMATIC ? ", automatic" : "", gSettings.msaa,
             gSettings.supersampling ? "SSAA" : "MSAA", CornerMatch_FoundPercent());
    if (strcmp(title, shown) != 0) {
        SDL_SetWindowTitle(gWindow, title);
        strcpy(shown, title);
    }
}
#endif

/* The largest whole number of times the PS1's picture that takes no more than its share of the screen, and at least once. */
static s32 Window_InitialScale(void) {
    SDL_Rect screen;
    s32 scale;

    if (!SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &screen)) {
        return 1;
    }
    scale = MIN(screen.w * SCREEN_SHARE_NUMERATOR / SCREEN_SHARE_DENOMINATOR / PICTURE_WIDTH,
                screen.h * SCREEN_SHARE_NUMERATOR / SCREEN_SHARE_DENOMINATOR / PICTURE_HEIGHT);
    return MAX(scale, 1);
}

/* The screen's width over its height, or the PS1 picture's if SDL can't tell. */
static double Window_ScreenAspect(void) {
    SDL_Rect screen;

    if (!SDL_GetDisplayBounds(SDL_GetPrimaryDisplay(), &screen)) {
        return (double)PICTURE_WIDTH / PICTURE_HEIGHT;
    }
    return (double)screen.w / screen.h;
}

/* A window's width for its height: the screen's shape with widescreen, which scenes fill (video.c), or the TV's. */
static s32 Window_WidthFor(s32 height) {
    if (gSettings.widescreen) {
        return height * Window_ScreenAspect();
    }
    return height * PICTURE_WIDTH / PICTURE_HEIGHT;
}

/* The mouse's pointer is only shown in a window, unless it is kept: on the whole screen the game has no use for it. */
static void Window_ShowPointer(void) {
    if (gSettings.fullscreen && !gPointerKept) {
        SDL_HideCursor();
    } else {
        SDL_ShowCursor();
    }
}

static void Window_SetFullscreen(s32 fullscreen) {
    SDL_SetWindowFullscreen(gWindow, fullscreen);
    Window_ShowPointer();
}

void Window_KeepPointer(s32 keep) {
    gPointerKept = keep;
    Window_ShowPointer();
}

/* SDL has the pointer in the window's own units, which a screen of high density has several pixels to. */
s32 Window_ReadPointer(s32 *x, s32 *y) {
    float density = SDL_GetWindowPixelDensity(gWindow);
    float window_x;
    float window_y;
    SDL_MouseButtonFlags buttons = SDL_GetMouseState(&window_x, &window_y);

    *x = window_x * density;
    *y = window_y * density;
    return (buttons & SDL_BUTTON_LMASK) != 0;
}

/* Every fps cap has vsync but an unlimited one. */
static s32 Window_WantsVsync(void) {
    return gSettings.fps_cap != FPS_CAP_UNLIMITED;
}

static void Window_SetVsync(s32 vsync) {
    SDL_GL_SetSwapInterval(vsync ? SWAP_AT_VBLANK : SWAP_AT_ONCE);
}

void Window_Open(const char *title) {
    s32 scale;

    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
        Port_Fatal("can't start SDL's video (%s)", SDL_GetError());
    }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, OPENGL_MAJOR_VERSION);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, OPENGL_MINOR_VERSION);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);

    scale = Window_InitialScale();
    gWindow = SDL_CreateWindow(title, Window_WidthFor(PICTURE_HEIGHT * scale), PICTURE_HEIGHT * scale,
                               SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (gWindow == NULL) {
        Port_Fatal("can't open a window (%s)", SDL_GetError());
    }
    if (SDL_GL_CreateContext(gWindow) == NULL) {
        Port_Fatal("can't use OpenGL %d.%d (%s)", OPENGL_MAJOR_VERSION, OPENGL_MINOR_VERSION, SDL_GetError());
    }
    Gl_Load();
    Window_SetFullscreen(gSettings.fullscreen);
    Window_SetVsync(Window_WantsVsync());
    gShownFullscreen = gSettings.fullscreen;
    gShownWidescreen = gSettings.widescreen;
    gShownVsync = Window_WantsVsync();
#ifdef DEVELOPMENT
    gTitle = title;
    Window_ShowTitle();
#endif
}

void Window_SetDrawFunction(void (*draw)(s32 width, s32 height)) {
    gDraw = draw;
    SDL_AddEventWatch(Window_OnEvent, NULL);
}

void Window_SizeInPixels(s32 *width, s32 *height) {
    SDL_GetWindowSizeInPixels(gWindow, width, height);
}

/*
 * A window takes widescreen's shape, keeping its height, fills the screen
 * or not, and has vsync or not, whenever the settings change.
 */
static void Window_FollowSettings(void) {
    s32 width;
    s32 height;

    if (gSettings.fullscreen != gShownFullscreen) {
        Window_SetFullscreen(gSettings.fullscreen);
        gShownFullscreen = gSettings.fullscreen;
    }
    if (Window_WantsVsync() != gShownVsync) {
        Window_SetVsync(Window_WantsVsync());
        gShownVsync = Window_WantsVsync();
    }
    if (gSettings.widescreen != gShownWidescreen) {
        if (!gSettings.fullscreen) {
            SDL_GetWindowSize(gWindow, &width, &height);
            SDL_SetWindowSize(gWindow, Window_WidthFor(height), height);
        }
        gShownWidescreen = gSettings.widescreen;
    }
}

static void Window_HandleEvents(void) {
    SDL_Event event;

    while (SDL_PollEvent(&event)) {
        Input_NoteDevice(&event);
        if (event.type == SDL_EVENT_QUIT) {
            exit(EXIT_SUCCESS);
        }
        if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && event.key.scancode == CAPTURE_KEY) {
            Capture_Ask();
        }
#ifdef DEVELOPMENT
        if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && event.key.scancode == SWITCH_RENDERER_KEY) {
            Gpu_SwitchRenderer();
        }
#endif
        if (event.type == SDL_EVENT_MOUSE_WHEEL) {
            Input_TurnWheel(event.wheel.integer_y);
        }
    }
}

void Window_Present(void) {
    Window_Draw();
    Window_HandleEvents();
    Window_FollowSettings();
#ifdef DEVELOPMENT
    Window_ShowTitle();
#endif
}

/* The system's handle for the monitor the window is on, where SDL has one, an HMONITOR on Windows, or NULL. */
static void *Window_Monitor(void) {
    SDL_PropertiesID display = SDL_GetDisplayProperties(SDL_GetDisplayForWindow(gWindow));

    return SDL_GetPointerProperty(display, SDL_PROP_DISPLAY_WINDOWS_HMONITOR_POINTER, NULL);
}

double Window_RefreshRate(void) {
    const SDL_DisplayMode *mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(gWindow));

    return mode != NULL && mode->refresh_rate > 0 ? mode->refresh_rate : USUAL_REFRESH_RATE;
}

/* How long the monitor the window is on shows each picture, in seconds. */
static double Window_RefreshPeriod(void) {
    return 1.0 / Window_RefreshRate();
}

/* The first of the monitor's vblanks after a time, from when one was and how far apart they are. */
static double Window_VBlankAfter(double seconds, double last_vblank, double period) {
    return last_vblank + (floor((seconds - last_vblank) / period) + 1) * period;
}

/*
 * When to start drawing the next picture, one having just been presented:
 * the lead before the first of the monitor's vblanks that is further off
 * than the lead, or, if it is later, before the vblank nearest the time an
 * fps cap of a number has the next picture due. The cap's times are its
 * interval apart, but never more than half a refresh before the first
 * vblank that can show a picture, so that pictures come at the cap's rate,
 * on average, wherever the monitor's vblanks fall. Where the system can't
 * say when its vblanks are, presenting is taken to have waited for one. It
 * needn't have: on Windows the swap often returns at once, which is why the
 * vblanks are asked for.
 *
 * With vsync, a swap waits while a picture presented before it is still to
 * be shown, as one is when the window is redrawn to be uncovered, or one
 * presented too late for its vblank; and from then on every swap would
 * wait, holding the game up, and every picture be shown a refresh late. A
 * swap that started before the vblank its picture was drawn for and ended
 * after it waited so, or, where the vblanks aren't known, one that took
 * most of a refresh; then the first vblank is left to the picture waiting,
 * and the queue empties. A picture only drawn too slowly for its vblank
 * didn't wait, and leaves nothing waiting to be shown.
 */
static double Window_NextDrawSeconds(void) {
    double now = Platform_Seconds();
    double interval = gFpsCapIntervals[gSettings.fps_cap];
    double period = Window_RefreshPeriod();
    double drawn_for = gNextDrawSeconds + DRAW_LEAD_SECONDS;
    double last_vblank;
    double vblank;
    s32 swap_waited;

    if (Platform_LastVBlank(Window_Monitor(), &last_vblank)) {
        swap_waited = gSwapStartSeconds < drawn_for && gSwapEndSeconds > drawn_for;
    } else {
        last_vblank = now;
        swap_waited = gSwapEndSeconds - gSwapStartSeconds > period / 2;
    }
    /* Half a refresh after the vblank drawn for: the vblanks are noted a little late, which mustn't give it again. */
    vblank = Window_VBlankAfter(fmax(now + DRAW_LEAD_SECONDS, drawn_for + period / 2), last_vblank, period);
    if (swap_waited) {
        vblank += period;
    }
    if (interval > 0) {
        gCapVBlank = fmax(gCapVBlank + interval, vblank - period / 2);
        vblank = fmax(vblank, Window_VBlankAfter(gCapVBlank - period / 2, last_vblank, period));
    }
    return vblank - DRAW_LEAD_SECONDS;
}

void Window_Poll(void) {
    if (Platform_Seconds() < gNextDrawSeconds) {
        return;
    }
    Window_Present();
    gNextDrawSeconds = Window_NextDrawSeconds();
}

void Window_PollWhileWaiting(void) {
    if (gSettings.fps_cap != FPS_CAP_UNLIMITED) {
        Window_Poll();
        return;
    }
    Window_Present();
    gNextDrawSeconds = Window_NextDrawSeconds();
}

double Window_SecondsUntilDraw(void) {
    if (gSettings.fps_cap == FPS_CAP_UNLIMITED) {
        return 0;
    }
    return fmax(gNextDrawSeconds - Platform_Seconds(), 0);
}
