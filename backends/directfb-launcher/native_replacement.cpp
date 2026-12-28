// SPDX-License-Identifier: MIT
// Temporary P1015 replacement trial, not an installed startup program.
#include "native_app_interface.hpp"
#include "native_hotkeys.hpp"
#include "native_session_protocol.hpp"
#include "model_record.hpp"
#ifndef PICOJSON_USE_LOCALE
#define PICOJSON_USE_LOCALE 0
#endif
#include "alvidaa/vendor/picojson.h"
extern "C" {
#include "launcher.h"
#ifdef ALVIDAA_FMTV
#include "fmtv/present.h"
#endif
int alvidaa_loader_prepare_client(void);
}
#ifdef ALVIDAA_NATIVE_UI
// This header also declares the C++ typed settings adapter entry point.
#include "alvidaa/c_api.h"
#endif
#ifndef ALVIDAA_REPLACEMENT_TEST
#include <boost/shared_ptr.hpp>
#endif
#include <atomic>
#include <mutex>
#ifdef ALVIDAA_FMTV
#include "native_ui_gate.hpp"
#endif
#include <cerrno>
#include <cstring>
#include <dlfcn.h>
#include <grp.h>
#include <fcntl.h>
#include <linux/capability.h>
#include <sys/syscall.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

using namespace hs::appmanager;
static const gid_t graphics_groups[] __attribute__((unused))={3010,3013};
static bool __attribute__((unused)) graphics_device_matches(unsigned index,const struct stat& device) {
    return index<2&&S_ISCHR(device.st_mode)&&device.st_uid==0&&
           device.st_gid==graphics_groups[index]&&(device.st_mode&0060)==0060;
}
// The UI keeps only the groups of these root-owned, group-rw graphics nodes, found
// by probing what exists (never stock's admin caps, never a per-model gid list).
// MTK9602: fusion 3010, fb 3013, mali 3016. MTK9655 (rtype-cpu): dfb 3038, mali;
// DirectFBCreate needs the fusion shm file (root:mi 3010 0660) and surface Lock
// maps dmabufs through /dev/iommu_mtkd (root:iommu 3037). Those two "extra" nodes are
// probed only when the profile is mtk9655-systemui (ALVIDAA_EXTRA_GRAPHICS_NODES=1),
// so other models keep exactly the fusion0/fb0/mali0 groups.
struct GraphicsNode { const char* path; bool regular_file; bool required; bool invalid_is_fatal; bool extra; };
static const char graphics_shm_dir[]="/dev/shm/shm_tmp";
static const GraphicsNode graphics_nodes[]={
    {"/dev/fusion0",false,true,true,false},
    {"/dev/fb0",false,false,true,false},
    {"/dev/mali0",false,false,false,false},
    {"/dev/iommu_mtkd",false,false,false,true},
    {"/dev/shm/shm_tmp/fusion.0",true,false,false,true},
};
static constexpr size_t graphics_node_count=sizeof(graphics_nodes)/sizeof(graphics_nodes[0]);
// Extra nodes must also not be world-writable. The tmpfs file must have one link (no
// hard link of some other root file) in a root-owned directory that others cannot
// write, or can only write with the sticky bit set (so they cannot replace root's file).
static bool graphics_node_valid_gid(const struct stat& node,const GraphicsNode& spec,
                                    const struct stat* shm_dir,gid_t& gid_out) {
    if(!(spec.regular_file?S_ISREG(node.st_mode):S_ISCHR(node.st_mode))||node.st_uid!=0||node.st_gid<100||
       (node.st_mode&0060)!=0060)return false;
    if(spec.extra&&((node.st_mode&0002)||node.st_gid!=(spec.regular_file?3010u:3037u)))return false;
    if(spec.regular_file&&(node.st_nlink!=1||!shm_dir||!S_ISDIR(shm_dir->st_mode)||shm_dir->st_uid!=0||
       ((shm_dir->st_mode&0022)&&!(shm_dir->st_mode&S_ISVTX))))return false;
    gid_out=node.st_gid;
    return true;
}
// nodes[i] is the lstat of graphics_nodes[i], or null when the node is absent; shm_dir is
// the lstat of graphics_shm_dir or null. Extra nodes count only when extra_nodes is set.
static bool resolve_graphics_groups(const struct stat* const nodes[graphics_node_count],bool extra_nodes,
                                    const struct stat* shm_dir,gid_t out[graphics_node_count],size_t& count) {
    count=0;
    for(size_t i=0;i<graphics_node_count;++i){
        gid_t gid=0;
        if(graphics_nodes[i].extra&&!extra_nodes)continue;
        if(!nodes[i]){if(graphics_nodes[i].required)return false;continue;}
        if(!graphics_node_valid_gid(*nodes[i],graphics_nodes[i],shm_dir,gid)){
            if(graphics_nodes[i].invalid_is_fatal)return false;
            continue;
        }
        bool seen=false;
        for(size_t j=0;j<count;++j)seen=seen||out[j]==gid;
        if(!seen)out[count++]=gid;
    }
    return count>0;
}
// Arrow keys delivered only through APM KeyArrive (MTK9655, profile apmArrowKeys).
static bool apm_arrow_keys=false;
// App statuses the idle check treats as not owning the screen besides stopped/failed:
// "target:status" entries from the profile's residentIdleStatus (MTK9655 with
// SystemUI gone: browser:background, AirPlayBridge:paused).
static std::string resident_idle_status;
static bool idle_app_status(const char* target,const std::string& value) {
    if(value=="stopped"||value=="failed")return true;
    const std::string entry=std::string(target)+":"+value;
    size_t pos=0;
    while(pos<=resident_idle_status.size()){
        size_t comma=resident_idle_status.find(',',pos);
        if(comma==std::string::npos)comma=resident_idle_status.size();
        if(resident_idle_status.compare(pos,comma-pos,entry)==0&&comma-pos==entry.size())return true;
        pos=comma+1;
    }
    return false;
}
static const char* resolve_process_name(const char* preferred) {
    if(preferred&&!strcmp(preferred,"SystemUI"))return "SystemUI";
    return "hisenseUI";
}
static bool is_native_app_route(const std::string& route) {
    if(route.size()<=7||route.size()>55||route.compare(0,7,"native_")!=0)return false;
    const char c0=route[7];
    if(!((c0>='a'&&c0<='z')||(c0>='0'&&c0<='9')))return false;
    for(size_t i=8;i<route.size();++i){
        const char c=route[i];
        if(!((c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='_'||c=='-'))return false;
    }
    return true;
}
static volatile sig_atomic_t stopping;
static bool navigation_only=false;
#ifdef ALVIDAA_FMTV
// Settings trial implies navigation_only: every input/action/announce/save guard stays closed.
static bool settings_trial=false;
#endif
static void stop_signal(int) { stopping=1; }
enum TrialPhase { BOOTSTRAP, REGISTERING, REQUESTING_FOCUS, GRAPHICS, UNREGISTERING };
static volatile sig_atomic_t phase=BOOTSTRAP;
static void deadline(int) {
    // Only async-signal-safe writes: the native call may hold libc locks.
#define TIMEOUT(label) do { const char text[]="{\"stage\":\"deadline\",\"phase\":\"" label "\"}\n"; ssize_t n=write(3,text,sizeof(text)-1);(void)n; } while(0)
    switch(phase){
    case REGISTERING:TIMEOUT("registration");break;
    case REQUESTING_FOCUS:TIMEOUT("focus-request");break;
    case GRAPHICS:TIMEOUT("graphics");break;
    case UNREGISTERING:TIMEOUT("shutdown");break;
    default:TIMEOUT("bootstrap");break;
    }
#undef TIMEOUT
    _exit(124);
}
static uint64_t now_ms() { timespec t={}; if(clock_gettime(CLOCK_MONOTONIC,&t))return 0; return uint64_t(t.tv_sec)*1000+t.tv_nsec/1000000; }
static void report(const char* stage) { if(dprintf(3,"{\"stage\":\"%s\"}\n",stage)<0)stopping=1; }
static void report_result(const char* stage,int result) {
    if(dprintf(3,"{\"stage\":\"%s\",\"result\":%d,\"timeMs\":%llu}\n",stage,result,
               static_cast<unsigned long long>(now_ms()))<0)stopping=1;
}
// Optional private diagnostic channel, established before vendor bootstrap.
// Opaque APM arguments must be collected under server/keys/, never public receipts.
static bool capture_routes=false;
#ifndef ALVIDAA_REPLACEMENT_TEST
static std::string profile_callback_identity();
#endif
static void capture_route(const char* callback,const std::string& a,const std::string& b,const std::string& c="") {
    if(!capture_routes||a.size()+b.size()+c.size()>1024)return;
    auto hex=[](const std::string& value){const char digits[]="0123456789abcdef";std::string out;
        for(unsigned char ch:value){out+=digits[ch>>4];out+=digits[ch&15];}return out;};
    std::string identity;
#ifndef ALVIDAA_REPLACEMENT_TEST
    identity=profile_callback_identity();
#endif
    if(dprintf(8,"{\"callback\":\"%s\",\"timeMs\":%llu,\"a\":\"%s\",\"b\":\"%s\",\"c\":\"%s\"%s}\n",callback,
        static_cast<unsigned long long>(now_ms()),hex(a).c_str(),hex(b).c_str(),hex(c).c_str(),identity.c_str())<0)stopping=1;
}
// Source Home route. The APM key callback only latches; the owner thread
// returns to the launcher. Armed only while an input is shown (source Native).
static bool source_trial=false;
// Journey trial: harness-sequenced source and app steps in one process on the
// normal production UI and session (source supervisor and app broker both live).
static bool journey_trial=false;
static std::atomic<bool> source_home_armed{false},source_home_held{false},source_home_requested{false};
static std::atomic<int> source_wake_symbol{0},source_pending_hotkey{0};
// Same physical press/release pairing as the broker's Plex Home profile.
// Also lets dedicated Source/Settings/App remote buttons wake from an input.
static bool source_overlay_key(const DFBInputEvent* event) {
    if(!source_home_armed.load())return false;
    const bool is_home=event->key_symbol==DIKS_HOME;
    const bool is_wake=!is_home&&!source_trial&&!journey_trial&&native_hotkeys::wakes_from_source(native_hotkeys::lookup(event->key_symbol).kind);
    if(!is_home&&!is_wake)return false;
    if(event->type==DIET_KEYPRESS){
        if(event->flags&native_hotkeys::kRepeatFlag)return true;
        source_home_held=true;source_wake_symbol=event->key_symbol;return true;
    }
    if(event->type==DIET_KEYRELEASE&&source_home_held.load()&&source_wake_symbol.load()==event->key_symbol){
        source_home_held=false;source_wake_symbol=0;
        report(is_home?"source-home-key":"source-hotkey-wake");
        // The bounded trials use their own labelled injected Home, not the remote.
        if(!source_trial&&!journey_trial){
            source_pending_hotkey=is_wake?event->key_symbol:0;
            source_home_requested=true;
        }
        return true;
    }
    return false;
}
// Screen Sharing: while the source is active every key but volume belongs to it.
// Back, Home and Exit ask the owner thread to stop the cast.
static std::atomic<bool> share_armed{false},share_stop_requested{false};
static bool share_key(const DFBInputEvent* event) {
    // Releases pass so the press that opened the tile is never left held.
    if(!share_armed.load()||event->type!=DIET_KEYPRESS)return false;
    using native_hotkeys::Kind;
    const Kind kind=native_hotkeys::lookup(event->key_symbol).kind;
    if(kind==Kind::VolumeUp||kind==Kind::VolumeDown||kind==Kind::Mute)return false;
    switch(event->key_symbol){
    case DIKS_BACK:case DIKS_HOME:case DIKS_EXIT:case DIKS_ESCAPE:
        share_stop_requested=true;
        break;
    default:break;
    }
    return true;
}
// Direct in-app hotkey switching: armed while a native/browser app owns the
// screen (NativeSession::Native, not an input source). Pressing a dedicated
// App/Source/Settings/Picture/Sound hotkey latches the symbol and signals
// app-switch to the broker so the app exits cleanly and the launcher immediately
// dispatches the target hotkey on return.
static std::atomic<bool> app_hotkey_armed{false},app_input_armed{false};
static std::atomic<unsigned> app_hotkey_generation{0};
static std::atomic<int> app_wake_symbol{0},app_pending_hotkey{0};
static std::mutex app_hotkey_mutex;
static std::string app_hotkey_selection;
// Physical APM audio keys for the foreground app. Keep model RPC off the callback
// thread and discard stale repeats when the app returns or the TV stalls.
struct AppAudioPress { native_hotkeys::Kind kind; unsigned generation; uint64_t at; };
static std::vector<AppAudioPress> app_audio;
static bool take_app_audio(unsigned generation,uint64_t now,native_hotkeys::Kind& kind) {
    std::lock_guard<std::mutex> l(app_hotkey_mutex);
    while(!app_audio.empty()){
        const auto press=app_audio.front();
        app_audio.erase(app_audio.begin());
        if(app_input_armed.load()&&
           press.generation==generation&&now-press.at<=400){
            kind=press.kind;
            return true;
        }
    }
    return false;
}
#ifdef ALVIDAA_NATIVE_UI
static std::mutex ime_mutex;
static unsigned ime_generation=0;
static std::string ime_message,ime_sender;
static std::atomic<bool> ime_open{false};
static std::vector<int> ime_keys; // APM presses for the keyboard, under ime_mutex.
// Takes the navigation keys while the browser keyboard is open. Returning them
// as handled stops APM offering them to Chromium.
static bool ime_overlay_key(const DFBInputEvent* event) {
    if(!ime_open.load())return false;
    int symbol=event->key_symbol;
    if(symbol==0&&(event->flags&DIEF_KEYCODE)&&event->key_code==28)symbol=DIKS_ENTER;
    switch(symbol){
    case DIKS_CURSOR_UP:case DIKS_CURSOR_DOWN:case DIKS_CURSOR_LEFT:case DIKS_CURSOR_RIGHT:
    case DIKS_ENTER:case DIKS_OK:case DIKS_SELECT:case DIKS_BACK:break;
    default:return false;
    }
    if(event->type==DIET_KEYPRESS){
        std::lock_guard<std::mutex> lock(ime_mutex);
        if(ime_keys.size()<32)ime_keys.push_back(symbol);
    }
    return true;
}
#endif
static bool app_overlay_key(const DFBInputEvent* event) {
    if(!app_input_armed.load())return false;
    if(event->key_symbol==DIKS_HOME||event->key_symbol==DIKS_EXIT){
        app_wake_symbol=0;app_pending_hotkey=0;
        return false;
    }
    const auto hk=native_hotkeys::lookup(event->key_symbol);
    using native_hotkeys::Kind;
    if(hk.kind==Kind::VolumeUp||hk.kind==Kind::VolumeDown||hk.kind==Kind::Mute){
        std::lock_guard<std::mutex> l(app_hotkey_mutex);
        if(!app_input_armed.load())return false;
        if(event->type==DIET_KEYPRESS&&app_audio.size()<8&&
           (hk.kind!=Kind::Mute||!(event->flags&native_hotkeys::kRepeatFlag)))
            app_audio.push_back({hk.kind,app_hotkey_generation.load(),now_ms()});
        return true;
    }
    if(!app_hotkey_armed.load()||!native_hotkeys::wakes_from_source(hk.kind))return false;
    if(hk.kind==native_hotkeys::Kind::App&&hk.app_id){
        std::lock_guard<std::mutex> l(app_hotkey_mutex);
        if(app_hotkey_selection==hk.app_id)return false;
    }
    if(event->type==DIET_KEYPRESS){
        if(event->flags&native_hotkeys::kRepeatFlag)return true;
        // MTK9655 delivers two presses without a release while an app has focus;
        // MTK9602 delivers press then release. Both complete cleanly here.
        const int held=app_wake_symbol.load();
        if(held!=event->key_symbol){
            app_wake_symbol=event->key_symbol;
            return true;
        }
    }else if(event->type==DIET_KEYRELEASE){
        if(app_wake_symbol.load()!=event->key_symbol)return false;
    }else{
        return false;
    }
    app_wake_symbol=0;
    app_pending_hotkey=event->key_symbol;
    report("app-hotkey-switch");
    capture_route("app-switch",std::to_string(app_hotkey_generation.load()),hk.app_id?hk.app_id:"");
    return true;
}
template<class T> static T load_symbol(const char* name) {
    void* p=dlsym(RTLD_DEFAULT,name);
    if(!p){report("missing-symbol");_exit(125);}
    return reinterpret_cast<T>(p);
}

static bool parse_airplay_event(const std::string& src,const std::string& payload,
                                std::string& from_out,std::string& sid_out) {
    if(src!="AirPlayBridge")return false;
    std::map<std::string,std::string> fields;
    if(!alvidaa_model_record::decode(payload,{"type","cmd","sessionid"},fields))return false;
    if(fields["type"]!="AirPlayMessage"||fields["sessionid"].empty())return false;
    if(fields["cmd"]=="startAirPlay"){
        from_out="AirPlayApp";sid_out=fields["sessionid"];return true;
    }
    if(fields["cmd"]=="switchInput"){
        std::map<std::string,std::string> sw;
        if(!alvidaa_model_record::decode(payload,{"type","cmd","sessionid","to"},sw))return false;
        if(sw["to"]=="AirPlay"){
            from_out="SwitchInput";sid_out=sw["sessionid"];return true;
        }
    }
    return false;
}

enum class KeyPath { DirectFB=0, Apm=1 };
class TrialApplication final : public AppInterface {
    pthread_mutex_t mutex_;
    pthread_cond_t released_;
    bool active_=false, quit_=false, paused_=false, clean_=true, focused_=false;
    bool str_suspended_=false, str_focus_lost_=false;
    std::atomic<bool> str_reacquire_focus_{false};
    std::atomic<bool> str_redraw_{false};
    std::atomic<bool> str_boot_resume_{false};
    using NotifyStatusFn = int(*)(void*,const std::string&,int);
    void* apm_client_=nullptr;
    NotifyStatusFn notify_status_=nullptr;
    static constexpr int kStrSuspendReason=2;
    static constexpr int kAppStatusFinishSuspend=8;
    pthread_t renderer_={};
    struct Key { enum launcher_key key; int down; } queue_[64];
    unsigned head_=0, count_=0;
    int hotkeys_[16]={};
    unsigned hotkey_head_=0, hotkey_count_=0;
    std::atomic<int> cec_vol_delta_{0};
    bool airplay_pending_=false;
    std::string airplay_from_,airplay_sessionid_;
    uint64_t airplay_at_=0;
    // Every physical key reaches input() twice: the APM callback (immediate)
    // and the polled DirectFB buffer (batched), e.g. D(apm) U(apm) D(dfb) U(dfb).
    // Admit one press per physical key: the first path to report a press owns
    // it; the other path's copy of that press and its release are dropped.
    static constexpr uint64_t kOtherPathPressMs=500;
    struct PressPath { int holder=-1,last=-1;uint64_t at=0;unsigned suppressed=0; } press_[LAUNCH_DIGIT9+1];
    struct HotkeyPath { int symbol=0;int holder=-1,last=-1;uint64_t at=0;unsigned suppressed=0; } hotkey_paths_[8];
    void reset_press_paths() {
        for(auto& p:press_)p=PressPath();
        for(auto& p:hotkey_paths_)p=HotkeyPath();
        hotkey_head_=0;hotkey_count_=0;
        cec_vol_delta_.store(0);
    }
    HotkeyPath& find_hotkey_path(int symbol) {
        size_t empty=8,oldest=0;
        for(size_t i=0;i<8;++i){
            if(hotkey_paths_[i].symbol==symbol)return hotkey_paths_[i];
            if(!hotkey_paths_[i].symbol&&empty==8)empty=i;
            if(hotkey_paths_[i].at<hotkey_paths_[oldest].at)oldest=i;
        }
        const size_t slot=empty<8?empty:oldest;
        hotkey_paths_[slot]=HotkeyPath();hotkey_paths_[slot].symbol=symbol;
        return hotkey_paths_[slot];
    }
    bool duplicate_press(enum launcher_key key,bool down,KeyPath path,uint64_t now) {
        PressPath& p=press_[key];const int from=int(path);const unsigned bit=1u<<unsigned(from);
        if(!down){
            if(p.suppressed&bit){
                p.suppressed&=~bit;
                if(p.holder>=0&&p.holder!=from){p.holder=-1;return false;}
                return true;
            }
            p.holder=-1;return false;
        }
        const bool other_holds=p.holder>=0&&p.holder!=from;
        const bool other_recent=p.holder<0&&p.last>=0&&p.last!=from&&now>=p.at&&now-p.at<kOtherPathPressMs;
        if(other_holds||other_recent){p.suppressed|=bit;return true;}
        p.suppressed&=~bit;p.holder=from;p.last=from;p.at=now;return false;
    }
    bool duplicate_hotkey_path(int symbol,bool down,KeyPath path,uint64_t now,bool& same_path_repeat) {
        HotkeyPath& p=find_hotkey_path(symbol);const int from=int(path);const unsigned bit=1u<<unsigned(from);
        same_path_repeat=false;
        if(!down){
            if(p.suppressed&bit){p.suppressed&=~bit;return true;}
            if(p.holder==from)p.holder=-1;
            return false;
        }
        const bool other_holds=p.holder>=0&&p.holder!=from;
        const bool other_recent=p.holder<0&&p.last>=0&&p.last!=from&&now>=p.at&&now-p.at<kOtherPathPressMs;
        if(other_holds||other_recent){p.suppressed|=bit;return true;}
        same_path_repeat=p.holder==from;
        p.suppressed&=~bit;p.holder=from;p.last=from;p.at=now;return false;
    }
public:
    std::atomic<unsigned> frames{0};
    TrialApplication() {
        pthread_condattr_t attr;
        if(pthread_mutex_init(&mutex_,nullptr)||pthread_condattr_init(&attr))_exit(125);
        if(pthread_condattr_setclock(&attr,CLOCK_MONOTONIC)||pthread_cond_init(&released_,&attr))_exit(125);
        pthread_condattr_destroy(&attr);
    }
    ~TrialApplication() override { pthread_cond_destroy(&released_); pthread_mutex_destroy(&mutex_); }
    std::string getName() override { return "launcher"; }
    bool active() { pthread_mutex_lock(&mutex_);bool v=active_;pthread_mutex_unlock(&mutex_);return v; }
    bool focused() { pthread_mutex_lock(&mutex_);bool v=focused_;pthread_mutex_unlock(&mutex_);return v; }
    bool cancelled() { pthread_mutex_lock(&mutex_);bool v=quit_||paused_;pthread_mutex_unlock(&mutex_);return v||stopping; }
    bool accept_launcher_focus(int result) {
        // P1015 ApplicationManager::requestFocus explicitly skips handleGetFocus
        // for "launcher". A successful request, not a fabricated callback,
        // admits this role's rendering. This does not assert exclusive focus.
        pthread_mutex_lock(&mutex_);
        bool accepted=result==0&&!quit_&&!stopping;
        if(accepted)focused_=true;
        pthread_mutex_unlock(&mutex_);return accepted;
    }
    bool begin() {
        pthread_mutex_lock(&mutex_);
        bool ok=!quit_&&!paused_&&!stopping&&focused_&&!active_;
        if(ok){active_=true;clean_=false;renderer_=pthread_self();}
        pthread_mutex_unlock(&mutex_);return ok;
    }
    void released() {
        pthread_mutex_lock(&mutex_);active_=false;clean_=true;count_=0;reset_press_paths();
        pthread_cond_broadcast(&released_);pthread_mutex_unlock(&mutex_);report("graphics-released");
    }
    void finish() {
        pthread_mutex_lock(&mutex_);if(active_)clean_=false;active_=false;quit_=true;
        pthread_cond_broadcast(&released_);pthread_mutex_unlock(&mutex_);
    }
    bool resume_owned() {
        pthread_mutex_lock(&mutex_);
        bool ok=!quit_&&!stopping&&!active_&&clean_;
        if(ok){paused_=false;focused_=false;str_suspended_=false;str_focus_lost_=false;str_reacquire_focus_.store(false);str_boot_resume_.store(false);head_=0;count_=0;reset_press_paths();}
        pthread_mutex_unlock(&mutex_);return ok;
    }
    void set_apm_status_client(void* client,NotifyStatusFn fn) {
        pthread_mutex_lock(&mutex_);apm_client_=client;notify_status_=fn;pthread_mutex_unlock(&mutex_);
    }
    bool take_str_reacquire_focus() { return str_reacquire_focus_.exchange(false); }
    bool take_str_redraw() { return str_redraw_.exchange(false); }
    bool take_str_boot_resume() { return str_boot_resume_.exchange(false); }
    bool alive() { pthread_mutex_lock(&mutex_);bool ok=!quit_&&!stopping;pthread_mutex_unlock(&mutex_);return ok; }
    int stop_graphics(bool terminal=false) {
        pthread_mutex_lock(&mutex_);paused_=true;if(terminal)quit_=true;focused_=false;count_=0;hotkey_count_=0;
        if(active_&&pthread_equal(renderer_,pthread_self())){pthread_mutex_unlock(&mutex_);return -1;}
        timespec until={};int error=clock_gettime(CLOCK_MONOTONIC,&until);until.tv_sec+=3;
        while(active_&&!error)error=pthread_cond_timedwait(&released_,&mutex_,&until);
        bool ok=!active_&&clean_&&!error;
        pthread_mutex_unlock(&mutex_);return ok?0:-1;
    }
    int next(enum launcher_key* key,int* down) {
        pthread_mutex_lock(&mutex_);
        if(!count_){pthread_mutex_unlock(&mutex_);return 0;}
        *key=queue_[head_].key;*down=queue_[head_].down;head_=(head_+1)%64;--count_;
        pthread_mutex_unlock(&mutex_);return 1;
    }
    int next_hotkey(int* symbol) {
        pthread_mutex_lock(&mutex_);
        if(!hotkey_count_){pthread_mutex_unlock(&mutex_);return 0;}
        *symbol=hotkeys_[hotkey_head_];hotkey_head_=(hotkey_head_+1)%16;--hotkey_count_;
        pthread_mutex_unlock(&mutex_);return 1;
    }
    void clear_hotkeys() {
        pthread_mutex_lock(&mutex_);
        for(auto& p:hotkey_paths_)p=HotkeyPath();
        hotkey_head_=0;hotkey_count_=0;
        pthread_mutex_unlock(&mutex_);
        cec_vol_delta_.store(0);
    }
    int take_cec_vol_delta() { return cec_vol_delta_.exchange(0); }
    bool peek_airplay(std::string& from,std::string& sid,uint64_t& at) {
        pthread_mutex_lock(&mutex_);
        const bool ok=airplay_pending_;
        if(ok){from=airplay_from_;sid=airplay_sessionid_;at=airplay_at_;}
        pthread_mutex_unlock(&mutex_);
        return ok;
    }
    bool take_airplay(std::string& from,std::string& sid) {
        pthread_mutex_lock(&mutex_);
        const bool ok=airplay_pending_;
        if(ok){from=airplay_from_;sid=airplay_sessionid_;airplay_pending_=false;}
        pthread_mutex_unlock(&mutex_);
        return ok;
    }
    void clear_airplay() {
        pthread_mutex_lock(&mutex_);
        airplay_pending_=false;airplay_from_.clear();airplay_sessionid_.clear();airplay_at_=0;
        pthread_mutex_unlock(&mutex_);
    }
    int onRunning(std::string a,std::string b) override { capture_route("running",a,b);report("running-notification");return alive()?0:-1; }
    int onGetFocus() override {
        pthread_mutex_lock(&mutex_);bool ok=!quit_&&!stopping;
        if(ok){focused_=true;str_suspended_=false;str_focus_lost_=false;}
        pthread_mutex_unlock(&mutex_);report("focus-gained");return ok?0:-1;
    }
    int onLostFocus() override {
        pthread_mutex_lock(&mutex_);
        const bool in_str=str_suspended_;
        if(in_str)str_focus_lost_=true;
        const bool ok=!quit_&&!stopping;
        pthread_mutex_unlock(&mutex_);
        if(in_str){report("str-focus-lost");return ok?0:-1;}
        report("focus-lost");return stop_graphics();
    }
    int onResourceReady() override { report("resources-ready");return alive()?0:-1; }
    int onReleaseResource() override { report("release-request");return stop_graphics(); }
    int onDestroy(std::string,std::string) override { report("destroy-cb");return stop_graphics(true); }
    int onDestroyEx(std::string,std::string) override { report("destroy-ex-cb");return stop_graphics(true); }
    int onSuspend(std::string,std::string) override {
        pthread_mutex_lock(&mutex_);const bool in_str=str_suspended_;const bool ok=!quit_&&!stopping;pthread_mutex_unlock(&mutex_);
        report(in_str?"str-suspend-cb":"suspend-cb");return in_str?(ok?0:-1):stop_graphics();
    }
    int onSuspendEx(std::string,std::string) override {
        pthread_mutex_lock(&mutex_);const bool in_str=str_suspended_;const bool ok=!quit_&&!stopping;pthread_mutex_unlock(&mutex_);
        report(in_str?"str-suspend-ex-cb":"suspend-ex-cb");return in_str?(ok?0:-1):stop_graphics();
    }
    int onResume(std::string a,std::string b) override { capture_route("resume",a,b);return alive()?0:-1; }
    int onResumeEx(std::string a,std::string b) override { capture_route("resume-ex",a,b);return alive()?0:-1; }
    int onSTRSuspending(std::string,APMSuspendReason_t reason) override {
        report_result("str-suspending",int(reason));
        if(int(reason)==kStrSuspendReason){pthread_mutex_lock(&mutex_);str_suspended_=true;pthread_mutex_unlock(&mutex_);}
        return alive()?0:-1;
    }
    int onSTRSuspend(std::string app_name,APMSuspendReason_t reason) override {
        report_result("str-suspend",int(reason));
        if(int(reason)==kStrSuspendReason){
            void* c=nullptr;NotifyStatusFn fn=nullptr;
            pthread_mutex_lock(&mutex_);str_suspended_=true;c=apm_client_;fn=notify_status_;pthread_mutex_unlock(&mutex_);
            // Stock hisenseUI keeps DirectFB open across STR and reports APP_STATUS_FINISH_SUSPEND (8).
            if(c&&fn)fn(c,app_name.empty()?getName():app_name,kAppStatusFinishSuspend);
        }
        return alive()?0:-1;
    }
    int finish_str_resume(APMResumeReason_t reason) {
        pthread_mutex_lock(&mutex_);
        const bool entered_resume=str_suspended_;
        const bool was_str=str_suspended_||int(reason)==kStrSuspendReason;
        if(was_str){
            str_suspended_=false;
            if(str_focus_lost_){str_focus_lost_=false;str_reacquire_focus_.store(true);}
        }
        const bool ok=!quit_&&!stopping;
        pthread_mutex_unlock(&mutex_);
        if(was_str)str_redraw_.store(true);
        if(entered_resume)str_boot_resume_.store(true);
        return ok?0:-1;
    }
    int onSTRResume(std::string,APMResumeReason_t reason) override {
        report_result("str-resume",int(reason));
        return finish_str_resume(reason);
    }
    int onSTRResuming(std::string,APMResumeReason_t reason) override {
        // Short standby (AppCurator IdleState -> WorkingState) sends onSTRSuspending -> onSTRResuming without onSTRResume.
        report_result("str-resuming",int(reason));
        return finish_str_resume(reason);
    }
    int onUIAppStatusNotify(std::string a,std::string b) override { capture_route("status",a,b);report("status-notification");return 0; }
    int notifyAppEventMessage(std::string a,std::string event,std::string c) override {
        // Keyboard requests can carry field contents, including passwords.
        // Keep them out of the opaque APM route channel even during diagnostics.
        if(c.find("vidaaInputMethod")!=std::string::npos){
            report("browser-ime-request");
#ifdef ALVIDAA_NATIVE_UI
            std::lock_guard<std::mutex> lock(ime_mutex);
            if(ime_generation && a.size()<=55 && c.size()<=16384 && c.find("setAssword")==std::string::npos){
                ime_sender=a;
                ime_message=c;
            }
#endif
            return 0;
        }
        capture_route("event",a,event,c);
        if(!navigation_only&&a=="apm"&&c.find("\"type\":\"CECVolKey\"")!=std::string::npos){
            if(c.find("\"VOL_UP\"")!=std::string::npos)cec_vol_delta_.store(1);
            else if(c.find("\"VOL_DOWN\"")!=std::string::npos)cec_vol_delta_.store(-1);
            else if(c.find("\"MUTE\"")!=std::string::npos)cec_vol_delta_.store(2);
        }
        std::string ap_from,ap_sid;
        if(!navigation_only&&parse_airplay_event(a,c,ap_from,ap_sid)){
            pthread_mutex_lock(&mutex_);
            airplay_pending_=true;airplay_from_=ap_from;airplay_sessionid_=ap_sid;airplay_at_=now_ms();
            pthread_mutex_unlock(&mutex_);
            report("airplay-event-latched");
        }
        report(event=="register_ok"?"registration-notification":"app-notification");return 0;
    }
    int onGetAppStatus(std::string,std::string,std::string) override { return -1; }
    int notifyClientSuspend(std::string) override {
        pthread_mutex_lock(&mutex_);const bool in_str=str_suspended_;const bool ok=!quit_&&!stopping;pthread_mutex_unlock(&mutex_);
        report(in_str?"str-client-suspend":"client-suspend");return in_str?(ok?0:-1):stop_graphics();
    }
    int notifyClientReady(std::string) override { return alive()?0:-1; }
    bool enqueue_hotkey(const DFBInputEvent* event,KeyPath path) {
        if(navigation_only||!event||source_home_armed.load())return false;
        if(event->type!=DIET_KEYPRESS&&event->type!=DIET_KEYRELEASE)return false;
        const auto hk=native_hotkeys::lookup(event->key_symbol);
        if(hk.kind==native_hotkeys::Kind::None)return false;
        const bool down=event->type==DIET_KEYPRESS;
        const bool repeat_flag=down&&(event->flags&native_hotkeys::kRepeatFlag)!=0;
        pthread_mutex_lock(&mutex_);
        bool accepted=active_&&focused_&&!paused_&&!quit_&&!stopping;
        bool same_path_repeat=false;
        bool duplicate=accepted&&duplicate_hotkey_path(event->key_symbol,down,path,now_ms(),same_path_repeat);
        if(duplicate){pthread_mutex_unlock(&mutex_);report("duplicate-hotkey-path");return true;}
        if(!accepted){pthread_mutex_unlock(&mutex_);return false;}
        if(!down){pthread_mutex_unlock(&mutex_);return true;}
        if((repeat_flag||same_path_repeat)&&!native_hotkeys::repeats(hk.kind)){pthread_mutex_unlock(&mutex_);return true;}
        if(hotkey_count_<16){hotkeys_[(hotkey_head_+hotkey_count_)%16]=event->key_symbol;++hotkey_count_;}
        pthread_mutex_unlock(&mutex_);
        report("owned-hotkey");
        return true;
    }
    // Directional input stays on DirectFB; selection/back/hotkeys may arrive via APM.
    // Input is rejected unless this renderer is active.
    int onKeyEvent(DFBInputEvent* event) override {
        report("apm-key-observed");
        if(navigation_only||!event)return -1;
        if(app_hotkey_armed.load()&&event->key_symbol==DIKS_BACK){
            std::lock_guard<std::mutex> l(app_hotkey_mutex);
            if(app_hotkey_selection=="16")report("browser-back-observed");
        }
        capture_route("key",std::to_string(event->type),std::to_string(event->key_symbol),
                      std::to_string(event->key_code)+","+std::to_string(event->key_id)+","+std::to_string(event->flags));
#ifdef ALVIDAA_NATIVE_UI
        if(ime_overlay_key(event))return 0;
#endif
        if(share_key(event))return 0;
        if(source_overlay_key(event))return 0;
        if(app_overlay_key(event))return 0;
        if(native_hotkeys::lookup(event->key_symbol).kind!=native_hotkeys::Kind::None)
            return enqueue_hotkey(event,KeyPath::Apm)?0:-1;
        // Qualified P1015 Enter callback: code 28, KEYCODE valid, symbol zero.
        // Normalize only this observed raw key; never modify the shared event.
        if(event->key_symbol==0&&(event->flags&DIEF_KEYCODE)&&event->key_code==28){
            DFBInputEvent normalized=*event;normalized.key_symbol=DIKS_ENTER;
            return input(&normalized,KeyPath::Apm)?0:-1;
        }
        // Use standard DirectFB digit symbols; do not guess vendor scancodes.
#ifdef ALVIDAA_NATIVE_UI
        if(event->key_symbol>='0'&&event->key_symbol<='9')return input(event,KeyPath::Apm)?0:-1;
#endif
        // Directional input remains on the qualified DirectFB path.
        switch(event->key_symbol){
        case DIKS_ENTER:case DIKS_OK:case DIKS_SELECT:
        case DIKS_BACK:case DIKS_HOME:case DIKS_EXIT:case DIKS_ESCAPE:
            return input(event,KeyPath::Apm)?0:-1;
        case DIKS_CURSOR_UP:case DIKS_CURSOR_DOWN:case DIKS_CURSOR_LEFT:case DIKS_CURSOR_RIGHT:
            // MTK9655 (rtype-cpu): arrows never arrive as DirectFB window events.
            return apm_arrow_keys&&input(event,KeyPath::Apm)?0:-1;
        default:return -1;
        }
    }
    int input(DFBInputEvent* event,KeyPath path=KeyPath::DirectFB) {
        if(navigation_only||!event||(event->type!=DIET_KEYPRESS&&event->type!=DIET_KEYRELEASE))return 0;
        if(share_key(event))return 1;
        if(native_hotkeys::lookup(event->key_symbol).kind!=native_hotkeys::Kind::None)
            return enqueue_hotkey(event,path)?1:0;
        enum launcher_key key;
        switch(event->key_symbol) {
        case DIKS_CURSOR_UP:key=LAUNCH_UP;break;
        case DIKS_CURSOR_DOWN:key=LAUNCH_DOWN;break;
        case DIKS_CURSOR_LEFT:key=LAUNCH_LEFT;break;
        case DIKS_CURSOR_RIGHT:key=LAUNCH_RIGHT;break;
        case DIKS_ENTER:case DIKS_OK:case DIKS_SELECT:key=LAUNCH_SELECT;break;
        case DIKS_HOME:
#ifdef ALVIDAA_FMTV
            key=LAUNCH_HOME;
#else
            key=LAUNCH_BACK;
#endif
            break;
        case DIKS_BACK:case DIKS_EXIT:case DIKS_ESCAPE:key=LAUNCH_BACK;break;
        default:
#ifdef ALVIDAA_NATIVE_UI
            if(event->key_symbol>='0'&&event->key_symbol<='9')key=static_cast<enum launcher_key>(LAUNCH_DIGIT0+event->key_symbol-'0');
            else return 0;
#else
            return 0;
#endif
        }
        pthread_mutex_lock(&mutex_);
        bool accepted=active_&&focused_&&!paused_&&!quit_&&!stopping;
        bool duplicate=accepted&&duplicate_press(key,event->type==DIET_KEYPRESS,path,now_ms());
        if(duplicate){pthread_mutex_unlock(&mutex_);report("duplicate-key-path");return 1;}
        if(accepted&&count_==64){quit_=true;accepted=false;}
        if(accepted){queue_[(head_+count_)%64]={key,event->type==DIET_KEYPRESS};++count_;}
        pthread_mutex_unlock(&mutex_);
        if(accepted)report("owned-key");
        return accepted?1:0;
    }
};

static bool parse_native_return_status(const std::string& route,const std::string& status,std::string& notice) {
    notice.clear();
    if(status.empty()||status=="ok")return true;
    const std::string app_id=route.compare(0,7,"native_")==0?route.substr(7):route;
    auto parse_u=[](const std::string& s,unsigned lo,unsigned hi,unsigned& out)->bool{
        if(s.empty()||s.size()>4)return false;
        unsigned v=0;
        for(char c:s){if(c<'0'||c>'9')return false;v=v*10+unsigned(c-'0');}
        if(v<lo||v>hi)return false;
        out=v;
        return true;
    };
    if(status=="spawn-failed"){
        notice="Failed to start "+app_id+" (see app-"+app_id+".log)";
        return true;
    }
    if(status.compare(0,13,"spawn-failed:")==0){
        unsigned err=0;
        if(!parse_u(status.substr(13),1,999,err))return false;
        const char* es=std::strerror(int(err));
        notice="Failed to start "+app_id+" ("+(es&&*es?std::string(es):"errno "+std::to_string(err))+")";
        return true;
    }
    if(status.compare(0,5,"exit:")==0){
        unsigned code=0;
        if(!parse_u(status.substr(5),1,255,code))return false;
        notice=app_id+" exited with code "+std::to_string(code)+" (see app-"+app_id+".log)";
        return true;
    }
    if(status.compare(0,7,"signal:")==0){
        unsigned sig=0;
        if(!parse_u(status.substr(7),1,64,sig))return false;
        notice=app_id+" crashed (signal "+std::to_string(sig)+" - see app-"+app_id+".log)";
        return true;
    }
    return false;
}

static bool __attribute__((unused)) is_valid_launcher_swap_id(const char* id) {
    if(!id||!*id)return false;
    const size_t len=strnlen(id,49);
    if(len==0||len>48)return false;
    if(strcmp(id,"default")==0)return true;
    if(strcmp(id,"builtin")==0)return false;
    if(!((id[0]>='a'&&id[0]<='z')||(id[0]>='0'&&id[0]<='9')))return false;
    for(size_t i=1;i<len;++i){
        char c=id[i];
        bool ok=(c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='_'||c=='-';
        if(!ok)return false;
    }
    return true;
}

static std::string __attribute__((unused)) normalize_tvd_setting_key(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for(size_t i=0;i<raw.size();++i){
        char c=raw[i];
        if(c>='A'&&c<='Z')out.push_back(char(c+32));
        else if(c=='-'||c==' ')out.push_back('_');
        else out.push_back(c);
    }
    return out;
}

#ifndef ALVIDAA_REPLACEMENT_TEST
#include "native_model_service.hpp"
#ifdef ALVIDAA_NATIVE_UI
#include "native_settings_rpc.hpp"
#include "native_settings_adapter.hpp"
#include "native_source_rpc.hpp"
#include "native_source_signal.hpp"
#include "native_source_supervisor.hpp"
#endif
#include <memory>
static NativeModelService* model_service;
// Hold the publication lock through each read. Retiring the pointer therefore
// drains readers before model destruction, not merely before their next load.
static std::mutex callback_model_mutex;
static NativeModelService* callback_model_service=nullptr;
static void publish_callback_model(NativeModelService* service) {
    std::lock_guard<std::mutex> lock(callback_model_mutex);
    callback_model_service=service;
}
static std::string profile_callback_identity() {
    std::lock_guard<std::mutex> lock(callback_model_mutex);
    return callback_model_service?callback_model_service->callback_identity():std::string();
}
static_assert(sizeof(void*)==4&&sizeof(std::string)==24,"ARM C++11 ABI required");
static_assert(sizeof(boost::shared_ptr<AppInterface>)==8,"Native Boost handle width changed");
// The finite app trial (historically the Plex trial): navigate to trial_app's
// tile, launch, exit and verify the generation-2 redraw. "42" is Plex.
static bool plex_trial=false;
static std::string trial_app="42";
// The journey's current step: its expected launcher generation and the one
// app ID or input name that step may select (the journey's launch restriction).
struct JourneyState {
    unsigned step=0,generation=0;std::string target;
    bool failed=false,finish_requested=false,finish_delivered=false;uint64_t started=0;
};
static JourneyState journey_state;
static TrialApplication* application;
static NativeSession* session;
static launcher_model persistent_model={};
#ifdef ALVIDAA_FMTV
static bool fmtv_enabled;
static fmtv_present* fmtv_ui;
static NativeUiGate ui_gate;
static uint64_t ui_frame_sequence;
#ifdef ALVIDAA_NATIVE_UI
static alvidaa_ui* native_ui;
static bool plex_return_frame=false,plex_finish_requested=false,plex_finish_delivered=false;
static uint64_t native_gesture,native_speech_due;
static std::string native_speech;
static int native_current_key=-1;
using SettingsAdapter=native_settings::NativeSettingsAdapter<NativeSettingsRpc>;
static SettingsAdapter* native_settings_adapter;
// One borrowed source transport for the process lifetime (never recreated).
using SourceSupervisor=native_source::Supervisor<NativeSession>;
static native_source::Rpc* source_rpc;
static SourceSupervisor* source_supervisor;
static uint64_t native_settings_epoch=1;
static bool native_settings_owned=false;
static unsigned native_settings_session=0;
// Ordinary refresh callers may ignore the result; release callers must not.
// False acknowledges neither quiescence nor cleanup of an admitted mutation.
static bool native_settings_ownership(bool force_loss=false) {
    const bool owned=!force_loss&&session&&session->state()==NativeSession::Drawing&&application->focused()&&!application->cancelled();
    const unsigned generation=session?session->generation():0;
    if(owned!=native_settings_owned||generation!=native_settings_session){++native_settings_epoch;native_settings_owned=owned;native_settings_session=generation;}
    return !native_settings_adapter||native_settings_adapter->ownership(owned,native_settings_epoch);
}
static bool settings_trial_gesture=false;
static bool native_hotkey_volume=false;
static bool native_settings_physical(void*,native_settings::Contract id) {
    const auto* descriptor=native_settings::descriptor(id);
    if(!descriptor)return false;
    const bool isScalar=descriptor->legacy>=0||native_settings::pictureSoundScalar(id)||native_settings::systemCecAccessibilityScalar(id);
    const bool isWorkflow=native_settings::inputLockContract(id)||native_settings::inputRenameContract(id)||
        native_settings::channelEditContract(id)||native_settings::networkWorkflowContract(id)||
        native_settings::bluetoothWorkflowContract(id)||native_settings::resetWorkflowContract(id)||
        native_settings::tuningWorkflowContract(id);
    if(!isScalar&&!isWorkflow)return false;
    native_settings_ownership();
    // The trial's single step is a supervised test input, not physical remote evidence.
    if(settings_trial)return settings_trial_gesture&&native_settings_owned&&id==native_settings::Contract::Volume;
    if(navigation_only||plex_trial)return false;
    if(native_hotkey_volume&&(id==native_settings::Contract::Volume||id==native_settings::Contract::Mute))
        return native_settings_owned;
    if(isWorkflow)return native_settings_owned&&native_current_key==LAUNCH_SELECT;
    // Select confirms a reviewed value. Left/Right is the stock-style immediate
    // step, reachable only from an admitted scalar/choice row (Controller::step).
    return native_settings_owned&&(native_current_key==LAUNCH_SELECT||native_current_key==LAUNCH_LEFT||native_current_key==LAUNCH_RIGHT);
}
static int native_prepare_release(void*,int forced) {
    forced=forced||!application->focused()||application->cancelled();
    const bool quiescent=native_settings_ownership(forced!=0);
    const bool settled=alvidaa_ui_suspend(native_ui)!=0;
    if(forced||!application->focused()||application->cancelled()){report("settings-forced-ownership-loss");return -1;}
    return settled&&quiescent?1:0;
}
struct NativeSettingCache {uint64_t at=0;int value=0,minimum=0,maximum=0;bool available=false;};
static NativeSettingCache native_setting_cache[native_settings::count];
static int native_read_setting(void*,unsigned id,int* value,int* minimum,int* maximum) {
    if(id>=native_settings::count||!model_service||!session||session->state()!=NativeSession::Drawing||!application->focused()||application->cancelled())return 0;
    NativeSettingCache& c=native_setting_cache[id];uint64_t now=now_ms();
    if(!c.at||now-c.at>=500){alarm(5);c.available=model_service->setting(id,c.value,c.minimum,c.maximum);alarm(0);c.at=now;}
    if(!c.available)return 0;
    *value=c.value;*minimum=c.minimum;*maximum=c.maximum;return 1;
}
static void native_announce(void*,const char* text) {
    if(navigation_only||plex_trial)return;
    if(!text||strnlen(text,513)>512)return;
    native_speech=text;native_speech_due=now_ms()+200;
}
// Input tile selection (Action::Input, kind 1). Same physical-gesture, owned
// Drawing, settings-quiescence, UI suspension and ui_gate barriers as apps; the
// supervisor then performs fresh consent/parental/hotel/input-lock admission
// before any graphics release. A refusal leaves the launcher drawing.
// Bound a shared-gate source call with the deadline handler, preserving any
// startup/focus deadline already armed by the caller.
struct SourceDeadline {
    unsigned previous;
    SourceDeadline():previous(alarm(5)){}
    ~SourceDeadline(){alarm(previous);}
};
// The launcher stays in Drawing for Screen Sharing: it keeps graphics and hides
// its window once the phone's video plays, as a live input does.
struct ShareView {
    bool active=false,hidden=false,played=false,changed=false;
    std::string input;
    uint64_t next_poll=0,started=0,idle_since=0,stopped=0;
};
static ShareView share_view;
constexpr uint64_t kShareWaitMs=120000,kShareLostMs=5000,kShareSettleMs=3000,kShareStartMs=10000;
static bool native_share_start(bool owned) {
    if(!owned||!native_gesture||!model_service||share_view.active)return false;
    ShareView next;bool ok;
    {SourceDeadline bound;ok=model_service->share_start(next.input);}
    if(dprintf(3,"{\"stage\":\"share-start\",\"accepted\":%s}\n",ok?"true":"false")<0)stopping=1;
    if(!ok)return false;
    next.active=true;next.started=now_ms();share_view=next;
    share_stop_requested=false;share_armed=true;
    alvidaa_ui_notify(native_ui,"Ready to cast. Choose this TV on your phone. Back cancels.");
    return true;
}
static bool native_source_select(const char* id,bool owned) {
    if(!source_supervisor||!native_gesture||strnlen(id,33)>32)return false;
    const std::string selection=native_source::route(id);
    if(native_source::source_id(selection).empty())return false;
    if(!native_settings_ownership()||!alvidaa_ui_suspend(native_ui))return false;
    if(!ui_gate.select(session->generation(),native_gesture,now_ms(),owned)){alvidaa_ui_resume(native_ui);return false;}
    bool selected;{SourceDeadline bound;selected=source_supervisor->select(selection);}
    if(dprintf(3,"{\"stage\":\"source-select\",\"generation\":%u,\"input\":\"%s\",\"admitted\":%s}\n",session->generation(),id,selected?"true":"false")<0)stopping=1;
    if(!selected)alvidaa_ui_resume(native_ui);
    return selected;
}
// Temporary stock TV Settings escape hatch (Action::Settings, kind 2). Same
// physical-gesture, owned Drawing, settings-quiescence, UI suspension and
// ui_gate barriers as apps/sources; emits a bounded request on FD 3 and stops
// the UI cleanly so the root supervisor restores stock hisenseUI until return.
static bool stock_browser_handoff_enabled=false;
static bool native_stock_settings_handoff(bool owned,bool browser=false) {
    if(!native_gesture||!owned)return false;
    if(!native_settings_ownership()||!alvidaa_ui_suspend(native_ui))return false;
    if(!ui_gate.select(session->generation(),native_gesture,now_ms(),owned)){alvidaa_ui_resume(native_ui);return false;}
    if(dprintf(3,"{\"stage\":\"%s\",\"generation\":%u}\n",browser?"stock-browser-request":"stock-settings-request",session->generation())<0){stopping=1;return false;}
    stopping=1;
    return true;
}
static bool native_launcher_swap_handoff(const char* id,bool owned) {
    if(plex_trial||journey_trial||navigation_only||!native_gesture||!owned||!is_valid_launcher_swap_id(id))return false;
    if(!native_settings_ownership()||!alvidaa_ui_suspend(native_ui))return false;
    if(!ui_gate.select(session->generation(),native_gesture,now_ms(),owned)){alvidaa_ui_resume(native_ui);return false;}
    if(dprintf(3,"{\"stage\":\"launcher-swap-request\",\"generation\":%u,\"id\":\"%s\"}\n",session->generation(),id)<0){stopping=1;return false;}
    stopping=1;
    return true;
}
static int native_action(void*,int kind,const char* id,int physical) {
    if(navigation_only)return 0;
    if(plex_trial&&(kind!=0||!id||trial_app!=id||!native_gesture||session->generation()!=1))return 0;
    // The journey admits only its current step's target at that step's generation.
    if(journey_trial&&(kind>1||!id||journey_state.target!=id||!native_gesture||session->generation()!=journey_state.generation))return 0;
    bool owned=native_ui&&session&&session->state()==NativeSession::Drawing&&application->focused()&&!application->cancelled();
    if(!owned||!id)return 0;
    const bool boot_app=!physical&&kind==0&&!plex_trial&&!journey_trial&&!settings_trial&&!source_trial;
    if(!physical&&!boot_app)return 0;
    if(share_view.active)return 0;
    if(kind==1&&!strcmp(id,native_browser::screen_share_id()))return native_share_start(owned)?1:0;
    if(kind==1)return native_source_select(id,owned)?1:0;
    if(kind==2&&strcmp(id,"stock-settings")==0)return native_stock_settings_handoff(owned)?1:0;
    if(kind==7)return native_launcher_swap_handoff(id,owned)?1:0;
    if(kind==5){
        if(plex_trial||journey_trial||!native_gesture||!is_native_app_route(id))return 0;
        const std::string app_id=std::string(id).substr(7);
        if(dprintf(3,"{\"stage\":\"native-app-remove\",\"id\":\"%s\"}\n",app_id.c_str())<0){stopping=1;return 0;}
        return 1;
    }
    if(kind==6){
        if(plex_trial||journey_trial||!native_gesture||!is_native_app_route(id))return 0;
        const std::string app_id=std::string(id).substr(7);
        if(dprintf(3,"{\"stage\":\"native-app-log\",\"id\":\"%s\"}\n",app_id.c_str())<0){stopping=1;return 0;}
        return 1;
    }
    // Scalar writes must use the qualified settings adapter, never send-status-only legacy calls.
    if(kind!=0||(!native_gesture&&!boot_app)||strnlen(id,81)>80)return 0;
    if(stock_browser_handoff_enabled&&!boot_app&&!plex_trial&&!journey_trial&&!strcmp(id,"16"))
        return native_stock_settings_handoff(owned,true)?1:0;
    const bool native_app=is_native_app_route(id);
    const std::string route=native_app?std::string(id):(model_service?model_service->ui_route(id):(strcmp(id,"42")==0?"42":""));
    if(route.empty()||(plex_trial&&route!=trial_app)||(journey_trial&&route!=journey_state.target))return 0;
    if(!native_settings_ownership()||!alvidaa_ui_suspend(native_ui))return 0;
    const uint64_t selection=boot_app?ui_gate.authorize_boot_app(session->generation(),now_ms(),owned):native_gesture;
    if(!ui_gate.select(session->generation(),selection,now_ms(),owned)){alvidaa_ui_resume(native_ui);return 0;}
    if(boot_app)report("default-boot-app");
    if(native_app){
        session->select(route,now_ms());
    }else if(model_service&&(plex_trial||route!="42"||!model_service->callback_identity().empty())){
        if(!model_service->select_owned(*session,route,session->generation(),selection,owned,now_ms())){alvidaa_ui_resume(native_ui);return 0;}
    }else session->select("42",now_ms());
    return 1;
}
#endif
#ifdef ALVIDAA_NATIVE_UI
// One supervised volume step through the same Controller/adapter path as the
// remote's Left/Right on the Volume row. Parameters arrive only on the private
// service FD; -1 means absent. No app, source, PIN or workflow action exists here.
struct SettingsTrialState {bool requested=false,done=false;int expect=-1,target=-1,before=0,after=0;unsigned stage=0;uint64_t started=0,at=0;};
static SettingsTrialState settings_trial_state;
static void settings_trial_fail(const char* reason) {
    settings_trial_state.done=true;settings_trial_state.stage=0;
    if(dprintf(3,"{\"stage\":\"settings-trial-failed\",\"name\":\"volume\",\"reason\":\"%s\"}\n",reason)<0)stopping=1;
}
static const char* settings_result_name(int result) {
    static const char* names[]={"pending","succeeded","rejected","failed","cancelled"};
    return result>=0&&result<5?names[result]:"invalid";
}
static void settings_trial_tick() {
    SettingsTrialState& t=settings_trial_state;
    if(!settings_trial||!t.requested||t.done||stopping)return;
    const uint64_t now=now_ms();
    if(!native_ui||!native_settings_adapter||!session||session->state()!=NativeSession::Drawing||session->generation()!=1||
       !application->focused()||application->cancelled()){settings_trial_fail("owner-lost");return;}
    if(now-t.started>=30000){settings_trial_fail("timeout");return;}
    int value=0,minimum=0,maximum=0,qualified=0;
    const native_settings::Control& contract=native_settings::controls[0];
    if(t.stage==1){
        if(!alvidaa_ui_settings_trial_read(native_ui,&value,&minimum,&maximum,&qualified)){if(now-t.at>=5000)settings_trial_fail("read-unavailable");return;}
        t.before=value;
        if(dprintf(3,"{\"stage\":\"settings-trial-read\",\"name\":\"volume\",\"value\":%d,\"minimum\":%d,\"maximum\":%d}\n",value,minimum,maximum)<0){stopping=1;return;}
        if(t.expect>=0&&value!=t.expect){settings_trial_fail("expect-mismatch");return;}
        const int top=maximum<contract.maximum?maximum:contract.maximum;
        const int target=t.target>=0?t.target:(value>=top?value-1:value+1);
        if((target-value!=1&&value-target!=1)||target<minimum||target>maximum||target<contract.minimum||target>contract.maximum){settings_trial_fail("target-refused");return;}
        if(!qualified){settings_trial_fail("not-qualified");return;}
        t.after=target;settings_trial_gesture=true;
        const bool submitted=alvidaa_ui_settings_trial_step(native_ui,value,target)!=0;
        settings_trial_gesture=false;
        if(!submitted){settings_trial_fail("step-refused");return;}
        t.stage=2;t.at=now;return;
    }
    if(t.stage==2){
        int result=0,status=0;
        if(!alvidaa_ui_settings_trial_result(native_ui,&result,&status)){if(now-t.at>=10000)settings_trial_fail("completion-timeout");return;}
        if(dprintf(3,"{\"stage\":\"settings-trial-set\",\"name\":\"volume\",\"requested\":%d,\"status\":%d,\"result\":\"%s\"}\n",t.after,status,settings_result_name(result))<0){stopping=1;return;}
        if(result!=int(native_settings::Result::Succeeded)||status!=0){settings_trial_fail("set-failed");return;}
        t.stage=3;t.at=now;return;
    }
    if(t.stage==3){
        // The adapter caches its verified readback for 1 s; this waits for a
        // later, independent getter refresh before reporting the readback.
        if(now-t.at<1200)return;
        if(!alvidaa_ui_settings_trial_read(native_ui,&value,&minimum,&maximum,&qualified)){if(now-t.at>=6200)settings_trial_fail("readback-unavailable");return;}
        if(dprintf(3,"{\"stage\":\"settings-trial-readback\",\"name\":\"volume\",\"value\":%d}\n",value)<0){stopping=1;return;}
        if(value!=t.after){settings_trial_fail("readback-mismatch");return;}
        t.done=true;t.stage=0;
        if(dprintf(3,"{\"stage\":\"settings-trial-completed\",\"name\":\"volume\",\"before\":%d,\"after\":%d}\n",t.before,t.after)<0)stopping=1;
    }
}
#endif
#ifdef ALVIDAA_NATIVE_UI
static std::string source_json(const std::string& value) {
    const char digits[]="0123456789abcdef";std::string out="\"";
    for(unsigned char c:value.substr(0,128)){
        if(c=='"'||c=='\\'){out+='\\';out+=char(c);}
        else if(c<32||c>126){out+="\\u00";out+=digits[c>>4];out+=digits[c&15];}
        else out+=char(c);
    }
    return out+'"';
}
// The production Home route and the trial's labelled injected equivalent both
// end here: no source release call exists, the launcher returns via the shared
// session at the next generation and regains focus in the main loop.
static bool source_home(const char* evidence) {
    if(!source_supervisor)return false;
    const unsigned generation=session?session->generation():0;
    const bool returned=source_supervisor->home();
    if(returned)source_home_armed=false;
    if(dprintf(3,"{\"stage\":\"source-home\",\"generation\":%u,\"evidence\":\"%s\",\"returned\":%s}\n",generation,evidence,returned?"true":"false")<0)stopping=1;
    return returned;
}
// Owner thread, every wait_ms: drain this transport's private queue (never the
// Plex observer queue), advance activation polling and arm/consume Home.
static void source_tick() {
    if(!source_supervisor||!source_rpc||!session)return;
    std::deque<native_source::Rpc::Event> events;
    bool drained;{SourceDeadline bound;drained=source_rpc->drain(events);}
    if(!drained)source_supervisor->invalidated();
    for(const auto& event:events){
        const bool ours=event.request&&event.request==source_supervisor->model().submission().request;
        if(event.kind==native_source::Rpc::Event::Error&&ours)source_supervisor->action_error(event.request);
        if(event.kind==native_source::Rpc::Event::State&&event.key=="kilby.sl2.str.source.input.current"){
            if(dprintf(3,"{\"stage\":\"source-model-event\",\"key\":\"input.current\",\"revision\":%llu,\"value\":%s}\n",(unsigned long long)event.revision,source_json(event.value).c_str())<0)stopping=1;
        }else if(event.kind!=native_source::Rpc::Event::State&&ours){
            if(dprintf(3,"{\"stage\":\"source-model-event\",\"kind\":\"%s\",\"request\":%u,\"code\":%d,\"arguments\":%u}\n",event.kind==native_source::Rpc::Event::Error?"error":"result",event.request,event.code,unsigned(event.arguments.size()))<0)stopping=1;
        }
    }
    {SourceDeadline bound;source_supervisor->tick();}
    const bool shown=source_supervisor->active()&&session->state()==NativeSession::Native&&source_supervisor->model().activated();
    source_home_armed=shown;
    if(!shown){source_home_held=false;source_wake_symbol=0;}
    if(source_home_requested.exchange(false)&&shown&&!source_trial&&!journey_trial){
        const bool from_hotkey=source_pending_hotkey.load()!=0;
        if(source_home(from_hotkey?"physical-hotkey":"physical-home"))application->clear_hotkeys();
        else source_pending_hotkey=0;
    }
}
// Bounded supervised source round trip after the first frame:
// initial read -> Dock tile activation (injected Select gesture) -> submitted ->
// current source equals target -> 5 s hold under the transparent source OSD -> injected
// Home through source_home -> redraw at generation 2 -> completed -> local
// finish key closes the window for the ordinary release/unregister exit.
struct SourceTrialState {
    bool requested=false,done=false,completed=false,finish_requested=false,finish_delivered=false;
    // Launcher generation at the request; the return redraws at generation+1.
    unsigned stage=0,frames=0,generation=1;std::string requested_input,input;
    uint64_t hold_ms=5000; // The journey holds each input for 3 s.
    uint64_t started=0,at=0;
};
static SourceTrialState source_trial_state;
static void journey_fail(const char* reason);
static void source_trial_fail(const char* reason) {
    SourceTrialState& t=source_trial_state;
    t.done=true;t.stage=0;
    if(dprintf(3,"{\"stage\":\"source-trial-failed\",\"input\":%s,\"reason\":\"%s\"}\n",source_json(t.input).c_str(),reason)<0)stopping=1;
    if(journey_trial){journey_fail(reason);return;}
    if(session)session->fail("source-trial-failed"); // Ends the process; the controller restores stock.
}
static void source_trial_tick() {
    SourceTrialState& t=source_trial_state;
    if((!source_trial&&!journey_trial)||!t.requested||t.done||stopping||!session)return;
    const uint64_t now=now_ms();
    if(now-t.started>=60000){source_trial_fail("timeout");return;}
    if(session->terminal()){source_trial_fail("session-blocked");return;}
    if(t.stage==1){
        if(!source_supervisor||!source_rpc||session->state()!=NativeSession::Drawing||session->generation()!=t.generation||
           !application->focused()||application->cancelled()){source_trial_fail("owner-lost");return;}
        native_source::Snapshot s;
        bool read;{SourceDeadline bound;read=source_rpc->read(1,now,s);}
        if(!read){if(now-t.at>=5000)source_trial_fail("read-unavailable");return;}
        std::string list="[";bool found=false;
        for(size_t i=0;i+3<s.inputs.size();i+=4){
            if(i)list+=',';
            list+=source_json(s.inputs[i]);
            if(t.requested_input.empty()?s.inputs[i]==s.input&&s.inputs[i]!="TV":s.inputs[i]==t.requested_input)found=true;
        }
        list+=']';
        if(dprintf(3,"{\"stage\":\"source-trial-initial\",\"current\":%s,\"inputs\":%s}\n",source_json(s.input).c_str(),list.c_str())<0){stopping=1;return;}
        t.input=t.requested_input.empty()?s.input:t.requested_input;
        if(!found||native_source::source_id(native_source::route(t.input)).empty()){
            source_trial_fail(t.requested_input.empty()?"default-input-unavailable":"input-not-listed");return;
        }
        t.stage=2;t.at=now;return;
    }
    if(t.stage==2){
        if(session->state()!=NativeSession::Drawing||session->generation()!=t.generation||!application->focused()||application->cancelled()){source_trial_fail("owner-lost");return;}
        if(journey_trial)journey_state.target=t.input;
        // Supervised test input standing in for the remote's Select on the tile.
        native_gesture=ui_gate.observe(t.generation,LAUNCH_SELECT,1,now);
        const int activated=alvidaa_ui_source_trial(native_ui,t.input.c_str());
        native_gesture=0;ui_gate.invalidate();
        if(activated<0){if(now-t.at>=5000)source_trial_fail("tile-unavailable");return;}
        if(session->state()!=NativeSession::Releasing||session->selection()!=native_source::route(t.input)){source_trial_fail("selection-refused");return;}
        t.stage=3;t.at=now;return;
    }
    if(!source_supervisor){source_trial_fail("owner-lost");return;}
    const auto& model=source_supervisor->model();
    if(t.stage==3){
        if(model.submission().generation!=t.generation||!model.submit_result().attempted){
            if(now-t.at>=15000)source_trial_fail("submission-timeout");
            return;
        }
        const bool submitted=model.submit_result().status==native_source::SubmitResult::Submitted;
        if(dprintf(3,"{\"stage\":\"source-trial-submitted\",\"input\":%s,\"request\":%u,\"status\":\"%s\",\"timestamp\":%llu}\n",
                   source_json(t.input).c_str(),model.submission().request,submitted?"submitted":"uncertain",(unsigned long long)model.submission().timestamp)<0){stopping=1;return;}
        if(!submitted){source_trial_fail("submission-uncertain");return;}
        t.stage=4;t.at=now;return;
    }
    if(t.stage==4){
        if(session->state()!=NativeSession::Native||!model.activated())return; // Supervisor bounds this at 10 s.
        if(dprintf(3,"{\"stage\":\"source-trial-active\",\"input\":%s,\"current\":%s,\"ms\":%llu}\n",source_json(t.input).c_str(),
                   source_json(model.active_snapshot().input).c_str(),(unsigned long long)(now-t.at))<0){stopping=1;return;}
        t.stage=5;t.at=now;return;
    }
    if(t.stage==5){
        if(session->state()!=NativeSession::Native||!model.activated()){source_trial_fail("source-lost");return;}
        if(now-t.at<t.hold_ms)return; // Input video visible under our transparent frame.
        if(dprintf(3,"{\"stage\":\"source-trial-home\",\"generation\":%u,\"evidence\":\"injected-test-input\"}\n",t.generation)<0){stopping=1;return;}
        t.frames=application->frames.load();
        if(!source_home("injected-test-input")){source_trial_fail("home-refused");return;}
        t.stage=6;t.at=now;return;
    }
    if(t.stage==6){
        if(session->state()!=NativeSession::Drawing||session->generation()!=t.generation+1){source_trial_fail("return-lost");return;}
        if(application->frames.load()<=t.frames||!application->focused()||application->cancelled()){
            if(now-t.at>=15000)source_trial_fail("redraw-timeout");
            return;
        }
        std::string last,current;
        bool read;{SourceDeadline bound;read=model_service&&model_service->source_profile(last,current);}
        if(dprintf(3,"{\"stage\":\"source-trial-returned\",\"generation\":%u,\"current\":%s,\"currentRead\":%s,\"evidence\":\"injected-test-input\"}\n",
                   t.generation+1,source_json(current).c_str(),read?"true":"false")<0){stopping=1;return;}
        t.done=t.completed=true;t.stage=0;
        if(dprintf(3,"{\"stage\":\"source-trial-completed\",\"input\":%s}\n",source_json(t.input).c_str())<0){stopping=1;return;}
        if(journey_trial)return; // The journey harness sends the next step.
        t.finish_requested=true;
        report("source-trial-finish-request"); // Local test request, not a vendor key receipt.
    }
}
static bool source_trial_command(const std::string& line) {
    SourceTrialState& t=source_trial_state;
    if(!source_trial||t.requested||!native_ui||!source_supervisor||!session||session->state()!=NativeSession::Drawing||
       session->generation()!=1||!application->frames.load()||!application->focused()||application->cancelled())return false;
    std::istringstream in(line);std::string op,generation,input,extra;
    if(!(in>>op>>generation>>input)||(in>>extra)||op!="ui-source-trial"||generation!="1")return false;
    if(input!="-"&&native_source::source_id(native_source::route(input)).empty())return false;
    t.requested_input=input=="-"?std::string():input;
    t.requested=true;t.stage=1;t.started=t.at=now_ms();
    return true;
}
// Close only window.c's local model after completion; never dispatched to Shell/APM.
static int source_trial_finish_key(enum launcher_key* key,int* down) {
    SourceTrialState& t=source_trial_state;
    if(!source_trial||!t.finish_requested||t.finish_delivered)return 0;
    if(!session||session->state()!=NativeSession::Drawing||session->generation()!=2||
       !application->focused()||application->cancelled()){
        if(session)session->fail("source-trial-finish-owner-lost");
        return 0;
    }
    t.finish_delivered=true;*key=LAUNCH_HOME;*down=1;return 1;
}
// Journey trial: the harness sequences source steps (the source-trial stages at
// the current generation) and app steps (Apps tile activation; the broker owns
// the activation hold and the exit), then one local finish key, as the source
// trial does. Steps are 1..4 in order; each advances the launcher generation.
static constexpr uint64_t journey_bound_ms=170000;
static void journey_fail(const char* reason) {
    JourneyState& j=journey_state;
    if(j.failed)return;
    j.failed=true;
    if(dprintf(3,"{\"stage\":\"journey-failed\",\"step\":%u,\"reason\":\"%s\"}\n",j.step,reason)<0)stopping=1;
    if(session)session->fail("journey-failed"); // Ends the process; the controller restores stock.
}
static bool journey_owned(unsigned generation) {
    return native_ui&&source_supervisor&&session&&session->state()==NativeSession::Drawing&&session->generation()==generation&&
        application->frames.load()&&application->focused()&&!application->cancelled();
}
static void journey_tick() {
    JourneyState& j=journey_state;
    if(!journey_trial||!j.started||j.failed||j.finish_delivered||stopping)return;
    if(now_ms()-j.started>=journey_bound_ms)journey_fail("timeout");
}
// Names the refusal before the caller fails the session with invalid-ui-command.
static bool journey_refused(const char* reason) {
    if(dprintf(3,"{\"stage\":\"journey-command-refused\",\"step\":%u,\"reason\":\"%s\"}\n",journey_state.step,reason)<0)stopping=1;
    return false;
}
static bool journey_command(const std::string& line) {
    JourneyState& j=journey_state;SourceTrialState& t=source_trial_state;
    if(!journey_trial)return journey_refused("not-journey");
    if(j.failed)return journey_refused("journey-failed");
    if(j.finish_requested)return journey_refused("finish-already-requested");
    if(t.requested&&!t.done)return journey_refused("source-step-running");
    std::istringstream in(line);std::string op,generation,step,target,extra;
    if(!session)return journey_refused("no-session");
    if(!(in>>op>>generation))return journey_refused("malformed");
    if(generation!=std::to_string(session->generation()))return journey_refused("generation-mismatch");
    if(!native_ui||!source_supervisor)return journey_refused("authority-absent");
    if(session->state()!=NativeSession::Drawing)return journey_refused("not-drawing");
    if(!application->frames.load())return journey_refused("no-frame");
    if(!application->focused())return journey_refused("not-focused");
    if(application->cancelled())return journey_refused("cancelled");
    if(!journey_owned(session->generation()))return journey_refused("not-owned");
    if(op=="ui-journey-finish"){
        if(in>>extra)return journey_refused("malformed");
        if(j.step!=4)return journey_refused("finish-before-step-4");
        j.finish_requested=true;
        report("journey-finish-request"); // Local test request, not a vendor key receipt.
        return true;
    }
    if(!(in>>step>>target)||(in>>extra))return journey_refused("malformed");
    if(j.step>=4)return journey_refused("steps-exhausted");
    if(step!=std::to_string(j.step+1))return journey_refused("step-mismatch");
    const bool source=op=="ui-journey-source";
    if(!source&&op!="ui-journey-app")return journey_refused("unknown-command");
    if(source&&target!="-"&&native_source::source_id(native_source::route(target)).empty())return journey_refused("invalid-input");
    // Plex (42) keeps its own pinned route and is not a catalog browser ID.
    if(!source&&target!="42"&&!native_browser::catalog_app_id(target))return journey_refused("invalid-app");
    const uint64_t now=now_ms();
    if(!j.started)j.started=now;
    j.step++;j.generation=session->generation();j.target=source&&target=="-"?std::string():target;
    if(source){
        t=SourceTrialState();t.generation=j.generation;t.hold_ms=3000;
        t.requested_input=j.target;t.requested=true;t.stage=1;t.started=t.at=now;
        return true;
    }
    // Supervised test input standing in for the remote's Select on the Apps tile.
    native_gesture=ui_gate.observe(j.generation,LAUNCH_SELECT,1,now);
    const int activated=alvidaa_ui_app_trial(native_ui,j.target.c_str());
    native_gesture=0;ui_gate.invalidate();
    if(activated<0){journey_fail("tile-unavailable");return true;}
    if(session->terminal())return true; // The session row already carries the refusal.
    // The broker's admission is asynchronous: the session is Preparing until it answers
    // (TV trial fmtv-20261118T110335Z), Releasing only once it has.
    if((session->state()!=NativeSession::Preparing&&session->state()!=NativeSession::Releasing)||session->selection()!=j.target){journey_fail("selection-refused");return true;}
    if(dprintf(3,"{\"stage\":\"journey-app-selected\",\"step\":%u,\"generation\":%u,\"app\":%s}\n",j.step,j.generation,source_json(j.target).c_str())<0)stopping=1;
    return true;
}
// Close only window.c's local model after the last step; never dispatched to Shell/APM.
static int journey_finish_key(enum launcher_key* key,int* down) {
    JourneyState& j=journey_state;
    if(!journey_trial||!j.finish_requested||j.finish_delivered)return 0;
    if(!session||session->state()!=NativeSession::Drawing||session->generation()!=j.generation+1||
       !application->focused()||application->cancelled()){
        if(session)session->fail("journey-finish-owner-lost");
        return 0;
    }
    j.finish_delivered=true;*key=LAUNCH_HOME;*down=1;return 1;
}
#else
static bool source_trial_command(const std::string&) {return false;}
static bool journey_command(const std::string&) {return false;}
#endif
static bool settings_trial_command(const std::string& line) {
#ifdef ALVIDAA_NATIVE_UI
    SettingsTrialState& t=settings_trial_state;
    if(!settings_trial||t.requested||!native_ui||!native_settings_adapter||!session||session->state()!=NativeSession::Drawing||
       session->generation()!=1||!application->frames.load()||!application->focused()||application->cancelled())return false;
    std::istringstream in(line);std::string op,generation,expect,target,extra;
    if(!(in>>op>>generation>>expect>>target)||(in>>extra)||op!="ui-settings-trial"||generation!="1")return false;
    const auto parse=[](const std::string& text,int& value){
        value=-1;if(text=="-")return true;
        if(text.empty()||text.size()>3||(text.size()>1&&text[0]=='0'))return false;
        int parsed=0;for(char c:text){if(c<'0'||c>'9')return false;parsed=parsed*10+(c-'0');}
        if(parsed<native_settings::controls[0].minimum||parsed>native_settings::controls[0].maximum)return false;
        value=parsed;return true;
    };
    if(!parse(expect,t.expect)||!parse(target,t.target))return false;
    t.requested=true;t.stage=1;t.started=t.at=now_ms();
    return true;
#else
    (void)line;return false;
#endif
}
static bool plex_trial_command(const std::string& line) {
#ifdef ALVIDAA_NATIVE_UI
    if(line=="ui-plex-finish 2"){
        if(!plex_trial||!native_ui||!session||session->state()!=NativeSession::Drawing||session->generation()!=2||
           !plex_return_frame||plex_finish_requested||!application->focused()||application->cancelled()||
           !alvidaa_ui_plex_trial_restored(native_ui))return false;
        plex_finish_requested=true;
        report("plex-trial-finish-request"); // Explicit local test request, not a vendor key receipt.
        return true;
    }
    if(!plex_trial||!native_ui||!session||session->state()!=NativeSession::Drawing||session->generation()!=1||
       !application->frames.load()||!application->focused()||application->cancelled())return false;
    unsigned step=0;
    for(unsigned i=1;i<=259;++i)if(line=="ui-plex-trial 1 "+std::to_string(i))step=i;
    if(!step)return false;
    const int key=alvidaa_ui_plex_trial_key(native_ui,step),down=step%2;
    if(key<0||key>=LAUNCH_KEY_COUNT)return false;
    native_gesture=ui_gate.observe(1,key,down,now_ms());
    // This token is a supervised test input, not physical remote evidence.
    bool ok=alvidaa_ui_plex_trial(native_ui,step)!=0;native_gesture=0;
    if(!ok){ui_gate.invalidate();return false;}
    if(dprintf(3,"{\"stage\":\"plex-trial-step\",\"generation\":1,\"step\":%u,\"evidence\":\"injected-test-input\",\"status\":%s}\n",step,alvidaa_ui_status(native_ui))<0)stopping=1;
    return true;
#else
    (void)line;return false;
#endif
}
#ifdef ALVIDAA_NATIVE_UI
static int plex_trial_finish_key(enum launcher_key* key,int* down) {
    if(!plex_trial||!plex_finish_requested||plex_finish_delivered)return 0;
    if(!session||session->state()!=NativeSession::Drawing||session->generation()!=2||!plex_return_frame||
       !application->focused()||application->cancelled()||!alvidaa_ui_plex_trial_restored(native_ui)){
        if(session)session->fail("plex-trial-finish-owner-lost");
        return 0;
    }
    // Close only window.c's local model; never dispatch this intent to Shell/APM.
    plex_finish_delivered=true;*key=LAUNCH_HOME;*down=1;return 1;
}
#endif
static bool ui_command(const std::string& line) {
    if(plex_trial)return plex_trial_command(line);
    if(settings_trial)return settings_trial_command(line);
    if(source_trial)return source_trial_command(line);
    if(journey_trial)return journey_command(line);
#ifdef ALVIDAA_NATIVE_UI
    // The only synthetic native input is this finite private-FD trial.
    if(fmtv_enabled){
        if(!navigation_only||!native_ui||!session||session->state()!=NativeSession::Drawing||
           !application->frames.load()||!application->focused()||application->cancelled())return false;
        unsigned step=0;
        for(unsigned i=1;i<=4;++i){
            const int key=i<=2?LAUNCH_DOWN:LAUNCH_SELECT,down=i%2;
            const std::string expected="ui-navigation "+std::to_string(session->generation())+" "+std::to_string(i)+" "+std::to_string(key)+" "+std::to_string(down);
            if(line==expected)step=i;
        }
        if(!step||!alvidaa_ui_navigation(native_ui,step,step<=2?LAUNCH_DOWN:LAUNCH_SELECT,step%2))return false;
        if(dprintf(3,"{\"stage\":\"navigation-step\",\"generation\":%u,\"step\":%u,\"status\":%s}\n",session->generation(),step,alvidaa_ui_status(native_ui))<0)stopping=1;
        return true;
    }
#endif
    std::istringstream in(line);std::string op,gs,ss,app,extra;
    if(!(in>>op>>gs>>ss))return false;
    auto number=[](const std::string& s,uint64_t& value)->bool {
        value=0;if(s.empty())return false;
        for(char c:s){if(c<'0'||c>'9'||value>(UINT64_MAX-unsigned(c-'0'))/10)return false;value=value*10+unsigned(c-'0');}return true;
    };
    uint64_t generation=0,sequence=0;
    if(!number(gs,generation)||!number(ss,sequence)||generation>UINT_MAX||!sequence)return false;
    bool owned=fmtv_ui&&session->state()==NativeSession::Drawing&&application->focused()&&!application->cancelled();
    if(op=="ui-redraw"&&!(in>>extra)){
        if(owned&&generation==session->generation()&&sequence>ui_frame_sequence){ui_frame_sequence=sequence;fmtv_present_changed(fmtv_ui);}
        return true;
    }
    if(op=="ui-select"&&(in>>app)&&!(in>>extra)){
        const std::string route=model_service?model_service->ui_route(app):(app=="42"?"42":"");
        if(route.empty())return false;
        if(ui_gate.select(unsigned(generation),sequence,now_ms(),owned)){
            if(model_service&&(route!="42"||!model_service->callback_identity().empty())){
                if(!model_service->select_owned(*session,route,unsigned(generation),sequence,owned,now_ms()))report("ui-action-denied");
            }else session->select("42",now_ms());
        }
        else report("ui-action-denied");
        return true;
    }
    return false;
}
#endif
#ifdef ALVIDAA_NATIVE_UI
// Live input under the launcher. Stock VIDAA keeps its UI process presenting a
// transparent page over the video plane, so a source selection keeps graphics:
// window.c hides the window (opacity 0) while the input has signal. When a
// physical input has no signal for >= 2 s, we render a dark burn-in-safe
// drifting "No signal" card (opacity 255) and drop back to opacity 0 as soon
// as signal returns. App launches still release graphics.
struct SourceOsd {
    bool shown=false,released=false,ui_resumed=false;
    unsigned generation=0;
    std::string input;
    native_source::SignalTracker signal;
};
static SourceOsd source_osd;
static launcher_presentation source_osd_launcher;
static bool source_osd_hold() {
    if(!native_ui||!source_supervisor||!session||session->terminal())return false;
    const auto state=session->state();
    return (state==NativeSession::Releasing||state==NativeSession::Baseline||state==NativeSession::Launching||
            state==NativeSession::Activating||state==NativeSession::Native)&&
        !native_source::source_id(session->selection()).empty();
}
static int source_osd_transparent(void*) { return share_view.hidden||(source_osd_hold()&&!source_osd.signal.shown)?1:0; }
static void source_osd_call_failed(void*,const char* call,int result) {
    if(dprintf(3,"{\"stage\":\"source-osd-call\",\"call\":\"%s\",\"result\":%d}\n",call,result)<0)stopping=1;
}
static DFBResult source_osd_draw(IDirectFBSurface* surface,int width,int height,void* context) {
    if(share_view.hidden)return DFB_OK;
    if(source_osd_hold()){
        const unsigned generation=session->generation();
        if(!source_osd.shown||source_osd.generation!=generation){
            if(source_osd.ui_resumed){
                alvidaa_ui_set_no_signal(native_ui,0,nullptr,nullptr,0);
                alvidaa_ui_suspend(native_ui);
            }
            source_osd=SourceOsd();source_osd.generation=generation;source_osd.shown=true;
            source_osd.input=native_source::source_id(session->selection());
            if(dprintf(3,"{\"stage\":\"source-osd-transparent\",\"generation\":%u,\"input\":%s,\"mode\":\"opacity0\"}\n",generation,source_json(source_osd.input).c_str())<0)stopping=1;
        }
        if(source_osd.signal.shown){
            if(!source_osd.ui_resumed){
                alvidaa_ui_resume(native_ui);
                source_osd.ui_resumed=true;
                if(dprintf(3,"{\"stage\":\"source-osd-no-signal\",\"generation\":%u,\"input\":%s,\"shown\":true}\n",generation,source_json(source_osd.input).c_str())<0)stopping=1;
            }
            alvidaa_ui_set_no_signal(native_ui,1,source_osd.input.c_str(),source_osd.signal.label.c_str(),source_osd.signal.drift_step);
            return source_osd_launcher.draw(surface,width,height,context);
        }
        if(source_osd.ui_resumed){
            alvidaa_ui_set_no_signal(native_ui,0,nullptr,nullptr,0);
            alvidaa_ui_suspend(native_ui);
            source_osd.ui_resumed=false;
            if(dprintf(3,"{\"stage\":\"source-osd-no-signal\",\"generation\":%u,\"input\":%s,\"shown\":false}\n",generation,source_json(source_osd.input).c_str())<0)stopping=1;
        }
        // window.c already set opacity 0; nothing is drawn under a hidden window.
        return DFB_OK;
    }
    if(source_osd.shown){
        if(!session||session->state()!=NativeSession::Drawing)return DFB_OK; // Failure path: the loop is ending.
        alvidaa_ui_set_no_signal(native_ui,0,nullptr,nullptr,0);
        alvidaa_ui_resume(native_ui); // Undo native_source_select's suspend, as the renderer entry does.
    }
    const DFBResult result=source_osd_launcher.draw(surface,width,height,context);
    if(result==DFB_OK&&source_osd.shown){
        source_osd=SourceOsd();
        if(dprintf(3,"{\"stage\":\"source-osd-restored\",\"generation\":%u}\n",session->generation())<0)stopping=1;
    }
    return result;
}
static void* apm_client=nullptr;
static int (*apm_request_focus)(void*,const std::string&)=nullptr;
static int source_osd_poll(void* context) {
    if(application&&application->take_str_reacquire_focus()&&apm_client&&apm_request_focus){
        const std::string name("launcher");
        int focus=-1;
        {SourceDeadline bound;focus=apm_request_focus(apm_client,name);}
        report_result("str-focus-reacquired",focus);
        if(!application->accept_launcher_focus(focus))return -1;
    }
    const bool wake_redraw=application&&application->take_str_redraw();
    if(application&&application->take_str_boot_resume()&&native_ui&&!navigation_only&&!plex_trial&&!settings_trial&&!source_trial&&!journey_trial){
        if(!source_osd_hold()&&session&&session->state()==NativeSession::Drawing&&application->focused()&&!application->cancelled()){
            alvidaa_ui_str_resume(native_ui);
        }
    }
    const int changed=source_osd_launcher.poll(context);
    if(changed<0||changed>1)return changed;
    if(share_view.changed){share_view.changed=false;return 1;}
    if(share_view.hidden)return 0;
    if(!source_osd_hold())return (wake_redraw||source_osd.shown)?(session&&session->state()==NativeSession::Drawing?1:0):changed; // Home or STR wake: redraw the launcher.
    if(!source_osd.shown)return 1;
    if(!source_osd.released&&session->state()==NativeSession::Releasing){
        // The window is hidden and graphics stay ours: this is the source's
        // display handoff (an app launch releases the renderer instead).
        source_osd.released=true;
        alarm(5);session->released(session->generation(),true,now_ms());alarm(0);
    }
    if(session->state()==NativeSession::Native&&source_supervisor->model().activated()&&!source_osd.input.empty()){
        source_osd.signal.activate(source_osd.input);
        const uint64_t now=now_ms();
        if(model_service&&source_osd.signal.due_for_poll(now)){
            bool has_signal=true;std::string label;
            alarm(5);const bool ok=model_service->source_signal(source_osd.input,has_signal,label);alarm(0);
            if(source_osd.signal.observe(now,ok,has_signal,label))return 1;
        }else if(source_osd.signal.tick(now)){
            return 1;
        }
    }
    return 0;
}
#endif
static int cancelled() {
    if(application->cancelled()||(session&&session->terminal()))return 1;
#ifdef ALVIDAA_NATIVE_UI
    if(source_osd_hold())return 0;
#endif
    return session&&session->state()==NativeSession::Releasing;
}
#ifdef ALVIDAA_NATIVE_UI
static std::string pending_native_return_notice;
#endif
static void service_messages() {
    if(!session)return;
    static std::string line;
    char bytes[4096];ssize_t count=read(6,bytes,sizeof bytes); // A catalog launch line is up to 24 KiB.
    if(count==0||(count<0&&errno!=EAGAIN&&errno!=EWOULDBLOCK&&errno!=EINTR))session->fail("service-disconnected");
    for(ssize_t i=0;i<count&&!session->terminal();++i){
        if(bytes[i]=='\n'){
            // Renderer ownership/release is local evidence, never supplied by the broker.
#ifdef ALVIDAA_FMTV
            if(fmtv_enabled&&line.compare(0,3,"ui-")==0){
                if(!ui_command(line))session->fail("invalid-ui-command");
            }else
#endif
            if(line.compare(0,12,"gamepad-key ")==0){
#ifdef ALVIDAA_NATIVE_UI
                if(native_ui&&!navigation_only&&!plex_trial&&!source_trial&&!journey_trial&&
                   session->state()==NativeSession::Drawing&&application->focused()&&!application->cancelled()){
                    const std::string key=line.substr(12);
                    DFBInputEvent event{};
                    if(key=="up")event.key_symbol=DIKS_CURSOR_UP;
                    else if(key=="down")event.key_symbol=DIKS_CURSOR_DOWN;
                    else if(key=="left")event.key_symbol=DIKS_CURSOR_LEFT;
                    else if(key=="right")event.key_symbol=DIKS_CURSOR_RIGHT;
                    else if(key=="select")event.key_symbol=DIKS_OK;
                    else if(key=="back")event.key_symbol=DIKS_BACK;
                    else if(key=="home")event.key_symbol=DIKS_HOME;
                    if(event.key_symbol){
                        event.type=DIET_KEYPRESS;application->input(&event);
                        event.type=DIET_KEYRELEASE;application->input(&event);
                    }
                }
#endif
            }else if(line.compare(0,18,"native-app-return ")==0){
                std::istringstream in(line.substr(18));
                std::string gs,route,status,extra,notice;
                uint64_t g=0;
                bool ok=bool(in>>gs>>route);
                if(ok&&(in>>status)){if(in>>extra)ok=false;}
                ok=ok&&!gs.empty()&&is_native_app_route(route)&&parse_native_return_status(route,status,notice);
                for(char c:gs){if(c<'0'||c>'9'||g>(UINT64_MAX-unsigned(c-'0'))/10){ok=false;break;}g=g*10+unsigned(c-'0');}
                if(!ok||g>UINT_MAX||session->state()!=NativeSession::Native||
                   session->generation()!=unsigned(g)||session->selection()!=route){
                    session->fail("invalid-native-app-return");
                }else{
#ifdef ALVIDAA_NATIVE_UI
                    pending_native_return_notice=notice;
#endif
                    session->returned(unsigned(g),route,session->return_sequence()+1,true);
                }
            }else if(line.compare(0,19,"native-app-removed ")==0){
                std::istringstream in(line.substr(19));
                std::string app_id,status,extra;
                const bool ok=bool(in>>app_id>>status)&&!(in>>extra)&&
                    is_native_app_route("native_"+app_id)&&(status=="ok"||status=="failed");
                if(!ok){
                    session->fail("invalid-native-app-removed");
                }
#ifdef ALVIDAA_NATIVE_UI
                else if(native_ui&&session->state()==NativeSession::Drawing){
                    const std::string msg=status=="ok"
                        ?("Removed "+app_id)
                        :("Failed to remove "+app_id);
                    alvidaa_ui_notify(native_ui,msg.c_str());
                }
#endif
            }else if(line.compare(0,15,"native-app-log ")==0){
                std::istringstream in(line.substr(15));
                std::string app_id,status,extra;
                const bool ok=bool(in>>app_id>>status)&&!(in>>extra)&&
                    is_native_app_route("native_"+app_id)&&(status=="ok"||status=="empty"||status=="failed");
                if(!ok){
                    session->fail("invalid-native-app-log");
                }
#ifdef ALVIDAA_NATIVE_UI
                else if(native_ui&&session->state()==NativeSession::Drawing){
                    alvidaa_ui_native_log(native_ui,app_id.c_str(),status.c_str());
                }
#endif
            }else if(model_service&&line.compare(0,6,"model-")==0){
                // At the actual invocation boundary, selection/admission is not ownership.
                if(plex_trial&&line.compare(0,12,"model-launch")==0&&
                   (session->generation()!=1||session->selection()!=trial_app||!application->focused()||application->cancelled())){
                    session->fail("plex-trial-launch-owner-lost");continue;
                }
                if(journey_trial&&line.compare(0,12,"model-launch")==0&&
                   (session->generation()!=journey_state.generation||session->selection()!=journey_state.target||!application->focused()||application->cancelled())){
                    session->fail("journey-launch-owner-lost");continue;
                }
                alarm(5);bool ok=model_service->command(*session,line);alarm(0);
                if(!ok){
                    // Command name only, never fields: model-<letters and dashes> or "unknown".
                    const size_t end=line.find(' ');std::string name=line.substr(0,end==std::string::npos?line.size():end);
                    if(name.size()>32||name.find_first_not_of("abcdefghijklmnopqrstuvwxyz-")!=std::string::npos)name="unknown";
                    dprintf(3,"{\"stage\":\"native-model-command-refused\",\"command\":\"%s\",\"reason\":\"%s\"}\n",name.c_str(),model_service->command_refusal());
                    session->fail("native-model-command-failed");
                }
            }else if(line.compare(0,8,"release ")==0||(model_service&&line.compare(0,7,"return ")==0)||!session_command(*session,line,now_ms()))session->fail("invalid-service-message");
            line.clear();
        }else if(line.size()<(model_service&&line.find("model-launch ")==0?native_browser::catalog_launch_line:
                              model_service&&(line.find("model-app-reply ")==0||line.find("model-profile-app-reply ")==0)?8352u:160u))line+=bytes[i];else session->fail("oversized-service-message");
    }
    if(model_service&&!model_service->drain())session->fail("native-model-unavailable");
    session->tick(now_ms());
}
// Set by the session emitter on a refused app admission (nothing sent, graphics
// still owned); handled after the service batch, outside NativeSession::admission.
static bool native_app_refused=false;
static void native_app_refusal() {
    if(!native_app_refused||!session)return;
    native_app_refused=false;
    if(model_service)model_service->clear_airplay_launch();
#ifdef ALVIDAA_NATIVE_UI
    // The finite app trial still treats a refusal as its failure.
    if(native_ui&&!plex_trial&&!journey_trial&&session->state()==NativeSession::Drawing){alvidaa_ui_app_refused(native_ui);return;}
    if(journey_trial)journey_fail("session-refused");
#endif
    session->fail("admission-denied");
}
static uint64_t heartbeat;
static IDirectFBEventBuffer* input_events;
#ifdef ALVIDAA_NATIVE_UI
static uint64_t audio_read_at=0;
static void native_dispatch_one_hotkey(int symbol) {
    const auto hk=native_hotkeys::lookup(symbol);
    if(hk.kind==native_hotkeys::Kind::None)return;
    if(dprintf(3,"{\"stage\":\"hotkey\",\"generation\":%u,\"kind\":\"%s\",\"symbol\":%d}\n",
               session->generation(),native_hotkeys::kind_name(hk.kind),symbol)<0)stopping=1;
    if(hk.kind==native_hotkeys::Kind::App){
        native_gesture=ui_gate.observe_hotkey(session->generation(),now_ms());
        alvidaa_ui_hotkey(native_ui,int(hk.kind),hk.app_id,hk.name);
        native_gesture=0;
    }else if(hk.kind==native_hotkeys::Kind::VolumeUp||hk.kind==native_hotkeys::Kind::VolumeDown||hk.kind==native_hotkeys::Kind::Mute){
        if(share_view.hidden){ // The suspended launcher UI cannot apply it.
            if(!model_service->adjust_setting(hk.kind==native_hotkeys::Kind::Mute?1:0,hk.kind==native_hotkeys::Kind::VolumeDown?-1:1))report("share-audio-failed");
            else if(!audio_read_at)audio_read_at=now_ms()+60;
            return;
        }
        if(native_settings_adapter){
            native_settings_ownership();
            const auto contract=hk.kind==native_hotkeys::Kind::Mute?native_settings::Contract::Mute:native_settings::Contract::Volume;
            native_settings_adapter->waitFresh(contract,300);
            native_settings_ownership();
        }
        native_hotkey_volume=true;
        alvidaa_ui_hotkey(native_ui,int(hk.kind),hk.app_id,hk.name);
        native_hotkey_volume=false;
    }else{
        alvidaa_ui_hotkey(native_ui,int(hk.kind),hk.app_id,hk.name);
    }
}
static void native_dispatch_hotkeys() {
    if(!native_ui||!session||navigation_only||plex_trial||settings_trial||source_trial||journey_trial)return;
    if(session->state()==NativeSession::Native&&model_service&&app_input_armed.load()){
        using native_hotkeys::Kind;
        Kind kind;
        if(take_app_audio(session->generation(),now_ms(),kind)){
            SourceDeadline bound;
            // native_settings::controls indices for main volume and mute.
            if(!model_service->adjust_setting(kind==Kind::Mute?1:0,kind==Kind::VolumeDown?-1:1))
                report("app-audio-failed");
            else if(!audio_read_at)audio_read_at=now_ms()+60;
        }
        return;
    }
    if(session->state()!=NativeSession::Drawing||source_osd.shown||!application->active()||!application->focused()||application->cancelled())return;
    const int wake=source_pending_hotkey.exchange(0);
    if(wake){
        native_dispatch_one_hotkey(wake);
        if(session->state()!=NativeSession::Drawing||!application->focused()||application->cancelled())return;
    }
    const int app_wake=app_pending_hotkey.exchange(0);
    if(app_wake){
        native_dispatch_one_hotkey(app_wake);
        if(session->state()!=NativeSession::Drawing||!application->focused()||application->cancelled())return;
    }
    int symbol=0;
    while(application->next_hotkey(&symbol)){
        native_dispatch_one_hotkey(symbol);
        if(session->state()!=NativeSession::Drawing||!application->focused()||application->cancelled())return;
    }
    const int cec_vol=application->take_cec_vol_delta();
    if(cec_vol){
        alvidaa_ui_notify(native_ui,cec_vol>1?"Mute":cec_vol>0?"Volume +":"Volume -");
    }
}
static void share_reveal(bool video) {
    if(video==share_view.hidden||(video&&!alvidaa_ui_suspend(native_ui)))return;
    if(!video)alvidaa_ui_resume(native_ui);
    share_view.hidden=video;share_view.changed=true;
    if(dprintf(3,"{\"stage\":\"share-video\",\"shown\":%s}\n",video?"true":"false")<0)stopping=1;
}
static void native_share_tick(uint64_t now) {
    if(stopping||!native_ui||!model_service||!session||navigation_only||plex_trial||settings_trial||source_trial||journey_trial)return;
    if(session->state()!=NativeSession::Drawing||now<share_view.next_poll)return;
    share_view.next_poll=now+300;
    SourceDeadline bound;
    const bool source=model_service->share_active();
    if(!share_view.active){
        // Also adopt a session started outside the launcher.
        if(!source||now<share_view.stopped+2*kShareSettleMs)return;
        const uint64_t stopped=share_view.stopped;
        share_view=ShareView();share_view.stopped=stopped;share_view.active=true;share_view.started=now;
        share_stop_requested=false;share_armed=true;
    }
    if(share_view.idle_since&&share_view.stopped>=share_view.started){ // Stop sent; let the receiver settle.
        if(now<share_view.stopped+kShareSettleMs)return;
        const bool restored=model_service->share_restore(share_view.input);
        if(dprintf(3,"{\"stage\":\"share-ended\",\"restored\":%s}\n",restored?"true":"false")<0)stopping=1;
        const uint64_t stopped=now;
        share_view=ShareView();share_view.stopped=stopped;share_armed=false;share_stop_requested=false;
        return;
    }
    const int status=source?model_service->share_status():-1;
    const bool video=status==14; // PLAY_SUCC
    share_reveal(video);
    if(video){share_view.played=true;share_view.idle_since=0;}
    else if(!share_view.idle_since)share_view.idle_since=now;
    const bool gone=!source&&now>=share_view.started+kShareStartMs;
    const bool expired=!video&&now>=share_view.idle_since+(share_view.played?kShareLostMs:kShareWaitMs);
    if(share_stop_requested.exchange(false)||gone||expired){
        share_reveal(false);
        const bool sent=model_service->share_stop();
        if(dprintf(3,"{\"stage\":\"share-stop\",\"sent\":%s,\"status\":%d}\n",sent?"true":"false",status)<0)stopping=1;
        share_view.idle_since=now;share_view.stopped=now;
        alvidaa_ui_notify(native_ui,"Screen sharing ended");
    }
}
static void native_dispatch_airplay(uint64_t now) {
    if(share_view.active)return;
    if(stopping||!session||!model_service||navigation_only||plex_trial||settings_trial||source_trial||journey_trial)return;
    std::string from,sid;uint64_t at=0;
    if(!application||!application->peek_airplay(from,sid,at))return;
    if(now>=at&&now-at>15000){application->clear_airplay();return;}
    if(session->state()==NativeSession::Native&&native_browser::is_airplay_route(session->selection())){
        application->clear_airplay();return;
    }
    if(source_home_armed.load()&&source_supervisor&&source_supervisor->active()&&session->state()==NativeSession::Native){
        source_home("airplay-request");return;
    }
    static std::string airplay_switch_sid;
    if(app_hotkey_armed.load()&&session->state()==NativeSession::Native){
        if(airplay_switch_sid!=sid){
            airplay_switch_sid=sid;
            capture_route("app-switch",std::to_string(app_hotkey_generation.load()),"AirPlayBridge");
        }
        return;
    }
    if(session->state()==NativeSession::Drawing&&!source_osd.shown&&application->active()&&application->focused()&&!application->cancelled()){
        if(native_ui&&(!native_settings_ownership()||!alvidaa_ui_suspend(native_ui)))return;
        if(!application->take_airplay(from,sid)){
            if(native_ui)alvidaa_ui_resume(native_ui);
            return;
        }
        if(model_service->set_airplay_launch(from,sid)){
            if(dprintf(3,"{\"stage\":\"airplay-launch-select\",\"generation\":%u,\"from\":\"%s\"}\n",session->generation(),from.c_str())<0)stopping=1;
            session->select("AirPlayBridge",now);
            if(session->state()!=NativeSession::Preparing){
                model_service->clear_airplay_launch();
                if(native_ui)alvidaa_ui_resume(native_ui);
            }
        }else if(native_ui){
            alvidaa_ui_resume(native_ui);
        }
    }
}
static DFBResult create_graphics(IDirectFB** dfb);
#include "app_volume_window.hpp"
static AppVolumeWindow volume_window;
// Set only while the launcher's renderer runs: it lends its DirectFB instance.
static IDirectFB* launcher_graphics=nullptr;
static bool launcher_volume_allowed() {
    return launcher_graphics&&!stopping&&session&&session->state()==NativeSession::Drawing&&
        !source_osd.shown&&application->focused()&&!application->cancelled();
}
static void volume_tick(bool active) {
    const auto now=now_ms();
    if(!active){
        audio_read_at=0;
        if(volume_window.window)volume_window.close();
        return;
    }
    if(audio_read_at&&now>=audio_read_at){
        audio_read_at=0;
        int level=0,mute=0,lo=0,hi=0;
        bool ok;
        {
            SourceDeadline bound;
            ok=model_service&&model_service->setting(0,level,lo,hi)&&model_service->setting(1,mute,lo,hi);
        }
        if(ok)volume_window.show(level,mute!=0,now_ms(),launcher_graphics);
    }
    volume_window.tick(now_ms());
}
// The launcher UI settled a volume or mute step. Returning 0 keeps its text toast.
static int native_volume_changed(void*,int level,int muted) {
    if(!launcher_volume_allowed()||!volume_window.show(level,muted!=0,now_ms(),launcher_graphics))return 0;
    // The other half of the pair came from a cached read; confirm both shortly.
    audio_read_at=now_ms()+150;
    return 1;
}
#endif
static int wait_ms(unsigned ms) {
    char beats[64];ssize_t count=read(4,beats,sizeof(beats));
    if(count>0){for(ssize_t i=0;i<count;++i)if(beats[i]!='H')stopping=1;heartbeat=now_ms();}
    else if(count==0||(errno!=EAGAIN&&errno!=EWOULDBLOCK&&errno!=EINTR))stopping=1;
    uint64_t now=now_ms();if(now<heartbeat||now-heartbeat>5000)stopping=1;
    service_messages();
    native_app_refusal();
#ifdef ALVIDAA_NATIVE_UI
    native_settings_ownership();
    settings_trial_tick();
    source_tick();
    {
        const bool in_native_app=session&&session->state()==NativeSession::Native&&
            !source_home_armed.load()&&(!source_supervisor||!source_supervisor->active())&&
            !navigation_only&&!plex_trial&&!settings_trial&&!source_trial&&!journey_trial;
        if(in_native_app){
            std::lock_guard<std::mutex> l(app_hotkey_mutex);
            app_hotkey_selection=session->selection();
            app_hotkey_generation=session->generation();
            // Standalone native programs have their own process lifecycle.
            app_hotkey_armed=!is_native_app_route(app_hotkey_selection);
            app_input_armed=true;
        }else if(app_input_armed.exchange(false)){
            app_hotkey_armed=false;
            std::lock_guard<std::mutex> l(app_hotkey_mutex);
            app_audio.clear();
            app_wake_symbol=0;
        }
    }
    source_trial_tick();
    journey_tick();
    static bool ui_ready_notified=false;
    static unsigned ui_ready_attempts=0;
    static uint64_t ui_ready_retry_at=0;
    if(!ui_ready_notified&&ui_ready_attempts<3&&now>=ui_ready_retry_at&&
       !stopping&&native_ui&&model_service&&
       !navigation_only&&!plex_trial&&!settings_trial&&!source_trial&&!journey_trial&&
       session&&session->state()==NativeSession::Drawing&&application->frames.load()>0&&
       application->focused()&&!application->cancelled()){
        ++ui_ready_attempts;
        int changed=0;
        alarm(5);const bool notified=model_service->notify_ui_ready(&changed);alarm(0);
        report_result("ui-ready-notified",notified?changed:-1);
        if(notified)ui_ready_notified=true;
        else ui_ready_retry_at=now+2000;
    }
    static uint64_t next_inputs=0;
    if(!stopping&&native_ui&&model_service&&session&&session->state()==NativeSession::Drawing&&now>=next_inputs){
        next_inputs=now+1000;std::string inputs;
        alarm(5);bool available=model_service->source_inputs(inputs);alarm(0);
        alvidaa_ui_device_inputs(native_ui,available?inputs.c_str():nullptr);
    }
    if(!native_speech.empty()&&now>=native_speech_due){
        if(!navigation_only&&!plex_trial&&!stopping&&native_ui&&model_service&&session&&session->state()==NativeSession::Drawing&&application->focused()&&!application->cancelled()){
            alarm(5);model_service->speak(native_speech);alarm(0);
        }
        native_speech.clear();
    }
#endif
    if(input_events&&!stopping)for(unsigned i=0;i<64;++i){
        DFBEvent event;DFBResult r=input_events->GetEvent(input_events,&event);
        if(r==DFB_BUFFEREMPTY)break;
        if(r!=DFB_OK){stopping=1;return -1;}
        if(event.clazz==DFEC_INPUT&&(event.input.type==DIET_KEYPRESS||event.input.type==DIET_KEYRELEASE))application->input(&event.input);
    }
#ifdef ALVIDAA_NATIVE_UI
    if(!stopping){
        native_dispatch_hotkeys();
        native_share_tick(now_ms());
        native_dispatch_airplay(now_ms());
    }
    // App sessions tick the slider from their own loop, in main().
    if(launcher_graphics)volume_tick(launcher_volume_allowed());
    if(volume_window.animating())ms=std::min(ms,4u); // The flip paces the frames.
#endif
    timespec t={time_t(ms/1000),long(ms%1000)*1000000};
    while(nanosleep(&t,&t)&&errno==EINTR){if(stopping)return 0;}return 0;
}
static void presented() {
    alarm(0);if(application->frames.fetch_add(1)==0){report("first-frame");}else report("redraw");
#ifdef ALVIDAA_NATIVE_UI
    if(plex_trial&&native_ui&&session&&session->state()==NativeSession::Drawing&&application->focused()&&!application->cancelled()){
        if(session->generation()==2&&alvidaa_ui_plex_trial_restored(native_ui))plex_return_frame=true;
        if(dprintf(3,"{\"stage\":\"plex-trial-frame\",\"generation\":%u,\"status\":%s}\n",session->generation(),alvidaa_ui_status(native_ui))<0)stopping=1;
    }
    if(navigation_only&&native_ui&&session&&session->state()==NativeSession::Drawing&&application->focused()&&!application->cancelled())
        if(dprintf(3,"{\"stage\":\"navigation-frame\",\"generation\":%u,\"status\":%s}\n",session->generation(),alvidaa_ui_status(native_ui))<0)stopping=1;
    if(journey_trial&&native_ui&&session&&session->state()==NativeSession::Drawing&&application->focused()&&!application->cancelled())
        if(dprintf(3,"{\"stage\":\"journey-frame\",\"generation\":%u}\n",session->generation())<0)stopping=1;
#endif
}
static bool window_clean;
static void released() { window_clean=true;if(!session)application->released(); }
static int next_key(enum launcher_key* key,int* down) {
#ifdef ALVIDAA_NATIVE_UI
    if(plex_trial_finish_key(key,down))return 1;
    if(source_trial_finish_key(key,down))return 1;
    if(journey_finish_key(key,down))return 1;
#endif
    int result=application->next(key,down);
    if(result>0&&session){
        if(session->state()!=NativeSession::Drawing)return 0;
#ifdef ALVIDAA_FMTV
        if(fmtv_enabled){
#ifdef ALVIDAA_NATIVE_UI
            if(plex_trial)return 0; // Physical input cannot escape the finite test sequence.
            if(source_trial)return 0; // Nor the bounded source trial.
            if(journey_trial)return 0; // Nor the bounded journey.
            if(!native_ui||!application->focused()||application->cancelled()){ui_gate.invalidate();return 0;}
            native_gesture=ui_gate.observe(session->generation(),int(*key),*down,now_ms(),true);
            native_current_key=*down?int(*key):-1;
            alvidaa_ui_key(native_ui,int(*key),*down);native_gesture=0;native_current_key=-1;
            return 0;
#endif
            if(!fmtv_ui||!application->focused()||application->cancelled()){ui_gate.invalidate();return 0;}
            uint64_t sequence=ui_gate.observe(session->generation(),int(*key),*down,now_ms());
            if(sequence&&dprintf(3,"{\"stage\":\"ui-key\",\"generation\":%u,\"sequence\":%llu,\"key\":%d,\"down\":%d}\n",session->generation(),(unsigned long long)sequence,int(*key),*down)<0)stopping=1;
            return 0;
        }
#endif
        if(*key==LAUNCH_SELECT&&*down&&persistent_model.selected==0){session->select("42",now_ms());return 0;}
    }
    return result;
}
template<class T> static T graphics_symbol(void* library,const char* name) {
    void* symbol=dlsym(library,name);Dl_info info={};
    if(!symbol||!dladdr(symbol,&info)){report("graphics-symbol-missing");_exit(125);}
    if(dprintf(3,"{\"stage\":\"graphics-symbol\",\"name\":\"%s\",\"provider\":\"%s\"}\n",name,info.dli_fname)<0)stopping=1;
    return reinterpret_cast<T>(symbol);
}
static DFBResult create_graphics(IDirectFB** dfb) {
    *dfb=nullptr;
    void* library=dlopen("/mslib/libdirectfb-1.4.so.0.2.0",RTLD_NOW|RTLD_GLOBAL);
    if(!library)library=dlopen("/vendor/lib/directfb/libdirectfb-1.4.so.0.2.0",RTLD_NOW|RTLD_GLOBAL);
    if(!library)library=dlopen("libdirectfb-1.4.so.0",RTLD_NOW|RTLD_GLOBAL);
    if(!library){report("graphics-load-failed");return DFB_FAILURE;}
    auto version=graphics_symbol<const char*(*)(unsigned,unsigned,unsigned)>(library,"DirectFBCheckVersion");
    auto init=graphics_symbol<DFBResult(*)(int*,char***)>(library,"DirectFBInit");
    auto option=graphics_symbol<DFBResult(*)(const char*,const char*)>(library,"DirectFBSetOption");
    auto create=graphics_symbol<DFBResult(*)(IDirectFB**)>(library,"DirectFBCreate");
    if(version(1,4,2)){report("graphics-version-mismatch");return DFB_FAILURE;}
    char label[]="alvidaa-native-replacement";char* args[]={label,nullptr};char** av=args;int ac=1;
    DFBResult r=init(&ac,&av);report_result("directfb-init-returned",r);if(r!=DFB_OK)return r;
    const struct {const char *name,*value;} options[]={
        {"session","0"},{"force-slave",nullptr},{"no-init-layer",nullptr},{"no-sighandler",nullptr}
    };
    for(const auto& o:options){r=option(o.name,o.value);report_result(o.name,r);if(r!=DFB_OK)return r;}
    report("directfb-create-requested");r=create(dfb);report_result("directfb-create-returned",r);
    if(r!=DFB_OK)*dfb=nullptr;
    return r==DFB_OK&&!*dfb?DFB_FAILURE:r;
}
#ifdef ALVIDAA_NATIVE_UI
static int set_overlay(int value) {
    if(!model_service)return -1;
    alarm(5);
    const int previous=model_service->set_overlay_visible(value);
    alarm(0);
    return previous;
}
#include "browser_keyboard_window.hpp"
static browser_keyboard::Window ime_window;
static std::function<int(const std::string&,const std::string&)> send_ime;
static std::string ime_destination;

// A standalone app shares the launcher UID and has a foreground session, but
// the vendor APM registry cannot register arbitrary native app names. Expose
// the same keyboard over a short-lived, per-foreground-app local socket.
static int native_ime_listener=-1, native_ime_client=-1;
static unsigned native_ime_generation=0;
static void native_ime_disconnect() {
    if(native_ime_client>=0)close(native_ime_client);
    native_ime_client=-1;
}
static void native_ime_stop() {
    native_ime_disconnect();
    if(native_ime_listener>=0)close(native_ime_listener);
    native_ime_listener=-1;
    native_ime_generation=0;
}
static void native_ime_receive(unsigned generation,const std::string& app,
                               std::string& message,std::string& sender) {
    if(!generation||!is_native_app_route(app)) { native_ime_stop();return; }
    if(native_ime_generation!=generation) {
        native_ime_stop();
        sockaddr_un address={};address.sun_family=AF_UNIX;
        const std::string name="alvidaa-keyboard-"+app.substr(7);
        if(name.size()>=sizeof(address.sun_path)-1)return;
        memcpy(address.sun_path+1,name.data(),name.size());
        native_ime_listener=socket(AF_UNIX,SOCK_SEQPACKET|SOCK_NONBLOCK|SOCK_CLOEXEC,0);
        if(native_ime_listener<0)return;
        if(bind(native_ime_listener,reinterpret_cast<sockaddr*>(&address),
                offsetof(sockaddr_un,sun_path)+1+name.size())||listen(native_ime_listener,1)) {
            native_ime_stop();return;
        }
        native_ime_generation=generation;
    }
    if(native_ime_client<0) {
        int fd=accept4(native_ime_listener,nullptr,nullptr,SOCK_NONBLOCK|SOCK_CLOEXEC);
        if(fd<0)return;
        struct ucred peer={};socklen_t n=sizeof(peer);
        if(getsockopt(fd,SOL_SOCKET,SO_PEERCRED,&peer,&n)||peer.uid!=geteuid()) {close(fd);return;}
        native_ime_client=fd;
    }
    char buffer[16384];
    ssize_t n=recv(native_ime_client,buffer,sizeof(buffer),MSG_TRUNC);
    if(n<0&&(errno==EAGAIN||errno==EWOULDBLOCK||errno==EINTR))return;
    if(n<=0||size_t(n)>sizeof(buffer)) {
        native_ime_disconnect();
        if(ime_window.window&&ime_destination==app.substr(7))ime_window.close();
        return;
    }
    message.assign(buffer,size_t(n));sender=app.substr(7);
}

static void keyboard_tick(unsigned generation,const std::string& app="") {
    std::string message,sender;
    std::vector<int> apm_keys;
    {
        std::lock_guard<std::mutex> lock(ime_mutex);
        apm_keys.swap(ime_keys);
        if(ime_generation==generation){message.swap(ime_message);sender.swap(ime_sender);}
        else ime_message.clear();
        ime_generation=generation;
    }
    auto& view=ime_window;
    if(view.generation && view.generation!=generation)view.close();
    native_ime_receive(generation,app,message,sender);
    if(!generation)return;
    auto reply=[&](int code){
        if(!code || (view.keyboard.deferred && code!=4 && code!=10))return;
        int result=-1;
        if(native_ime_client>=0&&is_native_app_route(app)&&ime_destination==app.substr(7)) {
            const std::string value=view.keyboard.reply(code);
            result=send(native_ime_client,value.data(),value.size(),MSG_NOSIGNAL)==ssize_t(value.size())?0:-1;
            if(result||code==4||code==10)native_ime_disconnect();
        }else if(send_ime)result=send_ime(ime_destination,view.keyboard.reply(code));
        if(result)report_result("browser-ime-send-failed",result);
        if(result || code==4 || code==10)view.close();
    };
    if(!message.empty()){
        const bool standalone=is_native_app_route(app);
        if(standalone ? sender!=app.substr(7) : !native_browser::keyboard_sender(app,sender))return;
        if(view.window&&sender!=ime_destination)return;
        picojson::value root;
        if(!picojson::parse(root,message).empty() || !root.is<picojson::object>())return;
        const auto& param=root.get("param").is<picojson::object>()?root.get("param"):root;
        if(param.get("event").to_str()!="vidaaInputMethod")return;
        std::string method=param.get("method").to_str();
        if(method=="close"){report("browser-ime-close");view.close();native_ime_disconnect();return;}
        if(method=="cancel" && view.window){report("browser-ime-cancel");reply(4);return;}
        if(method=="open" && param.get("params").is<picojson::object>()){
            view.keyboard.open(param.get("params"));
            ime_destination=sender;
            view.keyboard.app=standalone?app.substr(7):app;
            if(!view.show(generation)){
                reply(4);
                return;
            }
        }
    }
    auto press=[&](int symbol,int path){
        // OK has several symbols; treat them as one key when pairing paths.
        const int key=symbol==DIKS_OK||symbol==DIKS_SELECT?int(DIKS_ENTER):symbol;
        if(!view.paths.admit(key,path,now_ms()))return;
        // Result 1 means window events, 2 means APM callbacks. Never the key.
        if(!view.saw_key){view.saw_key=true;report_result("browser-ime-input",path);}
        reply(view.key(symbol));
    };
    for(int symbol:apm_keys)if(view.window)press(symbol,2);
    for(unsigned i=0;i<32 && view.events;++i){
        DFBEvent event={};
        auto result=view.events->GetEvent(view.events,&event);
        if(result==DFB_BUFFEREMPTY)break;
        if(result!=DFB_OK){view.close();return;}
        if(event.clazz!=DFEC_WINDOW)continue;
        if(event.window.type==DWET_DESTROYED || event.window.type==DWET_CLOSE){
            view.close();
            return;
        }
        if(event.window.type==DWET_LOSTFOCUS && !view.lost_focus){
            view.lost_focus=true;
            report("browser-ime-focus-lost");
            view.window->RequestFocus(view.window);
        }
        if(event.window.type==DWET_KEYDOWN)press(event.window.key_symbol,1);
    }
    if(view.dirty && !view.draw())reply(4);
}
#endif
#include "native_model_check.hpp"

static bool tvd_write_fd3_json(const picojson::object& obj) {
    std::string line = picojson::value(obj).serialize();
    line.push_back('\n');
    size_t off = 0;
    int retries = 0;
    while (off < line.size()) {
        ssize_t n = write(3, line.data() + off, line.size() - off);
        if (n < 0) {
            if (errno == EINTR) continue;
            if ((errno == EAGAIN || errno == EWOULDBLOCK) && retries++ < 50) {
                usleep(1000);
                continue;
            }
            return false;
        }
        off += size_t(n);
    }
    return true;
}

static void tvd_send_reply(uint64_t req_id, bool ok, const picojson::object& result, const std::string& err = std::string()) {
    picojson::object msg;
    msg["stage"] = picojson::value(std::string("tvd-helper-reply"));
    msg["id"] = picojson::value(double(req_id));
    msg["ok"] = picojson::value(ok);
    if (ok) {
        msg["result"] = picojson::value(result);
    } else {
        msg["error"] = picojson::value(err.empty() ? std::string("tvd-helper-error") : err);
    }
    if (!tvd_write_fd3_json(msg)) stopping = 1;
}

static void tvd_send_event(const std::string& event_name, const picojson::object& params) {
    picojson::object msg;
    msg["stage"] = picojson::value(std::string("tvd-helper-event"));
    msg["event"] = picojson::value(event_name);
    msg["params"] = picojson::value(params);
    if (!tvd_write_fd3_json(msg)) stopping = 1;
}

static int tvd_find_legacy_control(const std::string& norm_key) {
    for (unsigned i = 0; i < native_settings::count; ++i) {
        if (normalize_tvd_setting_key(native_settings::controls[i].label) == norm_key ||
            norm_key == native_settings::controls[i].key) {
            return int(i);
        }
    }
    return -1;
}

#ifdef ALVIDAA_NATIVE_UI
static bool tvd_find_scalar_contract(const std::string& key, native_settings::Contract& out) {
    const std::string norm = normalize_tvd_setting_key(key);
    const auto& descs = native_settings::descriptors();
    for (size_t i = 0; i < descs.size(); ++i) {
        if (descs[i].kind != native_settings::Kind::Scalar) continue;
        if (normalize_tvd_setting_key(descs[i].label) == norm || key == descs[i].key) {
            out = descs[i].id;
            return true;
        }
    }
    return false;
}
#endif

static void tvd_handle_helper_request(const std::string& line,
#ifdef ALVIDAA_NATIVE_UI
                                      NativeSettingsRpc* settings_rpc,
#endif
                                      std::string& active_app_id,
                                      uint64_t& helper_gesture,
                                      uint64_t& settings_seq) {
    picojson::value root;
    std::string perr = picojson::parse(root, line);
    if (!perr.empty() || !root.is<picojson::object>()) return;
    const picojson::object& req = root.get<picojson::object>();
    picojson::object::const_iterator id_it = req.find("id");
    picojson::object::const_iterator m_it = req.find("method");
    if (id_it == req.end() || !id_it->second.is<double>() ||
        m_it == req.end() || !m_it->second.is<std::string>()) return;
    const uint64_t req_id = uint64_t(id_it->second.get<double>());
    const std::string& method = m_it->second.get<std::string>();
    picojson::object params;
    picojson::object::const_iterator p_it = req.find("params");
    if (p_it != req.end() && p_it->second.is<picojson::object>()) {
        params = p_it->second.get<picojson::object>();
    }

    auto param_str = [&](const char* k, std::string& out) -> bool {
        picojson::object::const_iterator it = params.find(k);
        if (it == params.end() || !it->second.is<std::string>()) return false;
        out = it->second.get<std::string>();
        return true;
    };

    if (method == "ping") {
        picojson::object res;
        res["ok"] = picojson::value(true);
        res["mode"] = picojson::value(std::string("tvd-helper"));
        tvd_send_reply(req_id, true, res);
        return;
    }

    if (method == "app.launch") {
        std::string app_id;
        if ((!param_str("appId", app_id) && !param_str("id", app_id)) ||
            app_id.empty() || app_id.size() > 80) {
            tvd_send_reply(req_id, false, picojson::object(), "missing or invalid appId");
            return;
        }
        if (!session || !model_service || session->state() != NativeSession::Drawing ||
            !application || !application->focused() || application->cancelled()) {
            tvd_send_reply(req_id, false, picojson::object(), "launcher-not-drawing");
            return;
        }
        const std::string route = model_service->ui_route(app_id);
        const std::string resolved = !route.empty() ? route : (app_id == "42" ? std::string("42") : std::string());
        if (resolved.empty()) {
            tvd_send_reply(req_id, false, picojson::object(), "unsupported-app-route");
            return;
        }
        const uint64_t g = ++helper_gesture;
        bool admitted = false;
        if (resolved != "42" || !model_service->callback_identity().empty()) {
            admitted = model_service->select_owned(*session, resolved, session->generation(), g, true, now_ms());
        } else {
            session->select("42", now_ms());
            admitted = (session->state() == NativeSession::Preparing || session->state() == NativeSession::Releasing);
        }
        if (!admitted) {
            tvd_send_reply(req_id, false, picojson::object(), "app-launch-refused");
            return;
        }
        active_app_id = app_id;
        picojson::object res;
        res["ok"] = picojson::value(true);
        res["appId"] = picojson::value(app_id);
        res["status"] = picojson::value(std::string("launching"));
        res["via"] = picojson::value(std::string("tvd-helper"));
        tvd_send_reply(req_id, true, res);
        return;
    }

    if (method == "input.switch") {
        std::string input_id;
        if ((!param_str("inputId", input_id) && !param_str("id", input_id)) ||
            input_id.empty() || input_id.size() > 32) {
            tvd_send_reply(req_id, false, picojson::object(), "missing or invalid inputId");
            return;
        }
#ifdef ALVIDAA_NATIVE_UI
        if (!source_supervisor || !session || session->state() != NativeSession::Drawing ||
            !application || !application->focused() || application->cancelled()) {
            tvd_send_reply(req_id, false, picojson::object(), "source-authority-unavailable");
            return;
        }
        const std::string selection = native_source::route(input_id.c_str());
        if (native_source::source_id(selection).empty()) {
            tvd_send_reply(req_id, false, picojson::object(), "invalid-source-id");
            return;
        }
        bool selected = false;
        { SourceDeadline bound; selected = source_supervisor->select(selection); }
        if (dprintf(3, "{\"stage\":\"source-select\",\"generation\":%u,\"input\":\"%s\",\"admitted\":%s}\n",
                    session->generation(), input_id.c_str(), selected ? "true" : "false") < 0) {
            stopping = 1;
        }
        if (!selected) {
            tvd_send_reply(req_id, false, picojson::object(), "source-select-refused");
            return;
        }
        picojson::object res;
        res["ok"] = picojson::value(true);
        res["inputId"] = picojson::value(input_id);
        res["via"] = picojson::value(std::string("tvd-helper"));
        res["emitsEvents"] = picojson::value(true);
        tvd_send_reply(req_id, true, res);
        return;
#else
        tvd_send_reply(req_id, false, picojson::object(), "source-authority-not-compiled");
        return;
#endif
    }

    if (method == "settings.get") {
        std::string key;
        param_str("key", key);
        picojson::object res;
        res["via"] = picojson::value(std::string("tvd-helper"));
        picojson::object settings_map;
        if (!key.empty()) {
            res["key"] = picojson::value(key);
            bool found = false;
            int val = 0, min_v = 0, max_v = 0;
#ifdef ALVIDAA_NATIVE_UI
            native_settings::Contract contract = native_settings::Contract::Volume;
            if (settings_rpc && tvd_find_scalar_contract(key, contract)) {
                native_settings::Snapshot snap;
                alarm(5);
                bool ok = settings_rpc->read(contract, snap);
                alarm(0);
                if (ok && snap.available) {
                    val = snap.value;
                    min_v = snap.minimum;
                    max_v = snap.maximum;
                    found = true;
                }
            }
#endif
            if (!found && model_service) {
                int leg = tvd_find_legacy_control(normalize_tvd_setting_key(key));
                if (leg >= 0) {
                    alarm(5);
                    found = model_service->setting(unsigned(leg), val, min_v, max_v);
                    alarm(0);
                }
            }
            if (found) {
                res["value"] = picojson::value(double(val));
                res["min"] = picojson::value(double(min_v));
                res["max"] = picojson::value(double(max_v));
                settings_map[key] = picojson::value(double(val));
            } else {
                res["value"] = picojson::value();
            }
        } else if (model_service) {
            for (unsigned i = 0; i < native_settings::count; ++i) {
                int val = 0, min_v = 0, max_v = 0;
                alarm(5);
                bool ok = model_service->setting(i, val, min_v, max_v);
                alarm(0);
                if (ok) {
                    settings_map[normalize_tvd_setting_key(native_settings::controls[i].label)] =
                        picojson::value(double(val));
                }
            }
        }
        res["settings"] = picojson::value(settings_map);
        tvd_send_reply(req_id, true, res);
        return;
    }

    if (method == "settings.set") {
        std::string key;
        picojson::object::const_iterator vit = params.find("value");
        if (!param_str("key", key) || key.empty() || vit == params.end()) {
            tvd_send_reply(req_id, false, picojson::object(), "settings.set requires key and value");
            return;
        }
        int int_val = 0;
        if (vit->second.is<double>()) {
            int_val = int(vit->second.get<double>());
        } else if (vit->second.is<bool>()) {
            int_val = vit->second.get<bool>() ? 1 : 0;
        } else {
            tvd_send_reply(req_id, false, picojson::object(), "tv setting value must be numeric or boolean");
            return;
        }
#ifdef ALVIDAA_NATIVE_UI
        native_settings::Contract contract = native_settings::Contract::Volume;
        if (!settings_rpc || !tvd_find_scalar_contract(key, contract)) {
            tvd_send_reply(req_id, false, picojson::object(), "unsupported-tv-setting");
            return;
        }
        native_settings::Snapshot snap;
        alarm(5);
        bool rd_ok = settings_rpc->read(contract, snap);
        alarm(0);
        if (!rd_ok || !snap.available) {
            tvd_send_reply(req_id, false, picojson::object(), "setting-read-unavailable");
            return;
        }
        const uint64_t now = now_ms();
        snap.qualified = true;
        snap.revision = ++settings_seq;
        snap.expires = now + 5000;
        native_settings::Request sreq;
        sreq.id = contract;
        sreq.generation = session ? session->generation() : 1;
        sreq.sequence = settings_seq;
        sreq.revision = snap.revision;
        sreq.value = int_val;
        NativeSettingsRpc::Tag tag;
        tag.generation = sreq.generation;
        tag.sequence = sreq.sequence;
        tag.stage = 0;
        int setter_status = -1;
        alarm(5);
        bool exec_ok = settings_rpc->execute(
            sreq, snap, now, 0, tag,
            [&]() { return !stopping && application && application->focused() && !application->cancelled(); },
            &setter_status);
        alarm(0);
        if (!exec_ok) {
            tvd_send_reply(req_id, false, picojson::object(), "setting-write-rejected");
            return;
        }
        picojson::object res;
        res["ok"] = picojson::value(true);
        res["key"] = picojson::value(key);
        res["value"] = picojson::value(double(int_val));
        res["applied"] = picojson::value(true);
        res["setterStatus"] = picojson::value(double(setter_status));
        res["via"] = picojson::value(std::string("tvd-helper"));
        tvd_send_reply(req_id, true, res);
        return;
#else
        (void)int_val;
        (void)settings_seq;
        tvd_send_reply(req_id, false, picojson::object(), "settings-rpc-not-compiled");
        return;
#endif
    }

    if (method == "settings.open_stock") {
        if (dprintf(3, "{\"stage\":\"stock-settings-request\",\"generation\":%u}\n",
                    session ? session->generation() : 0u) < 0) {
            stopping = 1;
        }
        picojson::object res;
        res["ok"] = picojson::value(true);
        res["status"] = picojson::value(std::string("handoff-requested"));
        res["via"] = picojson::value(std::string("tvd-helper"));
        tvd_send_reply(req_id, true, res);
        stopping = 1;
        return;
    }

    tvd_send_reply(req_id, false, picojson::object(), "unknown-tvd-helper-method");
}

static DFBResult run_tvd_helper_loop(void* client,
                                     const std::string& name,
                                     int (*request_focus)(void*, const std::string&)
#ifdef ALVIDAA_NATIVE_UI
                                     , NativeSettingsRpc* settings_rpc
#endif
                                     ) {
    alarm(0);
    if (!application || !session || !application->begin()) return DFB_FAILURE;

    {
        picojson::array caps;
        caps.push_back(picojson::value(std::string("app.launch")));
        caps.push_back(picojson::value(std::string("input.switch")));
        caps.push_back(picojson::value(std::string("settings.get")));
        caps.push_back(picojson::value(std::string("settings.set")));
        caps.push_back(picojson::value(std::string("settings.open_stock")));
        picojson::object ready_msg;
        ready_msg["stage"] = picojson::value(std::string("tvd-helper-ready"));
        ready_msg["capabilities"] = picojson::value(caps);
        if (!tvd_write_fd3_json(ready_msg)) return DFB_FAILURE;
    }

    std::string active_app_id;
    std::string last_inputs_json;
    std::string line6;
    uint64_t helper_gesture = 0;
    uint64_t settings_seq = 0;
    uint64_t next_inputs_poll = 0;
    bool was_native = false;

    while (!stopping && !session->terminal()) {
        struct pollfd pfds[2] = {{4, POLLIN, 0}, {6, POLLIN, 0}};
        poll(pfds, 2, 20);

        // Drain FD 4 heartbeats.
        char beats[64];
        ssize_t bcount = read(4, beats, sizeof(beats));
        if (bcount > 0) {
            for (ssize_t i = 0; i < bcount; ++i) {
                if (beats[i] != 'H') stopping = 1;
            }
            heartbeat = now_ms();
        } else if (bcount == 0 || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) {
            stopping = 1;
            break;
        }
        uint64_t now = now_ms();
        if (now < heartbeat || now - heartbeat > 5000) {
            stopping = 1;
            break;
        }

        // Drain FD 6: JSON lines are TVD helper requests; plain text lines are NativeBroker commands.
        char bytes[4096];
        ssize_t count = read(6, bytes, sizeof(bytes));
        if (count == 0 || (count < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) {
            session->fail("service-disconnected");
            break;
        }
        for (ssize_t i = 0; i < count && !session->terminal() && !stopping; ++i) {
            if (bytes[i] == '\n') {
                if (!line6.empty() && line6[0] == '{') {
                    tvd_handle_helper_request(line6,
#ifdef ALVIDAA_NATIVE_UI
                                              settings_rpc,
#endif
                                              active_app_id, helper_gesture, settings_seq);
                } else if (model_service && line6.compare(0, 6, "model-") == 0) {
                    alarm(5);
                    bool ok = model_service->command(*session, line6);
                    alarm(0);
                    if (!ok) {
                        session->fail("native-model-command-failed");
                    }
                } else if (!line6.empty()) {
                    if (line6.compare(0, 8, "release ") == 0 ||
                        (model_service && line6.compare(0, 7, "return ") == 0) ||
                        !session_command(*session, line6, now_ms())) {
                        session->fail("invalid-service-message");
                    }
                }
                line6.clear();
            } else if (line6.size() < 65536) {
                line6 += bytes[i];
            } else {
                session->fail("oversized-service-message");
                break;
            }
        }

        if (model_service && !model_service->drain()) {
            session->fail("native-model-unavailable");
            break;
        }
        session->tick(now_ms());
        native_app_refusal();

        // In headless mode, graphics belong to the external launcher (already suspended
        // via session.suspend over alvidaa-tvd.sock), so acknowledge Releasing immediately.
        if (session->state() == NativeSession::Releasing) {
            application->released();
            session->released(session->generation(), true, now_ms());
        }

#ifdef ALVIDAA_NATIVE_UI
        if (source_supervisor && source_rpc) {
            std::deque<native_source::Rpc::Event> events;
            bool drained = false;
            { SourceDeadline bound; drained = source_rpc->drain(events); }
            if (!drained) source_supervisor->invalidated();
            for (size_t i = 0; i < events.size(); ++i) {
                const auto& ev = events[i];
                const bool ours = ev.request && ev.request == source_supervisor->model().submission().request;
                if (ev.kind == native_source::Rpc::Event::Error && ours) {
                    source_supervisor->action_error(ev.request);
                }
                if (ev.kind == native_source::Rpc::Event::State &&
                    ev.key == "kilby.sl2.str.source.input.current") {
                    picojson::object ic;
                    ic["inputId"] = picojson::value(ev.value);
                    ic["connected"] = picojson::value(true);
                    tvd_send_event("input.changed", ic);
                }
            }
            { SourceDeadline bound; source_supervisor->tick(); }
        }
#endif

        const bool now_native = (session->state() == NativeSession::Native);
        if (was_native && session->state() == NativeSession::Drawing) {
            was_native = false;
            if (!application->resume_owned()) {
                session->fail("resume-refused");
                break;
            }
            alarm(15);
            int focus = request_focus(client, name);
            alarm(0);
            if (!application->accept_launcher_focus(focus)) {
                stopping = 1;
                break;
            }
            picojson::object sr;
            sr["reason"] = picojson::value(std::string("app-return"));
            if (!active_app_id.empty()) sr["appId"] = picojson::value(active_app_id);
            active_app_id.clear();
            tvd_send_event("session.resume", sr);
        } else if (now_native) {
            was_native = true;
        }

        // Poll vendor device inputs periodically while idle to emit catalog.updated on change.
        if (!stopping && model_service && session->state() == NativeSession::Drawing && now >= next_inputs_poll) {
            next_inputs_poll = now + 1000;
            std::string inputs;
            alarm(5);
            bool avail = model_service->source_inputs(inputs);
            alarm(0);
            if (avail && !inputs.empty() && inputs != last_inputs_json) {
                bool changed = !last_inputs_json.empty();
                last_inputs_json = inputs;
                if (changed) {
                    picojson::object cu;
                    cu["inputsChanged"] = picojson::value(true);
                    tvd_send_event("catalog.updated", cu);
                }
            }
        }

        // Forward any APM hotkeys to the active external launcher as key.event.
        int sym = 0;
        while (application->next_hotkey(&sym)) {
            const auto hk = native_hotkeys::lookup(sym);
            if (hk.kind == native_hotkeys::Kind::None) continue;
            picojson::object ke;
            ke["key"] = picojson::value(std::string(native_hotkeys::kind_name(hk.kind)));
            ke["action"] = picojson::value(std::string("tap"));
            ke["code"] = picojson::value(double(sym));
            tvd_send_event("key.event", ke);
        }
    }

    if (stopping) session->cancel();
    return session->state() == NativeSession::Blocked ? DFB_FAILURE : DFB_OK;
}

int main(int argc,char** argv) {
    bool model_check=argc==2&&!strcmp(argv[1],"--replacement-model-check");
    bool service_check=argc==2&&!strcmp(argv[1],"--replacement-service-check");
    bool stock_browser=argc==2&&!strcmp(argv[1],"--replacement-stock-browser");
    bool check=model_check||service_check||stock_browser||(argc==2&&!strcmp(argv[1],"--replacement-check"));
    bool graphics_check=argc==2&&!strcmp(argv[1],"--replacement-graphics-check");
    bool tvd_helper_mode=argc==2&&!strcmp(argv[1],"--tvd-helper-mode");
    bool firmware_mode=tvd_helper_mode||(argc==2&&!strcmp(argv[1],"--replacement-firmware-session"));
#ifdef ALVIDAA_FMTV
#ifdef ALVIDAA_NATIVE_UI
    stock_browser_handoff_enabled=getenv("ALVIDAA_STOCK_BROWSER")&&!strcmp(getenv("ALVIDAA_STOCK_BROWSER"),"1");
    settings_trial=argc==2&&!strcmp(argv[1],"--replacement-fmtv-settings-trial");
    navigation_only=settings_trial||(argc==2&&!strcmp(argv[1],"--replacement-fmtv-navigation"));
    plex_trial=argc==2&&!strcmp(argv[1],"--replacement-fmtv-plex-trial");
    if(argc==2&&!strncmp(argv[1],"--replacement-fmtv-app-trial=",29)){
        trial_app=argv[1]+29;
        if(!native_browser::launch_app_id(trial_app))return 125;
        plex_trial=true;
    }
    source_trial=argc==2&&!strcmp(argv[1],"--replacement-fmtv-source-trial");
    journey_trial=argc==2&&!strcmp(argv[1],"--replacement-fmtv-journey-trial");
#endif
    fmtv_enabled=plex_trial||navigation_only||source_trial||journey_trial||(argc==2&&!strcmp(argv[1],"--replacement-fmtv-session"));
    firmware_mode=firmware_mode||fmtv_enabled;
    if(fmtv_enabled)for(int fd:{9,10}){
        struct stat st={};int mode=fcntl(fd,F_GETFL);
        if(fstat(fd,&st)||!S_ISDIR(st.st_mode)||(fd==9?st.st_uid!=0:(st.st_uid!=0&&st.st_uid!=311))||
           (st.st_mode&(S_IWGRP|S_IWOTH))||mode<0||(mode&O_ACCMODE)!=O_RDONLY)return 125;
    }
#endif
    bool session_mode=firmware_mode||(argc==2&&!strcmp(argv[1],"--replacement-session"));
    if(!check&&!graphics_check&&!session_mode&&(argc!=2||strcmp(argv[1],"--replacement-trial")))return 125;
    struct stat channel={};
    if(fstat(3,&channel)||(!S_ISFIFO(channel.st_mode)&&!S_ISSOCK(channel.st_mode)))return 125;
    int flags=fcntl(3,F_GETFL);if(flags<0||fcntl(3,F_SETFL,flags|O_NONBLOCK))return 125;
    if(session_mode){
        if(fstat(6,&channel)||(!S_ISFIFO(channel.st_mode)&&!S_ISSOCK(channel.st_mode)))return 125;
        int service_flags=fcntl(6,F_GETFL);if(service_flags<0||fcntl(6,F_SETFL,service_flags|O_NONBLOCK))return 125;
    }
    pid_t parent=getppid();if(parent<=1||geteuid()!=0)return 125;
    struct rlimit core={0,0};if(setrlimit(RLIMIT_CORE,&core))return 125;
    // Keep the groups of the verified graphics nodes (graphics_nodes), never stock's admin caps.
    // Headless --tvd-helper-mode never touches graphics nodes and drops to zero supplementary groups.
    gid_t groups[graphics_node_count]={};size_t group_count=0;
    if(!check&&!tvd_helper_mode){
        const bool extra_nodes=getenv("ALVIDAA_EXTRA_GRAPHICS_NODES")&&!strcmp(getenv("ALVIDAA_EXTRA_GRAPHICS_NODES"),"1");
        struct stat node_stats[graphics_node_count]={},shm_dir_stat={};
        const struct stat* nodes[graphics_node_count]={};
        for(size_t i=0;i<graphics_node_count;++i){
            if(graphics_nodes[i].extra&&!extra_nodes)continue;
            if(!lstat(graphics_nodes[i].path,&node_stats[i]))nodes[i]=&node_stats[i];
            else if(graphics_nodes[i].invalid_is_fatal&&errno!=ENOENT)return 125;
        }
        const bool shm_dir_found=extra_nodes&&!lstat(graphics_shm_dir,&shm_dir_stat);
        if(!resolve_graphics_groups(nodes,extra_nodes,shm_dir_found?&shm_dir_stat:nullptr,groups,group_count))return 125;
    }
    apm_arrow_keys=getenv("ALVIDAA_APM_ARROWS")&&!strcmp(getenv("ALVIDAA_APM_ARROWS"),"1");
    if(const char* resident=getenv("ALVIDAA_RESIDENT_IDLE"))
        if(strlen(resident)<=256)resident_idle_status=resident;
    if(setgroups((check||tvd_helper_mode)?0:group_count,(check||tvd_helper_mode)?nullptr:groups)||setgid(311)||setuid(311))return 125;
    __user_cap_header_struct cap_header={_LINUX_CAPABILITY_VERSION_3,0};
    __user_cap_data_struct caps[2]={};
    if(syscall(SYS_capget,&cap_header,caps)||caps[0].effective||caps[1].effective)return 125;
    if(!check)report("uid311-graphics-groups-no-effective-capabilities");
    if(prctl(PR_SET_PDEATHSIG,SIGKILL)||getppid()!=parent||prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0))return 125;
    const char* proc_name=resolve_process_name(getenv("ALVIDAA_PROC_NAME"));
    if(prctl(PR_SET_NAME,(check||graphics_check)?"alvidaa-check":proc_name,0,0,0))return 125;
    if(const char* hk_cfg=getenv("ALVIDAA_HOTKEY_CONFIG")){
        const size_t hk_count=native_hotkeys::load_apm_ini_file(hk_cfg);
        if(dprintf(3,"{\"stage\":\"hotkey-config-loaded\",\"count\":%u}\n",unsigned(hk_count))<0)stopping=1;
    }
    if(!alvidaa_loader_prepare_client())return 125;
    struct sigaction sa={};sigemptyset(&sa.sa_mask);sa.sa_handler=deadline;
    if(sigaction(SIGALRM,&sa,nullptr))return 125;
    alarm(stock_browser?25:15);
    sa.sa_handler=stop_signal;if(sigaction(SIGTERM,&sa,nullptr)||sigaction(SIGINT,&sa,nullptr))return 125;
    std::string plex_profile;
    if(firmware_mode||service_check){plex_profile=native_plex_profile(7);close(7);}
    if(firmware_mode&&!fstat(8,&channel)&&(S_ISFIFO(channel.st_mode)||S_ISSOCK(channel.st_mode))){
        int route_flags=fcntl(8,F_GETFL);
        capture_routes=route_flags>=0&&fcntl(8,F_SETFL,route_flags|O_NONBLOCK)==0;
    }
    if(firmware_mode&&!capture_routes)return 125;
    boost::shared_ptr<TrialApplication> concrete(new TrialApplication);
    boost::shared_ptr<AppInterface> app=concrete;application=concrete.get();
    for(const char* lib:{"/usr/local/lib/libframe.so","/usr/local/lib/libapp-manager-client.so"})
        if(!dlopen(lib,RTLD_NOW|RTLD_GLOBAL)){report("load-failed");_exit(125);}
    const auto queue_pref=native_model_abi::parse_queue_preference(getenv("ALVIDAA_IPC_QUEUE"));
    const auto queue_family=native_model_abi::open_queue_library(queue_pref);
    if(queue_family==native_model_abi::QueueFamily::Unknown){report("load-failed");_exit(125);}
    const auto queue=native_model_abi::resolve_queue(native_model_abi::default_resolve,nullptr,queue_family);
    if(!queue.valid()){report("ipc-transport-failed");_exit(125);}
    if(dprintf(3,"{\"stage\":\"ipc-transport\",\"queue\":\"%s\"}\n",queue.family_name)<0)stopping=1;
    load_symbol<void(*)()>("cspOsalInitOnce")();load_symbol<void(*)()>("cspOsalInitThread")();load_symbol<void(*)()>("cspDebugInit")();
    // 0x2000-byte placement buffer gives headroom above MTK9602's 0x1078 lmq::Proxy for MTK9655 kmq::Proxy.
    alignas(8) unsigned char proxy[0x2000]={},process[8]={};
    const std::string host("127.0.0.1"),port("12321"),name("launcher");
    queue.proxy_ctor(proxy,host,port,false);
    if(queue.proxy_init(proxy))_exit(126);
    void* server=queue.proxy_get_server(proxy);if(!server)_exit(126);
    load_symbol<void(*)(void*)>("_ZN5frame7Process11getInstanceEv")(process);
    queue.process_set_server(process,server);
    load_symbol<void(*)(void*)>("_ZN5frame7Process5spawnEv")(process);
    if(stock_browser){
        // Stock HisenseUI owns the launcher APM registration. This process
        // only borrows the model transport for a single fixed app 16 action.
        // The supervisor verified stock ownership. Allow its JS listeners to settle.
        sleep(2);
        bool ok=false;
        {
            NativeModelService service(server);
            native_browser::CatalogLaunch browser;
            timespec wall={};
            // Initial observer samples may arrive just after the connections.
            usleep(300000);
            if(!stopping&&service.healthy()&&service.drain()&&
               native_browser::catalog_launch("16","100","62726f77736572","7b7d","0",browser)&&
               service.snapshot(1,true,"16")&&!clock_gettime(CLOCK_REALTIME,&wall)){
                uint64_t timestamp=uint64_t(wall.tv_sec)*1000+uint64_t(wall.tv_nsec)/1000000;
                if(!stopping&&service.launch(1,timestamp,&browser)){
                    for(unsigned i=0;i<60&&!stopping;++i){
                        if(!service.drain())break;
                        if(service.stock_browser_started(timestamp)){ok=true;break;}
                        usleep(100000);
                    }
                }
            }
        }
        report_result("stock-browser-launch-result",ok?0:-1);_exit(ok?0:126);
    }
    load_symbol<void(*)()>("_ZN2hs9apmclient14ApmClientProxy21CreateAppManagerProxyEv")();
    void* client=load_symbol<void*(*)()>("_ZN2hs9apmclient16AppManagerClient11getInstanceEv")();if(!client)_exit(126);
    {
        auto notify_status=reinterpret_cast<int(*)(void*,const std::string&,int)>(dlsym(RTLD_DEFAULT,"_ZN2hs9apmclient16AppManagerClient19notifyAppStatusInfoERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEENS_10appmanager15APPStatusInfo_tE"));
        application->set_apm_status_client(client,notify_status);
    }
    report("replacement-ready");
    if(model_check){bool ok=native_model_check(server,&stopping);report_result("model-check-complete",ok?0:-1);_exit(ok?0:126);}
    if(service_check){
        bool ok=false;
        { NativeModelService service(server,plex_profile);ok=service.healthy()&&service.snapshot(0)&&service.drain(); }
        report_result("service-check-complete",ok?0:-1);_exit(ok?0:126);
    }
    if(check)_exit(app->getName()=="launcher"&&app.use_count()==2?0:126);
    if(graphics_check){
        // Connection only: no registration, focus request, window or input buffer.
        phase=GRAPHICS;IDirectFB* dfb=nullptr;DFBResult r=create_graphics(&dfb);
        if(dfb){DFBResult released=dfb->Release(dfb);report_result("graphics-check-release",released);if(released!=DFB_OK)r=released;}
        report_result("graphics-check-complete",r);_exit(r==DFB_OK?0:126);
    }
    // A pinning controller grants ownership only after the stock owner is gone.
    if(fstat(4,&channel)||(!S_ISFIFO(channel.st_mode)&&!S_ISSOCK(channel.st_mode)))_exit(125);
    pollfd permission={4,POLLIN,0};char grant[13]={};
    size_t received=0;uint64_t grant_start=now_ms();
    while(received<13&&now_ms()-grant_start<3000){
        if(poll(&permission,1,100)>0){ssize_t n=read(4,grant+received,13-received);if(n<=0)_exit(125);received+=size_t(n);}
    }
    if(received!=13||memcmp(grant,"OWN_LAUNCHER\n",13))_exit(125);
    flags=fcntl(4,F_GETFL);if(flags<0||fcntl(4,F_SETFL,flags|O_NONBLOCK))_exit(125);
    heartbeat=now_ms();
    auto registration=load_symbol<int(*)(void*,const std::string&,boost::shared_ptr<AppInterface>&)>("_ZN2hs9apmclient16AppManagerClient20registerAppWithProxyERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEERN5boost10shared_ptrINS_10appmanager12AppInterfaceEEE");
    phase=REGISTERING;report("registration-requested");
    int registered=registration(client,name,app);report_result("registration-returned",registered);
    if(registered){report("registration-failed");_exit(126);}
    phase=REQUESTING_FOCUS;report("focus-requested");
    auto request_focus=load_symbol<int(*)(void*,const std::string&)>("_ZN2hs9apmclient16AppManagerClient12requestFocusERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEE");
#ifdef ALVIDAA_NATIVE_UI
    apm_client=client;apm_request_focus=request_focus;
#endif
    int focus=request_focus(client,name);
    report_result("focus-request-returned",focus);
    if(!application->accept_launcher_focus(focus))stopping=1;
    else report("launcher-focus-request-accepted");
    const auto browser_profiles=native_browser::production_profiles();
    NativeSession native_session([](const char* action,unsigned generation,const char* detail){
        if(dprintf(3,"{\"stage\":\"session\",\"action\":\"%s\",\"generation\":%u,\"detail\":\"%s\"}\n",action,generation,detail)<0)stopping=1;
        if(!strcmp(action,"refused"))native_app_refused=true;
#ifdef ALVIDAA_NATIVE_UI
        // Source lifecycle events only; phase/display/failure stay on the shared path.
        if(source_supervisor)source_supervisor->event(action,generation,detail);
#endif
    },15000,[&browser_profiles](const std::string& route){
#ifdef ALVIDAA_NATIVE_UI
        // Source routes exist only with the installed source supervisor.
        if(source_supervisor&&!native_source::source_id(route).empty())return true;
#endif
        return is_native_app_route(route)||native_browser::is_airplay_route(route)||browser_profiles.allows(route)||native_browser::launch_app_id(route);
    });
    std::unique_ptr<NativeModelService> service_owner;
    if(firmware_mode){
        service_owner.reset(new NativeModelService(server,plex_profile,browser_profiles));model_service=service_owner.get();
        publish_callback_model(model_service);
        if(plex_trial)model_service->restrict_trial_launch([](){
            unsigned long long availableKiB=0;char row[160];
            FILE* memory=fopen("/proc/meminfo","r");if(!memory)return false;
            while(fgets(row,sizeof row,memory))if(sscanf(row,"MemAvailable: %llu kB",&availableKiB)==1)break;
            const bool read_ok=!ferror(memory);fclose(memory);
            return read_ok&&availableKiB>=196608&&session&&session->state()==NativeSession::Launching&&
                session->generation()==1&&session->selection()==trial_app&&application->focused()&&!application->cancelled();
        });
        // The journey's equivalent of the app trial pin: the current step's app at
        // that step's generation, and the same memory floor.
        if(journey_trial)model_service->restrict_trial_launch([](){
            unsigned long long availableKiB=0;char row[160];
            FILE* memory=fopen("/proc/meminfo","r");if(!memory)return false;
            while(fgets(row,sizeof row,memory))if(sscanf(row,"MemAvailable: %llu kB",&availableKiB)==1)break;
            const bool read_ok=!ferror(memory);fclose(memory);
            return read_ok&&availableKiB>=196608&&session&&session->state()==NativeSession::Launching&&!journey_state.failed&&
                session->generation()==journey_state.generation&&session->selection()==journey_state.target&&application->focused()&&!application->cancelled();
        });
        auto send_message=load_symbol<int(*)(void*,const std::string&,const std::string&,const std::string&)>("_ZN2hs9apmclient16AppManagerClient21notifyApmEventMessageERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEES9_S9_");
#ifdef ALVIDAA_NATIVE_UI
        send_ime=[client,send_message](const std::string& dest,const std::string& value){return send_message(client,"launcher",dest,value);};
#endif
        model_service->set_app_reply([client,send_message](const std::string& value){return send_message(client,"launcher","browser",value);});
        model_service->set_exit_profile([](unsigned generation,const std::string& last,const std::string& input){capture_route("exit-profile",last,input,std::to_string(generation));});
        if(!model_service->healthy())stopping=1;
        else {
            std::string last,input;if(model_service->source_profile(last,input))capture_route("source-profile",last,input);
            auto get_status=load_symbol<int(*)(void*,const std::string&,const std::string&,std::string&)>("_ZN2hs9apmclient16AppManagerClient12getAppStatusERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEES9_RS7_");
            model_service->set_idle_apps([client,name,get_status](){
                bool idle=true;
                for(const char* target:{"browser","AirPlayBridge"}){
                    std::string value;int status=get_status(client,name,std::string(target),value);
                    capture_route("app-status",target,value,std::to_string(status));
                    // "failed" is also not running: the TV reported browser/failed in
                    // owner session fmtv-20261118T093824Z and refused every app.
                    idle=idle&&status==0&&idle_app_status(target,value);
                }
                return idle&&!stopping;
            });
            for(const char* target:{"42","browser","AirPlayBridge","AirPlayDaemon"}){
                std::string value;alarm(5);int status=get_status(client,name,std::string(target),value);alarm(15);
                capture_route("app-status",target,value,std::to_string(status));
            }
        }
    }
    if(session_mode){session=&native_session;session->start(!stopping);}
#ifdef ALVIDAA_NATIVE_UI
    // Parent-only qualification seam. Owner decision (stock VIDAA bar): the nine
    // legacy scalars are written with the stock numeric setter; success is send
    // status 0 plus a later getter returning the requested value. Persistent,
    // PIN, network, Bluetooth, tuning and source workflows stay refused.
    native_settings::RpcQualification settings_qualification;
    settings_qualification.serializedWorkerReads=true;
    settings_qualification.legacyScalarObservedWrites=true;
    settings_qualification.pictureSoundScalarObservedWrites=true;
    settings_qualification.systemCecAccessibilityScalarObservedWrites=true;
    settings_qualification.inputLockWrites=true;
    settings_qualification.inputRenameWorkflows=true;
    settings_qualification.channelEditWorkflows=true;
    settings_qualification.networkWorkflows=true;
    settings_qualification.bluetoothWorkflows=true;
    settings_qualification.resetWorkflows=true;
    settings_qualification.tuningWorkflows=true;
    settings_qualification.eagerCapabilityDiscovery=true;
    std::unique_ptr<NativeSettingsRpc> settings_rpc;
    std::unique_ptr<SettingsAdapter> settings_owner;
    if((!navigation_only||settings_trial)&&!plex_trial&&model_service&&settings_qualification.serializedWorkerReads){
        settings_rpc.reset(new NativeSettingsRpc(*model_service));
        settings_owner.reset(new SettingsAdapter(*settings_rpc,settings_qualification));
        native_settings_adapter=settings_owner.get();
    }
    // Source authority (native_source::switching_enabled): production session and
    // the bounded source trial only. One borrowed transport on the shared root.
    std::unique_ptr<native_source::Rpc> source_rpc_owner;
    std::unique_ptr<native_source::Model> source_model;
    std::unique_ptr<SourceSupervisor> source_owner;
    if(native_source::switching_enabled&&(fmtv_enabled||tvd_helper_mode)&&!navigation_only&&!plex_trial&&model_service&&session){
        source_rpc_owner.reset(new native_source::Rpc(*model_service,[](std::string& evidence){
            // Memory floor (the existing app floor), not a vendor resource grant.
            unsigned long long availableKiB=0;char row[160];
            FILE* memory=fopen("/proc/meminfo","r");if(!memory)return false;
            while(fgets(row,sizeof row,memory))if(sscanf(row,"MemAvailable: %llu kB",&availableKiB)==1)break;
            const bool read_ok=!ferror(memory);fclose(memory);
            if(!read_ok||availableKiB<196608)return false;
            evidence="memory-floor-196608KiB";return true;
        }));
        source_model.reset(new native_source::Model(*source_rpc_owner));
        source_owner.reset(new SourceSupervisor(*session,*source_model,now_ms,[]()->uint64_t{
            timespec wall={};if(clock_gettime(CLOCK_REALTIME,&wall))return 0;
            return uint64_t(wall.tv_sec)*1000+uint64_t(wall.tv_nsec)/1000000;
        },[](unsigned generation,const std::string& selection,const native_source::Snapshot&){
            // Final, nonblocking owner check after every blocking read.
            return session&&session->state()==NativeSession::Launching&&session->generation()==generation&&
                session->selection()==selection&&application->focused()&&!application->cancelled()&&!stopping;
        }));
        source_rpc=source_rpc_owner.get();source_supervisor=source_owner.get();
        report_result("source-authority",source_rpc->healthy()?0:-1);
    }
    if(source_trial&&!source_supervisor){report("source-trial-authority-absent");stopping=1;}
    if(journey_trial&&!source_supervisor){report("journey-trial-authority-absent");stopping=1;}
#endif
    DFBResult result=DFB_FAILURE;
    if(tvd_helper_mode){
        result=run_tvd_helper_loop(client,name,request_focus
#ifdef ALVIDAA_NATIVE_UI
                                   ,settings_rpc.get()
#endif
                                   );
    } else do {
        phase=GRAPHICS;report("graphics-starting");alarm(15);window_clean=false;
        IDirectFB* dfb=nullptr;
        if(!cancelled()) {
            result=create_graphics(&dfb);
            if(result==DFB_OK){result=dfb->CreateInputEventBuffer(dfb,DICAPS_KEYS,DFB_TRUE,&input_events);if(result!=DFB_OK)input_events=nullptr;}
            if(result==DFB_OK&&input_events&&application->begin()) {
                const launcher_clock clock={now_ms,cancelled,wait_ms,presented,released};
                report("renderer-entered");launcher_unfocus(&persistent_model);
#ifdef ALVIDAA_FMTV
                if(fmtv_enabled){
#ifdef ALVIDAA_NATIVE_UI
                    if(!native_ui){
                        native_ui=plex_trial?alvidaa_ui_open_app_trial(9,10,native_action,nullptr,trial_app.c_str()):journey_trial?alvidaa_ui_open_journey_trial(9,10,native_action,nullptr):settings_trial?alvidaa_ui_open_settings_trial(9,10):navigation_only?alvidaa_ui_open_navigation(9,10):alvidaa_ui_open_boot(9,10,native_action,nullptr);
                        if(native_ui&&native_settings_adapter&&!alvidaa_ui_set_native_settings_adapter(native_ui,native_settings_adapter->callbacks(native_settings_physical,nullptr))){report("settings-adapter-install-refused");_exit(126);}
                    }
                    native_settings_ownership();
                    alvidaa_ui_set_announce(native_ui,native_announce);
                    alvidaa_ui_set_settings_reader(native_ui,native_read_setting);
                    alvidaa_ui_set_volume(native_ui,native_volume_changed);
                    alvidaa_ui_resume(native_ui);
                    if(native_ui&&!pending_native_return_notice.empty()){
                        alvidaa_ui_notify(native_ui,pending_native_return_notice.c_str());
                        pending_native_return_notice.clear();
                    }
                    if(native_ui){
                        launcher_presentation guarded=*alvidaa_ui_presentation(native_ui);
                        guarded.prepare_release=native_prepare_release;
                        source_osd_launcher=guarded;source_osd=SourceOsd();
                        guarded.draw=source_osd_draw;guarded.poll=source_osd_poll;guarded.transparent=source_osd_transparent;guarded.call_failed=source_osd_call_failed;
                        launcher_graphics=dfb;
                        result=launcher_run_owned_ui(dfb,1,0,&clock,next_key,&guarded);
                        volume_tick(false); // Before the borrowed instance is released.
                        launcher_graphics=nullptr;
                    }else result=DFB_FAILURE;
                    // window.c already enforced the pre-teardown barrier. A
                    // refusal here is forced loss, not a graceful release.
                    if(!alvidaa_ui_suspend(native_ui)){window_clean=false;result=DFB_FAILURE;report("settings-retained-after-forced-loss");}
#else
                    fmtv_ui=fmtv_present_open_at(9,10);
                    result=fmtv_ui?launcher_run_owned_ui(dfb,1,0,&clock,next_key,fmtv_present_ui(fmtv_ui)):DFB_FAILURE;
                    fmtv_present_close(fmtv_ui);fmtv_ui=nullptr;
#endif
                    ui_gate.invalidate();
                    source_pending_hotkey=0;source_wake_symbol=0;source_home_held=false;
                    app_pending_hotkey=0;app_wake_symbol=0;app_hotkey_armed=false;app_input_armed=false;
                }else
#endif
                result=launcher_run_owned_model(dfb,1,0,&clock,next_key,&persistent_model);
                report_result("renderer-returned",result);
            }else if(result==DFB_OK)result=DFB_FAILURE;
        }
        alarm(5);
        if(input_events&&input_events->Release(input_events)!=DFB_OK)result=DFB_FAILURE;
        input_events=nullptr;
        if(dfb&&dfb->Release(dfb)!=DFB_OK)result=DFB_FAILURE;
        if(!session)break;
        // A signal/focus loss racing graceful settlement must not acknowledge
        // graphics release or be converted into the ordinary Drawing stop path.
#ifdef ALVIDAA_NATIVE_UI
        if(plex_trial&&plex_finish_requested&&(!plex_finish_delivered||!application->focused()||application->cancelled()))result=DFB_FAILURE;
        if(journey_trial&&journey_state.finish_requested&&(!journey_state.finish_delivered||!application->focused()||application->cancelled()))result=DFB_FAILURE;
#endif
        bool clean=window_clean&&result==DFB_OK;
        if(clean)application->released();else application->finish();
        if(stopping)session->cancel();else session->released(session->generation(),clean,now_ms());
        alarm(0);
        // Native app owns the screen indefinitely. Focus/resource callbacks are
        // not return intents and cannot independently recreate the launcher.
        while(!stopping&&!session->terminal()&&session->state()!=NativeSession::Drawing){
            wait_ms(20);
#ifdef ALVIDAA_NATIVE_UI
            const bool active=!stopping&&session->state()==NativeSession::Native&&app_input_armed.load();
            volume_tick(active);
            const bool browsing=active&&(native_browser::keyboard_app_id(session->selection())||
                is_native_app_route(session->selection()));
            keyboard_tick(browsing?session->generation():0,session->selection());
#endif
        }
#ifdef ALVIDAA_NATIVE_UI
        volume_tick(false);
        keyboard_tick(0);
#endif
        if(stopping)session->cancel();
        if(session->terminal()){if(session->state()==NativeSession::Blocked)result=DFB_FAILURE;break;}
        if(!application->resume_owned()){session->fail("resume-refused");result=DFB_FAILURE;break;}
        phase=REQUESTING_FOCUS;alarm(15);
        focus=load_symbol<int(*)(void*,const std::string&)>("_ZN2hs9apmclient16AppManagerClient12requestFocusERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEE")(client,name);
        if(!application->accept_launcher_focus(focus)){result=DFB_FAILURE;break;}
    } while(session&&!stopping);
#ifdef ALVIDAA_NATIVE_UI
    if(!native_settings_ownership(true)||!alvidaa_ui_close(native_ui)){
        // Retain UI, adapter and model root. Forced process exit is NOT rollback;
        // persistent workflows remain disabled without supervisor recovery.
        report("settings-close-refused-forced-exit");_exit(126);
    }
    native_ui=nullptr;native_settings_adapter=nullptr;
    settings_owner.reset();settings_rpc.reset();
    source_home_armed=false;source_supervisor=nullptr;source_rpc=nullptr;
    source_owner.reset();source_model.reset();source_rpc_owner.reset();
#endif
    application->finish();phase=UNREGISTERING;report("shutdown-starting");alarm(5);
    publish_callback_model(nullptr);
    model_service=nullptr;service_owner.reset();
    report("unregister-requested");
    int unregistered=load_symbol<int(*)(void*,const std::string&)>("_ZN2hs9apmclient16AppManagerClient13unRegisterAppERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEE")(client,name);
    report_result("unregister-returned",unregistered);
    if(unregistered){report("unregister-failed");result=DFB_FAILURE;}
#ifdef ALVIDAA_NATIVE_UI
    if(plex_trial&&(!plex_finish_requested||!plex_finish_delivered||stopping))result=DFB_FAILURE;
    if(source_trial&&(!source_trial_state.completed||!source_trial_state.finish_delivered||stopping))result=DFB_FAILURE;
    if(journey_trial&&(journey_state.failed||!journey_state.finish_requested||!journey_state.finish_delivered||stopping))result=DFB_FAILURE;
#endif
    report("replacement-exit");_exit(result==DFB_OK?0:126);
}
#endif
