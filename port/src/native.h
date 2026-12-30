#ifndef NATIVE_H
#define NATIVE_H

#include <stdint.h>

#include "common.h"
#include "cpu.h"

/*
 * A native function the interpreter calls in place of the MIPS code at an
 * address. Each is called with eight arguments, whatever its own prototype
 * says; of the game's functions written so far none takes more than seven.
 * The caller removes the arguments from the stack, so a function with fewer
 * simply ignores the rest. Each argument is a MIPS register zero-extended to
 * a host register, so an argument the function takes as a pointer into the
 * PS1's memory is the host pointer to the same place. The low 32 bits of
 * its result go to v0, so a function the game expects a value from must
 * return a 32-bit one or a pointer into the PS1's memory.
 */
typedef u32 (*NativeFunction)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t,
                              uintptr_t);

/*
 * A function of any prototype as a NativeFunction. The cast goes through a
 * function type of no arguments, the one GCC accepts casts between any two
 * function types through.
 */
#define NATIVE_FUNCTION(function) ((NativeFunction)(void (*)(void))(function))

void Native_Register(u32 address, NativeFunction function);

/* Whether a native function is registered at an address, whether or not the code it replaces is there now. */
s32 Native_IsRegistered(u32 address);

/*
 * How an overlay's function starts: the 32-bit FNV-1a checksum of its first
 * `length` instructions, as little-endian bytes. It tells which overlay is
 * loaded without the port holding any of the game's code.
 */
typedef struct {
    u32 length;
    u32 checksum;
} OverlayCode;

/*
 * As Native_Register, for a function of an overlay: overlays are loaded at
 * the same addresses, so the native function is called in place of the
 * code at `address` only while the code there starts as `code` says. One
 * native function may be registered at an address more than once, for
 * overlays that each have a function it replaces there.
 */
void Native_RegisterInOverlay(u32 address, NativeFunction function, OverlayCode code);

/* Whether the code at `address` starts as `code` says, so that its overlay is in. */
s32 Native_CodeIsInPlace(u32 address, OverlayCode code);

/* The native function replacing the code at an address, or NULL if there is none. */
NativeFunction Native_Find(u32 address);

/* Calls a native function as the interpreted code has just called its address. */
void Native_Call(Cpu *cpu, NativeFunction function);

/*
 * The address the interpreted code called to run the native function
 * running now, for one registered at several. It must be read before the
 * function calls any interpreted code, whose own calls change it.
 */
u32 Native_CalledAddress(void);

#endif /* NATIVE_H */
