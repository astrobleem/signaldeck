/* Register-only test on an existing MIDI file. No hardware access or
 * generated score: every key-on must correspond to a file note-on. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../midi/OPLMIDI.H"

static FILE *in;
static unsigned char regs[256];
static unsigned long attacks, writes, expected;
static const unsigned char op[9] = {0,1,2,8,9,10,16,17,18};

static unsigned rd(SMF_ULONG off,unsigned char *out,unsigned n)
{
    if(fseek(in,off,SEEK_SET))return 0;
    return fread(out,1,n,in);
}
static void wr(unsigned char r,unsigned char val,int play)
{
    unsigned o=r&31,i;
    int permitted=0;
    assert(!play);
    if(r==1)permitted=val==0||val==0x20;
    else if(r==8||r==0xbd)permitted=val==0;
    else if(r>=0xa0&&r<=0xa8)permitted=1;
    else if(r>=0xb0&&r<=0xb8){
        permitted=val<=0x3f;
        if((val&0x20)&&!(regs[r]&0x20))attacks++;
    }else if(r>=0xc0&&r<=0xc8)permitted=val<=0xf;
    else if((r>=0x20&&r<=0x9f)||(r>=0xe0&&val<=3))
        for(i=0;i<9;i++)if(o==op[i]||o==op[i]+3)permitted=1;
    assert(permitted);
    regs[r]=val;++writes;
}
static void muted(void)
{
    unsigned i;
    for(i=0;i<9;i++){
        assert(!(regs[0xb0+i]&0x20));
        assert((regs[0x40+op[i]]&63)==63);
        assert((regs[0x43+op[i]]&63)==63);
        assert((regs[0x80+op[i]]&15)==15);
        assert((regs[0x83+op[i]]&15)==15);
    }
    assert(regs[1]==0&&regs[8]==0&&regs[0xbd]==0);
}
static void replay(unsigned lim)
{
    SMF_EVENT e;
    unsigned n=0;
    int r;
    memset(regs,0,sizeof(regs));attacks=expected=writes=0;
    assert(smf_rewind());
    FMReset(wr,0);
    while((r=smf_next(&e))==1){
        unsigned long before=attacks;
        FMRender(e.ms,0);
        assert(FMEvent(&e,0)>=0);
        if((e.status&0xf0)==0x90&&e.data2)expected++;
        assert(attacks==expected);
        assert(attacks-before<=1);
        assert(FMKeys(0)+FMKeys(1)+FMKeys(2)<=9);
        if(++n==lim)break;
    }
    if(!lim)assert(r==0&&n==smf_event_count());
    FMMute(0);muted();
    printf("%u events; %lu source attacks == %lu key-ons; %lu writes; %lu stolen; all channels muted\n",
           n,expected,attacks,writes,FMStolen());
}
/* Isolated register-state assertions on a single note copied from the
 * provided file. Controller messages are not sent to an audio device. */
static void controllers(void)
{
    SMF_EVENT note,e;
    unsigned c,pitch0,att0;
    int r;
    assert(smf_rewind());
    do {
        r=smf_next(&note);
        assert(r==1);
    } while((note.status&0xf0)!=0x90||!note.data2||
            (note.status&15)==9||note.data1<48||note.data1>72);
    c=note.status&15;
    memset(regs,0,sizeof(regs));attacks=writes=0;
    FMReset(wr,0);assert(FMEvent(&note,0)==1);
    assert(attacks==1&&FMKeys(0)==1);
    pitch0=regs[0xa0]|((regs[0xb0]&31)<<8);
    att0=regs[0x43]&63;
    assert(att0<63);

    e=note;e.status=(unsigned char)(0xb0|c);e.data1=7;e.data2=0;
    assert(FMEvent(&e,0)==1&&(regs[0x43]&63)==63);
    e.data2=127;assert(FMEvent(&e,0)==1&&(regs[0x43]&63)==att0);
    e.status=(unsigned char)(0xe0|c);e.data1=e.data2=127;
    assert(FMEvent(&e,0)==1);
    assert((regs[0xa0]|((regs[0xb0]&31)<<8))!=pitch0&&attacks==1);
    e.status=(unsigned char)(0xb0|c);e.data1=121;e.data2=0;
    assert(FMEvent(&e,0)==1);
    assert((regs[0xa0]|((regs[0xb0]&31)<<8))==pitch0);

    e.data1=64;e.data2=127;assert(FMEvent(&e,0)==1);
    e=note;e.status=(unsigned char)(0x80|c);e.data2=0;
    assert(FMEvent(&e,0)==1&&(regs[0xb0]&32));
    e.status=(unsigned char)(0xb0|c);e.data1=64;e.data2=0;
    assert(FMEvent(&e,0)==1&&!(regs[0xb0]&32));
    /* All sound off also stops the release tail of an unkeyed voice. */
    e.data1=120;assert(FMEvent(&e,0)==1);
    assert((regs[0x40]&63)==63&&(regs[0x43]&63)==63);
    assert(attacks==1);
    FMMute(0);muted();
    puts("Controller state: volume, pitch/reset, sustain/lift, release-tail mute PASS");
}

int main(int argc,char **argv)
{
    long size;
    assert(argc==2);
    in=fopen(argv[1],"rb");assert(in);
    assert(!fseek(in,0,SEEK_END));size=ftell(in);assert(size>0);
    assert(smf_open_stream(rd,(SMF_ULONG)size)==1);
    replay(0);replay(100);replay(0);controllers(); /* completion, interruption, independent replay */
    smf_close();fclose(in);return 0;
}
