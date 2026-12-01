/*
 * Checks the recompiler against the interpreter. Blocks of random
 * instructions are each run both ways from the same registers, memory,
 * precision records (precision.h) and GTE, and must leave all of them the
 * same, and reach the same hardware registers with the same values in the
 * same order. `make -C port test` runs it built for Linux and for Windows,
 * whose calling conventions the recompiler's code differs by.
 *
 * The GTE and the hardware registers are stand-ins here, which only have to
 * answer the same calls the same way.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "code_blocks.h"
#include "cpu.h"
#include "gte.h"
#include "io.h"
#include "memory.h"
#include "port.h"
#include "precision.h"

#define TEST_COUNT 200000
#define MOST_INSTRUCTIONS 24
/* In one test in this many, the block has no jump or branch, and runs on through the nops after it. */
#define WITHOUT_JUMP_ONE_IN 10

/* Where the blocks are written, cleared far enough for one with no jump, which the nops after it fill out. */
#define CODE_ADDRESS 0x80100000
#define CODE_WORDS 256
/* Where a block is written again, to check that it is decoded again, with a word of data beside it. */
#define REWRITTEN_CODE_ADDRESS 0x80120000
#define BESIDE_DATA_WORD 100

/*
 * The memory loads and stores reach: some of RAM, all of the scratchpad,
 * some of the port's own memory and some of the SPU's registers, each from
 * a register no instruction writes, pointing at its middle so that
 * displacements both ways stay in it.
 */
typedef struct Region {
    u32 base_register;
    u32 address;
    u32 size;
} Region;

enum { REGION_RAM, REGION_SCRATCHPAD, REGION_PORT_MEMORY, REGION_HARDWARE, REGION_COUNT };

#define RAM_REGION_SIZE 0x400
#define PORT_MEMORY_REGION_SIZE 0x100
#define HARDWARE_REGION_SIZE 0x100
#define SPU_REGISTERS 0x1F801C00

static const Region gRegions[REGION_COUNT] = {
    {24, 0x80110000, RAM_REGION_SIZE},
    {25, SCRATCHPAD_ADDRESS, SCRATCHPAD_SIZE},
    {26, PORT_MEMORY_ADDRESS, PORT_MEMORY_REGION_SIZE},
    {27, SPU_REGISTERS, HARDWARE_REGION_SIZE},
};

/* Each region's share of the loads and stores, out of 100: the scratchpad and RAM are where the game's go. */
static const u32 gRegionShares[REGION_COUNT] = {35, 45, 10, 10};
#define SHARES_TOTAL 100

/* The R3000A's encodings the test writes: opcodes, SPECIAL's functions, REGIMM's and COP2's kinds. */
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
enum {
    FUNCTION_SLL = 0x00,
    FUNCTION_SRL = 0x02,
    FUNCTION_SRA = 0x03,
    FUNCTION_SLLV = 0x04,
    FUNCTION_SRLV = 0x06,
    FUNCTION_SRAV = 0x07,
    FUNCTION_JR = 0x08,
    FUNCTION_JALR = 0x09,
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
enum { REGIMM_BLTZ = 0x00, REGIMM_BGEZ = 0x01, REGIMM_BLTZAL = 0x10, REGIMM_BGEZAL = 0x11 };
enum { COP2_MFC2 = 0x0, COP2_CFC2 = 0x2, COP2_MTC2 = 0x4, COP2_CTC2 = 0x6 };
#define COP2_COMMAND 0x2000000
#define GTE_REGISTER_COUNT 32

/* Register values more likely than others to find a difference: around 0, the signs' edges, shifts' edges. */
static const u32 gInterestingValues[] = {0,      1,      2,          31,         32,         0x7F,      0x80,
                                         0xFF,   0x7FFF, 0x8000,     0xFFFF,     0x10000,   0x7FFFFFFF,
                                         0x80000000, 0xFFFFFFFE, 0xFFFFFFFF};

/* What the stand-ins for the GTE and the hardware registers hold, and the hardware registers' log. */
#define MOST_HARDWARE_ACCESSES 256
typedef struct HardwareAccess {
    u32 address;
    u32 value;
    u32 size;
    s32 written;
} HardwareAccess;

typedef struct StandIns {
    u32 gte_data[GTE_REGISTER_COUNT];
    u32 gte_control[GTE_REGISTER_COUNT];
    s32 gte_has_record[GTE_REGISTER_COUNT];
    PreciseVertex gte_records[GTE_REGISTER_COUNT];
    u32 gte_commands;
    HardwareAccess accesses[MOST_HARDWARE_ACCESSES];
    u32 access_count;
} StandIns;

static StandIns gStandIns;

/* What a record says, for comparing: whether it counts, and if it does, its word and something it carries. */
typedef struct RecordSummary {
    s32 valid;
    u32 word;
    float x;
} RecordSummary;

/* The words of memory a block's loads and stores reach: the RAM region's, the scratchpad's and the port memory region's. */
#define WORDS_IN(size) ((size) / sizeof(u32))
#define TESTED_WORDS WORDS_IN(RAM_REGION_SIZE + SCRATCHPAD_SIZE + PORT_MEMORY_REGION_SIZE)

/* Everything a block can change. */
typedef struct State {
    u32 registers[REGISTER_COUNT];
    RecordSummary register_records[REGISTER_COUNT];
    u32 hi;
    u32 lo;
    u32 pc;
    u32 next_pc;
    u32 words[TESTED_WORDS];
    RecordSummary word_records[TESTED_WORDS];
    StandIns stand_ins;
} State;

static u64 gRandom;
static Cpu gTestCpu;

/* xorshift64: quick, and the same everywhere for a seed. */
static u32 Test_Random(void) {
    gRandom ^= gRandom << 13;
    gRandom ^= gRandom >> 7;
    gRandom ^= gRandom << 17;
    return (u32)(gRandom >> 32);
}

static void Test_Seed(u32 seed, u32 stream) {
    gRandom = (seed + 1) * 0x9E3779B97F4A7C15ull ^ stream;
}

static u32 Test_Below(u32 limit) {
    return Test_Random() % limit;
}

static u32 Test_Value(void) {
    return Test_Below(2) ? gInterestingValues[Test_Below(sizeof(gInterestingValues) / sizeof(u32))] : Test_Random();
}

static s32 Test_IsBaseRegister(u32 number) {
    u32 i;

    for (i = 0; i < REGION_COUNT; i++) {
        if (gRegions[i].base_register == number) {
            return TRUE;
        }
    }
    return FALSE;
}

static u32 Test_Source(void) {
    return Test_Below(REGISTER_COUNT);
}

static u32 Test_Destination(void) {
    u32 number;

    do {
        number = Test_Below(REGISTER_COUNT);
    } while (Test_IsBaseRegister(number));
    return number;
}

static u32 Mips_Special(u32 rs, u32 rt, u32 rd, u32 shift, u32 function) {
    return OPCODE_SPECIAL << 26 | rs << 21 | rt << 16 | rd << 11 | shift << 6 | function;
}

static u32 Mips_Immediate(u32 opcode, u32 rs, u32 rt, u32 immediate) {
    return opcode << 26 | rs << 21 | rt << 16 | (immediate & 0xFFFF);
}

static u32 Mips_Jump(u32 opcode, u32 target) {
    return opcode << 26 | (target & 0x3FFFFFF);
}

static u32 Mips_Pick(const u32 *choices, u32 count) {
    return choices[Test_Below(count)];
}

#define PICK(...) Mips_Pick((const u32[]){__VA_ARGS__}, sizeof((const u32[]){__VA_ARGS__}) / sizeof(u32))

static const Region *Test_Region(void) {
    u32 share = Test_Below(SHARES_TOTAL);
    u32 i;

    for (i = 0; share >= gRegionShares[i]; i++) {
        share -= gRegionShares[i];
    }
    return &gRegions[i];
}

/* A load or store in a region, at a multiple of `size` from either side of the region's middle. */
static u32 Test_MemoryAccess(u32 opcode, u32 rt, u32 size) {
    const Region *region = Test_Region();
    s32 offset = (s32)(Test_Below(region->size / size) * size) - (s32)(region->size / 2);

    return Mips_Immediate(opcode, region->base_register, rt, (u32)offset);
}

/* An instruction that isn't a jump or branch, and can't stop the port. */
static u32 Test_Instruction(void) {
    switch (Test_Below(16)) {
    case 0:
        return Mips_Special(0, Test_Source(), Test_Destination(), Test_Below(32),
                            PICK(FUNCTION_SLL, FUNCTION_SRL, FUNCTION_SRA));
    case 1:
        return Mips_Special(Test_Source(), Test_Source(), Test_Destination(), 0,
                            PICK(FUNCTION_SLLV, FUNCTION_SRLV, FUNCTION_SRAV));
    case 2:
    case 3:
        return Mips_Special(Test_Source(), Test_Source(), Test_Destination(), 0,
                            PICK(FUNCTION_ADDU, FUNCTION_SUBU, FUNCTION_AND, FUNCTION_OR, FUNCTION_XOR, FUNCTION_NOR,
                                 FUNCTION_SLT, FUNCTION_SLTU));
    case 4:
        return Test_Below(2) ? Mips_Special(0, 0, Test_Destination(), 0, PICK(FUNCTION_MFHI, FUNCTION_MFLO))
                             : Mips_Special(Test_Source(), 0, 0, 0, PICK(FUNCTION_MTHI, FUNCTION_MTLO));
    case 5:
        return Mips_Special(Test_Source(), Test_Source(), 0, 0,
                            PICK(FUNCTION_MULT, FUNCTION_MULTU, FUNCTION_DIV, FUNCTION_DIVU));
    case 6:
        return Mips_Immediate(PICK(OPCODE_ADDIU, OPCODE_SLTI, OPCODE_SLTIU, OPCODE_ANDI, OPCODE_ORI, OPCODE_XORI),
                              Test_Source(), Test_Destination(), Test_Value());
    case 7:
        return Mips_Immediate(OPCODE_LUI, 0, Test_Destination(), Test_Value());
    case 8:
        /* The trapping additions and subtraction, with register 0 so that they can't overflow. */
        switch (Test_Below(3)) {
        case 0:
            return Mips_Special(0, Test_Source(), Test_Destination(), 0, FUNCTION_ADD);
        case 1:
            return Mips_Special(Test_Source(), 0, Test_Destination(), 0, FUNCTION_SUB);
        default:
            return Mips_Immediate(OPCODE_ADDI, 0, Test_Destination(), Test_Value());
        }
    case 9:
    case 10:
    case 11:
        switch (Test_Below(8)) {
        case 0:
            return Test_MemoryAccess(PICK(OPCODE_LB, OPCODE_LBU), Test_Destination(), sizeof(u8));
        case 1:
            return Test_MemoryAccess(PICK(OPCODE_LH, OPCODE_LHU), Test_Destination(), sizeof(u16));
        case 2:
        case 3:
            return Test_MemoryAccess(OPCODE_LW, Test_Destination(), sizeof(u32));
        case 4:
            return Test_MemoryAccess(OPCODE_SB, Test_Source(), sizeof(u8));
        case 5:
            return Test_MemoryAccess(OPCODE_SH, Test_Source(), sizeof(u16));
        default:
            return Test_MemoryAccess(OPCODE_SW, Test_Source(), sizeof(u32));
        }
    case 12:
        return Test_Below(2) ? Test_MemoryAccess(PICK(OPCODE_LWL, OPCODE_LWR), Test_Destination(), sizeof(u8))
                             : Test_MemoryAccess(PICK(OPCODE_SWL, OPCODE_SWR), Test_Source(), sizeof(u8));
    case 13:
        return Test_Below(2) ? Mips_Immediate(OPCODE_COP2, PICK(COP2_MFC2, COP2_CFC2), Test_Destination(),
                                              Test_Below(GTE_REGISTER_COUNT) << 11)
                             : Mips_Immediate(OPCODE_COP2, PICK(COP2_MTC2, COP2_CTC2), Test_Source(),
                                              Test_Below(GTE_REGISTER_COUNT) << 11);
    case 14:
        return OPCODE_COP2 << 26 | COP2_COMMAND | (Test_Random() & 0x1FFFFFF);
    default:
        return Test_MemoryAccess(PICK(OPCODE_LWC2, OPCODE_SWC2), Test_Below(GTE_REGISTER_COUNT), sizeof(u32));
    }
}

static u32 Test_JumpOrBranch(void) {
    u32 offset = Test_Random();

    switch (Test_Below(12)) {
    case 0:
        return Mips_Jump(OPCODE_J, Test_Random());
    case 1:
        return Mips_Jump(OPCODE_JAL, Test_Random());
    case 2:
        return Mips_Special(Test_Source(), 0, 0, 0, FUNCTION_JR);
    case 3:
        return Mips_Special(Test_Source(), 0, Test_Destination(), 0, FUNCTION_JALR);
    case 4:
    case 5:
        return Mips_Immediate(PICK(OPCODE_BEQ, OPCODE_BNE), Test_Source(), Test_Below(2) ? 0 : Test_Source(), offset);
    case 6:
    case 7:
        return Mips_Immediate(PICK(OPCODE_BLEZ, OPCODE_BGTZ), Test_Source(), 0, offset);
    default:
        return Mips_Immediate(OPCODE_REGIMM, Test_Source(),
                              PICK(REGIMM_BLTZ, REGIMM_BGEZ, REGIMM_BLTZAL, REGIMM_BGEZAL), offset);
    }
}

static void Test_WriteBlock(u32 seed) {
    u32 *code = Memory_HostAddress(CODE_ADDRESS);
    u32 count;
    u32 i;

    Test_Seed(seed, 1);
    memset(code, 0, CODE_WORDS * sizeof(u32));
    count = Test_Below(MOST_INSTRUCTIONS + 1);
    for (i = 0; i < count; i++) {
        code[i] = Test_Instruction();
    }
    if (Test_Below(WITHOUT_JUMP_ONE_IN) != 0) {
        code[count] = Test_JumpOrBranch();
        code[count + 1] = Test_Instruction();
    }
}

static PreciseVertex Test_Record(u32 word) {
    PreciseVertex record;

    memset(&record, 0, sizeof(record));
    record.valid = TRUE;
    record.word = Test_Below(4) != 0 ? word : Test_Random();
    record.point.x = (float)Test_Random();
    return record;
}

/* The host address of each tested word: the RAM region's, the scratchpad's, then the port memory region's. */
static u32 *Test_Word(u32 index) {
    u32 i;

    for (i = 0; i < REGION_HARDWARE; i++) {
        if (index < WORDS_IN(gRegions[i].size)) {
            return (u32 *)Memory_HostAddress(gRegions[i].address) + index;
        }
        index -= WORDS_IN(gRegions[i].size);
    }
    return NULL;
}

/* The same registers, memory, records and stand-ins, every time for the same seed. */
static void Test_SetUp(Cpu *cpu, u32 seed) {
    u32 i;

    Test_Seed(seed, 2);
    memset(cpu, 0, sizeof(*cpu));
    for (i = 1; i < REGISTER_COUNT; i++) {
        cpu->registers[i] = Test_Value();
        if (Test_Below(4) == 0) {
            cpu->precise[i] = Test_Record(cpu->registers[i]);
        }
    }
    for (i = 0; i < REGION_COUNT; i++) {
        cpu->registers[gRegions[i].base_register] = gRegions[i].address + gRegions[i].size / 2;
    }
    cpu->hi = Test_Value();
    cpu->lo = Test_Value();
    cpu->pc = CODE_ADDRESS;
    cpu->next_pc = CODE_ADDRESS + INSTRUCTION_SIZE;

    for (i = 0; i < TESTED_WORDS; i++) {
        u32 *word = Test_Word(i);
        PreciseVertex record;

        *word = Test_Value();
        record = Test_Record(*word);
        Precision_SetInMemory(word, Test_Below(4) == 0 ? &record : NULL);
    }

    memset(&gStandIns, 0, sizeof(gStandIns));
    for (i = 0; i < GTE_REGISTER_COUNT; i++) {
        gStandIns.gte_data[i] = Test_Value();
        gStandIns.gte_control[i] = Test_Value();
        gStandIns.gte_has_record[i] = Test_Below(4) == 0;
        gStandIns.gte_records[i] = Test_Record(gStandIns.gte_data[i]);
    }
}

static RecordSummary Test_Summarize(const PreciseVertex *record) {
    RecordSummary summary = {0};

    if (record != NULL && record->valid) {
        summary.valid = TRUE;
        summary.word = record->word;
        summary.x = record->point.x;
    }
    return summary;
}

static void Test_Capture(const Cpu *cpu, State *state) {
    u32 i;

    memset(state, 0, sizeof(*state));
    memcpy(state->registers, cpu->registers, sizeof(state->registers));
    for (i = 0; i < REGISTER_COUNT; i++) {
        state->register_records[i] = Test_Summarize(&cpu->precise[i]);
    }
    state->hi = cpu->hi;
    state->lo = cpu->lo;
    state->pc = cpu->pc;
    state->next_pc = cpu->next_pc;
    for (i = 0; i < TESTED_WORDS; i++) {
        state->words[i] = *Test_Word(i);
        state->word_records[i] = Test_Summarize(Precision_InMemory(Test_Word(i)));
    }
    state->stand_ins = gStandIns;
}

static void Test_Fail(u32 seed, const char *what, u32 index, u32 interpreted, u32 recompiled) {
    const u32 *code = Memory_HostAddress(CODE_ADDRESS);
    u32 i;

    printf("recompiler test %u: %s %u: interpreted 0x%08X, recompiled 0x%08X\ncode:", seed, what, index, interpreted,
           recompiled);
    for (i = 0; i < MOST_INSTRUCTIONS + 2; i++) {
        printf(" %08X", code[i]);
    }
    printf("\n");
    exit(EXIT_FAILURE);
}

static void Test_CompareRecords(u32 seed, const char *what, const RecordSummary *interpreted,
                                const RecordSummary *recompiled, u32 count) {
    u32 i;

    for (i = 0; i < count; i++) {
        if (interpreted[i].valid != recompiled[i].valid || interpreted[i].word != recompiled[i].word
            || interpreted[i].x != recompiled[i].x) {
            Test_Fail(seed, what, i, interpreted[i].word, recompiled[i].word);
        }
    }
}

static void Test_CompareWords(u32 seed, const char *what, const u32 *interpreted, const u32 *recompiled, u32 count) {
    u32 i;

    for (i = 0; i < count; i++) {
        if (interpreted[i] != recompiled[i]) {
            Test_Fail(seed, what, i, interpreted[i], recompiled[i]);
        }
    }
}

static void Test_Compare(u32 seed, const State *interpreted, const State *recompiled) {
    const StandIns *a = &interpreted->stand_ins;
    const StandIns *b = &recompiled->stand_ins;
    u32 i;

    Test_CompareWords(seed, "register", interpreted->registers, recompiled->registers, REGISTER_COUNT);
    Test_CompareRecords(seed, "register's record", interpreted->register_records, recompiled->register_records,
                        REGISTER_COUNT);
    Test_CompareWords(seed, "hi", &interpreted->hi, &recompiled->hi, 1);
    Test_CompareWords(seed, "lo", &interpreted->lo, &recompiled->lo, 1);
    Test_CompareWords(seed, "pc", &interpreted->pc, &recompiled->pc, 1);
    Test_CompareWords(seed, "next pc", &interpreted->next_pc, &recompiled->next_pc, 1);
    Test_CompareWords(seed, "word", interpreted->words, recompiled->words, TESTED_WORDS);
    Test_CompareRecords(seed, "word's record", interpreted->word_records, recompiled->word_records, TESTED_WORDS);
    Test_CompareWords(seed, "GTE data", a->gte_data, b->gte_data, GTE_REGISTER_COUNT);
    Test_CompareWords(seed, "GTE control", a->gte_control, b->gte_control, GTE_REGISTER_COUNT);
    Test_CompareWords(seed, "GTE commands", &a->gte_commands, &b->gte_commands, 1);
    Test_CompareWords(seed, "hardware accesses", &a->access_count, &b->access_count, 1);
    for (i = 0; i < a->access_count; i++) {
        if (memcmp(&a->accesses[i], &b->accesses[i], sizeof(HardwareAccess)) != 0) {
            Test_Fail(seed, "hardware access", i, a->accesses[i].address, b->accesses[i].address);
        }
    }
}

/* Whether a block is the code in RAM now. */
static s32 Test_IsCurrent(const CodeBlock *block) {
    return memcmp(Memory_HostAddress(block->address), block->words, block->length * sizeof(u32)) == 0;
}

static void Test_Run(u32 seed) {
    const CodeBlock *block;
    State interpreted;
    State recompiled;

    Test_WriteBlock(seed);
    block = CodeBlocks_At(CODE_ADDRESS);
    if (!Test_IsCurrent(block)) {
        Test_Fail(seed, "block not decoded again after its code was written", 0, 0, 0);
    }
    if (block->recompiled == NULL) {
        Test_Fail(seed, "block not compiled", 0, 0, 0);
    }
    Test_SetUp(&gTestCpu, seed);
    Cpu_InterpretBlock(&gTestCpu, block);
    Test_Capture(&gTestCpu, &interpreted);
    Test_SetUp(&gTestCpu, seed);
    block->recompiled(&gTestCpu);
    Test_Capture(&gTestCpu, &recompiled);
    Test_Compare(seed, &interpreted, &recompiled);
}

/* A block of an addition, then a return, which writing again with another addend changes. */
static void Test_WriteSmallBlock(u32 *code, u32 addend) {
    code[0] = Mips_Immediate(OPCODE_ADDIU, 1, 1, addend);
    code[1] = Mips_Special(REGISTER_RA, 0, 0, 0, FUNCTION_JR);
    code[2] = 0;
}

static void Test_ExpectCurrent(const char *after, u32 address) {
    const CodeBlock *block = CodeBlocks_At(address);

    if (!Test_IsCurrent(block)) {
        Test_Fail(0, after, 0, block->words[0], *(const u32 *)Memory_HostAddress(address));
    }
}

/*
 * A block is kept while its code is unchanged, decoded again once its code
 * is written, and right again when only data beside it is written.
 */
static void Test_Rewriting(void) {
    u32 *code = Memory_HostAddress(REWRITTEN_CODE_ADDRESS);
    const CodeBlock *first;

    Test_WriteSmallBlock(code, 1);
    first = CodeBlocks_At(REWRITTEN_CODE_ADDRESS);
    if (CodeBlocks_At(REWRITTEN_CODE_ADDRESS) != first) {
        Test_Fail(0, "block decoded again though its code was unchanged", 0, 0, 0);
    }
    Test_WriteSmallBlock(code, 2);
    Test_ExpectCurrent("block not decoded again after a store to its code", REWRITTEN_CODE_ADDRESS);
    code[BESIDE_DATA_WORD] = Test_Random();
    Test_ExpectCurrent("block wrong after a store beside its code", REWRITTEN_CODE_ADDRESS);
}

int main(void) {
    u32 seed;

    Memory_Init();
    gCpu = &gTestCpu;
    Test_Rewriting();
    for (seed = 0; seed < TEST_COUNT; seed++) {
        Test_Run(seed);
    }
    printf("recompiler test: %u blocks ran the same interpreted and recompiled\n", TEST_COUNT);
    return EXIT_SUCCESS;
}

/* The stand-ins: the GTE's registers, which a command mixes, and hardware registers that log what reaches them. */

u32 Gte_ReadData(u32 index) {
    return gStandIns.gte_data[index];
}

const PreciseVertex *Gte_PreciseData(u32 index) {
    return gStandIns.gte_has_record[index] ? &gStandIns.gte_records[index] : NULL;
}

void Gte_WriteData(u32 index, u32 value, const PreciseVertex *precise) {
    gStandIns.gte_data[index] = value;
    gStandIns.gte_has_record[index] = precise != NULL;
    if (precise != NULL) {
        gStandIns.gte_records[index] = *precise;
    }
}

u32 Gte_ReadControl(u32 index) {
    return gStandIns.gte_control[index];
}

void Gte_WriteControl(u32 index, u32 value) {
    gStandIns.gte_control[index] = value;
}

void Gte_LoadData(u32 index, const u32 *word) {
    Gte_WriteData(index, *word, Precision_InMemory(word));
}

void Gte_Execute(u32 command) {
    gStandIns.gte_data[command % GTE_REGISTER_COUNT] =
        gStandIns.gte_data[(command / GTE_REGISTER_COUNT) % GTE_REGISTER_COUNT] * 3 + command;
    gStandIns.gte_commands++;
}

static void Test_LogAccess(u32 address, u32 value, u32 size, s32 written) {
    HardwareAccess *access;

    if (gStandIns.access_count == MOST_HARDWARE_ACCESSES) {
        Port_Fatal("more than %u hardware accesses in a block", MOST_HARDWARE_ACCESSES);
    }
    access = &gStandIns.accesses[gStandIns.access_count++];
    access->address = address;
    access->value = value;
    access->size = size;
    access->written = written;
}

u32 Io_Read(u32 address, u32 size) {
    u32 value = (address * 2654435761u + gStandIns.access_count) >> (32 - size * 8);

    Test_LogAccess(address, value, size, FALSE);
    return value;
}

void Io_Write(u32 address, u32 value, u32 size) {
    Test_LogAccess(address, value, size, TRUE);
}

/* The clock never runs here: no block polls it. */
void Port_Poll(void) {
}

void Port_Fatal(const char *format, ...) {
    va_list arguments;

    va_start(arguments, format);
    printf("recompiler test: ");
    vprintf(format, arguments);
    printf("\n");
    va_end(arguments);
    exit(EXIT_FAILURE);
}
