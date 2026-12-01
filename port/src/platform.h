#ifndef PLATFORM_H
#define PLATFORM_H

#include <stdio.h>

#include "common.h"

/* The longest file path the port takes, in bytes of UTF-8 with its terminating zero. */
#define PLATFORM_PATH_SIZE 1024

/*
 * Checks that the process can do what the port relies on, routes calls from
 * native code into the PS1's RAM to the interpreter, and
 * makes the calling thread the first fiber.
 */
void Platform_Init(void);

/* Reserves zeroed, readable and writable but not executable memory at a fixed address. */
void Platform_ReserveMemory(u32 address, u32 size);

/*
 * Allocates memory that can be written and run, anywhere, for the machine
 * code the recompiler writes. x86-64 sees code written there before it runs
 * it with no cache to flush.
 */
void *Platform_AllocateCode(u32 size);

/* Seconds since some fixed point in the past, from a clock that only goes forward. */
double Platform_Seconds(void);

/* Gives up the CPU to other programs for a moment. */
void Platform_Yield(void);

/*
 * When a monitor's last vblank was, in Platform_Seconds' time, if the system
 * can say: on Windows, a thread waits for the vblanks of the monitor given,
 * by its HMONITOR. FALSE if it can't, as for the first refresh after the
 * monitor changes.
 */
s32 Platform_LastVBlank(void *monitor, double *seconds);

/*
 * Fibers: threads of execution, each with its own stack, that run only when
 * switched to. A fiber's start function must never return.
 */
typedef void *PlatformFiber;
PlatformFiber Platform_CreateFiber(void (*start)(void));
PlatformFiber Platform_CurrentFiber(void);
void Platform_SwitchToFiber(PlatformFiber fiber);
/* Frees a fiber that isn't running. */
void Platform_DeleteFiber(PlatformFiber fiber);

/* The computer's maker and model, as its firmware gives them, or empty strings if they can't be read. */
void Platform_ComputerModel(char *maker, u32 maker_size, char *model, u32 model_size);

/* fopen, for a path in UTF-8, as SDL gives paths: Windows's own fopen reads them in the local code page. */
FILE *Platform_OpenFile(const char *path, const char *mode);

/*
 * Whether what the port writes to stderr is seen: when it goes to a
 * terminal or a file. Started from the desktop, it goes nowhere anyone
 * looks, so errors are shown in a message box as well (port.c).
 */
s32 Platform_ErrorOutputSeen(void);

#endif /* PLATFORM_H */
