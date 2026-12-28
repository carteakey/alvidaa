// SPDX-License-Identifier: MIT
// P1015 model transport. Caller owns launcher admission and local graphics release.
#ifndef ALVIDAA_NATIVE_MODEL_SERVICE_HPP
#define ALVIDAA_NATIVE_MODEL_SERVICE_HPP
#include "native_model_check.hpp"
#include "native_model_borrowed_root.hpp"
#include "native_settings.hpp"
#include "native_browser_profile.hpp"
#include "native_source_contract.hpp"
#include <deque>
#include <functional>
#include <limits>
#include <sstream>
#include <fcntl.h>
#include <sys/stat.h>

// The root controller pins and opens this exact vendor profile. Passing a
// read-only descriptor avoids granting UID311 the browser's unrelated groups.
inline std::string native_plex_profile(int fd) {
    struct stat st={};int flags=fcntl(fd,F_GETFL);
    if(flags<0||(flags&O_ACCMODE)!=O_RDONLY||fstat(fd,&st)||!S_ISREG(st.st_mode)||
       (st.st_mode&0222)||st.st_size<=0||st.st_size>10240)return {};
    std::string value(size_t(st.st_size),'\0');size_t offset=0;
    while(offset<value.size()){
        ssize_t n=pread(fd,&value[offset],value.size()-offset,off_t(offset));
        if(n<=0)return {};
        offset+=size_t(n);
    }
    struct stat after={};
    if(fstat(fd,&after)||st.st_size!=after.st_size||st.st_mtime!=after.st_mtime||st.st_mode!=after.st_mode)return {};
    return value;
}

class NativeSettingsRpc;
namespace native_source { class Rpc; }
class NativeModelService {
    friend class NativeSettingsRpc;
    friend class native_source::Rpc;
    // One gate for UI, settings and borrowed source calls. Callbacks never take it.
    std::shared_ptr<NativeModelBorrowedRoot> borrowed_root_{new NativeModelBorrowedRoot(
        std::make_shared<std::recursive_mutex>())};
    std::recursive_mutex& rpc_mutex_=*borrowed_root_->gate;
    std::shared_ptr<NativeModelBorrowedRoot> borrow_root() {
        std::lock_guard<std::recursive_mutex> lock(rpc_mutex_);
        if(!healthy())return borrowed_root_;
        auto& abi=borrowed_root_->abi;
        abi.root=root_;abi.family=symbols_.family;abi.type=symbols_.get_object_type;
        abi.connect=symbols_.connect_lo;abi.disconnect=symbols_.disconnect_lo;
        abi.connect_ki=symbols_.connect_ki;abi.disconnect_ki=symbols_.disconnect_ki;
        abi.get=symbols_.get_string;abi.integer=symbols_.get_int;
        abi.invoke=symbols_.invoke_action_lo;abi.invoke_ki=symbols_.invoke_action_ki;
        abi.size=symbols_.get_vstr_size;abi.vector=symbols_.get_vstr_vector;
        abi.rtti_observer=symbols_.rtti_observer;
        abi.rtti_observer_string=symbols_.rtti_observer_string;
        abi.rtti_observer_action=symbols_.rtti_observer_action;
        return borrowed_root_;
    }
    struct Event { unsigned kind, revision, request; int code; std::string value; };
    std::mutex mutex_;
    std::deque<Event> events_;
    unsigned revision_=0;
    bool invalid_=false;
    const native_browser::Registry profiles_;
    const native_browser::Profile* browser_=nullptr;
    unsigned selected_generation_=0;
    uint64_t gesture_sequence_=0;
    unsigned current_revision_=0,status_revision_=0,launch_revision_=0,exit_revision_=0;
    unsigned launch_request_=0,exit_request_=0;
    std::deque<Event> browser_results_;
    std::string route_fields(bool generation=false) {
        if(!browser_)return {};
        return generation?native_browser::identity(*browser_,selected_generation_):",\"route\":"+quote(browser_->route());
    }
    // Diagnostic only: fixed op/reason literals, never profile, URL, config or session values.
    bool refuse(const char* op,const char* reason,unsigned generation) {
        dprintf(3,"{\"stage\":\"native-model-refused\",\"op\":\"%s\",\"reason\":\"%s\",\"generation\":%u}\n",op,reason,generation);
        return false;
    }
    // Command-level refusal reason for the replacement process; null means the service handler returned false.
    const char* command_refusal_=nullptr;
    bool browser_policy(unsigned generation,unsigned revision,native_browser::Policy* sampled=nullptr) {
        if(!browser_)return true;
        native_browser::Policy evidence;
        try {evidence=browser_->sample(generation,revision);}catch(...){return false;}
        if(sampled)*sampled=evidence;
        return native_browser::allows(*browser_,evidence,generation,revision);
    }
    bool browser_state(bool returning,const std::string& current,const std::string& status) {
        if(!browser_)return true;
        const unsigned barrier=returning?exit_revision_:launch_revision_;
        const unsigned request=returning?exit_request_:launch_request_;
        bool ack=false;
        for(const auto& event:browser_results_)if(event.request==request){
            if(event.kind==3||event.code!=0)return false;
            if(event.kind==2&&event.revision>barrier)ack=true;
        }
        return ack&&current_revision_>barrier&&status_revision_>barrier&&
            native_browser::pair(current,"sessionId",std::to_string(returning?exit_timestamp_:launch_timestamp_),"sourceName",returning?"None":"browser")&&
            native_browser::pair(status,"appId",browser_->appId,"appStatus",returning?"stopped":"started");
    }
    void enqueue(unsigned kind,const std::string& value,unsigned request=0,int code=0) {
        std::lock_guard<std::mutex> lock(mutex_);
        if(value.size()>1024||events_.size()>=32||revision_==std::numeric_limits<unsigned>::max()) {invalid_=true;borrowed_root_->invalid=true;return;}
        events_.push_back({kind,++revision_,request,code,value});
        if(kind==0)current_revision_=revision_;
        if(kind==1)status_revision_=revision_;
        if(browser_&&kind>=2){
            if(browser_results_.size()>=32){invalid_=true;borrowed_root_->invalid=true;return;}
            browser_results_.push_back(events_.back());
        }
    }
    struct StringObserver final : native_model_abi::StringSink {
        NativeModelService& owner;unsigned kind;
        native_model_abi::DualObserverString dual;
        StringObserver(NativeModelService& o,unsigned k):owner(o),kind(k),dual(*this){}
        void on_invalidated() override {owner.invalidate();}
        void on_changed(const std::string& value) override {owner.enqueue(kind,value);}
    } current_observer_,status_observer_;
    struct ActionObserver final : native_model_abi::ActionSink {
        NativeModelService& owner;
        native_model_abi::DualObserverAction dual;
        explicit ActionObserver(NativeModelService& o):owner(o),dual(*this){}
        void on_invalidated() override {owner.invalidate();}
        void on_result(unsigned id,const std::vector<lomodelapi::Argument>& values) override {
            // Do not interpret unknown action-return arguments as acceptance.
            if(values.size()>32){owner.invalidate();return;}
            owner.enqueue(2,"",id,int(values.size()));
        }
        void on_error(unsigned id,int code) override {owner.enqueue(3,"",id,code);}
    } action_observer_;
    native_model_abi::ModelSymbols symbols_;
    void* root_=nullptr;void* current_=nullptr;void* status_=nullptr;void* action_=nullptr;
    int (*type_)(void*,const std::string&)=nullptr;
    void (*get_)(void*,std::string&)=nullptr;
    int (*integer_)(void*)=nullptr;
    unsigned submitted_generation_=0, snapshot_generation_=0, snapshot_revision_=0;
    std::string snapshot_current_,snapshot_status_;
    const std::string profile_;
    std::function<int(const std::string&)> app_reply_;
    std::function<bool()> idle_apps_;
    std::function<bool()> trial_launch_owned_;
    unsigned reply_sequence_=0;
    bool reply_snapshot_=false,exit_snapshot_=false,exit_submitted_=false,return_snapshot_=false,self_return_snapshot_=false,returned_=false;
    uint64_t launch_timestamp_=0,exit_timestamp_=0;
    std::string exit_last_,exit_input_;
    std::function<void(unsigned,const std::string&,const std::string&)> exit_profile_;
    struct AirPlayLaunch { bool active=false; std::string from,sessionid; };
    AirPlayLaunch airplay_;
    void* share_stop_=nullptr;uint64_t share_timestamp_=0;
    static const char* share_stop_key(){return "kilby.sl2.action.miracast.stop";}
    static bool share_source(const std::string& current) {
        return current.find("\"sourceName\":\"miracast\"")!=std::string::npos;
    }
    static uint64_t wall_ms() {
        timespec t={};if(clock_gettime(CLOCK_REALTIME,&t))return 0;
        return uint64_t(t.tv_sec)*1000+uint64_t(t.tv_nsec)/1000000;
    }
    static const char* current_key(){return "kilby.sl2.str.source.app.current";}
    static const char* status_key(){return "kilby.sl2.str.source.app.status";}
    static const char* action_key(){return "kilby.sl2.action.source.switch";}
    bool attach(const char* key,int expected,lomodelapi::Observer* lo_obs,kimodelapi::Observer* ki_obs,void*& access) {
        if(!symbols_.valid_core()||type_(root_,key)!=expected||
           symbols_.connect_observer(root_,key,lo_obs,ki_obs,access)<0||!access)return false;
        return (*reinterpret_cast<const std::ptrdiff_t* const*>(access))[-2]==0;
    }
    bool attach_none(const char* key,int expected,void*& access) {
        return attach(key,expected,nullptr,nullptr,access);
    }
    void disconnect_none(const char* key,void* access) {
        if(access)symbols_.disconnect_observer(root_,key,nullptr,nullptr,access);
    }
    bool integer(const char* key,int& value) {
        void* access=nullptr;
        bool ok=attach_none(key,1,access);
        if(ok)value=integer_(access);
        disconnect_none(key,access);
        return ok;
    }
    void invalidate(){std::lock_guard<std::mutex> lock(mutex_);invalid_=true;borrowed_root_->invalid=true;}
    static std::string hex(const std::string& value) {
        static const char digits[]="0123456789abcdef";std::string out;
        for(unsigned char c:value){out+=digits[c>>4];out+=digits[c&15];}return out;
    }
    static std::string quote(const std::string& value) {
        const char digits[]="0123456789abcdef";std::string out="\"";
        for(unsigned char c:value){
            if(c=='\"'||c=='\\'){out+='\\';out+=char(c);}
            else if(c<32){out+="\\u00";out+=digits[c>>4];out+=digits[c&15];}
            else out+=char(c);
        }
        return out+'\"';
    }
public:
    NativeModelService(const NativeModelService&)=delete;
    NativeModelService& operator=(const NativeModelService&)=delete;
    explicit NativeModelService(void* server,const std::string& profile="",native_browser::Registry profiles=native_browser::Registry()):profiles_(std::move(profiles)),current_observer_(*this,0),status_observer_(*this,1),action_observer_(*this),profile_(profile) {
        if(!dlopen("/usr/local/lib/libmodel-rpc-client.so",RTLD_NOW|RTLD_GLOBAL))return;
        const auto preferred=native_model_abi::parse_model_preference(std::getenv("ALVIDAA_MODEL_RPC"));
        symbols_=native_model_abi::resolve_model(native_model_abi::default_resolve,nullptr,preferred);
        if(!symbols_.valid_core())return;
        type_=symbols_.get_object_type;
        get_=symbols_.get_string;
        integer_=symbols_.get_int;
        if(!action_observer_.dual.verify_rtti(symbols_.family,symbols_.rtti_observer,symbols_.rtti_observer_action))return;
        if(symbols_.rtti_observer_string&&!current_observer_.dual.verify_rtti(symbols_.family,symbols_.rtti_observer,symbols_.rtti_observer_string))return;
        root_=symbols_.create_root(server);
        if(!root_)return;
        dprintf(3,"{\"stage\":\"model-rpc-family\",\"family\":\"%s\"}\n",symbols_.family_name);
        if(!attach(current_key(),2,&current_observer_.dual.lo,&current_observer_.dual.ki,current_)||
           !attach(status_key(),2,&status_observer_.dual.lo,&status_observer_.dual.ki,status_)||
           !attach(action_key(),5,&action_observer_.dual.lo,&action_observer_.dual.ki,action_))invalidate();
    }
    ~NativeModelService(){
        borrowed_root_->request_revocation(); // Before waiting for pre-admission reads.
        std::lock_guard<std::recursive_mutex> rpc_lock(rpc_mutex_);
        borrowed_root_->revoke(); // Drain/retire borrowers before destroying the sole root.
        if(!root_)return;
        if(share_stop_)symbols_.disconnect_observer(root_,share_stop_key(),&action_observer_.dual.lo,&action_observer_.dual.ki,share_stop_);
        if(action_)symbols_.disconnect_observer(root_,action_key(),&action_observer_.dual.lo,&action_observer_.dual.ki,action_);
        if(status_)symbols_.disconnect_observer(root_,status_key(),&status_observer_.dual.lo,&status_observer_.dual.ki,status_);
        if(current_)symbols_.disconnect_observer(root_,current_key(),&current_observer_.dual.lo,&current_observer_.dual.ki,current_);
        symbols_.destroy_root(root_);
    }
    // Plex (42), a registered profile, or a catalog browser app ID. Catalog apps
    // are admitted by the root broker, which owns the AllAppsData/config reads.
    bool allows_route(const std::string& route) const {return profiles_.allows(route)||native_browser::launch_app_id(route);}
    bool set_airplay_launch(const std::string& from,const std::string& sessionid) {
        std::lock_guard<std::recursive_mutex> rpc_lock(rpc_mutex_);
        if(!native_browser::valid_airplay_from(from))return false;
        if((from=="AirPlayApp"||from=="SwitchInput")&&!native_browser::valid_airplay_session_id(sessionid))return false;
        if(!sessionid.empty()&&!native_browser::valid_airplay_session_id(sessionid))return false;
        airplay_.active=true;airplay_.from=from;airplay_.sessionid=sessionid;
        return true;
    }
    void clear_airplay_launch() {
        std::lock_guard<std::recursive_mutex> rpc_lock(rpc_mutex_);
        airplay_=AirPlayLaunch();
    }
    std::string ui_route(const std::string& id) const {
        const std::string route=profiles_.ui_route(id);
        return route.empty()&&native_browser::launch_app_id(id)?id:route;
    }
    // Entry consumes a current owned UI gate token: physical selection, or the
    // separately explicit finite app-trial test input. Broker model commands
    // cannot create/change a selection.
    template<class Session> bool select_owned(Session& session,const std::string& route,
                                              unsigned generation,uint64_t gesture,bool owned,uint64_t now) {
        std::lock_guard<std::recursive_mutex> rpc_lock(rpc_mutex_);
        if(!owned)return refuse("select","not-owned",generation);
        if(!gesture)return refuse("select","gesture-zero",generation);
        if(gesture<=gesture_sequence_)return refuse("select","gesture-replayed",generation);
        if(generation!=session.generation())return refuse("select","generation",generation);
        if(session.state()!=Session::Drawing)return refuse("select","state",generation);
        if(!allows_route(route))return refuse("select","route",generation);
        if(!healthy())return refuse("select","unhealthy",generation);
        // Stock bar: any later launcher generation once the previous app (if any)
        // returned; input round trips consume generations. Admission re-proves idle.
        if(submitted_generation_&&!returned_)return refuse("select","previous-not-returned",generation);
        if(submitted_generation_&&generation<=submitted_generation_)return refuse("select","generation-not-newer",generation);
        {std::lock_guard<std::mutex> lock(mutex_);
         if(invalid_)return refuse("select","invalid",generation);
         if(!events_.empty())return refuse("select","events-pending",generation);
         browser_=profiles_.find(route);selected_generation_=generation;gesture_sequence_=gesture;
         browser_results_.clear();}
        session.select(route,now);
        return session.state()==Session::Preparing&&session.selection()==route;
    }
    // APM callback envelope only, NOT an assertion of source ownership. The
    // broker still validates callback sender, app/session identity and stop route.
    std::string callback_identity() {
        std::lock_guard<std::mutex> lock(mutex_);return route_fields(true);
    }
    bool healthy(){std::lock_guard<std::mutex> lock(mutex_);return root_&&current_&&status_&&action_&&!invalid_;}
    // Used by the one-shot stock browser launcher after HisenseUI has resumed.
    bool stock_browser_started(uint64_t timestamp) {
        std::lock_guard<std::recursive_mutex> rpc_lock(rpc_mutex_);
        if(!healthy())return false;
        std::string current,status;get_(current_,current);get_(status_,status);
        return native_browser::pair(current,"sessionId",std::to_string(timestamp),"sourceName","browser")&&
            native_browser::pair(status,"appId","16","appStatus","started");
    }
    // P1015 SDK source vectors, verified by the bounded read-only device query.
    // This supplies display metadata only; callers still need fresh action policy.
    bool source_inputs(std::string& json) {
        std::lock_guard<std::recursive_mutex> rpc_lock(rpc_mutex_);
        if(!healthy())return false;
        auto string_value=[&](const char* key,std::string& value){
            void* access=nullptr;bool ok=attach_none(key,2,access);
            if(ok)get_(access,value);
            disconnect_none(key,access);
            return ok&&value.size()<=512;
        };
        auto vector_value=[&](const char* key,std::vector<std::string>& values){
            if(!symbols_.get_vstr_size||!symbols_.get_vstr_vector)return false;
            void* access=nullptr;bool ok=attach_none(key,4,access);int size=-1;
            if(ok){
                symbols_.get_vstr_size(access,size);
                ok=size>=0&&size<=128;
                if(ok)symbols_.get_vstr_vector(access,values);
            }
            disconnect_none(key,access);
            if(!ok||values.size()>128)return false;
            for(const auto& value:values)if(value.size()>240)return false;
            return true;
        };
        std::vector<std::string> inputs,names;int parental=0,hotel=0;std::string parental_sources,hotel_sources;
        if(!vector_value("kilby.sl2.vstr.source.input.name",inputs)||inputs.size()%4||
           !vector_value("kilby.sl2.cec.input.names",names)||
           !integer("kilby.sl2.i32.parental.lock.switch.mode",parental)||
           !integer("kilby.sl2.i32.hotelmode.hotel.mode",hotel)||
           !string_value("kilby.sl2.str.parental.lock.inputSource",parental_sources)||
           !string_value("kilby.sl2.str.hotelmode.source.lock",hotel_sources))return false;
        auto upper=[](std::string text){for(char& c:text)if(c>='a'&&c<='z')c-=32;return text;};
        auto contains=[&](const std::string& list,const std::string& id){return (","+upper(list)+",").find(","+id+",")!=std::string::npos;};
        std::string out="[";
        for(size_t i=0;i<inputs.size();i+=4){
            const std::string id=upper(inputs[i]);
            if(id.empty()||id.size()>32||id.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")!=std::string::npos)return false;
            std::string name=inputs[i+2].empty()?(id=="AVS"?"AV":id):inputs[i+2],device;
            for(const auto& entry:names){const auto dash=entry.find('-');if(dash!=std::string::npos&&upper(std::string(entry.data(),dash))==id){device=std::string(entry.data()+dash+1,entry.size()-dash-1);break;}}
            const bool locked=(parental!=0&&contains(parental_sources,id))||(hotel!=0&&contains(hotel_sources,id));
            if(i)out+=',';
            out+="{\"id\":"+quote(id)+",\"name\":"+quote(name)+",\"deviceName\":"+quote(device)+",\"connected\":"+(inputs[i+1]=="2"?"true":"false")+",\"locked\":"+(locked?"true":"false")+"}";
        }
        // Offered only where the firmware exposes the Miracast receiver, so
        // other models keep their current input list.
        if(type_(root_,"kilby.sl2.i32.miracast.status")==1&&type_(root_,share_stop_key())==5){
            if(!inputs.empty())out+=',';
            out+="{\"id\":"+quote(native_browser::screen_share_id())+",\"name\":\"Screen Sharing\",\"deviceName\":\"\",\"connected\":false,\"locked\":false}";
        }
        out+=']';if(!healthy())return false;json=std::move(out);return true;
    }
    // Screen Sharing (Miracast). The receiver lives in tvmain; the UI only starts
    // the source, reveals the video plane and stops it. Wi-Fi is down meanwhile.
    bool share_active() {
        std::lock_guard<std::recursive_mutex> rpc_lock(rpc_mutex_);
        if(!healthy())return false;
        std::string current;get_(current_,current);return share_source(current);
    }
    int share_status() {
        std::lock_guard<std::recursive_mutex> rpc_lock(rpc_mutex_);
        int value=-1;return healthy()&&integer("kilby.sl2.i32.miracast.status",value)?value:-1;
    }
    bool share_start(std::string& input) {
        std::lock_guard<std::recursive_mutex> rpc_lock(rpc_mutex_);
        if(!policy())return refuse("share","policy",0);
        if(idle_apps_&&!idle_apps_())return refuse("share","idle-apps",0);
        std::string last;
        if(!source_profile(last,input)||!native_source::physical(input))return refuse("share","input",0);
        std::string current;get_(current_,current);
        if(current.find("\"sourceName\":\"None\"")==std::string::npos)return refuse("share","source-busy",0);
        // Never start what cannot be stopped.
        if(!share_stop_&&!attach(share_stop_key(),5,&action_observer_.dual.lo,&action_observer_.dual.ki,share_stop_))return refuse("share","stop-action",0);
        timespec up={};const uint64_t now=wall_ms();
        if(!now||clock_gettime(CLOCK_BOOTTIME,&up))return refuse("share","clock",0);
        share_timestamp_=now;unsigned request=0;
        symbols_.invoke_action(action_,request,{{0,std::to_string(now)},{1,"4"},
            {2,native_browser::screen_share_payload(uint64_t(up.tv_sec)*1000+uint64_t(up.tv_nsec)/1000000)}});
        return true;
    }
    bool share_stop() {
        std::lock_guard<std::recursive_mutex> rpc_lock(rpc_mutex_);
        if(!healthy())return false;
        if(!share_stop_&&!attach(share_stop_key(),5,&action_observer_.dual.lo,&action_observer_.dual.ki,share_stop_))return false;
        unsigned request=0;symbols_.invoke_action(share_stop_,request,{{0,"3"}});return true;
    }
    // No policy() here: the network is still down just after a stop.
    bool share_restore(const std::string& input) {
        std::lock_guard<std::recursive_mutex> rpc_lock(rpc_mutex_);
        std::string target=input,last;
        if(!healthy()||(target.empty()&&!source_profile(last,target))||!native_source::physical(target))return false;
        uint64_t now=wall_ms();if(now<=share_timestamp_)now=share_timestamp_+1;
        share_timestamp_=now;unsigned request=0;
        symbols_.invoke_action(action_,request,{{0,std::to_string(now)},{1,"9"},{2,target},{3,"1"},
            {4,"{\"ExitBy\":\"exitKey\",\"startAppFrom\":\"201\"}"}});
        return true;
    }
    // Read-only signal check for an active physical input. Matches stock
    // sdk.js::ja() (status == "2" in source.input.name) and also honors
    // kilby.sl2.i32.video.signal.status == 1 so live video is never covered.
    bool source_signal(const std::string& target_id,bool& has_signal,std::string& label) {
        std::lock_guard<std::recursive_mutex> rpc_lock(rpc_mutex_);
        if(!healthy()||target_id.empty()||!symbols_.get_vstr_size||!symbols_.get_vstr_vector)return false;
        std::vector<std::string> inputs;
        void* access=nullptr;bool ok=attach_none("kilby.sl2.vstr.source.input.name",4,access);int size=-1;
        if(ok){
            symbols_.get_vstr_size(access,size);
            ok=size>=0&&size<=128;
            if(ok)symbols_.get_vstr_vector(access,inputs);
        }
        disconnect_none("kilby.sl2.vstr.source.input.name",access);
        if(!ok||inputs.size()>128||inputs.size()%4)return false;
        auto upper=[](std::string text){for(char& c:text)if(c>='a'&&c<='z')c-=32;return text;};
        const std::string needle=upper(target_id);
        for(size_t i=0;i<inputs.size();i+=4){
            if(inputs[i].size()>240||inputs[i+2].size()>240)return false;
            const std::string id=upper(inputs[i]);
            if(id!=needle)continue;
            const bool connected=inputs[i+1]=="2";
            int video_sig=0;
            const bool video_present=integer("kilby.sl2.i32.video.signal.status",video_sig)&&video_sig!=0;
            has_signal=connected||video_present;
            label=inputs[i+2].empty()?(id=="AVS"?"AV":id):inputs[i+2];
            return healthy();
        }
        return false;
    }
    bool source_profile(std::string& last,std::string& input) {
        std::lock_guard<std::recursive_mutex> rpc_lock(rpc_mutex_);
        if(!healthy())return false;
        const char* keys[]={"kilby.sl2.str.source.last.source","kilby.sl2.str.source.input.current"};
        std::string* values[]={&last,&input};
        for(unsigned i=0;i<2;++i){
            void* access=nullptr;bool ok=attach_none(keys[i],2,access);
            if(ok)get_(access,*values[i]);
            disconnect_none(keys[i],access);
            if(!ok||values[i]->size()>512)return false;
        }
        return healthy(); // Discovery only: this is not an atomic ownership snapshot.
    }
    bool setting(unsigned id,int& value,int& minimum,int& maximum) {
        std::lock_guard<std::recursive_mutex> rpc_lock(rpc_mutex_);
        if(!healthy()||id>=native_settings::count||!symbols_.get_min||!symbols_.get_max)return false;
        const char* key=native_settings::controls[id].key;void* access=nullptr;
        if(!attach_none(key,1,access))return false;
        value=integer_(access);
        minimum=symbols_.get_min(access);
        maximum=symbols_.get_max(access);
        disconnect_none(key,access);
        int checked=0;return healthy()&&native_settings::next(id,value,minimum,maximum,1,checked);
    }
    bool settings_values(std::string& json) {
        std::lock_guard<std::recursive_mutex> rpc_lock(rpc_mutex_);
        json="[";
        for(unsigned id=0;id<native_settings::count;++id){
            if(id)json+=",";
            int value=0,minimum=0,maximum=0;bool available=setting(id,value,minimum,maximum);
            json+="{\"id\":"+std::to_string(id)+",\"available\":"+(available?"true":"false");
            if(available)json+=",\"value\":"+std::to_string(value)+",\"minimum\":"+std::to_string(minimum)+",\"maximum\":"+std::to_string(maximum);
            json+="}";
        }
        json+="]";return healthy();
    }
    bool adjust_setting(unsigned id,int direction) {
        std::lock_guard<std::recursive_mutex> rpc_lock(rpc_mutex_);
        // Caller must also witness an owned physical UI gesture. There is no
        // generic model-key setter reachable from catalog/command metadata.
        int current=0,minimum=0,maximum=0,next=0;
        if(!policy()||!symbols_.set_int||!setting(id,current,minimum,maximum)||!native_settings::next(id,current,minimum,maximum,direction,next))return false;
        if(next==current)return true;
        const char* key=native_settings::controls[id].key;void* access=nullptr;
        if(!attach_none(key,1,access))return false;
        const int status=symbols_.set_int(access,next);
        disconnect_none(key,access);
        return status==0&&healthy(); // Send status only, never backend completion.
    }
    bool speak(const std::string& text) {
        std::lock_guard<std::recursive_mutex> rpc_lock(rpc_mutex_);
        // Respect the TV's existing accessibility choice; never force support or
        // menu speech on. The UI caller separately checks current ownership.
        if(!healthy()||text.empty()||text.size()>512)return false;
        int support=0,menu=0,focus=0;
        if(!integer("kilby.sl2.i32.app.setting.tts.support",support)||support!=1||
           !integer("kilby.sl2.i32.tts.menu.audio",menu)||menu!=1||
           !integer("kilby.sl2.i32.tts.focus.menu.audio",focus)||focus!=1)return false;
        const char* key="kilby.sl2.action.tts.start";void* access=nullptr;
        if(!attach_none(key,5,access))return false;
        std::vector<lomodelapi::Argument> args;args.emplace_back(0,text);unsigned request=0;
        symbols_.invoke_action(access,request,args);disconnect_none(key,access);
        return healthy(); // Submission only, not an audible-completion claim.
    }
    // Notify tvmain / APM (systemserver) that the replacement UI is up and has
    // presented its first frame. On cold boot, boot.sh stops stock hisenseUI before
    // its JS calls uiLoadFinish(1) (kilby.sl2.i32.system.gui.loop.finished = 1);
    // until ApmObserverUIFinished sees a non-zero value, systemserver's
    // KeyEventDispatcher::isKeyDiscard() discards DIKS_POWER (0xF00F).
    // Best-effort / idempotent: skips keys absent on a firmware (type != 1) and
    // skips writes for keys already non-zero. Sets *changed_mask bit 0 for
    // gui.loop.started and bit 1 for gui.loop.finished when written.
    bool notify_ui_ready(int* changed_mask=nullptr) {
        std::lock_guard<std::recursive_mutex> rpc_lock(rpc_mutex_);
        if(changed_mask)*changed_mask=0;
        if(!healthy()||!symbols_.set_int)return false;
        bool ok=true;
        int changed=0;
        const struct {const char* key;int bit;} keys[]={
            {"kilby.sl2.i32.system.gui.loop.started",1},
            {"kilby.sl2.i32.system.gui.loop.finished",2},
        };
        for(const auto& item:keys){
            if(type_(root_,item.key)!=1)continue; // Optional on firmware lacking this key.
            void* access=nullptr;
            if(!attach_none(item.key,1,access)){ok=false;continue;}
            if(integer_(access)==0){
                if(symbols_.set_int(access,1)==0)changed|=item.bit;
                else ok=false;
            }
            disconnect_none(item.key,access);
        }
        if(changed_mask)*changed_mask=changed;
        return ok&&healthy();
    }
    // Stock HisenseUI sets this while one of its overlays needs the remote, and
    // clears it again for a full-screen app. Returns the previous value, or -1.
    int set_overlay_visible(int value) {
        std::lock_guard<std::recursive_mutex> rpc_lock(rpc_mutex_);
        const char* key="kilby.sl2.messages.ui.visible";
        if(!healthy()||!symbols_.set_int||type_(root_,key)!=1)return -1;
        void* access=nullptr;
        if(!attach_none(key,1,access))return -1;
        const int previous=integer_(access);
        // A leftover 1 would make the write a no-op. Produce a real transition.
        bool ok=!(value && previous) || symbols_.set_int(access,0)==0;
        ok=symbols_.set_int(access,value)==0 && ok;
        disconnect_none(key,access);
        return ok && previous>=0?previous:-1;
    }
    bool policy() {
        std::lock_guard<std::recursive_mutex> rpc_lock(rpc_mutex_);
        // Conservative subset: no PIN/consent/timeshift overrides. Not a claim
        // that every stock UI interceptor has been qualified.
        const struct {const char* key;int value;} checks[]={
            {"kilby.sl2.i32.basic.settings.eula.dpp.general",1},
            {"kilby.sl2.i32.basic.settings.eula.dpp.eula",1},
            {"kilby.sl2.i32.parental.lock.switch.mode",0},
            {"kilby.sl2.i32.local.network.available",1},
            {"kilby.sl2.i32.hotelmode.hotel.mode",0}
        };
        if(!healthy())return false;
        for(const auto& check:checks){int value=-1;if(!integer(check.key,value)||value!=check.value)return false;}
        const char* optional_zero[]={
            "kilby.sl2.hdr.player.state",
            "kilby.sl2.hdr.recorder.permanent.expand",
            "kilby.sl2.vint.tvservice.askRelease"
        };
        for(const char* key:optional_zero){
            if(type_(root_,key)!=0){int value=-1;if(!integer(key,value)||value!=0)return false;}
        }
        return healthy();
    }
    void set_idle_apps(std::function<bool()> query){idle_apps_=std::move(query);}
    // Optional additional restriction for the finite Plex trial, never authority.
    void restrict_trial_launch(std::function<bool()> owned){trial_launch_owned_=std::move(owned);}
    void set_app_reply(std::function<int(const std::string&)> send){app_reply_=std::move(send);}
    void set_exit_profile(std::function<void(unsigned,const std::string&,const std::string&)> send){exit_profile_=std::move(send);}
    // app: the non-profile selection. Catalog apps receive their profile with
    // the launch command, so "provided" means the root broker supplies it.
    bool snapshot(unsigned generation,bool check_policy=true,const std::string& app="42",bool check_idle=false) {
        std::lock_guard<std::recursive_mutex> rpc_lock(rpc_mutex_);
        reply_snapshot_=false;exit_snapshot_=false;return_snapshot_=false;self_return_snapshot_=false;
        if(!healthy())return false;
        unsigned before;{std::lock_guard<std::mutex> lock(mutex_);before=revision_;}
        std::string current,status;get_(current_,current);get_(status_,status);
        if(current.size()+status.size()>1024)return false;
        bool allowed=(check_policy||browser_)&&policy();
        native_browser::Policy evidence;
        if(browser_)allowed=browser_policy(generation,before,&evidence)&&allowed;
        bool idle=(check_policy||check_idle)&&idle_apps_&&idle_apps_();unsigned barrier;
        {std::lock_guard<std::mutex> lock(mutex_);
         if(invalid_||revision_!=before)return false;
         barrier=revision_;snapshot_generation_=generation;snapshot_revision_=barrier;
         snapshot_current_=current;snapshot_status_=status;}
        std::string extra=route_fields();
        if(browser_)extra+=native_browser::policy_receipt(*browser_,evidence,generation,barrier);
        const bool provided=browser_||(app=="42"?!profile_.empty()&&profile_.size()<=10240:
            native_browser::is_airplay_route(app)?(airplay_.active||(submitted_generation_&&!returned_&&generation==submitted_generation_)):
            native_browser::launch_app_id(app));
        return dprintf(3,"{\"stage\":\"native-model-snapshot\",\"generation\":%u,\"revision\":%u,\"policy\":%s,\"profileProvided\":%s,\"idleAppsStopped\":%s,\"currentHex\":\"%s\",\"statusHex\":\"%s\"%s}\n",generation,barrier,allowed?"true":"false",provided?"true":"false",idle?"true":"false",hex(current).c_str(),hex(status).c_str(),extra.c_str())>=0;
    }
    // catalog==nullptr: Plex with the pinned FD7 profile, or a registered profile.
    // native: a native family (finding 142), never together with catalog/profile.
    // airplay: AirPlayBridge launch triggered by incoming AirPlay APM event.
    bool launch(unsigned generation,uint64_t timestamp,const native_browser::CatalogLaunch* catalog=nullptr,
                const native_browser::NativeLaunch* native=nullptr,const AirPlayLaunch* airplay=nullptr) {
        std::lock_guard<std::recursive_mutex> rpc_lock(rpc_mutex_);
        if(!browser_&&!catalog&&!native&&!airplay&&profile_.empty())return refuse("launch","profile-empty",generation);
        if(!browser_&&!catalog&&!native&&!airplay&&profile_.size()>10240)return refuse("launch","profile-size",generation);
        if(browser_&&catalog)return refuse("launch","browser-and-catalog",generation);
        if(native&&(browser_||catalog||airplay||!native->family))return refuse("launch","native-and-browser",generation);
        if(airplay&&(browser_||catalog||native||!airplay->active))return refuse("launch","airplay-invalid",generation);
        if(!generation)return refuse("launch","generation-zero",generation);
        if(generation<=submitted_generation_)return refuse("launch","generation",generation);
        if(!timestamp)return refuse("launch","timestamp-zero",generation);
        if(timestamp>9007199254740991ULL)return refuse("launch","timestamp-range",generation);
        if(!policy())return refuse("launch","policy",generation);
        if(submitted_generation_&&!returned_)return refuse("launch","previous-not-returned",generation);
        if(submitted_generation_&&timestamp<=exit_timestamp_)return refuse("launch","timestamp",generation);
        if(browser_&&!browser_policy(generation,snapshot_revision_))return refuse("launch","browser-policy",generation);
        // Re-read immediately before submission; a prior admission does not
        // authorize replacing an app/source that changed during local release.
        if(snapshot_generation_!=generation)return refuse("launch","snapshot-generation",generation);
        if(idle_apps_&&!idle_apps_())return refuse("launch","idle-apps",generation);
        std::string current,status;get_(current_,current);get_(status_,status);
        {const char* changed=nullptr;
         {std::lock_guard<std::mutex> lock(mutex_);
          if(invalid_)changed="invalid";
          else if(revision_!=snapshot_revision_)changed="revision-changed";
          else if(current!=snapshot_current_)changed="current-changed";
          else if(status!=snapshot_status_)changed="status-changed";}
         if(changed)return refuse("launch",changed,generation);}
        timespec uptime={};if(clock_gettime(CLOCK_BOOTTIME,&uptime))return refuse("launch","clock",generation);
        const uint64_t starttime=uint64_t(uptime.tv_sec)*1000+uint64_t(uptime.tv_nsec)/1000000;
        // pid is the stock protocol's caller identifier, not a request to open
        // app 206 or /Launcher. GUI-independent acceptance remains to be tested.
        int reason=4;
        std::string payload=catalog?native_browser::launch_payload(catalog->appId,catalog->url,catalog->type,catalog->resolution,catalog->appConfigs,catalog->isGameApp,timestamp,starttime):
            native_browser::launch_payload("42","https://app.plex.tv/tv-vidaa","store","720P",profile_,false,timestamp,starttime);
        if(browser_)payload=native_browser::payload(*browser_,timestamp,starttime);
        if(native)payload=native_browser::native_launch_payload(*native->family,native->url,starttime);
        if(airplay)payload=native_browser::airplay_launch_payload(airplay->from,airplay->sessionid,starttime,reason);
        if(payload.empty())return refuse("launch","payload-empty",generation);
        std::vector<lomodelapi::Argument> args={{0,std::to_string(timestamp)},{1,std::to_string(reason)},{2,payload}};
        {std::lock_guard<std::mutex> lock(mutex_);launch_revision_=snapshot_revision_;browser_results_.clear();}
        // Policy/root reads above may block while ownership changes. Sample the
        // trial's owner and resource floor immediately before the action call.
        if(trial_launch_owned_){
            get_(current_,current);get_(status_,status);
            if(!trial_launch_owned_())return refuse("launch","trial-owner",generation);
            // No blocking vendor reads after final ownership/resource admission.
            const char* changed=nullptr;
            {std::lock_guard<std::mutex> lock(mutex_);
             if(invalid_)changed="final-invalid";
             else if(revision_!=snapshot_revision_)changed="final-revision-changed";
             else if(current!=snapshot_current_)changed="final-current-changed";
             else if(status!=snapshot_status_)changed="final-status-changed";}
            if(changed)return refuse("launch",changed,generation);
        }
        submitted_generation_=generation;launch_timestamp_=timestamp;
        reply_sequence_=0;reply_snapshot_=exit_snapshot_=exit_submitted_=return_snapshot_=self_return_snapshot_=returned_=false;
        exit_last_.clear();exit_input_.clear();unsigned request=0;
        symbols_.invoke_action(action_,request,args);launch_request_=request;
        if(airplay)airplay_=AirPlayLaunch();
        return dprintf(3,"{\"stage\":\"native-model-submitted\",\"generation\":%u,\"request\":%u%s}\n",generation,request,route_fields().c_str())>=0;
    }
    bool exit_to_input(unsigned generation,uint64_t timestamp) {
        std::lock_guard<std::recursive_mutex> rpc_lock(rpc_mutex_);
        if(!exit_snapshot_)return refuse("exit","exit-snapshot-missing",generation);
        if(exit_submitted_)return refuse("exit","exit-already-submitted",generation);
        if(generation!=submitted_generation_)return refuse("exit","submitted-generation",generation);
        if(generation!=snapshot_generation_)return refuse("exit","snapshot-generation",generation);
        if(timestamp<=launch_timestamp_)return refuse("exit","timestamp",generation);
        if(timestamp>9007199254740991ULL)return refuse("exit","timestamp-range",generation);
        if(!policy())return refuse("exit","policy",generation);
        if(browser_&&!browser_policy(generation,snapshot_revision_))return refuse("exit","browser-policy",generation);
        std::string last,input,current,status;
        if(!source_profile(last,input))return refuse("exit","source-profile",generation);
        if(last!=exit_last_)return refuse("exit","last-source-changed",generation);
        if(input!=exit_input_)return refuse("exit","input-changed",generation);
        if(!native_source::physical(input))return refuse("exit","input-not-physical",generation);
        get_(current_,current);get_(status_,status);
        {const char* changed=nullptr;
         {std::lock_guard<std::mutex> lock(mutex_);
          if(invalid_)changed="invalid";
          else if(revision_!=snapshot_revision_)changed="revision-changed";
          else if(current!=snapshot_current_)changed="current-changed";
          else if(status!=snapshot_status_)changed="status-changed";}
         if(changed)return refuse("exit",changed,generation);}
        if(browser_){
            if(!browser_->returnQualified)return refuse("exit","return-unqualified",generation);
            if(last!=browser_->returnLast||input!=browser_->returnInput)return refuse("exit","return-profile-mismatch",generation);
            std::lock_guard<std::mutex> lock(mutex_);if(!browser_state(false,current,status))return refuse("exit","browser-state",generation);
        }
        // Installed normal-Exit path for the qualified last-source profile.
        // This selects the current physical input (any P1015 input), never launcher/app 206.
        std::vector<lomodelapi::Argument> args={{0,std::to_string(timestamp)},{1,"9"},{2,input},{3,"1"},
            {4,"{\"ExitBy\":\"exitKey\",\"startAppFrom\":\"201\"}"}};
        exit_submitted_=true;exit_snapshot_=false;self_return_snapshot_=false;exit_timestamp_=timestamp;exit_revision_=snapshot_revision_;unsigned request=0;symbols_.invoke_action(action_,request,args);exit_request_=request;
        return dprintf(3,"{\"stage\":\"native-exit-submitted\",\"generation\":%u,\"request\":%u%s}\n",generation,request,route_fields().c_str())>=0;
    }
    bool app_reply(unsigned generation,uint64_t sequence,const std::string& encoded) {
        std::lock_guard<std::recursive_mutex> rpc_lock(rpc_mutex_);
        if(exit_submitted_||!app_reply_||!reply_snapshot_||!healthy()||generation!=submitted_generation_||
           generation!=snapshot_generation_||sequence!=reply_sequence_+1||sequence>16||
           encoded.empty()||encoded.size()>8192||encoded.size()%2)return false;
        if(browser_&&!browser_policy(generation,snapshot_revision_))return false;
        std::string payload;
        auto digit=[](char c)->int{return c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:-1;};
        for(size_t i=0;i<encoded.size();i+=2){
            int a=digit(encoded[i]),b=digit(encoded[i+1]);if(a<0||b<0)return false;
            unsigned char c=unsigned(a*16+b);if(c<32)return false;payload+=char(c);
        }
        if(payload.front()!='{'||payload.back()!='}')return false;
        if(browser_){try {if(!browser_->replyAllowed(payload,unsigned(sequence)))return false;}catch(...){return false;}}
        std::string current,status;get_(current_,current);get_(status_,status);
        {std::lock_guard<std::mutex> lock(mutex_);
         if(invalid_||revision_!=snapshot_revision_||current!=snapshot_current_||status!=snapshot_status_)return false;}
        if(browser_){std::lock_guard<std::mutex> lock(mutex_);if(!browser_state(false,current,status))return false;}
        reply_snapshot_=false;reply_sequence_=unsigned(sequence);
        int result=app_reply_(payload);
        return dprintf(3,"{\"stage\":\"native-app-replied\",\"generation\":%u,\"sequence\":%u,\"result\":%d%s}\n",generation,reply_sequence_,result,route_fields().c_str())>=0&&result==0;
    }
    template<class Session> bool command(Session& session,const std::string& line) {
        std::lock_guard<std::recursive_mutex> rpc_lock(rpc_mutex_);
        std::istringstream input(line);std::string op,word,extra;uint64_t generation=0,timestamp=0;
        command_refusal_=nullptr;
        auto deny=[&](const char* reason){command_refusal_=reason;return false;};
        input>>op;
        auto number=[&](uint64_t& value)->bool {
            if(!(input>>word)||word.empty())return false;
            for(char c:word){if(c<'0'||c>'9'||value>(UINT64_MAX-unsigned(c-'0'))/10)return false;value=value*10+unsigned(c-'0');}
            return true;
        };
        if(line.size()>(op=="model-launch"?native_browser::catalog_launch_line:8352u))return deny("length");
        if(!number(generation))return deny("parse");
        if(generation!=session.generation())return deny("generation");
        const std::string app=session.selection();
        if(op.compare(0,14,"model-profile-")==0){
            std::string route;
            if(!browser_)return deny("selection");
            if(!(input>>route))return deny("parse");
            if(route!=browser_->route()||route!=session.selection())return deny("selection");
            if(generation!=selected_generation_)return deny("generation");
            op="model-"+op.substr(14);
        }else if(browser_||(app!="42"&&!native_browser::is_airplay_route(app)&&!native_browser::launch_app_id(app)))return deny("selection");
        if(op=="model-snapshot"&&(session.state()==Session::Preparing||session.state()==Session::Baseline||session.state()==Session::Activating)&&!(input>>extra))return snapshot(unsigned(generation),session.state()==Session::Preparing,app);
        if(op=="model-launch"&&session.state()==Session::Launching&&number(timestamp)){
            if(browser_||app=="42"){
                if(input>>extra)return deny("fields");
                return launch(unsigned(generation),timestamp);
            }
            if(native_browser::is_airplay_route(app)){
                if(input>>extra)return deny("fields");
                if(!airplay_.active){
                    refuse("launch","airplay-fields",unsigned(generation));return deny("fields");
                }
                return launch(unsigned(generation),timestamp,nullptr,nullptr,&airplay_);
            }
            if(native_browser::native_family(app)){
                // model-launch G T URLHEX|- for the selected native family.
                std::string url;native_browser::NativeLaunch native;
                if(!(input>>url)||(input>>extra))return deny("fields");
                const char* why=nullptr;
                if(!native_browser::native_launch(app,url,native,&why)){
                    refuse("launch",why?why:"native-fields",unsigned(generation));return deny("fields");
                }
                return launch(unsigned(generation),timestamp,nullptr,&native);
            }
            // model-launch G T STORE URLHEX CONFIGHEX GAME for the selected catalog app.
            std::string store,url,config,game;native_browser::CatalogLaunch catalog;
            if(!(input>>store>>url>>config>>game)||(input>>extra))return deny("fields");
            const char* why=nullptr;
            if(!native_browser::catalog_launch(app,store,url,config,game,catalog,&why)){
                refuse("launch",why?why:"catalog-fields",unsigned(generation));return deny("fields");
            }
            return launch(unsigned(generation),timestamp,&catalog);
        }
        if(op=="model-app-snapshot"&&session.state()==Session::Native&&!(input>>extra)){
            bool ok=snapshot(unsigned(generation),false,app);reply_snapshot_=ok;return ok;
        }
        if(op=="model-app-reply"&&session.state()==Session::Native&&number(timestamp)&&(input>>word)&&!(input>>extra))return app_reply(unsigned(generation),timestamp,word);
        if(op=="model-exit-snapshot"&&session.state()==Session::Native&&!(input>>extra)){
            if(!exit_profile_||exit_submitted_||!source_profile(exit_last_,exit_input_))return false;
            exit_profile_(unsigned(generation),exit_last_,exit_input_);
            bool ok=snapshot(unsigned(generation),true,app);exit_snapshot_=ok;return ok;
        }
        if(op=="model-exit"&&session.state()==Session::Native&&number(timestamp)&&!(input>>extra))return exit_to_input(unsigned(generation),timestamp);
        if(op=="model-return-snapshot"&&session.state()==Session::Native&&exit_submitted_&&!returned_&&!(input>>extra)){
            bool ok=snapshot(unsigned(generation),false,app);return_snapshot_=ok;return ok;
        }
        if(op=="model-return"&&session.state()==Session::Native&&number(timestamp)&&!(input>>extra)){
            if(!return_snapshot_||returned_||!timestamp||timestamp>UINT32_MAX||generation!=snapshot_generation_||!healthy())return false;
            std::string current,status,last,physical;
            if(!source_profile(last,physical)||physical!=exit_input_)return false;
            get_(current_,current);get_(status_,status);
            {std::lock_guard<std::mutex> lock(mutex_);
             if(invalid_||revision_!=snapshot_revision_||current!=snapshot_current_||status!=snapshot_status_)return false;}
            if(browser_){
                if(timestamp!=snapshot_revision_||last!=exit_last_||!browser_policy(unsigned(generation),snapshot_revision_))return false;
                std::lock_guard<std::mutex> lock(mutex_);
                if(revision_!=snapshot_revision_||!browser_state(true,current,status))return false;
            }
            returned_=true;return_snapshot_=false;
            const uint64_t ret_seq=timestamp>session.return_sequence()?timestamp:session.return_sequence()+1;
            session.returned(unsigned(generation),browser_?browser_->route():app,ret_seq,true);return true;
        }
        if(op=="model-self-return-snapshot"&&session.state()==Session::Native&&!browser_&&!exit_submitted_&&!returned_&&generation==submitted_generation_&&!(input>>extra)){
            if(!healthy())return false;
            bool ok=snapshot(unsigned(generation),false,app,true);self_return_snapshot_=ok;
            if(!ok)return healthy()&&dprintf(3,"{\"stage\":\"native-self-return-retry\",\"generation\":%u}\n",unsigned(generation))>=0;
            return true;
        }
        if(op=="model-self-return"&&session.state()==Session::Native&&!browser_&&number(timestamp)&&!(input>>extra)){
            if(!self_return_snapshot_||exit_submitted_||returned_||!timestamp||timestamp>UINT32_MAX||
               generation!=submitted_generation_||generation!=snapshot_generation_||timestamp!=snapshot_revision_||!healthy())return false;
            std::string current,status;get_(current_,current);get_(status_,status);
            bool raced=false;
            {std::lock_guard<std::mutex> lock(mutex_);
             if(invalid_||current_revision_<=launch_revision_||status_revision_<=launch_revision_)return false;
             if(revision_!=snapshot_revision_||current!=snapshot_current_||status!=snapshot_status_)raced=true;}
            if(raced||(idle_apps_&&!idle_apps_())){
                self_return_snapshot_=false;
                return dprintf(3,"{\"stage\":\"native-self-return-retry\",\"generation\":%u}\n",unsigned(generation))>=0;
            }
            returned_=true;self_return_snapshot_=false;exit_timestamp_=launch_timestamp_;
            const uint64_t ret_seq=timestamp>session.return_sequence()?timestamp:session.return_sequence()+1;
            session.returned(unsigned(generation),app,ret_seq,true);return true;
        }
        return deny("state");
    }
    const char* command_refusal() const {return command_refusal_?command_refusal_:"service-false";}
    bool drain() {
        std::deque<Event> events;
        {std::lock_guard<std::mutex> lock(mutex_);if(invalid_)return false;events.swap(events_);}
        for(const auto& e:events)if(dprintf(3,"{\"stage\":\"native-model-event\",\"kind\":%u,\"revision\":%u,\"request\":%u,\"code\":%d,\"valueHex\":\"%s\"%s}\n",e.kind,e.revision,e.request,e.code,hex(e.value).c_str(),route_fields(true).c_str())<0)return false;
        return healthy();
    }
};
#endif
