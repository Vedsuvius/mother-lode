#ifndef PRECISION_H
#define PRECISION_H

#include "common.h"

/*
 * The GTE rounds the screen positions it projects to whole pixels, and the
 * game builds its GPU packets from those, so its polygons' corners jump
 * from pixel to pixel as they move, and with no depth left, the GPU can't
 * draw their textures in perspective. The port keeps each projected
 * position's exact value and depth in a record beside the rounded word,
 * wherever the interpreter copies the word: from the GTE's screen
 * registers to the CPU's registers and memory, and back. The GPU then
 * finds the record beside a vertex in a packet.
 *
 * A record holds the word it was made for, and counts only while what it
 * is kept beside still holds that word: whatever the game changes or makes
 * another way is drawn as the PS1 draws it. So nothing has to forget its
 * records when what they are beside is written to.
 *
 * A record also keeps where the exact camera puts the position, when it
 * can (see exact_camera.h), which corner of which model it is, to find it
 * again in the next frame (see corner_match.h), the number of the model
 * drawn, for the model's faces to hide each other by depth (gte.h), and
 * where it is in the world, to draw it where it would be between frames
 * (interpolation.h).
 */

/* Where a projected position is on the screen, before rounding. */
typedef struct ScreenPoint {
    float x;
    float y;
    float depth; /* how far from the camera, as the GTE's SZ */
} ScreenPoint;

typedef struct PreciseVertex {
    s32 valid;
    u32 word;                       /* the rounded position as the GTE gives it: x in the low 16 bits, y in the high */
    /*
     * Whether the exact position is known. Close to the camera or far off
     * the screen, where the GTE saturates, it isn't; but the GTE still
     * projected it, which makes its polygon part of a 3D scene.
     */
    s32 exact;
    /*
     * Whether, not exact, its points are where it would be on a screen that
     * went on forever, as far off the screen as it is, or near the camera or
     * behind it, at a negative depth: as the GTE would project it but for
     * its limits. Where the game drew a polygon with such a corner, the PS1
     * draws it stretched to wherever the GTE saturated it, which can be a
     * spike across the screen; the OpenGL renderer draws it where it is, and
     * cuts it off near the camera.
     */
    s32 beyond;
    ScreenPoint point;              /* where the game's camera puts it */
    s32 has_exact_camera_point;
    ScreenPoint exact_camera_point; /* where the exact camera puts it */
    /*
     * The vertex the GTE projected, as it was given it, and where in the
     * PS1's memory its x and y were loaded from, or 0 if they weren't; or,
     * for a point of one of the game's effects, what the point is (see
     * effects.c). The port gives some corners what they are, as no other
     * corner of their frame is: those are found in the frame before however
     * far they moved (corner_match.h).
     */
    s16 source[3];
    u8 unique;
    u32 source_address;
    /*
     * Whether it is a corner of something that lies on a surface of the
     * world, as a shadow lies on the ground: the OpenGL renderer draws that
     * over the surface whatever their depths.
     */
    s32 on_surface;
    /*
     * Where it is, if the GTE's sums were in the camera's units: where the
     * game's camera saw it, before projecting, and where that is in the
     * world, taken back from where the exact camera saw it, if it did, or
     * else the game's camera. It moves across and down the screen by
     * screen_scale times how far across and down a camera sees it move,
     * over its depth.
     */
    s32 in_world;
    float view[3];
    float world[3];
    float screen_scale[2];
} PreciseVertex;

/* A record, if it is one for `word`, or NULL. */
const PreciseVertex *Precision_For(const PreciseVertex *vertex, u32 word);

/* Keeps a copy of a record, or none if it is NULL. */
void Precision_Copy(PreciseVertex *to, const PreciseVertex *from);

/*
 * The record beside a word of RAM or the scratchpad, by its host address,
 * if it is one for the word there now; NULL for one with none, or for an
 * address outside both.
 */
const PreciseVertex *Precision_InMemory(const u32 *word);

/* Keeps a record beside a word of RAM or the scratchpad. */
void Precision_SetInMemory(const u32 *word, const PreciseVertex *vertex);

/*
 * A bit for each word of RAM, then of the scratchpad, then of the port's
 * own memory, from the lowest bit of the first byte up: set once a record
 * has been kept beside the word. A word whose bit is clear has no record,
 * which the recompiler's loads check without a call.
 */
const u8 *Precision_WordsKept(void);

/*
 * Copies a word of RAM or the scratchpad to another, as native code's own
 * copy of what lw and sw do: its record goes with it.
 */
void Precision_CopyWord(u32 *to, const u32 *from);

#endif /* PRECISION_H */
