/* Shared ISA OPL2 port writer. No chip access until explicitly selected. */
#ifndef SD_OPL_PORT_H
#define SD_OPL_PORT_H
#define FM_ADDR 0x388
#define FM_DATA 0x389
static unsigned char opl_status(void)
{
    unsigned int s;
    asm volatile ("inb %%dx,%%al" : "=a" (s) : "d" (FM_ADDR));
    return (unsigned char)s;
}

static void opl_put(unsigned char r, unsigned char v)
{
    unsigned int i;
    /* AdLib timing is traditionally achieved by 6 address-port reads
     * after the address and 35 after data. Use larger counts, not CPU
     * speed-dependent NOPs; assumes ISA-style I/O timing. */
    asm volatile ("outb %%al,%%dx" :: "a" ((unsigned int)r), "d" (FM_ADDR));
    for (i = 0; i < 16; ++i)
        (void)opl_status();
    asm volatile ("outb %%al,%%dx" :: "a" ((unsigned int)v), "d" (FM_DATA));
    for (i = 0; i < 80; ++i)
        (void)opl_status();
}

#endif
