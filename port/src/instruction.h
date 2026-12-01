#ifndef INSTRUCTION_H
#define INSTRUCTION_H

#include "common.h"

/*
 * What an R3000A instruction does: one for each instruction the game's code
 * uses. The processor spreads them over its six-bit opcode and, for some
 * opcodes, a second field; decoded, each is one of these.
 */
typedef enum Operation {
    /* Anything else: running it is a fatal error. */
    OPERATION_UNKNOWN,
    OPERATION_SLL,
    OPERATION_SRL,
    OPERATION_SRA,
    OPERATION_SLLV,
    OPERATION_SRLV,
    OPERATION_SRAV,
    OPERATION_JR,
    OPERATION_JALR,
    OPERATION_SYSCALL,
    OPERATION_BREAK,
    OPERATION_MFHI,
    OPERATION_MTHI,
    OPERATION_MFLO,
    OPERATION_MTLO,
    OPERATION_MULT,
    OPERATION_MULTU,
    OPERATION_DIV,
    OPERATION_DIVU,
    OPERATION_ADD,
    OPERATION_ADDU,
    OPERATION_SUB,
    OPERATION_SUBU,
    OPERATION_AND,
    OPERATION_OR,
    OPERATION_XOR,
    OPERATION_NOR,
    OPERATION_SLT,
    OPERATION_SLTU,
    OPERATION_BLTZ,
    OPERATION_BGEZ,
    OPERATION_BLTZAL,
    OPERATION_BGEZAL,
    OPERATION_J,
    OPERATION_JAL,
    OPERATION_BEQ,
    OPERATION_BNE,
    OPERATION_BLEZ,
    OPERATION_BGTZ,
    OPERATION_ADDI,
    OPERATION_ADDIU,
    OPERATION_SLTI,
    OPERATION_SLTIU,
    OPERATION_ANDI,
    OPERATION_ORI,
    OPERATION_XORI,
    OPERATION_LUI,
    /* Moves to and from coprocessor 0's status register, the only one of its registers the game uses. */
    OPERATION_MFC0_STATUS,
    OPERATION_MTC0_STATUS,
    OPERATION_GTE_COMMAND,
    OPERATION_MFC2,
    OPERATION_CFC2,
    OPERATION_MTC2,
    OPERATION_CTC2,
    OPERATION_LB,
    OPERATION_LH,
    OPERATION_LWL,
    OPERATION_LW,
    OPERATION_LBU,
    OPERATION_LHU,
    OPERATION_LWR,
    OPERATION_SB,
    OPERATION_SH,
    OPERATION_SWL,
    OPERATION_SW,
    OPERATION_SWR,
    OPERATION_LWC2,
    OPERATION_SWC2
} Operation;

/*
 * An instruction taken apart once, so that running it again decodes
 * nothing. `value` is the constant its operation uses:
 *   - an immediate, sign-extended or zero-extended as the operation takes it,
 *     and for LUI already shifted into the upper half;
 *   - the shift amount, for SLL, SRL and SRA;
 *   - the address a branch or J or JAL goes to;
 *   - the command's fields, for a GTE command;
 *   - for the rest, nothing.
 * The register fields are the instruction's, whether its operation uses
 * them or not; rd is also the GTE register a move to or from it names.
 */
typedef struct DecodedInstruction {
    u32 word; /* the instruction as it was in memory when decoded */
    u8 operation;
    u8 rs;
    u8 rt;
    u8 rd;
    u32 value;
} DecodedInstruction;

/* Takes apart the instruction `word`, found at `address`, which its jumps and branches are relative to. */
DecodedInstruction Instruction_Decode(u32 word, u32 address);

/* Whether an operation jumps or branches, so that the instruction after it is its delay slot. */
s32 Operation_HasDelaySlot(Operation operation);

#endif /* INSTRUCTION_H */
