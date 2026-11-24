#ifndef MODS_H
#define MODS_H

/*
 * Mods: files in the mods folder, in the player's folder, each at the path
 * of the disc's file it replaces, as mods/DAT/ST00T.BIN. Each can be any
 * size: it is put past the end of the disc (DiscImage_ReplaceFile), and
 * the game's file table, through which the game finds every file but its
 * executable, is pointed at it.
 */

/*
 * Puts each file in `folder`, if there is such a folder, in place of the
 * disc's. A file that can't replace one, being none of the disc's or XA
 * audio, stops the port with the reason.
 */
void Mods_Load(const char *folder);

/* Points the game's file table, in the executable just loaded, at the files replacing the disc's. */
void Mods_PointFileTable(void);

#endif /* MODS_H */
