"""Host-only replacement lifecycle checks; no native service calls."""
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
FAKE = '''typedef int DFBResult;
typedef int DFBDisplayLayerID;
typedef struct IDirectFB IDirectFB;
typedef struct IDirectFBSurface IDirectFBSurface;
struct DFBInputEvent {int type;int key_symbol;int key_code=0;int key_id=0;int flags=0;DFBInputEvent(int t,int s):type(t),key_symbol(s){}};
enum {DIEF_KEYCODE=8};
enum {DIET_KEYPRESS=1,DIET_KEYRELEASE,
DIKS_CURSOR_UP,DIKS_CURSOR_DOWN,DIKS_CURSOR_LEFT,DIKS_CURSOR_RIGHT,
DIKS_ENTER,DIKS_OK,DIKS_SELECT,DIKS_BACK,DIKS_HOME,DIKS_EXIT,DIKS_ESCAPE};
'''
FIXTURE = r'''
#define ALVIDAA_REPLACEMENT_TEST
#include "native_replacement.cpp"
#include <cassert>
#include <fcntl.h>
#include <sys/wait.h>
struct Release {TrialApplication* app;std::atomic<bool> done{false};int result=-9;};
static void* release_worker(void* p){auto* r=static_cast<Release*>(p);r->result=r->app->onReleaseResource();r->done=true;return nullptr;}
int main(){
 assert(graphics_groups[0]==3010&&graphics_groups[1]==3013);
 for(unsigned i=0;i<2;++i){
  struct stat device={};device.st_mode=S_IFCHR|0660;device.st_uid=0;device.st_gid=graphics_groups[i];
  assert(graphics_device_matches(i,device));assert(!graphics_device_matches(2,device));
  device.st_uid=311;assert(!graphics_device_matches(i,device));device.st_uid=0;
  device.st_gid=0;assert(!graphics_device_matches(i,device));device.st_gid=graphics_groups[i];
  device.st_mode=S_IFREG|0660;assert(!graphics_device_matches(i,device));
  device.st_mode=S_IFCHR|0600;assert(!graphics_device_matches(i,device));
 }
 {
  // Multi-model graphics node group resolution, probing graphics_nodes in order:
  // fusion0 (required), fb0 (must be valid if present), mali0, and with extraGraphicsNodes
  // (MTK9655 only) iommu_mtkd and the fusion shm file.
  assert(graphics_node_count==5);
  struct stat fusion={},fb={},mali={},iommu={},shm={},shm_dir={};
  shm_dir.st_mode=S_IFDIR|0755;shm_dir.st_uid=0;
  fusion.st_mode=S_IFCHR|0660;fusion.st_uid=0;fusion.st_gid=3010;
  fb.st_mode=S_IFCHR|0660;fb.st_uid=0;fb.st_gid=3013;
  mali.st_mode=S_IFCHR|0660;mali.st_uid=0;mali.st_gid=3016;
  gid_t g[graphics_node_count]={};size_t n=0;
  // MTK9602 (3010/3013/3016)
  {const struct stat* nodes[graphics_node_count]={&fusion,&fb,&mali,nullptr,nullptr};
   assert(resolve_graphics_groups(nodes,false,nullptr,g,n)&&n==3&&g[0]==3010&&g[1]==3013&&g[2]==3016);}
  iommu.st_mode=S_IFCHR|0660;iommu.st_uid=0;iommu.st_gid=3037;
  shm.st_mode=S_IFREG|0660;shm.st_uid=0;shm.st_gid=3010;shm.st_nlink=1;
  // MTK9602 profile (no extraGraphicsNodes): iommu_mtkd and fusion.0 are never granted even
  // when present and valid, so the groups stay exactly fusion0/fb0/mali0.
  {const struct stat* nodes[graphics_node_count]={&fusion,&fb,&mali,&iommu,&shm};
   assert(resolve_graphics_groups(nodes,false,&shm_dir,g,n)&&n==3&&g[0]==3010&&g[1]==3013&&g[2]==3016);}
  // The base nodes keep their checks as before (a world-writable fb0 is still accepted).
  fb.st_mode=S_IFCHR|0666;
  {const struct stat* nodes[graphics_node_count]={&fusion,&fb,&mali,nullptr,nullptr};
   assert(resolve_graphics_groups(nodes,false,nullptr,g,n)&&n==3);}
  fb.st_mode=S_IFCHR|0660;
  // MTK9655 (dfb 3038, no fb0, mali 3040)
  fusion.st_gid=3038;mali.st_gid=3040;
  {const struct stat* nodes[graphics_node_count]={&fusion,nullptr,&mali,nullptr,nullptr};
   assert(resolve_graphics_groups(nodes,true,nullptr,g,n)&&n==2&&g[0]==3038&&g[1]==3040);}
  // MTK9655 (rtype-cpu): also iommu_mtkd root:iommu 3037 and the fusion shm file root:mi 3010 0660.
  {const struct stat* nodes[graphics_node_count]={&fusion,nullptr,&mali,&iommu,&shm};
   assert(resolve_graphics_groups(nodes,true,&shm_dir,g,n)&&n==4&&g[0]==3038&&g[1]==3040&&g[2]==3037&&g[3]==3010);
   // A root-owned sticky world-writable directory (like /tmp) is still a trusted parent.
   shm_dir.st_mode=S_IFDIR|01777;assert(resolve_graphics_groups(nodes,true,&shm_dir,g,n)&&n==4);
   // Optional nodes that fail validation are skipped, never granted.
   shm_dir.st_mode=S_IFDIR|0777;assert(resolve_graphics_groups(nodes,true,&shm_dir,g,n)&&n==3);
   shm_dir.st_mode=S_IFDIR|0775;assert(resolve_graphics_groups(nodes,true,&shm_dir,g,n)&&n==3);
   shm_dir.st_mode=S_IFDIR|0755;shm_dir.st_uid=311;assert(resolve_graphics_groups(nodes,true,&shm_dir,g,n)&&n==3);
   shm_dir.st_uid=0;shm_dir.st_mode=S_IFLNK|0777;assert(resolve_graphics_groups(nodes,true,&shm_dir,g,n)&&n==3);
   shm_dir.st_mode=S_IFDIR|0755;assert(resolve_graphics_groups(nodes,true,nullptr,g,n)&&n==3);
   shm.st_nlink=2;assert(resolve_graphics_groups(nodes,true,&shm_dir,g,n)&&n==3);shm.st_nlink=1;
   shm.st_uid=311;assert(resolve_graphics_groups(nodes,true,&shm_dir,g,n)&&n==3);shm.st_uid=0;
   shm.st_mode=S_IFREG|0666;assert(resolve_graphics_groups(nodes,true,&shm_dir,g,n)&&n==3);shm.st_mode=S_IFREG|0660;
   shm.st_mode=S_IFCHR|0660;assert(resolve_graphics_groups(nodes,true,&shm_dir,g,n)&&n==3);shm.st_mode=S_IFREG|0660;
   iommu.st_mode=S_IFREG|0660;assert(resolve_graphics_groups(nodes,true,&shm_dir,g,n)&&n==3);iommu.st_mode=S_IFCHR|0660;
   iommu.st_mode=S_IFCHR|0666;assert(resolve_graphics_groups(nodes,true,&shm_dir,g,n)&&n==3);iommu.st_mode=S_IFCHR|0660;
   shm.st_gid=3120;assert(resolve_graphics_groups(nodes,true,&shm_dir,g,n)&&n==3);shm.st_gid=3010;
   iommu.st_gid=3120;assert(resolve_graphics_groups(nodes,true,&shm_dir,g,n)&&n==3);iommu.st_gid=3037;}
  // Deduplicates shared dfb group between fusion0 and fb0
  fb.st_gid=3038;
  {const struct stat* nodes[graphics_node_count]={&fusion,&fb,&mali,nullptr,nullptr};
   assert(resolve_graphics_groups(nodes,false,nullptr,g,n)&&n==2&&g[0]==3038&&g[1]==3040);}
  // Rejects low GID, wrong UID, missing fusion0, or invalid fb0
  fusion.st_gid=5;
  {const struct stat* nodes[graphics_node_count]={&fusion,nullptr,nullptr,nullptr,nullptr};assert(!resolve_graphics_groups(nodes,false,nullptr,g,n));}
  fusion.st_gid=3038;fb.st_uid=311;
  {const struct stat* nodes[graphics_node_count]={&fusion,&fb,nullptr,nullptr,nullptr};assert(!resolve_graphics_groups(nodes,false,nullptr,g,n));}
  {const struct stat* nodes[graphics_node_count]={nullptr,nullptr,&mali,&iommu,&shm};assert(!resolve_graphics_groups(nodes,true,&shm_dir,g,n));}
  // Allowlisted process name
  assert(!strcmp(resolve_process_name(nullptr),"hisenseUI"));
  assert(!strcmp(resolve_process_name("SystemUI"),"SystemUI"));
  assert(!strcmp(resolve_process_name("evil"),"hisenseUI"));
 }
 int output=open("/dev/null",O_WRONLY);assert(output>=0);assert(dup2(output,3)==3);if(output!=3)close(output);
 {
  TrialApplication app;
  for(unsigned cycle=0;cycle<20;++cycle){
   assert(app.accept_launcher_focus(0));assert(app.begin());assert(!app.resume_owned());
   Release release;release.app=&app;pthread_t thread;assert(!pthread_create(&thread,nullptr,release_worker,&release));
   while(!app.cancelled())usleep(1000);
   assert(!release.done);app.released();assert(!pthread_join(thread,nullptr));assert(release.result==0);
   assert(app.onResume("","")==0);assert(app.onGetFocus()==0);assert(!app.begin());
   assert(app.resume_owned());assert(!app.begin()); // fresh requestFocus is still required
  }
  assert(app.onDestroy("","")==0);assert(!app.resume_owned());assert(!app.begin());
 }
 {
  TrialApplication app;assert(!app.accept_launcher_focus(-1));assert(!app.begin());
  assert(!app.accept_launcher_focus(3));assert(!app.begin());
  assert(app.accept_launcher_focus(0));assert(app.begin()); // No onGetFocus callback needed for launcher.
  app.released();app.finish();assert(!app.accept_launcher_focus(0));assert(!app.begin());
 }
 for(int value=BOOTSTRAP;value<=UNREGISTERING;++value){
  int fds[2];assert(!pipe(fds));pid_t child=fork();assert(child>=0);
  if(!child){close(fds[0]);assert(dup2(fds[1],3)==3);close(fds[1]);phase=value;deadline(SIGALRM);}
  close(fds[1]);char line[128]={};assert(read(fds[0],line,sizeof(line)-1)>0);close(fds[0]);
  int status;assert(waitpid(child,&status,0)==child&&WIFEXITED(status)&&WEXITSTATUS(status)==124);
  const char* names[]={"bootstrap","registration","focus-request","graphics","shutdown"};
  assert(strstr(line,"\"stage\":\"deadline\"")&&strstr(line,names[value]));
 }
 {
  TrialApplication app;assert(app.getName()=="launcher");assert(!app.begin());
  DFBInputEvent e={DIET_KEYPRESS,DIKS_CURSOR_RIGHT};assert(app.onKeyEvent(&e)==-1);assert(app.input(&e)==0);
  assert(app.onGetFocus()==0);assert(app.begin());assert(app.input(&e)==1);
  enum launcher_key key;int down;assert(app.next(&key,&down)==1&&key==LAUNCH_RIGHT&&down==1);
  assert(app.next(&key,&down)==0);
  Release release;release.app=&app;pthread_t thread;assert(!pthread_create(&thread,nullptr,release_worker,&release));
  while(!app.cancelled())usleep(1000);
  assert(!release.done);app.released();assert(!pthread_join(thread,nullptr));assert(release.done&&release.result==0);
  app.finish();assert(app.onDestroy("","")==0);assert(!app.begin());
 }
 {
  TrialApplication app;assert(app.onGetFocus()==0);assert(app.begin());app.finish();
  assert(app.onDestroy("","")==-1); // Missing cleanup must never be acknowledged.
 }
 {
  TrialApplication app;assert(app.onGetFocus()==0);assert(app.begin());
  DFBInputEvent e={DIET_KEYPRESS,DIKS_CURSOR_RIGHT};
  for(unsigned i=0;i<64;++i)assert(app.input(&e)==1);
  assert(app.input(&e)==0&&app.cancelled()); // No silent key loss/reordering.
 }
 {
  TrialApplication app;assert(app.onGetFocus()==0);assert(app.begin());
  Release release;release.app=&app;pthread_t thread;assert(!pthread_create(&thread,nullptr,release_worker,&release));
  assert(!pthread_join(thread,nullptr));assert(release.result==-1); // Bounded timeout without fake release.
  app.finish();
 }
 {
  TrialApplication app;DFBInputEvent e={DIET_KEYPRESS,DIKS_ENTER};
  assert(app.onGetFocus()==0);assert(app.onKeyEvent(&e)==-1);
  assert(app.begin());assert(app.onKeyEvent(&e)==0);
  enum launcher_key key;int down;assert(app.next(&key,&down)==1&&key==LAUNCH_SELECT&&down==1);
  e.type=DIET_KEYRELEASE;assert(app.onKeyEvent(&e)==0);assert(app.next(&key,&down)==1&&down==0);
  e.type=DIET_KEYPRESS;e.key_symbol=0;e.key_code=28;e.flags=0;
  assert(app.onKeyEvent(&e)==-1);e.flags=DIEF_KEYCODE;e.key_code=29;assert(app.onKeyEvent(&e)==-1);
  e.key_code=28;assert(app.onKeyEvent(&e)==0);assert(e.key_symbol==0);
  assert(app.next(&key,&down)==1&&key==LAUNCH_SELECT&&down==1);
  app.released();e.type=DIET_KEYPRESS;assert(app.onKeyEvent(&e)==-1);assert(app.input(&e)==0);
  assert(app.next(&key,&down)==0);
 }
 {
  int fds[2];assert(pipe(fds)==0);assert(dup2(fds[1],8)==8);close(fds[1]);
  capture_routes=true;capture_route("event","browser","lastsource","test-private");capture_routes=false;close(8);
  char text[4096]={};assert(read(fds[0],text,sizeof(text)-1)>0);close(fds[0]);
  assert(strstr(text,"746573742d70726976617465")&&!strstr(text,"test-private"));
 }
 {
  navigation_only=true;
  TrialApplication app;assert(app.accept_launcher_focus(0));assert(app.begin());
  for(int symbol:{DIKS_CURSOR_DOWN,DIKS_ENTER,DIKS_HOME,DIKS_BACK}){
   DFBInputEvent e={DIET_KEYPRESS,symbol};assert(app.input(&e)==0);assert(app.onKeyEvent(&e)==-1);
   e.type=DIET_KEYRELEASE;assert(app.input(&e)==0);assert(app.onKeyEvent(&e)==-1);
  }
  enum launcher_key key;int down;assert(!app.next(&key,&down));app.released();navigation_only=false;
 }
 {
  // APM arrows (profile apmArrowKeys, MTK9655): refused by default, admitted when enabled.
  TrialApplication app;assert(app.accept_launcher_focus(0));assert(app.begin());
  DFBInputEvent e={DIET_KEYPRESS,DIKS_CURSOR_DOWN};assert(!apm_arrow_keys);assert(app.onKeyEvent(&e)==-1);
  apm_arrow_keys=true;assert(app.onKeyEvent(&e)==0);
  enum launcher_key key;int down;assert(app.next(&key,&down)==1&&key==LAUNCH_DOWN&&down==1);
  e.type=DIET_KEYRELEASE;assert(app.onKeyEvent(&e)==0);assert(app.next(&key,&down)==1&&key==LAUNCH_DOWN&&down==0);
  apm_arrow_keys=false;app.released();
 }
 {
  // Idle app statuses: stopped/failed always; resident states only when the profile lists them.
  assert(idle_app_status("browser","stopped")&&idle_app_status("AirPlayBridge","failed"));
  assert(!idle_app_status("browser","background")&&!idle_app_status("AirPlayBridge","paused"));
  resident_idle_status="browser:background,AirPlayBridge:paused";
  assert(idle_app_status("browser","background")&&idle_app_status("AirPlayBridge","paused"));
  assert(!idle_app_status("browser","paused")&&!idle_app_status("AirPlayBridge","background"));
  assert(!idle_app_status("browser","started")&&!idle_app_status("browser","back"));
  resident_idle_status.clear();
 }
 {
  // STR standby/resume (matching stock hisenseUI): keep DirectFB open across STR,
  // send APP_STATUS_FINISH_SUSPEND (8) on reason 2, reacquire focus + redraw on wake,
  // while keeping non-STR focus loss and onReleaseResource tearing down graphics.
  struct StatusCapture { std::string app; int status=0; int calls=0; } cap;
  auto capture_status=[](void* ctx,const std::string& a,int st)->int{
   auto* c=static_cast<StatusCapture*>(ctx);c->app=a;c->status=st;++c->calls;return 0;
  };
  TrialApplication app;app.set_apm_status_client(&cap,capture_status);
  assert(app.accept_launcher_focus(0));assert(app.begin());
  // Non-STR reason (1) does not send FINISH_SUSPEND or cancel graphics.
  assert(app.onSTRSuspend("launcher",hs::appmanager::APMSuspendReason_t(1))==0);
  assert(cap.calls==0&&!app.cancelled()&&app.focused()&&!app.take_str_boot_resume());
  // Deep STR (reason 2): suspending -> lost focus -> suspend -> resume -> resuming.
  assert(app.onSTRSuspending("launcher",hs::appmanager::APMSuspendReason_t(2))==0);
  assert(!app.cancelled()&&app.focused());
  assert(app.onLostFocus()==0&&!app.cancelled()&&app.focused());
  assert(app.onSuspend("","")==0&&!app.cancelled()&&app.focused());
  assert(app.onSTRSuspend("launcher",hs::appmanager::APMSuspendReason_t(2))==0);
  assert(cap.calls==1&&cap.app=="launcher"&&cap.status==8&&!app.cancelled()&&app.focused());
  assert(app.onSTRResume("launcher",hs::appmanager::APMResumeReason_t(2))==0);
  assert(app.take_str_reacquire_focus()&&!app.take_str_reacquire_focus());
  assert(app.take_str_redraw()&&!app.take_str_redraw());
  assert(app.take_str_boot_resume()&&!app.take_str_boot_resume());
  assert(app.onSTRResuming("launcher",hs::appmanager::APMResumeReason_t(2))==0);
  assert(!app.take_str_reacquire_focus()&&app.take_str_redraw()&&!app.take_str_redraw());
  assert(!app.take_str_boot_resume());
  assert(!app.cancelled()&&app.focused());
  // Short standby (IdleState -> WorkingState): onSTRSuspending -> onSTRResuming without onSTRResume.
  assert(app.onSTRSuspending("launcher",hs::appmanager::APMSuspendReason_t(2))==0);
  assert(app.onLostFocus()==0&&!app.cancelled()&&app.focused());
  assert(app.onSTRResuming("launcher",hs::appmanager::APMResumeReason_t(2))==0);
  assert(app.take_str_reacquire_focus()&&!app.take_str_reacquire_focus());
  assert(app.take_str_redraw()&&!app.take_str_redraw());
  assert(app.take_str_boot_resume()&&!app.take_str_boot_resume());
  // Immediately after short standby wake, ordinary onLostFocus must tear down graphics again.
  auto lost_worker=[](void* p)->void*{auto* r=static_cast<Release*>(p);r->result=r->app->onLostFocus();r->done=true;return nullptr;};
  Release lost;lost.app=&app;pthread_t thread;assert(!pthread_create(&thread,nullptr,lost_worker,&lost));
  while(!app.cancelled())usleep(1000);
  app.released();assert(!pthread_join(thread,nullptr));assert(lost.result==0);
  // Even during STR, explicit onReleaseResource still forces graphics teardown.
  assert(app.resume_owned()&&app.accept_launcher_focus(0)&&app.begin());
  assert(app.onSTRSuspending("launcher",hs::appmanager::APMSuspendReason_t(2))==0);
  Release release;release.app=&app;assert(!pthread_create(&thread,nullptr,release_worker,&release));
  while(!app.cancelled())usleep(1000);
  app.released();assert(!pthread_join(thread,nullptr));assert(release.result==0);
 }
 {
  // Incoming AirPlayBridge APM event latches sessionid cleanly and consumes once.
  TrialApplication app;
  std::string from,sid;uint64_t at=0;
  assert(!app.peek_airplay(from,sid,at));
  // Unrelated / malformed AirPlay events are ignored.
  assert(app.notifyAppEventMessage("other","launcher","{\"type\":\"AirPlayMessage\",\"cmd\":\"startAirPlay\",\"sessionid\":\"BRIDGE-1\"}")==0);
  assert(!app.peek_airplay(from,sid,at));
  assert(app.notifyAppEventMessage("AirPlayBridge","launcher","{\"type\":\"AirPlayKeyStatus\",\"status\":\"OK\"}")==0);
  assert(!app.peek_airplay(from,sid,at));
  assert(app.notifyAppEventMessage("AirPlayBridge","launcher","{\"type\":\"AirPlayMessage\",\"cmd\":\"switchInput\",\"to\":\"HDMI1\",\"sessionid\":\"BRIDGE-2\"}")==0);
  assert(!app.peek_airplay(from,sid,at));
  assert(app.notifyAppEventMessage("AirPlayBridge","launcher","{\"type\":\"AirPlayMessage\",\"cmd\":\"startAirPlay\",\"sessionid\":\"\"}")==0);
  assert(!app.peek_airplay(from,sid,at));
  // Valid startAirPlay latches with AirPlayApp.
  assert(app.notifyAppEventMessage("AirPlayBridge","launcher","{\"type\":\"AirPlayMessage\",\"source\":\"AirPlayBridge\",\"cmd\":\"startAirPlay\",\"sessionid\":\"BRIDGE-123.4\"}")==0);
  assert(app.peek_airplay(from,sid,at)&&from=="AirPlayApp"&&sid=="BRIDGE-123.4");
  assert(app.take_airplay(from,sid)&&from=="AirPlayApp"&&sid=="BRIDGE-123.4");
  assert(!app.peek_airplay(from,sid,at)&&!app.take_airplay(from,sid));
  // Valid switchInput to AirPlay latches with SwitchInput and navigation_only ignores it.
  assert(app.notifyAppEventMessage("AirPlayBridge","launcher","{\"type\":\"AirPlayMessage\",\"cmd\":\"switchInput\",\"to\":\"AirPlay\",\"sessionid\":\"BRIDGE-567\"}")==0);
  assert(app.take_airplay(from,sid)&&from=="SwitchInput"&&sid=="BRIDGE-567");
  navigation_only=true;
  assert(app.notifyAppEventMessage("AirPlayBridge","launcher","{\"type\":\"AirPlayMessage\",\"cmd\":\"startAirPlay\",\"sessionid\":\"BRIDGE-999\"}")==0);
  assert(!app.peek_airplay(from,sid,at));
  navigation_only=false;
 }
 stopping=0;{TrialApplication app;stop_signal(SIGTERM);assert(app.cancelled());assert(!app.begin());}stopping=0;
 // Launcher swap ID and TVD setting key normalization guards.
 assert(is_valid_launcher_swap_id("default"));
 assert(is_valid_launcher_swap_id("minimal-exec"));
 assert(is_valid_launcher_swap_id("tvos_exec2"));
 assert(!is_valid_launcher_swap_id(nullptr));
 assert(!is_valid_launcher_swap_id(""));
 assert(!is_valid_launcher_swap_id("builtin"));
 assert(!is_valid_launcher_swap_id("../escape"));
 assert(!is_valid_launcher_swap_id("BadUpper"));
 assert(normalize_tvd_setting_key("Volume") == "volume");
 assert(normalize_tvd_setting_key("Lip sync") == "lip_sync");
 assert(normalize_tvd_setting_key("Picture-Mode") == "picture_mode");
}
'''


class NativeReplacementTests(unittest.TestCase):
    def test_release_acknowledgements_and_owned_input(self):
        compiler = shutil.which('g++')
        if not compiler:
            self.skipTest('g++ required')
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'directfb.h').write_text('#pragma once\n' + FAKE)
            (root / 'fixture.cpp').write_text(FIXTURE)
            command = [compiler, '-std=c++11', '-Wall', '-Wextra', '-Werror',
                       '-Wno-unused-function', '-pthread', '-I' + str(root),
                       '-I' + str(HERE), str(root / 'fixture.cpp'), '-o', str(root / 'fixture')]
            result = subprocess.run(command, capture_output=True, text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stderr)
            subprocess.run([str(root / 'fixture')], check=True, timeout=8)


if __name__ == '__main__':
    unittest.main()
