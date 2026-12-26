/* MIDI event playback on one YM3812. No sequence generator, no I/O outside
 * the caller's writer. The GM family timbres are 2-operator approximations.
 * All attacks are driven by incoming note-on events. Rhythm uses pitched FM
 * percussion approximations on the same nine channels, no second chip. */
#include "OPLMIDI.H"
#include <string.h>

#define NVOICE 9
#define NCHAN 16
#define NOSLOT 9

typedef unsigned char U8;
typedef struct {
    U8 mc, cc, ml, cl, ma, ca, mr, cr, mw, cw, fb;
} PATCH;

/* GM families, one preset per eight programs. Operators: characteristic,
 * level, attack/decay, sustain/release, waveform and feedback/connection.
 * The six final entries are percussive, one-shot envelopes. */
static const PATCH patch[] = {
    {0x21,0x21,0x24,0x05,0xf2,0xf2,0x76,0x68,0,0,0x04}, /* piano */
    {0x22,0x21,0x20,0x04,0xe4,0xf4,0x86,0x88,0,0,0x06}, /* mallet */
    {0x21,0x21,0x16,0x05,0xf0,0xf0,0x05,0x05,0,0,0x01}, /* organ */
    {0x22,0x21,0x28,0x04,0xd3,0xf3,0x75,0x66,0,0,0x06}, /* guitar */
    {0x21,0x21,0x1b,0x03,0xf3,0xf2,0x67,0x57,0,0,0x08}, /* bass */
    {0x21,0x21,0x22,0x04,0x64,0x74,0x35,0x36,0,0,0x04}, /* strings */
    {0x21,0x22,0x20,0x07,0x84,0x94,0x25,0x26,0,0,0x05}, /* ensemble */
    {0x21,0x21,0x15,0x04,0xa3,0xb2,0x34,0x35,0,0,0x0a}, /* brass */
    {0x21,0x21,0x2a,0x05,0x92,0x94,0x35,0x36,0,1,0x06}, /* reed */
    {0x22,0x21,0x32,0x05,0x84,0xb3,0x45,0x35,0,0,0x02}, /* pipe */
    {0x21,0x21,0x13,0x04,0xf2,0xf2,0x33,0x34,1,0,0x08}, /* lead */
    {0x22,0x21,0x26,0x06,0x44,0x54,0x27,0x28,0,0,0x03}, /* pad */
    {0x23,0x21,0x20,0x08,0x65,0x75,0x46,0x47,1,0,0x06}, /* effects */
    {0x23,0x21,0x19,0x06,0xf4,0xe4,0x65,0x66,0,0,0x04}, /* ethnic */
    {0x02,0x01,0x1c,0x05,0xf8,0xf5,0x78,0x8a,0,0,0x06}, /* percussion */
    {0x2f,0x21,0x2b,0x08,0x85,0xa5,0x66,0x67,1,0,0x08}, /* effects */
    {0x01,0x01,0x10,0x02,0xf7,0xf6,0x9c,0x9b,0,0,0x0a}, /* kick */
    {0x0f,0x03,0x04,0x07,0xf9,0xf8,0xab,0xab,1,0,0x0e}, /* snare/clap */
    {0x0f,0x0b,0x0a,0x09,0xfb,0xfa,0xbc,0xbc,1,1,0x0e}, /* short hat */
    {0x03,0x01,0x14,0x05,0xf7,0xf6,0x8c,0x9b,0,0,0x08}, /* tom */
    {0x0d,0x07,0x07,0x09,0xf5,0xf6,0x69,0x7a,1,1,0x0e}, /* cymbal */
    {0x05,0x01,0x1d,0x06,0xf5,0xf5,0x88,0x98,0,0,0x06}  /* other */
};
typedef struct {
    U8 program, volume, expression, sustain, modulation;
    unsigned bend;
} CHANNEL;
typedef struct {
    U8 active, held, channel, key, velocity, preset, pitch, high;
    unsigned long born, until;
} VOICE;
static CHANNEL ch[NCHAN];
static VOICE v[NVOICE];
static U8 cache[256], known[32];
static const U8 op[NVOICE] = {0,1,2,8,9,10,16,17,18};
static unsigned long stolen;
static FM_WRITE write_reg;

static void reg(U8 r,U8 val,int play)
{
    unsigned i=r>>3,m=1U<<(r&7);
    if((known[i]&m)&&cache[r]==val)return;
    known[i]|=(U8)m;cache[r]=val;
    write_reg(r,val,play);
}
static void off(unsigned i,int hard,int play)
{
    reg((U8)(0xb0+i),(U8)(v[i].high&0x1f),play);
    if(hard){
        reg((U8)(0x40+op[i]),0x3f,play);
        reg((U8)(0x43+op[i]),0x3f,play);
        reg((U8)(0x80+op[i]),0x0f,play);
        reg((U8)(0x83+op[i]),0x0f,play);
    }
    v[i].active=v[i].held=0;
}
void FMMute(int play)
{
    unsigned i;
    for(i=0;i<NVOICE;i++)off(i,1,play);
    reg(0xbd,0,play);
    reg(0x08,0,play);
    reg(0x01,0,play);
}
void FMReset(FM_WRITE writer,int play)
{
    unsigned i;
    write_reg=writer;stolen=0;
    memset(ch,0,sizeof(ch));memset(v,0,sizeof(v));memset(known,0,sizeof(known));
    for(i=0;i<NCHAN;i++){
        ch[i].volume=ch[i].expression=127;
        ch[i].bend=8192;
    }
    FMMute(play);reg(0x01,0x20,play);
}
static U8 volume(unsigned i,U8 base)
{
    VOICE *voice=&v[i];
    unsigned amp,att=0;
    CHANNEL *c=&ch[voice->channel];
    amp=(voice->velocity*c->volume+63U)/127U;
    amp=(amp*c->expression+63U)/127U;
    if(!amp)return 63;
    /* TL is logarithmic in 0.75 dB units (8 steps per amplitude halving). */
    while(amp<64U){amp<<=1;att+=8;}
    att+=(127U-amp)>>3;
    att+=(base&63);
    return (U8)((base&0xc0)|(att>63?63:att));
}
static void gain(unsigned i,int play)
{
    const PATCH *p=&patch[v[i].preset];
    reg((U8)(0x40+op[i]),(p->fb&1)?volume(i,p->ml):p->ml,play);
    reg((U8)(0x43+op[i]),volume(i,p->cl),play);
}
static void modulate(unsigned i,int play)
{
    const PATCH *p=&patch[v[i].preset];
    U8 vib=ch[v[i].channel].modulation>=32?0x40:0;
    if(v[i].channel==9)vib=0;
    reg((U8)(0x20+op[i]),(U8)(p->mc|vib),play);
    reg((U8)(0x23+op[i]),(U8)(p->cc|vib),play);
}
static void pitch(unsigned i,int play)
{
    /* YM3812 standard 3.579545 MHz clock; middle C at block 4.
     * Q12 ratios cover the General MIDI default +/-2-semitone wheel. */
    static const unsigned fnum[12]={345,365,387,410,434,460,488,517,548,580,614,651};
    static const unsigned factor[17]={3649,3702,3756,3811,3866,3922,3979,4037,
        4096,4156,4216,4277,4340,4403,4467,4532,4598};
    VOICE *voice=&v[i];
    unsigned bend=voice->channel==9?8192:ch[voice->channel].bend;
    unsigned idx=bend>>10,part=bend&1023U,ratio;
    unsigned f;
    int block=(int)(voice->pitch/12)-1;
    ratio=factor[idx]+(unsigned)(((unsigned long)(factor[idx+1]-factor[idx])*part)/1024UL);
    f=(unsigned)(((unsigned long)fnum[voice->pitch%12]*ratio+2048UL)>>12);
    while(block<0){f=(f+1)>>1;++block;}
    /* Use the available top-octave capacity before folding out-of-range
     * notes, as the actual device cannot reproduce pitches above its range. */
    while(block>7){if(f<=511)f<<=1;--block;}
    if(f>1023)f=1023;
    voice->high=(U8)((f>>8)|(block<<2)|0x20);
    reg((U8)(0xa0+i),(U8)f,play);
    reg((U8)(0xb0+i),voice->high,play);
}
static void program(unsigned i,int play)
{
    const PATCH *p=&patch[v[i].preset];
    unsigned o=op[i];
    modulate(i,play);gain(i,play);
    reg((U8)(0x60+o),p->ma,play);reg((U8)(0x63+o),p->ca,play);
    reg((U8)(0x80+o),p->mr,play);reg((U8)(0x83+o),p->cr,play);
    reg((U8)(0xe0+o),p->mw,play);reg((U8)(0xe3+o),p->cw,play);
    reg((U8)(0xc0+i),p->fb,play);
}
static unsigned find_voice(unsigned channel,unsigned key)
{
    unsigned i,best=NOSLOT;
    for(i=0;i<NVOICE;i++)if(v[i].active&&v[i].channel==channel&&v[i].key==key)
        return i;
    for(i=0;i<NVOICE;i++)if(!v[i].active)return i;
    /* Steal a pedal-deferred note before a still-held note; otherwise oldest.
     * A bounded pool never leaves a stolen note keyed. */
    for(i=0;i<NVOICE;i++){
        if(best==NOSLOT||v[i].held<v[best].held||
           (v[i].held==v[best].held&&v[i].born<v[best].born))best=i;
    }
    ++stolen;return best;
}
static void drum(VOICE *voice,unsigned k,unsigned long ms)
{
    unsigned p=21,n=k,span=180;
    if(k==35||k==36){p=16;n=36;span=180;}
    else if(k==38||k==40||k==39){p=17;n=55;span=140;}
    else if(k==42||k==44){p=18;n=75;span=80;}
    else if(k==41||k==43||k==45||k==47||k==48||k==50){p=19;n=k;span=200;}
    else if(k==46||k==49||k==51||k==52||k==53||k==55||k==57||k==59){
        p=20;n=70;span=350;
    }
    voice->preset=(U8)p;voice->pitch=(U8)n;voice->until=ms+span;
}
void FMRender(unsigned long ms,int play)
{
    unsigned i;
    for(i=0;i<NVOICE;i++)if(v[i].active&&v[i].channel==9&&ms>=v[i].until)off(i,0,play);
}
int FMEvent(const SMF_EVENT *e,int play)
{
    unsigned s=e->status&0xf0,c=e->status&15,a=e->data1,b=e->data2,i;
    CHANNEL *channel=&ch[c];
    if(a>127||b>127)return -1;
    FMRender(e->ms,play);
    if(s==0x90&&b){
        i=find_voice(c,a);
        off(i,1,play);
        v[i].active=v[i].held=1;v[i].channel=(U8)c;v[i].key=(U8)a;
        v[i].velocity=(U8)b;v[i].preset=channel->program>>3;v[i].pitch=(U8)a;
        v[i].born=e->ms;
        if(c==9)drum(&v[i],a,e->ms);
        program(i,play);pitch(i,play);return 1;
    }
    if(s==0x80||s==0x90){
        for(i=0;i<NVOICE;i++)if(v[i].active&&v[i].channel==c&&v[i].key==a) {
            if(c!=9&&channel->sustain)v[i].held=0;
            else off(i,0,play);
        }
        return 1;
    }
    if(s==0xc0){channel->program=(U8)a;return 1;}
    if(s==0xe0){
        channel->bend=a|(b<<7);
        for(i=0;i<NVOICE;i++)if(v[i].active&&v[i].channel==c&&c!=9)pitch(i,play);
        return 1;
    }
    if(s!=0xb0)return 0;
    if(a==7||a==11){
        if(a==7)channel->volume=(U8)b;else channel->expression=(U8)b;
        for(i=0;i<NVOICE;i++)if(v[i].active&&v[i].channel==c)gain(i,play);
    }else if(a==1){
        channel->modulation=(U8)b;
        for(i=0;i<NVOICE;i++)if(v[i].active&&v[i].channel==c)modulate(i,play);
    }else if(a==64){
        channel->sustain=(U8)(b>=64);
        if(!channel->sustain)
            for(i=0;i<NVOICE;i++)if(v[i].active&&v[i].channel==c&&!v[i].held)off(i,0,play);
    }else if(a==120||a==123){
        for(i=0;i<NVOICE;i++)if(v[i].channel==c&&(a==120||v[i].active)){
            if(a==123&&channel->sustain&&c!=9)v[i].held=0;else off(i,a==120,play);
        }
    }else if(a==121){
        channel->expression=127;channel->modulation=channel->sustain=0;channel->bend=8192;
        for(i=0;i<NVOICE;i++)if(v[i].active&&v[i].channel==c){
            if(!v[i].held)off(i,0,play);
            else{gain(i,play);modulate(i,play);pitch(i,play);}
        }
    }else return 0; /* Mono FM: bank, pan, effects, aftertouch, RPN not modeled. */
    return 1;
}
unsigned FMKeys(unsigned group)
{
    unsigned i,n=0;
    if(group<3)for(i=group*3;i<group*3+3;i++)if(v[i].active)++n;
    return n;
}
unsigned long FMStolen(void){return stolen;}
