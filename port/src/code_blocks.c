#include "code_blocks.h"

#include <stdlib.h>

#include "cpu.h"
#include "memory.h"
#include "native.h"
#include "port.h"
#include "recompiler.h"

/*
 * The most instructions a block holds before a last jump or branch's delay
 * slot. Longer runs of code go on in the next block; the limit keeps
 * finding the blocks around an address quick.
 */
#define BLOCK_LENGTH_MAX 128

/* The block starting at each word of RAM, or NULL. */
#define BLOCK_SLOTS (RAM_SIZE / INSTRUCTION_SIZE)
static CodeBlock *gBlocks[BLOCK_SLOTS];

/* All of the game's code runs from RAM, through the window at RAM_ADDRESS. */
static void CodeBlocks_CheckIsCode(u32 address) {
    if (!Memory_IsRam(address) || address % INSTRUCTION_SIZE != 0) {
        Port_Fatal("code at 0x%08X, which isn't a word of RAM", address);
    }
}

static u32 CodeBlocks_Index(u32 address) {
    CodeBlocks_CheckIsCode(address);
    return (address - RAM_ADDRESS) / INSTRUCTION_SIZE;
}

static DecodedInstruction CodeBlocks_Decode(u32 address) {
    CodeBlocks_CheckIsCode(address);
    return Instruction_Decode(*(const u32 *)Memory_HostAddress(address), address);
}

/* A block, with its instructions and their words after it in the same allocation. */
static CodeBlock *CodeBlocks_New(u32 address, const DecodedInstruction *instructions, u32 length) {
    CodeBlock *block = malloc(sizeof(*block) + length * (sizeof(DecodedInstruction) + sizeof(u32)));
    DecodedInstruction *block_instructions;
    u32 *words;
    u32 i;

    if (block == NULL) {
        Port_Fatal("no memory for a block of the game's code");
    }
    block_instructions = (DecodedInstruction *)(block + 1);
    words = (u32 *)(block_instructions + length);
    for (i = 0; i < length; i++) {
        block_instructions[i] = instructions[i];
        words[i] = instructions[i].word;
    }
    block->address = address;
    block->length = length;
    block->starts_native = Native_IsRegistered(address);
    block->instructions = block_instructions;
    block->words = words;
    block->recompiled = Recompiler_Compile(block);
    return block;
}

static CodeBlock *CodeBlocks_Build(u32 address) {
    DecodedInstruction instructions[BLOCK_LENGTH_MAX + 1];
    u32 length;

    for (length = 0; length < BLOCK_LENGTH_MAX; length++) {
        u32 instruction_address = address + length * INSTRUCTION_SIZE;

        if (length > 0 && Native_IsRegistered(instruction_address)) {
            break;
        }
        instructions[length] = CodeBlocks_Decode(instruction_address);
        if (Operation_HasDelaySlot(instructions[length].operation)) {
            /* The delay slot goes with its jump or branch. */
            instructions[length + 1] = CodeBlocks_Decode(instruction_address + INSTRUCTION_SIZE);
            length += 2;
            break;
        }
    }
    return CodeBlocks_New(address, instructions, length);
}

/*
 * Whether a block's code is still what it was decoded from: overlays load
 * over each other's code. It is asked every time a block runs, so it
 * gathers the differences without stopping at the first, which the compiler
 * can do several words at a time; MinGW's memcmp goes a byte at a time.
 */
static s32 CodeBlocks_IsCurrent(const CodeBlock *block) {
    const u32 *code = Memory_HostAddress(block->address);
    u32 differences = 0;
    u32 i;

    for (i = 0; i < block->length; i++) {
        differences |= code[i] ^ block->words[i];
    }
    return differences == 0;
}

static void CodeBlocks_Forget(CodeBlock **slot) {
    free(*slot);
    *slot = NULL;
}

/* The stale block is forgotten before the new one is built, whose compiling may forget them all. */
const CodeBlock *CodeBlocks_At(u32 address) {
    CodeBlock **slot = &gBlocks[CodeBlocks_Index(address)];

    if (*slot == NULL || !CodeBlocks_IsCurrent(*slot)) {
        CodeBlocks_Forget(slot);
        *slot = CodeBlocks_Build(address);
    }
    return *slot;
}

/*
 * The HUD registers its native functions every frame, at the starts of
 * functions, so the block starting there is kept and only told.
 */
void CodeBlocks_NoteNative(u32 address) {
    u32 index = CodeBlocks_Index(address);
    u32 back;

    if (gBlocks[index] != NULL) {
        gBlocks[index]->starts_native = Native_IsRegistered(address);
    }
    /* A block starting `back` words before the address runs past it if it is longer than that. */
    for (back = 1; back <= BLOCK_LENGTH_MAX && back <= index; back++) {
        CodeBlock **slot = &gBlocks[index - back];

        if (*slot != NULL && (*slot)->length > back) {
            CodeBlocks_Forget(slot);
        }
    }
}

void CodeBlocks_ForgetAll(void) {
    u32 i;

    for (i = 0; i < BLOCK_SLOTS; i++) {
        if (gBlocks[i] != NULL) {
            CodeBlocks_Forget(&gBlocks[i]);
        }
    }
}
