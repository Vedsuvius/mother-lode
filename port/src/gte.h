#ifndef GTE_H
#define GTE_H

#include "common.h"
#include "precision.h"
#include "psyq/libgte.h"

/*
 * The GTE, the PS1's geometry coprocessor (coprocessor 2): fixed-point
 * vector and matrix arithmetic for perspective, lighting and depth cueing.
 * The interpreter runs its instructions here.
 */

/* The data registers. */
enum {
    GTE_DATA_VXY0, GTE_DATA_VZ0, GTE_DATA_VXY1, GTE_DATA_VZ1, GTE_DATA_VXY2, GTE_DATA_VZ2,
    GTE_DATA_RGBC, GTE_DATA_OTZ,
    GTE_DATA_IR0, GTE_DATA_IR1, GTE_DATA_IR2, GTE_DATA_IR3,
    GTE_DATA_SXY0, GTE_DATA_SXY1, GTE_DATA_SXY2, GTE_DATA_SXYP,
    GTE_DATA_SZ0, GTE_DATA_SZ1, GTE_DATA_SZ2, GTE_DATA_SZ3,
    GTE_DATA_RGB0, GTE_DATA_RGB1, GTE_DATA_RGB2, GTE_DATA_RES1,
    GTE_DATA_MAC0, GTE_DATA_MAC1, GTE_DATA_MAC2, GTE_DATA_MAC3,
    GTE_DATA_IRGB, GTE_DATA_ORGB, GTE_DATA_LZCS, GTE_DATA_LZCR,
    GTE_DATA_COUNT
};

/*
 * The control registers. The three matrices take five registers each, two
 * 16-bit entries to a register, row by row; the vectors three, one each.
 */
enum {
    GTE_CONTROL_ROTATION = 0,
    GTE_CONTROL_TRANSLATION = 5,
    GTE_CONTROL_LIGHT = 8,
    GTE_CONTROL_BACKGROUND_COLOR = 13,
    GTE_CONTROL_LIGHT_COLOR = 16,
    GTE_CONTROL_FAR_COLOR = 21,
    GTE_CONTROL_OFX = 24, /* the screen offset */
    GTE_CONTROL_OFY,
    GTE_CONTROL_H,        /* the distance to the screen */
    GTE_CONTROL_DQA,      /* depth cueing's scale and offset */
    GTE_CONTROL_DQB,
    GTE_CONTROL_ZSF3,     /* the scale of the average of three or four Zs */
    GTE_CONTROL_ZSF4,
    GTE_CONTROL_FLAG,
    GTE_CONTROL_COUNT
};

/* Builds the table its division uses. */
void Gte_Init(void);

/*
 * Its 32 data registers (mfc2, mtc2, lwc2, swc2) and 32 control registers
 * (cfc2, ctc2). The screen position registers keep a record beside their
 * values (see precision.h): Gte_PreciseData gives a data register's, NULL
 * for none, and Gte_WriteData takes one, which may be NULL.
 */
u32 Gte_ReadData(u32 index);
const PreciseVertex *Gte_PreciseData(u32 index);
void Gte_WriteData(u32 index, u32 value, const PreciseVertex *precise);
u32 Gte_ReadControl(u32 index);
void Gte_WriteControl(u32 index, u32 value);

/*
 * Native code's own ctc2s: the GTE turns by a matrix, as gte_SetRotMatrix
 * has it, moves by three words, as gte_SetTransVector does, or both, as
 * gte_SetRotMatrix and gte_SetTransMatrix do.
 */
void Gte_SetRotation(const MATRIX *matrix);
void Gte_SetTranslation(const s32 *words);
void Gte_SetMatrix(const MATRIX *matrix);

/*
 * As lwc2 and swc2: a data register from a word of RAM or the scratchpad,
 * or into one, with its record, as the interpreter keeps them. A vertex's
 * x and y loaded from one keep where they came from (see precision.h).
 * Native code can load from words of its own too, which have neither.
 */
void Gte_LoadData(u32 index, const u32 *word);
void Gte_StoreData(u32 index, u32 *word);

/*
 * Scales the screen positions RTPS and RTPT project across, about the
 * screen offset: 1 as on the PS1, or less to fit a wider view of the scene
 * into the same screen, for a picture shown that much wider (widescreen).
 */
void Gte_SetHorizontalScale(double scale);

/*
 * Whether polygons are drawn at their exact positions from now on (see
 * Gpu_SetPreciseGeometry). The game leaves out the triangles NCLIP finds
 * facing away; on the whole pixels the GTE rounds their corners to, one
 * seen nearly edge on, at the outline of a model, can face either way and
 * flicker in and out from frame to frame, a sliver up to a pixel across;
 * near the camera, where the GTE saturates corners, a face can seem to
 * face either way. So with precise geometry NCLIP finds which way a
 * triangle faces as it is drawn, where the GTE kept a record of all three
 * corners, exact or beyond its limits.
 */
void Gte_SetPreciseGeometry(s32 precise_geometry);

/*
 * Whether depth cueing moves colours toward the far colour from now on, as
 * on the PS1, or leaves them as they are. The game's only depth cueing is
 * its fog, DPCS, which the ground of the ruins and of one other room, and
 * the models drawn there, use to fade what is far off into darkness.
 * Elsewhere the game hazes with palettes instead (haze.h).
 */
void Gte_SetFog(s32 fog);

/*
 * The nearest the camera's plane a point is projected from, beyond the
 * GTE's limits, in the camera's units: one nearer still is taken to be this
 * near (Gte_DepthBeyond), as dividing by its depth would lose it.
 */
#define GTE_LEAST_DEPTH (1.0 / 16)

/*
 * The depth a position is projected at beyond the GTE's limits (see
 * PreciseVertex.beyond): its own, negative behind the camera, but a little
 * off the camera's plane if it is on it.
 */
double Gte_DepthBeyond(double depth);

/*
 * While set, called with the record of each position the GTE projects, in
 * the camera's units, before it is noted for finding in the next frame: for
 * code following the game's drawing to say what the position is.
 */
typedef void (*GteProjectionWatch)(PreciseVertex *vertex);
void Gte_WatchProjections(GteProjectionWatch watch);

/* Runs a GTE command: the low 25 bits of a cop2 instruction. */
void Gte_Execute(u32 command);

/*
 * Native code's own RTPS of a vertex in its own memory, by the matrix the
 * GTE has: the record it keeps of the screen position, which is in SXY2,
 * or NULL if it kept none.
 */
const PreciseVertex *Gte_ProjectVertex(const SVECTOR *vertex);

/* The commands native code gives, as the game's cop2 instructions have them. */
#define GTE_RT 0x0480012
#define GTE_RTPS 0x0180001
#define GTE_RTPT 0x0280030
#define GTE_NCLIP 0x1400006
#define GTE_AVSZ3 0x158002D
#define GTE_AVSZ4 0x168002E
#define GTE_DPCS 0x0780010

/*
 * Sony's matrix routines give these: GPF, IR1 to IR3 times IR0 in 4096ths;
 * and MVMVA, the rotation matrix times V0 or times IR1 to IR3, in 4096ths
 * or unshifted, without the translation.
 */
#define GTE_GPF 0x198003D
#define GTE_MVMVA_RT_V0 0x0486012
#define GTE_MVMVA_RT_IR 0x049E012
#define GTE_MVMVA_RT_IR_UNSHIFTED 0x041E012

#endif /* GTE_H */
