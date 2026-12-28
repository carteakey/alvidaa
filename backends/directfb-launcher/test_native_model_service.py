"""Exercise the native binding against an in-process fake DSO, not a TV."""
import json
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
SOURCE = r'''
#define dlopen fake_open
#define dlsym fake_symbol
#include "native_model_service.hpp"
#include "native_session.hpp"
#undef dlopen
#undef dlsym
#include <cassert>
#include <cstring>
#include <fcntl.h>
static std::ptrdiff_t table[3]={0,0,0};
struct Access {const std::ptrdiff_t* vtable=table+2;std::string key;};
static std::string denied;
static unsigned calls=0,connections=0,scalar_calls=0;
static bool launch_owned=true,lose_during_policy=false,lose_during_last_read=false,change_during_last_read=false;
static unsigned launch_reads=0;
static int scalar_status=0;
static lomodelapi::ObserverString* current_observer=nullptr;
static lomodelapi::ObserverString* status_observer=nullptr;
static lomodelapi::ObserverAction* action_observer;
static void* create(void*){return reinterpret_cast<void*>(1);}
static void destroy(void*){}
static int type(void*,const std::string& key){return key.find("action.source.switch")!=std::string::npos?5:key.find("str.source")!=std::string::npos?2:1;}
static int connect(void*,const std::string& key,lomodelapi::Observer* observer,void*& access){
 auto p=new Access;p->key=key;access=p;++connections;
 if(type(nullptr,key)==5)action_observer=dynamic_cast<lomodelapi::ObserverAction*>(observer);
 if(key.find("app.current")!=std::string::npos)current_observer=dynamic_cast<lomodelapi::ObserverString*>(observer);
 if(key.find("app.status")!=std::string::npos)status_observer=dynamic_cast<lomodelapi::ObserverString*>(observer);
 return 0;
}
static void disconnect(void*,const std::string&,lomodelapi::Observer*,void* access){delete static_cast<Access*>(access);--connections;}
static void get(void* access,std::string& value){const auto& key=static_cast<Access*>(access)->key;
 if(lose_during_last_read&&++launch_reads==4)launch_owned=false;
 value=key.find("input.current")!=std::string::npos?"HDMI3":key.find("last.source")!=std::string::npos?"{\"type\":\"lastsource\",\"sourceType\":\"launcher\",\"id\":\"206\",\"name\":\"launcher\"}":key.find("current")!=std::string::npos?"{\"sessionId\":\"1\",\"sourceName\":\"launcher\"}":"{\"appId\":\"QDA\",\"appStatus\":\"paused\"}";
 if(denied=="changed-getter"||(change_during_last_read&&++launch_reads==4))value+=" ";}
static int integer(void* access){
 if(lose_during_policy)launch_owned=false;
 const auto& key=static_cast<Access*>(access)->key;
 if(key==denied)return -1;
 if(key==native_settings::controls[0].key)return 40;
 return key.find("eula.dpp.")!=std::string::npos||key.find("network.available")!=std::string::npos?1:0;
}
static int minimum(void*){return 0;}
static int maximum(void*){return 100;}
static int set_integer(void* access,int value){
 assert(static_cast<Access*>(access)->key==native_settings::controls[0].key&&value==41);
 ++scalar_calls;return scalar_status; // Deliberately no optimistic cache update.
}
static void invoke(void*,unsigned& id,const std::vector<lomodelapi::Argument>& args){
 ++calls;for(unsigned i=0;i<args.size();++i)assert(args[i].index==int(i)&&args[i].reserved_type==0&&args[i].reserved_flags==0);
 if(args[1].value=="4"){
  assert(args.size()==3&&args[0].value==(calls==1?"100":"200"));
  assert(args[2].value.find("https://app.plex.tv/tv-vidaa")!=std::string::npos);if(calls==1)puts(args[2].value.c_str());
 }else{assert(args.size()==5&&args[0].value==(calls==2?"101":"201")&&args[1].value=="9"&&args[2].value=="HDMI3"&&args[3].value=="1");
  assert(args[4].value=="{\"ExitBy\":\"exitKey\",\"startAppFrom\":\"201\"}");}
 id=6+calls;action_observer->result(id,{});
}
extern "C" void* fake_open(const char*,int) noexcept{return reinterpret_cast<void*>(1);}
extern "C" void* fake_symbol(void*,const char* name) noexcept {
 if(!strcmp(name,"_ZTIN10lomodelapi8ObserverE"))return const_cast<std::type_info*>(&typeid(lomodelapi::Observer));
 if(!strcmp(name,"_ZTIN10lomodelapi14ObserverActionE"))return const_cast<std::type_info*>(&typeid(lomodelapi::ObserverAction));
 if(strstr(name,"createRemoteModelRootInterface"))return reinterpret_cast<void*>(&create);
 if(strstr(name,"destroyRemoteModelRootInterface"))return reinterpret_cast<void*>(&destroy);
 if(strstr(name,"getObjectType"))return reinterpret_cast<void*>(&type);
 if(strstr(name,"10disconnect"))return reinterpret_cast<void*>(&disconnect);
 if(strstr(name,"7connect"))return reinterpret_cast<void*>(&connect);
 if(strstr(name,"AccessStringImpl8getValue"))return reinterpret_cast<void*>(&get);
 if(strstr(name,"AccessNumericIntegerImpl8getValue"))return reinterpret_cast<void*>(&integer);
 if(strstr(name,"AccessNumericIntegerImpl6getMin"))return reinterpret_cast<void*>(&minimum);
 if(strstr(name,"AccessNumericIntegerImpl6getMax"))return reinterpret_cast<void*>(&maximum);
 if(strstr(name,"AccessNumericIntegerImpl8setValue"))return reinterpret_cast<void*>(&set_integer);
 if(strstr(name,"AccessActionImpl6invoke"))return reinterpret_cast<void*>(&invoke);
 return nullptr;
}
int main(){
 int sink=open("/dev/null",O_WRONLY);assert(sink>=0);assert(dup2(sink,3)==3);if(sink!=3)close(sink);
 {
 NativeModelService api(nullptr,"{\"sample\":\"x\"}\n");assert(api.healthy()&&api.policy());assert(connections==3);
 for(int status:{-11,-22}){scalar_status=status;assert(!api.adjust_setting(0,1));assert(connections==3);}
 scalar_status=0;assert(api.adjust_setting(0,1)&&scalar_calls==3&&connections==3);
 int volume=0,low=0,high=0;assert(api.setting(0,volume,low,high)&&volume==40); // send != apply
 std::string last,input;assert(api.source_profile(last,input));assert(!last.empty()&&!input.empty());assert(connections==3&&!calls);
 for(const char* key:{"kilby.sl2.i32.basic.settings.eula.dpp.general","kilby.sl2.i32.basic.settings.eula.dpp.eula","kilby.sl2.i32.parental.lock.switch.mode","kilby.sl2.hdr.player.state","kilby.sl2.hdr.recorder.permanent.expand","kilby.sl2.i32.local.network.available","kilby.sl2.i32.hotelmode.hotel.mode","kilby.sl2.vint.tvservice.askRelease"}){
 denied=key;assert(!api.policy());assert(!api.launch(1,100));assert(!calls);assert(connections==3);
 }
 denied.clear();assert(api.snapshot(1));
 NativeSession session([](const char*,unsigned,const char*){});session.start(true);
 assert(!api.command(session,"model-launch 1 100"));assert(!calls);
 session.select("42",0);session.admission(1,true,1);session.released(1,true,2);session.observation(1,"none",0,true,3);
 for(const char* command:{"model-launch -1 100","model-launch 2 100","model-launch 1 0","model-launch 1 18446744073709551616","model-launch 1 100 extra"})assert(!api.command(session,command));
 assert(!api.command(session,"model-snapshot 1")); // no re-baselining during Launching
 denied="changed-getter";assert(!api.command(session,"model-launch 1 100"));denied.clear();
 action_observer->result(99,{});assert(!api.command(session,"model-launch 1 100"));
 assert(api.snapshot(2));assert(!api.command(session,"model-launch 1 100"));
 assert(api.snapshot(1)); // isolate the successful invocation from the denial cases
 bool idle_apps=false;api.set_idle_apps([&](){return idle_apps;});
 assert(!api.command(session,"model-launch 1 100"));assert(!calls);idle_apps=true;
 api.restrict_trial_launch([](){action_observer->result(98,{});return true;});
 assert(!api.command(session,"model-launch 1 100"));assert(!calls); // Admission raced a model revision.
 assert(api.snapshot(1));
 api.restrict_trial_launch([](){return launch_owned;});
 lose_during_policy=true;assert(!api.command(session,"model-launch 1 100"));assert(!calls&&!launch_owned);
 lose_during_policy=false;launch_owned=true;
 lose_during_last_read=true;launch_reads=0;
 assert(!api.command(session,"model-launch 1 100"));assert(!calls&&!launch_owned&&launch_reads==4);
 lose_during_last_read=false;launch_owned=true;
 change_during_last_read=true;launch_reads=0;
 assert(!api.command(session,"model-launch 1 100"));assert(!calls&&launch_reads==4);
 change_during_last_read=false;
 denied="kilby.sl2.i32.parental.lock.switch.mode";
 assert(!api.command(session,"model-launch 1 100"));assert(!calls);denied.clear();
 assert(!calls);assert(api.command(session,"model-launch 1 100"));assert(calls==1);
 assert(!api.command(session,"model-launch 1 100"));assert(calls==1);assert(api.drain());
 int replies=0;api.set_app_reply([&](const std::string& body){assert(body=="{}");++replies;return 0;});
 assert(!api.command(session,"model-app-snapshot 1"));
 session.launched(1,true,4);session.observation(1,"42",1,true,5);
 assert(!api.command(session,"model-app-reply 1 1 7b7d"));
 assert(api.command(session,"model-app-snapshot 1"));
 for(const char* command:{"model-app-reply 2 1 7b7d","model-app-reply 1 2 7b7d","model-app-reply 1 1 7bz0","model-app-reply 1 1 7b007d","model-app-reply 1 1 7b7d extra"})assert(!api.command(session,command));
 denied="changed-getter";assert(!api.command(session,"model-app-reply 1 1 7b7d"));denied.clear();
 assert(api.command(session,"model-app-reply 1 1 7b7d"));assert(replies==1);
 assert(api.command(session,"model-app-snapshot 1"));assert(!api.command(session,"model-app-reply 1 1 7b7d"));
 action_observer->result(99,{});assert(!api.command(session,"model-app-reply 1 2 7b7d"));assert(replies==1);
 assert(!api.command(session,"model-exit 1 101"));
 api.set_exit_profile([](unsigned g,const std::string& last,const std::string& input){assert((g==1||g==2)&&!last.empty()&&input=="HDMI3");});
 assert(api.command(session,"model-exit-snapshot 1"));assert(!api.command(session,"model-exit 1 100"));
 denied="changed-getter";assert(!api.command(session,"model-exit 1 101"));denied.clear();
 assert(api.command(session,"model-exit 1 101"));assert(calls==2);
 assert(!api.command(session,"model-exit 1 101"));assert(!api.command(session,"model-exit-snapshot 1"));
 assert(!api.command(session,"model-return 1 7"));
 assert(api.command(session,"model-return-snapshot 1"));
 denied="changed-getter";assert(!api.command(session,"model-return 1 7"));denied.clear();
 action_observer->result(99,{});assert(!api.command(session,"model-return 1 7"));
 assert(api.command(session,"model-return-snapshot 1"));assert(api.command(session,"model-return 1 7"));
 assert(session.state()==NativeSession::Drawing);assert(!api.command(session,"model-return 1 7"));
 session.select("42",10);session.admission(2,true,11);session.released(2,true,12);session.observation(2,"none",7,true,13);
 assert(api.snapshot(2));assert(!api.command(session,"model-launch 2 101"));
 assert(api.command(session,"model-launch 2 200"));assert(calls==3);
 session.launched(2,true,14);session.observation(2,"42",8,true,15);
 assert(!api.command(session,"model-app-snapshot 1"));
 assert(api.command(session,"model-app-snapshot 2"));assert(api.command(session,"model-app-reply 2 1 7b7d"));assert(replies==2);
 assert(api.command(session,"model-exit-snapshot 2"));assert(api.command(session,"model-exit 2 201"));assert(calls==4);
 }
 assert(!connections);
 {NativeModelService missing(nullptr);assert(missing.healthy());assert(!missing.launch(2,100));assert(calls==4);}
 assert(native_plex_profile(-1).empty());
 char path[]="/tmp/alvidaa-profile-XXXXXX";int fd=mkstemp(path);assert(fd>=0);
 assert(write(fd,"{}",2)==2);assert(fchmod(fd,0400)==0);
 assert(native_plex_profile(fd).empty());close(fd);
 fd=open(path,O_RDONLY);assert(fd>=0);assert(native_plex_profile(fd)=="{}");
 assert(fchmod(fd,0600)==0);assert(native_plex_profile(fd).empty());close(fd);unlink(path);
}
'''


class NativeModelServiceTests(unittest.TestCase):
    def test_idle_none_launcher_registered_native_invocation_guards(self):
        self.run_native_calls(SOURCE.replace(
            r'\"sourceName\":\"launcher\"', r'\"sourceName\":\"None\"').replace(
            r'\"appId\":\"QDA\",\"appStatus\":\"paused\"',
            r'\"appId\":\"launcher\",\"appStatus\":\"registered\"'))

    def test_native_calls_policy_and_local_release_guard(self):
        self.run_native_calls(SOURCE)

    def test_absent_optional_pvr_hdr_policy_keys(self):
        absent_hdr = (
            SOURCE
            .replace(
                'static int type(void*,const std::string& key){',
                'static bool hdr_present=false;\n'
                'static int type(void*,const std::string& key){'
                'if(!hdr_present&&(key=="kilby.sl2.hdr.player.state"||key=="kilby.sl2.hdr.recorder.permanent.expand"))return 0;',
            )
            .replace(
                'denied=key;assert(!api.policy());assert(!api.launch(1,100));',
                'if(strcmp(key,"kilby.sl2.hdr.player.state")!=0&&strcmp(key,"kilby.sl2.hdr.recorder.permanent.expand")!=0){'
                'denied=key;assert(!api.policy());assert(!api.launch(1,100));}',
            )
            .replace(
                'denied.clear();assert(api.snapshot(1));',
                'hdr_present=true;for(const char* key:{"kilby.sl2.hdr.player.state","kilby.sl2.hdr.recorder.permanent.expand"}){'
                'denied=key;assert(!api.policy());assert(!api.launch(1,100));}'
                'hdr_present=false;denied.clear();assert(api.snapshot(1));',
            )
        )
        self.run_native_calls(absent_hdr)

    def test_self_return_snapshot_retry_and_gen2_timestamp_guard(self):
        self_return_main = r'''
int main(){
 int p[2];assert(pipe(p)==0);int rd=fcntl(p[0],F_DUPFD,4);assert(rd>=4);close(p[0]);
 assert(dup2(p[1],3)==3);if(p[1]!=3)close(p[1]);
 {
  NativeModelService api(nullptr,"{\"sample\":\"x\"}\n");assert(api.healthy());
  bool idle=true;api.set_idle_apps([&](){return idle;});
  NativeSession session([](const char*,unsigned,const char*){});session.start(true);
  session.select("42",0);session.admission(1,true,1);session.released(1,true,2);session.observation(1,"none",0,true,3);
  assert(api.snapshot(1));
  assert(api.command(session,"model-launch 1 100"));assert(calls==1);
  session.launched(1,true,4);session.observation(1,"42",1,true,5);
  assert(!api.command(session,"model-self-return 1 1")); // requires snapshot first
  assert(api.command(session,"model-self-return-snapshot 1"));
  assert(!api.command(session,"model-self-return 1 1")); // current/status revisions not newer than launch_revision_
  current_observer->changed("{\"sessionId\":\"_NotUpdateLastSource\",\"sourceName\":\"dmp\"}");
  status_observer->changed("{\"appId\":\"42\",\"appStatus\":\"stopped\"}");
  // rev=3 after launch result(1), current(2), status(3)
  assert(api.command(session,"model-self-return-snapshot 1"));
  // Race: another model event arrives before commit -> emits retry instead of failing.
  current_observer->changed("{\"sessionId\":\"_NotUpdateLastSource\",\"sourceName\":\"None\"}");
  assert(api.command(session,"model-self-return 1 3"));
  assert(session.state()==NativeSession::Native);
  // Idle false during commit -> emits retry instead of returning.
  idle=false;assert(api.command(session,"model-self-return-snapshot 1"));
  assert(api.command(session,"model-self-return 1 4"));
  assert(session.state()==NativeSession::Native);
  // Clean commit -> transitions to Drawing and sets exit_timestamp_ = launch_timestamp_ (100).
  idle=true;assert(api.command(session,"model-self-return-snapshot 1"));
  assert(api.command(session,"model-self-return 1 4"));
  assert(session.state()==NativeSession::Drawing);
  assert(!api.command(session,"model-self-return 1 4"));
  // Generation 2 enforces timestamp > 100.
  session.select("42",10);session.admission(2,true,11);session.released(2,true,12);session.observation(2,"none",4,true,13);
  assert(api.snapshot(2));
  assert(!api.command(session,"model-launch 2 100"));assert(calls==1);
  assert(api.command(session,"model-launch 2 200"));assert(calls==2);
  // Once exit_submitted_ is true, self-return is rejected.
  session.launched(2,true,14);session.observation(2,"42",5,true,15);
  // Launch 1's resting state (no model change since launch 2) never returns launch 2.
  assert(api.command(session,"model-self-return-snapshot 2"));
  assert(!api.command(session,"model-self-return 2 5"));assert(session.state()==NativeSession::Native);
  api.set_exit_profile([](unsigned,const std::string&,const std::string&){});
  assert(api.command(session,"model-exit-snapshot 2"));
  assert(api.command(session,"model-exit 2 201"));
  assert(!api.command(session,"model-self-return-snapshot 2"));
 }
 close(3);
 std::string out;char buf[512];ssize_t n;
 while((n=read(rd,buf,sizeof buf))>0)out.append(buf,size_t(n));
 close(rd);
 assert(out.find("\"stage\":\"native-self-return-retry\",\"generation\":1")!=std::string::npos);
}
'''
        fixture = SOURCE[:SOURCE.index('int main(){')] + self_return_main
        fixture = fixture.replace('args[0].value==(calls==2?"101":"201")', 'args[0].value=="201"')
        self.run_native_calls(fixture)

    def test_airplay_launch_snapshot_and_command(self):
        airplay_invoke = r'''
static void invoke_airplay(void*,unsigned& id,const std::vector<lomodelapi::Argument>& args){
 ++calls;
 for(unsigned i=0;i<args.size();++i)assert(args[i].index==int(i)&&args[i].reserved_type==0&&args[i].reserved_flags==0);
 assert(args.size()==3&&args[0].value=="100"&&args[1].value=="4");
 assert(args[2].value.find("\"id\":\"AirPlayBridge\"")!=std::string::npos);
 assert(args[2].value.find("BRIDGE-77.1")!=std::string::npos);
 puts(args[2].value.c_str());
 id=6+calls;action_observer->result(id,{});
}
extern "C" void* fake_open'''
        airplay_main = r'''
int main(){
 int p[2];assert(pipe(p)==0);int rd=fcntl(p[0],F_DUPFD,4);assert(rd>=4);close(p[0]);
 assert(dup2(p[1],3)==3);if(p[1]!=3)close(p[1]);
 {
  NativeModelService api(nullptr,"");assert(api.healthy());
  assert(!api.set_airplay_launch("Invalid","BRIDGE-77.1"));
  assert(!api.set_airplay_launch("AirPlayApp",""));
  NativeSession session([](const char*,unsigned,const char*){},15000,
                        [](const std::string& r){return native_browser::is_airplay_route(r);});
  session.start(true);
  // Missing set_airplay_launch -> profileProvided:false in snapshot and launch refused.
  session.select("AirPlayBridge",0);
  assert(api.snapshot(1));
  session.admission(1,true,1);session.released(1,true,2);session.observation(1,"none",0,true,3);
  assert(!api.command(session,"model-launch 1 100"));assert(!calls);
  // Set valid AirPlay sessionid -> model-launch invokes action with AirPlayBridge payload.
  assert(api.set_airplay_launch("AirPlayApp","BRIDGE-77.1"));
  assert(api.command(session,"model-launch 1 100"));assert(calls==1);
  // Active launched generation still reports profileProvided:true on post-launch exit/self-return snapshots.
  session.launched(1,true,10);
  session.observation(1,"AirPlayBridge",1,true,11);
  assert(api.command(session,"model-self-return-snapshot 1"));
  // Consumed after launch; next generation without set_airplay_launch reports profileProvided:false.
  assert(!api.set_airplay_launch("SwitchInput",""));
  assert(api.snapshot(2,true,"AirPlayBridge",true));
 }
 close(3);
 std::string out;char buf[512];ssize_t n;
 while((n=read(rd,buf,sizeof buf))>0)out.append(buf,size_t(n));
 close(rd);
 assert(out.find("\"stage\":\"native-model-snapshot\",\"generation\":1,\"revision\":0,\"policy\":true,\"profileProvided\":false")!=std::string::npos);
 assert(out.find("\"stage\":\"native-model-submitted\",\"generation\":1")!=std::string::npos);
 auto p_sub=out.find("\"stage\":\"native-model-submitted\",\"generation\":1");
 assert(out.find("\"stage\":\"native-model-snapshot\",\"generation\":1,\"revision\":1,\"policy\":false,\"profileProvided\":true",p_sub)!=std::string::npos);
 assert(out.find("\"stage\":\"native-model-snapshot\",\"generation\":2,\"revision\":1,\"policy\":true,\"profileProvided\":false",p_sub)!=std::string::npos);
}
'''
        fixture = (
            SOURCE[:SOURCE.index('int main(){')]
            .replace('extern "C" void* fake_open', airplay_invoke)
            .replace('&invoke', '&invoke_airplay')
            + airplay_main
        )
        compiler = shutil.which('c++')
        if not compiler:
            self.skipTest('C++ compiler required')
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / 'test.cpp'
            binary = Path(directory) / 'test'
            source.write_text(fixture)
            result = subprocess.run([compiler, '-std=c++11', '-Wall', '-Wextra', '-Werror',
                                     '-Wno-unused-function', '-pthread', '-I' + str(HERE),
                                     str(source), '-ldl', '-o', str(binary)],
                                    capture_output=True, text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stderr)
            run = subprocess.run([str(binary)], check=True, timeout=5, capture_output=True, text=True)
            payload = json.loads(run.stdout)
            self.assertEqual(payload['id'], 'AirPlayBridge')
            self.assertEqual(json.loads(payload['param'])['sessionid'], 'BRIDGE-77.1')

    def test_notify_ui_ready(self):
        ui_ready_hooks = r'''
static int ui_started_type=1,ui_finished_type=1;
static int ui_started_val=0,ui_finished_val=0;
static int ui_set_status=0;
static unsigned ui_set_calls=0;
static int ui_ready_type(void*,const std::string& key){
 if(key=="kilby.sl2.i32.system.gui.loop.started")return ui_started_type;
 if(key=="kilby.sl2.i32.system.gui.loop.finished")return ui_finished_type;
 return key.find("action.source.switch")!=std::string::npos?5:key.find("str.source")!=std::string::npos?2:1;
}
static int ui_ready_integer(void* access){
 const auto& key=static_cast<Access*>(access)->key;
 if(key=="kilby.sl2.i32.system.gui.loop.started")return ui_started_val;
 if(key=="kilby.sl2.i32.system.gui.loop.finished")return ui_finished_val;
 return 1;
}
static int ui_ready_set_integer(void* access,int value){
 const auto& key=static_cast<Access*>(access)->key;
 ++ui_set_calls;
 if(ui_set_status!=0)return ui_set_status;
 if(key=="kilby.sl2.i32.system.gui.loop.started"){assert(value==1);ui_started_val=value;return 0;}
 if(key=="kilby.sl2.i32.system.gui.loop.finished"){assert(value==1);ui_finished_val=value;return 0;}
 assert(false);
 return -1;
}
extern "C" void* fake_open'''
        ui_ready_main = r'''
int main(){
 int sink=open("/dev/null",O_WRONLY);assert(sink>=0);assert(dup2(sink,3)==3);if(sink!=3)close(sink);
 {
  NativeModelService api(nullptr,"");assert(api.healthy());assert(connections==3);
  int changed=-1;
  // 1. Both 0 -> writes both (bitmask 3), disconnects cleanly.
  assert(api.notify_ui_ready(&changed));assert(changed==3);assert(ui_set_calls==2);
  assert(ui_started_val==1&&ui_finished_val==1&&connections==3);
  // 2. Calling again when both 1 -> idempotent, zero extra setValue calls.
  assert(api.notify_ui_ready(&changed));assert(changed==0);assert(ui_set_calls==2&&connections==3);
  // 3. Cold-boot race (started=1, finished=0) -> writes only gui.loop.finished (bitmask 2).
  ui_finished_val=0;ui_set_calls=0;
  assert(api.notify_ui_ready(&changed));assert(changed==2);assert(ui_set_calls==1);
  assert(ui_finished_val==1&&connections==3);
  // 4. Absent keys (getObjectType==0) -> returns true, changed==0, still healthy.
  ui_started_type=0;ui_finished_type=0;ui_started_val=0;ui_finished_val=0;ui_set_calls=0;
  assert(api.notify_ui_ready(&changed));assert(changed==0);assert(ui_set_calls==0);
  assert(api.healthy()&&connections==3);
  // 5. setValue non-zero error -> returns false, connections cleanly disconnected.
  ui_started_type=1;ui_finished_type=1;ui_set_status=-5;
  assert(!api.notify_ui_ready(&changed));assert(changed==0);assert(ui_set_calls==2);
  assert(connections==3);
 }
 assert(connections==0);
 return 0;
}
'''
        fixture = (
            SOURCE[:SOURCE.index('int main(){')]
            .replace('extern "C" void* fake_open', ui_ready_hooks)
            .replace('&type)', '&ui_ready_type)')
            .replace('&integer)', '&ui_ready_integer)')
            .replace('&set_integer)', '&ui_ready_set_integer)')
            + ui_ready_main
        )
        compiler = shutil.which('c++')
        if not compiler:
            self.skipTest('C++ compiler required')
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / 'test.cpp'
            binary = Path(directory) / 'test'
            source.write_text(fixture)
            result = subprocess.run([compiler, '-std=c++11', '-Wall', '-Wextra', '-Werror',
                                     '-Wno-unused-function', '-pthread', '-I' + str(HERE),
                                     str(source), '-ldl', '-o', str(binary)],
                                    capture_output=True, text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stderr)
            subprocess.run([str(binary)], check=True, timeout=5, capture_output=True, text=True)

    def test_overlay_visible(self):
        hooks = r'''
static int overlay_type=1,overlay_value=0,overlay_status=0;
static std::vector<int> overlay_writes;
static bool overlay_key(void* access){return static_cast<Access*>(access)->key=="kilby.sl2.messages.ui.visible";}
static int fake_overlay_type(void*,const std::string& key){
 if(key=="kilby.sl2.messages.ui.visible")return overlay_type;
 return key.find("action.source.switch")!=std::string::npos?5:key.find("str.source")!=std::string::npos?2:1;
}
static int fake_overlay_get(void* access){assert(overlay_key(access));return overlay_value;}
static int fake_overlay_set(void* access,int value){
 assert(overlay_key(access));overlay_writes.push_back(value);
 if(!overlay_status)overlay_value=value;
 return overlay_status;
}
extern "C" void* fake_open'''
        main = r'''
int main(){
 int sink=open("/dev/null",O_WRONLY);assert(sink>=0);assert(dup2(sink,3)==3);if(sink!=3)close(sink);
 {
  NativeModelService api(nullptr,"");assert(api.healthy());
  assert(api.set_overlay_visible(1)==0&&overlay_value==1&&overlay_writes==std::vector<int>({1}));
  assert(api.set_overlay_visible(0)==1&&overlay_value==0);
  // A leftover 1 is pulsed so that observers see the keyboard open.
  overlay_value=1;overlay_writes.clear();
  assert(api.set_overlay_visible(1)==1&&overlay_writes==std::vector<int>({0,1}));
  overlay_status=-5;assert(api.set_overlay_visible(1)==-1);
  overlay_status=0;overlay_type=0;overlay_writes.clear();
  assert(api.set_overlay_visible(1)==-1&&overlay_writes.empty());
  assert(api.healthy()&&connections==3);
 }
 assert(connections==0);
}
'''
        fixture = (
            SOURCE[:SOURCE.index('int main(){')]
            .replace('extern "C" void* fake_open', hooks)
            .replace('&type)', '&fake_overlay_type)')
            .replace('&integer)', '&fake_overlay_get)')
            .replace('&set_integer)', '&fake_overlay_set)')
            + main
        )
        compiler = shutil.which('c++')
        if not compiler:
            self.skipTest('C++ compiler required')
        with tempfile.TemporaryDirectory() as directory:
            binary = Path(directory) / 'test'
            result = subprocess.run([compiler, '-std=c++11', '-Wall', '-Wextra', '-Werror',
                                     '-Wno-unused-function', '-pthread', '-I' + str(HERE),
                                     '-x', 'c++', '-', '-ldl', '-o', str(binary)], input=fixture,
                                    capture_output=True, text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stderr)
            subprocess.run([str(binary)], check=True, timeout=5, capture_output=True, text=True)

    def run_native_calls(self, fixture):
        compiler = shutil.which('c++')
        if not compiler:
            self.skipTest('C++ compiler required')
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / 'test.cpp'
            binary = Path(directory) / 'test'
            source.write_text(fixture)
            result = subprocess.run([compiler, '-std=c++11', '-Wall', '-Wextra', '-Werror',
                                     '-Wno-unused-function', '-pthread', '-I' + str(HERE),
                                     str(source), '-ldl', '-o', str(binary)],
                                    capture_output=True, text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stderr)
            run = subprocess.run([str(binary)], check=True, timeout=5, capture_output=True, text=True)
            payload = json.loads(run.stdout)
            self.assertEqual(payload['option']['AppConfigs'], '{"sample":"x"}\n')
