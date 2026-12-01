#ifndef PACKET_AREAS_H
#define PACKET_AREAS_H

#include "common.h"

/*
 * Areas of the port's own memory (memory.h), one for each display buffer,
 * where the port has some of the game's drawing build its GPU packets
 * rather than in the game's own buffers, which have only the room the PS1
 * needed: the drawing of more pickups than the game has room for
 * (pickups.h), and of the ground's cells and tiles (ground_packets.h).
 * Each user builds its packets once a frame, from the start of the area.
 */

#define PACKET_AREA_BUFFERS 2

typedef struct PacketAreas {
    const char *name; /* what builds its packets there, for the error if they run past the area */
    u8 *starts[PACKET_AREA_BUFFERS];
    u32 size;
    void *GAME_POINTER game_next; /* where the game's own packets go on from, while the area is in use */
} PacketAreas;

/* Takes an area of `size` bytes for each display buffer from the port's memory. */
void PacketAreas_Take(PacketAreas *areas, const char *name, u32 size);

/* From now on the game builds its packets in the area for the display buffer it is building. */
void PacketAreas_Enter(PacketAreas *areas);

/* The game builds its packets where it was building them before; it stops the port if they ran past the area. */
void PacketAreas_Leave(PacketAreas *areas);

/* Whether `packet` is in one of the areas, for either display buffer. */
s32 PacketAreas_Holds(const PacketAreas *areas, const u32 *packet);

/*
 * The packet at the same place in the other display buffer's area as
 * `packet`, which the same drawing built in the frame before, or NULL if
 * `packet` isn't in any area taken.
 */
const u32 *PacketAreas_Twin(const u32 *packet);

#endif /* PACKET_AREAS_H */
