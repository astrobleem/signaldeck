/* Compact one-pass playback cache for a 640K Tandy.
 * Built only during preflight, after each individual event was validated.
 * No disk format changes. One byte per volume change, two per raw write
 * or short wait. The segment is advanced in 32K steps on the 8088.
 * Allocation or capacity failure leaves the disk streaming path intact. */
#define CACHE_BYTES (200UL * 1024UL)
static unsigned int cache_seg, pages, index_in_page;
static unsigned char __far *page;
static unsigned char caching;

static void cache_rewind(void)
{
    pages = index_in_page = 0;
    page = (unsigned char __far *)((unsigned long)cache_seg << 16);
}

static void cache_start(void)
{
    void __far *m = fmemalloc(CACHE_BYTES);
    unsigned int s = (unsigned int)((unsigned long)m >> 16);
    if (s && s != 0xffffU) {
        cache_seg = s;
        caching = 1;
        cache_rewind();
    }
}

static void cache_release(void)
{
    if (cache_seg) fmemfree((void __far *)((unsigned long)cache_seg << 16));
    cache_seg = 0;
    caching = 0;
}

static void next_page(void)
{
    ++pages;
    index_in_page = 0;
    page = (unsigned char __far *)((unsigned long)(cache_seg + (pages << 11)) << 16);
}

static void store_byte(unsigned char v)
{
    if (!caching) return;
    if (index_in_page == 32768U) next_page();
    if (pages == CACHE_BYTES / 32768UL && index_in_page >= CACHE_BYTES % 32768UL) {
        cache_release();
        return;
    }
    page[index_in_page++] = v;
}

static void cache_psg(unsigned int chip, unsigned int v)
{
    if ((v & 0x90U) == 0x90U) {
        store_byte((chip << 6) | ((v >> 1) & 0x30) | (v & 15));
    } else {
        store_byte(0x80 + chip);
        store_byte(v);
    }
}

static void cache_wait(unsigned int ticks)
{
    if (ticks >= 4096U) store_byte(0x82);
    store_byte(ticks < 4096U ? 0x90U | (ticks >> 8) : ticks >> 8);
    store_byte(ticks);
}

static unsigned char fetch_byte(void)
{
    if (index_in_page == 32768U) next_page();
    return page[index_in_page++];
}
