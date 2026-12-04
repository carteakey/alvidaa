"""Executable host Plex Shell and exact private-command regressions; no vendor calls."""
import subprocess
import tempfile
import unittest
from pathlib import Path

import test_native_navigation as navigation

HERE = navigation.HERE

COMMAND = r'''
#include "alvidaa/c_api.h"
#include "native_session.hpp"
#include "native_ui_gate.hpp"
#include <atomic>
#include <cassert>
#include <fcntl.h>
#include <fstream>
#include <unistd.h>
#include <cstdio>
static bool plex_trial=true,stopping=false;
static bool plex_return_frame=false,plex_finish_requested=false,plex_finish_delivered=false;
static void report(const char*){}
static alvidaa_ui* native_ui;
static NativeSession* session;
static NativeUiGate ui_gate;
static uint64_t native_gesture;
static uint64_t now_ms(){return 1000;}
struct Owner {std::atomic<unsigned> frames{1};bool focus=true,stop=false;
 bool focused(){return focus;}bool cancelled(){return stop;}};
static Owner* application;
__COMMAND__
int main(int argc,char** argv){
 assert(argc==3);int output=open("/dev/null",O_WRONLY);assert(output>=0);assert(dup2(output,3)==3);if(output!=3)close(output);
 int a=open(argv[1],O_RDONLY|O_DIRECTORY),s=open(argv[2],O_RDONLY|O_DIRECTORY);assert(a>=0&&s>=0);
 std::ofstream(std::string(argv[2])+"/catalog.json")<<R"({"apps":[{"id":"TVChannels"},{"id":"42"}],"inputs":[]})";
 NativeSession owner([](const char*,unsigned,const char*){});session=&owner;Owner app;application=&app;
 enum launcher_key close_key;int close_down;assert(!plex_trial_finish_key(&close_key,&close_down));
 native_ui=alvidaa_ui_open_plex_trial(a,s,[](void*,int kind,const char* id,int selection){
  assert(kind==0&&std::string(id)=="42"&&selection==1);
  assert(ui_gate.select(1,native_gesture,now_ms(),application->focused()&&!application->cancelled()));
  session->select("42",now_ms());return 1;
 },nullptr);assert(native_ui);
 alvidaa_ui_resume(native_ui);
 // Presentation tick loads the real state catalog without rendering/vendor calls.
 const auto* ui=alvidaa_ui_presentation(native_ui);ui->poll(ui->context);
 assert(!plex_trial_command("ui-plex-trial 1 1"));owner.start(true);
 plex_trial=false;assert(!plex_trial_command("ui-plex-trial 1 1"));plex_trial=true;
 app.frames=0;assert(!plex_trial_command("ui-plex-trial 1 1"));app.frames=1;
 app.focus=false;assert(!plex_trial_command("ui-plex-trial 1 1"));app.focus=true;
 app.stop=true;assert(!plex_trial_command("ui-plex-trial 1 1"));app.stop=false;
 for(const char* bad:{"ui-select 1 1 42","ui-navigation 1 1 1 1","ui-plex-trial 2 1","ui-plex-trial 01 1","ui-plex-trial 1 1 extra","ui-plex-trial 1 6"})assert(!plex_trial_command(bad));
 for(unsigned i=1;i<=7;++i)assert(plex_trial_command("ui-plex-trial 1 "+std::to_string(i)));
 assert(owner.state()==NativeSession::Preparing&&owner.selection()=="42");
 assert(!plex_trial_command("ui-plex-trial 1 5"));assert(!stopping);
 assert(alvidaa_ui_close(native_ui));close(a);close(s);
}
'''

class NativePlexTrialTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        navigation.NativeNavigationTests.setUpClass()
        cls.build = navigation.NativeNavigationTests.build
        root = Path(cls.build.name)
        libs = subprocess.check_output(['pkg-config', '--libs', 'freetype2', 'harfbuzz'], text=True).split()
        objects = [str(root / (n + '.o')) for n in ['raster.c', 'gl_raster.c', 'shell.cpp', 'presentation.cpp', 'c_api.cpp']]
        includes = ['-I' + str(HERE / 'emulator/include'), '-I' + str(HERE)]
        source = (HERE / 'native_replacement.cpp').read_text().split('static bool plex_trial_command(', 1)[1].split('static bool ui_command(', 1)[0]
        command = root / 'plex-command.cpp'
        command.write_text(COMMAND.replace('__COMMAND__', 'static bool plex_trial_command(' + source))
        for name, file in [('shell', HERE / 'alvidaa/plex_trial_tests.cpp'), ('command', command)]:
            subprocess.run(['c++', '-std=c++11', '-DALVIDAA_NATIVE_UI', '-Wall', '-Wextra', '-Werror', *includes, str(file), *objects, *libs, '-lz', '-lm', '-ldl', '-lpthread', '-o', str(root / ('plex-' + name))], check=True, timeout=60)

    @classmethod
    def tearDownClass(cls):
        cls.build.cleanup()

    def test_shell_and_private_command(self):
        for name in ['success', 'not-first', 'maximum', 'wrap', 'artwork', 'wrong-app', 'absent', 'duplicate', 'locked', 'snapshot', 'stale', 'changed', 'disappeared', 'reordered', 'navigation-replay', 'denied', 'wrong-state', 'order', 'replay', 'command']:
            with self.subTest(name=name), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                (root / 'assets').mkdir(mode=0o700)
                (root / 'state').mkdir(mode=0o700)
                subprocess.run([str(Path(self.build.name) / ('plex-command' if name == 'command' else 'plex-shell')), *([] if name == 'command' else [name]), str(root / 'assets'), str(root / 'state')], check=True, capture_output=True, timeout=10)

    def test_launch_boundary_and_mode_isolation(self):
        source = (HERE / 'native_replacement.cpp').read_text()
        self.assertIn('if(plex_trial&&(kind!=0||!id||trial_app!=id||!native_gesture||session->generation()!=1))return 0;', source)
        self.assertIn('session->fail("plex-trial-launch-owner-lost")', source)
        self.assertIn('if(plex_trial)return 0; // Physical input cannot escape', source)
        self.assertIn('if(model_service&&(plex_trial||route!="42"', source)
        self.assertIn('if(navigation_only||plex_trial)return false;', source)
