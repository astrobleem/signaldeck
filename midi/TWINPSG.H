/* Two independent SN76489 voice sets driven from one MIDI event stream. */
#ifndef TWINPSG_H
#define TWINPSG_H
#include "MIDISYN.H"
typedef struct {
    MSYN chip[2];
    LTP_U32 stamp[2][4], serial;
} MTWIN;
void MTReset(MTWIN *, LTP_U16 bank);
void MTRender(MTWIN *, LTP_U32 ms);
LTP_U16 MTMessage(MTWIN *, LTP_U32 ms, LTP_U32 value);
#endif
