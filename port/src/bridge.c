#include "bridge.h"

#include "cpu.h"
#include "memory.h"

/*
 * The room made on the MIPS stack for a call: the 16 bytes a caller leaves
 * for the first four arguments, then the other four.
 */
#define FIRST_STACK_ARGUMENT_OFFSET 0x10
#define STACK_ARGUMENT_COUNT 4
#define FRAME_SIZE (FIRST_STACK_ARGUMENT_OFFSET + STACK_ARGUMENT_COUNT * sizeof(u32))

u32 gBridgeCalledAddress;

static void Bridge_PutStackArgument(u32 stack_pointer, u32 index, u32 value) {
    u32 address = stack_pointer + FIRST_STACK_ARGUMENT_OFFSET + index * sizeof(u32);

    *(u32 *)Memory_HostAddress(address) = value;
}

uintptr_t Bridge_EnterMips(u32 argument0, u32 argument1, u32 argument2, u32 argument3,
                           u32 argument4, u32 argument5, u32 argument6, u32 argument7) {
    /* Taken now: the call may lead to others that change it. */
    u32 address = gBridgeCalledAddress;
    Cpu *cpu = gCpu;
    u32 *registers = cpu->registers;
    u32 stack_pointer = registers[REGISTER_SP] - FRAME_SIZE;

    Bridge_PutStackArgument(stack_pointer, 0, argument4);
    Bridge_PutStackArgument(stack_pointer, 1, argument5);
    Bridge_PutStackArgument(stack_pointer, 2, argument6);
    Bridge_PutStackArgument(stack_pointer, 3, argument7);
    registers[REGISTER_SP] = stack_pointer;
    registers[REGISTER_A0] = argument0;
    registers[REGISTER_A1] = argument1;
    registers[REGISTER_A2] = argument2;
    registers[REGISTER_A3] = argument3;
    registers[REGISTER_RA] = HOST_RETURN_ADDRESS;

    Cpu_JumpTo(cpu, address);
    Cpu_Run(cpu, HOST_RETURN_ADDRESS);

    /* The called function keeps sp as it found it, so this undoes only the bridge's own frame. */
    registers[REGISTER_SP] += FRAME_SIZE;
    return registers[REGISTER_V0];
}

/* The registers and stack hold the call's arguments as the caller left them; only the return comes back here. */
u32 Bridge_CallReplaced(u32 address) {
    Cpu *cpu = gCpu;

    cpu->registers[REGISTER_RA] = HOST_RETURN_ADDRESS;
    Cpu_JumpTo(cpu, address);
    Cpu_RunReplaced(cpu, HOST_RETURN_ADDRESS);
    return cpu->registers[REGISTER_V0];
}
