#include "bindings.h"
#include <string.h>
static bool decimal(const char *s,uint64_t *out){
 if(!s||!*s||(s[0]=='0'&&s[1]))return false;uint64_t v=0;
 for(;*s;s++){if(*s<'0'||*s>'9'||v>(UINT64_MAX-(unsigned)(*s-'0'))/10)return false;v=v*10+(unsigned)(*s-'0');}*out=v;return true;
}
bool ag_home_bindings_parse(const char *data,size_t bytes,ag_home_action_catalog *out){
 if(!data||!out||!bytes||bytes>AG_HOME_BINDINGS_BYTES||data[bytes-1]!='\n')return false;
 char buffer[AG_HOME_BINDINGS_BYTES+1];for(size_t i=0;i<bytes;i++)if((data[i]<32&&data[i]!='\n')||data[i]>126)return false;
 memcpy(buffer,data,bytes);buffer[bytes]=0;ag_home_action_catalog result={0};unsigned line=0;bool seen[17]={0};
 for(char *p=buffer;*p;){char *end=strchr(p,'\n');if(!end)return false;*end=0;line++;
  if(line==1){if(strcmp(p,"arcglass-bindings 1"))return false;}
  else if(line==2){if(strncmp(p,"revision ",9)||!decimal(p+9,&result.revision)||!result.revision)return false;}
  else{
   bool favorite=!strncmp(p,"favorite ",9);unsigned prefix=favorite?9:4;if(!favorite&&strncmp(p,"app ",4))return false;
   char *index=p+prefix,*target=strchr(index,' ');if(!target)return false;*target++=0;
   uint64_t slot;if(!decimal(index,&slot)||slot>=(favorite?AG_HOME_FAVORITES:AG_HOME_APPS)||(!favorite&&(slot==1||slot==2||slot==10)))return false;
   unsigned identity=(unsigned)slot+(favorite?0:AG_HOME_FAVORITES);if(seen[identity]||!target[0]||strlen(target)>=AG_CONTROL_TARGET_BYTES)return false;seen[identity]=true;
   ag_home_action_binding *b=favorite?&result.favorites[slot]:&result.apps[slot];b->kind=AG_CONTROL_APP;strcpy(b->target,target);
  }p=end+1;
 }
 if(line<2||!ag_home_action_catalog_valid(&result))return false;*out=result;return true;
}
