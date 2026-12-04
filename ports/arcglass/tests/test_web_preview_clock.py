from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[1]
class PreviewClockTests(unittest.TestCase):
    def test_full_idle_lease_animation_wakes_and_nonrenewable_expiry(self):
        source=r'''
#include "web-preview-clock.h"
#include "input.h"
#include <assert.h>
#include <limits.h>
#include <string.h>
int main(void){
 ag_web_preview_clock c;ag_web_preview_plan p;
 assert(ag_web_preview_clock_init(&c,0,45000));unsigned frames=0,idle=0;
 for(unsigned now=0;now<45000;now+=20){assert(ag_web_preview_clock_plan(&c,now,&p)&&!p.expired);if(p.draw)frames++;else{idle++;assert(p.wait_ms>0&&p.wait_ms<=20);}}
 assert(frames>0&&frames<12&&idle>2200);
 assert(ag_web_preview_clock_plan(&c,45000,&p)&&p.expired&&!p.draw&&!p.wait_ms);
 assert(!ag_web_preview_clock_changed(&c,45000));
 assert(ag_web_preview_clock_plan(&c,47000,&p)&&p.expired);
 ag_web_preview_clock before=c;ag_web_preview_plan old=p;
 assert(!ag_web_preview_clock_plan(&c,46000,&p)&&!memcmp(&c,&before,sizeof(c))&&!memcmp(&p,&old,sizeof(p)));
 assert(!ag_web_preview_clock_init(&c,INT64_MAX-10,11));
 assert(ag_web_preview_clock_init(&c,0,45000));frames=0;idle=0;
 for(unsigned now=0;now<45000;now+=20){
  if(now%2000==0)assert(ag_web_preview_clock_changed(&c,now));
  assert(ag_web_preview_clock_plan(&c,now,&p));if(p.draw)frames++;else idle++;
 }
 assert(frames<220&&idle>2000); // Most frames stay asleep despite repeated navigation.
 assert(ag_web_preview_clock_plan(&c,45000,&p)&&p.expired); // Input never renews the lease.
 ag_home_input input;ag_home_scene scene;ag_home_input_effect effect;
 assert(ag_web_preview_clock_init(&c,0,1000));assert(ag_home_scene_init(&scene,1,0));assert(ag_home_input_init(&input,0));assert(ag_home_input_scope(&input,1,true,0));
 assert(ag_home_input_native(&input,&scene,1,0xf00b,1,0,0,&effect)==AG_HOME_INPUT_UPDATED);
 bool held=false;
 for(unsigned now=20;now<=600;now+=20){
  assert(ag_web_preview_clock_plan(&c,now,&p));
  assert(ag_home_input_tick(&input,&scene,1,now,&effect)>=0);
  if(effect.hold_favorite){assert(now==600&&!held);held=true;assert(ag_web_preview_clock_changed(&c,now));assert(ag_web_preview_clock_plan(&c,now,&p)&&p.draw);}
 }
 assert(held);return 0;
}
'''
        with tempfile.TemporaryDirectory() as directory:
            c=Path(directory)/'clock.c';c.write_text(source);binary=Path(directory)/'clock'
            r=subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-Inative/prototype','-Inative/home','-Inative/platform',str(c),'native/prototype/web-preview-clock.c','native/home/input.c','native/home/scene.c','native/platform/native-key-symbols.c','-lm','-o',str(binary)],cwd=ROOT,capture_output=True,text=True,timeout=20)
            self.assertEqual(r.returncode,0,r.stderr)
            r=subprocess.run([str(binary)],capture_output=True,text=True,timeout=5);self.assertEqual(r.returncode,0,r.stderr)
