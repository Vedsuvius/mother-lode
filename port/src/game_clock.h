#ifndef GAME_CLOCK_H
#define GAME_CLOCK_H

/*
 * The game's time: the host's clock (platform.h), less the time the game
 * was paused for, so that the clocks it keeps time by, its vblanks and its
 * sound, carry on from a pause as if none had passed.
 */
double GameClock_Seconds(void);

void GameClock_Pause(void);
void GameClock_Resume(void);

#endif /* GAME_CLOCK_H */
