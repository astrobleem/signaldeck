/* PC-9801-26/K, one hardware voice per admitted note. Algorithm 4 has
 * two independent pairs. In register order operators 1,3 are modulators
 * and 2,4 are carriers. A kit hit can use tone and/or the shared noise
 * generator on one SSG channel. No other sound device is required. */
#include "OPNMIDI.H"
#include "LTMATH.H"
#include "gm26.h"
#include <string.h>
#define NVOICE 6U
#define NFM 3U
#define NONE 6U
typedef unsigned char U8;
typedef struct {
    U8 program,volume,expression,sustain,modulation;
    unsigned bend;
} CHANNEL;
typedef struct {
    U8 active,held,channel,key,velocity,preset,level;
    unsigned ratio;
    SMF_ULONG born,env_start;
} VOICE;
static CHANNEL ch[16];
static VOICE v[NVOICE];
static U8 cache[0xb3],known[(0xb3+7)/8],mixer;
static SMF_ULONG last_step;
static U8 rendered,failed;
static K26_WRITE out;
static unsigned long attacks[3],stolen;

/* YM2203 has no OPN-A hardware LFO. Wheel is the original MIDI default
 * +/-2 semitones; shallow software modulation follows explicit CC1 only. */
static unsigned ratio_at(unsigned c,SMF_ULONG step)
{
    static const unsigned q12[17]={3649,3702,3756,3811,3866,3922,3979,4037,
       4096,4156,4216,4277,4340,4403,4467,4532,4598};
    static const signed char motion[8]={0,1,2,1,0,-1,-2,-1};
    unsigned idx=ch[c].bend>>10,part=ch[c].bend&1023U,r;
    int depth;
    r=q12[idx]+(unsigned)(((unsigned long)(q12[idx+1]-q12[idx])*part)/1024UL);
    depth=(int)(ch[c].modulation>>2)*motion[(unsigned)step&7U];
    return (unsigned)((int)r+depth);
}
static unsigned amp(unsigned i)
{
    unsigned a=(v[i].velocity*ch[v[i].channel].volume+63U)/127U;
    return (a*ch[v[i].channel].expression+63U)/127U;
}
static int raw(U8 r,U8 x,int play)
{
    /* Cache every successful write except the globally shared key register
     * and FNUM latch pairs. These always write explicitly. */
    if(out(r,x,play))return -1;
    if(r<sizeof(cache)){cache[r]=x;known[r>>3]|=(U8)(1U<<(r&7));}
    return 0;
}
static void force(U8 r,U8 x,int play)
{
    if(!failed&&raw(r,x,play))failed=1;
}
static void reg(U8 r,U8 x,int play)
{
    if(r<sizeof(cache)&&(known[r>>3]&(1U<<(r&7)))&&cache[r]==x)return;
    force(r,x,play);
}
static void key(unsigned i,int on,int play)
{
    force(0x28,(U8)(i|(on?0xf0:0)),play);
}
static void mix(int play)
{
    unsigned i;U8 m=(U8)((mixer&0xc0)|0x3f);
    for(i=NFM;i<NVOICE;i++)if(v[i].active){
        if(v[i].channel==9){
            const U8 *d=k26kit[v[i].key-35U];
            if(d[0])m&=(U8)~(8U<<(i-NFM));
            if(d[1] || d[2])m&=(U8)~(1U<<(i-NFM));
        }else m&=(U8)~(1U<<(i-NFM));
    }
    reg(7,m,play);
}
static void off(unsigned i,int hard,int play)
{
    unsigned k;
    if(i<NFM){
        key(i,0,play);
        if(hard)for(k=0;k<4;k++)reg((U8)(0x40+k*4+i),127,play);
    }else {
        reg((U8)(8+i-NFM),0,play);
        v[i].level=0;
    }
    v[i].active=v[i].held=0;
    if(i>=NFM)mix(play);
}
static int silence(int restore,int play)
{
    unsigned i,k;int error=0;
    /* Best effort despite an earlier BUSY/port error. Restore the original
     * mixer only after making all SSG levels zero. Never change I/O ports. */
    if(raw(7,(U8)((mixer&0xc0)|0x3f),play))error=1;
    for(i=0;i<NFM;i++){
        if(raw(0x28,(U8)i,play))error=1;
        for(k=0;k<4;k++)if(raw((U8)(0x40+k*4+i),127,play))error=1;
        if(raw((U8)(8+i),0,play))error=1;
    }
    if(restore&&!error&&raw(7,mixer,play))error=1;
    memset(v,0,sizeof(v));
    return error?-1:0;
}
int K26Reset(K26_WRITE writer,U8 saved_mixer,int play)
{
    unsigned i;
    out=writer;mixer=saved_mixer;failed=rendered=0;last_step=0;
    memset(ch,0,sizeof(ch));memset(known,0,sizeof(known));
    memset(attacks,0,sizeof(attacks));stolen=0;
    for(i=0;i<16;i++){
        ch[i].volume=ch[i].expression=127;ch[i].bend=8192;
    }
    if(silence(0,play))failed=1;
    return failed?-1:0;
}
int K26Mute(int play)
{
    return silence(1,play);
}
static unsigned attenuation(unsigned a)
{
    unsigned at=0;
    if(!a)return 127;
    while(a<64U){a<<=1;at+=8;}
    return at+((127U-a)>>3);
}
static void fm_gain(unsigned i,int play)
{
    unsigned k,a=attenuation(amp(i)),tl;
    const U8 *p=k26fm[v[i].preset]+2; /* TL of first operator */
    for(k=0;k<4;k++){
        tl=p[6*k]+(k>=2?a:0);
        reg((U8)(0x40+k*4+i),(U8)(tl>127?127:tl),play);
    }
}
static void fm_program(unsigned i,int play)
{
    unsigned k,o;
    const U8 *patch=k26fm[v[i].preset],*op=patch+1;
    for(k=0;k<4;k++,op+=6){
        o=k*4+i;
        reg((U8)(0x30+o),op[0],play);reg((U8)(0x50+o),op[2],play);
        reg((U8)(0x60+o),op[3],play);reg((U8)(0x70+o),op[4],play);
        reg((U8)(0x80+o),op[5],play);reg((U8)(0x90+o),0,play);
    }
    reg((U8)(0xb0+i),patch[0],play);
    fm_gain(i,play);
}
static void pitch(unsigned i,SMF_ULONG step,int play)
{
    /* Reset prescale=6: FM sample clock 3993600/72, phase accumulator
     * step = fnum*2^block/2 at unit multiplier; SSG clock=3993600/2,
     * period uses its /16 tone divider. Tables round equal-tempered
     * isolated pitch mappings, with no track content or note generation. */
    static const unsigned fnum[12]={618,655,694,735,779,825,874,926,981,1040,1102,1167};
    static const unsigned per[12]={15265,14408,13599,12836,12115,11436,10794,10188,9616,9076,8567,8086};
    unsigned keynum=v[i].key,oct=keynum/12,r=ratio_at(v[i].channel,step),f;
    int block=(int)oct-1;
    if(r==v[i].ratio)return;
    v[i].ratio=r;
    if(i<NFM){
        f=(unsigned)(((unsigned long)fnum[keynum%12]*r+2048UL)>>12);
        while(block<0){f=(f+1)>>1;++block;}
        /* Fit the upper hardware pitch range; fold only when an
         * additional octave cannot fit the 11-bit FNUM. */
        while(block>7){if(f<=1023U)f<<=1;--block;}
        if(f>2047U)f=2047U;
        /* High byte selects the shared FNUM latch, then low commits it.
         * Caching either write independently could use another voice's
         * latch, so only the complete per-voice ratio is cached. */
        force((U8)(0xa4+i),(U8)((block<<3)|(f>>8)),play);
        force((U8)(0xa0+i),(U8)f,play);
    }else{
        unsigned p=(unsigned)((per[keynum%12]+(oct?1U<<(oct-1):0U))>>oct);
        if(!p)p=1;
        f=(unsigned)(((unsigned long)p*4096UL+r/2)/r);
        while(f>4095U)f=(f+1)>>1; /* SSG cannot represent sub-30Hz tone. */
        if(!f)f=1;
        reg((U8)((i-NFM)*2),(U8)f,play);
        reg((U8)((i-NFM)*2+1),(U8)(f>>8),play);
    }
}
static void ssg_gain(unsigned i,SMF_ULONG step,int play)
{
    SMF_ULONG age=step-v[i].env_start;
    unsigned g=amp(i),a,level;
    unsigned n=age>15UL?15:(unsigned)age;
    a=k26curve[v[i].preset][n>>1];
    a=(n&1U)?(a&15U):(a>>4);
    if(a==15){off(i,0,play);return;}
    if(v[i].channel==9){
        const U8 *d=k26kit[v[i].key-35U];
        unsigned p=d[1]|((unsigned)d[2]<<8);
        if(p){
            /* Kit voices ignore wheel and CC1. Use the ratio field to
             * remember the last tone period; the initial cut lasts a step. */
            if(!n && d[3])p-=(unsigned)((unsigned long)p*d[3]/100UL);
            if(v[i].ratio!=p){
                v[i].ratio=p;
                reg((U8)((i-NFM)*2),(U8)p,play);
                reg((U8)((i-NFM)*2+1),(U8)(p>>8),play);
            }
        }
    }
    a+=g?14U-((g-1U)*14U)/126U:15U;
    level=a>=15U?0:15U-a;
    v[i].level=(U8)level;
    reg((U8)(8+i-NFM),(U8)level,play);
}
static unsigned choose(unsigned c,unsigned k)
{
    unsigned i,best=NONE,bass=NONE,ssg=0,p=ch[c].program;
    for(i=0;i<NVOICE;i++)if(v[i].active&&v[i].channel==c&&v[i].key==k)return i;
    if(c==9){
        for(i=NFM;i<NVOICE;i++)if(v[i].active&&v[i].channel==9)return i;
        for(i=NFM;i<NVOICE;i++)if(!v[i].active)return i;
    }else{
        /* Prefer SSG for square-lead/organ/pipe approximation or very high
         * notes; bass/complex timbres use FM first. Spill to either pool. */
        ssg=k>=112U||(k>=36U&&(p==80U||(p>=16U&&p<24U)||(p>=72U&&p<80U)));
        for(i=ssg?NFM:0;i<(ssg?NVOICE:NFM);i++)if(!v[i].active)return i;
        for(i=ssg?0:NFM;i<(ssg?NFM:NVOICE);i++)if(!v[i].active)return i;
    }
    for(i=c==9?NFM:0;i<NVOICE;i++)
        if(v[i].channel!=9&&v[i].held&&(bass==NONE||v[i].key<v[bass].key))bass=i;
    /* Reclaim pedal-released voice before a held one. Spare lowest held
     * key when possible; one percussion hit cannot evict FM channels. */
    for(i=c==9?NFM:0;i<NVOICE;i++){
        if(i==bass)continue;
        if(best==NONE||v[i].held<v[best].held||
           (v[i].held==v[best].held&&v[i].born<v[best].born))best=i;
    }
    ++stolen;return best==NONE?bass:best;
}
int K26Render(SMF_ULONG ms,int play)
{
    unsigned i;SMF_ULONG step=lt_div16(ms,55);
    if(failed)return -1;
    if(rendered&&last_step==step)return 0;
    rendered=1;last_step=step;
    for(i=0;i<NVOICE;i++)if(v[i].active){
        if(i>=NFM)ssg_gain(i,step,play);
        if(v[i].active&&v[i].channel!=9&&ch[v[i].channel].modulation)
            pitch(i,step,play);
    }
    return failed?-1:0;
}
int K26Event(const SMF_EVENT *e,int play)
{
    unsigned s=e->status&240U,c=e->status&15U,a=e->data1,b=e->data2,i;
    CHANNEL *cc=&ch[c];SMF_ULONG step=lt_div16(e->ms,55);
    if(failed||a>127U||b>127U)return -1;
    if(s==0x90U&&b){
        if(c==9&&(a<35U||a>81U))return 0;
        i=choose(c,a);if(i>=NVOICE)return -1;
        if(v[i].active||i<NFM)off(i,1,play);
        v[i].active=v[i].held=1;v[i].ratio=0;
        v[i].channel=(U8)c;v[i].key=(U8)a;v[i].velocity=(U8)b;v[i].born=e->ms;
        if(i<NFM){
            ++attacks[0];v[i].preset=cc->program;
            fm_program(i,play);pitch(i,step,play);key(i,1,play);
        }else{
            if(c==9){
                ++attacks[2];v[i].preset=(U8)(128U+a-35U);
                if(k26kit[a-35U][0])reg(6,k26kit[a-35U][0],play);
            }else{
                ++attacks[1];v[i].preset=cc->program;pitch(i,step,play);
            }
            v[i].env_start=step;
            ssg_gain(i,step,play);mix(play);
        }
    }else if(s==0x80U||s==0x90U){
        if(c==9&&(a<35U||a>81U))return 0;
        for(i=0;i<NVOICE;i++)if(v[i].active&&v[i].channel==c&&v[i].key==a){
            if(c!=9&&cc->sustain)v[i].held=0;else off(i,0,play);
        }
    }else if(s==0xc0U)cc->program=(U8)a;
    else if(s==0xe0U){
        cc->bend=a|(b<<7);
        if(c!=9)for(i=0;i<NVOICE;i++)if(v[i].active&&v[i].channel==c)pitch(i,step,play);
    }else if(s==0xb0U){
        if(a==7U||a==11U){
            if(a==7U)cc->volume=(U8)b;else cc->expression=(U8)b;
            for(i=0;i<NVOICE;i++)if(v[i].active&&v[i].channel==c){
                if(i<NFM)fm_gain(i,play);else ssg_gain(i,step,play);
            }
        }else if(a==1U){
            cc->modulation=(U8)b;
            if(c!=9)for(i=0;i<NVOICE;i++)if(v[i].active&&v[i].channel==c)pitch(i,step,play);
        }else if(a==64U){
            cc->sustain=(U8)(b>=64U);
            if(!cc->sustain)for(i=0;i<NVOICE;i++)
                if(v[i].active&&v[i].channel==c&&!v[i].held)off(i,0,play);
        }else if(a==120U||a==123U){
            for(i=0;i<NVOICE;i++)if((v[i].active||a==120U)&&v[i].channel==c){
                if(a==123U&&cc->sustain&&c!=9)v[i].held=0;else off(i,a==120U,play);
            }
        }else if(a==121U){
            cc->expression=127;cc->modulation=cc->sustain=0;cc->bend=8192;
            for(i=0;i<NVOICE;i++)if(v[i].active&&v[i].channel==c){
                if(!v[i].held)off(i,0,play);
                else{
                    if(i<NFM)fm_gain(i,play);else ssg_gain(i,step,play);
                    if(v[i].active&&c!=9)pitch(i,step,play);
                }
            }
        }else return 0; /* Pan/bank/effects/aftertouch/RPN not modeled. */
    }else return 0;
    return failed?-1:1;
}
unsigned K26Level(unsigned i)
{
    return i<NVOICE&&v[i].active?(i<NFM?4U:v[i].level):0;
}
unsigned long K26Attacks(unsigned kind){return kind<3?attacks[kind]:0;}
unsigned long K26Stolen(void){return stolen;}
