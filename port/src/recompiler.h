#ifndef RECOMPILER_H
#define RECOMPILER_H

#include "code_blocks.h"

/*
 * The recompiler: the game's code, a block at a time (code_blocks.h),
 * compiled into x86-64 machine code that does what the interpreter would do
 * with it. It compiles from the player's own disc as the game runs, so the
 * port holds none of the game's code.
 */

/*
 * A block's machine code, or NULL for a block to leave to the interpreter:
 * one with a jump or branch in a delay slot, which the R3000A leaves
 * undefined and the game's compiler never writes. When its room for machine
 * code is full, it starts it again, and forgets every other block
 * (CodeBlocks_ForgetAll), to be compiled again as each next runs.
 */
RecompiledCode Recompiler_Compile(const CodeBlock *block);

#endif /* RECOMPILER_H */
