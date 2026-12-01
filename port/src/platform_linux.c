/* The platform layer on Linux (see platform.h). */
#define _GNU_SOURCE /* for a signal's saved registers by name, and MAP_FIXED_NOREPLACE */

#include <errno.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>

#include "bridge.h"
#include "memory.h"
#include "platform.h"
#include "port.h"

/* The bit of a page fault's error code that says the fault came from fetching an instruction. */
#define PAGE_FAULT_INSTRUCTION_FETCH 0x10
/* Each fiber's stack: 2 MB, what the Windows build's fibers get (its executable's default). */
#define FIBER_STACK_SIZE 0x200000
#define NANOSECONDS_PER_SECOND 1e9

typedef struct Fiber {
    ucontext_t context;
    void *stack;
    void (*start)(void);
} Fiber;

/* The thread the port starts on, which becomes the first fiber, and the fiber running. */
static Fiber gMainFiber;
static Fiber *gCurrentFiber;

/*
 * Native code called, or jumped to, an address in the PS1's RAM, which
 * isn't executable. The call has already put its arguments in place and
 * pushed its return address, so moving the CPU on to the bridge gives it
 * exactly what it would have had if it had been called itself. Any other
 * fault is a crash: the handler steps aside, and the fault happens again.
 */
static void Platform_OnSegmentationFault(int signal_number, siginfo_t *info, void *context) {
    greg_t *registers = ((ucontext_t *)context)->uc_mcontext.gregs;
    uintptr_t address = registers[REG_RIP];

    if (!(registers[REG_ERR] & PAGE_FAULT_INSTRUCTION_FETCH) || !Memory_IsRam(address)) {
        signal(SIGSEGV, SIG_DFL);
        return;
    }
    gBridgeCalledAddress = (u32)address;
    registers[REG_RIP] = (greg_t)Bridge_EnterMips;
}

void Platform_Init(void) {
    struct sigaction action = {0};

    action.sa_sigaction = Platform_OnSegmentationFault;
    action.sa_flags = SA_SIGINFO;
    sigemptyset(&action.sa_mask);
    if (sigaction(SIGSEGV, &action, NULL) != 0) {
        Port_Fatal("can't handle segmentation faults (%s)", strerror(errno));
    }
    gCurrentFiber = &gMainFiber;
}

void Platform_ReserveMemory(u32 address, u32 size) {
    void *wanted = (void *)(uintptr_t)address;
    void *reserved = mmap(wanted, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE,
                          -1, 0);

    if (reserved != wanted) {
        Port_Fatal("can't reserve memory at 0x%08X (%s)", address, strerror(errno));
    }
}

void *Platform_AllocateCode(u32 size) {
    void *code = mmap(NULL, size, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);

    if (code == MAP_FAILED) {
        Port_Fatal("can't allocate %u bytes for machine code (%s)", size, strerror(errno));
    }
    return code;
}

double Platform_Seconds(void) {
    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC, &now);
    return now.tv_sec + now.tv_nsec / NANOSECONDS_PER_SECOND;
}

void Platform_Yield(void) {
    sched_yield();
}

/* SDL has nothing that says when the monitor's vblanks are; X11 and Wayland each have ways of their own, not used. */
s32 Platform_LastVBlank(void *monitor, double *seconds) {
    return FALSE;
}

/* makecontext can only pass a new fiber int arguments, so it finds its start function in itself. */
static void Platform_StartFiber(void) {
    gCurrentFiber->start();
    Port_Fatal("a fiber's start function returned");
}

PlatformFiber Platform_CreateFiber(void (*start)(void)) {
    Fiber *fiber = calloc(1, sizeof(*fiber));

    if (fiber == NULL || (fiber->stack = malloc(FIBER_STACK_SIZE)) == NULL) {
        Port_Fatal("can't create a fiber: out of memory");
    }
    getcontext(&fiber->context);
    fiber->context.uc_stack.ss_sp = fiber->stack;
    fiber->context.uc_stack.ss_size = FIBER_STACK_SIZE;
    fiber->start = start;
    makecontext(&fiber->context, Platform_StartFiber, 0);
    return fiber;
}

PlatformFiber Platform_CurrentFiber(void) {
    return gCurrentFiber;
}

void Platform_SwitchToFiber(PlatformFiber fiber) {
    Fiber *previous = gCurrentFiber;

    gCurrentFiber = fiber;
    swapcontext(&previous->context, &gCurrentFiber->context);
}

void Platform_DeleteFiber(PlatformFiber fiber) {
    free(((Fiber *)fiber)->stack);
    free(fiber);
}

/* One line of a file, without its line break, or an empty string if it can't be read. */
static void Platform_ReadLine(const char *path, char *line, u32 size) {
    FILE *file = fopen(path, "r");

    line[0] = '\0';
    if (file == NULL) {
        return;
    }
    if (fgets(line, size, file) != NULL) {
        line[strcspn(line, "\n")] = '\0';
    }
    fclose(file);
}

FILE *Platform_OpenFile(const char *path, const char *mode) {
    return fopen(path, mode);
}

s32 Platform_ErrorOutputSeen(void) {
    struct stat status;

    return isatty(STDERR_FILENO) || (fstat(STDERR_FILENO, &status) == 0 && S_ISREG(status.st_mode));
}

/* The kernel has the firmware's DMI tables' strings as files. */
void Platform_ComputerModel(char *maker, u32 maker_size, char *model, u32 model_size) {
    Platform_ReadLine("/sys/devices/virtual/dmi/id/sys_vendor", maker, maker_size);
    Platform_ReadLine("/sys/devices/virtual/dmi/id/product_name", model, model_size);
}
