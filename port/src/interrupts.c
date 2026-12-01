#include "interrupts.h"

#include <math.h>

#include "cpu.h"
#include "game_clock.h"
#include "kernel_memory.h"

/* How far behind, in seconds, a timed interrupt can fall before the ones missed are dropped. */
#define MAX_LATENESS 0.1

typedef struct Interrupt {
    void (*handler)(void);
    s32 requested;
    s32 timed;
    double period;   /* in seconds */
    double next_due; /* in GameClock_Seconds' time */
} Interrupt;

static Interrupt gInterrupts[INTERRUPT_SOURCE_COUNT];
static u32 gHandlerGlobalPointer;
static s32 gEnabled;
static s32 gHandling;

void Interrupts_Init(u32 global_pointer) {
    gHandlerGlobalPointer = global_pointer;
    gEnabled = TRUE;
}

void Interrupts_SetHandler(InterruptSource source, void (*handler)(void)) {
    gInterrupts[source].handler = handler;
}

void Interrupts_StartTimer(InterruptSource source, double frequency) {
    Interrupt *interrupt = &gInterrupts[source];

    interrupt->timed = TRUE;
    interrupt->period = 1.0 / frequency;
    interrupt->next_due = GameClock_Seconds() + interrupt->period;
}

void Interrupts_StopTimer(InterruptSource source) {
    gInterrupts[source].timed = FALSE;
}

void Interrupts_Request(InterruptSource source) {
    gInterrupts[source].requested = TRUE;
}

void Interrupts_Disable(void) {
    gEnabled = FALSE;
}

void Interrupts_Enable(void) {
    gEnabled = TRUE;
}

/* Whether an interrupt is due now, moving its timer on to the next time if so. */
static s32 Interrupts_TakeDue(Interrupt *interrupt, double now) {
    if (interrupt->requested) {
        interrupt->requested = FALSE;
        return TRUE;
    }
    if (!interrupt->timed || now < interrupt->next_due) {
        return FALSE;
    }
    interrupt->next_due += interrupt->period;
    /*
     * Interrupts due while the port was busy for a moment are raised late,
     * one a poll, so that clocks counting them (the sound driver's tempo)
     * keep time. After a long stall, such as the window being dragged, the
     * ones missed are dropped instead.
     */
    if (now - interrupt->next_due > MAX_LATENESS) {
        interrupt->next_due = now + interrupt->period;
    }
    return TRUE;
}

/*
 * Runs a handler in the middle of whatever was running, which then carries
 * on as it was. Handlers run on a stack of their own, as the BIOS's do, so
 * that they never eat into an interrupted task's 1 KB one.
 */
static void Interrupts_Raise(Interrupt *interrupt) {
    Cpu interrupted = *gCpu;

    gHandling = TRUE;
    gCpu->registers[REGISTER_SP] = KERNEL_INTERRUPT_STACK_TOP;
    gCpu->registers[REGISTER_GP] = gHandlerGlobalPointer;
    interrupt->handler();
    *gCpu = interrupted;
    gHandling = FALSE;
}

s32 Interrupts_RaiseNow(InterruptSource source) {
    Interrupt *interrupt = &gInterrupts[source];

    if (!gEnabled || gHandling) {
        return FALSE;
    }
    if (interrupt->handler != NULL) {
        Interrupts_Raise(interrupt);
    }
    return TRUE;
}

void Interrupts_Poll(void) {
    double now;
    s32 i;

    if (!gEnabled || gHandling) {
        return;
    }
    now = GameClock_Seconds();
    for (i = 0; i < INTERRUPT_SOURCE_COUNT; i++) {
        Interrupt *interrupt = &gInterrupts[i];

        if (Interrupts_TakeDue(interrupt, now) && interrupt->handler != NULL) {
            Interrupts_Raise(interrupt);
        }
    }
}

double Interrupts_SecondsUntilDue(void) {
    double now;
    double soonest = INFINITY;
    s32 i;

    if (!gEnabled || gHandling) {
        return 0;
    }
    now = GameClock_Seconds();
    for (i = 0; i < INTERRUPT_SOURCE_COUNT; i++) {
        const Interrupt *interrupt = &gInterrupts[i];

        if (interrupt->handler == NULL) {
            continue;
        }
        if (interrupt->requested) {
            return 0;
        }
        if (interrupt->timed) {
            soonest = fmin(soonest, interrupt->next_due - now);
        }
    }
    return fmax(soonest, 0);
}
