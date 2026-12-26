/* Twin PSG router. Each note is assigned to exactly one physical voice.
 * Both chips receive controllers, not duplicate notes. No generated music. */
#include "TWINPSG.H"
#include "MIDIMSG.H"
#include <string.h>
static unsigned key(const MSYN *s,unsigned i)
{
    return s->key[i] ? s->key[i]-1 : s->note[i];
}
static unsigned active(const MSYN *s)
{
    return !!s->note[0]+!!s->note[1]+!!s->note[2];
}
void MTReset(MTWIN *t,LTP_U16 bank)
{
    unsigned c;
    memset(t->stamp,0,sizeof(t->stamp));t->serial=0;
    for(c=0;c<2;c++){
        MSReset(&t->chip[c]); MSSpeakerMode(&t->chip[c],2);
        MSBank(&t->chip[c],bank);
    }
}
void MTRender(MTWIN *t,LTP_U32 ms)
{
    MSRender(&t->chip[0],ms);MSRender(&t->chip[1],ms);
}
/* Both chips are full. Return the global oldest released voice first;
 * otherwise preserve the lowest key across all six voices. */
static unsigned victim(const MTWIN *t)
{
    unsigned i,c,v=6,bass=0;
    for(c=0;c<2;c++)for(i=0;i<3;i++){
        unsigned n=c*3+i;
        if(t->chip[c].released[i] &&
           (v==6 || t->stamp[c][i]<t->stamp[v/3][v%3]))v=n;
        if(key(&t->chip[c],i)<key(&t->chip[bass/3],bass%3))bass=n;
    }
    if(v!=6)return v;
    for(c=0;c<2;c++)for(i=0;i<3;i++){
        unsigned n=c*3+i;
        if(n!=bass && (v==6 || t->stamp[c][i]<t->stamp[v/3][v%3]))v=n;
    }
    return v;
}
LTP_U16 MTMessage(MTWIN *t,LTP_U32 ms,LTP_U32 value)
{
    unsigned s=(unsigned)value&240,ch=(unsigned)value&15;
    unsigned a=((unsigned)value>>8)&255,b=(unsigned)(value>>16)&255;
    unsigned c,i,n0,n1,v;
    MSYN *voice;
    if(!MSValidMessage(value,2))return 1;
    if(s!=0x90 || !b){
        /* Forward releases and per-channel controllers to both sets. */
        if(MSMessageDeferred(&t->chip[0],ms,value))return 1;
        return MSMessageDeferred(&t->chip[1],ms,value);
    }
    if(ch==9){
        /* Retrigger the same drum, otherwise find the second free noise
         * channel; reclaim a released or oldest one only if both are busy. */
        if(t->chip[0].noiseNote==a)c=0;
        else if(t->chip[1].noiseNote==a)c=1;
        else if(!t->chip[0].noiseNote)c=0;
        else if(!t->chip[1].noiseNote)c=1;
        else if(t->chip[0].released[3]!=t->chip[1].released[3])
            c=t->chip[0].released[3]?0:1;
        else c=t->stamp[0][3]<=t->stamp[1][3]?0:1;
        if(MSMessageDeferred(&t->chip[c],ms,value))return 1;
        t->stamp[c][3]=++t->serial;return 0;
    }
    for(c=0;c<2;c++)for(i=0;i<3;i++)
        if(t->chip[c].note[i] && t->chip[c].channel[i]==ch &&
           key(&t->chip[c],i)==a)goto chosen;
    n0=active(&t->chip[0]);n1=active(&t->chip[1]);
    if(n0<3 || n1<3)c=n0<=n1?0:1;
    else{
        v=victim(t);c=v/3;i=v%3;voice=&t->chip[c];
        /* Only this victim is freed; the existing renderer takes the
         * normal first free slot (there is exactly one). */
        voice->note[i]=0;voice->volume[i]=voice->baseVolume[i]=15;
        voice->released[i]=0;MSInvalidate(voice);
    }
chosen:
    voice=&t->chip[c];
    if(MSMessageDeferred(voice,ms,value))return 1;
    for(i=0;i<3;i++)if(voice->note[i] && voice->channel[i]==ch &&
       key(voice,i)==a){t->stamp[c][i]=++t->serial;return 0;}
    return 1;
}
