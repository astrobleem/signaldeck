#ifndef SD_LIMITS_H
#define SD_LIMITS_H

/* One M.K. header, 128 four-channel patterns and 31 sample banks.
 * File offsets are long. Each individual sample must fit a 16-bit index.
 * Keep the browser's MOD download bound in sync with the mixer. */
#define SD_MOD_MAX (1084UL + 128UL * 1024UL + 31UL * 65534UL)

#endif
