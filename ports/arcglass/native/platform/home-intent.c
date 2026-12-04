#include "home-intent.h"
static uint16_t le16(const uint8_t *p){return (uint16_t)(p[0]|(uint16_t)p[1]<<8);}
static uint32_t le32(const uint8_t *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
bool ag_home_intent_record(ag_home_intent_decoder *d,const uint8_t *b,size_t bytes){
 if(!d||!b||bytes!=16)return false;
 uint16_t type=le16(b+8),code=le16(b+10);uint32_t value=le32(b+12);
 if(type==4&&code==4){d->matching_scan=value==AG_HOME_HID_SCAN;return false;}
 if(type==0){d->matching_scan=false;return false;}
 if(type!=1)return false;
 bool home=d->matching_scan&&code==AG_HOME_LINUX_CODE&&value==1;d->matching_scan=false;return home;
}
