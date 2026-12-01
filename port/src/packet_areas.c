#include "packet_areas.h"

#include "memory.h"
#include "port.h"
#include "scratchpad.h"

/* As many areas as the port takes: pickups.c's, and ground_packets.c's two. */
#define AREAS_MOST 3

static const PacketAreas *gTaken[AREAS_MOST];
static u32 gTakenCount;

void PacketAreas_Take(PacketAreas *areas, const char *name, u32 size) {
    u32 i;

    if (gTakenCount == AREAS_MOST) {
        Port_Fatal("more than %d areas of packets", AREAS_MOST);
    }
    areas->name = name;
    areas->size = size;
    for (i = 0; i < PACKET_AREA_BUFFERS; i++) {
        areas->starts[i] = Memory_TakePortMemory(size);
    }
    gTaken[gTakenCount++] = areas;
}

void PacketAreas_Enter(PacketAreas *areas) {
    areas->game_next = gNextPrimitive;
    gNextPrimitive = areas->starts[gBufferIndex];
}

void PacketAreas_Leave(PacketAreas *areas) {
    u32 used = (u32)((u8 *)gNextPrimitive - areas->starts[gBufferIndex]);

    if (used > areas->size) {
        Port_Fatal("%s took 0x%X bytes of packets, more than the 0x%X they have", areas->name, used, areas->size);
    }
    gNextPrimitive = areas->game_next;
}

/* Which display buffer's area of `areas` holds `packet`, or -1 if neither does. */
static s32 PacketAreas_BufferHolding(const PacketAreas *areas, const u32 *packet) {
    const u8 *place = (const u8 *)packet;
    u32 buffer;

    for (buffer = 0; buffer < PACKET_AREA_BUFFERS; buffer++) {
        if (place >= areas->starts[buffer] && place < areas->starts[buffer] + areas->size) {
            return buffer;
        }
    }
    return -1;
}

s32 PacketAreas_Holds(const PacketAreas *areas, const u32 *packet) {
    return PacketAreas_BufferHolding(areas, packet) >= 0;
}

const u32 *PacketAreas_Twin(const u32 *packet) {
    const u8 *place = (const u8 *)packet;
    s32 buffer;
    u32 i;

    for (i = 0; i < gTakenCount; i++) {
        buffer = PacketAreas_BufferHolding(gTaken[i], packet);
        if (buffer >= 0) {
            return (const u32 *)(gTaken[i]->starts[buffer ^ 1] + (place - gTaken[i]->starts[buffer]));
        }
    }
    return NULL;
}
