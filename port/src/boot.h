#ifndef BOOT_H
#define BOOT_H

#include "cpu.h"

/* A file name on the disc is at most 8 characters, a dot and 3 more, and here its terminating zero. */
#define BOOT_NAME_SIZE (8 + 1 + 3 + 1)

/*
 * The name of the executable SYSTEM.CNF boots, such as SLUS_011.40, which
 * tells which game the disc is. Returns FALSE if the disc has none.
 */
s32 Boot_FindExecutableName(char *name);

/*
 * Does what the BIOS does when it starts a disc: loads the executable that
 * SYSTEM.CNF names into RAM and sets the CPU up to run it.
 */
void Boot_LoadExecutable(Cpu *cpu);

#endif /* BOOT_H */
