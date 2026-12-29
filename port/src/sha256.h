#ifndef SHA256_H
#define SHA256_H

#include "common.h"

/* A SHA-256 as text: 64 hexadecimal digits and the terminating zero. */
#define SHA256_TEXT_SIZE 65

/*
 * A file's SHA-256 (FIPS 180-4), as lower-case hexadecimal digits, which is
 * how a downloaded update is checked against what its release says it is
 * (update.h). Returns FALSE if the file can't be read.
 */
s32 Sha256_OfFile(const char *path, char *text);

#endif /* SHA256_H */
