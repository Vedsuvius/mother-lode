#ifndef GROUND_PACKETS_H
#define GROUND_PACKETS_H

#include "common.h"

/*
 * The ground's cells and tiles are drawn into the port's own memory
 * (packet_areas.h) rather than the game's packet buffers, which have only
 * the room the PS1 needed, and much less in some areas than others. With
 * full-detail models (model_detail.h) every cell is drawn at its finest,
 * split in four, each quarter with its own texture, which takes up to four
 * times the room of a cell drawn whole; and the port's draw distances
 * (draw_distance.h) can draw many more of both than the game does.
 *
 * Called once the game's executable is loaded: the ground's drawers are
 * read from its tables of them.
 */
void GroundPackets_Init(void);

/* Whether a GPU packet is one of the ground's cells' or tiles'. */
s32 GroundPackets_Holds(const u32 *packet);

#endif /* GROUND_PACKETS_H */
