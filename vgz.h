#ifndef SIGNALDECK_VGZ_H
#define SIGNALDECK_VGZ_H

#include <stdio.h>

/* Decode a single gzip member, with trailer verification and a hard output
 * cap. Use binary streams. On any error the caller discards partial output. */
int vgz_unpack(FILE *in, FILE *out, unsigned long limit);

#endif
