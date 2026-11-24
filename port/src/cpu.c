/*
 * An interpreter for the R3000A, the PS1's CPU, covering the instructions
 * the game's own code uses, with the GTE's run by gte.c.
 *
 * Loads take effect at once. On the R3000A a loaded value reaches its
 * register one instruction late, but the game's compiler and assembler never
 * put an instruction that reads that register right after the load, so only
 * hand-written code could tell the difference, and the little the port runs
 * (Sony's startup code) doesn't depend on it.
 */
#include "cpu.h"

#include <limits.h>

#include "gte.h"
#include "io.h"
#include "memory.h"
#include "native.h"
#include "port.h"
#include "precision.h"

/* A jump's target replaces the low 28 bits of the address of its delay slot. */
#define JUMP_REGION_MASK 0xF0000000
/*
 * How many instructions run between looks at the clock (Port_Poll): often
 * enough that an interrupt, or the monitor's next picture, is late by
 * microseconds at most.
 */
#define INSTRUCTIONS_PER_POLL 1024

/* The top six bits of an instruction. */
enum {
    OPCODE_SPECIAL = 0x00,
    OPCODE_REGIMM = 0x01,
    OPCODE_J = 0x02,
    OPCODE_JAL = 0x03,
    OPCODE_BEQ = 0x04,
    OPCODE_BNE = 0x05,
    OPCODE_BLEZ = 0x06,
    OPCODE_BGTZ = 0x07,
    OPCODE_ADDI = 0x08,
    OPCODE_ADDIU = 0x09,
    OPCODE_SLTI = 0x0A,
    OPCODE_SLTIU = 0x0B,
    OPCODE_ANDI = 0x0C,
    OPCODE_ORI = 0x0D,
    OPCODE_XORI = 0x0E,
    OPCODE_LUI = 0x0F,
    OPCODE_COP0 = 0x10,
    OPCODE_COP2 = 0x12,
    OPCODE_LB = 0x20,
    OPCODE_LH = 0x21,
    OPCODE_LWL = 0x22,
    OPCODE_LW = 0x23,
    OPCODE_LBU = 0x24,
    OPCODE_LHU = 0x25,
    OPCODE_LWR = 0x26,
    OPCODE_SB = 0x28,
    OPCODE_SH = 0x29,
    OPCODE_SWL = 0x2A,
    OPCODE_SW = 0x2B,
    OPCODE_SWR = 0x2E,
    OPCODE_LWC2 = 0x32,
    OPCODE_SWC2 = 0x3A
};

/* The low six bits of an OPCODE_SPECIAL instruction. */
enum {
    FUNCTION_SLL = 0x00,
    FUNCTION_SRL = 0x02,
    FUNCTION_SRA = 0x03,
    FUNCTION_SLLV = 0x04,
    FUNCTION_SRLV = 0x06,
    FUNCTION_SRAV = 0x07,
    FUNCTION_JR = 0x08,
    FUNCTION_JALR = 0x09,
    FUNCTION_SYSCALL = 0x0C,
    FUNCTION_BREAK = 0x0D,
    FUNCTION_MFHI = 0x10,
    FUNCTION_MTHI = 0x11,
    FUNCTION_MFLO = 0x12,
    FUNCTION_MTLO = 0x13,
    FUNCTION_MULT = 0x18,
    FUNCTION_MULTU = 0x19,
    FUNCTION_DIV = 0x1A,
    FUNCTION_DIVU = 0x1B,
    FUNCTION_ADD = 0x20,
    FUNCTION_ADDU = 0x21,
    FUNCTION_SUB = 0x22,
    FUNCTION_SUBU = 0x23,
    FUNCTION_AND = 0x24,
    FUNCTION_OR = 0x25,
    FUNCTION_XOR = 0x26,
    FUNCTION_NOR = 0x27,
    FUNCTION_SLT = 0x2A,
    FUNCTION_SLTU = 0x2B
};

/* An OPCODE_COP2 instruction: a GTE command in its low 25 bits if bit 25 is set, else a move named by rs. */
/* Coprocessor 0's status register, and the moves to and from it, by an instruction's rs. */
#define COP0_STATUS 12
#define COP0_MFC0 0
#define COP0_MTC0 4

#define COP2_COMMAND 0x2000000
#define COP2_COMMAND_FIELDS 0x1FFFFFF
enum {
    COP2_MFC2 = 0x0,
    COP2_CFC2 = 0x2,
    COP2_MTC2 = 0x4,
    COP2_CTC2 = 0x6
};

/* The rt field of an OPCODE_REGIMM instruction. */
enum {
    REGIMM_BLTZ = 0x00,
    REGIMM_BGEZ = 0x01,
    REGIMM_BLTZAL = 0x10,
    REGIMM_BGEZAL = 0x11
};

Cpu *gCpu;

static u32 Instruction_Opcode(u32 instruction) {
    return instruction >> 26;
}

static u32 Instruction_Rs(u32 instruction) {
    return (instruction >> 21) & 0x1F;
}

static u32 Instruction_Rt(u32 instruction) {
    return (instruction >> 16) & 0x1F;
}

static u32 Instruction_Rd(u32 instruction) {
    return (instruction >> 11) & 0x1F;
}

static u32 Instruction_ShiftAmount(u32 instruction) {
    return (instruction >> 6) & 0x1F;
}

static u32 Instruction_Function(u32 instruction) {
    return instruction & 0x3F;
}

static s32 Instruction_SignedImmediate(u32 instruction) {
    return (s16)instruction;
}

static u32 Instruction_UnsignedImmediate(u32 instruction) {
    return instruction & 0xFFFF;
}

static u32 Instruction_JumpTarget(u32 instruction) {
    return instruction & 0x3FFFFFF;
}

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

/* Branches are relative to the delay slot, in instructions. */
static void Cpu_BranchIf(Cpu *cpu, s32 condition, u32 address, u32 instruction) {
    if (condition) {
        cpu->next_pc = address + INSTRUCTION_SIZE + Instruction_SignedImmediate(instruction) * INSTRUCTION_SIZE;
    }
}

/* Calls save the address after the delay slot. */
static u32 Cpu_ReturnAddress(u32 address) {
    return address + 2 * INSTRUCTION_SIZE;
}

static void Cpu_ExecuteSpecial(Cpu *cpu, u32 address, u32 instruction) {
    u32 *registers = cpu->registers;
    u32 rs = registers[Instruction_Rs(instruction)];
    u32 rt = registers[Instruction_Rt(instruction)];
    u32 *rd = &registers[Instruction_Rd(instruction)];
    u32 shift_amount = Instruction_ShiftAmount(instruction);
    u64 unsigned_product;
    s64 signed_product;

    switch (Instruction_Function(instruction)) {
    case FUNCTION_SLL:
        *rd = rt << shift_amount;
        break;
    case FUNCTION_SRL:
        *rd = rt >> shift_amount;
        break;
    case FUNCTION_SRA:
        *rd = (s32)rt >> shift_amount;
        break;
    case FUNCTION_SLLV:
        *rd = rt << (rs & 0x1F);
        break;
    case FUNCTION_SRLV:
        *rd = rt >> (rs & 0x1F);
        break;
    case FUNCTION_SRAV:
        *rd = (s32)rt >> (rs & 0x1F);
        break;
    case FUNCTION_JR:
        cpu->next_pc = rs;
        break;
    case FUNCTION_JALR:
        cpu->next_pc = rs;
        *rd = Cpu_ReturnAddress(address);
        break;
    case FUNCTION_SYSCALL:
        Port_Fatal("system call");
    case FUNCTION_BREAK:
        Port_Fatal("break instruction 0x%08X: the game stopped itself", instruction);
    case FUNCTION_MFHI:
        *rd = cpu->hi;
        break;
    case FUNCTION_MTHI:
        cpu->hi = rs;
        break;
    case FUNCTION_MFLO:
        *rd = cpu->lo;
        break;
    case FUNCTION_MTLO:
        cpu->lo = rs;
        break;
    case FUNCTION_MULT:
        signed_product = (s64)(s32)rs * (s32)rt;
        cpu->lo = (u32)signed_product;
        cpu->hi = (u32)(signed_product >> 32);
        break;
    case FUNCTION_MULTU:
        unsigned_product = (u64)rs * rt;
        cpu->lo = (u32)unsigned_product;
        cpu->hi = (u32)(unsigned_product >> 32);
        break;
    case FUNCTION_DIV:
        Cpu_DivideSigned(cpu, rs, rt);
        break;
    case FUNCTION_DIVU:
        Cpu_DivideUnsigned(cpu, rs, rt);
        break;
    case FUNCTION_ADD:
        *rd = Cpu_AddTrapping(rs, rt);
        break;
    case FUNCTION_ADDU:
        *rd = rs + rt;
        break;
    case FUNCTION_SUB:
        *rd = Cpu_SubtractTrapping(rs, rt);
        break;
    case FUNCTION_SUBU:
        *rd = rs - rt;
        break;
    case FUNCTION_AND:
        *rd = rs & rt;
        break;
    case FUNCTION_OR:
        *rd = rs | rt;
        break;
    case FUNCTION_XOR:
        *rd = rs ^ rt;
        break;
    case FUNCTION_NOR:
        *rd = ~(rs | rt);
        break;
    case FUNCTION_SLT:
        *rd = (s32)rs < (s32)rt;
        break;
    case FUNCTION_SLTU:
        *rd = rs < rt;
        break;
    default:
        Port_Fatal("unknown instruction 0x%08X", instruction);
    }
}

static void Cpu_ExecuteRegimm(Cpu *cpu, u32 address, u32 instruction) {
    s32 rs = cpu->registers[Instruction_Rs(instruction)];

    switch (Instruction_Rt(instruction)) {
    case REGIMM_BLTZ:
        Cpu_BranchIf(cpu, rs < 0, address, instruction);
        break;
    case REGIMM_BGEZ:
        Cpu_BranchIf(cpu, rs >= 0, address, instruction);
        break;
    case REGIMM_BLTZAL:
        cpu->registers[REGISTER_RA] = Cpu_ReturnAddress(address);
        Cpu_BranchIf(cpu, rs < 0, address, instruction);
        break;
    case REGIMM_BGEZAL:
        cpu->registers[REGISTER_RA] = Cpu_ReturnAddress(address);
        Cpu_BranchIf(cpu, rs >= 0, address, instruction);
        break;
    default:
        Port_Fatal("unknown instruction 0x%08X", instruction);
    }
}

/* A GTE command, or a move between a CPU register and one of the GTE's. */
static u32 gCop0Status;

static void Cpu_ExecuteCop2(Cpu *cpu, u32 instruction) {
    u32 *rt = &cpu->registers[Instruction_Rt(instruction)];
    PreciseVertex *precise = &cpu->precise[Instruction_Rt(instruction)];
    u32 gte_register = Instruction_Rd(instruction);

    if (instruction & COP2_COMMAND) {
        Gte_Execute(instruction & COP2_COMMAND_FIELDS);
        return;
    }
    switch (Instruction_Rs(instruction)) {
    case COP2_MFC2:
        *rt = Gte_ReadData(gte_register);
        Precision_Copy(precise, Gte_PreciseData(gte_register));
        break;
    case COP2_CFC2:
        *rt = Gte_ReadControl(gte_register);
        break;
    case COP2_MTC2:
        Gte_WriteData(gte_register, *rt, Precision_For(precise, *rt));
        break;
    case COP2_CTC2:
        Gte_WriteControl(gte_register, *rt);
        break;
    default:
        Port_Fatal("unknown instruction 0x%08X", instruction);
    }
}

/*
 * Coprocessor 0: only moves to and from its status register, which Sony's
 * InitGeom sets the bit that enables the GTE in. The port has no use for it.
 */
static void Cpu_ExecuteCop0(Cpu *cpu, u32 instruction) {
    u32 *rt = &cpu->registers[Instruction_Rt(instruction)];

    if (Instruction_Rd(instruction) != COP0_STATUS) {
        Port_Fatal("unknown coprocessor 0 register in 0x%08X", instruction);
    }
    switch (Instruction_Rs(instruction)) {
    case COP0_MFC0:
        *rt = gCop0Status;
        break;
    case COP0_MTC0:
        gCop0Status = *rt;
        break;
    default:
        Port_Fatal("unknown instruction 0x%08X", instruction);
    }
}

static void Cpu_Execute(Cpu *cpu, u32 address, u32 instruction) {
    u32 *registers = cpu->registers;
    u32 rs = registers[Instruction_Rs(instruction)];
    u32 *rt = &registers[Instruction_Rt(instruction)];
    s32 immediate = Instruction_SignedImmediate(instruction);
    u32 unsigned_immediate = Instruction_UnsignedImmediate(instruction);
    u32 memory_address = rs + immediate;

    switch (Instruction_Opcode(instruction)) {
    case OPCODE_SPECIAL:
        Cpu_ExecuteSpecial(cpu, address, instruction);
        break;
    case OPCODE_REGIMM:
        Cpu_ExecuteRegimm(cpu, address, instruction);
        break;
    case OPCODE_JAL:
        registers[REGISTER_RA] = Cpu_ReturnAddress(address);
        /* fallthrough */
    case OPCODE_J:
        cpu->next_pc = ((address + INSTRUCTION_SIZE) & JUMP_REGION_MASK)
                     | Instruction_JumpTarget(instruction) * INSTRUCTION_SIZE;
        break;
    case OPCODE_BEQ:
        Cpu_BranchIf(cpu, rs == *rt, address, instruction);
        break;
    case OPCODE_BNE:
        Cpu_BranchIf(cpu, rs != *rt, address, instruction);
        break;
    case OPCODE_BLEZ:
        Cpu_BranchIf(cpu, (s32)rs <= 0, address, instruction);
        break;
    case OPCODE_BGTZ:
        Cpu_BranchIf(cpu, (s32)rs > 0, address, instruction);
        break;
    case OPCODE_ADDI:
        *rt = Cpu_AddTrapping(rs, immediate);
        break;
    case OPCODE_ADDIU:
        *rt = rs + immediate;
        break;
    case OPCODE_SLTI:
        *rt = (s32)rs < immediate;
        break;
    case OPCODE_SLTIU:
        /* The immediate is sign-extended, then compared unsigned. */
        *rt = rs < (u32)immediate;
        break;
    case OPCODE_ANDI:
        *rt = rs & unsigned_immediate;
        break;
    case OPCODE_ORI:
        *rt = rs | unsigned_immediate;
        break;
    case OPCODE_XORI:
        *rt = rs ^ unsigned_immediate;
        break;
    case OPCODE_LUI:
        *rt = unsigned_immediate << 16;
        break;
    case OPCODE_COP0:
        Cpu_ExecuteCop0(cpu, instruction);
        break;
    case OPCODE_COP2:
        Cpu_ExecuteCop2(cpu, instruction);
        break;
    case OPCODE_LWC2:
        Cpu_LoadGteData(Instruction_Rt(instruction), memory_address);
        break;
    case OPCODE_SWC2:
        Cpu_Write32(memory_address, Gte_ReadData(Instruction_Rt(instruction)));
        Cpu_KeepPreciseInMemory(memory_address, Gte_PreciseData(Instruction_Rt(instruction)));
        break;
    case OPCODE_LB:
        *rt = (s8)Cpu_Read8(memory_address);
        break;
    case OPCODE_LH:
        *rt = (s16)Cpu_Read16(memory_address);
        break;
    case OPCODE_LWL:
        *rt = Cpu_LoadWordLeft(*rt, memory_address);
        break;
    case OPCODE_LW:
        *rt = Cpu_Read32(memory_address);
        Precision_Copy(&cpu->precise[Instruction_Rt(instruction)], Cpu_PreciseInMemory(memory_address));
        break;
    case OPCODE_LBU:
        *rt = Cpu_Read8(memory_address);
        break;
    case OPCODE_LHU:
        *rt = Cpu_Read16(memory_address);
        break;
    case OPCODE_LWR:
        *rt = Cpu_LoadWordRight(*rt, memory_address);
        break;
    case OPCODE_SB:
        Cpu_Write8(memory_address, *rt);
        break;
    case OPCODE_SH:
        Cpu_Write16(memory_address, *rt);
        break;
    case OPCODE_SWL:
        Cpu_StoreWordLeft(*rt, memory_address);
        break;
    case OPCODE_SW:
        Cpu_Write32(memory_address, *rt);
        Cpu_KeepPreciseInMemory(memory_address, Precision_For(&cpu->precise[Instruction_Rt(instruction)], *rt));
        break;
    case OPCODE_SWR:
        Cpu_StoreWordRight(*rt, memory_address);
        break;
    default:
        Port_Fatal("unknown instruction 0x%08X", instruction);
    }
}

/* Runs the instruction at pc. */
static void Cpu_Interpret(Cpu *cpu) {
    u32 address = cpu->pc;
    u32 delay_slot = cpu->next_pc;

    cpu->next_pc = delay_slot + INSTRUCTION_SIZE;
    Cpu_Execute(cpu, address, Cpu_Read32(address));
    cpu->pc = delay_slot;
    /* Register 0 reads as zero whatever was written to it. */
    cpu->registers[REGISTER_ZERO] = 0;
}

static void Cpu_Step(Cpu *cpu) {
    NativeFunction native = Native_Find(cpu->pc);

    if (native != NULL) {
        Native_Call(cpu, native);
        return;
    }
    Cpu_Interpret(cpu);
}

void Cpu_Run(Cpu *cpu, u32 stop_address) {
    u32 until_poll = INSTRUCTIONS_PER_POLL;

    while (cpu->pc != stop_address) {
        if (--until_poll == 0) {
            Port_Poll();
            until_poll = INSTRUCTIONS_PER_POLL;
        }
        Cpu_Step(cpu);
    }
}

void Cpu_RunReplaced(Cpu *cpu, u32 stop_address) {
    Cpu_Interpret(cpu);
    Cpu_Run(cpu, stop_address);
}
