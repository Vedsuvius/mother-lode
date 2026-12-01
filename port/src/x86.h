#ifndef X86_H
#define X86_H

#include "common.h"

/*
 * x86-64 machine code, written into a buffer: the instructions the
 * recompiler (recompiler.h) builds its code from, and no others.
 * Operations are on 32-bit registers unless their names say 64, which on
 * x86-64 also clears a register's top half. A memory operand is a base
 * register and a displacement.
 */

typedef enum X86Register {
    X86_RAX,
    X86_RCX,
    X86_RDX,
    X86_RBX,
    X86_RSP,
    X86_RBP,
    X86_RSI,
    X86_RDI,
    X86_R8,
    X86_R9,
    X86_R10,
    X86_R11,
    X86_R12,
    X86_R13,
    X86_R14,
    X86_R15
} X86Register;

/* The flags a conditional jump, set or move tests, by the number the instructions encode it as. */
typedef enum X86Condition {
    X86_OVERFLOW = 0x0,
    X86_BELOW = 0x2,
    X86_ABOVE_OR_EQUAL = 0x3,
    X86_EQUAL = 0x4,
    X86_NOT_EQUAL = 0x5,
    X86_LESS = 0xC,
    X86_GREATER_OR_EQUAL = 0xD,
    X86_LESS_OR_EQUAL = 0xE,
    X86_GREATER = 0xF
} X86Condition;

/* The arithmetic and logic operations that share their encodings, by the number they give each. */
typedef enum X86Operation {
    X86_ADD = 0,
    X86_OR = 1,
    X86_AND = 4,
    X86_SUB = 5,
    X86_XOR = 6,
    X86_CMP = 7
} X86Operation;

/* The shifts, by the number their encodings give each. */
typedef enum X86Shift {
    X86_SHL = 4,
    X86_SHR = 5,
    X86_SAR = 7
} X86Shift;

/*
 * The platform's C calling convention: where a call's first three
 * arguments go, and how much room the caller leaves on the stack above the
 * return address for the function to keep its arguments in (Windows's
 * "shadow space"). Both keep rbx and r12 to r15 for the caller.
 */
#ifdef _WIN32
#define X86_ARGUMENT_0 X86_RCX
#define X86_ARGUMENT_1 X86_RDX
#define X86_ARGUMENT_2 X86_R8
#define X86_SHADOW_SPACE 32
#else
#define X86_ARGUMENT_0 X86_RDI
#define X86_ARGUMENT_1 X86_RSI
#define X86_ARGUMENT_2 X86_RDX
#define X86_SHADOW_SPACE 0
#endif

/* Machine code being written: where its next byte goes, and the end of the room for it. */
typedef struct X86Code {
    u8 *next;
    u8 *end;
} X86Code;

/* A jump whose target isn't known yet: where its 32-bit displacement is, to be filled in by X86_Land. */
typedef u8 *X86Jump;

void X86_Move(X86Code *code, X86Register to, X86Register from);
void X86_Move64(X86Code *code, X86Register to, X86Register from);
void X86_Load(X86Code *code, X86Register to, X86Register base, s32 displacement);
void X86_Store(X86Code *code, X86Register base, s32 displacement, X86Register from);
void X86_StoreConstant(X86Code *code, X86Register base, s32 displacement, u32 value);
void X86_LoadConstant(X86Code *code, X86Register to, u32 value);
void X86_LoadConstant64(X86Code *code, X86Register to, u64 value);

/* The bytes and halfwords of memory, widened with zeroes or with their sign, and stored from a register's low part. */
void X86_LoadByte(X86Code *code, X86Register to, X86Register base, s32 displacement);
void X86_LoadSignedByte(X86Code *code, X86Register to, X86Register base, s32 displacement);
void X86_LoadHalf(X86Code *code, X86Register to, X86Register base, s32 displacement);
void X86_LoadSignedHalf(X86Code *code, X86Register to, X86Register base, s32 displacement);
void X86_StoreByte(X86Code *code, X86Register base, s32 displacement, X86Register from);
void X86_StoreHalf(X86Code *code, X86Register base, s32 displacement, X86Register from);
/* A word of memory, widened to 64 bits with its sign. */
void X86_LoadSigned64(X86Code *code, X86Register to, X86Register base, s32 displacement);

/* to = to (operation) from, of a register, a word of memory or a constant. */
void X86_Operate(X86Code *code, X86Operation operation, X86Register to, X86Register from);
void X86_OperateWithMemory(X86Code *code, X86Operation operation, X86Register to, X86Register base, s32 displacement);
void X86_OperateWithConstant(X86Code *code, X86Operation operation, X86Register to, s32 value);
/* A word of memory = itself (operation) a constant; for X86_CMP, only compared. */
void X86_OperateMemoryWithConstant(X86Code *code, X86Operation operation, X86Register base, s32 displacement,
                                   s32 value);
void X86_Add64(X86Code *code, X86Register to, X86Register from);
void X86_Not(X86Code *code, X86Register to);
void X86_Shift(X86Code *code, X86Shift shift, X86Register to, u32 count);
void X86_ShiftByCl(X86Code *code, X86Shift shift, X86Register to);
void X86_Shift64(X86Code *code, X86Shift shift, X86Register to, u32 count);
void X86_Multiply64(X86Code *code, X86Register to, X86Register from);
/* Sets the flags for a register's low byte and a mask, as `test` does. */
void X86_TestLowByte(X86Code *code, X86Register reg, u8 mask);

/* to = 1 if the condition holds, else 0. */
void X86_SetIf(X86Code *code, X86Condition condition, X86Register to);
/* to = from if the condition holds. */
void X86_MoveIf(X86Code *code, X86Condition condition, X86Register to, X86Register from);

X86Jump X86_Jump(X86Code *code);
X86Jump X86_JumpIf(X86Code *code, X86Condition condition);
/* Makes a jump go to the next instruction written. */
void X86_Land(X86Code *code, X86Jump jump);

void X86_Call(X86Code *code, X86Register function);
void X86_Push(X86Code *code, X86Register reg);
void X86_Pop(X86Code *code, X86Register reg);
/* Moves the stack pointer down to make room on the stack, or back up to give it back. */
void X86_GrowStack(X86Code *code, u32 bytes);
void X86_ShrinkStack(X86Code *code, u32 bytes);
void X86_Return(X86Code *code);

#endif /* X86_H */
