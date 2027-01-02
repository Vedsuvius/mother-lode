/*
 * Shows the picture the GPU displays, from the texture the renderer leaves
 * video memory in (renderer.h), as large as fits in the window at the TV's
 * 4:3 shape, with black bars to fill the rest. With widescreen, a scene's
 * picture fills a window wider than that, and the GTE projects scenes that
 * much narrower, so that the picture, stretched across, shows more of the
 * scene at its right shape (widescreen.h). With an fps cap above 30, the
 * picture can be a frame drawn between the game's (interpolation.h). The
 * launcher, before the game starts, is shown in the picture's place
 * (launcher.h). The settings menu, while it is open, is shown over the
 * picture (menu.h), and labels in its top corners: with show_fps, how many
 * pictures the window shows a second, at the left (fps_counter.h), and a
 * capture's notice, at the right (capture.h).
 */
#include "video.h"

#include "capture.h"
#include "cheats.h"
#include "draw_distance.h"
#include "fps_counter.h"
#include "game_clock.h"
#include "gl.h"
#include "gpu.h"
#include "gte.h"
#include "haze.h"
#include "interpolation.h"
#include "launcher.h"
#include "menu.h"
#include "menu_font.h"
#include "model_detail.h"
#include "player_input.h"
#include "renderer.h"
#include "settings.h"
#include "silhouette.h"
#include "widescreen.h"
#include "window.h"

/* A PS1 picture has the TV's shape, whatever its size in pixels. */
#define TV_ASPECT (4.0 / 3.0)
/* The lines a PS1 picture usually has: the automatic resolution scale draws enough times as many for the window. */
#define USUAL_PICTURE_LINES 240
/*
 * The latest after a vblank, in seconds, that a display moved shows from
 * it rather than from the next. The PS1's CPU moves the display to the
 * frame it has just finished straight after a vblank, in the vertical
 * blank, about 1.5 ms; the port's, interpreting, with the window presented
 * between, can take longer. Half a field allows for that, and leaves a
 * display moved later, as when the game runs slow, for the next vblank.
 */
#define LATEST_DISPLAY_MOVE_SECONDS 0.008

/*
 * A triangle that covers the picture's part of the window, made from its
 * vertices' numbers alone, with the picture stretched over it. The
 * picture's first row is its top: the window's top is at y = 1.
 */
static const char gVertexShader[] =
    "#version 330 core\n"
    "out vec2 position_in_picture;\n"
    "void main() {\n"
    "    vec2 corner = vec2(gl_VertexID & 1, gl_VertexID >> 1) * 2.0;\n"
    "    position_in_picture = vec2(corner.x, 1.0 - corner.y);\n"
    "    gl_Position = vec4(corner * 2.0 - 1.0, 0.0, 1.0);\n"
    "}\n";

static const char gFragmentShader[] =
    GLSL_VRAM_PREAMBLE
    "uniform sampler2D vram;\n"
    "uniform ivec2 display_origin;\n"
    "uniform ivec2 display_size;\n"
    "uniform ivec2 picture_size;\n"
    "uniform bool is_24_bit;\n"
    "in vec2 position_in_picture;\n"
    "out vec4 color;\n"
    /*
     * Each window pixel shows the display's pixels, at the resolution they
     * were drawn at, that its square covers, each weighted by how much of it
     * it covers. With more window pixels than drawn ones, each drawn pixel is
     * a sharp block, blended with its neighbour only in the window pixel
     * where they meet, without some blocks a pixel wider than others. With
     * fewer, as when the automatic resolution scale rounds up, each window
     * pixel is the average of all the drawn ones in it.
     */
    "vec3 Pixel15Bit() {\n"
    "    ivec2 size = display_size * vram_scale;\n"
    "    vec2 pixels_per_window_pixel = vec2(size) / vec2(picture_size);\n"
    "    vec2 first = position_in_picture * vec2(size) - 0.5 * pixels_per_window_pixel;\n"
    "    vec2 last = first + pixels_per_window_pixel;\n"
    "    vec3 sum = vec3(0.0);\n"
    "    for (int y = int(floor(first.y)); y < int(ceil(last.y)); y++) {\n"
    "        float height = min(last.y, float(y + 1)) - max(first.y, float(y));\n"
    "        for (int x = int(floor(first.x)); x < int(ceil(last.x)); x++) {\n"
    "            float width = min(last.x, float(x + 1)) - max(first.x, float(x));\n"
    /* The display's edges aren't blended with what is beside it in video memory. */
    "            ivec2 pixel = clamp(ivec2(x, y), ivec2(0), size - 1);\n"
    "            sum += texelFetch(vram, display_origin * vram_scale + pixel, 0).rgb * width * height;\n"
    "        }\n"
    "    }\n"
    "    return sum / (pixels_per_window_pixel.x * pixels_per_window_pixel.y);\n"
    "}\n"
    /* In 24-bit mode each row's 16-bit words hold bytes of red, green and blue, one pixel after another. */
    "float DisplayByte(int row, int index) {\n"
    "    uint word = VramPixel(vram, display_origin.x + index / 2, row);\n"
    "    return float((word >> (index % 2 * 8)) & 0xFFu) / 255.0;\n"
    "}\n"
    "vec3 Pixel24Bit() {\n"
    "    ivec2 pixel = ivec2(position_in_picture * vec2(display_size));\n"
    "    int row = display_origin.y + pixel.y;\n"
    "    int first_byte = pixel.x * 3;\n"
    "    return vec3(DisplayByte(row, first_byte), DisplayByte(row, first_byte + 1), DisplayByte(row, first_byte + 2));\n"
    "}\n"
    "void main() {\n"
    "    color = vec4(is_24_bit ? Pixel24Bit() : Pixel15Bit(), 1.0);\n"
    "}\n";

/* An overlay's pixels, each one a whole number of the window's, so that it stays sharp. */
static const char gOverlayFragmentShader[] =
    "#version 330 core\n"
    "uniform sampler2D overlay;\n"
    "in vec2 position_in_picture;\n"
    "out vec4 color;\n"
    "void main() {\n"
    "    color = texelFetch(overlay, ivec2(position_in_picture * vec2(textureSize(overlay, 0))), 0);\n"
    "}\n";

/* Where the picture goes in the window, in its pixels, from its bottom left as OpenGL has them. */
typedef struct PictureArea {
    s32 x;
    s32 y;
    s32 width;
    s32 height;
} PictureArea;

/* A picture blended over the game's, as the settings menu, in a texture of its size. */
typedef struct Overlay {
    GLuint texture;
    s32 width;
    s32 height;
} Overlay;

static GLuint gProgram;
static GLuint gVertexArray;
static GLint gScaleLocation;
static GLint gOriginLocation;
static GLint gDisplaySizeLocation;
static GLint gPictureSizeLocation;
static GLint gIs24BitLocation;
static GLuint gOverlayProgram;
static Overlay gLauncherOverlay;
static Overlay gMenuOverlay;
static Overlay gFpsCounterOverlay;
static Overlay gCaptureNoticeOverlay;

/* What the window shows: the display as the renderer kept it when the window took it, and where it was. */
static GpuFrame gShownFrame;
static GpuDisplay gShownDisplay;
/*
 * Whether it was a scene's then. The game can clear its picture before the
 * window takes the next, as it does when the menu opens: asked later, the
 * world last shown was drawn squeezed to the TV's shape.
 */
static s32 gShownIsScene;
/* When the last vblank was, in GameClock_Seconds' time. */
static double gVBlankSeconds;

/* A scene's picture's width over its height: the TV's, or with widescreen, the window's if it is wider. */
static double Video_SceneAspect(s32 window_width, s32 window_height) {
    double window_aspect = (double)window_width / window_height;

    return gSettings.widescreen && window_aspect > TV_ASPECT ? window_aspect : TV_ASPECT;
}

/* The largest area of the window with a picture's shape, its width over its height, in its middle. */
static PictureArea Video_PictureArea(s32 window_width, s32 window_height, double aspect) {
    PictureArea area;

    if (window_width > window_height * aspect) {
        area.height = window_height;
        area.width = window_height * aspect;
    } else {
        area.width = window_width;
        area.height = window_width / aspect;
    }
    area.x = (window_width - area.width) / 2;
    area.y = (window_height - area.height) / 2;
    return area;
}

/*
 * The frame to show: with an fps cap above 30, a picture of the display
 * drawn part of the way from the frame before (interpolation.h), and
 * otherwise the display as it was at the last vblank.
 */
static GpuFrame Video_FrameToShow(void) {
    GpuFrame picture;

    if (!gShownDisplay.is_24_bit && Interpolation_Picture(GameClock_Seconds(), &picture)) {
        return picture;
    }
    return gShownFrame;
}

/* The frame shown is a scene's at a scene's shape, and otherwise at the TV's (see widescreen.h). */
static void Video_DrawPicture(const GpuFrame *frame, s32 width, s32 height) {
    PictureArea area = Video_PictureArea(width, height, gShownIsScene ? Video_SceneAspect(width, height) : TV_ASPECT);

    gGl.Viewport(area.x, area.y, area.width, area.height);
    gGl.UseProgram(gProgram);
    gGl.BindVertexArray(gVertexArray);
    gGl.BindTexture(GL_TEXTURE_2D, frame->texture);
    gGl.Uniform1i(gScaleLocation, frame->scale);
    gGl.Uniform2i(gOriginLocation, frame->x, frame->y);
    gGl.Uniform2i(gDisplaySizeLocation, gShownDisplay.width, gShownDisplay.height);
    gGl.Uniform2i(gPictureSizeLocation, area.width, area.height);
    gGl.Uniform1i(gIs24BitLocation, gShownDisplay.is_24_bit);
    gGl.DrawArrays(GL_TRIANGLES, 0, 3);
}

/* Copies an overlay's picture into its texture, making a new texture if the picture is another size. */
static void Video_UploadOverlay(Overlay *overlay, const SDL_Surface *picture) {
    if (picture->w != overlay->width || picture->h != overlay->height) {
        gGl.DeleteTextures(1, &overlay->texture);
        overlay->texture = Gl_CreateTexture(picture->w, picture->h);
        overlay->width = picture->w;
        overlay->height = picture->h;
    }
    gGl.BindTexture(GL_TEXTURE_2D, overlay->texture);
    gGl.PixelStorei(GL_UNPACK_ROW_LENGTH, picture->pitch / SDL_BYTESPERPIXEL(picture->format));
    gGl.TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, picture->w, picture->h, GL_RGBA, GL_UNSIGNED_BYTE, picture->pixels);
    gGl.PixelStorei(GL_UNPACK_ROW_LENGTH, 0);
}

/*
 * Blends an overlay's picture over the window, each of its pixels `scale`
 * of the window's each way, from (x, y) in the window's pixels, its bottom
 * left as OpenGL has them.
 */
static void Video_DrawOverlay(Overlay *overlay, const SDL_Surface *picture, s32 x, s32 y, s32 scale) {
    Video_UploadOverlay(overlay, picture);
    gGl.Viewport(x, y, picture->w * scale, picture->h * scale);
    gGl.Enable(GL_BLEND);
    gGl.BlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
    /* The window's alpha is left as it was: nothing shows through it. */
    gGl.BlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
    gGl.UseProgram(gOverlayProgram);
    gGl.BindVertexArray(gVertexArray);
    gGl.DrawArrays(GL_TRIANGLES, 0, 3);
}

/* The launcher, while it is open, over the whole window from its top left. */
static void Video_DrawLauncher(s32 width, s32 height) {
    s32 scale;
    SDL_Surface *launcher = Launcher_Draw(width, height, &scale);

    if (launcher != NULL) {
        Video_DrawOverlay(&gLauncherOverlay, launcher, 0, height - launcher->h * scale, scale);
    }
}

/* The settings menu, if it is open, over the middle of the window. */
static void Video_DrawMenu(s32 width, s32 height) {
    s32 scale;
    SDL_Surface *menu = Menu_Draw(width, height, &scale);

    if (menu != NULL) {
        Video_DrawOverlay(&gMenuOverlay, menu, (width - menu->w * scale) / 2, (height - menu->h * scale) / 2, scale);
    }
}

/* A label (MenuFont_Label) in the window's top left corner, or its top right. */
static void Video_DrawLabel(Overlay *overlay, const SDL_Surface *label, s32 at_right, s32 width, s32 height) {
    s32 scale = MenuFont_LabelScale(height);

    Video_DrawOverlay(overlay, label, at_right ? width - label->w * scale : 0, height - label->h * scale, scale);
}

static void Video_DrawLabels(s32 width, s32 height) {
    SDL_Surface *counter = gSettings.show_fps ? FpsCounter_Label() : NULL;
    SDL_Surface *notice = Capture_Notice();

    if (counter != NULL) {
        Video_DrawLabel(&gFpsCounterOverlay, counter, FALSE, width, height);
    }
    if (notice != NULL) {
        Video_DrawLabel(&gCaptureNoticeOverlay, notice, TRUE, width, height);
    }
}

/*
 * An in-between picture is drawn before the window's framebuffer and state
 * are set: the renderer draws it with framebuffers and state of its own.
 * A skipped opening's pictures aren't shown: the window is black.
 */
static void Video_Draw(s32 width, s32 height) {
    s32 is_shown = gShownDisplay.enabled && gShownDisplay.width != 0 && gShownDisplay.height != 0
                && !PlayerInput_OpeningIsHidden();
    GpuFrame frame = gShownFrame;

    if (is_shown) {
        frame = Video_FrameToShow();
        Capture_TakeIfAsked(&frame, &gShownDisplay);
    }
    gGl.BindFramebuffer(GL_FRAMEBUFFER, 0);
    gGl.Disable(GL_SCISSOR_TEST);
    gGl.Disable(GL_BLEND);
    gGl.ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    gGl.Clear(GL_COLOR_BUFFER_BIT);
    if (is_shown) {
        Video_DrawPicture(&frame, width, height);
    }
    Video_DrawLauncher(width, height);
    Video_DrawLabels(width, height);
    Video_DrawMenu(width, height);
    FpsCounter_NotePicture();
}

void Video_Init(void) {
    gProgram = Gl_CreateProgram(gVertexShader, NULL, gFragmentShader);
    gGl.UseProgram(gProgram);
    /* Video memory is read from texture unit 0. */
    gGl.Uniform1i(Gl_UniformLocation(gProgram, "vram"), 0);
    gScaleLocation = Gl_UniformLocation(gProgram, "vram_scale");
    gOriginLocation = Gl_UniformLocation(gProgram, "display_origin");
    gDisplaySizeLocation = Gl_UniformLocation(gProgram, "display_size");
    gPictureSizeLocation = Gl_UniformLocation(gProgram, "picture_size");
    gIs24BitLocation = Gl_UniformLocation(gProgram, "is_24_bit");
    gOverlayProgram = Gl_CreateProgram(gVertexShader, NULL, gOverlayFragmentShader);
    gGl.UseProgram(gOverlayProgram);
    /* Overlays' pictures are read from texture unit 0 too. */
    gGl.Uniform1i(Gl_UniformLocation(gOverlayProgram, "overlay"), 0);
    /* The triangle needs no vertex data, but the core profile only draws with a vertex array bound. */
    gGl.GenVertexArrays(1, &gVertexArray);
    Window_SetDrawFunction(Video_Draw);
}

/* The setting's resolution scale, or for the automatic one, the least that draws every line the picture shows. */
static u32 Video_ResolutionScale(void) {
    s32 width;
    s32 height;
    u32 scale;

    if (gSettings.resolution_scale != RESOLUTION_SCALE_AUTOMATIC) {
        return gSettings.resolution_scale;
    }
    Window_SizeInPixels(&width, &height);
    scale = (Video_PictureArea(width, height, TV_ASPECT).height + USUAL_PICTURE_LINES - 1) / USUAL_PICTURE_LINES;
    return MAX(1, MIN(scale, GPU_RESOLUTION_SCALE_MAX));
}

/* How much narrower scenes are projected across: as much as their picture is wider than the TV's shape. */
static double Video_HorizontalScale(void) {
    s32 width;
    s32 height;

    Window_SizeInPixels(&width, &height);
    return TV_ASPECT / Video_SceneAspect(width, height);
}

/* The window shows the display as it is now, from `seconds` on. */
static void Video_ShowDisplay(double seconds) {
    gShownFrame = Gpu_KeepDisplay();
    gShownDisplay = gGpuDisplay;
    gShownIsScene = Widescreen_IsScene(gShownDisplay.x, gShownDisplay.y);
    Interpolation_ShowDisplay(&gShownDisplay, seconds);
}

void Video_VBlank(void) {
    Widescreen_SetScale(Video_HorizontalScale());
    Gpu_SetResolutionScale(Video_ResolutionScale());
    Gpu_SetTrueColor(gSettings.true_color);
    Gpu_SetPreciseGeometry(gSettings.precise_geometry);
    Gte_SetPreciseGeometry(gSettings.precise_geometry);
    Gpu_SetMultisampling(gSettings.msaa);
    Gpu_SetSupersampling(gSettings.supersampling);
    Gpu_SetBilinearFiltering(gSettings.bilinear_filtering);
    Gpu_SetShadowsHidden(gSettings.hidden_shadows);
    Gpu_SetSilhouette(gSettings.terrain_silhouette && gSettings.precise_geometry);
    Silhouette_Set(gSettings.terrain_silhouette && gSettings.precise_geometry);
    ModelDetail_Set(gSettings.full_detail_models, gSettings.precise_geometry);
    Cheats_Apply();
    Gte_SetFog(gSettings.fog);
    Haze_Set(gSettings.haze);
    DrawDistance_Set(gSettings.draw_distance, gSettings.fog, gSettings.haze);
    Interpolation_SetOn(gSettings.fps_cap != FPS_CAP_30);
    gVBlankSeconds = GameClock_Seconds();
    Video_ShowDisplay(gVBlankSeconds);
}

void Video_DisplaySet(void) {
    s32 moved = gGpuDisplay.x != gShownDisplay.x || gGpuDisplay.y != gShownDisplay.y;

    if (moved && GameClock_Seconds() - gVBlankSeconds <= LATEST_DISPLAY_MOVE_SECONDS) {
        Video_ShowDisplay(gVBlankSeconds);
    }
}
