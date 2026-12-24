#ifndef SIGNALDECK_OPNMIDI_H
#define SIGNALDECK_OPNMIDI_H
#include "SMF.H"
/* Pure event renderer on one reset-default 3.9936 MHz YM2203. Writer returns
 * zero for success; no port I/O, clock, file, sample, or sequence generation
 * is done here. On failure stop normal writes, but attempt all mute writes. */
typedef int (*K26_WRITE)(unsigned char reg,unsigned char val,int play);
int K26Reset(K26_WRITE writer,unsigned char saved_mixer,int play);
int K26Event(const SMF_EVENT *e,int play); /* 1 mapped, 0 skipped, -1 failed */
int K26Render(SMF_ULONG ms,int play);
int K26Mute(int play);
unsigned K26Level(unsigned row); /* 0..2 keyed operators (0/4); 3..5 SSG level */
unsigned long K26Attacks(unsigned kind); /* 0 FM, 1 SSG tone, 2 SSG noise */
unsigned long K26Stolen(void);
#endif
