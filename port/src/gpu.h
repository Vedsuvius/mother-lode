#ifndef GPU_H
#define GPU_H

#include "common.h"

/*
 * The PS1's GPU: its video memory, and the GP0 commands libgpu sends it,
 * which one of the port's renderers draws (renderer.h). The pixels are
 * 15-bit colours, red in the low bits, with a mask bit on top.
 */
#define VRAM_WIDTH 1024
#define VRAM_HEIGHT 512

/* What the GPU shows on the TV. */
typedef struct GpuDisplay {
    s32 enabled;
    u32 x;      /* where the picture starts in video memory */
    u32 y;
    u32 width;  /* in pixels */
    u32 height;
    s32 is_24_bit; /* pixels are 24-bit colours packed into the 16-bit words, as for movies */
} GpuDisplay;

extern GpuDisplay gGpuDisplay;

/* Sets up the renderers, once the window's OpenGL context is current. */
void Gpu_Init(void);

/* Sets the drawing state to what the GPU has after a reset. */
void Gpu_Reset(void);

/* Runs a sequence of GP0 commands, such as the body of a primitive. */
void Gpu_RunCommands(const u32 *words, u32 count);

/* What a word of GP0 commands holds, for following how what they draw moves between frames. */
typedef enum GpuWord {
    GPU_WORD_OTHER,       /* a colour, a texel, a size or a polyline's terminator */
    GPU_WORD_COMMAND,     /* a command's first word, which has the command in its top byte */
    GPU_WORD_POSITION,    /* a vertex's position, from the drawing offset */
    GPU_WORD_AREA_CORNER, /* the first word of a command setting a corner of the drawing area */
    GPU_WORD_OFFSET       /* the first word of the command setting the drawing offset */
} GpuWord;

/* What each of a sequence of whole GP0 commands' words holds, into `kinds`. */
void Gpu_KindsOfWords(const u32 *words, u32 count, GpuWord *kinds);

/* The point a word holds: a vertex's position, or the corner or offset a command sets, by the word's kind. */
void Gpu_PointOf(u32 word, GpuWord kind, s32 *x, s32 *y);

/*
 * Looks through the commands of an ordering table about to be drawn for the
 * shapes among its 2D polygons, which widescreen squeezes about their
 * middles (see gpu.c): start, then each entry's commands, then finish.
 */
void Gpu_StartFindingShapes(void);
void Gpu_FindShapesIn(const u32 *words, u32 count);
void Gpu_FinishFindingShapes(void);

/* Fills a rectangle of video memory, as the GP0 fill command does: no drawing area, no mask. */
void Gpu_Fill(s32 x, s32 y, s32 width, s32 height, u32 color);

/* Copies pixels between RAM and a rectangle of video memory. */
void Gpu_LoadImage(s32 x, s32 y, s32 width, s32 height, const u16 *pixels);
void Gpu_StoreImage(s32 x, s32 y, s32 width, s32 height, u16 *pixels);

/* Copies a rectangle of video memory to (x, y). */
void Gpu_MoveImage(s32 from_x, s32 from_y, s32 width, s32 height, s32 x, s32 y);

/* The most times the PS1's resolution the GPU draws at: 8 is 1920 lines, about a 4K screen's. */
#define GPU_RESOLUTION_SCALE_MAX 8

/*
 * Draws at `scale` times the PS1's resolution from now on, as far as the
 * renderer can: the software one draws only at the PS1's.
 */
void Gpu_SetResolutionScale(u32 scale);

/*
 * Draws in true colour from now on, or not, as far as the renderer can: the
 * software one draws only as the PS1 does. True colour keeps colours at 8
 * bits a channel, with nothing dithered, where the PS1 dithers them and
 * keeps 5.
 */
void Gpu_SetTrueColor(s32 true_color);

/*
 * Draws precise geometry from now on, or not, as far as the renderer can:
 * the software one draws only as the PS1 does. Precise geometry puts the
 * game's polygons where the GTE projected them, before it rounded them to
 * whole pixels (see precision.h), so they don't jump from pixel to pixel as
 * they move, and draws their textures and colours in perspective.
 */
void Gpu_SetPreciseGeometry(s32 precise_geometry);

/*
 * Keeps this many samples of each pixel from now on, at as many points in
 * it, as far as the renderer can: the software one keeps one. A pixel an
 * edge crosses shows the average of the samples each side, which smooths
 * edges (multisample anti-aliasing). 1 for none.
 */
void Gpu_SetMultisampling(u32 samples);

/*
 * Works out each of the samples multisampling keeps on its own from now on,
 * or not, as far as the renderer can. Multisampling alone works a pixel out
 * once, for all the samples a primitive covers, so it only smooths edges;
 * this smooths textures' shimmer, and the edges of their see-through parts,
 * too, at as many times the work as there are samples (supersampling).
 */
void Gpu_SetSupersampling(s32 supersampling);

/*
 * Filters 3D polygons' texels bilinearly from now on, or not, as far as the
 * renderer can: the software one doesn't. Each pixel blends the four texels
 * nearest its point in the texture rather than showing the one it is in,
 * which smooths textures up close. 2D pictures, such as text and menus,
 * keep their sharp texels.
 */
void Gpu_SetBilinearFiltering(s32 bilinear_filtering);

/*
 * Hides shadows behind what is clearly in front of them from now on, or
 * draws them over whatever is there in the game's order, as far as the
 * renderer can: the software one has no depth. A trial for the owner to
 * judge (docs/glitch-log.md, "Mega Man's feet and shadow show through a
 * block in front of him").
 */
void Gpu_SetShadowsHidden(s32 shadows_hidden);

/*
 * Draws what of Mega Man the ground hides over it, as a tinted shape of
 * him, from now on, or not, as far as the renderer can: the software one
 * has no depth. See silhouette.h.
 */
void Gpu_SetSilhouette(s32 silhouette);

/* How many times the PS1's resolution the renderer drawing now draws at. */
u32 Gpu_ResolutionScale(void);

/* A picture for the window to show (video.c) of video memory, or of part of it (see renderer.h). */
typedef struct GpuFrame {
    u32 texture; /* an OpenGL texture (a GLuint) */
    u32 scale;   /* how many times the PS1's resolution it is at */
    u32 x;       /* where the display starts in it, in the PS1's pixels */
    u32 y;
} GpuFrame;

/* A picture of the display as video memory has it now, which drawing after doesn't change. */
GpuFrame Gpu_KeepDisplay(void);

#ifdef DEVELOPMENT
/* Switches between the OpenGL and software renderers, to compare them. */
void Gpu_SwitchRenderer(void);

/* The renderer drawing now: "OpenGL" or "software". */
const char *Gpu_RendererName(void);
#endif

#endif /* GPU_H */
