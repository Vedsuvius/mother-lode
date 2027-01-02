/*
 * The GTE, following psx-spx's description of it: its registers, its
 * commands, and the saturation and overflow flags each sets, down to the
 * hardware's quirks where the game could see them.
 */
#include "gte.h"

#include <math.h>

#include "exact_camera.h"
#include "interpolation.h"
#include "memory.h"
#include "port.h"
#include "precision.h"

/* The commands, in a command's low 6 bits. */
enum {
    COMMAND_RTPS = 0x01,
    COMMAND_NCLIP = 0x06,
    COMMAND_OP = 0x0C,
    COMMAND_DPCS = 0x10,
    COMMAND_INTPL = 0x11,
    COMMAND_MVMVA = 0x12,
    COMMAND_NCDS = 0x13,
    COMMAND_CDP = 0x14,
    COMMAND_NCDT = 0x16,
    COMMAND_NCCS = 0x1B,
    COMMAND_CC = 0x1C,
    COMMAND_NCS = 0x1E,
    COMMAND_NCT = 0x20,
    COMMAND_SQR = 0x28,
    COMMAND_DCPL = 0x29,
    COMMAND_DPCT = 0x2A,
    COMMAND_AVSZ3 = 0x2D,
    COMMAND_AVSZ4 = 0x2E,
    COMMAND_RTPT = 0x30,
    COMMAND_GPF = 0x3D,
    COMMAND_GPL = 0x3E,
    COMMAND_NCCT = 0x3F
};

/* A command's fields: sf shifts results down by 12 bits, lm keeps IR1-3 from going negative. */
#define COMMAND_OPCODE_MASK 0x3F
#define COMMAND_LM_SHIFT 10
#define COMMAND_SF_SHIFT 19
#define COMMAND_TRANSLATION_SHIFT 13
#define COMMAND_VECTOR_SHIFT 15
#define COMMAND_MATRIX_SHIFT 17
#define FRACTION_BITS 12

/* A rotation's nine numbers are five words of the control registers, two to a word. */
#define ROTATION_WORDS 5

/* MVMVA's choices: which matrix, which vector, which translation. */
#define MVMVA_ROTATION 0
#define MVMVA_LIGHT 1
#define MVMVA_LIGHT_COLOR 2
#define MVMVA_VECTOR_IR 3
#define MVMVA_TRANSLATION 0
#define MVMVA_BACKGROUND_COLOR 1
#define MVMVA_NO_TRANSLATION 3

/* FLAG: what each command overflowed or saturated. Bit 31 is set if any of the error bits are. */
#define FLAG_DIVIDE_OVERFLOW (1u << 17)
#define FLAG_MAC0_POSITIVE (1u << 16)
#define FLAG_MAC0_NEGATIVE (1u << 15)
#define FLAG_SX2 (1u << 14)
#define FLAG_SY2 (1u << 13)
#define FLAG_SZ_OTZ (1u << 18)
#define FLAG_IR0 (1u << 12)
#define FLAG_ERRORS 0x7F87E000
#define FLAG_ANY_ERROR (1u << 31)
#define FLAG_WRITABLE 0x7FFFF000
static const u32 gMacPositiveFlags[4] = {0, 1u << 30, 1u << 29, 1u << 28};
static const u32 gMacNegativeFlags[4] = {0, 1u << 27, 1u << 26, 1u << 25};
static const u32 gIrFlags[4] = {FLAG_IR0, 1u << 24, 1u << 23, 1u << 22};
static const u32 gColorFlags[3] = {1u << 21, 1u << 20, 1u << 19};

/* The ranges values are saturated to. */
#define IR_MIN -0x8000
#define IR_MAX 0x7FFF
#define IR0_MAX 0x1000
#define COLOR_MAX 0xFF
#define Z_MAX 0xFFFF
#define SCREEN_MIN -0x400
#define SCREEN_MAX 0x3FF
#define DIVIDE_MAX 0x1FFFF
/* The most MAC0 holds either way without overflowing, which NCLIP's area is kept to (Gte_DrawnArea). */
#define MAC0_MOST 0x7FFFFFFF
/* MAC1-3 hold 44 bits inside the GTE. */
#define MAC_BITS 44

static u32 gData[GTE_DATA_COUNT];
static u32 gControl[GTE_CONTROL_COUNT];
/* The records kept beside SXY0-2 (see precision.h), moving through the FIFO with them. */
static PreciseVertex gPreciseScreen[3];
/*
 * Where in the PS1's memory each of V0-V2 had its x and y loaded from, or 0
 * if they were set some other way: a record keeps it with the vertex, which
 * together tell which corner of which model a position is (see precision.h).
 */
static u32 gVertexAddresses[3];
/* What is told of each position projected (see Gte_WatchProjections). */
static GteProjectionWatch gProjectionWatch;
/* What screen positions are scaled by across, about the screen offset (see Gte_SetHorizontalScale). */
static double gHorizontalScale = 1.0;
/* Whether polygons are drawn at their exact positions (see Gte_SetPreciseGeometry). */
static s32 gPreciseGeometry;
/* Whether depth cueing moves colours toward the far colour (see Gte_SetFog). */
static s32 gFog = TRUE;

/* The table the GTE's division starts from, as psx-spx gives the formula for it. */
#define UNR_TABLE_SIZE 0x101
static u8 gUnrTable[UNR_TABLE_SIZE];

static s32 Gte_Low(u32 word) {
    return (s16)word;
}

static s32 Gte_High(u32 word) {
    return (s16)(word >> 16);
}

static void Gte_SetFlag(u32 flag) {
    gControl[GTE_CONTROL_FLAG] |= flag;
}

static s32 Gte_Saturate(s64 value, s32 minimum, s32 maximum, u32 flag) {
    if (value < minimum) {
        Gte_SetFlag(flag);
        return minimum;
    }
    if (value > maximum) {
        Gte_SetFlag(flag);
        return maximum;
    }
    return value;
}

static s32 Gte_Ir(u32 i) {
    return (s16)gData[GTE_DATA_IR0 + i];
}

static s32 Gte_Mac(u32 i) {
    return (s32)gData[GTE_DATA_MAC0 + i];
}

/* Checks a sum for MAC1-3 against the 44 bits the GTE keeps, and wraps it to them as the GTE does. */
static s64 Gte_Sum44(u32 i, s64 value) {
    if (value >= (s64)1 << (MAC_BITS - 1)) {
        Gte_SetFlag(gMacPositiveFlags[i]);
    } else if (value < -((s64)1 << (MAC_BITS - 1))) {
        Gte_SetFlag(gMacNegativeFlags[i]);
    }
    return (s64)((u64)value << (64 - MAC_BITS)) >> (64 - MAC_BITS);
}

static void Gte_SetMac(u32 i, s64 value, s32 shift) {
    gData[GTE_DATA_MAC0 + i] = (u32)(value >> shift);
}

static void Gte_SetMac0(s64 value) {
    if (value > 0x7FFFFFFF) {
        Gte_SetFlag(FLAG_MAC0_POSITIVE);
    } else if (value < -(s64)0x80000000) {
        Gte_SetFlag(FLAG_MAC0_NEGATIVE);
    }
    gData[GTE_DATA_MAC0] = (u32)value;
}

static void Gte_SetIr(u32 i, s64 value, s32 lm) {
    gData[GTE_DATA_IR0 + i] = Gte_Saturate(value, lm ? 0 : IR_MIN, IR_MAX, gIrFlags[i]);
}

static void Gte_MacToIr(s32 lm) {
    u32 i;

    for (i = 1; i <= 3; i++) {
        Gte_SetIr(i, Gte_Mac(i), lm);
    }
}

static s32 Gte_MatrixEntry(u32 first, u32 row, u32 column) {
    u32 position = row * 3 + column;
    u32 word = gControl[first + position / 2];

    return position % 2 ? Gte_High(word) : Gte_Low(word);
}

/* V0, V1 or V2: x and y in one register, z in the next. */
static void Gte_Vertex(u32 index, s32 vector[3]) {
    vector[0] = Gte_Low(gData[GTE_DATA_VXY0 + index * 2]);
    vector[1] = Gte_High(gData[GTE_DATA_VXY0 + index * 2]);
    vector[2] = Gte_Low(gData[GTE_DATA_VZ0 + index * 2]);
}

static void Gte_IrVector(s32 vector[3]) {
    vector[0] = Gte_Ir(1);
    vector[1] = Gte_Ir(2);
    vector[2] = Gte_Ir(3);
}

static void Gte_ControlVector(u32 first, s32 vector[3]) {
    vector[0] = gControl[first];
    vector[1] = gControl[first + 1];
    vector[2] = gControl[first + 2];
}

/*
 * MAC1-3 = (translation SHL 12 + matrix * vector) SAR shift, each partial
 * sum checked for overflow; returns the sums before the shift.
 */
static void Gte_MultiplyMatrix(u32 matrix, const s32 vector[3], const s32 translation[3], s32 shift, s64 sums[3]) {
    u32 row;
    u32 column;

    for (row = 0; row < 3; row++) {
        s64 sum = (s64)translation[row] << FRACTION_BITS;

        for (column = 0; column < 3; column++) {
            sum = Gte_Sum44(row + 1, sum + (s64)Gte_MatrixEntry(matrix, row, column) * vector[column]);
        }
        Gte_SetMac(row + 1, sum, shift);
        sums[row] = sum;
    }
}

static void Gte_MultiplyMatrixToIr(u32 matrix, const s32 vector[3], const s32 translation[3], s32 shift, s32 lm) {
    s64 sums[3];

    Gte_MultiplyMatrix(matrix, vector, translation, shift, sums);
    Gte_MacToIr(lm);
}

/*
 * The GTE's division, H / SZ3 with 16 bits of fraction, done its own way:
 * a guess from a table refined twice. Results past 0x1FFFF overflow.
 */
static u32 Gte_Divide(u32 numerator, u32 denominator) {
    s32 shift;
    s64 n;
    s64 d;
    s64 u;
    s64 quotient;

    if (numerator >= denominator * 2) {
        Gte_SetFlag(FLAG_DIVIDE_OVERFLOW);
        return DIVIDE_MAX;
    }
    shift = __builtin_clz(denominator) - 16;
    n = (s64)numerator << shift;
    d = (s64)denominator << shift;
    u = gUnrTable[(d - 0x7FC0) >> 7] + 0x101;
    d = (0x2000080 - d * u) >> 8;
    d = (0x0000080 + d * u) >> 8;
    quotient = (n * d + 0x8000) >> 16;
    return quotient > DIVIDE_MAX ? DIVIDE_MAX : quotient;
}

static void Gte_PushScreenZ(s64 z) {
    gData[GTE_DATA_SZ0] = gData[GTE_DATA_SZ1];
    gData[GTE_DATA_SZ1] = gData[GTE_DATA_SZ2];
    gData[GTE_DATA_SZ2] = gData[GTE_DATA_SZ3];
    gData[GTE_DATA_SZ3] = Gte_Saturate(z, 0, Z_MAX, FLAG_SZ_OTZ);
}

/* Pushes a screen position onto the FIFO, with the record kept beside it, if any. */
static void Gte_PushScreenXY(u32 word, const PreciseVertex *precise) {
    gData[GTE_DATA_SXY0] = gData[GTE_DATA_SXY1];
    gData[GTE_DATA_SXY1] = gData[GTE_DATA_SXY2];
    gData[GTE_DATA_SXY2] = word;
    gPreciseScreen[0] = gPreciseScreen[1];
    gPreciseScreen[1] = gPreciseScreen[2];
    Precision_Copy(&gPreciseScreen[2], Precision_For(precise, word));
}

static u32 Gte_ScreenWord(s32 x, s32 y) {
    return (u16)x | (u32)(u16)y << 16;
}

/* Where a point of the camera's space is on the screen, as the GTE projects it at `depth`, but unrounded. */
static void Gte_Project(const double view[3], double depth, ScreenPoint *point) {
    u32 h = (u16)gControl[GTE_CONTROL_H];

    point->x = view[0] * (h / depth) * gHorizontalScale + (s32)gControl[GTE_CONTROL_OFX] / 65536.0;
    point->y = view[1] * (h / depth) + (s32)gControl[GTE_CONTROL_OFY] / 65536.0;
    point->depth = depth;
}

/*
 * Where a point of the camera's space is on the screen, as the GTE projects
 * it but unrounded; FALSE if the GTE's division would overflow there, or
 * the point is past the screen's edges, where the GTE saturates.
 */
static s32 Gte_ProjectExactly(const double view[3], ScreenPoint *point) {
    u32 h = (u16)gControl[GTE_CONTROL_H];

    if (h >= view[2] * 2) {
        return FALSE;
    }
    Gte_Project(view, view[2], point);
    return point->x > SCREEN_MIN && point->x < SCREEN_MAX && point->y > SCREEN_MIN && point->y < SCREEN_MAX;
}

double Gte_DepthBeyond(double depth) {
    if (fabs(depth) < GTE_LEAST_DEPTH) {
        return depth < 0 ? -GTE_LEAST_DEPTH : GTE_LEAST_DEPTH;
    }
    return depth;
}

/*
 * Where a point the GTE can't project exactly would be on a screen that
 * went on forever: however far off the screen, nearer the camera than the
 * GTE divides, or behind the camera, at a negative depth.
 */
static void Gte_ProjectBeyond(const double view[3], ScreenPoint *point) {
    Gte_Project(view, Gte_DepthBeyond(view[2]), point);
}

/*
 * Where the exact camera puts a position the game's camera sees at
 * `view`, as `vertex` was projected, exactly or beyond the GTE's limits;
 * FALSE if there is no exact camera, or it puts an exact position where
 * the GTE couldn't project it.
 */
static s32 Gte_SeeFromExactCamera(const PreciseVertex *vertex, const double view[3], double exact_view[3],
                                  ScreenPoint *point) {
    if (!ExactCamera_See(view, exact_view)) {
        return FALSE;
    }
    if (vertex->exact) {
        return Gte_ProjectExactly(exact_view, point);
    }
    Gte_ProjectBeyond(exact_view, point);
    return TRUE;
}

/*
 * Keeps where a record's position is: in the game camera's view, and in
 * the world, through the exact camera if it saw it, or else the game's
 * camera; and what a step in a view moves it on the screen, as
 * Gte_ProjectExactly projects it.
 */
static void Gte_PlaceInWorld(PreciseVertex *vertex, const double view[3], const double exact_view[3]) {
    double world[3];
    u32 i;

    if (vertex->has_exact_camera_point) {
        ExactCamera_WorldFromExact(exact_view, world);
        vertex->in_world = TRUE;
    } else {
        vertex->in_world = ExactCamera_WorldFromGame(view, world);
    }
    for (i = 0; i < 3; i++) {
        vertex->view[i] = view[i];
        vertex->world[i] = world[i];
    }
    vertex->screen_scale[0] = (u16)gControl[GTE_CONTROL_H] * gHorizontalScale;
    vertex->screen_scale[1] = (u16)gControl[GTE_CONTROL_H];
}

/* The GTE's rotation and translation, as the game keeps a matrix. */
static void Gte_Matrix(MATRIX *matrix) {
    u32 row;
    u32 column;

    for (row = 0; row < 3; row++) {
        for (column = 0; column < 3; column++) {
            matrix->m[row][column] = Gte_MatrixEntry(GTE_CONTROL_ROTATION, row, column);
        }
        matrix->t[row] = gControl[GTE_CONTROL_TRANSLATION + row];
    }
}

/*
 * The exact screen position of `vector`, V0-V2's `index`, just rotated and
 * translated to `sums`, which the GTE projected to `word`, from the game's
 * camera and from the exact camera. The GTE projects IR1 and IR2 at depth
 * SZ3, whole units of the camera's space, dropping the sums' 12 bits of
 * fraction; the fraction is kept here. Without it, a position can be a unit
 * out, up to a third of a pixel on the screen, which shows at high
 * resolutions. When the GTE's matrix is a part of a jointed model combined
 * with the camera, which the game rounded too, the part is seen from its
 * bone (ExactCamera_SeePart). There is no exact position when the GTE
 * saturated IR1, IR2 or SZ3, the division overflowed or the position was
 * saturated to the screen's edges: the rounded one is far from it then.
 * Such a position, in the camera's units, is kept beyond the GTE's limits
 * (Gte_ProjectBeyond). The record is kept all the same, as the position was
 * still projected, with the vertex it was projected from and where that is
 * in the world.
 */
static PreciseVertex Gte_ExactProjection(u32 index, const s32 vector[3], const s64 sums[3], s32 shift, u32 word) {
    PreciseVertex vertex = {0};
    u32 h = (u16)gControl[GTE_CONTROL_H];
    /*
     * The view is in the camera's units, as the exact camera and the parts
     * are, only when the sums' fraction is shifted out.
     */
    s32 in_camera_units = shift == FRACTION_BITS;
    MATRIX matrix;
    double view[3];
    double exact_view[3];
    u32 i;

    view[0] = sums[0] / (double)(1 << shift);
    view[1] = sums[1] / (double)(1 << shift);
    view[2] = sums[2] / (double)(1 << FRACTION_BITS);
    if (in_camera_units) {
        Gte_Matrix(&matrix);
        ExactCamera_SeePart(&matrix, vector, view);
    }
    vertex.valid = TRUE;
    vertex.word = word;
    for (i = 0; i < 3; i++) {
        vertex.source[i] = vector[i];
    }
    vertex.source_address = gVertexAddresses[index];
    vertex.exact = Gte_Ir(1) == Gte_Mac(1) && Gte_Ir(2) == Gte_Mac(2)
                && (s64)gData[GTE_DATA_SZ3] == sums[2] >> FRACTION_BITS && h < gData[GTE_DATA_SZ3] * 2
                && Gte_ProjectExactly(view, &vertex.point);
    vertex.beyond = !vertex.exact && in_camera_units;
    if (vertex.beyond) {
        Gte_ProjectBeyond(view, &vertex.point);
    }
    vertex.has_exact_camera_point = (vertex.exact || vertex.beyond) && in_camera_units
                                 && Gte_SeeFromExactCamera(&vertex, view, exact_view, &vertex.exact_camera_point);
    if (in_camera_units) {
        Gte_PlaceInWorld(&vertex, view, exact_view);
        if (gProjectionWatch != NULL) {
            gProjectionWatch(&vertex);
        }
        Interpolation_NoteProjected(&vertex);
    }
    return vertex;
}

/*
 * RTPS for one vertex: rotates and translates it, then projects it onto
 * the screen, and with `depth_cue` sets IR0 for how far it is. The screen
 * position and IR0 are saturated from all of the sums they come from, not
 * the 32 bits MAC0 keeps of them: a position far off the screen, as one
 * behind the camera can be, saturates to its own side of the screen rather
 * than wrapping round to the other.
 */
static void Gte_Transform(u32 vertex, s32 shift, s32 lm, s32 depth_cue) {
    s32 vector[3];
    s32 translation[3];
    s64 sums[3];
    s64 depth;
    u32 quotient;
    s64 screen_x;
    s64 screen_y;
    s64 depth_cue_sum;
    s32 x;
    s32 y;
    PreciseVertex exact;

    Gte_Vertex(vertex, vector);
    Gte_ControlVector(GTE_CONTROL_TRANSLATION, translation);
    Gte_MultiplyMatrix(GTE_CONTROL_ROTATION, vector, translation, shift, sums);
    Gte_SetIr(1, Gte_Mac(1), lm);
    Gte_SetIr(2, Gte_Mac(2), lm);
    /* IR3 is saturated as usual, but its flag is set by the depth before any shift, over 4096. */
    depth = sums[2] >> FRACTION_BITS;
    gData[GTE_DATA_IR3] = Gte_Saturate(Gte_Mac(3), lm ? 0 : IR_MIN, IR_MAX, 0);
    if (depth < IR_MIN || depth > IR_MAX) {
        Gte_SetFlag(gIrFlags[3]);
    }
    Gte_PushScreenZ(depth);

    quotient = Gte_Divide((u16)gControl[GTE_CONTROL_H], gData[GTE_DATA_SZ3]);
    screen_x = (s64)((s64)quotient * Gte_Ir(1) * gHorizontalScale) + (s32)gControl[GTE_CONTROL_OFX];
    Gte_SetMac0(screen_x);
    x = Gte_Saturate(screen_x >> 16, SCREEN_MIN, SCREEN_MAX, FLAG_SX2);
    screen_y = (s64)quotient * Gte_Ir(2) + (s32)gControl[GTE_CONTROL_OFY];
    Gte_SetMac0(screen_y);
    y = Gte_Saturate(screen_y >> 16, SCREEN_MIN, SCREEN_MAX, FLAG_SY2);
    exact = Gte_ExactProjection(vertex, vector, sums, shift, Gte_ScreenWord(x, y));
    Gte_PushScreenXY(Gte_ScreenWord(x, y), &exact);

    if (depth_cue) {
        depth_cue_sum = (s64)quotient * Gte_Low(gControl[GTE_CONTROL_DQA]) + (s32)gControl[GTE_CONTROL_DQB];
        Gte_SetMac0(depth_cue_sum);
        gData[GTE_DATA_IR0] = Gte_Saturate(depth_cue_sum >> FRACTION_BITS, 0, IR0_MAX, FLAG_IR0);
    }
}

static s32 Gte_ScreenX(u32 index) {
    return Gte_Low(gData[GTE_DATA_SXY0 + index]);
}

static s32 Gte_ScreenY(u32 index) {
    return Gte_High(gData[GTE_DATA_SXY0 + index]);
}

/*
 * Where precise geometry draws the screen position in SXY0-2 `index`: from
 * the exact camera if there is one for it, as the world is drawn, else from
 * the game's camera; NULL if the GTE kept no position of it, exact or
 * beyond its limits.
 */
static const ScreenPoint *Gte_DrawnPoint(u32 index) {
    const PreciseVertex *precise = Precision_For(&gPreciseScreen[index], gData[GTE_DATA_SXY0 + index]);

    if (precise == NULL || !(precise->exact || precise->beyond)) {
        return NULL;
    }
    return precise->has_exact_camera_point ? &precise->exact_camera_point : &precise->point;
}

/*
 * Twice the signed area of the triangle precise geometry draws at SXY0-2,
 * as NCLIP gives it: which way it faces. A corner behind the camera is
 * projected through it, to the other side of the screen, which turns the
 * triangle over there, so the sign is turned back for each such corner.
 * Rounded away from zero, so that it keeps its sign, and kept to what MAC0
 * holds: a corner beyond the GTE's limits can be far off the screen. FALSE
 * if a corner has no position kept.
 *
 * It is worked out from the other corners' distances to the first, so that
 * a triangle with two corners in the same place has no area at all, as on
 * the PS1. The ground's three-cornered pieces are quads with a corner
 * twice, and the game draws one if its second half, which has no area,
 * faces away: one whose area was off zero by rounding showed from behind.
 */
static s32 Gte_DrawnArea(s64 *area) {
    const ScreenPoint *corners[3];
    s32 behind_camera = 0;
    double exact_area;
    u32 i;

    for (i = 0; i < 3; i++) {
        corners[i] = Gte_DrawnPoint(i);
        if (corners[i] == NULL) {
            return FALSE;
        }
        if (corners[i]->depth < 0) {
            behind_camera++;
        }
    }
    exact_area = ((double)corners[1]->x - corners[0]->x) * ((double)corners[2]->y - corners[0]->y)
               - ((double)corners[2]->x - corners[0]->x) * ((double)corners[1]->y - corners[0]->y);
    if (behind_camera % 2 == 1) {
        exact_area = -exact_area;
    }
    exact_area = exact_area > 0 ? ceil(exact_area) : floor(exact_area);
    *area = (s64)MAX(MIN(exact_area, MAC0_MOST), -MAC0_MOST);
    return TRUE;
}

/*
 * Twice the signed area of the screen triangle: which way it faces. With
 * precise geometry, it is the area of the triangle as drawn; see
 * Gte_SetPreciseGeometry.
 */
static void Gte_NormalClip(void) {
    s64 area;

    if (!gPreciseGeometry || !Gte_DrawnArea(&area)) {
        area = (s64)Gte_ScreenX(0) * Gte_ScreenY(1) + (s64)Gte_ScreenX(1) * Gte_ScreenY(2)
             + (s64)Gte_ScreenX(2) * Gte_ScreenY(0) - (s64)Gte_ScreenX(0) * Gte_ScreenY(2)
             - (s64)Gte_ScreenX(1) * Gte_ScreenY(0) - (s64)Gte_ScreenX(2) * Gte_ScreenY(1);
    }
    Gte_SetMac0(area);
}

/* The average of the last three or four screen Zs, scaled by ZSF3 or ZSF4, for an ordering table index. */
static void Gte_AverageZ(u32 control, u32 first) {
    s64 sum = 0;
    u32 i;

    for (i = first; i <= 3; i++) {
        sum += (u16)gData[GTE_DATA_SZ0 + i];
    }
    Gte_SetMac0(sum * Gte_Low(gControl[control]));
    gData[GTE_DATA_OTZ] = Gte_Saturate(Gte_Mac(0) >> FRACTION_BITS, 0, Z_MAX, FLAG_SZ_OTZ);
}

/* The cross product of the rotation matrix's diagonal and IR. */
static void Gte_OuterProduct(s32 shift, s32 lm) {
    s32 d1 = Gte_MatrixEntry(GTE_CONTROL_ROTATION, 0, 0);
    s32 d2 = Gte_MatrixEntry(GTE_CONTROL_ROTATION, 1, 1);
    s32 d3 = Gte_MatrixEntry(GTE_CONTROL_ROTATION, 2, 2);

    Gte_SetMac(1, Gte_Sum44(1, (s64)Gte_Ir(3) * d2 - (s64)Gte_Ir(2) * d3), shift);
    Gte_SetMac(2, Gte_Sum44(2, (s64)Gte_Ir(1) * d3 - (s64)Gte_Ir(3) * d1), shift);
    Gte_SetMac(3, Gte_Sum44(3, (s64)Gte_Ir(2) * d1 - (s64)Gte_Ir(1) * d2), shift);
    Gte_MacToIr(lm);
}

static void Gte_Square(s32 shift, s32 lm) {
    u32 i;

    for (i = 1; i <= 3; i++) {
        Gte_SetMac(i, Gte_Sum44(i, (s64)Gte_Ir(i) * Gte_Ir(i)), shift);
    }
    Gte_MacToIr(lm);
}

/* Pushes MAC1-3 over 16, saturated to bytes, onto the colour FIFO, with RGBC's code byte. */
static void Gte_PushColor(void) {
    u32 color = gData[GTE_DATA_RGBC] & 0xFF000000;
    u32 i;

    for (i = 0; i < 3; i++) {
        color |= (u32)Gte_Saturate(Gte_Mac(i + 1) >> 4, 0, COLOR_MAX, gColorFlags[i]) << (i * 8);
    }
    gData[GTE_DATA_RGB0] = gData[GTE_DATA_RGB1];
    gData[GTE_DATA_RGB1] = gData[GTE_DATA_RGB2];
    gData[GTE_DATA_RGB2] = color;
}

static void Gte_FinishColor(s32 lm) {
    Gte_MacToIr(lm);
    Gte_PushColor();
}

/* One channel of a colour register. */
static s32 Gte_ColorChannel(u32 color, u32 channel) {
    return (color >> (channel * 8)) & 0xFF;
}

/* MAC1-3 = a colour's channels times IR1-3, SHL 4. */
static void Gte_MultiplyColorByIr(u32 color) {
    u32 i;

    for (i = 1; i <= 3; i++) {
        Gte_SetMac(i, Gte_Sum44(i, ((s64)Gte_ColorChannel(color, i - 1) * Gte_Ir(i)) << 4), 0);
    }
}

static void Gte_ShiftMac(s32 shift) {
    u32 i;

    for (i = 1; i <= 3; i++) {
        Gte_SetMac(i, Gte_Mac(i), shift);
    }
}

/*
 * Depth cueing: moves MAC1-3 toward the far colour by IR0 (of 4096), then
 * shifts them. Without fog, by none, as if IR0 were 0.
 */
static void Gte_InterpolateToFarColor(s32 shift) {
    s32 far[3];
    s32 macs[3];
    s32 amount = gFog ? Gte_Ir(0) : 0;
    u32 i;

    Gte_ControlVector(GTE_CONTROL_FAR_COLOR, far);
    for (i = 1; i <= 3; i++) {
        macs[i - 1] = Gte_Mac(i);
        Gte_SetIr(i, Gte_Sum44(i, ((s64)far[i - 1] << FRACTION_BITS) - macs[i - 1]) >> shift, FALSE);
    }
    for (i = 1; i <= 3; i++) {
        Gte_SetMac(i, Gte_Sum44(i, (s64)Gte_Ir(i) * amount + macs[i - 1]), shift);
    }
}

/* The light a surface with normal V0, V1 or V2 gets: the light matrix, then the light colours over the background colour. */
static void Gte_Light(u32 vertex, s32 shift, s32 lm) {
    static const s32 no_translation[3] = {0, 0, 0};
    s32 vector[3];
    s32 background[3];

    Gte_Vertex(vertex, vector);
    Gte_MultiplyMatrixToIr(GTE_CONTROL_LIGHT, vector, no_translation, shift, lm);
    Gte_IrVector(vector);
    Gte_ControlVector(GTE_CONTROL_BACKGROUND_COLOR, background);
    Gte_MultiplyMatrixToIr(GTE_CONTROL_LIGHT_COLOR, vector, background, shift, lm);
}

/* The light colours over the background colour, for the light in IR. */
static void Gte_ColorLight(s32 shift, s32 lm) {
    s32 vector[3];
    s32 background[3];

    Gte_IrVector(vector);
    Gte_ControlVector(GTE_CONTROL_BACKGROUND_COLOR, background);
    Gte_MultiplyMatrixToIr(GTE_CONTROL_LIGHT_COLOR, vector, background, shift, lm);
}

static void Gte_NormalColor(u32 vertex, s32 shift, s32 lm) {
    Gte_Light(vertex, shift, lm);
    Gte_PushColor();
}

static void Gte_NormalColorColor(u32 vertex, s32 shift, s32 lm) {
    Gte_Light(vertex, shift, lm);
    Gte_MultiplyColorByIr(gData[GTE_DATA_RGBC]);
    Gte_ShiftMac(shift);
    Gte_FinishColor(lm);
}

static void Gte_NormalColorDepth(u32 vertex, s32 shift, s32 lm) {
    Gte_Light(vertex, shift, lm);
    Gte_MultiplyColorByIr(gData[GTE_DATA_RGBC]);
    Gte_InterpolateToFarColor(shift);
    Gte_FinishColor(lm);
}

/* DPCS and DPCT: a colour SHL 16, depth cued. */
static void Gte_DepthCueColor(u32 color, s32 shift, s32 lm) {
    u32 i;

    for (i = 1; i <= 3; i++) {
        Gte_SetMac(i, (s64)Gte_ColorChannel(color, i - 1) << 16, 0);
    }
    Gte_InterpolateToFarColor(shift);
    Gte_FinishColor(lm);
}

static void Gte_Interpolate(s32 shift, s32 lm) {
    u32 i;

    for (i = 1; i <= 3; i++) {
        Gte_SetMac(i, (s64)Gte_Ir(i) << FRACTION_BITS, 0);
    }
    Gte_InterpolateToFarColor(shift);
    Gte_FinishColor(lm);
}

/* GPF and GPL: IR1-3 times IR0, added to MAC1-3 first for GPL. */
static void Gte_GeneralPurpose(s32 shift, s32 lm, s32 add_to_mac) {
    u32 i;

    for (i = 1; i <= 3; i++) {
        s64 base = add_to_mac ? (s64)Gte_Mac(i) << shift : 0;

        Gte_SetMac(i, Gte_Sum44(i, base + (s64)Gte_Ir(i) * Gte_Ir(0)), shift);
    }
    Gte_FinishColor(lm);
}

static void Gte_MultiplyVectorByMatrix(u32 command, s32 shift, s32 lm) {
    static const u32 matrices[] = {
        [MVMVA_ROTATION] = GTE_CONTROL_ROTATION,
        [MVMVA_LIGHT] = GTE_CONTROL_LIGHT,
        [MVMVA_LIGHT_COLOR] = GTE_CONTROL_LIGHT_COLOR,
    };
    static const u32 translations[] = {
        [MVMVA_TRANSLATION] = GTE_CONTROL_TRANSLATION,
        [MVMVA_BACKGROUND_COLOR] = GTE_CONTROL_BACKGROUND_COLOR,
    };
    u32 matrix = (command >> COMMAND_MATRIX_SHIFT) & 3;
    u32 vector_choice = (command >> COMMAND_VECTOR_SHIFT) & 3;
    u32 translation_choice = (command >> COMMAND_TRANSLATION_SHIFT) & 3;
    s32 vector[3];
    s32 translation[3] = {0, 0, 0};

    if (matrix > MVMVA_LIGHT_COLOR || (translation_choice > MVMVA_BACKGROUND_COLOR && translation_choice != MVMVA_NO_TRANSLATION)) {
        Port_Fatal("GTE MVMVA 0x%07X: the hardware's buggy matrix or far colour choice isn't in the port", command);
    }
    if (vector_choice == MVMVA_VECTOR_IR) {
        Gte_IrVector(vector);
    } else {
        Gte_Vertex(vector_choice, vector);
    }
    if (translation_choice != MVMVA_NO_TRANSLATION) {
        Gte_ControlVector(translations[translation_choice], translation);
    }
    Gte_MultiplyMatrixToIr(matrices[matrix], vector, translation, shift, lm);
}

static void Gte_RunCommand(u32 command) {
    s32 shift = (command >> COMMAND_SF_SHIFT) & 1 ? FRACTION_BITS : 0;
    s32 lm = (command >> COMMAND_LM_SHIFT) & 1;
    u32 vertex;

    switch (command & COMMAND_OPCODE_MASK) {
    case COMMAND_RTPS:
        Gte_Transform(0, shift, lm, TRUE);
        break;
    case COMMAND_RTPT:
        for (vertex = 0; vertex < 3; vertex++) {
            Gte_Transform(vertex, shift, lm, vertex == 2);
        }
        break;
    case COMMAND_NCLIP:
        Gte_NormalClip();
        break;
    case COMMAND_OP:
        Gte_OuterProduct(shift, lm);
        break;
    case COMMAND_DPCS:
        Gte_DepthCueColor(gData[GTE_DATA_RGBC], shift, lm);
        break;
    case COMMAND_DPCT:
        for (vertex = 0; vertex < 3; vertex++) {
            Gte_DepthCueColor(gData[GTE_DATA_RGB0], shift, lm);
        }
        break;
    case COMMAND_INTPL:
        Gte_Interpolate(shift, lm);
        break;
    case COMMAND_MVMVA:
        Gte_MultiplyVectorByMatrix(command, shift, lm);
        break;
    case COMMAND_NCDS:
        Gte_NormalColorDepth(0, shift, lm);
        break;
    case COMMAND_NCDT:
        for (vertex = 0; vertex < 3; vertex++) {
            Gte_NormalColorDepth(vertex, shift, lm);
        }
        break;
    case COMMAND_CDP:
        Gte_ColorLight(shift, lm);
        Gte_MultiplyColorByIr(gData[GTE_DATA_RGBC]);
        Gte_InterpolateToFarColor(shift);
        Gte_FinishColor(lm);
        break;
    case COMMAND_CC:
        Gte_ColorLight(shift, lm);
        Gte_MultiplyColorByIr(gData[GTE_DATA_RGBC]);
        Gte_ShiftMac(shift);
        Gte_FinishColor(lm);
        break;
    case COMMAND_NCCS:
        Gte_NormalColorColor(0, shift, lm);
        break;
    case COMMAND_NCCT:
        for (vertex = 0; vertex < 3; vertex++) {
            Gte_NormalColorColor(vertex, shift, lm);
        }
        break;
    case COMMAND_NCS:
        Gte_NormalColor(0, shift, lm);
        break;
    case COMMAND_NCT:
        for (vertex = 0; vertex < 3; vertex++) {
            Gte_NormalColor(vertex, shift, lm);
        }
        break;
    case COMMAND_SQR:
        Gte_Square(shift, lm);
        break;
    case COMMAND_DCPL:
        Gte_MultiplyColorByIr(gData[GTE_DATA_RGBC]);
        Gte_InterpolateToFarColor(shift);
        Gte_FinishColor(lm);
        break;
    case COMMAND_AVSZ3:
        Gte_AverageZ(GTE_CONTROL_ZSF3, 1);
        break;
    case COMMAND_AVSZ4:
        Gte_AverageZ(GTE_CONTROL_ZSF4, 0);
        break;
    case COMMAND_GPF:
        Gte_GeneralPurpose(shift, lm, FALSE);
        break;
    case COMMAND_GPL:
        Gte_GeneralPurpose(shift, lm, TRUE);
        break;
    default:
        Port_Fatal("unknown GTE command 0x%07X", command);
    }
}

void Gte_Init(void) {
    s32 i;

    for (i = 0; i < UNR_TABLE_SIZE; i++) {
        s32 value = (0x40000 / (i + 0x100) + 1) / 2 - 0x101;

        gUnrTable[i] = value > 0 ? value : 0;
    }
}

void Gte_SetHorizontalScale(double scale) {
    gHorizontalScale = scale;
}

void Gte_SetPreciseGeometry(s32 precise_geometry) {
    gPreciseGeometry = precise_geometry;
}

void Gte_SetFog(s32 fog) {
    gFog = fog;
}

void Gte_WatchProjections(GteProjectionWatch watch) {
    gProjectionWatch = watch;
}

void Gte_Execute(u32 command) {
    gControl[GTE_CONTROL_FLAG] = 0;
    Gte_RunCommand(command);
    if (gControl[GTE_CONTROL_FLAG] & FLAG_ERRORS) {
        gControl[GTE_CONTROL_FLAG] |= FLAG_ANY_ERROR;
    }
}

const PreciseVertex *Gte_ProjectVertex(const SVECTOR *vertex) {
    const u32 *words = (const u32 *)vertex;

    Gte_LoadData(GTE_DATA_VXY0, &words[0]);
    Gte_LoadData(GTE_DATA_VZ0, &words[1]);
    Gte_Execute(GTE_RTPS);
    return Gte_PreciseData(GTE_DATA_SXY2);
}

/* How many of a word's leading bits are the same as its top one. */
static u32 Gte_LeadingCount(u32 value) {
    if (value & 0x80000000) {
        value = ~value;
    }
    return value == 0 ? 32 : __builtin_clz(value);
}

/* IR1-3 as a 15-bit colour, each over 128 and saturated to 5 bits. */
static u32 Gte_IrColor(void) {
    u32 color = 0;
    u32 i;

    for (i = 1; i <= 3; i++) {
        /* Saturating here sets no flag. */
        color |= Gte_Saturate(Gte_Ir(i) >> 7, 0, 0x1F, 0) << ((i - 1) * 5);
    }
    return color;
}

u32 Gte_ReadData(u32 index) {
    switch (index) {
    case GTE_DATA_VZ0:
    case GTE_DATA_VZ1:
    case GTE_DATA_VZ2:
    case GTE_DATA_IR0:
    case GTE_DATA_IR1:
    case GTE_DATA_IR2:
    case GTE_DATA_IR3:
        return (s16)gData[index];
    case GTE_DATA_OTZ:
    case GTE_DATA_SZ0:
    case GTE_DATA_SZ1:
    case GTE_DATA_SZ2:
    case GTE_DATA_SZ3:
        return (u16)gData[index];
    case GTE_DATA_SXYP:
        return gData[GTE_DATA_SXY2];
    case GTE_DATA_IRGB:
    case GTE_DATA_ORGB:
        return Gte_IrColor();
    case GTE_DATA_LZCR:
        return Gte_LeadingCount(gData[GTE_DATA_LZCS]);
    }
    return gData[index];
}

const PreciseVertex *Gte_PreciseData(u32 index) {
    switch (index) {
    case GTE_DATA_SXY0:
    case GTE_DATA_SXY1:
    case GTE_DATA_SXY2:
        return Precision_For(&gPreciseScreen[index - GTE_DATA_SXY0], gData[index]);
    case GTE_DATA_SXYP:
        return Precision_For(&gPreciseScreen[2], gData[GTE_DATA_SXY2]);
    }
    return NULL;
}

/* Where the vertex whose x and y register `index` is was loaded from, as kept; NULL for any other register. */
static u32 *Gte_VertexAddress(u32 index) {
    switch (index) {
    case GTE_DATA_VXY0:
    case GTE_DATA_VXY1:
    case GTE_DATA_VXY2:
        return &gVertexAddresses[(index - GTE_DATA_VXY0) / 2];
    }
    return NULL;
}

void Gte_WriteData(u32 index, u32 value, const PreciseVertex *precise) {
    u32 *vertex_address;
    u32 i;

    switch (index) {
    case GTE_DATA_SXY0:
    case GTE_DATA_SXY1:
    case GTE_DATA_SXY2:
        gData[index] = value;
        Precision_Copy(&gPreciseScreen[index - GTE_DATA_SXY0], Precision_For(precise, value));
        return;
    case GTE_DATA_SXYP:
        Gte_PushScreenXY(value, precise);
        return;
    case GTE_DATA_IRGB:
        /* A 15-bit colour, each channel becoming IR1-3 times 128. */
        for (i = 1; i <= 3; i++) {
            gData[GTE_DATA_IR0 + i] = ((value >> ((i - 1) * 5)) & 0x1F) << 7;
        }
        return;
    case GTE_DATA_ORGB:
    case GTE_DATA_LZCR:
        return;
    }
    vertex_address = Gte_VertexAddress(index);
    if (vertex_address != NULL) {
        *vertex_address = 0;
    }
    gData[index] = value;
}

void Gte_LoadData(u32 index, const u32 *word) {
    u32 *vertex_address = Gte_VertexAddress(index);

    Gte_WriteData(index, *word, Precision_InMemory(word));
    if (vertex_address != NULL && Memory_HasHostAddress(word)) {
        *vertex_address = Memory_GameAddress(word);
    }
}

/* As swc2 does, a record already beside the word is left when the register has none: it isn't for the new word. */
void Gte_StoreData(u32 index, u32 *word) {
    const PreciseVertex *precise = Gte_PreciseData(index);

    *word = Gte_ReadData(index);
    if (precise != NULL) {
        Precision_SetInMemory(word, precise);
    }
}

u32 Gte_ReadControl(u32 index) {
    switch (index) {
    case GTE_CONTROL_ROTATION + 4:
    case GTE_CONTROL_LIGHT + 4:
    case GTE_CONTROL_LIGHT_COLOR + 4:
    case GTE_CONTROL_H: /* unsigned, but read back sign-extended all the same */
    case GTE_CONTROL_DQA:
    case GTE_CONTROL_ZSF3:
    case GTE_CONTROL_ZSF4:
        return (s16)gControl[index];
    }
    return gControl[index];
}

void Gte_WriteControl(u32 index, u32 value) {
    if (index == GTE_CONTROL_FLAG) {
        value &= FLAG_WRITABLE;
        if (value & FLAG_ERRORS) {
            value |= FLAG_ANY_ERROR;
        }
    }
    gControl[index] = value;
}

void Gte_SetRotation(const MATRIX *matrix) {
    const u32 *rotation = (const u32 *)matrix->m;
    u32 i;

    for (i = 0; i < ROTATION_WORDS; i++) {
        Gte_WriteControl(GTE_CONTROL_ROTATION + i, rotation[i]);
    }
}

void Gte_SetTranslation(const s32 *words) {
    u32 i;

    for (i = 0; i < 3; i++) {
        Gte_WriteControl(GTE_CONTROL_TRANSLATION + i, words[i]);
    }
}

void Gte_SetMatrix(const MATRIX *matrix) {
    Gte_SetRotation(matrix);
    Gte_SetTranslation(matrix->t);
}
