/* Single-voice PIT 2 GM renderer. C89, one instance per playback process.
 * Include once. No port access, allocation or floating-point operations.
 * Call sp_begin(tick) BEFORE events, sp_render() AFTER them, every 20 ms.
 * Tick must increase within a song. Signal Deck limits it to 30000.
 */
#ifndef SP_PITPLAY_H
#define SP_PITPLAY_H
#include "pitgm.h"
#include <string.h>
#define SP_SLOTS 12
typedef struct {
    SpU8 pc, volume, expression, pedal, wheel;
    signed char bend;
} SpChan;
typedef struct {
    unsigned short born;
    SpU8 state, channel, key, note, pc, velocity, rank, gate;
} SpKey;
typedef struct {
    unsigned short born;
    SpU8 active, index, velocity, used;
} SpHit;
static struct {
    SpChan ch[16];
    SpKey keys[SP_SLOTS];
    SpHit hit;
    unsigned short tick, lastcut;
    SpU8 arp,limit;
} sp;
static void sp_reset(unsigned arp)
{
    unsigned i;
    memset(&sp,0,sizeof(sp));
    sp.arp=(SpU8)(arp!=0);
    sp.lastcut=(unsigned short)65520U;
    for(i=0;i<16;i++)sp.ch[i].volume=sp.ch[i].expression=127;
}
static void sp_begin(unsigned tick){sp.tick=(unsigned short)tick;}

/* A selected note retains its program until release. Effective loudness
 * ranks candidates. It never controls a PWM signal. */
static void sp_rank(SpKey *v)
{
    const SpChan *c=sp.ch+v->channel;
    unsigned g,score;
    if(!c->volume||!c->expression){v->rank=0;return;}
    g=v->velocity;
    if(c->volume<127)g=(g*c->volume+64U)>>7;
    if(c->expression<127)g=(g*c->expression+64U)>>7;
    score=1U+(v->key>>1)+(g>>2);
    if(v->pc>=112)score+=34U; /* effects and tuned percussion */
    else if(v->pc<32||v->pc>=40)score+=84U;
    if(v->pc>=80&&v->pc<88)score+=12U;
    if(v->state==2)score=(score>>3)+1;
    v->rank=(SpU8)score;
}
static void sp_on(unsigned ch,unsigned key,unsigned vel)
{
    SpKey *v,*reuse=0,*victim=sp.keys;
    unsigned i;
    for(i=0,v=sp.keys;i<sp.limit;++i,++v){
        if(!v->state){if(!reuse)reuse=v;continue;}
        if(v->channel==ch&&v->key==key){reuse=v;break;}
        if(sp.limit==SP_SLOTS&&(v->rank<victim->rank||
           (v->rank==victim->rank&&v->born<victim->born)))victim=v;
    }
    if(!reuse&&sp.limit<SP_SLOTS)reuse=sp.keys+sp.limit++;
    if(!reuse&&(!sp.ch[ch].volume||!sp.ch[ch].expression))return;
    v=reuse?reuse:victim;
    v->channel=(SpU8)ch;v->key=(SpU8)key;
    v->state=1;v->pc=sp.ch[ch].pc;v->born=sp.tick;
    v->velocity=(SpU8)vel;v->gate=sp_tone[v->pc].gate;
    while(key<36)key+=12;
    while(key>95)key-=12;
    v->note=(SpU8)key;
    sp_rank(v);
}
static int sp_event(unsigned status,unsigned a,unsigned b)
{
    unsigned s=status&240U,c=status&15U,i;
    SpChan *h=sp.ch+c;
    SpKey *v;
    SpHit *hit=&sp.hit;
    if(status<128U||status>239U||a>127U||b>127U)return -1;
    if(s==144U&&b){
        if(c!=9){sp_on(c,a,b);return 1;}
        if(a<35||a>81)return 0;
        if(!h->volume||!h->expression)return 1;
        i=a-35;
        if(hit->active&&hit->born==sp.tick){
            unsigned q=sp_pri[hit->index];
            if(q>sp_pri[i]||(q==sp_pri[i]&&
               (hit->velocity>b||(hit->velocity==b&&hit->index<i))))return 1;
        }
        hit->active=1;hit->used=0;hit->index=(SpU8)i;
        hit->velocity=(SpU8)b;hit->born=sp.tick;
        return 1;
    }
    if(s==128U||s==144U){
        if(c==9)return a>=35&&a<=81; /* kit sounds run to their own gate */
        for(i=0,v=sp.keys;i<sp.limit;++i,++v)
            if(v->state==1&&v->channel==c&&v->key==a){
                if(h->pedal){v->state=2;sp_rank(v);}
                else v->state=(SpU8)(v->born==sp.tick?3:0);
                break;
            }
        return 1;
    }
    if(s==192U){h->pc=(SpU8)a;return 1;}
    if(s==224U){
        /* Default pitch wheel range is two semitones either way. */
        h->bend=(signed char)((int)((b+1U)>>1)-32);
        return 1;
    }
    if(s!=176U)return 0;
    switch(a){
    case 1:h->wheel=(SpU8)((b+8U)>>4);return 1;
    case 7:h->volume=(SpU8)b;break;
    case 11:h->expression=(SpU8)b;break;
    case 64:h->pedal=(SpU8)(b>=64);break;
    case 121:h->expression=127;h->pedal=h->wheel=0;h->bend=0;break;
    case 120:case 123:break;
    default:return 0;
    }
    if(c==9){
        if(a==120||a==123||!h->volume||!h->expression)hit->active=0;
        return 1;
    }
    for(i=0,v=sp.keys;i<sp.limit;++i,++v)if(v->state&&v->channel==c){
        if(a==120)v->state=0;
        if(a==123)v->state=(SpU8)(h->pedal?2:0);
        if(v->state==2&&!h->pedal)v->state=0;
        if(v->state)sp_rank(v);
    }
    return 1;
}

/* Linear interpolation between adjacent PIT divisors. The table covers
 * indices 24..108. The product fits an unsigned 16-bit register. */
static unsigned sp_period(int pitch)
{
    unsigned i,r,p;
    if(pitch<384)pitch=384;
    if(pitch>1712)pitch=1712;
    i=((unsigned)pitch>>4)-24U;
    r=(unsigned)pitch&15U;p=sp_div[i];
    return p-(((p-sp_div[i+1])*r+8U)>>4);
}
static unsigned sp_sound(const SpKey *v)
{
    static const signed char wave[10]={0,3,5,5,3,0,-3,-5,-5,-3};
    static const signed char rough[16]={27,-17,12,-29,8,33,-10,21,-26,5,-32,19,3,-13,31,-21};
    const SpTone *p=&sp_tone[v->pc];
    const SpChan *h=&sp.ch[v->channel];
    unsigned age=sp.tick-v->born,a=p->start&15U,d=p->decay;
    unsigned kind=p->start>>4,depth=h->wheel;
    int q=((int)v->note<<4)+h->bend;
    int shift=p->bend;
    if(age>=a){
        unsigned t=age-a;
        if(t>=d)shift=0;
        else shift=(shift*(int)(d-t))/(int)d;
    }
    if(age<a){
        switch(kind){
        case SP_HAMMER:q+=192;break;
        case SP_CHIME:q+=304;break;
        case SP_PLUCK:q+=112;break;
        case SP_BITE:q+=32;break;
        case SP_AIR:q+=152+rough[age]*3;break;
        case SP_BOW:q-=13;break;
        case SP_GROWL:q+=rough[age]*2;break;
        case SP_SWELL:q-=18;break;
        case SP_THUD:q+=96;break;
        case SP_FIFTH:q+=112;break;
        case SP_CHIRP:q-=120;break;
        default:break;
        }
    }
    if(kind==SP_BITE&&age==a)return 0;
    if(kind==SP_PLUCK&&age==a+1U)return 0;
    if(kind==SP_TREM&&age%9U==8U)return 0;
    if(kind==SP_ECHO&&(age==12||age==13||age==26||age==27))return 0;
    if(kind==SP_GRIT)q+=rough[age&15U]*6;
    if(kind==SP_WOBBLE)q+=wave[(age>>1)%10U]*11;
    if(kind==SP_CHIRP)q+=wave[age%10U]*13;
    if(kind==SP_BOW&&age>=a&&age<a+d)q+=6;
    if(age>=((unsigned)p->vib>>4))depth+=p->vib&15U;
    if(depth)q+=((int)depth*wave[age%10U])/5;
    return sp_period(q+shift);
}
static unsigned sp_render(void)
{
    SpKey *v,*lead=0,*second=0,*low=0;
    SpHit *kit=&sp.hit;
    unsigned i,age,rank=0;
    for(i=0,v=sp.keys;i<sp.limit;++i,++v){
        unsigned s;
        if(!v->state)continue;
        age=sp.tick-v->born;
        if((v->gate&&age>=v->gate)||(v->state==3&&age)){
            v->state=0;continue;
        }
        if(!v->rank)continue;
        s=v->rank;
        if(age<2U)s+=12U;
        if(!lead||s>rank||(s==rank&&v->key>lead->key)){
            second=lead;lead=v;rank=s;
        }else if(!second||v->rank>second->rank)second=v;
        if(sp.arp&&(!low||v->key<low->key))low=v;
    }
    while(sp.limit&&!sp.keys[sp.limit-1].state)--sp.limit;
    if(kit->active){
        unsigned j=kit->index,start=sp_offset[j],t=sp.tick-kit->born;
        unsigned n=sp_offset[j+1]-start;
        if(t>=n)kit->active=0;
        else{
            /* A drummer can borrow at most two frames every 160 ms.
             * A fresh melodic attack wins. Skip masked hits, never queue. */
            if(!t){
                if(!lead)kit->used=3;
                else if(sp_pri[j]>=2&&kit->velocity>=48&&
                       (unsigned)(sp.tick-lead->born)>=2U&&
                       (unsigned short)(sp.tick-sp.lastcut)>=8U){
                    kit->used=(SpU8)(sp_pri[j]-1);
                    sp.lastcut=sp.tick;
                }
            }
            if(lead&&(kit->used==3||(unsigned)(sp.tick-lead->born)<2U))
                kit->used=0;
            if(kit->used==3||t<kit->used){
                unsigned key=sp_steps[start+t];
                if(key)return sp_div[key-24U];
                if(!lead)return 0;
            }
        }
    }
    if(!lead)return 0;
    if(sp.arp&&second){
        /* A 240 ms cycle favors the lead. Only held input keys qualify. */
        unsigned phase=(sp.tick-lead->born)%12U;
        if(phase>=6&&phase<9&&second->state==1)lead=second;
        else if(phase>=9&&low&&low!=second&&low->state==1)lead=low;
    }
    return sp_sound(lead);
}
#endif
