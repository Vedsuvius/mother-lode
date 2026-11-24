/*
 * The port's replacements for libapi, Sony's wrappers for BIOS calls. They do
 * what the BIOS's kernel does, and keep the structures the game reads
 * (its table of tables, process and thread control blocks) where the BIOS
 * keeps them.
 */
#include "psyq/libapi.h"

#include <string.h>

#include "bridge.h"
#include "interrupts.h"
#include "kernel_memory.h"
#include "memory.h"
#include "native.h"
#include "platform.h"
#include "port.h"
#include "psyq/kernel.h"
#include "psyq/replacements.h"

/* How many threads and events the BIOS makes room for, as the disc's SYSTEM.CNF asks. */
#define THREAD_COUNT 4
#define EVENT_COUNT 16

/* A thread control block's status, and the handles OpenTh gives: the thread's index, or'd with this. */
#define THREAD_FREE 0x1000
#define THREAD_IN_USE 0x4000
#define THREAD_HANDLE_BASE 0xFF000000
#define MAIN_THREAD_INDEX 0

/* An event's status, and the handles OpenEvent gives: the event's index, or'd with this. */
#define EVENT_FREE 0
#define EVENT_DISABLED 0x1000
#define EVENT_ENABLED 0x2000
#define EVENT_READY 0x4000
#define EVENT_HANDLE_BASE 0xF1000000

/* What OpenTh and OpenEvent return when every slot is taken. */
#define NO_HANDLE -1

/* Root counter 2 counts the system clock, 33.8688 MHz, divided by 8. */
#define ROOT_COUNTER_2_FREQUENCY (33868800.0 / 8)

typedef struct Event {
    u32 descriptor;
    s32 spec;
    s32 mode;
    void (*handler)(void); /* the game's, at its PS1 address */
    s32 status;
} Event;

static Cpu gThreadRegisters[THREAD_COUNT];
static PlatformFiber gThreadFibers[THREAD_COUNT];
static s32 gCurrentThread;
static Event gEvents[EVENT_COUNT];
static u16 gRootCounter2Target;
static s32 gRootCounter2Mode;

static struct TCB *Libapi_Thread(s32 index) {
    return &((struct TCB *)KERNEL_THREADS)[index];
}

/*
 * The BIOS saves the registers in the running thread's control block
 * whenever it is entered. The game reads them there: Task_Init takes main's
 * gp from it, and the crash screen shows them.
 */
static void Libapi_SaveRegisters(void) {
    struct TCB *thread = Libapi_Thread(gCurrentThread);

    memcpy(thread->reg, gCpu->registers, sizeof(gCpu->registers));
    thread->reg[R_EPC] = gCpu->pc;
    thread->reg[R_MDHI] = gCpu->hi;
    thread->reg[R_MDLO] = gCpu->lo;
}

Cpu *Libapi_Init(void) {
    /* The game reaches the table through KUSEG, at 0x100; native code can only reach it through KSEG0. */
    struct ToT *tables = (struct ToT *)KERNEL_TABLE_OF_TABLES;
    struct PCB *process = (struct PCB *)KERNEL_PROCESS;
    s32 i;

    tables[TOT_PROCESSES].head = (u32 *)process;
    tables[TOT_PROCESSES].size = sizeof(struct PCB);
    tables[TOT_THREADS].head = (u32 *)Libapi_Thread(0);
    tables[TOT_THREADS].size = THREAD_COUNT * sizeof(struct TCB);
    for (i = 0; i < THREAD_COUNT; i++) {
        Libapi_Thread(i)->status = THREAD_FREE;
    }

    Libapi_Thread(MAIN_THREAD_INDEX)->status = THREAD_IN_USE;
    process->thread = Libapi_Thread(MAIN_THREAD_INDEX);
    gThreadFibers[MAIN_THREAD_INDEX] = Platform_CurrentFiber();
    gCurrentThread = MAIN_THREAD_INDEX;
    gCpu = &gThreadRegisters[MAIN_THREAD_INDEX];
    return gCpu;
}

void InitHeap(u32 *heap, u32 size) {
    /* The game never calls malloc, so the heap its startup code sets up is never used. */
}

void Libapi_EnterCriticalSection(void) {
    Libapi_SaveRegisters();
    Interrupts_Disable();
}

void Libapi_ExitCriticalSection(void) {
    Libapi_SaveRegisters();
    Interrupts_Enable();
}

/* A thread's fiber starts here, once ChangeTh has made it the running thread. */
static void Libapi_RunThread(void) {
    Cpu_Run(gCpu, HOST_RETURN_ADDRESS);
    Port_Fatal("a thread's function returned");
}

s32 OpenTh(void (*entry)(void), u32 stack_pointer, u32 global_pointer) {
    s32 index;
    Cpu *registers;

    for (index = 0; index < THREAD_COUNT; index++) {
        if (Libapi_Thread(index)->status == THREAD_FREE) {
            break;
        }
    }
    if (index == THREAD_COUNT) {
        return NO_HANDLE;
    }
    Libapi_Thread(index)->status = THREAD_IN_USE;

    registers = &gThreadRegisters[index];
    memset(registers, 0, sizeof(*registers));
    Cpu_JumpTo(registers, Memory_GameAddress((const void *)entry));
    registers->registers[REGISTER_SP] = stack_pointer;
    registers->registers[REGISTER_FP] = stack_pointer;
    registers->registers[REGISTER_GP] = global_pointer;
    registers->registers[REGISTER_RA] = HOST_RETURN_ADDRESS;

    /* A closed thread's fiber is kept until its slot is reused: a thread may close itself before switching away. */
    if (gThreadFibers[index] != NULL) {
        Platform_DeleteFiber(gThreadFibers[index]);
    }
    gThreadFibers[index] = Platform_CreateFiber(Libapi_RunThread);
    return THREAD_HANDLE_BASE | index;
}

static s32 Libapi_ThreadIndex(s32 handle) {
    u32 index = (u32)handle - THREAD_HANDLE_BASE;

    if (index >= THREAD_COUNT || Libapi_Thread(index)->status != THREAD_IN_USE) {
        Port_Fatal("bad thread handle 0x%08X", handle);
    }
    return index;
}

s32 ChangeTh(s32 thread) {
    s32 index = Libapi_ThreadIndex(thread);

    if (index != gCurrentThread) {
        Libapi_SaveRegisters();
        gCurrentThread = index;
        gCpu = &gThreadRegisters[index];
        ((struct PCB *)KERNEL_PROCESS)->thread = Libapi_Thread(index);
        Platform_SwitchToFiber(gThreadFibers[index]);
    }
    /* Back on this thread: another has changed to it. */
    return 1;
}

s32 CloseTh(s32 thread) {
    Libapi_Thread(Libapi_ThreadIndex(thread))->status = THREAD_FREE;
    return 1;
}

s32 OpenEvent(u32 descriptor, s32 spec, s32 mode, void (*handler)(void)) {
    s32 index;

    for (index = 0; index < EVENT_COUNT; index++) {
        Event *event = &gEvents[index];

        if (event->status == EVENT_FREE) {
            event->descriptor = descriptor;
            event->spec = spec;
            event->mode = mode;
            event->handler = handler;
            event->status = EVENT_DISABLED;
            return EVENT_HANDLE_BASE | index;
        }
    }
    return NO_HANDLE;
}

static Event *Libapi_Event(s32 handle) {
    u32 index = (u32)handle - EVENT_HANDLE_BASE;

    if (index >= EVENT_COUNT || gEvents[index].status == EVENT_FREE) {
        Port_Fatal("bad event handle 0x%08X", handle);
    }
    return &gEvents[index];
}

s32 EnableEvent(s32 event) {
    Libapi_Event(event)->status = EVENT_ENABLED;
    return 1;
}

s32 DisableEvent(s32 event) {
    Libapi_Event(event)->status = EVENT_DISABLED;
    return 1;
}

/* Waits for the event to happen, if it hasn't since it was last waited for or tested. */
s32 WaitEvent(s32 event) {
    Event *waited = Libapi_Event(event);

    while (waited->status != EVENT_READY) {
        Port_Wait();
    }
    waited->status = EVENT_ENABLED;
    return 1;
}

/* Whether the event has happened since it was last tested. */
s32 TestEvent(s32 event) {
    Event *tested = Libapi_Event(event);

    if (tested->status != EVENT_READY) {
        return 0;
    }
    tested->status = EVENT_ENABLED;
    return 1;
}

/*
 * A handler the port runs natively is called directly, saving the call
 * through the bridge, which costs a fault: the sound driver's timer has
 * one about 420 times a second.
 */
static void Libapi_CallHandler(void (*handler)(void)) {
    NativeFunction native = Native_Find(Memory_GameAddress(handler));

    if (native != NULL) {
        native(0, 0, 0, 0, 0, 0, 0, 0);
    } else {
        handler();
    }
}

/*
 * Something has happened: the enabled events waiting for it either have
 * their handler called, or, if they have none, become ready for TestEvent.
 */
void DeliverEvent(u32 descriptor, s32 spec) {
    s32 i;

    for (i = 0; i < EVENT_COUNT; i++) {
        Event *event = &gEvents[i];

        if (event->status != EVENT_ENABLED || event->descriptor != descriptor || event->spec != spec) {
            continue;
        }
        if (event->mode == EvMdINTR) {
            Libapi_CallHandler(event->handler);
        } else {
            event->status = EVENT_READY;
        }
    }
}

/*
 * The root counters. The game only uses counter 2, counting to a target and
 * interrupting each time it gets there, as the sound driver's clock.
 */
static void Libapi_OnRootCounter2(void) {
    DeliverEvent(RCntCNT2, EvSpINT);
}

static void Libapi_CheckRootCounter(u32 counter) {
    if (counter != RCntCNT2) {
        Port_Fatal("root counter 0x%08X isn't in the port", counter);
    }
}

s32 SetRCnt(u32 counter, u16 target, s32 mode) {
    Libapi_CheckRootCounter(counter);
    gRootCounter2Target = target;
    gRootCounter2Mode = mode;
    return 1;
}

s32 StartRCnt(u32 counter) {
    Libapi_CheckRootCounter(counter);
    if (gRootCounter2Mode != RCntMdINTR || gRootCounter2Target == 0) {
        Port_Fatal("root counter 2 started in a mode the port doesn't have");
    }
    Interrupts_SetHandler(INTERRUPT_ROOT_COUNTER_2, Libapi_OnRootCounter2);
    Interrupts_StartTimer(INTERRUPT_ROOT_COUNTER_2, ROOT_COUNTER_2_FREQUENCY / gRootCounter2Target);
    return 1;
}

s32 StopRCnt(u32 counter) {
    Libapi_CheckRootCounter(counter);
    Interrupts_StopTimer(INTERRUPT_ROOT_COUNTER_2);
    return 1;
}
