#ifndef TILE_LAYERS_H
#define TILE_LAYERS_H

/*
 * The layers of tiles the game scrolls behind the world, bent towards the
 * horizon, as stage 17's sky and sea, or flat, as the trees past the walls
 * of Calbania's village. The game's code draws them; the port follows each
 * tile from the frame before, so that frames drawn between the game's can
 * move it.
 */
void TileLayers_Init(void);

#endif /* TILE_LAYERS_H */
