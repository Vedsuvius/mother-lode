#include "point_tracks.h"

#include <string.h>

/*
 * How far a point can be from where one of the frame before was going and
 * still be that one. In the title's demo nearly every puff followed for
 * more than a frame was within 20 of where it was going; those found from
 * 64 up to 256 away were other puffs, which swept across the cloud between
 * the game's frames.
 */
#define FOUND_DISTANCE 64.0f

/*
 * How far a point can be from one of the frame before that was new then,
 * and still be that one: how it is going isn't known yet, and a shot of
 * the buster's flies 128 in a frame from where it was fired. As
 * corner_match.c's NEW_DISTANCE.
 */
#define FOUND_DISTANCE_FROM_NEW 256.0f

/*
 * What leaving a point of either frame out costs, against finding a point
 * as one of the frame before, which costs how far it is from where that one
 * was going, squared: half as much as the furthest find, so that finding a
 * point is never dearer than leaving out both it and the one it was.
 */
#define LEFT_OUT_COST (FOUND_DISTANCE_FROM_NEW * FOUND_DISTANCE_FROM_NEW / 2.0f)

/* How the cheapest way to pair the first points of both lists ends. */
typedef enum Ending {
    BEFORE_LEFT_OUT, /* the last of the frame before's is gone */
    NOW_LEFT_OUT,    /* the last of this frame's is new */
    FOUND            /* the last of this frame's is the last of the frame before's */
} Ending;

typedef struct Point {
    u32 look;
    float world[3];
    s32 followed;  /* it was found in the frame before */
    float step[3]; /* how far it moved since then, if it was */
    u16 track;
} Point;

typedef struct PointList {
    u16 frame;
    u32 count;
    Point points[TRACKED_POINTS_MOST];
} PointList;

static PointList gLists[2];
static PointList *gNow = &gLists[0];
static PointList *gBefore = &gLists[1];
/* The ending of the cheapest pairing of the frame before's first points, by row, and this frame's, by column. */
static u8 gEndings[TRACKED_POINTS_MOST + 1][TRACKED_POINTS_MOST + 1];
/* That pairing's cost for one row less of the frame before's points, and for the row being worked out. */
static float gRowAboveCosts[TRACKED_POINTS_MOST + 1];
static float gRowCosts[TRACKED_POINTS_MOST + 1];
static u16 gLastTrack;

void PointTracks_StartFrame(u16 frame) {
    PointList *before = gNow;

    gNow = gBefore;
    gBefore = before;
    gNow->frame = frame;
    gNow->count = 0;
}

u32 PointTracks_Add(u32 look, const float world[3]) {
    Point *point;

    if (gNow->count == TRACKED_POINTS_MOST) {
        return TRACKED_POINTS_MOST;
    }
    point = &gNow->points[gNow->count];
    point->look = look;
    memcpy(point->world, world, sizeof(point->world));
    point->followed = FALSE;
    memset(point->step, 0, sizeof(point->step));
    point->track = NO_TRACK;
    return gNow->count++;
}

/* How far a point is from where one of the frame before was going, squared. */
static float PointTracks_SquaredDistanceFromGoing(const Point *before, const Point *now) {
    float distance = 0.0f;
    u32 i;

    for (i = 0; i < 3; i++) {
        float apart = now->world[i] - (before->world[i] + before->step[i]);

        distance += apart * apart;
    }
    return distance;
}

/* How far a point can be from where one of the frame before was going and still be that one. */
static float PointTracks_FoundDistance(const Point *before) {
    return before->followed ? FOUND_DISTANCE : FOUND_DISTANCE_FROM_NEW;
}

/* The next track's number, which is never NO_TRACK. */
static u16 PointTracks_NewTrack(void) {
    gLastTrack++;
    if (gLastTrack == NO_TRACK) {
        gLastTrack++;
    }
    return gLastTrack;
}

/*
 * Works out, for each count of the frame before's first points and of this
 * frame's, how the cheapest way to pair them in order ends: with either
 * list's last point left out, or with the two found as each other, if they
 * look alike and are near enough.
 */
static void PointTracks_PairInOrder(u32 before_count) {
    u32 row;
    u32 column;

    for (column = 0; column <= gNow->count; column++) {
        gRowCosts[column] = column * LEFT_OUT_COST;
        gEndings[0][column] = NOW_LEFT_OUT;
    }
    for (row = 1; row <= before_count; row++) {
        const Point *before = &gBefore->points[row - 1];

        memcpy(gRowAboveCosts, gRowCosts, (gNow->count + 1) * sizeof(gRowCosts[0]));
        gRowCosts[0] = row * LEFT_OUT_COST;
        gEndings[row][0] = BEFORE_LEFT_OUT;
        for (column = 1; column <= gNow->count; column++) {
            const Point *now = &gNow->points[column - 1];
            float cost = gRowAboveCosts[column] + LEFT_OUT_COST;
            Ending ending = BEFORE_LEFT_OUT;
            float furthest = PointTracks_FoundDistance(before);
            float distance;

            if (gRowCosts[column - 1] + LEFT_OUT_COST < cost) {
                cost = gRowCosts[column - 1] + LEFT_OUT_COST;
                ending = NOW_LEFT_OUT;
            }
            distance = PointTracks_SquaredDistanceFromGoing(before, now);
            if (now->look == before->look && distance <= furthest * furthest
                && gRowAboveCosts[column - 1] + distance <= cost) {
                cost = gRowAboveCosts[column - 1] + distance;
                ending = FOUND;
            }
            gRowCosts[column] = cost;
            gEndings[row][column] = ending;
        }
    }
}

/* A point of this frame is one of the frame before's: it is on its track, and moved from where that one was. */
static void PointTracks_Follow(Point *now, const Point *before) {
    u32 i;

    now->track = before->track;
    now->followed = TRUE;
    for (i = 0; i < 3; i++) {
        now->step[i] = now->world[i] - before->world[i];
    }
}

void PointTracks_Find(void) {
    u32 row = gBefore->frame == (u16)(gNow->frame - 1) ? gBefore->count : 0;
    u32 column = gNow->count;

    PointTracks_PairInOrder(row);
    while (column > 0) {
        switch (gEndings[row][column]) {
        case BEFORE_LEFT_OUT:
            row--;
            break;
        case NOW_LEFT_OUT:
            column--;
            gNow->points[column].track = PointTracks_NewTrack();
            break;
        case FOUND:
            row--;
            column--;
            PointTracks_Follow(&gNow->points[column], &gBefore->points[row]);
            break;
        }
    }
}

u16 PointTracks_Track(u32 place) {
    return place < gNow->count ? gNow->points[place].track : NO_TRACK;
}
