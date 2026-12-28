#ifndef BANNER_H
#define BANNER_H

/*
 * The banner: words whose letters fly in to their places one by one, as
 * MISSION START does. The game's func_8003B9CC moves each letter and draws
 * it as a sprite once a frame of the game's, so the letters stepped as they
 * flew. The port runs it as the game does, and follows each letter from
 * the frame before (part_motion.h).
 */
void Banner_Init(void);

#endif /* BANNER_H */
