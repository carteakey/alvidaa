// SPDX-License-Identifier: MIT
// Read-only model/observer check. No action invocation or app registration.
#ifndef ALVIDAA_NATIVE_MODEL_CHECK_HPP
#define ALVIDAA_NATIVE_MODEL_CHECK_HPP
#include "native_model_abi.hpp"
#include <mutex>
#include <cxxabi.h>
#include <typeinfo>
#include <csignal>
#include <cstdlib>
#include <stdio.h>
#include <ctime>
#include <dlfcn.h>
#include <unistd.h>
namespace native_model_check_detail {
template<class T> T symbol(const char* name) {
    void* address=dlsym(RTLD_DEFAULT,name);
    if(!address){dprintf(3,"{\"stage\":\"missing-model-symbol\"}\n");_exit(125);}
    return reinterpret_cast<T>(address);
}
}
class ModelCheckString final : public native_model_abi::StringSink {
    std::mutex mutex_;
    std::string value_;
    unsigned samples_=0;
    bool invalid_=false;
public:
    native_model_abi::DualObserverString dual;
    ModelCheckString():dual(*this){}
    void on_invalidated() override { std::lock_guard<std::mutex> lock(mutex_);invalid_=true; }
    void on_changed(const std::string& value) override {
        std::lock_guard<std::mutex> lock(mutex_);
        if(value.size()>4096){invalid_=true;return;}
        value_=value;++samples_;
    }
    void invalidated() { on_invalidated(); }
    void changed(const std::string& value) { on_changed(value); }
    void diagnose(const char* property) {
        std::lock_guard<std::mutex> lock(mutex_);
        dprintf(3,"{\"stage\":\"observer-diagnostic\",\"property\":\"%s\",\"samples\":%u,\"invalidated\":%s,\"observedBytes\":%u}\n",property,samples_,invalid_?"true":"false",unsigned(value_.size()));
    }
    bool matches(const std::string& value) {
        std::lock_guard<std::mutex> lock(mutex_);
        return !invalid_&&samples_&&value_==value;
    }
};
class ModelCheckInt64 final : public native_model_abi::Int64Sink {
    std::mutex mutex_;long long value_=0;unsigned samples_=0;bool invalid_=false;
public:
    native_model_abi::DualObserverInt64 dual;
    ModelCheckInt64():dual(*this){}
    void on_invalidated() override {std::lock_guard<std::mutex> lock(mutex_);invalid_=true;}
    void on_changed(long long value) override {std::lock_guard<std::mutex> lock(mutex_);value_=value;++samples_;}
    void invalidated() { on_invalidated(); }
    void changed(long long value) { on_changed(value); }
    void diagnose(long long value,bool advanced) {
        std::lock_guard<std::mutex> lock(mutex_);
        dprintf(3,"{\"stage\":\"clock-observer-check\",\"samples\":%u,\"invalidated\":%s,\"getterAdvanced\":%s,\"matches\":%s}\n",samples_,invalid_?"true":"false",advanced?"true":"false",samples_&&!invalid_&&value_==value?"true":"false");
    }
};
inline bool native_model_check(void* server,const volatile sig_atomic_t* stop) {
    if(!dlopen("/usr/local/lib/libmodel-rpc-client.so",RTLD_NOW|RTLD_GLOBAL))return false;
    const auto preferred=native_model_abi::parse_model_preference(std::getenv("ALVIDAA_MODEL_RPC"));
    const auto sym=native_model_abi::resolve_model(native_model_abi::default_resolve,nullptr,preferred);
    if(!sym.valid_core()||!sym.rtti_observer_string)return false;
    dprintf(3,"{\"stage\":\"model-rpc-family\",\"family\":\"%s\"}\n",sym.family_name);
    void* root=sym.create_root(server);if(!root)return false;
    bool ok=true;
    for(const char* property:{"kilby.sl2.action.source.switch","kilby.sl2.hdr.player.state","kilby.sl2.hdr.recorder.permanent.expand","kilby.sl2.i32.parental.lock.switch.mode","kilby.sl2.string.datetime.time.utc","kilby.sl2.i64.datetime.local.time"})
        dprintf(3,"{\"stage\":\"model-type\",\"property\":\"%s\",\"type\":%d}\n",property,sym.get_object_type(root,property));
    ModelCheckString current,status;
    struct Connection {const char* property;ModelCheckString* observer;void* access;std::string value;};
    Connection connections[]={
        {"kilby.sl2.str.source.app.current",&current,nullptr,{}},
        {"kilby.sl2.str.source.app.status",&status,nullptr,{}}
    };
    for(auto& c:connections){
        const std::string key(c.property);
        if(sym.get_object_type(root,key)!=2){ok=false;break;}
        const bool cast_matches=c.observer->dual.verify_rtti(sym.family,sym.rtti_observer,sym.rtti_observer_string);
        const bool base_eq=(sym.family==native_model_abi::Family::KiModelRpc)
            ?(typeid(kimodelapi::Observer)==*sym.rtti_observer)
            :(typeid(lomodelapi::Observer)==*sym.rtti_observer);
        const bool str_eq=(sym.family==native_model_abi::Family::KiModelRpc)
            ?(typeid(kimodelapi::ObserverString)==*sym.rtti_observer_string)
            :(typeid(lomodelapi::ObserverString)==*sym.rtti_observer_string);
        dprintf(3,"{\"stage\":\"observer-rtti\",\"baseEqual\":%s,\"stringEqual\":%s,\"castMatches\":%s}\n",base_eq?"true":"false",str_eq?"true":"false",cast_matches?"true":"false");
        int result=sym.connect_observer(root,key,&c.observer->dual.lo,&c.observer->dual.ki,c.access);
        if(result<0||!c.access){ok=false;break;}
        const auto vtable=*reinterpret_cast<const std::ptrdiff_t* const*>(c.access);
        if(vtable[-2]!=0){ok=false;break;}
        sym.get_string(c.access,c.value);
    }
    if(ok){
        dprintf(3,"{\"stage\":\"observers-ready\"}\n");
        for(unsigned wait=0;wait<350&&!*stop;++wait){
            bool matched=true;
            for(auto& c:connections){sym.get_string(c.access,c.value);matched=matched&&c.observer->matches(c.value);}
            if(matched)break;
            timespec delay={0,20000000};nanosleep(&delay,nullptr);
        }
    }
    for(auto& c:connections){
        c.observer->diagnose(c.property);
        bool matched=!c.value.empty()&&c.observer->matches(c.value);
        dprintf(3,"{\"stage\":\"model-observer-check\",\"property\":\"%s\",\"matched\":%s,\"bytes\":%u}\n",c.property,matched?"true":"false",unsigned(c.value.size()));
        if(c.access)sym.disconnect_observer(root,c.property,&c.observer->dual.lo,&c.observer->dual.ki,c.access);
        ok=ok&&matched;
    }
    const std::string clock_key("kilby.sl2.i64.datetime.local.time");
    if(sym.get_int64&&sym.get_object_type(root,clock_key)==8){
        ModelCheckInt64 observer;void* access=nullptr;
        int result=sym.connect_observer(root,clock_key,&observer.dual.lo,&observer.dual.ki,access);
        if(result>=0&&access){
            const auto table=*reinterpret_cast<const std::ptrdiff_t* const*>(access);
            if(table[-2]==0){
                long long first=sym.get_int64(access),value=first;
                for(unsigned i=0;i<150&&!*stop;++i){timespec delay={0,20000000};nanosleep(&delay,nullptr);value=sym.get_int64(access);}
                observer.diagnose(value,value!=first);
            }else dprintf(3,"{\"stage\":\"clock-access-offset-mismatch\"}\n");
            sym.disconnect_observer(root,clock_key,&observer.dual.lo,&observer.dual.ki,access);
        }
    }
    sym.destroy_root(root);return ok;
}
#endif
