#ifndef BRIDGE_H
#define BRIDGE_H

#include <stdint.h>

#include "common.h"

/*
 * The return address interpreted code is given when native code calls it.
 * No PS1 code is ever here: it is near the top of KSEG2, which holds only
 * the cache control register.
 */
#define HOST_RETURN_ADDRESS 0xFFFFFFF0

/* The address native code called, set just before the call reaches Bridge_EnterMips. */
extern u32 gBridgeCalledAddress;

/*
 * Runs the interpreted function at gBridgeCalledAddress with these arguments
 * and returns its v0. Native code never calls this by name: a call into RAM
 * is turned into a call to this by the platform layer.
 * Each argument is the low 32 bits of what the caller passed, which for a
 * pointer into the PS1's memory is its PS1 address. The result is widened
 * to a host register, so that a caller expecting a pointer gets one.
 */
uintptr_t Bridge_EnterMips(u32 argument0, u32 argument1, u32 argument2, u32 argument3,
                           u32 argument4, u32 argument5, u32 argument6, u32 argument7);

/*
 * For a native function that wraps the game's own code, to do more than it
 * does: runs the interpreted function at `address`, which the native
 * function replaces, and returns its v0. It takes the arguments the native
 * function was called with, from the registers and stack, so it must run
 * before the native function calls any other interpreted code.
 */
u32 Bridge_CallReplaced(u32 address);

#endif /* BRIDGE_H */
