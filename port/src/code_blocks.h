#ifndef CODE_BLOCKS_H
#define CODE_BLOCKS_H

#include "common.h"
#include "instruction.h"

struct Cpu;

/*
 * A block's machine code (recompiler.h): runs the block from the registers
 * in `cpu`, as the interpreter would, and leaves pc and next_pc where it
 * went on to.
 */
typedef void (*RecompiledCode)(struct Cpu *cpu);

/*
 * The game's code, decoded once into blocks that the interpreter runs from
 * then on, or the recompiler compiles. A block is a run of instructions
 * that always runs from start to end: it ends with a jump or branch and its
 * delay slot, or before an address a native function is registered at,
 * which only a block's first instruction can be.
 */
typedef struct CodeBlock {
    u32 address;       /* its first instruction's */
    u32 length;        /* how many instructions */
    s32 starts_native; /* whether a native function is registered at its first instruction */
    const DecodedInstruction *instructions;
    /* The instructions as they were in memory, together to be compared with it quickly. */
    const u32 *words;
    /* Its machine code, or NULL for one left to the interpreter. */
    RecompiledCode recompiled;
} CodeBlock;

/*
 * The block starting at `address`, in RAM, decoded from the code there now,
 * and compiled if the recompiler can. It is freed only by a later call here
 * or a native function registered past its start, never while its own
 * instructions run.
 */
const CodeBlock *CodeBlocks_At(u32 address);

/*
 * Notes a native function registered at `address`: the block starting
 * there notes it too, and blocks running past it are forgotten.
 */
void CodeBlocks_NoteNative(u32 address);

/* Forgets every block, as when the recompiler has no more room for machine code. */
void CodeBlocks_ForgetAll(void);

#endif /* CODE_BLOCKS_H */
