#ifndef INTERRUPTS_H
#define INTERRUPTS_H

#include "common.h"

/*
 * The PS1 raises interrupts between any two instructions. The port raises
 * them from the interpreter between instructions and from library functions
 * that wait: either by the host's clock, for ones that come regularly, or
 * once asked to, for ones hardware raises when it has finished something.
 * Native code isn't interrupted.
 */

typedef enum InterruptSource {
    INTERRUPT_VBLANK,
    INTERRUPT_ROOT_COUNTER_2,
    INTERRUPT_SPU_DMA,
    INTERRUPT_SPU,        /* the SPU has reached its interrupt's address */
    INTERRUPT_CD_COMMAND, /* the CD drive has finished a command */
    INTERRUPT_CD_SECTOR,  /* the CD drive has read a sector */
    INTERRUPT_MEMORY_CARD,
    INTERRUPT_SOURCE_COUNT
} InterruptSource;

/* The handlers run with this gp, as the libraries' interrupt code sets it. */
void Interrupts_Init(u32 global_pointer);

/* What runs when the interrupt is raised; NULL ignores it. */
void Interrupts_SetHandler(InterruptSource source, void (*handler)(void));

/* Raises an interrupt `frequency` times a second from now on, or no longer. */
void Interrupts_StartTimer(InterruptSource source, double frequency);
void Interrupts_StopTimer(InterruptSource source);

/* Has the interrupt raised once, as soon as it can be. */
void Interrupts_Request(InterruptSource source);

/*
 * Raises the interrupt now, for the port's own speed-ups; returns FALSE,
 * without raising it, if interrupts are disabled or one is being handled.
 */
s32 Interrupts_RaiseNow(InterruptSource source);

/* Critical sections: while interrupts are disabled, ones that come due wait. */
void Interrupts_Disable(void);
void Interrupts_Enable(void);

/* Raises the interrupts that are due, unless they are disabled or one is being handled. */
void Interrupts_Poll(void);

/*
 * How long until an interrupt is next due to be raised, in seconds: 0 if one
 * is asked for, or if none can be raised now, as they are disabled or one is
 * being handled, for whatever waits not to wait on them.
 */
double Interrupts_SecondsUntilDue(void);

#endif /* INTERRUPTS_H */
