/*
 * An interpreter for the R3000A, the PS1's CPU, covering the instructions
 * the game's own code uses, with the GTE's run by gte.c. It runs the code
 * as blocks decoded once (code_blocks.h), each as the recompiler compiled
 * it (recompiler.h) where it could.
 *
 * Loads take effect at once. On the R3000A a loaded value reaches its
 * register one instruction late, but the game's compiler and assembler never
 * put an instruction that reads that register right after the load, so only
 * hand-written code could tell the difference, and the little the port runs
 * (Sony's startup code) doesn't depend on it.
 */
#include "cpu.h"

#include <limits.h>

#include "code_blocks.h"
#include "gte.h"
#include "instruction.h"
#include "io.h"
#include "memory.h"
#include "native.h"
#include "port.h"
#include "precision.h"

/*
 * How many instructions run between looks at the clock (Port_Poll): often
 * enough that an interrupt, or the monitor's next picture, is late by
 * microseconds at most.
 */
#define INSTRUCTIONS_PER_POLL 1024

Cpu *gCpu;

/* Coprocessor 0's status register, which Sony's InitGeom sets the bit that enables the GTE in. The port has no use for it. */
static u32 gCop0Status;

static void Cpu_CheckAlignment(u32 address, u32 size) {
    if (address % size != 0) {
        Port_Fatal("unaligned %u-byte access at 0x%08X", size, address);
    }
}

static u32 Cpu_Read32(u32 address) {
    Cpu_CheckAlignment(address, sizeof(u32));
    if (Io_Contains(address)) {
        return Io_Read(address, sizeof(u32));
    }
    return *(u32 *)Memory_HostAddress(address);
}

static u16 Cpu_Read16(u32 address) {
    Cpu_CheckAlignment(address, sizeof(u16));
    if (Io_Contains(address)) {
        return Io_Read(address, sizeof(u16));
    }
    return *(u16 *)Memory_HostAddress(address);
}

static u8 Cpu_Read8(u32 address) {
    if (Io_Contains(address)) {
        return Io_Read(address, sizeof(u8));
    }
    return *(u8 *)Memory_HostAddress(address);
}

static void Cpu_Write32(u32 address, u32 value) {
    Cpu_CheckAlignment(address, sizeof(u32));
    if (Io_Contains(address)) {
        Io_Write(address, value, sizeof(u32));
        return;
    }
    *(u32 *)Memory_HostAddress(address) = value;
}

static void Cpu_Write16(u32 address, u16 value) {
    Cpu_CheckAlignment(address, sizeof(u16));
    if (Io_Contains(address)) {
        Io_Write(address, value, sizeof(u16));
        return;
    }
    *(u16 *)Memory_HostAddress(address) = value;
}

static void Cpu_Write8(u32 address, u8 value) {
    if (Io_Contains(address)) {
        Io_Write(address, value, sizeof(u8));
        return;
    }
    *(u8 *)Memory_HostAddress(address) = value;
}

/* The record kept beside a word of memory (see precision.h), if any; hardware registers have none. */
static const PreciseVertex *Cpu_PreciseInMemory(u32 address) {
    return Io_Contains(address) ? NULL : Precision_InMemory(Memory_HostAddress(address));
}

/*
 * Keeps a record beside a word of memory just stored, if there is one. One
 * already there for an older word needn't be forgotten: it isn't for the
 * word there now.
 */
static void Cpu_KeepPreciseInMemory(u32 address, const PreciseVertex *vertex) {
    if (vertex != NULL && !Io_Contains(address)) {
        Precision_SetInMemory(Memory_HostAddress(address), vertex);
    }
}

/*
 * A move from one register to another, an ADDU of a register and register
 * 0, as the game's compiler writes one: the record beside the word goes
 * with it, as it does with a load or a store. The game copies projected
 * positions between registers as it builds packets; a copy left without
 * its record was drawn at its whole pixel while the word it came from was
 * drawn where it really is, up to a pixel apart.
 */
static void Cpu_MoveRecord(Cpu *cpu, u32 to, u32 from) {
    if (to != REGISTER_ZERO && to != from) {
        Precision_Copy(&cpu->precise[to], Precision_For(&cpu->precise[from], cpu->registers[from]));
    }
}

/* lwc2: memory's words come with their records and where they are (Gte_LoadData); hardware registers', bare. */
static void Cpu_LoadGteData(u32 gte_register, u32 address) {
    if (Io_Contains(address)) {
        Gte_WriteData(gte_register, Cpu_Read32(address), NULL);
        return;
    }
    Cpu_CheckAlignment(address, sizeof(u32));
    Gte_LoadData(gte_register, Memory_HostAddress(address));
}

/*
 * The unaligned loads and stores. LWL fills a register's high bytes from
 * memory up to an address, LWR its low bytes from an address on; a pair of
 * them reads a word from anywhere. SWL and SWR are the stores.
 */
static u32 Cpu_LoadWordLeft(u32 old_value, u32 address) {
    u32 byte_shift = (address % 4) * 8;
    u32 word = Cpu_Read32(address & ~3);

    return (old_value & (0x00FFFFFF >> byte_shift)) | (word << (24 - byte_shift));
}

static u32 Cpu_LoadWordRight(u32 old_value, u32 address) {
    u32 byte_shift = (address % 4) * 8;
    u32 word = Cpu_Read32(address & ~3);

    return (old_value & (0xFFFFFF00 << (24 - byte_shift))) | (word >> byte_shift);
}

static void Cpu_StoreWordLeft(u32 value, u32 address) {
    u32 byte_shift = (address % 4) * 8;
    u32 word = Cpu_Read32(address & ~3);

    Cpu_Write32(address & ~3, (word & (0xFFFFFF00 << byte_shift)) | (value >> (24 - byte_shift)));
}

static void Cpu_StoreWordRight(u32 value, u32 address) {
    u32 byte_shift = (address % 4) * 8;
    u32 word = Cpu_Read32(address & ~3);

    Cpu_Write32(address & ~3, (word & (0x00FFFFFF >> (24 - byte_shift))) | (value << byte_shift));
}

/*
 * Which byte of its word an unaligned load or store is given when it moves
 * the whole word: LWL and SWL the word's last, LWR and SWR its first.
 */
#define WHOLE_WORD_LEFT 3
#define WHOLE_WORD_RIGHT 0

/*
 * Whether an unaligned load or store given `address` moves the whole word,
 * as LW or SW would, record and all. The game's compiler copies 4-byte
 * structs, such as screen positions, with these pairs, which suit any
 * address; Bola's strands shift each piece's projected end along a stack of
 * them, and the copies left without records were drawn at their whole
 * pixels, the pieces' joints stepped.
 */
static s32 Cpu_MovesWholeWord(u32 address, u32 whole_word_byte) {
    return address % 4 == whole_word_byte;
}

/* An unaligned load given `address`, which moves the whole word: the word's record goes with it. */
static void Cpu_LoadWholeWordRecord(Cpu *cpu, u32 number, u32 address, u32 whole_word_byte) {
    if (Cpu_MovesWholeWord(address, whole_word_byte)) {
        Precision_Copy(&cpu->precise[number], Cpu_PreciseInMemory(address & ~3));
    }
}

/* An unaligned store given `address`, which moves the whole word: the register's record goes with it. */
static void Cpu_StoreWholeWordRecord(Cpu *cpu, u32 number, u32 address, u32 whole_word_byte) {
    if (Cpu_MovesWholeWord(address, whole_word_byte)) {
        Cpu_KeepPreciseInMemory(address & ~3, Precision_For(&cpu->precise[number], cpu->registers[number]));
    }
}

/*
 * The R3000A's division never traps. Dividing by zero gives a quotient of -1
 * for a dividend that isn't negative and 1 for one that is, with the dividend
 * as the remainder; the one quotient that overflows, INT_MIN / -1, comes out
 * as INT_MIN with no remainder. The game's compiler adds its own checks
 * before every division, so these cases only happen when they also would
 * have stopped the original.
 */
static void Cpu_DivideSigned(Cpu *cpu, s32 dividend, s32 divisor) {
    if (divisor == 0) {
        cpu->lo = dividend < 0 ? 1 : -1;
        cpu->hi = dividend;
    } else if (dividend == INT_MIN && divisor == -1) {
        cpu->lo = INT_MIN;
        cpu->hi = 0;
    } else {
        cpu->lo = dividend / divisor;
        cpu->hi = dividend % divisor;
    }
}

static void Cpu_DivideUnsigned(Cpu *cpu, u32 dividend, u32 divisor) {
    if (divisor == 0) {
        cpu->lo = UINT_MAX;
        cpu->hi = dividend;
    } else {
        cpu->lo = dividend / divisor;
        cpu->hi = dividend % divisor;
    }
}

static void Cpu_MultiplySigned(Cpu *cpu, s32 left, s32 right) {
    s64 product = (s64)left * right;

    cpu->lo = (u32)product;
    cpu->hi = (u32)(product >> 32);
}

static void Cpu_MultiplyUnsigned(Cpu *cpu, u32 left, u32 right) {
    u64 product = (u64)left * right;

    cpu->lo = (u32)product;
    cpu->hi = (u32)(product >> 32);
}

/* ADD, ADDI and SUB raise an exception on signed overflow, which the game never handles. */
static u32 Cpu_AddTrapping(s32 left, s32 right) {
    s32 sum;

    if (__builtin_add_overflow(left, right, &sum)) {
        Port_Fatal("overflow in a trapping addition");
    }
    return sum;
}

static u32 Cpu_SubtractTrapping(s32 left, s32 right) {
    s32 difference;

    if (__builtin_sub_overflow(left, right, &difference)) {
        Port_Fatal("overflow in a trapping subtraction");
    }
    return difference;
}

void Cpu_JumpTo(Cpu *cpu, u32 address) {
    cpu->pc = address;
    cpu->next_pc = address + INSTRUCTION_SIZE;
}

/* A branch goes to its decoded target after its delay slot, if its condition holds. */
static void Cpu_BranchIf(Cpu *cpu, s32 condition, const DecodedInstruction *instruction) {
    if (condition) {
        cpu->next_pc = instruction->value;
    }
}

/* Calls save the address after the delay slot. */
static u32 Cpu_ReturnAddress(u32 address) {
    return address + 2 * INSTRUCTION_SIZE;
}

/* A move between a CPU register and one of the GTE's, which may carry a record of a projected position. */
static void Cpu_ExecuteGteMove(Cpu *cpu, const DecodedInstruction *instruction) {
    u32 *rt = &cpu->registers[instruction->rt];
    PreciseVertex *precise = &cpu->precise[instruction->rt];

    switch (instruction->operation) {
    case OPERATION_MFC2:
        *rt = Gte_ReadData(instruction->rd);
        Precision_Copy(precise, Gte_PreciseData(instruction->rd));
        break;
    case OPERATION_CFC2:
        *rt = Gte_ReadControl(instruction->rd);
        break;
    case OPERATION_MTC2:
        Gte_WriteData(instruction->rd, *rt, Precision_For(precise, *rt));
        break;
    case OPERATION_CTC2:
        Gte_WriteControl(instruction->rd, *rt);
        break;
    }
}

void Cpu_ExecuteInstruction(Cpu *cpu, u32 address, const DecodedInstruction *instruction) {
    u32 *registers = cpu->registers;
    u32 rs = registers[instruction->rs];
    u32 *rt = &registers[instruction->rt];
    u32 *rd = &registers[instruction->rd];
    u32 value = instruction->value;
    u32 memory_address = rs + value;

    switch (instruction->operation) {
    case OPERATION_SLL:
        *rd = *rt << value;
        break;
    case OPERATION_SRL:
        *rd = *rt >> value;
        break;
    case OPERATION_SRA:
        *rd = (s32)*rt >> value;
        break;
    case OPERATION_SLLV:
        *rd = *rt << (rs & 0x1F);
        break;
    case OPERATION_SRLV:
        *rd = *rt >> (rs & 0x1F);
        break;
    case OPERATION_SRAV:
        *rd = (s32)*rt >> (rs & 0x1F);
        break;
    case OPERATION_JR:
        cpu->next_pc = rs;
        break;
    case OPERATION_JALR:
        cpu->next_pc = rs;
        *rd = Cpu_ReturnAddress(address);
        break;
    case OPERATION_SYSCALL:
        Port_Fatal("system call");
    case OPERATION_BREAK:
        Port_Fatal("break instruction 0x%08X: the game stopped itself", instruction->word);
    case OPERATION_MFHI:
        *rd = cpu->hi;
        break;
    case OPERATION_MTHI:
        cpu->hi = rs;
        break;
    case OPERATION_MFLO:
        *rd = cpu->lo;
        break;
    case OPERATION_MTLO:
        cpu->lo = rs;
        break;
    case OPERATION_MULT:
        Cpu_MultiplySigned(cpu, rs, *rt);
        break;
    case OPERATION_MULTU:
        Cpu_MultiplyUnsigned(cpu, rs, *rt);
        break;
    case OPERATION_DIV:
        Cpu_DivideSigned(cpu, rs, *rt);
        break;
    case OPERATION_DIVU:
        Cpu_DivideUnsigned(cpu, rs, *rt);
        break;
    case OPERATION_ADD:
        *rd = Cpu_AddTrapping(rs, *rt);
        break;
    case OPERATION_ADDU:
        *rd = rs + *rt;
        if (instruction->rt == REGISTER_ZERO) {
            Cpu_MoveRecord(cpu, instruction->rd, instruction->rs);
        }
        break;
    case OPERATION_SUB:
        *rd = Cpu_SubtractTrapping(rs, *rt);
        break;
    case OPERATION_SUBU:
        *rd = rs - *rt;
        break;
    case OPERATION_AND:
        *rd = rs & *rt;
        break;
    case OPERATION_OR:
        *rd = rs | *rt;
        break;
    case OPERATION_XOR:
        *rd = rs ^ *rt;
        break;
    case OPERATION_NOR:
        *rd = ~(rs | *rt);
        break;
    case OPERATION_SLT:
        *rd = (s32)rs < (s32)*rt;
        break;
    case OPERATION_SLTU:
        *rd = rs < *rt;
        break;
    case OPERATION_BLTZ:
        Cpu_BranchIf(cpu, (s32)rs < 0, instruction);
        break;
    case OPERATION_BGEZ:
        Cpu_BranchIf(cpu, (s32)rs >= 0, instruction);
        break;
    case OPERATION_BLTZAL:
        registers[REGISTER_RA] = Cpu_ReturnAddress(address);
        Cpu_BranchIf(cpu, (s32)rs < 0, instruction);
        break;
    case OPERATION_BGEZAL:
        registers[REGISTER_RA] = Cpu_ReturnAddress(address);
        Cpu_BranchIf(cpu, (s32)rs >= 0, instruction);
        break;
    case OPERATION_JAL:
        registers[REGISTER_RA] = Cpu_ReturnAddress(address);
        cpu->next_pc = value;
        break;
    case OPERATION_J:
        cpu->next_pc = value;
        break;
    case OPERATION_BEQ:
        Cpu_BranchIf(cpu, rs == *rt, instruction);
        break;
    case OPERATION_BNE:
        Cpu_BranchIf(cpu, rs != *rt, instruction);
        break;
    case OPERATION_BLEZ:
        Cpu_BranchIf(cpu, (s32)rs <= 0, instruction);
        break;
    case OPERATION_BGTZ:
        Cpu_BranchIf(cpu, (s32)rs > 0, instruction);
        break;
    case OPERATION_ADDI:
        *rt = Cpu_AddTrapping(rs, value);
        break;
    case OPERATION_ADDIU:
        *rt = rs + value;
        break;
    case OPERATION_SLTI:
        *rt = (s32)rs < (s32)value;
        break;
    case OPERATION_SLTIU:
        /* The immediate is sign-extended, then compared unsigned. */
        *rt = rs < value;
        break;
    case OPERATION_ANDI:
        *rt = rs & value;
        break;
    case OPERATION_ORI:
        *rt = rs | value;
        break;
    case OPERATION_XORI:
        *rt = rs ^ value;
        break;
    case OPERATION_LUI:
        *rt = value;
        break;
    case OPERATION_MFC0_STATUS:
        *rt = gCop0Status;
        break;
    case OPERATION_MTC0_STATUS:
        gCop0Status = *rt;
        break;
    case OPERATION_GTE_COMMAND:
        Gte_Execute(value);
        break;
    case OPERATION_MFC2:
    case OPERATION_CFC2:
    case OPERATION_MTC2:
    case OPERATION_CTC2:
        Cpu_ExecuteGteMove(cpu, instruction);
        break;
    case OPERATION_LWC2:
        Cpu_LoadGteData(instruction->rt, memory_address);
        break;
    case OPERATION_SWC2:
        Cpu_Write32(memory_address, Gte_ReadData(instruction->rt));
        Cpu_KeepPreciseInMemory(memory_address, Gte_PreciseData(instruction->rt));
        break;
    case OPERATION_LB:
        *rt = (s8)Cpu_Read8(memory_address);
        break;
    case OPERATION_LH:
        *rt = (s16)Cpu_Read16(memory_address);
        break;
    case OPERATION_LWL:
        *rt = Cpu_LoadWordLeft(*rt, memory_address);
        Cpu_LoadWholeWordRecord(cpu, instruction->rt, memory_address, WHOLE_WORD_LEFT);
        break;
    case OPERATION_LW:
        *rt = Cpu_Read32(memory_address);
        Precision_Copy(&cpu->precise[instruction->rt], Cpu_PreciseInMemory(memory_address));
        break;
    case OPERATION_LBU:
        *rt = Cpu_Read8(memory_address);
        break;
    case OPERATION_LHU:
        *rt = Cpu_Read16(memory_address);
        break;
    case OPERATION_LWR:
        *rt = Cpu_LoadWordRight(*rt, memory_address);
        Cpu_LoadWholeWordRecord(cpu, instruction->rt, memory_address, WHOLE_WORD_RIGHT);
        break;
    case OPERATION_SB:
        Cpu_Write8(memory_address, *rt);
        break;
    case OPERATION_SH:
        Cpu_Write16(memory_address, *rt);
        break;
    case OPERATION_SWL:
        Cpu_StoreWordLeft(*rt, memory_address);
        Cpu_StoreWholeWordRecord(cpu, instruction->rt, memory_address, WHOLE_WORD_LEFT);
        break;
    case OPERATION_SW:
        Cpu_Write32(memory_address, *rt);
        Cpu_KeepPreciseInMemory(memory_address, Precision_For(&cpu->precise[instruction->rt], *rt));
        break;
    case OPERATION_SWR:
        Cpu_StoreWordRight(*rt, memory_address);
        Cpu_StoreWholeWordRecord(cpu, instruction->rt, memory_address, WHOLE_WORD_RIGHT);
        break;
    default:
        Port_Fatal("unknown instruction 0x%08X", instruction->word);
    }
}

/*
 * Each instruction runs as if on its own: pc is the one running, and
 * next_pc the one after it, which a jump or branch changes so that its
 * delay slot goes on to its target.
 */
u32 Cpu_InterpretBlock(Cpu *cpu, const CodeBlock *block) {
    u32 i;

    for (i = 0; i < block->length; i++) {
        u32 address = cpu->pc;
        u32 delay_slot = cpu->next_pc;

        cpu->next_pc = delay_slot + INSTRUCTION_SIZE;
        Cpu_ExecuteInstruction(cpu, address, &block->instructions[i]);
        cpu->pc = delay_slot;
        /* Register 0 reads as zero whatever was written to it. */
        cpu->registers[REGISTER_ZERO] = 0;
    }
    return block->length;
}

/* Runs a block's machine code, or interprets it if it has none. Returns how many instructions ran. */
static u32 Cpu_RunBlock(Cpu *cpu, const CodeBlock *block) {
    if (block->recompiled == NULL) {
        return Cpu_InterpretBlock(cpu, block);
    }
    block->recompiled(cpu);
    return block->length;
}

/*
 * Runs the block at pc, or the native function that replaces it, counted as
 * one instruction. Returns how many instructions that was.
 */
static u32 Cpu_Step(Cpu *cpu) {
    const CodeBlock *block = CodeBlocks_At(cpu->pc);
    NativeFunction native = block->starts_native ? Native_Find(cpu->pc) : NULL;

    if (native != NULL) {
        Native_Call(cpu, native);
        return 1;
    }
    return Cpu_RunBlock(cpu, block);
}

void Cpu_Run(Cpu *cpu, u32 stop_address) {
    s32 until_poll = INSTRUCTIONS_PER_POLL;

    while (cpu->pc != stop_address) {
        if (until_poll <= 0) {
            Port_Poll();
            until_poll = INSTRUCTIONS_PER_POLL;
        }
        until_poll -= Cpu_Step(cpu);
    }
}

void Cpu_RunReplaced(Cpu *cpu, u32 stop_address) {
    Cpu_RunBlock(cpu, CodeBlocks_At(cpu->pc));
    Cpu_Run(cpu, stop_address);
}
