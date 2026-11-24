#ifndef COMMON_H
#define COMMON_H

#include <stdint.h>

/* Fixed-size integer types, as the PS1's data has them. */
typedef signed char s8;
typedef unsigned char u8;
typedef signed short s16;
typedef unsigned short u16;
typedef signed int s32;
typedef unsigned int u32;
typedef signed long long s64;
typedef unsigned long long u64;

/*
 * Marks a pointer kept in the game's memory, where it is 32 bits. Clang's
 * __ptr32 keeps it at 32 bits on a 64-bit host, so that structures keep the
 * PS1's layout, and __uptr widens it into a host pointer with zeroes, which
 * is right because game memory is below 4 GB. MinGW's headers define
 * __ptr32 away for GCC's sake: including one of them first and undefining
 * it keeps it a keyword, as their include guards stop them defining it again.
 */
#undef __ptr32
#define GAME_POINTER __ptr32 __uptr

#ifndef NULL
#define NULL ((void *)0)
#endif

#define FALSE 0
#define TRUE 1

#define ABS(x) ((x) < 0 ? -(x) : (x))
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))

int abs(int value);

#endif /* COMMON_H */
