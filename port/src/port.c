#include "port.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "cpu.h"
#include "interrupts.h"
#include "platform.h"
#include "product.h"
#include "symbols.h"
#include "window.h"

#define MESSAGE_SIZE 1024
/*
 * In the field, main waits for each frame's vblanks in a loop of its own,
 * reading gVBlankCount over and over until the vblank callback has counted
 * gVBlanksPerFrame: its instructions, from the first to the branch's delay
 * slot, run nothing else.
 */
#define MAIN_WAIT_LOOP_FIRST 0x80010F50
#define MAIN_WAIT_LOOP_LAST 0x80010F64

/* Adds a line naming a PS1 code address, as its symbol and how far into it, to the message. */
static void Port_AddCodeAddress(char *message, const char *label, u32 address) {
    const Symbol *symbol = Symbols_AtOrBefore(address);
    u32 length = strlen(message);

    if (symbol != NULL) {
        snprintf(&message[length], MESSAGE_SIZE - length, "\n  %s 0x%08X  %s+0x%X", label, address, symbol->name,
                 address - symbol->address);
    } else {
        snprintf(&message[length], MESSAGE_SIZE - length, "\n  %s 0x%08X", label, address);
    }
}

void Port_Fatal(const char *format, ...) {
    char message[MESSAGE_SIZE];
    va_list arguments;

    va_start(arguments, format);
    vsnprintf(message, sizeof(message), format, arguments);
    va_end(arguments);
    if (gCpu != NULL) {
        Port_AddCodeAddress(message, "pc", gCpu->pc);
        Port_AddCodeAddress(message, "ra", gCpu->registers[REGISTER_RA]);
    }

    fprintf(stderr, PRODUCT_NAME " " PRODUCT_VERSION ": %s\n", message);
    if (!Platform_ErrorOutputSeen()) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, PRODUCT_TITLE " " PRODUCT_VERSION, message, NULL);
    }
    exit(EXIT_FAILURE);
}

/* The interpreter in main's wait loop is the game waiting, as it does in the libraries. */
void Port_Poll(void) {
    if (gCpu->pc >= MAIN_WAIT_LOOP_FIRST && gCpu->pc <= MAIN_WAIT_LOOP_LAST) {
        Port_Wait();
        return;
    }
    Interrupts_Poll();
    Window_Poll();
}

void Port_Wait(void) {
    Interrupts_Poll();
    Window_PollWhileWaiting();
    Platform_Yield();
}
