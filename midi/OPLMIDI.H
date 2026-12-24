#ifndef SIGNALDECK_OPLMIDI_H
#define SIGNALDECK_OPLMIDI_H

#include "SMF.H"
typedef void (*FM_WRITE)(unsigned char reg, unsigned char val, int play);

void FMReset(FM_WRITE writer, int play);
int FMEvent(const SMF_EVENT *e, int play);
void FMRender(unsigned long ms, int play);
void FMMute(int play);
unsigned FMKeys(unsigned group);
unsigned long FMStolen(void);
#endif
