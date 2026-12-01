#ifndef TURNED_QUAD_H
#define TURNED_QUAD_H

#include "common.h"
#include "precision.h"

/*
 * A textured quad facing the camera, turned to an angle of its own, as the
 * game draws a puff of the intro's clouds (cloud_rings.c) and a sprite of
 * the effects' list (effects.c), such as the core of a crystal drop. The
 * game projects three points in the camera's view, with no turn or move: a
 * corner, the opposite one and the middle. It puts the first two in the
 * quad as the GTE gave them, and works the other two out on the screen,
 * turning those a quarter turn about the middle, in whole pixels. The port
 * has no record of where the two worked out really are (precision.h), so
 * they sat a pixel or two from where they belong, a different amount each
 * frame, and the quad shook and changed shape as it moved.
 */
typedef struct {
    u32 tag;
    u32 code; /* and its colour */
    struct {
        u32 point;
        u32 texel; /* the first's has the colour table above it, the second's the texture page */
    } corners[4];
} TurnedQuad;

/* A quad's corners: the projected first and opposite, and each turned a quarter turn. */
enum {
    FIRST_CORNER,
    FIRST_TURNED,
    OPPOSITE_TURNED,
    OPPOSITE_CORNER,
    TURNED_QUAD_CORNERS
};

/*
 * Has the GTE project the quad's two turned corners from the first and
 * opposite corners' vertices turned, with its matrix set to no turn or
 * move, as the game projects the others, and gives each corner's record:
 * FALSE, with the quad as it was, if the first or opposite corner has no
 * record or the GTE kept none of a turned one. Each record's word is its
 * corner's point. In widescreen the GTE projects the quad narrower across,
 * so that turning the projected corners a quarter turn on the screen no
 * longer makes a square: a turned corner's point is put in the quad as
 * projected. At the TV's shape the two are the same but for rounding, and
 * the game's point is kept, as the PS1 has it.
 */
s32 TurnedQuad_Project(TurnedQuad *quad, PreciseVertex records[TURNED_QUAD_CORNERS]);

#endif /* TURNED_QUAD_H */
