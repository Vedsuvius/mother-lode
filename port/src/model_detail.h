#ifndef MODEL_DETAIL_H
#define MODEL_DETAIL_H

#include "common.h"

/*
 * Each model the game draws, but Mega Man, comes in three meshes, from fine
 * to coarse, and the game picks one by how far the model is from the camera,
 * against two limits the model gives. So does each of the pieces the ground
 * is built from, its tiles, against two limits the area gives. The limits
 * suited the PS1's small picture, so at higher resolutions characters a few
 * steps away turn blocky and lose their faces. For full detail, the port
 * rewrites the instructions that compare the limits, so that the finest mesh
 * is always picked, and those that leave out the sides of a tile the
 * camera's yaw says face away, which some views can see.
 *
 * The game also draws a near, large quad of a tile in smaller pieces, which
 * shifts its texture a little as the camera moves. The port can have every
 * quad drawn whole, which suits textures drawn in perspective.
 */

/*
 * `full` has the game draw every model at its finest mesh and every tile's
 * sides, and `whole_quads` every quad of a tile in one piece; without them
 * it leaves detail out and cuts quads up as it did.
 */
void ModelDetail_Set(s32 full, s32 whole_quads);

#endif /* MODEL_DETAIL_H */
