#include "native.h"

#include "checksum.h"
#include "code_blocks.h"
#include "memory.h"
#include "port.h"

/* One entry per word of RAM, which is where all code runs from. */
#define NATIVE_FUNCTION_COUNT (RAM_SIZE / INSTRUCTION_SIZE)

/* Arguments after the first four are on the stack, past the 16 bytes the caller leaves for those four. */
#define STACK_ARGUMENTS_OFFSET 0x10

/* An overlay's function a native function replaces, and how it starts. */
typedef struct {
    u32 address;
    OverlayCode code;
} OverlayFunction;

/* Room for the overlays' functions the port runs natively, more than 64 with the effects' drawers. */
#define OVERLAY_FUNCTIONS_MAX 128

static NativeFunction gNativeFunctions[NATIVE_FUNCTION_COUNT];
static OverlayFunction gOverlayFunctions[OVERLAY_FUNCTIONS_MAX];
static u32 gOverlayFunctionCount;
/* The address the interpreted code called for the native function called last. */
static u32 gCalledAddress;

static u32 Native_Index(u32 address) {
    return (address - RAM_ADDRESS) / INSTRUCTION_SIZE;
}

void Native_Register(u32 address, NativeFunction function) {
    gNativeFunctions[Native_Index(address)] = function;
    CodeBlocks_NoteNative(address);
}

s32 Native_IsRegistered(u32 address) {
    return Memory_IsRam(address) && gNativeFunctions[Native_Index(address)] != NULL;
}

void Native_RegisterInOverlay(u32 address, NativeFunction function, OverlayCode code) {
    OverlayFunction *overlay_function;

    if (gOverlayFunctionCount == OVERLAY_FUNCTIONS_MAX) {
        Port_Fatal("more than %d native functions for overlays", OVERLAY_FUNCTIONS_MAX);
    }
    overlay_function = &gOverlayFunctions[gOverlayFunctionCount++];
    overlay_function->address = address;
    overlay_function->code = code;
    Native_Register(address, function);
}

s32 Native_CodeIsInPlace(u32 address, OverlayCode code) {
    const u8 *bytes = Memory_HostAddress(address);
    u32 checksum = CHECKSUM_START;
    u32 i;

    for (i = 0; i < code.length * INSTRUCTION_SIZE; i++) {
        checksum = Checksum_Add(checksum, bytes[i]);
    }
    return checksum == code.checksum;
}

/*
 * Whether the code at `address` is what its native function replaces: an
 * overlay's only while that overlay is there. One native function may
 * replace functions of several overlays at the same address, which start
 * differently, and is in place while any of them is there.
 */
static s32 Native_IsInPlace(u32 address) {
    s32 is_in_overlay = FALSE;
    u32 i;

    for (i = 0; i < gOverlayFunctionCount; i++) {
        const OverlayFunction *overlay_function = &gOverlayFunctions[i];

        if (overlay_function->address != address) {
            continue;
        }
        if (Native_CodeIsInPlace(address, overlay_function->code)) {
            return TRUE;
        }
        is_in_overlay = TRUE;
    }
    return !is_in_overlay;
}

NativeFunction Native_Find(u32 address) {
    NativeFunction function;

    if (!Memory_IsRam(address) || address % INSTRUCTION_SIZE != 0) {
        return NULL;
    }
    function = gNativeFunctions[Native_Index(address)];
    if (function == NULL || !Native_IsInPlace(address)) {
        return NULL;
    }
    return function;
}

/*
 * The stack word of an argument after the first four. Each native function
 * is given all eight, whatever it takes, so the words past a caller's own
 * arguments are read too: past the top of the scratchpad, where the game
 * keeps a stack for a while, there are none, and they read as 0.
 */
static u32 Native_StackArgument(Cpu *cpu, u32 index) {
    u32 address = cpu->registers[REGISTER_SP] + STACK_ARGUMENTS_OFFSET + index * sizeof(u32);

    return Memory_Has(address) ? *(u32 *)Memory_HostAddress(address) : 0;
}

void Native_Call(Cpu *cpu, NativeFunction function) {
    u32 *registers = cpu->registers;
    /* Taken now: if the function calls back into interpreted code, that code changes ra. */
    u32 return_address = registers[REGISTER_RA];

    gCalledAddress = cpu->pc;
    registers[REGISTER_V0] = function(registers[REGISTER_A0], registers[REGISTER_A1],
                                      registers[REGISTER_A2], registers[REGISTER_A3],
                                      Native_StackArgument(cpu, 0), Native_StackArgument(cpu, 1),
                                      Native_StackArgument(cpu, 2), Native_StackArgument(cpu, 3));
    Cpu_JumpTo(cpu, return_address);
}

u32 Native_CalledAddress(void) {
    return gCalledAddress;
}
