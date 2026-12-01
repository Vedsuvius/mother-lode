#ifndef PICKUPS_H
#define PICKUPS_H

/*
 * What enemies leave, refractor crystals, energy and life, are objects of
 * gObjects60 that Mega Man picks up by coming near. Each lies there for 256
 * of the game's frames, the last 64 blinking, then vanishes. gObjects60 has
 * room for 64 objects, shared with many kinds of effect and much of an
 * area's own, and the list the game draws pickups from has room for 64,
 * just before the game's state.
 *
 * With crystals_last other than DROPS_LAST_NORMAL (settings.h), each
 * refractor crystal, and with refills_last so each life and energy refill,
 * after its first frame, is moved from gObjects60 into a store of the
 * port's own, in the port's own memory (memory.h), where the game's own
 * code goes on running it, and it lasts two or three times as long, or
 * until Mega Man leaves the room. The store holds ten times as
 * many as gObjects60 has room for, and takes none of gObjects60's. What the
 * game does to the whole of gObjects60, emptying it, freezing it, moving
 * it with an area or destroying it, it does to the store too.
 *
 * Every pickup is drawn by the game's own function, one at a time from the
 * game's own list, with its packets in the port's memory, and its gem's
 * corners known by the pickup between the game's frames, not taken for
 * another gem's.
 */
void Pickups_Init(void);

/*
 * With drop_shadows, adds a shadow under each refractor crystal and refill
 * lying there, in gObjects60 or the store, to the frame's list of shadows,
 * as the game adds its objects', while the list has room: the game's own
 * shadows are in it first, and keep their places.
 */
void Pickups_AddShadows(void);

#endif /* PICKUPS_H */
