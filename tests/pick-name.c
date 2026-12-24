/* Host-only regression for the bounded local track names passed to the deck. */
#include "../sd-pick.h"
#include <assert.h>

int main(void)
{
    const char *ok[]={"track001.mod","track999.VGM","x.wav","arena.mid","side.MID","a-b_C.vgm",0};
    const char *bad[]={"","123456789.mod","../song.mod","/x.mod","x\\y.mod",
                       "song.vgz","bad.mid.exe","123456789.mid","song.exe",".mod","x.mod.exe","x;.mod",
                       "x\033.mod","abc .mod","a.vg","a..mod",0};
    unsigned i;
    for (i=0;ok[i];++i) assert(sd_track_name(ok[i]));
    for (i=0;bad[i];++i) assert(!sd_track_name(bad[i]));
    {char b[13];assert(sd_gus_bank("side.mid",b,sizeof(b))&&!strcmp(b,"side.gfb"));assert(!sd_gus_bank("side.mod",b,sizeof(b)));assert(!sd_gus_bank("side.mid",b,5));}
    assert(sizeof(struct sd_pick)==14);
    return 0;
}
