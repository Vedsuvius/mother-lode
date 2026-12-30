#ifndef FAST_LOADING_H
#define FAST_LOADING_H

/*
 * Fast loading: the game's files load as fast as the game takes them in,
 * not at the PS1's double speed, which takes seconds over an area. XA
 * audio, which plays as the drive reads it, keeps its pace. Between areas
 * the music and the screen, which the game waits for to fade out, fade
 * faster too.
 *
 * The game reads every file as an archive, with Disc_ReadArchive, a
 * command Disc_Update runs once a frame; its reads straight to memory,
 * File_QueueRead and File_QueueReadPart, are never called. The drive's
 * interrupt hands each sector to Disc_SectorCallback, which keeps it in a
 * ring of SECTOR_BUFFER_COUNT (disc.h), and each frame the archive reader
 * empties the ring, putting each entry's data where it goes. A sector
 * arriving with the ring full is lost and ends the read; at double speed
 * the drive brings about five a frame.
 *
 * With the fast_loading setting, the drive reads a sector only when the
 * ring has room for it, waiting otherwise (cd_drive.h), and after each
 * frame's Disc_Update, as long as an archive is being read, it reads into
 * the ring until it is full and the archive reader empties it again, for
 * as long of the frame as fast_loading.c allows.
 *
 * With or without the setting, the drive holds a read's first sector until
 * the archive reader has seen the read start (fast_loading.c).
 *
 * Loading an area, the game fades the music out over two seconds as the
 * files start to load, and waits for that, the files, and the fade of the
 * screen to black before the load, which often takes as long. With
 * fast_loading, from when the files start to load, both fades go several
 * times as fast.
 */

void FastLoading_Init(void);

#endif /* FAST_LOADING_H */
