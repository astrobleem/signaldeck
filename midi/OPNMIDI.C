/* 26K FM + SSG General MIDI-family approximations. No generated sequence or
 * external sample data: one attack for each admitted incoming note-on.
 * Three FM tone channels, three SSG channels; percussion shares ONE noise
 * generator and occupies one SSG slot. SSG uses private GM-family attenuation
 * contours. Actual audio fidelity depends on the real chip. */
#include "OPNMIDI.H"
#include "LTMATH.H"
#include <string.h>
#define NVOICE 6U
#define NFM 3U
#define NONE 6U
typedef unsigned char U8;
typedef struct {
    U8 mult[4], level[4], attack, decay, sustain, release, feedback;
} PATCH;
/* Algorithm 4: two independent modulator/carrier pairs. YM2203 slot register
 * offsets 0,4,8,12 address operators 1,3,2,4; carriers are offsets 8 and 12.
 * Levels in 0.75dB TL units, rates/SL-RR are native OPN parameter values.
 * This editable bank is derived from GM family roles, not sample waveforms. */
static const PATCH patch[]={
 {{1,2,1,1},{26,35,12,24},31,12,5,0x78,3}, /* keys */
 {{3,4,1,1},{23,37,14,30},31,19,9,0x99,3}, /* mallet */
 {{1,2,1,2},{49,58,12,26},31,0,0,0x09,1}, /* organ */
 {{2,3,1,1},{26,40,14,26},30,13,4,0x68,3}, /* guitar */
 {{1,1,1,1},{19,35,10,28},31,9,3,0x57,4}, /* bass */
 {{1,2,1,1},{37,46,14,27},18,6,1,0x36,2}, /* strings */
 {{1,2,1,2},{36,48,13,30},21,5,1,0x36,2}, /* choir */
 {{1,1,1,2},{15,28,12,25},28,9,2,0x46,4}, /* brass */
 {{1,2,1,1},{30,41,14,29},25,9,3,0x46,3}, /* reed */
 {{2,3,1,1},{44,55,15,30},24,5,1,0x36,2}, /* pipe */
 {{1,2,1,1},{17,30,12,24},31,9,2,0x45,4}, /* lead */
 {{1,3,1,1},{40,50,14,30},16,4,1,0x27,2}, /* pad */
 {{3,4,1,2},{28,36,14,30},22,12,4,0x59,3}, /* effects */
 {{2,3,1,1},{25,37,13,26},30,12,5,0x78,3}, /* plucked */
 {{4,5,1,2},{24,37,14,30},31,20,14,0xa9,4}, /* percussive */
 {{2,5,1,1},{27,42,15,30},28,14,6,0x69,3}, /* effects */
 {{1,2,1,1},{12,35,10,28},31,15,4,0x68,4}, /* synth bass 1 */
 {{1,1,1,1},{23,38,10,28},31,6,0,0x37,3}, /* synth bass 2 */
 {{1,2,1,1},{44,52,14,26},31,3,0,0x37,1}, /* square-like lead */
 {{1,2,1,1},{13,26,13,22},31,11,3,0x47,4}, /* saw-like lead */
 {{1,1,1,2},{25,34,12,26},30,6,1,0x36,3} /* bass+lead */
};
enum { SSG_KEYS,SSG_BELL,SSG_ORGAN,SSG_PLUCK,SSG_BASS,SSG_SYN_BASS1,
       SSG_SYN_BASS2,SSG_PAD,SSG_CHOIR,SSG_REED,SSG_SQUARE,SSG_LEAD,
       SSG_BASSLEAD,SSG_HIT,SSG_KICK,SSG_SNARE,SSG_CLAP,SSG_E_SNARE,
       SSG_CLOSEDHAT,SSG_OPENHAT,SSG_CRASH,SSG_COUNT };
static const unsigned char ssgCurve[SSG_COUNT][16]={
 {0,1,2,3,4,5,6,6,6,6,6,6,6,6,6,6}, /* keys */
 {0,2,4,6,8,10,12,13,14,15,15,15,15,15,15,15}, /* bell */
 {2,1,0,0,0,0,0,0,0,0,0,0,0,0,0,0}, /* organ */
 {0,2,4,5,6,7,7,7,7,7,7,7,7,7,7,7}, /* pluck */
 {0,1,2,3,4,4,4,4,4,4,4,4,4,4,4,4}, /* bass */
 {0,2,3,4,5,5,5,5,5,5,5,5,5,5,5,5}, /* synth bass 1: punch */
 {0,0,1,1,2,2,2,2,2,2,2,2,2,2,2,2}, /* synth bass 2: held */
 {5,4,3,2,1,0,0,1,1,1,1,1,1,1,1,1}, /* pad */
 {3,2,1,0,0,1,1,2,2,2,2,2,2,2,2,2}, /* choir */
 {2,0,0,0,1,1,1,2,2,2,2,2,2,2,2,2}, /* pipes / reed / brass */
 {2,0,0,0,0,1,1,1,1,1,1,1,1,1,1,1}, /* square lead: swell */
 {0,1,2,3,4,4,4,4,4,4,4,4,4,4,4,4}, /* synth lead: punch */
 {1,0,0,1,2,3,3,3,3,3,3,3,3,3,3,3}, /* bass + lead */
 {0,3,6,9,12,15,15,15,15,15,15,15,15,15,15,15},
 {0,4,9,14,15,15,15,15,15,15,15,15,15,15,15,15}, /* kick */
 {0,3,7,11,15,15,15,15,15,15,15,15,15,15,15,15}, /* snare */
 {1,5,9,13,15,15,15,15,15,15,15,15,15,15,15,15}, /* hand clap */
 {0,2,5,9,13,15,15,15,15,15,15,15,15,15,15,15}, /* electric snare */
 {0,9,15,15,15,15,15,15,15,15,15,15,15,15,15,15}, /* closed/pedal hat */
 {0,1,3,6,8,10,12,14,15,15,15,15,15,15,15,15}, /* open hat */
 {2,2,3,4,5,6,7,8,9,10,11,12,13,14,15,15} /* cymbal */
};
static unsigned ssg_preset(unsigned program)
{
    static const unsigned char family[16]={
      SSG_KEYS,SSG_BELL,SSG_ORGAN,SSG_PLUCK,SSG_BASS,SSG_PAD,SSG_CHOIR,SSG_REED,
      SSG_REED,SSG_REED,SSG_LEAD,SSG_PAD,SSG_BELL,SSG_PLUCK,SSG_HIT,SSG_HIT
    };
    if(program==38)return SSG_SYN_BASS1;
    if(program==39)return SSG_SYN_BASS2;
    if(program==80)return SSG_SQUARE;
    if(program==87)return SSG_BASSLEAD;
    return family[(program&127U)>>3];
}
static unsigned ssg_drum(unsigned note)
{
    /* Shared 26K noise has one native noise period; choose only the
     * matching attenuation contour, not a Tandy PSG noise mode. */
    switch(note){
      case 35:case 36:return SSG_KICK;
      case 37:return SSG_HIT;
      case 38:return SSG_SNARE;
      case 39:return SSG_CLAP;
      case 40:return SSG_E_SNARE;
      case 42:case 44:return SSG_CLOSEDHAT;
      case 46:return SSG_OPENHAT;
      case 49:case 51:case 52:case 53:case 55:case 57:case 59:
        return SSG_CRASH;
      default:return SSG_HIT;
    }
}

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

static unsigned fm_preset(unsigned p)
{
    switch(p){
      case 38:return 16;
      case 39:return 17;
      case 80:return 18;
      case 81:return 19;
      case 87:return 20;
      default:return p>>3;
    }
}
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
        if(v[i].channel==9)m&=(U8)~(8U<<(i-NFM));
        else m&=(U8)~(1U<<(i-NFM));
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
    const PATCH *p=&patch[v[i].preset];
    for(k=0;k<4;k++){
        tl=p->level[k]+(k>=2?a:0);
        reg((U8)(0x40+k*4+i),(U8)(tl>127?127:tl),play);
    }
}
static void fm_program(unsigned i,int play)
{
    unsigned k,o;const PATCH *p=&patch[v[i].preset];
    for(k=0;k<4;k++){
        o=k*4+i;
        reg((U8)(0x30+o),p->mult[k],play);reg((U8)(0x50+o),p->attack,play);
        reg((U8)(0x60+o),p->decay,play);reg((U8)(0x70+o),p->sustain,play);
        reg((U8)(0x80+o),p->release,play);reg((U8)(0x90+o),0,play);
    }
    reg((U8)(0xb0+i),(U8)((p->feedback<<3)|4U),play);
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
    a=v[i].preset<SSG_COUNT?ssgCurve[v[i].preset][n]:15U;
    if(a==15){off(i,0,play);return;}
    a+=g?14U-((g-1U)*14U)/126U:15U;
    level=a>=15U?0:15U-a;
    v[i].level=(U8)level;
    reg((U8)(8+i-NFM),(U8)level,play);
}
static unsigned noise_period(unsigned n)
{
    /* Shared SSG noise: native period 1..31; low percussion is coarse,
     * snare/clap fast, hats fastest. No extra pitched or sample hit. */
    if(n==35||n==36)return 31;
    if(n==38||n==40)return 7;
    if(n==39)return 5;
    if(n==42||n==44||n==46)return 2;
    if(n==49||n==51||n==52||n==53||n==55||n==57||n==59)return 3;
    return 12;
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
            ++attacks[0];v[i].preset=(U8)fm_preset(cc->program);
            fm_program(i,play);pitch(i,step,play);key(i,1,play);
        }else{
            unsigned p;
            if(c==9){++attacks[2];p=ssg_drum(a);
                reg(6,(U8)noise_period(a),play);}
            else{++attacks[1];p=ssg_preset(cc->program);pitch(i,step,play);}
            v[i].preset=(U8)p;v[i].env_start=step;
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
