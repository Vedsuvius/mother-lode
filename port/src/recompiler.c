/*
 * How the recompiler's machine code works.
 *
 * The MIPS registers stay where the interpreter keeps them, in the Cpu
 * structure, which rbx points to throughout a block. Each instruction loads
 * what it reads from there and stores what it writes. Writes to register 0
 * are dropped, and it is kept 0 in memory, so it reads as 0.
 *
 * The recompiler compiles the instructions most of the game's time goes
 * on: arithmetic, logic, shifts, multiplication, moves to and from HI and
 * LO, jumps and branches, and loads and stores to the scratchpad and RAM,
 * where the game keeps its stack and nearly everything it reads and writes.
 * Everything else it leaves to the interpreter, an instruction at a time
 * (Cpu_ExecuteInstruction): the GTE, division, the unaligned loads and
 * stores, hardware registers, the port's own memory, a word with a
 * precision record (precision.h) to carry, and whatever stops the port. So
 * what each instruction does is written once, in cpu.c, and the recompiler
 * only does the same quicker.
 *
 * A jump or branch works out where it goes before its delay slot runs, as
 * the R3000A does, into r12. After the delay slot the block stores pc and
 * next_pc and returns to the interpreter's loop (cpu.c), which polls the
 * clock and runs the next block.
 */
#include "recompiler.h"

#include <stddef.h>
#include <stdint.h>

#include "cpu.h"
#include "memory.h"
#include "platform.h"
#include "precision.h"
#include "x86.h"

/* The room for all blocks' machine code: many times what the game's blocks take. */
#define CODE_ROOM_SIZE (32 * 1024 * 1024)
/* The most machine code an instruction compiles to, a load's, with room to spare, and a block's around its instructions. */
#define MOST_BYTES_PER_INSTRUCTION 256
#define MOST_BYTES_PER_BLOCK 256
/* Each block's code starts at a multiple of this, the size of the processor's cache lines. */
#define CODE_ALIGNMENT 64

/* The Cpu, throughout a block. */
#define CPU_REGISTER X86_RBX
/* Where a block goes on to: a jump's or branch's target, worked out before its delay slot runs. */
#define TARGET_REGISTER X86_R12
/*
 * The stack a block takes below rbx and r12, pushed: the room calls leave
 * for their arguments, and 8 bytes to keep the stack 16-byte aligned for
 * calls, as both calling conventions want.
 */
#define FRAME_SIZE (X86_SHADOW_SPACE + 8)

#define PC_OFFSET ((s32)offsetof(Cpu, pc))
#define NEXT_PC_OFFSET ((s32)offsetof(Cpu, next_pc))
#define HI_OFFSET ((s32)offsetof(Cpu, hi))
#define LO_OFFSET ((s32)offsetof(Cpu, lo))

/* A word's number is its byte address over 4, and its bit among Precision_WordsKept's is in byte number / 8. */
#define WORD_SHIFT 2
#define BITS_PER_BYTE 8
#define BYTE_SHIFT 3

/* The jumps from a load's or store's checks to its slow path, the interpreter: anywhere else, unaligned, a record. */
#define MOST_SLOW_JUMPS 3
typedef struct SlowPath {
    X86Jump jumps[MOST_SLOW_JUMPS];
    u32 count;
} SlowPath;

static u8 *gCodeRoom;
static u32 gCodeUsed;

static s32 Recompiler_RegisterOffset(u32 number) {
    return offsetof(Cpu, registers) + number * sizeof(u32);
}

/* Where it says whether the record kept beside a register (see precision.h) counts. */
static s32 Recompiler_RecordValidOffset(u32 number) {
    return offsetof(Cpu, precise) + number * sizeof(PreciseVertex) + offsetof(PreciseVertex, valid);
}

static void Recompiler_LoadRegister(X86Code *code, X86Register to, u32 number) {
    X86_Load(code, to, CPU_REGISTER, Recompiler_RegisterOffset(number));
}

static void Recompiler_StoreRegister(X86Code *code, u32 number, X86Register from) {
    if (number != REGISTER_ZERO) {
        X86_Store(code, CPU_REGISTER, Recompiler_RegisterOffset(number), from);
    }
}

/*
 * Has the interpreter run an instruction, with pc at it for any error it
 * stops the port with. It puts register 0 back to 0 after each instruction,
 * which the instruction may have written.
 */
static void Recompiler_EmitInterpret(X86Code *code, u32 address, const DecodedInstruction *instruction) {
    X86_StoreConstant(code, CPU_REGISTER, PC_OFFSET, address);
    X86_Move64(code, X86_ARGUMENT_0, CPU_REGISTER);
    X86_LoadConstant(code, X86_ARGUMENT_1, address);
    X86_LoadConstant64(code, X86_ARGUMENT_2, (uintptr_t)instruction);
    X86_LoadConstant64(code, X86_RAX, (uintptr_t)Cpu_ExecuteInstruction);
    X86_Call(code, X86_RAX);
    X86_StoreConstant(code, CPU_REGISTER, Recompiler_RegisterOffset(REGISTER_ZERO), 0);
}

/* rd = rs (operation) rt, inverted for NOR. */
static void Recompiler_EmitOperation(X86Code *code, X86Operation operation, s32 inverted,
                                     const DecodedInstruction *instruction) {
    if (instruction->rd == REGISTER_ZERO) {
        return;
    }
    Recompiler_LoadRegister(code, X86_RAX, instruction->rs);
    X86_OperateWithMemory(code, operation, X86_RAX, CPU_REGISTER, Recompiler_RegisterOffset(instruction->rt));
    if (inverted) {
        X86_Not(code, X86_RAX);
    }
    Recompiler_StoreRegister(code, instruction->rd, X86_RAX);
}

/* rt = rs (operation) the instruction's constant. */
static void Recompiler_EmitConstantOperation(X86Code *code, X86Operation operation,
                                             const DecodedInstruction *instruction) {
    if (instruction->rt == REGISTER_ZERO) {
        return;
    }
    Recompiler_LoadRegister(code, X86_RAX, instruction->rs);
    X86_OperateWithConstant(code, operation, X86_RAX, (s32)instruction->value);
    Recompiler_StoreRegister(code, instruction->rt, X86_RAX);
}

/*
 * ADD, SUB and ADDI, whose signed overflow raises an exception the game
 * never handles: on overflow the interpreter runs the instruction again,
 * and stops the port.
 */
static void Recompiler_EmitTrapping(X86Code *code, u32 address, const DecodedInstruction *instruction) {
    s32 with_constant = instruction->operation == OPERATION_ADDI;
    u32 destination = with_constant ? instruction->rt : instruction->rd;
    X86Jump overflow;
    X86Jump done;

    Recompiler_LoadRegister(code, X86_RAX, instruction->rs);
    if (with_constant) {
        X86_OperateWithConstant(code, X86_ADD, X86_RAX, (s32)instruction->value);
    } else {
        X86_OperateWithMemory(code, instruction->operation == OPERATION_ADD ? X86_ADD : X86_SUB, X86_RAX,
                              CPU_REGISTER, Recompiler_RegisterOffset(instruction->rt));
    }
    overflow = X86_JumpIf(code, X86_OVERFLOW);
    Recompiler_StoreRegister(code, destination, X86_RAX);
    done = X86_Jump(code);
    X86_Land(code, overflow);
    Recompiler_EmitInterpret(code, address, instruction);
    X86_Land(code, done);
}

/*
 * A move, an ADDU of a register and register 0, as the game's compiler
 * writes one: from a register with a record (precision.h) it goes the slow
 * way, where the interpreter carries the record over to rd; from any other
 * it leaves rd with none, as the interpreter does.
 */
static void Recompiler_EmitMove(X86Code *code, u32 address, const DecodedInstruction *instruction) {
    X86Jump with_record;
    X86Jump done;

    if (instruction->rd == REGISTER_ZERO) {
        return;
    }
    X86_OperateMemoryWithConstant(code, X86_CMP, CPU_REGISTER, Recompiler_RecordValidOffset(instruction->rs), FALSE);
    with_record = X86_JumpIf(code, X86_NOT_EQUAL);
    Recompiler_LoadRegister(code, X86_RAX, instruction->rs);
    Recompiler_StoreRegister(code, instruction->rd, X86_RAX);
    X86_StoreConstant(code, CPU_REGISTER, Recompiler_RecordValidOffset(instruction->rd), FALSE);
    done = X86_Jump(code);
    X86_Land(code, with_record);
    Recompiler_EmitInterpret(code, address, instruction);
    X86_Land(code, done);
}

/* SLT, SLTU, SLTI and SLTIU: 1 if rs is less than rt or the constant, signed or not as `less` compares, else 0. */
static void Recompiler_EmitSetIfLess(X86Code *code, X86Condition less, const DecodedInstruction *instruction) {
    s32 with_constant = instruction->operation == OPERATION_SLTI || instruction->operation == OPERATION_SLTIU;
    u32 destination = with_constant ? instruction->rt : instruction->rd;

    if (destination == REGISTER_ZERO) {
        return;
    }
    Recompiler_LoadRegister(code, X86_RAX, instruction->rs);
    if (with_constant) {
        X86_OperateWithConstant(code, X86_CMP, X86_RAX, (s32)instruction->value);
    } else {
        X86_OperateWithMemory(code, X86_CMP, X86_RAX, CPU_REGISTER, Recompiler_RegisterOffset(instruction->rt));
    }
    X86_SetIf(code, less, X86_RAX);
    Recompiler_StoreRegister(code, destination, X86_RAX);
}

/* SLL, SRL and SRA: rd = rt shifted by the instruction's amount. */
static void Recompiler_EmitShift(X86Code *code, X86Shift shift, const DecodedInstruction *instruction) {
    if (instruction->rd == REGISTER_ZERO) {
        return;
    }
    Recompiler_LoadRegister(code, X86_RAX, instruction->rt);
    if (instruction->value != 0) {
        X86_Shift(code, shift, X86_RAX, instruction->value);
    }
    Recompiler_StoreRegister(code, instruction->rd, X86_RAX);
}

/* SLLV, SRLV and SRAV: rd = rt shifted by rs's low five bits, which is all x86 takes of cl for 32 bits. */
static void Recompiler_EmitVariableShift(X86Code *code, X86Shift shift, const DecodedInstruction *instruction) {
    if (instruction->rd == REGISTER_ZERO) {
        return;
    }
    Recompiler_LoadRegister(code, X86_RCX, instruction->rs);
    Recompiler_LoadRegister(code, X86_RAX, instruction->rt);
    X86_ShiftByCl(code, shift, X86_RAX);
    Recompiler_StoreRegister(code, instruction->rd, X86_RAX);
}

/* MULT and MULTU: the 64-bit product of rs and rt, its low word in LO and its high word in HI. */
static void Recompiler_EmitMultiply(X86Code *code, s32 is_signed, const DecodedInstruction *instruction) {
    if (is_signed) {
        X86_LoadSigned64(code, X86_RAX, CPU_REGISTER, Recompiler_RegisterOffset(instruction->rs));
        X86_LoadSigned64(code, X86_RCX, CPU_REGISTER, Recompiler_RegisterOffset(instruction->rt));
    } else {
        Recompiler_LoadRegister(code, X86_RAX, instruction->rs);
        Recompiler_LoadRegister(code, X86_RCX, instruction->rt);
    }
    X86_Multiply64(code, X86_RAX, X86_RCX);
    X86_Store(code, CPU_REGISTER, LO_OFFSET, X86_RAX);
    X86_Shift64(code, X86_SHR, X86_RAX, 32);
    X86_Store(code, CPU_REGISTER, HI_OFFSET, X86_RAX);
}

static void Recompiler_EmitMoveFrom(X86Code *code, s32 offset, const DecodedInstruction *instruction) {
    if (instruction->rd == REGISTER_ZERO) {
        return;
    }
    X86_Load(code, X86_RAX, CPU_REGISTER, offset);
    Recompiler_StoreRegister(code, instruction->rd, X86_RAX);
}

static void Recompiler_EmitMoveTo(X86Code *code, s32 offset, const DecodedInstruction *instruction) {
    Recompiler_LoadRegister(code, X86_RAX, instruction->rs);
    X86_Store(code, CPU_REGISTER, offset, X86_RAX);
}

static void Recompiler_AddSlowJump(SlowPath *slow, X86Jump jump) {
    slow->jumps[slow->count++] = jump;
}

/* How many bytes a load or store reaches. */
static u32 Recompiler_AccessSize(Operation operation) {
    switch (operation) {
    case OPERATION_LB:
    case OPERATION_LBU:
    case OPERATION_SB:
        return sizeof(u8);
    case OPERATION_LH:
    case OPERATION_LHU:
    case OPERATION_SH:
        return sizeof(u16);
    default:
        return sizeof(u32);
    }
}

/*
 * Works out a load's or store's address into rcx, which with RAM and the
 * scratchpad at their own addresses is also the host's address. Anywhere
 * else, or at an address that isn't a multiple of the access's size, it
 * goes the slow way. For the scratchpad and RAM, rax is left with the
 * address's place among the words Precision_WordsKept has a bit for, in
 * bytes: RAM's from 0, then the scratchpad's.
 */
static void Recompiler_EmitAddress(X86Code *code, const DecodedInstruction *instruction, SlowPath *slow) {
    u32 size = Recompiler_AccessSize(instruction->operation);
    X86Jump not_scratchpad;
    X86Jump in_memory;

    Recompiler_LoadRegister(code, X86_RCX, instruction->rs);
    if (instruction->value != 0) {
        X86_OperateWithConstant(code, X86_ADD, X86_RCX, (s32)instruction->value);
    }
    X86_Move(code, X86_RAX, X86_RCX);
    X86_OperateWithConstant(code, X86_SUB, X86_RAX, SCRATCHPAD_ADDRESS);
    X86_OperateWithConstant(code, X86_CMP, X86_RAX, SCRATCHPAD_SIZE);
    not_scratchpad = X86_JumpIf(code, X86_ABOVE_OR_EQUAL);
    X86_OperateWithConstant(code, X86_ADD, X86_RAX, RAM_SIZE);
    in_memory = X86_Jump(code);

    X86_Land(code, not_scratchpad);
    X86_Move(code, X86_RAX, X86_RCX);
    X86_OperateWithConstant(code, X86_SUB, X86_RAX, (s32)RAM_ADDRESS);
    X86_OperateWithConstant(code, X86_CMP, X86_RAX, RAM_SIZE);
    Recompiler_AddSlowJump(slow, X86_JumpIf(code, X86_ABOVE_OR_EQUAL));

    X86_Land(code, in_memory);
    if (size > 1) {
        X86_TestLowByte(code, X86_RCX, size - 1);
        Recompiler_AddSlowJump(slow, X86_JumpIf(code, X86_NOT_EQUAL));
    }
}

/*
 * Goes the slow way if a record (precision.h) has ever been kept beside the
 * word loaded: if its bit among Precision_WordsKept's, at the place in rax,
 * is set. The interpreter then loads the word again, with its record. rdx,
 * holding the word loaded, is kept.
 */
static void Recompiler_EmitNoRecordCheck(X86Code *code, SlowPath *slow) {
    X86_Shift(code, X86_SHR, X86_RAX, WORD_SHIFT);
    X86_Move(code, X86_RCX, X86_RAX);
    X86_OperateWithConstant(code, X86_AND, X86_RCX, BITS_PER_BYTE - 1);
    X86_Shift(code, X86_SHR, X86_RAX, BYTE_SHIFT);
    X86_LoadConstant64(code, X86_R8, (uintptr_t)Precision_WordsKept());
    X86_Add64(code, X86_R8, X86_RAX);
    X86_LoadByte(code, X86_R8, X86_R8, 0);
    X86_ShiftByCl(code, X86_SHR, X86_R8);
    X86_TestLowByte(code, X86_R8, 1);
    Recompiler_AddSlowJump(slow, X86_JumpIf(code, X86_NOT_EQUAL));
}

/* Ends a load or store: the fast way jumps past the slow way, which the checks jump to. */
static void Recompiler_EmitSlowPath(X86Code *code, u32 address, const DecodedInstruction *instruction,
                                    const SlowPath *slow) {
    X86Jump done = X86_Jump(code);
    u32 i;

    for (i = 0; i < slow->count; i++) {
        X86_Land(code, slow->jumps[i]);
    }
    Recompiler_EmitInterpret(code, address, instruction);
    X86_Land(code, done);
}

/*
 * LB, LBU, LH, LHU and LW. A word loaded with no record beside it leaves
 * rt with none either. Nothing is written before the checks pass, so that
 * the slow way finds rs as it was.
 */
static void Recompiler_EmitLoad(X86Code *code, u32 address, const DecodedInstruction *instruction) {
    SlowPath slow = {0};

    Recompiler_EmitAddress(code, instruction, &slow);
    switch (instruction->operation) {
    case OPERATION_LB:
        X86_LoadSignedByte(code, X86_RDX, X86_RCX, 0);
        break;
    case OPERATION_LBU:
        X86_LoadByte(code, X86_RDX, X86_RCX, 0);
        break;
    case OPERATION_LH:
        X86_LoadSignedHalf(code, X86_RDX, X86_RCX, 0);
        break;
    case OPERATION_LHU:
        X86_LoadHalf(code, X86_RDX, X86_RCX, 0);
        break;
    case OPERATION_LW:
        X86_Load(code, X86_RDX, X86_RCX, 0);
        Recompiler_EmitNoRecordCheck(code, &slow);
        X86_StoreConstant(code, CPU_REGISTER, Recompiler_RecordValidOffset(instruction->rt), FALSE);
        break;
    }
    Recompiler_StoreRegister(code, instruction->rt, X86_RDX);
    Recompiler_EmitSlowPath(code, address, instruction, &slow);
}

/* SB, SH and SW. A register with a record to keep beside the word stored goes the slow way, which keeps it. */
static void Recompiler_EmitStore(X86Code *code, u32 address, const DecodedInstruction *instruction) {
    SlowPath slow = {0};

    Recompiler_EmitAddress(code, instruction, &slow);
    if (instruction->operation == OPERATION_SW) {
        X86_OperateMemoryWithConstant(code, X86_CMP, CPU_REGISTER, Recompiler_RecordValidOffset(instruction->rt),
                                      FALSE);
        Recompiler_AddSlowJump(&slow, X86_JumpIf(code, X86_NOT_EQUAL));
    }
    Recompiler_LoadRegister(code, X86_RDX, instruction->rt);
    switch (instruction->operation) {
    case OPERATION_SB:
        X86_StoreByte(code, X86_RCX, 0, X86_RDX);
        break;
    case OPERATION_SH:
        X86_StoreHalf(code, X86_RCX, 0, X86_RDX);
        break;
    case OPERATION_SW:
        X86_Store(code, X86_RCX, 0, X86_RDX);
        break;
    }
    Recompiler_EmitSlowPath(code, address, instruction, &slow);
}

/* An instruction other than a jump or branch. */
static void Recompiler_EmitInstruction(X86Code *code, u32 address, const DecodedInstruction *instruction) {
    switch (instruction->operation) {
    case OPERATION_SLL:
        Recompiler_EmitShift(code, X86_SHL, instruction);
        break;
    case OPERATION_SRL:
        Recompiler_EmitShift(code, X86_SHR, instruction);
        break;
    case OPERATION_SRA:
        Recompiler_EmitShift(code, X86_SAR, instruction);
        break;
    case OPERATION_SLLV:
        Recompiler_EmitVariableShift(code, X86_SHL, instruction);
        break;
    case OPERATION_SRLV:
        Recompiler_EmitVariableShift(code, X86_SHR, instruction);
        break;
    case OPERATION_SRAV:
        Recompiler_EmitVariableShift(code, X86_SAR, instruction);
        break;
    case OPERATION_MFHI:
        Recompiler_EmitMoveFrom(code, HI_OFFSET, instruction);
        break;
    case OPERATION_MTHI:
        Recompiler_EmitMoveTo(code, HI_OFFSET, instruction);
        break;
    case OPERATION_MFLO:
        Recompiler_EmitMoveFrom(code, LO_OFFSET, instruction);
        break;
    case OPERATION_MTLO:
        Recompiler_EmitMoveTo(code, LO_OFFSET, instruction);
        break;
    case OPERATION_MULT:
        Recompiler_EmitMultiply(code, TRUE, instruction);
        break;
    case OPERATION_MULTU:
        Recompiler_EmitMultiply(code, FALSE, instruction);
        break;
    case OPERATION_ADD:
    case OPERATION_SUB:
    case OPERATION_ADDI:
        Recompiler_EmitTrapping(code, address, instruction);
        break;
    case OPERATION_ADDU:
        if (instruction->rt == REGISTER_ZERO) {
            Recompiler_EmitMove(code, address, instruction);
        } else {
            Recompiler_EmitOperation(code, X86_ADD, FALSE, instruction);
        }
        break;
    case OPERATION_SUBU:
        Recompiler_EmitOperation(code, X86_SUB, FALSE, instruction);
        break;
    case OPERATION_AND:
        Recompiler_EmitOperation(code, X86_AND, FALSE, instruction);
        break;
    case OPERATION_OR:
        Recompiler_EmitOperation(code, X86_OR, FALSE, instruction);
        break;
    case OPERATION_XOR:
        Recompiler_EmitOperation(code, X86_XOR, FALSE, instruction);
        break;
    case OPERATION_NOR:
        Recompiler_EmitOperation(code, X86_OR, TRUE, instruction);
        break;
    case OPERATION_SLT:
    case OPERATION_SLTI:
        Recompiler_EmitSetIfLess(code, X86_LESS, instruction);
        break;
    case OPERATION_SLTU:
    case OPERATION_SLTIU:
        Recompiler_EmitSetIfLess(code, X86_BELOW, instruction);
        break;
    case OPERATION_ADDIU:
        Recompiler_EmitConstantOperation(code, X86_ADD, instruction);
        break;
    case OPERATION_ANDI:
        Recompiler_EmitConstantOperation(code, X86_AND, instruction);
        break;
    case OPERATION_ORI:
        Recompiler_EmitConstantOperation(code, X86_OR, instruction);
        break;
    case OPERATION_XORI:
        Recompiler_EmitConstantOperation(code, X86_XOR, instruction);
        break;
    case OPERATION_LUI:
        if (instruction->rt != REGISTER_ZERO) {
            X86_StoreConstant(code, CPU_REGISTER, Recompiler_RegisterOffset(instruction->rt), instruction->value);
        }
        break;
    case OPERATION_LB:
    case OPERATION_LBU:
    case OPERATION_LH:
    case OPERATION_LHU:
    case OPERATION_LW:
        Recompiler_EmitLoad(code, address, instruction);
        break;
    case OPERATION_SB:
    case OPERATION_SH:
    case OPERATION_SW:
        Recompiler_EmitStore(code, address, instruction);
        break;
    default:
        Recompiler_EmitInterpret(code, address, instruction);
        break;
    }
}

/* The address after a jump's or branch's delay slot: where a branch not taken goes on to, and a call returns to. */
static u32 Recompiler_AfterDelaySlot(u32 address) {
    return address + 2 * INSTRUCTION_SIZE;
}

/* A call's link: the register given the address it returns to. */
static void Recompiler_EmitLink(X86Code *code, u32 number, u32 address) {
    if (number != REGISTER_ZERO) {
        X86_StoreConstant(code, CPU_REGISTER, Recompiler_RegisterOffset(number), Recompiler_AfterDelaySlot(address));
    }
}

/* The branch's target if the flags meet the condition, else the instruction after its delay slot. */
static void Recompiler_EmitBranchIf(X86Code *code, X86Condition condition, u32 address,
                                    const DecodedInstruction *instruction) {
    X86_LoadConstant(code, TARGET_REGISTER, Recompiler_AfterDelaySlot(address));
    X86_LoadConstant(code, X86_RCX, instruction->value);
    X86_MoveIf(code, condition, TARGET_REGISTER, X86_RCX);
}

static void Recompiler_EmitCompareWithZero(X86Code *code, u32 number) {
    X86_OperateMemoryWithConstant(code, X86_CMP, CPU_REGISTER, Recompiler_RegisterOffset(number), 0);
}

/*
 * Works out where a jump or branch goes, into TARGET_REGISTER, and writes
 * its link, before its delay slot runs: the delay slot may change the
 * registers it reads.
 */
static void Recompiler_EmitJumpOrBranch(X86Code *code, u32 address, const DecodedInstruction *instruction) {
    switch (instruction->operation) {
    case OPERATION_J:
        X86_LoadConstant(code, TARGET_REGISTER, instruction->value);
        break;
    case OPERATION_JAL:
        X86_LoadConstant(code, TARGET_REGISTER, instruction->value);
        Recompiler_EmitLink(code, REGISTER_RA, address);
        break;
    case OPERATION_JR:
        Recompiler_LoadRegister(code, TARGET_REGISTER, instruction->rs);
        break;
    case OPERATION_JALR:
        Recompiler_LoadRegister(code, TARGET_REGISTER, instruction->rs);
        Recompiler_EmitLink(code, instruction->rd, address);
        break;
    case OPERATION_BEQ:
    case OPERATION_BNE:
        Recompiler_LoadRegister(code, X86_RAX, instruction->rs);
        X86_OperateWithMemory(code, X86_CMP, X86_RAX, CPU_REGISTER, Recompiler_RegisterOffset(instruction->rt));
        Recompiler_EmitBranchIf(code, instruction->operation == OPERATION_BEQ ? X86_EQUAL : X86_NOT_EQUAL, address,
                                instruction);
        break;
    case OPERATION_BLEZ:
        Recompiler_EmitCompareWithZero(code, instruction->rs);
        Recompiler_EmitBranchIf(code, X86_LESS_OR_EQUAL, address, instruction);
        break;
    case OPERATION_BGTZ:
        Recompiler_EmitCompareWithZero(code, instruction->rs);
        Recompiler_EmitBranchIf(code, X86_GREATER, address, instruction);
        break;
    case OPERATION_BLTZ:
    case OPERATION_BLTZAL:
        Recompiler_EmitCompareWithZero(code, instruction->rs);
        Recompiler_EmitBranchIf(code, X86_LESS, address, instruction);
        break;
    case OPERATION_BGEZ:
    case OPERATION_BGEZAL:
        Recompiler_EmitCompareWithZero(code, instruction->rs);
        Recompiler_EmitBranchIf(code, X86_GREATER_OR_EQUAL, address, instruction);
        break;
    }
    if (instruction->operation == OPERATION_BLTZAL || instruction->operation == OPERATION_BGEZAL) {
        Recompiler_EmitLink(code, REGISTER_RA, address);
    }
}

/* A block's start: rbx and r12 kept for the caller, the stack aligned for calls, and the Cpu in rbx. */
static void Recompiler_EmitEntry(X86Code *code) {
    X86_Push(code, CPU_REGISTER);
    X86_Push(code, TARGET_REGISTER);
    X86_GrowStack(code, FRAME_SIZE);
    X86_Move64(code, CPU_REGISTER, X86_ARGUMENT_0);
}

/* A block's end: pc and next_pc for where it goes on to, from TARGET_REGISTER, and back to the caller. */
static void Recompiler_EmitExit(X86Code *code) {
    X86_Store(code, CPU_REGISTER, PC_OFFSET, TARGET_REGISTER);
    X86_OperateWithConstant(code, X86_ADD, TARGET_REGISTER, INSTRUCTION_SIZE);
    X86_Store(code, CPU_REGISTER, NEXT_PC_OFFSET, TARGET_REGISTER);
    X86_ShrinkStack(code, FRAME_SIZE);
    X86_Pop(code, TARGET_REGISTER);
    X86_Pop(code, CPU_REGISTER);
    X86_Return(code);
}

static u32 Recompiler_InstructionAddress(const CodeBlock *block, u32 index) {
    return block->address + index * INSTRUCTION_SIZE;
}

/* A block that ends with a jump or branch has it just before its last instruction, the delay slot. */
static void Recompiler_EmitBlock(X86Code *code, const CodeBlock *block) {
    s32 ends_with_jump = block->length >= 2
                      && Operation_HasDelaySlot(block->instructions[block->length - 2].operation);
    u32 straight = ends_with_jump ? block->length - 2 : block->length;
    u32 i;

    Recompiler_EmitEntry(code);
    for (i = 0; i < straight; i++) {
        Recompiler_EmitInstruction(code, Recompiler_InstructionAddress(block, i), &block->instructions[i]);
    }
    if (ends_with_jump) {
        Recompiler_EmitJumpOrBranch(code, Recompiler_InstructionAddress(block, straight),
                                    &block->instructions[straight]);
        Recompiler_EmitInstruction(code, Recompiler_InstructionAddress(block, straight + 1),
                                   &block->instructions[straight + 1]);
    } else {
        X86_LoadConstant(code, TARGET_REGISTER, Recompiler_InstructionAddress(block, straight));
    }
    Recompiler_EmitExit(code);
}

static u32 Recompiler_AlignUp(u32 value, u32 alignment) {
    return (value + alignment - 1) / alignment * alignment;
}

RecompiledCode Recompiler_Compile(const CodeBlock *block) {
    u32 most_bytes = MOST_BYTES_PER_BLOCK + block->length * MOST_BYTES_PER_INSTRUCTION;
    X86Code code;
    u8 *start;

    if (Operation_HasDelaySlot(block->instructions[block->length - 1].operation)) {
        return NULL;
    }
    if (gCodeRoom == NULL) {
        gCodeRoom = Platform_AllocateCode(CODE_ROOM_SIZE);
    }
    if (gCodeUsed + most_bytes > CODE_ROOM_SIZE) {
        CodeBlocks_ForgetAll();
        gCodeUsed = 0;
    }
    start = gCodeRoom + gCodeUsed;
    code.next = start;
    code.end = start + most_bytes;
    Recompiler_EmitBlock(&code, block);
    gCodeUsed = Recompiler_AlignUp(code.next - gCodeRoom, CODE_ALIGNMENT);
    return (RecompiledCode)(void *)start;
}
