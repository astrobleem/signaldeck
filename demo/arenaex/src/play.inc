/* Only a validated one-shot can take this path. Its volume changes
 * are already final, so the loop/fade register shadow is unnecessary. */
static int play_cache(void)
{
    unsigned long samples = 0;
    unsigned int op, chip, v, ticks;
    cache_rewind();
    while (!stopped) {
        op = fetch_byte();
        if (op < 0x80) {
            chip = op >> 6;
            v = 0x90 | ((op & 0x30) << 1) | (op & 15);
            if (st_on) status_level(op >> 4, 15 - (op & 15), 0);
        } else if (op <= 0x81) {
            chip = op & 1;
            v = fetch_byte();
        } else {
            if (op == 0xff) return samples == pass_total ? 0 : -1;
            if (op == 0x82) ticks = fetch_byte();
            else if ((op & 0xf0) == 0x90) ticks = op & 15;
            else return -1;
            ticks = (ticks << 8) | fetch_byte();
            samples += ticks;
            if (until(samples)) return -1;
            continue;
        }
        if (chip) { touched |= 2; psg2_write(v); }
        else      { touched |= 1; psg_write(v); }
    }
    return -1;
}
