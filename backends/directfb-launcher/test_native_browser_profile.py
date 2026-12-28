"""Strict C++11 synthetic browser transport, receipts and empty production registry."""
import json
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent


class NativeBrowserProfileTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which('c++'), 'C++ compiler required')
    def test_keyboard_navigation_and_editing(self):
        fixture = r'''#include "browser_keyboard.hpp"
#include <cassert>
int main(){
    using namespace browser_keyboard;
    Keyboard k;
    Json p;
    assert(picojson::parse(p,R"({"keyWords":"a😀b","cursorPositionOffset":3,"inputType":"password"})").empty());
    k.open(p);
    auto scene=k.draw();
    std::string bytes(scene.bytes.begin(),scene.bytes.end());
    assert(bytes.find("😀")==std::string::npos && bytes.find("***|*")!=std::string::npos);
    KeyPaths paths;
    assert(paths.admit(1,2,1000) && !paths.admit(1,1,1010));
    assert(paths.admit(1,2,1100) && !paths.admit(1,1,1110));
    assert(paths.admit(2,1,1120) && paths.admit(2,1,1130) && !paths.admit(2,2,1140));
    assert(paths.admit(1,1,1600));
    k.row=0;
    k.column=10;
    assert(k.select()==9 && k.text=="ab");
    k.row=1;k.column=0;k.select();
    assert(k.text=="aqb");
    Json msg;
    assert(picojson::parse(msg,k.reply(2)).empty());
    assert(msg.get("params").get("cursorPositionOffset").get<double>()==-1);
    assert(msg.get("DestAppID").to_str()=="16");
    k.app="tile_jellyfin";
    assert(picojson::parse(msg,k.reply(2)).empty() && msg.get("DestAppID").to_str()=="tile_jellyfin");
    k.row=3;k.column=0;
    assert(k.select()==0 && k.upper);
    k.column=4;
    assert(k.select()==2 && k.text=="aqVb");
    k.row=4;k.column=0;
    assert(k.select()==0 && k.symbols==1);
    k.row=3;k.column=0;
    assert(k.select()==0 && k.symbols==2);
    k.move(-1,0);
    assert(k.column==int(k.rows[3].size())-1);
    k.row=4;k.column=5;
    assert(k.select()==10);
    k.move(0,1);
    assert(k.row==0);
    assert(picojson::parse(p,R"({"maxLength":1,"showInput":true})").empty());
    k.open(p);
    assert(!k.upper && !k.password && k.deferred);
    assert(k.select()==2 && k.select()==0);
    for(int mode=0;mode<3;++mode){
        k.symbols=mode;
        k.layout();
        for(int i=0;i<5;++i){
            k.move(0,1);
            for(size_t j=0;j<k.rows[k.row].size();++j){
                k.move(1,0);
                assert(k.draw().count>30);
            }
        }
    }
}
'''
        with tempfile.TemporaryDirectory() as directory:
            binary = Path(directory) / 'keyboard'
            subprocess.run(['c++', '-std=c++11', '-Wall', '-Wextra', '-Werror', '-I', str(HERE),
                            '-x', 'c++', '-', '-o', str(binary)], input=fixture, text=True,
                           check=True, timeout=30)
            subprocess.run([str(binary)], check=True, timeout=5)

    def test_entry_reply_line_limits(self):
        source = (HERE / 'native_replacement.cpp').read_text()
        expression = source.split('}else if(line.size()<', 1)[1].split(')line+=bytes[i];', 1)[0]
        fixture = '''#include <cassert>
#include <string>
#include "native_browser_profile.hpp"
bool accepts(const std::string& packet, bool model_service=true) {
    std::string line;
    for(char c:packet) {
        if(line.size()<LIMIT) line+=c; else return false;
    }
    return true;
}
int main() {
    assert(accepts("model-app-reply 1 1 "+std::string(1024,'a')));
    assert(accepts("model-profile-app-reply 1 app:9001 1 "+std::string(8192,'a')));
    assert(!accepts("model-app-reply 1 1 "+std::string(8352,'a')));
    assert(!accepts("model-profile-app-reply 1 app:9001 1 "+std::string(8352,'a')));
    assert(!accepts("model-app-replyX "+std::string(200,'a')));
    assert(!accepts("model-snapshot "+std::string(200,'a')));
    assert(!accepts("model-app-reply 1 1 "+std::string(200,'a'), false));
    assert(accepts("model-launch 1 100 98 "+std::string(24000,'a')));
    assert(!accepts("model-launch 1 100 98 "+std::string(24832,'a')));
    assert(!accepts("model-launch 1 100 98 "+std::string(200,'a'), false));
}
'''.replace('LIMIT', expression)
        compiler = shutil.which('c++')
        if not compiler:
            self.skipTest('C++ compiler required')
        with tempfile.TemporaryDirectory() as directory:
            cpp = Path(directory) / 'limits.cpp'
            binary = Path(directory) / 'limits'
            cpp.write_text(fixture)
            build = subprocess.run([compiler, '-std=c++11', '-Wall', '-Wextra', '-Werror', '-I', str(HERE),
                                    str(cpp), '-o', str(binary)], capture_output=True, text=True, timeout=30)
            self.assertEqual(build.returncode, 0, build.stderr)
            subprocess.run([str(binary)], check=True, timeout=5)

    def test_native_browser_profile_transport(self):
        compiler = shutil.which('c++')
        if not compiler:
            self.skipTest('C++ compiler required')
        with tempfile.TemporaryDirectory() as directory:
            binary = Path(directory) / 'native_browser_profile_tests'
            build = subprocess.run([
                compiler, '-std=c++11', '-Wall', '-Wextra', '-Werror', '-pthread',
                '-I' + str(HERE), str(HERE / 'native_browser_profile_tests.cpp'),
                '-ldl', '-o', str(binary)], capture_output=True, text=True, timeout=30)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(binary)], capture_output=True, text=True, timeout=5)
            self.assertEqual(run.returncode, 0, run.stderr)
            rows = [json.loads(line) for line in run.stdout.splitlines()]
            payload = next(row['payload'] for row in rows if row['stage'] == 'test-launch')
            self.assertEqual(payload, {
                'id': '9001', 'name': 'browser', 'pid': '206', 'appType': 'browserType',
                'url': 'https://synthetic.invalid/app', 'type': 'store', 'resolution': '1080P',
                'reason': 4, 'option': {'resolution': '1080P', 'startby': '',
                    'AppConfigs': '{"synthetic":true}\n', 'appStartTime': 100,
                    'grayURL': '', 'preload': 0},
                'issuer': '', 'isGameApp': False, 'ExitBy': '', 'starttime': payload['starttime']})
            self.assertGreater(payload['starttime'], 0)
            # native-model-refused is a route-free diagnostic by design
            # (native_model_service.hpp refuse): fixed op/reason literals only.
            native = [row for row in rows if row['stage'].startswith('native-') and row['stage'] != 'native-model-refused']
            self.assertTrue(native)
            for row in native[:-1]:
                self.assertEqual(row['route'], 'app:9001')
                self.assertEqual(row['generation'], 1)
            self.assertNotIn('route', native[-1])  # genuine owned continuation to default Plex
            snapshots = [row for row in native[:-1] if row['stage'] == 'native-model-snapshot']
            self.assertFalse(snapshots[0]['policy'])
            self.assertFalse(snapshots[0]['appPolicy']['privacy'])
            for row in snapshots[1:]:
                self.assertTrue(row['policy'])
                evidence = row['appPolicy']
                self.assertEqual(evidence['route'], row['route'])
                self.assertEqual(evidence['generation'], row['generation'])
                self.assertEqual(evidence['revision'], row['revision'])
                self.assertEqual(evidence['profileSha256'], 'a' * 64)
                self.assertTrue(all(evidence[k] for k in ('privacy', 'consent', 'resources', 'ownership', 'profile')))
            submitted = next(row for row in native if row['stage'] == 'native-model-submitted')
            self.assertTrue(any(row['stage'] == 'native-model-event' and row['request'] == submitted['request']
                                and row['kind'] == 2 and row['code'] == 0 for row in native))
            self.assertEqual(sum(row['stage'] == 'native-app-replied' for row in native), 1)
            self.assertEqual(sum(row['stage'] == 'native-exit-submitted' for row in native), 1)

    def test_side_loaded_tile_launch_fields_and_model_record_pairs(self):
        compiler = shutil.which('c++')
        if not compiler:
            self.skipTest('C++ compiler required')
        fixture = r'''
#include "native_browser_profile.hpp"
#include <cassert>
#include <cstdio>
using namespace native_browser;
static std::string hx(const std::string& s){std::string o;char b[3];for(unsigned char c:s){snprintf(b,3,"%02x",c);o+=b;}return o;}
int main(){
  // Tile ids: "tile_" + [A-Za-z0-9_.-]{1,48}, never all digits; disjoint from store and native ids.
  assert(side_loaded_tile_id("tile_psx")&&side_loaded_tile_id("tile_com.example-x_1"));
  assert(!side_loaded_tile_id("tile_")&&!side_loaded_tile_id("tile_123")&&!side_loaded_tile_id("psx"));
  assert(!side_loaded_tile_id("tile_a b")&&!side_loaded_tile_id("tile_a:b")&&!side_loaded_tile_id("tile_"+std::string(49,'a')));
  assert(launch_app_id("tile_psx")&&launch_app_id("9001")&&launch_app_id("3")&&!launch_app_id("42")&&!launch_app_id("x"));
  assert(!catalog_app_id("tile_psx")&&!native_family("tile_psx"));
  CatalogLaunch out;const char* why=nullptr;
  assert(launch_app_id("16")&&!catalog_app_id("16")&&!native_family("16"));
  assert(keyboard_app_id("16")&&keyboard_app_id("tile_jellyfin")&&keyboard_app_id("tile_homeassistant"));
  assert(keyboard_app_id("15"));
  assert(keyboard_app_id("3")&&keyboard_app_id("42")&&keyboard_app_id("9001")&&!keyboard_app_id(""));
  assert(keyboard_sender("3","youtube")&&keyboard_sender("42","plex"));
  assert(keyboard_sender("9001","browser")&&keyboard_sender("tile_jellyfin","browser"));
  assert(!keyboard_sender("3","netflix")&&!keyboard_sender("tile_jellyfin","tile_homeassistant"));
  assert(!keyboard_sender("AirPlayBridge","browser")&&!keyboard_sender("","browser"));
  assert(catalog_launch("16","100",hx("browser"),hx("{}"),"0",out,&why));
  assert(out.appId=="16"&&out.type=="hibrowser"&&out.resolution=="1080P"&&out.url=="browser");
  assert(!catalog_launch("16","99",hx("browser"),hx("{}"),"0",out,&why));
  assert(!catalog_launch("16","100",hx("https://store.invalid/"),hx("{}"),"0",out,&why));
  assert(!catalog_launch("9001","100",hx("browser"),hx("{}"),"0",out,&why));
  // Tile: file:/// and http accepted, AppConfigs "{}".
  assert(catalog_launch("tile_psx","99",hx("file:///APPS/tiles/psx/index.html"),hx("{}"),"0",out,&why));
  assert(out.appId=="tile_psx"&&out.type=="store"&&out.resolution=="1080P"&&out.appConfigs=="{}"&&!out.isGameApp);
  assert(catalog_launch("tile_hdhr","99",hx("http://192.168.1.20:5004/"),hx("{}"),"0",out,&why));
  assert(catalog_launch("tile_x","99",hx("https://192.168.1.20/"),hx("{}"),"0",out,&why));
  assert(!catalog_launch("tile_x","99",hx("ftp://192.168.1.20/"),hx("{}"),"0",out,&why));
  assert(!catalog_launch("tile_x","99",hx("file:///a b"),hx("{}"),"0",out,&why));
  // Store apps stay https only.
  assert(!catalog_launch("9001","99",hx("file:///APPS/x.html"),hx("{}"),"0",out,&why));
  assert(!catalog_launch("9001","99",hx("http://192.168.1.20/"),hx("{}"),"0",out,&why));
  assert(catalog_launch("9001","99",hx("https://store.invalid/"),hx("{}"),"0",out,&why));
  // Launch payload for a tile, as the UI submits it.
  assert(catalog_launch("tile_psx","99",hx("file:///APPS/tiles/psx/index.html"),hx("{}"),"0",out,&why));
  printf("%s\n",launch_payload(out.appId,out.url,out.type,out.resolution,out.appConfigs,out.isGameApp,100,7).c_str());
  assert(catalog_launch("tile_homeassistant","100",hx("http://192.168.1.20:8123/"),hx("{}"),"0",out,&why));
  const std::string ha=launch_payload(out.appId,out.url,out.type,out.resolution,out.appConfigs,out.isGameApp,100,7);
  assert(ha.find("\"appStartTime\":100,\"style\":\"headless\"")!=std::string::npos);
  assert(ha.find("},\"style\":\"headless\"")!=std::string::npos);
  assert(launch_payload("16","browser","hibrowser","1080P","{}",false,100,7).find("headless")==std::string::npos);
  assert(launch_payload("16","browser","hibrowser","1080P","{}",false,100,7).find("\"url\":\"https://html.duckduckgo.com/html/\"")!=std::string::npos);
  const std::string prefix="{\"sessionId\":\"1\",\"sourceName\":\"dmp\",";
  assert(!pair(prefix+"\f\"x\":0}","sessionId","1","sourceName","dmp"));
  std::string value; for(int i=0;i<128;++i)value+="é";
  assert(pair(prefix+"\"x\":\""+value+"\"}","sessionId","1","sourceName","dmp"));
  assert(!pair(prefix+"\"x\":\""+value+"é\"}","sessionId","1","sourceName","dmp"));
  // Model record pairs: extra scalar keys tolerated, never standing in for a required key.
  assert(pair("{\"sessionId\":\"1\",\"sourceName\":\"dmp\",\"sourceStatus\":\"switched\"}","sessionId","1","sourceName","dmp"));
  assert(!pair("{\"SessionId\":\"1\",\"sourceName\":\"dmp\"}","sessionId","1","sourceName","dmp"));
  assert(!pair("{\"sessionId\":\"1\",\"sessionId\":\"1\",\"sourceName\":\"dmp\"}","sessionId","1","sourceName","dmp"));
  assert(!pair("{\"sessionId\":\"1\",\"sourceName\":\"dmp\",\"x\":{}}","sessionId","1","sourceName","dmp"));
  assert(!pair("{\"sessionId\":\"1\",\"sourceName\":\"None\"}","sessionId","1","sourceName","dmp"));
}
'''
        with tempfile.TemporaryDirectory() as directory:
            cpp = Path(directory) / 'tiles.cpp'
            binary = Path(directory) / 'tiles'
            cpp.write_text(fixture)
            build = subprocess.run([compiler, '-std=c++11', '-Wall', '-Wextra', '-Werror', '-I', str(HERE),
                                    str(cpp), '-o', str(binary)], capture_output=True, text=True, timeout=30)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(binary)], capture_output=True, text=True, timeout=5)
            self.assertEqual(run.returncode, 0, run.stderr)
            self.assertEqual(json.loads(run.stdout), {
                'id': 'tile_psx', 'name': 'browser', 'pid': '206', 'appType': 'browserType',
                'url': 'file:///APPS/tiles/psx/index.html', 'type': 'store', 'resolution': '1080P',
                'reason': 4, 'option': {'resolution': '1080P', 'startby': '', 'preload': 0,
                                        'AppConfigs': '{}', 'appStartTime': 100},
                'issuer': '', 'isGameApp': False, 'ExitBy': '', 'starttime': 7})

    def test_entry_profile_wiring_syntax_only(self):
        # Host substitutes validate all caller branches, NOT ARM/Boost/DFB ABI.
        compiler = shutil.which('c++')
        if not compiler:
            self.skipTest('C++ compiler required')
        source = '\n'.join(line for line in (HERE / 'native_replacement.cpp').read_text().splitlines()
                           if not line.startswith('static_assert(sizeof'))
        header = (HERE / 'emulator/include/directfb.h').read_text()
        header = header.replace('typedef union {int clazz;',
            'enum {DIEF_KEYCODE=8,DIET_KEYPRESS=1,DIET_KEYRELEASE=2,DFEC_INPUT=2,DICAPS_KEYS=1,DFB_TRUE=1};\n'
            'struct DFBInputEvent {int type,key_symbol,key_code,key_id,flags;};\n'
            'typedef union {int clazz;struct DFBInputEvent input;')
        header = header.replace('struct IDirectFB {',
            'struct IDirectFB {DFBResult (*Release)(IDirectFB*);'
            'DFBResult (*CreateInputEventBuffer)(IDirectFB*,int,int,IDirectFBEventBuffer**);')
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'entry.cpp').write_text(source)
            (root / 'directfb.h').write_text(header)
            (root / 'boost').mkdir()
            (root / 'boost/shared_ptr.hpp').write_text('#include <memory>\nnamespace boost { using std::shared_ptr; }\n')
            for defines in ([], ['-DALVIDAA_FMTV'], ['-DALVIDAA_FMTV', '-DALVIDAA_NATIVE_UI']):
                with self.subTest(defines=defines):
                    build = subprocess.run([compiler, '-std=c++11', '-Wall', '-Wextra', '-Werror',
                        '-pthread', '-fsyntax-only', '-I' + directory, '-I' + str(HERE),
                        *defines, str(root / 'entry.cpp')], capture_output=True, text=True, timeout=30)
                    self.assertEqual(build.returncode, 0, build.stderr)

    def test_airplay_route_and_payload(self):
        compiler = shutil.which('c++')
        if not compiler:
            self.skipTest('C++ compiler required')
        fixture = r'''
#include "native_browser_profile.hpp"
#include <cassert>
#include <cstdio>
using namespace native_browser;
int main(){
  assert(is_airplay_route("AirPlayBridge"));
  assert(!is_airplay_route("42")&&!is_airplay_route("AirPlay"));
  assert(!launch_app_id("AirPlayBridge")); // Tile/catalog paths stay separate.
  int reason=0;
  std::string p1=airplay_launch_payload("AirPlayApp","BRIDGE-123.45",77,reason);
  assert(reason==4&&!p1.empty());
  std::string p2=airplay_launch_payload("SwitchInput","BRIDGE-99.1",88,reason);
  assert(reason==16&&!p2.empty());
  assert(airplay_launch_payload("BadFrom","BRIDGE-1",77,reason).empty());
  assert(airplay_launch_payload("AirPlayApp","",77,reason).empty());
  assert(airplay_launch_payload("SwitchInput","",77,reason).empty());
  assert(airplay_launch_payload("AirPlayApp","bad\"sid",77,reason).empty());
  printf("%s\n%s\n",p1.c_str(),p2.c_str());
}
'''
        with tempfile.TemporaryDirectory() as directory:
            cpp = Path(directory) / 'airplay.cpp'
            binary = Path(directory) / 'airplay'
            cpp.write_text(fixture)
            build = subprocess.run([compiler, '-std=c++11', '-Wall', '-Wextra', '-Werror', '-I', str(HERE),
                                    str(cpp), '-o', str(binary)], capture_output=True, text=True, timeout=30)
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(binary)], capture_output=True, text=True, timeout=5)
            self.assertEqual(run.returncode, 0, run.stderr)
            lines = run.stdout.splitlines()
            self.assertEqual(len(lines), 2)
            o1 = json.loads(lines[0])
            self.assertEqual(o1['id'], 'AirPlayBridge')
            self.assertEqual(o1['name'], 'AirPlayBridge')
            self.assertEqual(o1['appType'], 'nativeType')
            self.assertIsNone(o1['type'])
            self.assertEqual(o1['reason'], 4)
            self.assertEqual(o1['multiviewMsg'], {})
            self.assertEqual(o1['reloadTV'], '1')
            self.assertEqual(o1['starttime'], 77)
            self.assertEqual(json.loads(o1['param']), {
                'type': 'AirPlayMessage', 'source': 'launcher',
                'cmd': 'start', 'from': 'AirPlayApp', 'sessionid': 'BRIDGE-123.45'})
            o2 = json.loads(lines[1])
            self.assertEqual(o2['reason'], 16)
            self.assertEqual(json.loads(o2['param'])['from'], 'SwitchInput')
