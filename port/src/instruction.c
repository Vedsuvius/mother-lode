#include "instruction.h"

#include "cpu.h"

/* A jump's target replaces the low 28 bits of the address of its delay slot. */
#define JUMP_REGION_MASK 0xF0000000

/* The opcodes that leave their operation to another field. */
#define OPCODE_SPECIAL 0x00
#define OPCODE_REGIMM 0x01
#define OPCODE_COP0 0x10
#define OPCODE_COP2 0x12

/* Coprocessor 0's status register, and the moves to and from it, by an instruction's rd and rs. */
#define COP0_STATUS 12
#define COP0_MOVE_FROM 0x0
#define COP0_MOVE_TO 0x4

/* A coprocessor 2 instruction is a GTE command in its low 25 bits if bit 25 is set, else a move named by rs. */
#define COP2_COMMAND 0x2000000
#define COP2_COMMAND_FIELDS 0x1FFFFFF

/*
 * The operation of each opcode, the top six bits, and of each value of the
 * field that names it for the opcodes that leave it to another. Those not
 * listed are OPERATION_UNKNOWN, which is 0.
 */
static const u8 gOpcodeOperations[64] = {
    [0x02] = OPERATION_J,     [0x03] = OPERATION_JAL,   [0x04] = OPERATION_BEQ,   [0x05] = OPERATION_BNE,
    [0x06] = OPERATION_BLEZ,  [0x07] = OPERATION_BGTZ,  [0x08] = OPERATION_ADDI,  [0x09] = OPERATION_ADDIU,
    [0x0A] = OPERATION_SLTI,  [0x0B] = OPERATION_SLTIU, [0x0C] = OPERATION_ANDI,  [0x0D] = OPERATION_ORI,
    [0x0E] = OPERATION_XORI,  [0x0F] = OPERATION_LUI,   [0x20] = OPERATION_LB,    [0x21] = OPERATION_LH,
    [0x22] = OPERATION_LWL,   [0x23] = OPERATION_LW,    [0x24] = OPERATION_LBU,   [0x25] = OPERATION_LHU,
    [0x26] = OPERATION_LWR,   [0x28] = OPERATION_SB,    [0x29] = OPERATION_SH,    [0x2A] = OPERATION_SWL,
    [0x2B] = OPERATION_SW,    [0x2E] = OPERATION_SWR,   [0x32] = OPERATION_LWC2,  [0x3A] = OPERATION_SWC2,
};

/* OPCODE_SPECIAL's, by the instruction's low six bits. */
static const u8 gSpecialOperations[64] = {
    [0x00] = OPERATION_SLL,     [0x02] = OPERATION_SRL,   [0x03] = OPERATION_SRA,   [0x04] = OPERATION_SLLV,
    [0x06] = OPERATION_SRLV,    [0x07] = OPERATION_SRAV,  [0x08] = OPERATION_JR,    [0x09] = OPERATION_JALR,
    [0x0C] = OPERATION_SYSCALL, [0x0D] = OPERATION_BREAK, [0x10] = OPERATION_MFHI,  [0x11] = OPERATION_MTHI,
    [0x12] = OPERATION_MFLO,    [0x13] = OPERATION_MTLO,  [0x18] = OPERATION_MULT,  [0x19] = OPERATION_MULTU,
    [0x1A] = OPERATION_DIV,     [0x1B] = OPERATION_DIVU,  [0x20] = OPERATION_ADD,   [0x21] = OPERATION_ADDU,
    [0x22] = OPERATION_SUB,     [0x23] = OPERATION_SUBU,  [0x24] = OPERATION_AND,   [0x25] = OPERATION_OR,
    [0x26] = OPERATION_XOR,     [0x27] = OPERATION_NOR,   [0x2A] = OPERATION_SLT,   [0x2B] = OPERATION_SLTU,
};

/* OPCODE_REGIMM's, by the instruction's rt field. */
static const u8 gRegimmOperations[32] = {
    [0x00] = OPERATION_BLTZ, [0x01] = OPERATION_BGEZ, [0x10] = OPERATION_BLTZAL, [0x11] = OPERATION_BGEZAL,
};

/* The moves between the CPU and the GTE, by an OPCODE_COP2 instruction's rs field. */
static const u8 gGteMoveOperations[32] = {
    [0x0] = OPERATION_MFC2, [0x2] = OPERATION_CFC2, [0x4] = OPERATION_MTC2, [0x6] = OPERATION_CTC2,
};

static u32 Instruction_Opcode(u32 word) {
    return word >> 26;
}

static u32 Instruction_Rs(u32 word) {
    return (word >> 21) & 0x1F;
}

static u32 Instruction_Rt(u32 word) {
    return (word >> 16) & 0x1F;
}

static u32 Instruction_Rd(u32 word) {
    return (word >> 11) & 0x1F;
}

static u32 Instruction_ShiftAmount(u32 word) {
    return (word >> 6) & 0x1F;
}

static u32 Instruction_Function(u32 word) {
    return word & 0x3F;
}

static s32 Instruction_SignedImmediate(u32 word) {
    return (s16)word;
}

static u32 Instruction_UnsignedImmediate(u32 word) {
    return word & 0xFFFF;
}

static u32 Instruction_JumpTarget(u32 word) {
    return word & 0x3FFFFFF;
}

static Operation Instruction_Cop0Operation(u32 word) {
    if (Instruction_Rd(word) != COP0_STATUS) {
        return OPERATION_UNKNOWN;
    }
    switch (Instruction_Rs(word)) {
    case COP0_MOVE_FROM:
        return OPERATION_MFC0_STATUS;
    case COP0_MOVE_TO:
        return OPERATION_MTC0_STATUS;
    default:
        return OPERATION_UNKNOWN;
    }
}

static Operation Instruction_Operation(u32 word) {
    switch (Instruction_Opcode(word)) {
    case OPCODE_SPECIAL:
        return gSpecialOperations[Instruction_Function(word)];
    case OPCODE_REGIMM:
        return gRegimmOperations[Instruction_Rt(word)];
    case OPCODE_COP0:
        return Instruction_Cop0Operation(word);
    case OPCODE_COP2:
        return (word & COP2_COMMAND) ? OPERATION_GTE_COMMAND : gGteMoveOperations[Instruction_Rs(word)];
    default:
        return gOpcodeOperations[Instruction_Opcode(word)];
    }
}

static u32 Instruction_Value(Operation operation, u32 word, u32 address) {
    u32 delay_slot = address + INSTRUCTION_SIZE;

    switch (operation) {
    case OPERATION_SLL:
    case OPERATION_SRL:
    case OPERATION_SRA:
        return Instruction_ShiftAmount(word);
    case OPERATION_ADDI:
    case OPERATION_ADDIU:
    case OPERATION_SLTI:
    case OPERATION_SLTIU:
    case OPERATION_LB:
    case OPERATION_LH:
    case OPERATION_LWL:
    case OPERATION_LW:
    case OPERATION_LBU:
    case OPERATION_LHU:
    case OPERATION_LWR:
    case OPERATION_SB:
    case OPERATION_SH:
    case OPERATION_SWL:
    case OPERATION_SW:
    case OPERATION_SWR:
    case OPERATION_LWC2:
    case OPERATION_SWC2:
        return Instruction_SignedImmediate(word);
    case OPERATION_ANDI:
    case OPERATION_ORI:
    case OPERATION_XORI:
        return Instruction_UnsignedImmediate(word);
    case OPERATION_LUI:
        return Instruction_UnsignedImmediate(word) << 16;
    case OPERATION_J:
    case OPERATION_JAL:
        return (delay_slot & JUMP_REGION_MASK) | Instruction_JumpTarget(word) * INSTRUCTION_SIZE;
    /* Branches are relative to the delay slot, in instructions. */
    case OPERATION_BLTZ:
    case OPERATION_BGEZ:
    case OPERATION_BLTZAL:
    case OPERATION_BGEZAL:
    case OPERATION_BEQ:
    case OPERATION_BNE:
    case OPERATION_BLEZ:
    case OPERATION_BGTZ:
        return delay_slot + Instruction_SignedImmediate(word) * INSTRUCTION_SIZE;
    case OPERATION_GTE_COMMAND:
        return word & COP2_COMMAND_FIELDS;
    default:
        return 0;
    }
}

DecodedInstruction Instruction_Decode(u32 word, u32 address) {
    DecodedInstruction decoded;

    decoded.word = word;
    decoded.operation = Instruction_Operation(word);
    decoded.rs = Instruction_Rs(word);
    decoded.rt = Instruction_Rt(word);
    decoded.rd = Instruction_Rd(word);
    decoded.value = Instruction_Value(decoded.operation, word, address);
    return decoded;
}

s32 Operation_HasDelaySlot(Operation operation) {
    switch (operation) {
    case OPERATION_JR:
    case OPERATION_JALR:
    case OPERATION_J:
    case OPERATION_JAL:
    case OPERATION_BLTZ:
    case OPERATION_BGEZ:
    case OPERATION_BLTZAL:
    case OPERATION_BGEZAL:
    case OPERATION_BEQ:
    case OPERATION_BNE:
    case OPERATION_BLEZ:
    case OPERATION_BGTZ:
        return TRUE;
    default:
        return FALSE;
    }
}
