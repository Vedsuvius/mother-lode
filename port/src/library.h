#ifndef LIBRARY_H
#define LIBRARY_H

/*
 * Puts the port's replacements in place of Sony's library functions. A
 * library function with no replacement, unless it is one that can run on
 * the interpreter as it is, stops the port when it is called.
 */
void Library_Init(void);

#endif /* LIBRARY_H */
