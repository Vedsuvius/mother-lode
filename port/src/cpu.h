#ifndef CPU_H
#define CPU_H

#include "code_blocks.h"
#include "common.h"
#include "instruction.h"
#include "precision.h"

/* Every instruction is 4 bytes, and a jump or branch's delay slot is the next one. */
#define INSTRUCTION_SIZE 4

/* MIPS register numbers, by their names in the calling convention. */
enum {
    REGISTER_ZERO = 0,
    REGISTER_V0 = 2,
    REGISTER_A0 = 4,
    REGISTER_A1,
    REGISTER_A2,
    REGISTER_A3,
    REGISTER_GP = 28,
    REGISTER_SP,
    REGISTER_FP,
    REGISTER_RA,
    REGISTER_COUNT
};

/* The registers of one thread of interpreted code. */
typedef struct Cpu {
    u32 registers[REGISTER_COUNT];
    PreciseVertex precise[REGISTER_COUNT]; /* the records kept beside the registers (see precision.h) */
    u32 hi;
    u32 lo;
    u32 pc;      /* the instruction running, or the next to run between instructions */
    u32 next_pc; /* the one after it, which a branch changes: that is how its delay slot runs */
} Cpu;

/* The running thread's registers; NULL before the interpreter starts. */
extern Cpu *gCpu;

/* Continues at an address: the next instruction is the one there. */
void Cpu_JumpTo(Cpu *cpu, u32 address);

/*
 * Runs code until the next instruction is the one at stop_address, calling
 * native functions in place of the code they replace.
 */
void Cpu_Run(Cpu *cpu, u32 stop_address);

/*
 * As Cpu_Run, but the instruction it starts at is interpreted even if a
 * native function replaces the code there (see Bridge_CallReplaced).
 */
void Cpu_RunReplaced(Cpu *cpu, u32 stop_address);

/*
 * Interprets one instruction, at `address`, with pc there: a jump or branch
 * sets next_pc, where its delay slot goes on to. The recompiler leaves the
 * instructions it doesn't compile to this.
 */
void Cpu_ExecuteInstruction(Cpu *cpu, u32 address, const DecodedInstruction *instruction);

/* Interprets a block, from its first instruction at pc; returns how many instructions ran. */
u32 Cpu_InterpretBlock(Cpu *cpu, const CodeBlock *block);

#endif /* CPU_H */
