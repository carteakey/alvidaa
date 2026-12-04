// SPDX-License-Identifier: MIT
#pragma once
#include "native_source_contract.hpp"
#include "native_model_service.hpp"
#include <deque>
#include <limits>
#include <set>
#include <utility>

namespace native_source {
// Borrowed transport only, NOT source/return authority. Model/Supervisor own
// admission and the lifecycle; the owner serializes policy/admission with use.
class Rpc final : public IO {
public:
    struct Event {
        enum Kind { State, Result, Error } kind;
        uint64_t revision;
        unsigned request;
        int code;
        std::string key,value;
        std::vector<lomodelapi::Argument> arguments;
    };
    using Resources=std::function<bool(std::string&)>;
private:
    using Root=NativeModelBorrowedRoot;
    using Abi=Root::Abi;
    static const char* action_key(){return "kilby.sl2.action.source.switch";}
    // Only this self-contained bundle is reachable by vendor callbacks. It is
    // retained inert for process lifetime, including after root destruction.
    struct Observers final : Root::Attachment {
        std::mutex mutex;
        uint64_t revision=0,input_revision=0;
        std::string observed_input;
        bool invalid=false,retired=false;
        std::deque<Event> events;
        struct String final : native_model_abi::StringSink {
            Observers& state;const char* key;void* access=nullptr;
            native_model_abi::DualObserverString dual;
            String(Observers& s,const char* k):state(s),key(k),dual(*this){}
            void on_invalidated() override {state.invalidate();}
            void on_changed(const std::string& value) override {
                if(value.size()>2048){state.invalidate();return;}
                state.enqueue({Event::State,0,0,0,key,value,{}});
            }
        } input,path,app,status;
        struct Action final : native_model_abi::ActionSink {
            Observers& state;void* access=nullptr;
            native_model_abi::DualObserverAction dual;
            explicit Action(Observers& s):state(s),dual(*this){}
            void on_invalidated() override {state.invalidate();}
            void on_result(unsigned request,const std::vector<lomodelapi::Argument>& args) override {
                if(args.size()>32){state.invalidate();return;}
                for(const auto& arg:args)if(arg.value.size()>1024){state.invalidate();return;}
                state.enqueue({Event::Result,0,request,0,{},{},args});
            }
            void on_error(unsigned request,int code) override {state.enqueue({Event::Error,0,request,code,{},{},{}});}
        } action;
        Observers():input(*this,"kilby.sl2.str.source.input.current"),path(*this,"kilby.sl2.str.source.current.path"),
            app(*this,"kilby.sl2.str.source.app.current"),status(*this,"kilby.sl2.str.source.app.status"),action(*this){}
        void invalidate(){std::lock_guard<std::mutex> lock(mutex);invalid=true;}
        void enqueue(Event event) {
            std::lock_guard<std::mutex> lock(mutex);
            if(retired||invalid)return;
            if(events.size()>=64||revision==std::numeric_limits<uint64_t>::max()){invalid=true;return;}
            event.revision=++revision;
            if(event.kind==Event::State&&event.key==input.key){input_revision=revision;observed_input=event.value;}
            events.push_back(std::move(event));
        }
        void retire(const Abi& abi) override {
            {std::lock_guard<std::mutex> lock(mutex);
             if(retired)return;
             retired=true;invalid=true;events.clear();observed_input.clear();}
            // Callbacks may reenter here; never hold mutex over a vendor call.
            const bool ki=(abi.family==native_model_abi::Family::KiModelRpc);
            auto disconnect=[&](const char* key,lomodelapi::Observer* lo_obs,kimodelapi::Observer* ki_obs,void*& access){
                void* old=access;access=nullptr;
                if(!old||!abi.root)return;
                if(ki){if(abi.disconnect_ki)abi.disconnect_ki(abi.root,key,ki_obs,old);}
                else{if(abi.disconnect)abi.disconnect(abi.root,key,lo_obs,old);}
            };
            disconnect(action_key(),&action.dual.lo,&action.dual.ki,action.access);
            for(auto* observer:{&input,&path,&app,&status})disconnect(observer->key,&observer->dual.lo,&observer->dual.ki,observer->access);
        }
    };
    std::shared_ptr<Root> root_;
    std::shared_ptr<Observers> observers_{new Observers};
    Resources resources_;
    bool ready_=false,busy_=false; // shared gate protected
    SubmitResult uncertain_result_; // Sticky reservation barrier; no retry/reset API.
    std::atomic<bool> retire_requested_{false};
    std::set<unsigned> requests_;
    void retire_locked() {observers_->retire(root_->abi);ready_=false;}
    struct Operation {
        Rpc& rpc;
        explicit Operation(Rpc& owner):rpc(owner){rpc.busy_=true;}
        ~Operation(){rpc.busy_=false;if(rpc.retire_requested_.load())rpc.retire_locked();}
    };
    bool healthy_locked() {
        std::lock_guard<std::mutex> lock(observers_->mutex);
        return root_->live()&&ready_&&uncertain_result_.status!=SubmitResult::Uncertain&&!retire_requested_.load()&&!observers_->invalid&&!observers_->retired;
    }
    bool attach(const char* key,int type,lomodelapi::Observer* lo_obs,kimodelapi::Observer* ki_obs,void*& access) {
        const auto& a=root_->abi;
        if(a.type(a.root,key)!=type)return false;
        const int rc=(a.family==native_model_abi::Family::KiModelRpc)
            ?(a.connect_ki?a.connect_ki(a.root,key,ki_obs,access):-1)
            :(a.connect?a.connect(a.root,key,lo_obs,access):-1);
        return rc>=0&&access&&(*reinterpret_cast<const std::ptrdiff_t* const*>(access))[-2]==0;
    }
    void disconnect_none(const char* key,void* access) {
        if(!access)return;
        const auto& a=root_->abi;
        if(a.family==native_model_abi::Family::KiModelRpc){if(a.disconnect_ki)a.disconnect_ki(a.root,key,nullptr,access);}
        else{if(a.disconnect)a.disconnect(a.root,key,nullptr,access);}
    }
    bool integer(const char* key,int& value) {
        void* access=nullptr;const bool ok=attach(key,1,nullptr,nullptr,access);
        if(ok)value=root_->abi.integer(access);
        disconnect_none(key,access);
        return ok;
    }
    bool string(const char* key,std::string& value) {
        void* access=nullptr;const bool ok=attach(key,2,nullptr,nullptr,access);
        if(ok)root_->abi.get(access,value);
        disconnect_none(key,access);
        return ok&&value.size()<=2048;
    }
    bool inputs(std::vector<std::string>& values) {
        const char* key="kilby.sl2.vstr.source.input.name";void* access=nullptr;
        bool ok=attach(key,4,nullptr,nullptr,access);int size=-1;
        if(ok){root_->abi.size(access,size);ok=size>=0&&size<=128;if(ok)root_->abi.vector(access,values);}
        disconnect_none(key,access);
        if(!ok||values.size()!=size_t(size))return false;
        for(const auto& value:values)if(value.size()>240)return false;
        return true;
    }
    static bool supported(const std::vector<lomodelapi::Argument>& args) {
        if(args.size()!=4)return false;
        for(size_t i=0;i<args.size();++i)
            if(args[i].index!=int(i)||args[i].reserved_type||args[i].reserved_flags)return false;
        const auto& timestamp=args[0].value;
        if(timestamp.empty()||timestamp.size()>16||timestamp[0]=='0')return false;
        uint64_t value=0;
        for(char c:timestamp){if(c<'0'||c>'9')return false;value=value*10+unsigned(c-'0');}
        return value<=9007199254740991ULL&&args[1].value=="9"&&physical(args[2].value)&&args[3].value=="1";
    }
    bool read_locked(unsigned generation,uint64_t now,Snapshot& out) {
        if(!healthy_locked()||!resources_)return false;
        uint64_t before;{std::lock_guard<std::mutex> lock(observers_->mutex);before=observers_->revision;}
        Snapshot s;s.generation=generation;s.captured_ms=now;
        const auto& a=root_->abi;
        a.get(observers_->input.access,s.input);a.get(observers_->path.access,s.path);
        a.get(observers_->app.access,s.app);a.get(observers_->status.access,s.status);
        if(s.input.size()+s.path.size()+s.app.size()+s.status.size()>4096||!inputs(s.inputs)||
           !integer("kilby.sl2.i32.parental.lock.switch.mode",s.parental)||
           !integer("kilby.sl2.i32.hotelmode.hotel.mode",s.hotel)||
           !integer("kilby.sl2.i32.basic.settings.eula.dpp.general",s.consent)||
           !integer("kilby.sl2.i32.basic.settings.eula.dpp.eula",s.eula)||
           !integer("kilby.sl2.hdr.player.state",s.player)||
           !integer("kilby.sl2.hdr.recorder.permanent.expand",s.permanent_shift)||
           !string("kilby.sl2.str.parental.lock.inputSource",s.parental_sources)||
           !string("kilby.sl2.str.hotelmode.source.lock",s.hotel_sources))return false;
        const char* release="kilby.sl2.vint.tvservice.askRelease";
        s.release_supported=a.type(a.root,release)!=0;
        if(s.release_supported&&!integer(release,s.release_request))return false;
        if(!resources_(s.resources)||s.resources.empty()||s.resources.size()>8192)return false;
        {std::lock_guard<std::mutex> lock(observers_->mutex);
         if(!root_->live()||retire_requested_.load()||observers_->invalid||observers_->retired||before!=observers_->revision)return false;
         s.revision=observers_->revision;s.input_revision=observers_->input_revision;s.observed_input=observers_->observed_input;}
        out=std::move(s);return true;
    }
public:
    Rpc(const Rpc&)=delete;
    Rpc& operator=(const Rpc&)=delete;
    // ABI injection for host transport tests; no factory/destroy/dlopen exists
    // in this adapter. Production always obtains the lease from the model owner.
    Rpc(std::shared_ptr<Root> root,Resources resources):root_(std::move(root)),resources_(std::move(resources)) {
        if(!root_)return;
        std::lock_guard<std::recursive_mutex> gate(*root_->gate);
        const auto& a=root_->abi;
        const bool ki=(a.family==native_model_abi::Family::KiModelRpc);
        const bool familyOk=ki?(a.connect_ki&&a.disconnect_ki&&a.invoke_ki):(a.connect&&a.disconnect&&a.invoke);
        if(!root_->live()||!a.type||!familyOk||!a.get||!a.integer||!a.size||!a.vector)return;
        auto base=a.rtti_observer?a.rtti_observer:reinterpret_cast<const __cxxabiv1::__class_type_info*>(
            dlsym(RTLD_DEFAULT,ki?"_ZTIN10kimodelapi8ObserverE":"_ZTIN10lomodelapi8ObserverE"));
        auto stringType=a.rtti_observer_string?a.rtti_observer_string:reinterpret_cast<const __cxxabiv1::__class_type_info*>(
            dlsym(RTLD_DEFAULT,ki?"_ZTIN10kimodelapi14ObserverStringE":"_ZTIN10lomodelapi14ObserverStringE"));
        auto actionType=a.rtti_observer_action?a.rtti_observer_action:reinterpret_cast<const __cxxabiv1::__class_type_info*>(
            dlsym(RTLD_DEFAULT,ki?"_ZTIN10kimodelapi14ObserverActionE":"_ZTIN10lomodelapi14ObserverActionE"));
        if(!observers_->input.dual.verify_rtti(a.family,base,stringType)||
           !observers_->action.dual.verify_rtti(a.family,base,actionType))return;
        root_->retain(observers_); // Before any callback address escapes.
        for(auto* observer:{&observers_->input,&observers_->path,&observers_->app,&observers_->status})
            if(!attach(observer->key,2,&observer->dual.lo,&observer->dual.ki,observer->access)){observers_->retire(a);return;}
        if(!attach(action_key(),5,&observers_->action.dual.lo,&observers_->action.dual.ki,observers_->action.access)){observers_->retire(a);return;}
        ready_=true;
        if(!healthy_locked())observers_->retire(a);
    }
    explicit Rpc(NativeModelService& model,Resources resources):Rpc(model.borrow_root(),std::move(resources)){}
    ~Rpc() override {retire();}
    // Safe repeatedly and after owner shutdown. No calls through a destroyed root.
    void retire() {
        if(!root_)return;
        retire_requested_=true; // Publish before waiting; defer same-thread reentry.
        std::lock_guard<std::recursive_mutex> gate(*root_->gate);
        if(!busy_)retire_locked();
    }
    bool healthy(){if(!root_)return false;std::lock_guard<std::recursive_mutex> gate(*root_->gate);return healthy_locked();}
    bool read(unsigned generation,uint64_t now,Snapshot& out) override {
        if(!root_)return false;
        std::lock_guard<std::recursive_mutex> gate(*root_->gate);
        if(busy_||!healthy_locked())return false;
        Operation operation(*this);
        return read_locked(generation,now,out);
    }
    SubmitResult submit(unsigned generation,uint64_t now,const std::vector<lomodelapi::Argument>& args,
                        const Validate& validate,const Admission& admit) override {
        SubmitResult result;
        if(!root_)return result;
        std::lock_guard<std::recursive_mutex> gate(*root_->gate);
        if(uncertain_result_.status==SubmitResult::Uncertain)return uncertain_result_;
        if(busy_||!healthy_locked()||!supported(args)||!validate||!admit||requests_.size()>=64)return result;
        Operation operation(*this);
        try {
            Snapshot snapshot;
            if(!read_locked(generation,now,snapshot)||!validate(snapshot))return result;
            auto unchanged=[&]{
                std::lock_guard<std::mutex> lock(observers_->mutex);
                return root_->live()&&!retire_requested_.load()&&!observers_->invalid&&
                    !observers_->retired&&snapshot.revision==observers_->revision;
            };
            if(!unchanged())return result;
            // Entering admission can reserve ownership even if the callback throws.
            result.status=SubmitResult::Uncertain;
            if(!admit(snapshot)){result.status=SubmitResult::Rejected;return result;}
            // Dispatch linearizes at this final local check. A shutdown request
            // ordered before its atomic live() load or a callback ordered before
            // this event-mutex check prevents dispatch. Later revocation drains
            // this admitted call and cannot be reported as clean cancellation.
            // No blocking/vendor reads after admission, and no event lock at invoke.
            if(unchanged()){
                result.attempted=true;
                if(root_->abi.family==native_model_abi::Family::KiModelRpc){
                    std::vector<kimodelapi::Argument> ki;ki.reserve(args.size());
                    for(const auto& arg:args){kimodelapi::Argument ka(arg.index,arg.value);ka.reserved_type=arg.reserved_type;ka.reserved_flags=arg.reserved_flags;ki.push_back(ka);}
                    root_->abi.invoke_ki(observers_->action.access,result.request,ki);
                }else{
                    root_->abi.invoke(observers_->action.access,result.request,args);
                }
                if(healthy_locked()&&result.request&&requests_.insert(result.request).second){
                    std::lock_guard<std::mutex> lock(observers_->mutex);
                    bool error=observers_->invalid||observers_->retired;
                    for(const auto& event:observers_->events)
                        if(event.kind==Event::Error&&event.request==result.request)error=true;
                    if(!error)result.status=SubmitResult::Submitted;
                }
            }
        }catch(...){ /* After reservation/invoke, failure is uncertain, not rejection. */ }
        if(result.status==SubmitResult::Uncertain)uncertain_result_=result;
        return result;
    }
    // Owner thread binds generation from its pending submission, never callbacks.
    bool drain(std::deque<Event>& out) {
        out.clear();if(!root_)return false;
        std::lock_guard<std::recursive_mutex> gate(*root_->gate);
        if(busy_||!healthy_locked())return false;
        std::lock_guard<std::mutex> lock(observers_->mutex);
        if(observers_->invalid||observers_->retired)return false;
        out.swap(observers_->events);return true;
    }
};
}
