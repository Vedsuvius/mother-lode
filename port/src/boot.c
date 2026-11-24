#include "boot.h"

#include <stdlib.h>
#include <string.h>

#include "bridge.h"
#include "disc_image.h"
#include "memory.h"
#include "port.h"

/*
 * SYSTEM.CNF is lines of "KEY = value". BOOT names the executable as a path
 * like cdrom:\SLUS_011.40;1, its version number after the ";", and STACK is
 * the stack pointer it starts with, in hexadecimal, unless the executable's
 * header gives one.
 */
#define SYSTEM_CONFIG_NAME "SYSTEM.CNF"
#define PATH_SEPARATOR '\\'
#define HEXADECIMAL 16

/* A PS-X EXE: a header sector, then the code and data to load. */
#define EXE_HEADER_SIZE 0x800
#define EXE_MAGIC "PS-X EXE"
#define EXE_PC_OFFSET 0x10
#define EXE_GP_OFFSET 0x14
#define EXE_LOAD_ADDRESS_OFFSET 0x18
#define EXE_LOAD_SIZE_OFFSET 0x1C
#define EXE_STACK_BASE_OFFSET 0x30
#define EXE_STACK_SIZE_OFFSET 0x34

/* Reads SYSTEM.CNF, a sector at most; FALSE if the disc has none. */
static s32 Boot_ReadSystemConfig(char *config) {
    u32 lba;
    u32 size;

    if (!DiscImage_FindFile(SYSTEM_CONFIG_NAME, &lba, &size) || size >= DISC_SECTOR_SIZE) {
        return FALSE;
    }
    DiscImage_ReadFile(lba, size, config);
    config[size] = '\0';
    return TRUE;
}

/* The value of a SYSTEM.CNF setting: the text after its "=", up to the end of the line; NULL if it has none. */
static const char *Boot_FindSetting(const char *config, const char *key) {
    u32 key_length = strlen(key);
    const char *line;

    for (line = config; line != NULL; line = strchr(line, '\n')) {
        line += strspn(line, "\r\n");
        if (strncmp(line, key, key_length) == 0) {
            return line + key_length + strspn(line + key_length, " =");
        }
    }
    return NULL;
}

/* The name of the executable BOOT names, without its path or version; FALSE if it names none that fits. */
static s32 Boot_GetExecutableName(const char *config, char *name) {
    const char *path = Boot_FindSetting(config, "BOOT");
    const char *start;
    u32 length;

    if (path == NULL) {
        return FALSE;
    }
    start = path + strcspn(path, "\r\n");
    while (start > path && start[-1] != PATH_SEPARATOR) {
        start--;
    }
    length = strcspn(start, ";\r\n");
    if (length >= BOOT_NAME_SIZE) {
        return FALSE;
    }
    memcpy(name, start, length);
    name[length] = '\0';
    return TRUE;
}

s32 Boot_FindExecutableName(char *name) {
    char config[DISC_SECTOR_SIZE];

    return Boot_ReadSystemConfig(config) && Boot_GetExecutableName(config, name);
}

static u32 Boot_HeaderWord(const u8 *header, u32 offset) {
    u32 word;

    memcpy(&word, &header[offset], sizeof(word));
    return word;
}

void Boot_LoadExecutable(Cpu *cpu) {
    char config[DISC_SECTOR_SIZE];
    char name[BOOT_NAME_SIZE];
    const char *stack;
    u8 header[EXE_HEADER_SIZE];
    u32 lba;
    u32 size;
    u32 load_address;
    u32 load_size;
    u32 stack_base;

    if (!Boot_ReadSystemConfig(config)) {
        Port_Fatal("the disc has no " SYSTEM_CONFIG_NAME);
    }
    if (!Boot_GetExecutableName(config, name)) {
        Port_Fatal(SYSTEM_CONFIG_NAME " names no executable");
    }
    if (!DiscImage_FindFile(name, &lba, &size)) {
        Port_Fatal("the disc has no %s", name);
    }

    DiscImage_ReadSector(lba, header);
    if (memcmp(header, EXE_MAGIC, strlen(EXE_MAGIC)) != 0) {
        Port_Fatal("%s isn't a PS-X EXE", name);
    }
    load_address = Boot_HeaderWord(header, EXE_LOAD_ADDRESS_OFFSET);
    load_size = Boot_HeaderWord(header, EXE_LOAD_SIZE_OFFSET);
    if (!Memory_IsRam(load_address) || load_size > RAM_ADDRESS + RAM_SIZE - load_address) {
        Port_Fatal("%s doesn't fit in RAM", name);
    }
    DiscImage_ReadFile(lba + EXE_HEADER_SIZE / DISC_SECTOR_SIZE, load_size, Memory_HostAddress(load_address));

    Cpu_JumpTo(cpu, Boot_HeaderWord(header, EXE_PC_OFFSET));
    cpu->registers[REGISTER_GP] = Boot_HeaderWord(header, EXE_GP_OFFSET);
    stack_base = Boot_HeaderWord(header, EXE_STACK_BASE_OFFSET);
    if (stack_base != 0) {
        cpu->registers[REGISTER_SP] = stack_base + Boot_HeaderWord(header, EXE_STACK_SIZE_OFFSET);
    } else {
        stack = Boot_FindSetting(config, "STACK");
        if (stack == NULL) {
            Port_Fatal(SYSTEM_CONFIG_NAME " has no STACK setting");
        }
        cpu->registers[REGISTER_SP] = strtoul(stack, NULL, HEXADECIMAL);
    }
    cpu->registers[REGISTER_FP] = cpu->registers[REGISTER_SP];
    cpu->registers[REGISTER_RA] = HOST_RETURN_ADDRESS;
}
