#ifndef KERNEL_MEMORY_H
#define KERNEL_MEMORY_H

/*
 * The 64 KB of RAM below where executables load, which the BIOS keeps for
 * itself. The port has no BIOS, so it lays out there what it needs in the
 * PS1's RAM: the BIOS structures the game reads, data whose address it hands
 * interpreted code (which can only reach RAM), and the stack interrupts run
 * on. Only the table of tables' address is fixed; the rest is the port's
 * choice.
 */

#define KERNEL_TABLE_OF_TABLES 0x80000100
#define KERNEL_PROCESS 0x80000200
#define KERNEL_THREADS 0x80000210  /* 4 thread control blocks of 0xC0 bytes */
#define KERNEL_CD_COMMAND_RESULT 0x80000600 /* the results libds passes to its callbacks */
#define KERNEL_CD_SECTOR_RESULT 0x80000608
#define KERNEL_COLLISION_PLACE 0x80000620 /* the place the port asks the game's collision code about */
#define KERNEL_GLYPH_CURSOR 0x80000630 /* where the game's character drawing is told the port's character is */
#define KERNEL_GLYPH_CHARACTER 0x80000634
#define KERNEL_COLLISION_FROM 0x80000640 /* where a move the port asks the collision code about starts */
#define KERNEL_SHOT_PLACE 0x80000650 /* where crosshair.c's shot is as it moves it with the game's code */
#define KERNEL_INTERRUPT_STACK_TOP 0x80010000

#endif /* KERNEL_MEMORY_H */
