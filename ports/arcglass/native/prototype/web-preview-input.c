#include "web-preview-input.h"
#include <string.h>
bool ag_web_preview_resume_decode(const uint8_t b[8],uint32_t *epoch){
 if(!b||!epoch||memcmp(b,"AGV1",4))return false;
 uint32_t next=(uint32_t)b[4]<<24|(uint32_t)b[5]<<16|(uint32_t)b[6]<<8|b[7];
 if(next!=2)return false;
 *epoch=next;
 return true;
}
bool ag_web_preview_decode(const uint8_t b[8],ag_web_preview_event *out){
 if(!b||!out||memcmp(b,"AGW1",4)||b[7])return false;
 ag_web_preview_event e={.sdk=(uint16_t)(b[4]|(uint16_t)b[5]<<8),.phase=b[6]};
 if(!e.sdk&&!e.phase){e.stop=true;*out=e;return true;}
 if(e.phase<1||e.phase>3)return false;
 switch(e.sdk){case 37:e.symbol=0xf000;break;case 39:e.symbol=0xf001;break;
 case 38:e.symbol=0xf002;break;case 40:e.symbol=0xf003;break;
 case 13:e.symbol=0xf00b;break;case 8:e.symbol=0xf048;break;default:return false;}
 e.type=e.phase==2?2:1;e.flags=e.phase==3?0x400:0;*out=e;return true;
}
