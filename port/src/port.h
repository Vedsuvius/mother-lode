#ifndef PORT_H
#define PORT_H

/*
 * Stops the port with an error message, followed by where the interpreter was
 * when it happened if it is running.
 */
__attribute__((noreturn, format(printf, 1, 2))) void Port_Fatal(const char *format, ...);

/*
 * Lets the host's clock act, as the interpreter does every so many
 * instructions: raises the PS1's interrupts that are due (interrupts.h),
 * and shows the window's picture whenever the monitor is due one
 * (Window_Poll). Where the interpreter is in main's own wait for the next
 * frame, it waits as Port_Wait does.
 */
void Port_Poll(void);

/*
 * What the game does over and over while it waits for the clock, as the
 * libraries do: as Port_Poll, but with the window's
 * Window_PollWhileWaiting, then sleeping until the clock next brings
 * something.
 */
void Port_Wait(void);

#endif /* PORT_H */
