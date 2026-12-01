/*
 * x86-64's encodings, as Intel's manual gives them, for the instructions
 * x86.h has. An instruction is an optional prefix or two, its opcode, and
 * for most a ModRM byte naming its operands: a register in the reg field,
 * and a register or memory in the rm field, or in place of the reg field a
 * number extending the opcode.
 */
#include "x86.h"

#include "port.h"

/* A register's number in a 3-bit field; registers from r8 on take a bit of the REX prefix for the fourth. */
#define FIELD_BITS 0x7
#define HIGH_REGISTER 8

/*
 * The REX prefix: on for 64-bit operands, and to reach r8 to r15 in either
 * field. An instruction on byte registers always takes one, so that
 * registers 4 to 7 are spl to dil rather than ah to bh.
 */
#define REX 0x40
#define REX_WIDE 0x08
#define REX_REG 0x04 /* the reg field's fourth bit */
#define REX_RM 0x01  /* the rm field's fourth bit, or the SIB byte's base's, or that of the register an opcode holds */

/* ModRM's mod field: a register operand, or memory at a base register and an 8 or 32-bit displacement. */
#define MOD_REGISTER 0xC0
#define MOD_DISPLACEMENT_8 0x40
#define MOD_DISPLACEMENT_32 0x80
#define REG_SHIFT 3
/* An rm of 4 (rsp or r12) means a SIB byte follows: this one has no index and the same base. */
#define RM_SIB 4
#define SIB_BASE_ONLY 0x24
/* The range of a signed byte, which displacements and constants take the short form for. */
#define SIGNED_BYTE_LEAST -128
#define SIGNED_BYTE_MOST 127

#define OPERAND_SIZE_16 0x66
#define TWO_BYTE_OPCODE 0x0F

enum {
    OPCODE_OPERATE_TO_RM = 0x01,       /* add r/m32, r32; each operation adds its number << REG_SHIFT */
    OPCODE_OPERATE_FROM_RM = 0x03,     /* add r32, r/m32; likewise */
    OPCODE_PUSH = 0x50,                /* push r64, the register in the opcode */
    OPCODE_POP = 0x58,                 /* pop r64, likewise */
    OPCODE_LOAD_SIGNED_64 = 0x63,      /* movsxd r64, r/m32 */
    OPCODE_OPERATE_CONSTANT_32 = 0x81, /* add r/m32, imm32; the operation in the reg field */
    OPCODE_OPERATE_CONSTANT_8 = 0x83,  /* add r/m32, imm8, sign-extended; likewise */
    OPCODE_STORE_BYTE = 0x88,          /* mov r/m8, r8 */
    OPCODE_STORE = 0x89,               /* mov r/m32, r32 */
    OPCODE_LOAD = 0x8B,                /* mov r32, r/m32 */
    OPCODE_LOAD_CONSTANT = 0xB8,       /* mov r32, imm32, the register in the opcode; with REX_WIDE, imm64 */
    OPCODE_SHIFT = 0xC1,               /* shl r/m32, imm8; the shift in the reg field */
    OPCODE_RETURN = 0xC3,              /* ret */
    OPCODE_STORE_CONSTANT = 0xC7,      /* mov r/m32, imm32 */
    OPCODE_SHIFT_BY_CL = 0xD3,         /* shl r/m32, cl; the shift in the reg field */
    OPCODE_JUMP = 0xE9,                /* jmp rel32 */
    OPCODE_TEST_BYTE = 0xF6,           /* test r/m8, imm8 */
    OPCODE_NOT = 0xF7,                 /* not r/m32 */
    OPCODE_CALL = 0xFF                 /* call r/m64 */
};

/* The second byte of the opcodes after TWO_BYTE_OPCODE. */
enum {
    OPCODE_MOVE_IF = 0x40,          /* cmovcc r32, r/m32; the condition added */
    OPCODE_JUMP_IF = 0x80,          /* jcc rel32; likewise */
    OPCODE_SET_IF = 0x90,           /* setcc r/m8; likewise */
    OPCODE_MULTIPLY = 0xAF,         /* imul r, r/m */
    OPCODE_LOAD_BYTE = 0xB6,        /* movzx r32, r/m8 */
    OPCODE_LOAD_HALF = 0xB7,        /* movzx r32, r/m16 */
    OPCODE_LOAD_SIGNED_BYTE = 0xBE, /* movsx r32, r/m8 */
    OPCODE_LOAD_SIGNED_HALF = 0xBF  /* movsx r32, r/m16 */
};

/* What the reg field holds for the opcodes that take a number there in place of a register. */
#define EXTENSION_STORE_CONSTANT 0
#define EXTENSION_TEST 0
#define EXTENSION_SET_IF 0
#define EXTENSION_NOT 2
#define EXTENSION_CALL 2

static void X86_Byte(X86Code *code, u32 byte) {
    if (code->next == code->end) {
        Port_Fatal("the recompiler ran out of room for a block's machine code");
    }
    *code->next++ = (u8)byte;
}

/* A 32-bit value, little-endian. */
static void X86_Word(X86Code *code, u32 word) {
    u32 i;

    for (i = 0; i < sizeof(word); i++) {
        X86_Byte(code, word >> (i * 8));
    }
}

static u32 X86_Field(u32 reg) {
    return reg & FIELD_BITS;
}

static s32 X86_FitsInByte(s32 value) {
    return value >= SIGNED_BYTE_LEAST && value <= SIGNED_BYTE_MOST;
}

/* The REX prefix an instruction needs, if any, for the registers in its reg and rm fields. */
static void X86_Prefix(X86Code *code, s32 wide, u32 reg, u32 rm, s32 byte_registers) {
    u32 rex = REX;

    if (wide) {
        rex |= REX_WIDE;
    }
    if (reg >= HIGH_REGISTER) {
        rex |= REX_REG;
    }
    if (rm >= HIGH_REGISTER) {
        rex |= REX_RM;
    }
    if (rex != REX || byte_registers) {
        X86_Byte(code, rex);
    }
}

static void X86_RegisterOperand(X86Code *code, u32 reg, u32 rm) {
    X86_Byte(code, MOD_REGISTER | X86_Field(reg) << REG_SHIFT | X86_Field(rm));
}

/*
 * Memory at a base register and a displacement, always given, even 0: with
 * none, an rm of 5 (rbp or r13) would mean an address relative to the
 * instruction instead.
 */
static void X86_MemoryOperand(X86Code *code, u32 reg, X86Register base, s32 displacement) {
    s32 short_displacement = X86_FitsInByte(displacement);

    X86_Byte(code, (short_displacement ? MOD_DISPLACEMENT_8 : MOD_DISPLACEMENT_32) | X86_Field(reg) << REG_SHIFT
                       | X86_Field(base));
    if (X86_Field(base) == RM_SIB) {
        X86_Byte(code, SIB_BASE_ONLY);
    }
    if (short_displacement) {
        X86_Byte(code, (u8)displacement);
    } else {
        X86_Word(code, displacement);
    }
}

void X86_Move(X86Code *code, X86Register to, X86Register from) {
    X86_Prefix(code, FALSE, from, to, FALSE);
    X86_Byte(code, OPCODE_STORE);
    X86_RegisterOperand(code, from, to);
}

void X86_Move64(X86Code *code, X86Register to, X86Register from) {
    X86_Prefix(code, TRUE, from, to, FALSE);
    X86_Byte(code, OPCODE_STORE);
    X86_RegisterOperand(code, from, to);
}

void X86_Load(X86Code *code, X86Register to, X86Register base, s32 displacement) {
    X86_Prefix(code, FALSE, to, base, FALSE);
    X86_Byte(code, OPCODE_LOAD);
    X86_MemoryOperand(code, to, base, displacement);
}

void X86_Store(X86Code *code, X86Register base, s32 displacement, X86Register from) {
    X86_Prefix(code, FALSE, from, base, FALSE);
    X86_Byte(code, OPCODE_STORE);
    X86_MemoryOperand(code, from, base, displacement);
}

void X86_StoreConstant(X86Code *code, X86Register base, s32 displacement, u32 value) {
    X86_Prefix(code, FALSE, 0, base, FALSE);
    X86_Byte(code, OPCODE_STORE_CONSTANT);
    X86_MemoryOperand(code, EXTENSION_STORE_CONSTANT, base, displacement);
    X86_Word(code, value);
}

void X86_LoadConstant(X86Code *code, X86Register to, u32 value) {
    X86_Prefix(code, FALSE, 0, to, FALSE);
    X86_Byte(code, OPCODE_LOAD_CONSTANT + X86_Field(to));
    X86_Word(code, value);
}

void X86_LoadConstant64(X86Code *code, X86Register to, u64 value) {
    X86_Prefix(code, TRUE, 0, to, FALSE);
    X86_Byte(code, OPCODE_LOAD_CONSTANT + X86_Field(to));
    X86_Word(code, (u32)value);
    X86_Word(code, (u32)(value >> 32));
}

/* An instruction of a two-byte opcode whose reg field is a register and whose rm field is memory. */
static void X86_TwoByteFromMemory(X86Code *code, u32 opcode, X86Register reg, X86Register base, s32 displacement) {
    X86_Prefix(code, FALSE, reg, base, FALSE);
    X86_Byte(code, TWO_BYTE_OPCODE);
    X86_Byte(code, opcode);
    X86_MemoryOperand(code, reg, base, displacement);
}

void X86_LoadByte(X86Code *code, X86Register to, X86Register base, s32 displacement) {
    X86_TwoByteFromMemory(code, OPCODE_LOAD_BYTE, to, base, displacement);
}

void X86_LoadSignedByte(X86Code *code, X86Register to, X86Register base, s32 displacement) {
    X86_TwoByteFromMemory(code, OPCODE_LOAD_SIGNED_BYTE, to, base, displacement);
}

void X86_LoadHalf(X86Code *code, X86Register to, X86Register base, s32 displacement) {
    X86_TwoByteFromMemory(code, OPCODE_LOAD_HALF, to, base, displacement);
}

void X86_LoadSignedHalf(X86Code *code, X86Register to, X86Register base, s32 displacement) {
    X86_TwoByteFromMemory(code, OPCODE_LOAD_SIGNED_HALF, to, base, displacement);
}

void X86_StoreByte(X86Code *code, X86Register base, s32 displacement, X86Register from) {
    X86_Prefix(code, FALSE, from, base, TRUE);
    X86_Byte(code, OPCODE_STORE_BYTE);
    X86_MemoryOperand(code, from, base, displacement);
}

/* The operand-size prefix makes a 32-bit store one of 16 bits; it goes before any REX prefix. */
void X86_StoreHalf(X86Code *code, X86Register base, s32 displacement, X86Register from) {
    X86_Byte(code, OPERAND_SIZE_16);
    X86_Store(code, base, displacement, from);
}

void X86_LoadSigned64(X86Code *code, X86Register to, X86Register base, s32 displacement) {
    X86_Prefix(code, TRUE, to, base, FALSE);
    X86_Byte(code, OPCODE_LOAD_SIGNED_64);
    X86_MemoryOperand(code, to, base, displacement);
}

static u32 X86_OperationOpcode(u32 opcode, X86Operation operation) {
    return opcode | operation << REG_SHIFT;
}

void X86_Operate(X86Code *code, X86Operation operation, X86Register to, X86Register from) {
    X86_Prefix(code, FALSE, from, to, FALSE);
    X86_Byte(code, X86_OperationOpcode(OPCODE_OPERATE_TO_RM, operation));
    X86_RegisterOperand(code, from, to);
}

void X86_OperateWithMemory(X86Code *code, X86Operation operation, X86Register to, X86Register base, s32 displacement) {
    X86_Prefix(code, FALSE, to, base, FALSE);
    X86_Byte(code, X86_OperationOpcode(OPCODE_OPERATE_FROM_RM, operation));
    X86_MemoryOperand(code, to, base, displacement);
}

/* The opcode of an operation with a constant: a byte's, sign-extended, where the constant fits in one. */
static void X86_ConstantOpcode(X86Code *code, s32 value) {
    X86_Byte(code, X86_FitsInByte(value) ? OPCODE_OPERATE_CONSTANT_8 : OPCODE_OPERATE_CONSTANT_32);
}

static void X86_Constant(X86Code *code, s32 value) {
    if (X86_FitsInByte(value)) {
        X86_Byte(code, (u8)value);
    } else {
        X86_Word(code, value);
    }
}

void X86_OperateWithConstant(X86Code *code, X86Operation operation, X86Register to, s32 value) {
    X86_Prefix(code, FALSE, 0, to, FALSE);
    X86_ConstantOpcode(code, value);
    X86_RegisterOperand(code, operation, to);
    X86_Constant(code, value);
}

void X86_OperateMemoryWithConstant(X86Code *code, X86Operation operation, X86Register base, s32 displacement,
                                   s32 value) {
    X86_Prefix(code, FALSE, 0, base, FALSE);
    X86_ConstantOpcode(code, value);
    X86_MemoryOperand(code, operation, base, displacement);
    X86_Constant(code, value);
}

void X86_Add64(X86Code *code, X86Register to, X86Register from) {
    X86_Prefix(code, TRUE, from, to, FALSE);
    X86_Byte(code, X86_OperationOpcode(OPCODE_OPERATE_TO_RM, X86_ADD));
    X86_RegisterOperand(code, from, to);
}

void X86_Not(X86Code *code, X86Register to) {
    X86_Prefix(code, FALSE, 0, to, FALSE);
    X86_Byte(code, OPCODE_NOT);
    X86_RegisterOperand(code, EXTENSION_NOT, to);
}

static void X86_ShiftBy(X86Code *code, s32 wide, X86Shift shift, X86Register to, u32 count) {
    X86_Prefix(code, wide, 0, to, FALSE);
    X86_Byte(code, OPCODE_SHIFT);
    X86_RegisterOperand(code, shift, to);
    X86_Byte(code, count);
}

void X86_Shift(X86Code *code, X86Shift shift, X86Register to, u32 count) {
    X86_ShiftBy(code, FALSE, shift, to, count);
}

void X86_Shift64(X86Code *code, X86Shift shift, X86Register to, u32 count) {
    X86_ShiftBy(code, TRUE, shift, to, count);
}

void X86_ShiftByCl(X86Code *code, X86Shift shift, X86Register to) {
    X86_Prefix(code, FALSE, 0, to, FALSE);
    X86_Byte(code, OPCODE_SHIFT_BY_CL);
    X86_RegisterOperand(code, shift, to);
}

void X86_Multiply64(X86Code *code, X86Register to, X86Register from) {
    X86_Prefix(code, TRUE, to, from, FALSE);
    X86_Byte(code, TWO_BYTE_OPCODE);
    X86_Byte(code, OPCODE_MULTIPLY);
    X86_RegisterOperand(code, to, from);
}

void X86_TestLowByte(X86Code *code, X86Register reg, u8 mask) {
    X86_Prefix(code, FALSE, 0, reg, TRUE);
    X86_Byte(code, OPCODE_TEST_BYTE);
    X86_RegisterOperand(code, EXTENSION_TEST, reg);
    X86_Byte(code, mask);
}

/* setcc writes the register's low byte, which movzx then widens. */
void X86_SetIf(X86Code *code, X86Condition condition, X86Register to) {
    X86_Prefix(code, FALSE, 0, to, TRUE);
    X86_Byte(code, TWO_BYTE_OPCODE);
    X86_Byte(code, OPCODE_SET_IF + condition);
    X86_RegisterOperand(code, EXTENSION_SET_IF, to);

    X86_Prefix(code, FALSE, to, to, TRUE);
    X86_Byte(code, TWO_BYTE_OPCODE);
    X86_Byte(code, OPCODE_LOAD_BYTE);
    X86_RegisterOperand(code, to, to);
}

void X86_MoveIf(X86Code *code, X86Condition condition, X86Register to, X86Register from) {
    X86_Prefix(code, FALSE, to, from, FALSE);
    X86_Byte(code, TWO_BYTE_OPCODE);
    X86_Byte(code, OPCODE_MOVE_IF + condition);
    X86_RegisterOperand(code, to, from);
}

/* A jump's 32-bit displacement, left 0 until it lands. */
static X86Jump X86_Displacement(X86Code *code) {
    X86Jump jump = code->next;

    X86_Word(code, 0);
    return jump;
}

X86Jump X86_Jump(X86Code *code) {
    X86_Byte(code, OPCODE_JUMP);
    return X86_Displacement(code);
}

X86Jump X86_JumpIf(X86Code *code, X86Condition condition) {
    X86_Byte(code, TWO_BYTE_OPCODE);
    X86_Byte(code, OPCODE_JUMP_IF + condition);
    return X86_Displacement(code);
}

/* A displacement is from the end of its jump, which is where the displacement ends. */
void X86_Land(X86Code *code, X86Jump jump) {
    u32 distance = (u32)(code->next - (jump + sizeof(u32)));
    u32 i;

    for (i = 0; i < sizeof(distance); i++) {
        jump[i] = (u8)(distance >> (i * 8));
    }
}

void X86_Call(X86Code *code, X86Register function) {
    X86_Prefix(code, FALSE, 0, function, FALSE);
    X86_Byte(code, OPCODE_CALL);
    X86_RegisterOperand(code, EXTENSION_CALL, function);
}

void X86_Push(X86Code *code, X86Register reg) {
    X86_Prefix(code, FALSE, 0, reg, FALSE);
    X86_Byte(code, OPCODE_PUSH + X86_Field(reg));
}

void X86_Pop(X86Code *code, X86Register reg) {
    X86_Prefix(code, FALSE, 0, reg, FALSE);
    X86_Byte(code, OPCODE_POP + X86_Field(reg));
}

static void X86_OperateOnStackPointer(X86Code *code, X86Operation operation, u32 bytes) {
    X86_Prefix(code, TRUE, 0, X86_RSP, FALSE);
    X86_ConstantOpcode(code, bytes);
    X86_RegisterOperand(code, operation, X86_RSP);
    X86_Constant(code, bytes);
}

void X86_GrowStack(X86Code *code, u32 bytes) {
    X86_OperateOnStackPointer(code, X86_SUB, bytes);
}

void X86_ShrinkStack(X86Code *code, u32 bytes) {
    X86_OperateOnStackPointer(code, X86_ADD, bytes);
}

void X86_Return(X86Code *code) {
    X86_Byte(code, OPCODE_RETURN);
}
