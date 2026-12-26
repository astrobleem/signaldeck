#include <stdio.h>
#include <string.h>
#include "midi/MIDISYN.H"
#define MSG(s,a,b) ((LTP_U32)(s)|((LTP_U32)(a)<<8)|((LTP_U32)(b)<<16))
static unsigned errors;
#define CHECK(c) do { if(!(c)){fprintf(stderr,"failed line %d: %s\n",__LINE__,#c);errors++;} } while(0)
static unsigned voice(MSYN *s,unsigned ch,unsigned note) {unsigned i; for(i=0;i<3;i++) if(s->note[i]&&s->channel[i]==ch&&s->key[i]==note+1)return i;return 3;}
int main(void) {
 MSYN s;unsigned k;MSReset(&s);
 CHECK(!MSMessageDeferred(&s,0,MSG(0xc0,80,0)));
 CHECK(!MSMessageDeferred(&s,0,MSG(0xb0,1,127)));
 CHECK(!MSMessageDeferred(&s,0,MSG(0x90,60,100)));
 k=voice(&s,0,60);CHECK(k<3);if(k<3)CHECK(s.voice[k].modulation==127);
 CHECK(!MSMessageDeferred(&s,1,MSG(0xb0,1,64)));
 if(k<3)CHECK(s.voice[k].modulation==64);
 CHECK(!MSMessageDeferred(&s,2,MSG(0xb0,121,0)));
 if(k<3)CHECK(s.voice[k].modulation==0);
 CHECK(!MSMessageDeferred(&s,3,MSG(0xb0,1,100)));
 CHECK(!MSMessageDeferred(&s,4,MSG(0x80,60,0)));
 CHECK(!MSMessageDeferred(&s,5,MSG(0xc1,80,0)));
 CHECK(!MSMessageDeferred(&s,5,MSG(0x91,61,100)));
 k=voice(&s,1,61);CHECK(k<3);if(k<3)CHECK(s.voice[k].modulation==0);
 CHECK(!MSMessageDeferred(&s,6,MSG(0xb1,1,44)));
 CHECK(!MSMessageDeferred(&s,7,MSG(0x91,61,100)));
 k=voice(&s,1,61);if(k<3)CHECK(s.voice[k].modulation==44);
 CHECK(!MSMessageDeferred(&s,8,MSG(0xb9,1,99)));
 CHECK(!MSMessageDeferred(&s,8,MSG(0x99,38,100)));
 CHECK(s.voice[3].modulation==99);
 CHECK(!MSMessageDeferred(&s,9,MSG(0xb9,121,0)));
 CHECK(s.voice[3].modulation==0);
 CHECK(!MSMessageDeferred(&s,10,MSG(0xb1,121,0)));
 if(k<3)CHECK(s.voice[k].modulation==0);
 CHECK(s.modulation[0]==100);
 if(errors){printf("%u controller checks failed\n",errors);return 1;}
 puts("Controller modulation inherited, isolated, retriggered and reset correctly");return 0;
}
