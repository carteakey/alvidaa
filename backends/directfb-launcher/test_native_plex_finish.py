"""Actual native finish handlers + window/model lifecycle; host fake display only."""
import subprocess
import tempfile
import unittest
from pathlib import Path

import test_native_plex_trial as trial

HERE = trial.HERE
FIXTURE = r'''
#include "alvidaa/c_api.h"
#include "native_session.hpp"
#include "native_ui_gate.hpp"
#include <atomic>
#include <cassert>
#include <fcntl.h>
#include <fstream>
#include <unistd.h>
#include <cstdio>
static bool plex_trial=true,navigation_only=false,stopping=false;
// The copied production code also mentions the journey trial; it is off in this fixture.
static bool journey_trial=false;
struct JourneyState {unsigned step=0,generation=0;std::string target;bool failed=false,finish_requested=false,finish_delivered=false;};
static JourneyState journey_state;
static bool plex_return_frame=false,plex_finish_requested=false,plex_finish_delivered=false;
static alvidaa_ui* native_ui;
static NativeSession* session;
static NativeUiGate ui_gate;
static uint64_t native_gesture;
static uint64_t now_ms(){return 1000;}
static void report(const char*){}
static int race=0,acknowledged=0;
struct Owner {std::atomic<unsigned> frames{1};bool focus=true,stop=false;
 bool focused(){return focus;}bool cancelled(){return stop||stopping;}
 void released(){++acknowledged;}void finish(){stop=true;}};
static Owner* application;
extern "C" int plex_window_run(launcher_input,int(*)(void*,int),void(*)(void),void(*)(void));
extern "C" void plex_window_loss(void);
static bool native_settings_ownership(bool=false){if(race==1)application->focus=false;if(race==2)stopping=true;if(race==3)plex_window_loss();return true;}
static int wait_ms(unsigned){assert(false);return 0;}
static std::atomic<bool> app_input_armed{false};
static void volume_tick(bool){}
__PREPARE__
__COMMAND__
__PRESENTED__
static bool window_clean;
static void released(){window_clean=true;}
static int finish_input(enum launcher_key* key,int* down){
 assert(plex_return_frame);assert(plex_trial_command("ui-plex-finish 2"));
 assert(!plex_trial_command("ui-plex-finish 2"));
 assert(plex_trial_finish_key(key,down)==1);assert(*key==LAUNCH_HOME&&*down==1);
 assert(plex_trial_finish_key(key,down)==0);return 1;
}
int main(int argc,char** argv){
 assert(argc==4);race=atoi(argv[3]);int output=open("/dev/null",O_WRONLY);assert(output>=0);assert(dup2(output,3)==3);if(output!=3)close(output);
 int a=open(argv[1],O_RDONLY|O_DIRECTORY),s=open(argv[2],O_RDONLY|O_DIRECTORY);assert(a>=0&&s>=0);
 std::ofstream(std::string(argv[2])+"/catalog.json")<<R"({"apps":[{"id":"42"}],"inputs":[]})";
 NativeSession owner([](const char*,unsigned,const char*){});session=&owner;Owner app;application=&app;owner.start(true);
 native_ui=alvidaa_ui_open_plex_trial(a,s,[](void*,int,const char*,int){session->select("42",1000);return 1;},nullptr);assert(native_ui);
 assert(!plex_trial_command("ui-plex-finish 2"));
 for(unsigned i=1;i<=5;++i)assert(plex_trial_command("ui-plex-trial 1 "+std::to_string(i)));
 owner.admission(1,true,1000);owner.released(1,true,1000);owner.observation(1,"none",0,true,1000);
 owner.launched(1,true,1000);owner.observation(1,"42",1,true,1000);owner.returned(1,"42",2,true);
 assert(owner.generation()==2);assert(alvidaa_ui_suspend(native_ui));alvidaa_ui_resume(native_ui);
 assert(!plex_trial_command("ui-plex-finish 2")); // No presented generation-2 frame yet.
 DFBResult result=plex_window_run(finish_input,native_prepare_release,presented,released);
 assert((result==DFB_OK)==(race==0));assert(window_clean==(race==0));
 int resumes=0;
 do {
__OUTER__
  ++resumes;
 }while(false);
 assert(resumes==0&&owner.terminal());assert(acknowledged==(race==0));
 assert((result==DFB_OK)==(race==0));assert(plex_finish_delivered);
 assert(alvidaa_ui_close(native_ui));close(a);close(s);
}
'''


class NativePlexFinishTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        trial.NativePlexTrialTests.setUpClass()
        cls.build = trial.NativePlexTrialTests.build
        root = Path(cls.build.name)
        source = (HERE / 'native_replacement.cpp').read_text()
        command = 'static bool plex_trial_command(' + source.split('static bool plex_trial_command(', 1)[1].split('static bool ui_command(', 1)[0]
        prepare = 'static int native_prepare_release(' + source.split('static int native_prepare_release(', 1)[1].split('struct NativeSettingCache', 1)[0]
        presented = 'static void presented() {' + source.split('static void presented() {', 1)[1].split('static bool window_clean;', 1)[0]
        outer = source.split('        // A signal/focus loss racing graceful settlement', 1)[1].split('        if(!application->resume_owned())', 1)[0]
        outer = '// A signal/focus loss racing graceful settlement' + outer
        (root / 'finish.cpp').write_text(FIXTURE.replace('__PREPARE__', prepare).replace('__COMMAND__', command).replace('__PRESENTED__', presented).replace('__OUTER__', outer))
        window = (HERE / 'test_window.c').read_text()
        init = window.split('int main(int argc,char **argv){', 1)[1].split(' const struct launcher_clock timing=', 1)[0]
        support = window.split('int main(int argc,char **argv){', 1)[0] + r'''
static void (*onframe)(void),(*onrelease)(void);
static void shown(void){++frames;onframe();}
static void settled(void){release_confirmed=1;onrelease();}
static DFBResult draw_ui(IDirectFBSurface* s,int w,int h,void* c){(void)s;(void)w;(void)h;(void)c;return DFB_OK;}
static int poll_ui(void* c){(void)c;return 0;}
void plex_window_loss(void){event_index=0;focus_loss=1;}
int plex_window_run(launcher_input input,int(*prepare)(void*,int),void(*frame)(void),void(*release)(void)){
''' + init + r'''
 reset();event_index=3;onframe=frame;onrelease=release;
 const struct launcher_clock clock={now,cancelled,wait_time,shown,settled};
 const struct launcher_presentation ui={draw_ui,poll_ui,NULL,prepare,NULL,NULL};
 int result=launcher_run_owned_ui(&root,1,100,&clock,input,&ui);closed();return result;
}
DFBResult launcher_draw(IDirectFBSurface* s,int w,int h,const struct launcher_model* m){(void)s;(void)w;(void)h;(void)m;return DFB_OK;}
'''
        (root / 'window-support.c').write_text(support)
        includes = ['-I' + str(HERE / 'emulator/include'), '-I' + str(HERE)]
        objects = []
        for file in [root / 'window-support.c', HERE / 'window.c', HERE / 'model.c']:
            obj = root / (file.name + '.finish.o')
            subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', *includes, '-c', str(file), '-o', str(obj)], check=True, timeout=30)
            objects.append(str(obj))
        objects += [str(root / (n + '.o')) for n in ['raster.c', 'gl_raster.c', 'shell.cpp', 'presentation.cpp', 'c_api.cpp']]
        libs = subprocess.check_output(['pkg-config', '--libs', 'freetype2', 'harfbuzz'], text=True).split()
        cls.binary = root / 'finish'
        subprocess.run(['c++', '-std=c++11', '-DALVIDAA_NATIVE_UI', '-Wall', '-Wextra', '-Werror', *includes, str(root / 'finish.cpp'), *objects, *libs, '-lz', '-lm', '-ldl', '-lpthread', '-o', str(cls.binary)], check=True, timeout=60)

    @classmethod
    def tearDownClass(cls):
        cls.build.cleanup()

    def test_real_window_close_and_native_settlement_races(self):
        for race in range(4):
            with self.subTest(race=race), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                (root / 'assets').mkdir(mode=0o700)
                (root / 'state').mkdir(mode=0o700)
                subprocess.run([str(self.binary), str(root / 'assets'), str(root / 'state'), str(race)], check=True, capture_output=True, timeout=10)
