#include "source-catalog.h"
#include <string.h>
static void be64(unsigned char *p,uint64_t v){for(unsigned i=0;i<8;i++)p[7-i]=(unsigned char)(v>>(i*8));}
static uint64_t read64(const unsigned char *p){uint64_t v=0;for(unsigned i=0;i<8;i++)v=v<<8|p[i];return v;}
static bool padded(const unsigned char *p,size_t n){size_t i=0;while(i<n&&p[i])i++;if(!i||i==n)return false;for(;i<n;i++)if(p[i])return false;return true;}
bool ag_home_source_catalog_encode(const ag_home_source_catalog *c,unsigned char *out,size_t cap,size_t *bytes){
 if(!out||!bytes||!ag_home_source_catalog_valid(c))return false;
 size_t n=AG_HOME_SOURCE_WIRE_HEADER+c->count*AG_HOME_SOURCE_WIRE_ITEM;if(cap<n)return false;
 unsigned char data[AG_HOME_SOURCE_WIRE_MAX]={0};memcpy(data,"AGS1",4);be64(data+8,c->revision);data[18]=(unsigned char)(c->count>>8);data[19]=(unsigned char)c->count;
 for(unsigned i=0;i<c->count;i++){
  const ag_home_source_item *s=&c->items[i];unsigned char *p=data+24+i*228;
  memcpy(p,s->id,strlen(s->id));memcpy(p+96,s->name,strlen(s->name));p[224]=(unsigned char)s->kind;
  p[225]=s->enabled|(s->signal_known<<1)|(s->signal<<2)|(s->active_known<<3)|(s->active<<4);
 }
 memcpy(out,data,n);*bytes=n;return true;
}
bool ag_home_source_catalog_decode(const unsigned char *data,size_t bytes,ag_home_source_catalog *out){
 if(!data||!out||bytes<24||bytes>AG_HOME_SOURCE_WIRE_MAX||memcmp(data,"AGS1",4))return false;
 for(unsigned i=4;i<8;i++)if(data[i])return false;
 for(unsigned i=20;i<24;i++)if(data[i])return false;
 unsigned count=(unsigned)((uint32_t)data[16]<<24|(uint32_t)data[17]<<16|(uint32_t)data[18]<<8|data[19]);
 if(count>AG_HOME_ACTION_MAX_SOURCES||bytes!=24+count*228)return false;
 ag_home_source_catalog c={.revision=read64(data+8),.count=count};
 for(unsigned i=0;i<count;i++){
  const unsigned char *p=data+24+i*228;ag_home_source_item *s=&c.items[i];
  if(!padded(p,96)||!padded(p+96,128)||p[225]&~31u||p[226]||p[227])return false;
  memcpy(s->id,p,96);memcpy(s->name,p+96,128);s->kind=(ag_home_source_kind)p[224];
  s->enabled=p[225]&1;s->signal_known=(p[225]>>1)&1;s->signal=(p[225]>>2)&1;s->active_known=(p[225]>>3)&1;s->active=(p[225]>>4)&1;
 }
 if(!ag_home_source_catalog_valid(&c))return false;
 *out=c;
 return true;
}
