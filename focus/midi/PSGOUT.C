#include "PSGOUT.H"
#include <string.h>
void PSGMute(PSGOUT *out,LTP_U16 port,PSGWRITE write_byte,int play)
{
    unsigned i;
    for(i=0;i<4;i++){
        write_byte(port,(LTP_U8)(0x9f+(i<<5)),play);out->vol[i]=15;
    }
    memset(out->period,0,sizeof(out->period));out->noise=255;
}
void PSGFlush(PSGOUT *out,const MSYN *s,LTP_U16 port,PSGWRITE write_byte,unsigned attenuation,int play)
{
    unsigned i,p,v,limit=15-attenuation;
    for(i=0;i<3;i++){
        p=s->p[i];
        if(s->volume[i]<limit && p && p!=out->period[i]){
            write_byte(port,(LTP_U8)(0x80+(i<<5)+(p&15)),play);
            write_byte(port,(LTP_U8)(p>>4),play);out->period[i]=p;
        }
    }
    if(s->volume[3]<limit && s->noise!=out->noise){
        write_byte(port,(LTP_U8)(0xe0|s->noise),play);out->noise=(LTP_U8)s->noise;
    }
    for(i=0;i<4;i++){
        v=s->volume[i];
        v=v<limit?v+attenuation:15;
        if(v!=out->vol[i]){
            write_byte(port,(LTP_U8)(0x90+(i<<5)+v),play);out->vol[i]=(LTP_U8)v;
        }
    }
}
