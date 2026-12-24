#ifndef SIGNALDECK_OPN_PORT_H
#define SIGNALDECK_OPN_PORT_H
/* Proven 26/K transport; callers must guard real-mode PC-98 hardware and
 * validate input before use. Read/await bounded BUSY; reject floating bus. */
#define OPN_ADDR 0x188
#define OPN_DATA 0x18a

static int opn_ready(void)
{
    unsigned char s;
    unsigned int i = 4096;
    do {
        asm volatile ("inb %w1,%0" : "=a" (s) : "d" (OPN_ADDR));
        if (s == 0xff)
            return -1;
        if (!(s & 0x80))
            return 0;
    } while (--i);
    return -1;
}

static int opn_put(unsigned char r, unsigned char v)
{
    if (opn_ready())
        return -1;
    asm volatile ("outb %0,%w1" :: "a" (r), "d" (OPN_ADDR));
    if (opn_ready())
        return -1;
    asm volatile ("outb %0,%w1" :: "a" (v), "d" (OPN_DATA));
    return 0;
}

static int opn_ssg_read(unsigned char r, unsigned char *value)
{
    if (opn_ready()) return -1;
    asm volatile ("outb %0,%w1" :: "a" (r), "d" (OPN_ADDR));
    if (opn_ready()) return -1;
    asm volatile ("inb %w1,%0" : "=a" (*value) : "d" (OPN_DATA));
    return 0;
}

#endif
