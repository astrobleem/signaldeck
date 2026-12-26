/* Shared register emission; distinct latch/cache state for each chip. */
#ifndef PSGOUT_H
#define PSGOUT_H
#include "MIDISYN.H"
#define PSG_PRIMARY 0x00c0U
#define PSG_SECONDARY 0x02c0U
typedef struct {
    LTP_U16 period[3];
    LTP_U8 vol[4],noise;
} PSGOUT;
typedef void (*PSGWRITE)(LTP_U16,LTP_U8,int);
void PSGMute(PSGOUT *,LTP_U16 port,PSGWRITE,int play);
/* Output-only attenuation; authored voice state is never modified. */
void PSGFlush(PSGOUT *,const MSYN *,LTP_U16 port,PSGWRITE,unsigned attenuation,int play);
#endif
