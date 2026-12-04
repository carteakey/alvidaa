from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[1]
class PreviewInputTests(unittest.TestCase):
    def test_sdk_domain_projection_rejection_and_actual_scene_navigation(self):
        code=r'''
#include "web-preview-input.h"
#include "input.h"
#include <assert.h>
#include <string.h>
static unsigned char b[8]={'A','G','W','1',0,0,1,0};
int main(void){
 unsigned char resume[8]={'A','G','V','1',0,0,0,2};uint32_t epoch=99;
 assert(ag_web_preview_resume_decode(resume,&epoch)&&epoch==2);
 for(unsigned next=0;next<65536;next++){resume[6]=(unsigned char)(next>>8);resume[7]=(unsigned char)next;epoch=99;assert(ag_web_preview_resume_decode(resume,&epoch)==(next==2));if(next!=2)assert(epoch==99);}
 resume[6]=0;resume[7]=2;for(unsigned i=0;i<6;i++){resume[i]^=1;epoch=99;assert(!ag_web_preview_resume_decode(resume,&epoch)&&epoch==99);resume[i]^=1;}
 assert(!ag_web_preview_resume_decode(NULL,&epoch)&&!ag_web_preview_resume_decode(resume,NULL));
 ag_web_preview_event e,old;memset(&old,0xa5,sizeof(old));
 for(unsigned sdk=0;sdk<65536;sdk++){
  b[4]=(unsigned char)sdk;b[5]=(unsigned char)(sdk>>8);e=old;
  int expected=sdk==37||sdk==39||sdk==38||sdk==40||sdk==13||sdk==8;
  assert(ag_web_preview_decode(b,&e)==expected);
  if(!expected)assert(!memcmp(&e,&old,sizeof(e)));
 }
 b[4]=39;b[5]=0;
 for(unsigned p=0;p<256;p++){b[6]=(unsigned char)p;e=old;assert(ag_web_preview_decode(b,&e)==(p>=1&&p<=3));}
 b[6]=1;for(unsigned i=0;i<4;i++){b[i]^=1;assert(!ag_web_preview_decode(b,&e));b[i]^=1;}
 b[7]=1;assert(!ag_web_preview_decode(b,&e));b[7]=0;
 b[4]=b[6]=0;assert(ag_web_preview_decode(b,&e)&&e.stop);
 ag_home_scene s;ag_home_input input;ag_home_input_effect effect;
 assert(ag_home_scene_init(&s,1,0)&&ag_home_input_init(&input,0)&&ag_home_input_scope(&input,1,1,0));
 unsigned keys[]={39,40,38,13,13},phases[]={1,1,1,1,2};
 for(unsigned i=0;i<5;i++){
  b[4]=(unsigned char)keys[i];b[6]=(unsigned char)phases[i];assert(ag_web_preview_decode(b,&e));
  assert(ag_home_input_native(&input,&s,1,e.symbol,e.type,e.flags,i+1,&effect)==AG_HOME_INPUT_UPDATED);
  if(i==0)assert(s.area==AG_HOME_AREA_DOCK&&s.index==1);
  if(i==1)assert(s.area==AG_HOME_AREA_GRID&&s.index==1);
  if(i==2)assert(s.area==AG_HOME_AREA_DOCK&&s.index==1);
 }
 assert(effect.activation.kind==AG_HOME_INTENT_FAVORITE&&effect.activation.index==1);
 return 0;
}
'''
        with tempfile.TemporaryDirectory() as directory:
            c=Path(directory)/'input.c';c.write_text(code);binary=Path(directory)/'input'
            build=subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-Inative/prototype','-Inative/home','-Inative/platform',str(c),'native/prototype/web-preview-input.c','native/home/input.c','native/home/scene.c','native/platform/native-key-symbols.c','-lm','-o',str(binary)],cwd=ROOT,capture_output=True,text=True,timeout=20)
            self.assertEqual(build.returncode,0,build.stderr)
            run=subprocess.run([str(binary)],capture_output=True,text=True,timeout=5);self.assertEqual(run.returncode,0,run.stderr)
