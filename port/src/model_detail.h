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
 * is always picked.
 */

/* Has the game draw every model at its finest mesh, or pick by distance as it did. */
void ModelDetail_SetFull(s32 full);

#endif /* MODEL_DETAIL_H */
