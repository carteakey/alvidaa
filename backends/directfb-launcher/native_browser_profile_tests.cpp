// SPDX-License-Identifier: MIT
// Host-only fake model DSO; no vendor library, socket, device or network access.
#define dlopen fake_open
#define dlsym fake_symbol
#include "native_model_service.hpp"
#include "native_session.hpp"
#undef dlopen
#undef dlsym
#include <cassert>
#include <cstring>

static std::ptrdiff_t table[3]={0,0,0};
struct Access {const std::ptrdiff_t* vtable=table+2;std::string key;};
static unsigned calls=0,connections=0,roots=0;
static lomodelapi::ObserverAction* action_observer;
static lomodelapi::ObserverString *current_observer,*status_observer;
static std::string current="{\"sessionId\":\"1\",\"sourceName\":\"dmp\"}";
static std::string status="{\"appId\":\"launcher\",\"appStatus\":\"registered\"}";
static std::string last="synthetic-qualified-last-source",physical="HDMI3";
static void* create(void*){++roots;return reinterpret_cast<void*>(1);}
static void destroy(void*){--roots;}
static int type(void*,const std::string& key){return key.find("action.source.switch")!=std::string::npos?5:key.find("str.source")!=std::string::npos?2:1;}
static int connect(void*,const std::string& key,lomodelapi::Observer* observer,void*& access){
    auto p=new Access;p->key=key;access=p;++connections;
    if(type(nullptr,key)==5)action_observer=dynamic_cast<lomodelapi::ObserverAction*>(observer);
    if(key=="kilby.sl2.str.source.app.current")current_observer=dynamic_cast<lomodelapi::ObserverString*>(observer);
    if(key=="kilby.sl2.str.source.app.status")status_observer=dynamic_cast<lomodelapi::ObserverString*>(observer);
    return 0;
}
static void disconnect(void*,const std::string&,lomodelapi::Observer*,void* access){delete static_cast<Access*>(access);--connections;}
static void get(void* access,std::string& value){
    const auto& key=static_cast<Access*>(access)->key;
    value=key.find("input.current")!=std::string::npos?physical:key.find("last.source")!=std::string::npos?last:
        key.find("current")!=std::string::npos?current:status;
}
static int integer(void* access){const auto& key=static_cast<Access*>(access)->key;
    return key.find("eula.dpp.")!=std::string::npos||key.find("network.available")!=std::string::npos?1:0;
}
static void invoke(void*,unsigned& id,const std::vector<lomodelapi::Argument>& args){
    ++calls;
    for(unsigned i=0;i<args.size();++i)assert(args[i].index==int(i)&&args[i].reserved_type==0&&args[i].reserved_flags==0);
    if(args[1].value=="4"){
        assert(args.size()==3&&args[0].value=="100");
        assert(args[2].value.find("\"id\":\"9001\"")!=std::string::npos);
        printf("{\"stage\":\"test-launch\",\"payload\":%s}\n",args[2].value.c_str());fflush(stdout);
    }else{
        assert(args.size()==5&&args[0].value=="101"&&args[1].value=="9"&&args[2].value=="HDMI3"&&args[3].value=="1");
        assert(args[4].value=="{\"ExitBy\":\"exitKey\",\"startAppFrom\":\"201\"}");
    }
    id=10+calls;action_observer->result(id,{});
}
extern "C" void* fake_open(const char*,int) noexcept {return reinterpret_cast<void*>(1);}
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
    if(strstr(name,"AccessActionImpl6invoke"))return reinterpret_cast<void*>(&invoke);
    return nullptr;
}
static void changed(const std::string& session,const std::string& source,const std::string& app,const std::string& state){
    current="{\"sessionId\":\""+session+"\",\"sourceName\":\""+source+"\"}";
    status="{\"appId\":\""+app+"\",\"appStatus\":\""+state+"\"}";
    current_observer->changed(current);status_observer->changed(status);
}
int main(){
    (void)&native_model_check;
    // Screen Sharing: exact stock key order; never a physical input or app route.
    assert(native_browser::screen_share_payload(42)=="{\"name\":\"miracast\",\"id\":\"miracast\",\"pid\":\"206\",\"appType\":\"uiAppType\",\"url\":\"\",\"type\":\"\",\"reloadTV\":\"0\",\"reason\":4,\"starttime\":42}");
    assert(!native_source::physical(native_browser::screen_share_id()));
    assert(!native_browser::launch_app_id(native_browser::screen_share_id()));
    assert(dup2(1,3)==3);
    bool permit=true,pin=true,fresh=true;
    unsigned evidence_fault=0;
    native_browser::Profile p;
    p.appId="9001";p.url="https://synthetic.invalid/app";p.storeType=99;
    p.profileSha256=std::string(64,'a');p.appConfigs="{\"synthetic\":true}\n";
    p.returnQualified=true;p.returnLast=last;p.returnInput=physical;
    p.sample=[&](unsigned g,unsigned r){
        native_browser::Policy e;e.route="app:9001";e.generation=g;e.revision=fresh?r:r+1;
        e.profileSha256=std::string(64,pin?'a':'b');
        e.privacy=e.consent=e.resources=e.ownership=e.profile=permit;
        if(evidence_fault==1)return native_browser::Policy();
        if(evidence_fault==2)e.route="app:9002";
        if(evidence_fault==3)e.generation=g-1;
        return e;
    };
    p.replyAllowed=[](const std::string& body,unsigned sequence){return sequence==1&&body=="{\"syntheticReply\":true}";};
    assert(native_browser::valid(p));
    auto bad=p;bad.appId="3";assert(!native_browser::valid(bad)); // YouTube is not a browser profile.
    bad=p;bad.returnQualified=false;assert(!native_browser::valid(bad));
    bad=p;bad.sample={};assert(!native_browser::valid(bad));
    bad=p;bad.storeType=200;assert(!native_browser::valid(bad));
    auto second=p;second.appId="9002";
    second.sample=[&](unsigned g,unsigned r){auto e=p.sample(g,r);e.route="app:9002";return e;};
    native_browser::Registry registry({p,second});
    assert(!native_browser::production_profiles().find(p.route()));
    assert(!registry.find("app:1671")&&!registry.find(p.url)&&!registry.find("9001"));
    assert(!native_browser::Registry({p,p}).find(p.route()));
    assert(registry.ui_route("9001")=="app:9001"&&registry.ui_route("app:9001")=="app:9001");
    assert(registry.ui_route("42")=="42"&&registry.ui_route("1671").empty());
    assert(registry.ui_route(p.url).empty()&&registry.ui_route("09001").empty());
    assert(native_browser::production_profiles().ui_route("9001").empty());
    // Copied registry cannot be changed by mutable catalogue/registration data.
    p.url="https://catalogue.invalid/override";
    assert(registry.find("app:9001")->url=="https://synthetic.invalid/app");
    {
        NativeModelService api(nullptr,"plex-unchanged",registry);assert(roots==1&&connections==3);
        NativeSession session([](const char*,unsigned,const char*){},15000,[&](const std::string& r){return registry.allows(r);});
        session.start(true);
        assert(!api.command(session,"model-profile-snapshot 1 app:9001")); // command never selects
        assert(!api.select_owned(session,"app:1671",1,1,true,0));
        assert(!api.select_owned(session,"app:9001",2,1,true,0));
        assert(!api.select_owned(session,"app:9001",1,1,false,0));
        // The native shell emits a numeric catalogue ID, not a route string.
        assert(api.select_owned(session,api.ui_route("9001"),1,1,true,0));
        for(const char* command:{"model-profile-snapshot 1 app:9002","model-profile-snapshot 2 app:9001","model-snapshot 1",
            "model-profile-snapshot 1 app:9001 extra","model-profile-launch 1 app:9001 100"})assert(!api.command(session,command));
        permit=false;assert(api.command(session,"model-profile-snapshot 1 app:9001"));
        permit=true;assert(api.command(session,"model-profile-snapshot 1 app:9001"));
        session.admission(1,true,1);session.released(1,true,2);
        assert(api.command(session,"model-profile-snapshot 1 app:9001"));
        session.observation(1,"none",0,true,3);
        for(evidence_fault=1;evidence_fault<=3;++evidence_fault)assert(!api.command(session,"model-profile-launch 1 app:9001 100"));
        evidence_fault=0;
        pin=false;assert(!api.command(session,"model-profile-launch 1 app:9001 100"));pin=true;
        fresh=false;assert(!api.command(session,"model-profile-launch 1 app:9001 100"));fresh=true;
        const auto saved=current;current="foreign";assert(!api.command(session,"model-profile-launch 1 app:9001 100"));current=saved;
        assert(!calls);assert(api.command(session,"model-profile-launch 1 app:9001 100"));assert(calls==1);
        assert(!api.command(session,"model-profile-launch 1 app:9001 100"));
        session.launched(1,true,4);changed("100","browser","9001","started");
        assert(api.drain());assert(api.command(session,"model-profile-snapshot 1 app:9001"));
        session.observation(1,"app:9001",3,true,5);assert(session.state()==NativeSession::Native);
        assert(!api.select_owned(session,"42",1,2,true,6));
        assert(!api.select_owned(session,"app:9002",1,2,true,6)); // registered profile cannot switch in flight
        assert(!api.command(session,"model-profile-app-reply 1 app:9001 1 7b7d"));
        assert(api.command(session,"model-profile-app-snapshot 1 app:9001"));
        assert(!api.command(session,"model-profile-app-reply 1 app:9001 1 7b7d")); // qualified schema, not arbitrary JSON
        unsigned replies=0;api.set_app_reply([&](const std::string& body){assert(body=="{\"syntheticReply\":true}");++replies;return 0;});
        assert(!api.command(session,"model-profile-app-reply 1 app:9001 1 7b7d"));
        action_observer->result(88,{});
        assert(!api.command(session,"model-profile-app-reply 1 app:9001 1 7b2273796e7468657469635265706c79223a747275657d")); // stale model revision
        assert(api.command(session,"model-profile-app-snapshot 1 app:9001"));
        assert(api.command(session,"model-profile-app-reply 1 app:9001 1 7b2273796e7468657469635265706c79223a747275657d"));assert(replies==1);
        api.set_exit_profile([](unsigned g,const std::string& l,const std::string& i){assert(g==1&&l==last&&i==physical);});
        assert(api.command(session,"model-profile-exit-snapshot 1 app:9001"));
        last="Plex-only-contract";assert(!api.command(session,"model-profile-exit 1 app:9001 101"));last="synthetic-qualified-last-source";
        assert(api.command(session,"model-profile-exit 1 app:9001 101"));assert(calls==2);
        assert(!api.command(session,"model-profile-return 1 app:9001 5"));
        assert(api.command(session,"model-profile-return-snapshot 1 app:9001"));
        assert(!api.command(session,"model-profile-return 1 app:9001 5")); // action ack alone is not return
        changed("101","None","9002","stopped");assert(api.command(session,"model-profile-return-snapshot 1 app:9001"));
        assert(!api.command(session,"model-profile-return 1 app:9001 7"));
        changed("101","None","9001","stopped");assert(api.drain());
        assert(api.command(session,"model-profile-return-snapshot 1 app:9001"));
        assert(!api.command(session,"model-profile-return 1 app:9001 8")); // exact revision required
        assert(api.command(session,"model-profile-return 1 app:9001 9"));assert(session.state()==NativeSession::Drawing);
        assert(!api.select_owned(session,"42",2,1,true,10)); // replayed gesture
        // Stock bar: a changed current source (an input round trip) does not block
        // selection, and a refused admission retries at the next generation.
        current="{\"sessionId\":\"7\",\"sourceName\":\"HDMI1\"}";
        assert(api.select_owned(session,"42",2,2,true,10));
        session.admission(2,false,11);assert(session.state()==NativeSession::Drawing&&session.generation()==3);
        assert(api.select_owned(session,"42",3,3,true,12));assert(api.callback_identity().empty());
        assert(!api.command(session,"model-profile-snapshot 3 app:9001"));
        assert(api.command(session,"model-snapshot 3"));
        assert(roots==1&&connections==3);
    }
    assert(!connections&&!roots);
}
