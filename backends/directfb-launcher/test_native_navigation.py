"""Executable host-only navigation regressions; never loads vendor libraries."""
import re
import json
import subprocess
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
COMMAND_FIXTURE = r'''
#include "alvidaa/c_api.h"
#include "native_session.hpp"
#include <atomic>
#include <cassert>
#include <fcntl.h>
#include <unistd.h>
#include <cstdio>
static bool navigation_only=true,fmtv_enabled=true,stopping=false;
static alvidaa_ui* native_ui;
static NativeSession* session;
struct Owner {
 std::atomic<unsigned> frames{1};bool focus=true,stop=false;
 bool focused(){return focus;}bool cancelled(){return stop;}
};
static Owner* application;
static bool ui_command(const std::string& line){
__NATIVE_BRANCH__
 return false;
}
int main(int argc,char** argv){
 assert(argc==3);int output=open("/dev/null",O_WRONLY);assert(output>=0);assert(dup2(output,3)==3);if(output!=3)close(output);
 int a=open(argv[1],O_RDONLY|O_DIRECTORY),s=open(argv[2],O_RDONLY|O_DIRECTORY);assert(a>=0&&s>=0);
 native_ui=alvidaa_ui_open_navigation(a,s);assert(native_ui);
 NativeSession owner([](const char*,unsigned,const char*){});session=&owner;
 Owner app;application=&app;
 assert(!ui_command("ui-navigation 1 1 1 1"));owner.start(true);
 navigation_only=false;assert(!ui_command("ui-navigation 1 1 1 1"));navigation_only=true;
 app.frames=0;assert(!ui_command("ui-navigation 1 1 1 1"));app.frames=1;
 app.focus=false;assert(!ui_command("ui-navigation 1 1 1 1"));app.focus=true;
 app.stop=true;assert(!ui_command("ui-navigation 1 1 1 1"));app.stop=false;
 for(const char* bad:{"ui-select 1 1 42","ui-redraw 1 1","ui-navigation 2 1 1 1",
                     "ui-navigation 1 0 1 1","ui-navigation 1 1 4 1","ui-navigation 1 1 1 0",
                     "ui-navigation 1 1 1 1 extra","ui-navigation 01 1 1 1"})assert(!ui_command(bad));
 assert(ui_command("ui-navigation 1 1 1 1"));assert(ui_command("ui-navigation 1 2 1 0"));
 assert(ui_command("ui-navigation 1 3 4 1"));assert(ui_command("ui-navigation 1 4 4 0"));
 assert(!ui_command("ui-navigation 1 5 4 1"));assert(!ui_command("ui-navigation 1 4 4 0"));
 assert(!stopping);assert(alvidaa_ui_close(native_ui));close(a);close(s);
}
'''


class NativeNavigationTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.build = tempfile.TemporaryDirectory(prefix='native-navigation-build-')
        root = Path(cls.build.name)
        flags = subprocess.check_output(['pkg-config', '--cflags', 'freetype2', 'harfbuzz'], text=True).split()
        libs = subprocess.check_output(['pkg-config', '--libs', 'freetype2', 'harfbuzz'], text=True).split()
        includes = ['-I' + str(HERE / 'emulator/include'), '-I' + str(HERE)]
        objects = []
        for name in ['fmtv/raster.c', 'fmtv/gl_raster.c', 'alvidaa/shell.cpp', 'alvidaa/presentation.cpp', 'alvidaa/c_api.cpp', 'alvidaa/navigation_tests.cpp']:
            cpp = name.endswith('.cpp')
            obj = root / (Path(name).name + '.o')
            subprocess.run(['c++' if cpp else 'cc', '-std=c++11' if cpp else '-std=c11',
                            '-D_POSIX_C_SOURCE=200809L', '-O1', '-Wall', '-Wextra', '-Werror',
                            *includes, *flags, '-c', str(HERE / name), '-o', str(obj)], check=True, timeout=60)
            objects.append(str(obj))
        cls.binary = root / 'navigation-tests'
        subprocess.run(['c++', *objects, *libs, '-lz', '-lm', '-ldl', '-lpthread', '-o', str(cls.binary)], check=True, timeout=60)
        # Execute the exact native-only parser branch without vendor bootstrap.
        source = (HERE / 'native_replacement.cpp').read_text()
        branch = source.split('static bool ui_command(const std::string& line) {', 1)[1].split('#ifdef ALVIDAA_NATIVE_UI', 1)[1].split('#endif', 1)[0]
        command_source = root / 'private-command.cpp'
        command_source.write_text(COMMAND_FIXTURE.replace('__NATIVE_BRANCH__', branch))
        cls.command_binary = root / 'private-command'
        subprocess.run(['c++', '-std=c++11', '-Wall', '-Wextra', '-Werror', *includes,
                        str(command_source), *objects[:-1], *libs, '-lz', '-lm', '-ldl', '-lpthread', '-o', str(cls.command_binary)], check=True, timeout=60)

    @classmethod
    def tearDownClass(cls):
        cls.build.cleanup()

    def scenario(self, name):
        with tempfile.TemporaryDirectory(prefix='native-navigation-case-') as directory:
            root = Path(directory)
            assets, state = root / 'assets', root / 'state'
            assets.mkdir(mode=0o700)
            state.mkdir(mode=0o700)
            if name in ['normal-return', 'normal-return-recent']:
                (state / 'alvidaa-prefs.json').write_text(json.dumps({'alvidaa_recent_order': name.endswith('-recent')}))
                (state / 'alvidaa-prefs.json').chmod(0o600)
            if name in ['mutation', 'unexpected']:
                (state / 'alvidaa-prefs.json').write_text(json.dumps({'alvidaa_auto_switch': True}))
                (state / 'alvidaa-prefs.json').chmod(0o600)
            before = (state / 'alvidaa-prefs.json').read_bytes() if (state / 'alvidaa-prefs.json').exists() else None
            result = subprocess.run([str(self.binary), name, str(assets), str(state)], capture_output=True, text=True, timeout=10)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn(name + ' passed', result.stdout)
            after = (state / 'alvidaa-prefs.json').read_bytes() if (state / 'alvidaa-prefs.json').exists() else None
            if name not in ['normal', 'normal-return', 'normal-return-recent']:
                self.assertEqual(before, after)

    def test_native_private_command_parser_and_ownership(self):
        with tempfile.TemporaryDirectory(prefix='navigation-command-') as directory:
            root = Path(directory)
            (root / 'assets').mkdir(mode=0o700)
            (root / 'state').mkdir(mode=0o700)
            subprocess.run([str(self.command_binary), str(root / 'assets'), str(root / 'state')],
                           check=True, capture_output=True, timeout=10)

    def test_native_hard_mutation_guard_wiring(self):
        source = (HERE / 'native_replacement.cpp').read_text()
        self.assertIn('static int native_action(void*,int kind,const char* id,int physical) {\n    if(navigation_only)return 0;', source)
        self.assertIn('static void native_announce(void*,const char* text) {\n    if(navigation_only||plex_trial)return;', source)
        self.assertIn('if((!navigation_only||settings_trial)&&!plex_trial&&model_service&&settings_qualification.serializedWorkerReads)', source)
        self.assertIn('navigation_only=settings_trial||(argc==2&&!strcmp(argv[1],"--replacement-fmtv-navigation"));', source)
        self.assertIn('if(!navigation_only&&!plex_trial&&!stopping&&native_ui&&model_service', source)

    def test_production_has_no_legacy_scalar_write_bypass(self):
        source = (HERE / 'native_replacement.cpp').read_text()
        action = source.split('static int native_action(', 1)[1].split('\n}\n', 1)[0]
        self.assertNotIn('adjust_setting(', action)
        # Volume and mute keys while the launcher UI is suspended (an app or a
        # screen share) cannot use its settings adapter. Nothing else may bypass it.
        self.assertEqual(source.count('adjust_setting('), 2)
        self.assertEqual(len(re.findall(
            r'adjust_setting\((?:hk\.)?kind==(?:native_hotkeys::)?Kind::Mute\?1:0,', source)), 2)
        self.assertIn('if(kind!=0||!native_gesture||', action)

    def test_exact_sequence(self):
        self.scenario('sequence')

    def test_normal_mode_refuses_synthetic_but_keeps_physical(self):
        self.scenario('normal')

    def test_normal_owned_return_retains_app_identity(self):
        self.scenario('normal-return')

    def test_normal_owned_return_retains_identity_when_recent_sort_changes(self):
        self.scenario('normal-return-recent')

    def test_out_of_order_poisons_trial(self):
        self.scenario('order')

    def test_wrong_key_poisons_trial(self):
        self.scenario('wrong-key')

    def test_replay_poisons_trial(self):
        self.scenario('replay')

    def test_matching_release_required(self):
        self.scenario('release')

    def test_suspended_owner_refused(self):
        self.scenario('suspended')

    def test_mutation_speech_settings_and_physical_denied(self):
        self.scenario('mutation')

    def test_unexpected_private_state_refused(self):
        self.scenario('unexpected')

    def test_c_api_finite_sequence_and_guards(self):
        self.scenario('c-api')


if __name__ == '__main__':
    unittest.main()
