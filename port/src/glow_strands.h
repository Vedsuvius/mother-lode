#ifndef GLOW_STRANDS_H
#define GLOW_STRANDS_H

/*
 * The glowing strands Bola whips about in his fight in Manda Ruins, drawn
 * by a routine of the area overlay ST12T that ST13T has too. The game makes
 * a strand a ribbon of pieces along points it projects: each piece is two
 * shaded quads, one each side of a bright middle line, whose outer corners
 * it puts a few pixels across the screen from the line's. The port runs the
 * game's routine, then gives those outer corners exact places in the world
 * (see glow_strands.c), so that the pieces meet as the strand moves.
 */
void GlowStrands_Init(void);

#endif /* GLOW_STRANDS_H */
