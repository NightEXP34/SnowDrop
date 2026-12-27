#ifndef QR_MINI_H
#define QR_MINI_H

#include <stdint.h>

#define QR_MAX_SIZE 29  /* Version 3 = 29x29 */

/* Encodes UTF-8/ASCII text (up to 53 bytes) into a QR Code (Version 2=25x25 if len<=32,
 * Version 3=29x29 if len<=53, ECC Level L, Byte mode).
 * grid must be at least QR_MAX_SIZE * QR_MAX_SIZE bytes; sets 1 for dark module, 0 for light.
 * Returns 0 on success (sets *size_out to 25 or 29), -1 if text too long or invalid. */
int qr_encode(const char *text, uint8_t *grid, int *size_out);

#endif