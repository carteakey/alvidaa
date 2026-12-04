// SPDX-License-Identifier: MIT
#pragma once
#include "native_model_service.hpp"
#include "native_settings_contracts.hpp"
#include "native_settings_capabilities.hpp"
#include <algorithm>
#include <chrono>
#include <initializer_list>
#include <memory>
#include <utility>

// Internal transport only: no raw writable key is accepted from UI/catalog data.
// New workflow setters are deliberately not admission: the adapter below has a
// separate, fail-closed qualification boundary.
class NativeSettingsRpc {
public:
    struct Tag {
        uint64_t generation=0,sequence=0;unsigned stage=0;
        bool operator==(const Tag& b)const{return generation==b.generation&&sequence==b.sequence&&stage==b.stage;}
    };
    struct Observation {Tag tag;unsigned request=0;bool error=false;int code=0;};
    // ABI injection is for host tests, never reachable through command metadata.
    struct Abi {
        void* root=nullptr;
        native_model_abi::Family family=native_model_abi::Family::LoModelRpc;
        int (*type)(void*,const std::string&)=nullptr;
        int (*connect)(void*,const std::string&,lomodelapi::Observer*,void*&)=nullptr;
        void (*disconnect)(void*,const std::string&,lomodelapi::Observer*,void*)=nullptr;
        int (*connect_ki)(void*,const std::string&,kimodelapi::Observer*,void*&)=nullptr;
        void (*disconnect_ki)(void*,const std::string&,kimodelapi::Observer*,void*)=nullptr;
        int (*integer)(void*)=nullptr;int (*minimum)(void*)=nullptr;int (*maximum)(void*)=nullptr;
        void (*string)(void*,std::string&)=nullptr;
        void (*size)(void*,int&)=nullptr;void (*vector)(void*,std::vector<std::string>&)=nullptr;
        void (*intSize)(void*,int&)=nullptr;void (*intVector)(void*,std::vector<int>&)=nullptr;
        int (*setInteger)(void*,int)=nullptr;void (*setString)(void*,const std::string&)=nullptr;
        void (*invoke)(void*,unsigned&,const std::vector<lomodelapi::Argument>&)=nullptr;
        void (*invoke_ki)(void*,unsigned&,const std::vector<kimodelapi::Argument>&)=nullptr;
    };
private:
    struct Action final:native_model_abi::ActionSink {
        std::mutex mutex;std::deque<Observation> events;Tag tag;unsigned request=0;bool invalid=false;
        native_model_abi::DualObserverAction dual;
        Action():dual(*this){}
        void on_invalidated()override{std::lock_guard<std::mutex> l(mutex);invalid=true;}
        void on_result(unsigned id,const std::vector<lomodelapi::Argument>& values)override{
            // Never copy result strings: a verdict schema is not yet qualified.
            if(values.size()>32){on_invalidated();return;}
            push(id,false,int(values.size()));
        }
        void on_error(unsigned id,int code)override{push(id,true,code);}
        void push(unsigned id,bool error,int code){std::lock_guard<std::mutex> l(mutex);if(events.size()>=32){invalid=true;return;}Observation e;e.tag=tag;e.request=id;e.error=error;e.code=code;events.push_back(e);}
    };
    Abi abi_;std::recursive_mutex& gate_;NativeModelService* model_=nullptr;
    std::unique_ptr<Action> action_;void* actionAccess_=nullptr;std::string actionKey_;
    uint64_t lastAdmissionWallMs_=0;
    bool isKi()const{return abi_.family==native_model_abi::Family::KiModelRpc;}
    bool hasInvoke()const{return isKi()?(abi_.invoke_ki!=nullptr):(abi_.invoke!=nullptr);}
    void invokeAction(void* access,unsigned& requestId,const std::vector<lomodelapi::Argument>& args){
        if(isKi()){
            std::vector<kimodelapi::Argument> ki;ki.reserve(args.size());
            for(const auto& a:args){kimodelapi::Argument ka(a.index,a.value);ka.reserved_type=a.reserved_type;ka.reserved_flags=a.reserved_flags;ki.push_back(ka);}
            abi_.invoke_ki(access,requestId,ki);
        }else{
            abi_.invoke(access,requestId,args);
        }
    }
    bool attachObserver(const char* key,int type,Action* act,void*& access){
        if(!abi_.root||!abi_.type||abi_.type(abi_.root,key)!=type)return false;
        if(isKi()){
            if(!abi_.connect_ki||!abi_.disconnect_ki)return false;
            if(abi_.connect_ki(abi_.root,key,act?&act->dual.ki:nullptr,access)<0||!access)return false;
        }else{
            if(!abi_.connect||!abi_.disconnect)return false;
            if(abi_.connect(abi_.root,key,act?&act->dual.lo:nullptr,access)<0||!access)return false;
        }
        return (*reinterpret_cast<const std::ptrdiff_t* const*>(access))[-2]==0;
    }
    bool attach(const char* key,int type,void* unused,void*& access){(void)unused;return attachObserver(key,type,nullptr,access);}
    void disconnectKey(const char* key,Action* act,void* access){
        if(!access)return;
        if(isKi()){if(abi_.disconnect_ki)abi_.disconnect_ki(abi_.root,key,act?&act->dual.ki:nullptr,access);}
        else{if(abi_.disconnect)abi_.disconnect(abi_.root,key,act?&act->dual.lo:nullptr,access);}
    }
    struct Connection {
        NativeSettingsRpc& owner;const char* key;void* access=nullptr;
        Connection(NativeSettingsRpc& o,const char* k):owner(o),key(k){}
        ~Connection(){owner.disconnectKey(key,nullptr,access);}
    };
    bool number(const char* key,int& value){Connection c(*this,key);if(!abi_.integer||!attach(key,1,nullptr,c.access))return false;value=abi_.integer(c.access);return true;}
    bool text(const char* key,std::string& value,size_t bound){Connection c(*this,key);if(!abi_.string||!attach(key,2,nullptr,c.access))return false;abi_.string(c.access,value);if(value.size()>bound){value.clear();return false;}return true;}
    bool strings(const char* key,std::vector<std::string>& values,size_t count,size_t length){
        Connection c(*this,key);int size=-1;
        if(!abi_.size||!abi_.vector||!attach(key,4,nullptr,c.access))return false;
        abi_.size(c.access,size);if(size<0||size_t(size)>count)return false;
        abi_.vector(c.access,values);if(values.size()!=size_t(size)||values.size()>count){values.clear();return false;}
        for(const auto& v:values)if(v.size()>length){values.clear();return false;}
        return true;
    }
    bool integers(const char* key,std::vector<int>& values,size_t count){
        Connection c(*this,key);int size=-1;
        if(!abi_.intSize||!abi_.intVector||!attach(key,3,nullptr,c.access))return false;
        abi_.intSize(c.access,size);if(size<0||size_t(size)>count)return false;
        abi_.intVector(c.access,values);if(values.size()!=size_t(size)||values.size()>count){values.clear();return false;}
        return true;
    }
    static bool parseIntStrict(const std::string& s,int& out){
        if(s.empty()||s.size()>11)return false;
        size_t i=0;bool neg=false;
        if(s[0]=='-'){neg=true;i=1;}
        if(i>=s.size())return false;
        int64_t v=0;
        for(;i<s.size();++i){if(s[i]<'0'||s[i]>'9')return false;v=v*10+(s[i]-'0');if(v>2147483648LL)return false;}
        if(neg)v=-v;
        if(v<std::numeric_limits<int>::min()||v>std::numeric_limits<int>::max())return false;
        out=int(v);return true;
    }
    void disconnectAction(){if(actionAccess_)disconnectKey(actionKey_.c_str(),action_.get(),actionAccess_);actionAccess_=nullptr;action_.reset();actionKey_.clear();}
    bool gateAllowed(const native_settings::CapabilityGate& g){
        if(!g.key)return true;
        if(!abi_.root||!abi_.type)return false;
        if(abi_.type(abi_.root,g.key)!=1)return g.defaultIfAbsent;
        int val=0;
        if(!number(g.key,val))return false;
        return g.hideWhenOne?(val!=1):(val>=g.minValue);
    }
    bool dolbyAtmosSupported(){
        if(!abi_.root||!abi_.type)return false;
        if(abi_.type(abi_.root,"kilby.sl2.str.sound.dolby.cert.version")!=2)return true;
        std::string cert;
        if(!text("kilby.sl2.str.sound.dolby.cert.version",cert,160))return true;
        return cert.empty()||cert.find("Atmos")!=std::string::npos;
    }
    bool networkModeSupported(int mode){
        if(mode<=0)return true;
        if(!abi_.root||!abi_.type)return false;
        if(abi_.type(abi_.root,"kilby.sl2.vint32.network.networking.capability")!=3)return true;
        std::vector<int> caps;
        if(!integers("kilby.sl2.vint32.network.networking.capability",caps,16)||caps.empty())return true;
        return std::find(caps.begin(),caps.end(),mode)!=caps.end();
    }
    bool bluetoothHardwareSupported(){
        std::vector<std::string> support;
        if(!strings("kilby.sl2.vstr.bluetooth.support",support,32,64)||support.size()<2||support.size()%2)return false;
        for(size_t i=0;i+1<support.size();i+=2)if(support[i]=="BluetoothSupport"&&support[i+1]=="1")return true;
        return false;
    }
    bool ausDvbtTuningProfileReady(){
        int support=0,location=0,source=0;
        return number("kilby.sl2.i32.channel.search.tuner.support",support)&&support==1&&
               number("kilby.sl2.i32.basic.settings.tvset.location",location)&&location==1&&
               number("kilby.sl2.i32.channel.search.source",source)&&source==11;
    }
    bool tuningActionsPresent(bool manual){
        if(!abi_.root||!abi_.type)return false;
        if(abi_.type(abi_.root,"kilby.sl2.action.source.channel.search")!=5||
           abi_.type(abi_.root,"kilby.sl2.action.channel.search.network.set")!=5||
           abi_.type(abi_.root,"kilby.sl2.action.channel.search.start")!=5||
           abi_.type(abi_.root,"kilby.sl2.action.channel.search.stop")!=5||
           abi_.type(abi_.root,"kilby.sl2.action.channel.search.finish")!=5||
           abi_.type(abi_.root,"kilby.sl2.i32.channel.search.running")!=1)return false;
        if(!manual)return true;
        return abi_.type(abi_.root,"kilby.sl2.vstr.get.dvbt.channel.number")==4&&
               abi_.type(abi_.root,"kilby.sl2.str.current.dvbt.channel.number")==2&&
               abi_.type(abi_.root,"kilby.sl2.i32.channel.search.dialog.manual.open")==1&&
               abi_.type(abi_.root,"kilby.sl2.i32.servicemode.tunerinfo.enable")==1;
    }
    void fillChoiceRules(native_settings::Snapshot& out,const std::vector<native_settings::ChoiceRule>& rules){
        using namespace native_settings;
        out.choices.clear();
        for(const auto& r:rules){
            if(!r.label||r.value<out.minimum||r.value>out.maximum)continue;
            bool allowed=true;
            if(r.gateKey){
                CapabilityGate g;g.key=r.gateKey;g.minValue=1;g.defaultIfAbsent=r.defaultIfAbsent;g.hideWhenOne=r.hideWhenOne;
                allowed=gateAllowed(g);
            }
            if(allowed||r.value==out.value){
                Choice ch;ch.value=r.value;ch.label=r.label;
                out.choices.push_back(ch);
            }
        }
    }
    static void ensureCurrentChoice(native_settings::Snapshot& out,const std::string& label){
        for(const auto& c:out.choices)if(c.value==out.value)return;
        if(out.value>=out.minimum&&out.value<=out.maximum){
            native_settings::Choice ch;ch.value=out.value;ch.label=label;
            out.choices.push_back(ch);
        }
    }
    bool populateScalarChoices(native_settings::Contract id,native_settings::Snapshot& out){
        using namespace native_settings;
        if(const CapabilityGate* gate=contractCapabilityGate(id)){
            if(!gateAllowed(*gate))return false;
        }
        if(id==Contract::DolbyAtmos&&!dolbyAtmosSupported())return false;
        if(id==Contract::OsdLanguage||id==Contract::SubtitleLanguage){
            out.choices=languageChoices(out.minimum,out.maximum,out.value);
            return !out.choices.empty();
        }
        if(id==Contract::TimeZone){
            out.choices=timeZoneChoices(out.minimum,out.maximum,out.value);
            return !out.choices.empty();
        }
        if(id==Contract::ParentalAge){
            int dtvStandard=3;
            if(abi_.type&&abi_.type(abi_.root,"kilby.sl2.i32.system.current.dtv.standard")==1)
                number("kilby.sl2.i32.system.current.dtv.standard",dtvStandard);
            out.choices=parentalAgeChoices(dtvStandard,out.minimum,out.maximum,out.value);
            return !out.choices.empty();
        }
        if(id==Contract::PictureMode){
            if(!abi_.type||abi_.type(abi_.root,"kilby.sl2.action.video.set.picture.adjustment")!=5)return false;
            int hdr=0;
            if(abi_.type(abi_.root,"kilby.sl2.i32.video.hdr.flag")==1&&!number("kilby.sl2.i32.video.hdr.flag",hdr))return false;
            bool dolbyIq=false;
            if(abi_.type(abi_.root,"kilby.sl2.i32.video.dolby.iq.mode.support.flag")==1){
                int iq=0;if(number("kilby.sl2.i32.video.dolby.iq.mode.support.flag",iq)&&iq==1)dolbyIq=true;
            }
            const auto rules=pictureModeChoiceRules(hdr,dolbyIq);
            if(rules.empty())return false;
            fillChoiceRules(out,rules);
            return !out.choices.empty();
        }
        if(id==Contract::UltraSmoothMotion){
            int mask=0;
            if(abi_.type&&abi_.type(abi_.root,"kilby.sl2.i32.video.smooth.motion.supported")==1)
                number("kilby.sl2.i32.video.smooth.motion.supported",mask);
            out.choices.clear();
            for(const auto& r:scalarChoiceRules(id)){
                if(!r.label||r.value<out.minimum||r.value>out.maximum)continue;
                const bool bitAllowed=(mask<128)||(r.value>=0&&r.value<7&&((mask&(1<<r.value))!=0));
                if(bitAllowed||r.value==out.value){
                    Choice ch;ch.value=r.value;ch.label=r.label;
                    out.choices.push_back(ch);
                }
            }
            return !out.choices.empty();
        }
        if(id==Contract::AudioOutput){
            const bool btOk=bluetoothHardwareSupported();
            out.choices.clear();
            for(const auto& r:scalarChoiceRules(id)){
                if(!r.label||r.value<out.minimum||r.value>out.maximum)continue;
                if(r.value==4&&!btOk&&r.value!=out.value)continue;
                Choice ch;ch.value=r.value;ch.label=r.label;
                out.choices.push_back(ch);
            }
            return !out.choices.empty();
        }
        int variantFlag=0;
        if(id==Contract::Gamma&&abi_.type&&abi_.type(abi_.root,"kilby.sl2.i32.video.gamma.supported")==1)
            number("kilby.sl2.i32.video.gamma.supported",variantFlag);
        else if(id==Contract::LowBlueLight)
            number("kilby.sl2.i32.video.low.blue.light.flag",variantFlag);
        const auto rules=scalarChoiceRules(id,variantFlag);
        if(!rules.empty()){
            fillChoiceRules(out,rules);
            if(id==Contract::SleepTimer)ensureCurrentChoice(out,out.value==0?"Off":(std::to_string(out.value)+" min"));
            else if(id==Contract::MenuTimeout)ensureCurrentChoice(out,out.value==0?"Off":(std::to_string(out.value)+"s"));
            else if(id==Contract::FastPowerOn||id==Contract::PowerIndicator)ensureCurrentChoice(out,"Mode "+std::to_string(out.value));
            return !out.choices.empty();
        }
        return true;
    }
    static bool safeText(const std::string& s,size_t maxLen){
        if(s.size()>maxLen)return false;
        for(unsigned char c:s)if(c<32||c==127)return false;
        return true;
    }
    static const char* networkLinkLabel(int state){
        switch(state){
        case 0:return "Connected";
        case 1:return "Configuring";
        case 2:return "Connecting";
        case 3:return "Login failed";
        case 4:return "No internet";
        case 5:return "Not connected";
        case 6:return "Error";
        case 7:return "WPS error";
        case 8:return "Communicating";
        case 9:return "Config error";
        case 10:return "Connected (DHCP)";
        case 11:return "Connected (Static)";
        case 12:return "WPS timeout";
        case 13:return "WPS mismatch";
        case 14:return "WPS overlap";
        case 15:return "WPS rejected";
        default:return nullptr;
        }
    }
public:
    NativeSettingsRpc(Abi abi,std::recursive_mutex& gate):abi_(abi),gate_(gate){}
    explicit NativeSettingsRpc(NativeModelService& model):gate_(model.rpc_mutex_),model_(&model){
        std::lock_guard<std::recursive_mutex> l(gate_);
        const auto& s=model.symbols_;
        abi_.root=model.root_;
        abi_.family=s.family;
        abi_.type=s.get_object_type;
        abi_.connect=s.connect_lo;
        abi_.disconnect=s.disconnect_lo;
        abi_.connect_ki=s.connect_ki;
        abi_.disconnect_ki=s.disconnect_ki;
        abi_.integer=s.get_int;
        abi_.minimum=s.get_min;
        abi_.maximum=s.get_max;
        abi_.string=s.get_string;
        abi_.size=s.get_vstr_size;
        abi_.vector=s.get_vstr_vector;
        abi_.intSize=s.get_vint_size;
        abi_.intVector=s.get_vint_vector;
        abi_.setInteger=s.set_int;
        abi_.setString=s.set_string;
        abi_.invoke=s.invoke_action_lo;
        abi_.invoke_ki=s.invoke_action_ki;
    }
    ~NativeSettingsRpc(){std::lock_guard<std::recursive_mutex> l(gate_);disconnectAction();}
    NativeSettingsRpc(const NativeSettingsRpc&)=delete;NativeSettingsRpc& operator=(const NativeSettingsRpc&)=delete;
    bool initializeWorker(){auto init=reinterpret_cast<void(*)()>(dlsym(RTLD_DEFAULT,"cspOsalInitThread"));if(!init)return false;init();return true;}
    bool policy(){std::lock_guard<std::recursive_mutex> l(gate_);return model_&&model_->policy();}
    bool ownership(unsigned& revision){
        std::lock_guard<std::recursive_mutex> l(gate_);if(!model_||!model_->healthy())return false;
        std::lock_guard<std::mutex> events(model_->mutex_);revision=model_->revision_;return !model_->invalid_;
    }
    // Live hardware/firmware capability probe for multi-model menu discovery.
    // Returns false when the TV lacks the RPC key or hardware capability gate
    // (or when the contract is prohibited/unimplemented), independent of
    // transient mode states (e.g. WifiConnect stays supported while on Ethernet).
    bool supported(native_settings::Contract id){
        using namespace native_settings;
        const auto* d=descriptor(id);if(!d||!abi_.root||!abi_.type)return false;
        if(d->kind==Kind::Prohibited||d->kind==Kind::Unqualified)return false;
        std::lock_guard<std::recursive_mutex> l(gate_);
        if(d->kind==Kind::Scalar){
            if(abi_.type(abi_.root,d->key)!=1)return false;
            if(id==Contract::PictureMode&&abi_.type(abi_.root,"kilby.sl2.action.video.set.picture.adjustment")!=5)return false;
            if(id==Contract::DolbyAtmos&&!dolbyAtmosSupported())return false;
            if(const CapabilityGate* gate=contractCapabilityGate(id))return gateAllowed(*gate);
            return true;
        }
        if(id==Contract::ParentalLock)return abi_.type(abi_.root,d->key)==1;
        if(id==Contract::NetworkStatus)return abi_.type(abi_.root,d->key)==1;
        if(id==Contract::NetworkAddress)return abi_.type(abi_.root,d->key)==2;
        if(id==Contract::About){
            return abi_.type(abi_.root,"kilby.sl2.str.hisfactory.show.production.type")==2||
                   abi_.type(abi_.root,"kilby.sl2.str.hisfactory.customer.model")==2||
                   abi_.type(abi_.root,"kilby.sl2.str.hisfactory.chip.type")==2||
                   abi_.type(abi_.root,"kilby.sl2.str.hisfactory.software.show.version")==2||
                   abi_.type(abi_.root,"kilby.sl2.str.software.update.current.version")==2;
        }
        if(id==Contract::ResetPicture||id==Contract::ResetSound)return abi_.type(abi_.root,d->key)==5;
        if(id==Contract::InputLocks)return abi_.type(abi_.root,d->key)==2&&abi_.type(abi_.root,"kilby.sl2.vstr.source.input.name")==4;
        if(contractRequiresBluetooth(id))return bluetoothHardwareSupported()&&abi_.type(abi_.root,"kilby.sl2.i32.bluetooth.enum.status")==1;
        if(id==Contract::NetworkScan)return networkModeSupported(2)&&abi_.type(abi_.root,d->key)==1;
        if(id==Contract::WiredDhcp||id==Contract::WiredStatic||id==Contract::WirelessMode||id==Contract::WifiConnect){
            return networkModeSupported(contractNetworkModeRequirement(id))&&
                   abi_.type(abi_.root,"kilby.sl2.i32.network.enum.networking")==1&&
                   abi_.type(abi_.root,d->key)==5;
        }
        if(id==Contract::ManualTune||id==Contract::AutoTune){
            return ausDvbtTuningProfileReady()&&tuningActionsPresent(id==Contract::ManualTune);
        }
        return false;
    }
    bool read(native_settings::Contract id,native_settings::Snapshot& out){
        using namespace native_settings;out=Snapshot();const auto* d=descriptor(id);if(!d)return false;
        std::lock_guard<std::recursive_mutex> l(gate_);
        if(d->kind==Kind::Scalar){
            Connection c(*this,d->key);
            if(!abi_.integer||!abi_.minimum||!abi_.maximum||!attach(d->key,1,nullptr,c.access))return false;
            out.value=abi_.integer(c.access);out.minimum=abi_.minimum(c.access);out.maximum=abi_.maximum(c.access);
            out.available=out.minimum<=out.value&&out.value<=out.maximum&&populateScalarChoices(id,out);
        }else if(id==Contract::ParentalLock){
            if(!number(d->key,out.value))return false;
            out.display=out.value==0?"Off":out.value==1?"On":("Mode "+std::to_string(out.value));
            out.available=true;
        }else if(id==Contract::ResetPicture||id==Contract::ResetSound){
            if(!abi_.root||!abi_.type||abi_.type(abi_.root,d->key)!=5)return false;
            out.display="Restore defaults";out.available=true;
        }else if(id==Contract::NetworkStatus){
            if(!number(d->key,out.value))return false;
            const char* label=networkLinkLabel(out.value);
            std::string status=label?std::string(label):("Status "+std::to_string(out.value));
            int mode=0;
            if(number("kilby.sl2.i32.network.enum.networking",mode)){
                if(mode==1)status="Ethernet: "+status;
                else if(mode==2){
                    std::string ssid;
                    if(text("kilby.sl2.str.network.ssid",ssid,32)&&!ssid.empty()&&safeText(ssid,32))
                        status="Wi-Fi ("+ssid+"): "+status;
                    else status="Wi-Fi: "+status;
                }
            }
            if(status.size()>160)status.resize(160);
            out.display=status;out.available=true;
        }else if(id==Contract::NetworkAddress){out.available=text(d->key,out.display,64);}
        else if(id==Contract::About){
            std::string modelName,chip,firmware;
            if(!text("kilby.sl2.str.hisfactory.show.production.type",modelName,48)||modelName.empty())
                text("kilby.sl2.str.hisfactory.customer.model",modelName,48);
            text("kilby.sl2.str.hisfactory.chip.type",chip,32);
            if(!text("kilby.sl2.str.hisfactory.software.show.version",firmware,64)||firmware.empty())
                text("kilby.sl2.str.software.update.current.version",firmware,64);
            std::string summary;
            for(const std::string* part:{&modelName,&chip,&firmware}){
                if(part->empty()||!safeText(*part,64))continue;
                if(!summary.empty())summary+=" | ";
                summary+=*part;
            }
            if(summary.size()>160)summary.resize(160);
            out.display=summary;out.available=!out.display.empty();
        }else if(id==Contract::NetworkScan){
            if(!networkModeSupported(2))return false;
            int state=-1;
            if(!number(d->key,state)||state<0||state>4)return false;
            out.value=state;out.display=state==1?"Scanning":"Ready";out.available=true;
        }else if(id==Contract::WiredDhcp||id==Contract::WiredStatic||id==Contract::WirelessMode||id==Contract::WifiConnect){
            if(!networkModeSupported(contractNetworkModeRequirement(id)))return false;
            int mode=-1;
            if(!number("kilby.sl2.i32.network.enum.networking",mode)||mode<0||mode>2)return false;
            if(id==Contract::WifiConnect&&mode!=2)return false;
            out.value=mode;
            if(id==Contract::WifiConnect)out.securityModes={0,1,2,3,4,5,6,8,9,10,13};
            out.display=mode==1?"Ethernet":mode==2?"Wi-Fi":"Off";
            out.available=true;
        }else if(contractRequiresBluetooth(id)){
            if(!bluetoothHardwareSupported())return false;
            int status=-1;
            if(!number("kilby.sl2.i32.bluetooth.enum.status",status)||status<0||status>3)return false;
            out.value=status;
            out.display=status==0?"On":status==1?"Off":status==2?"Starting":"Not ready";
            std::vector<std::string> raw;
            if(!strings("kilby.sl2.vstr.bluetooth.device.list",raw,512,160)||raw.size()%4)return false;
            for(size_t i=0;i+3<raw.size();i+=4){
                const std::string& label=raw[i];const std::string& addr=raw[i+1];
                int profile=-1,state=-1;
                if(!boundedIdentity(addr)||!safeText(label,80)||!parseIntStrict(raw[i+2],profile)||!parseIntStrict(raw[i+3],state))continue;
                if(out.bluetoothDevices.size()>=128)break;
                BluetoothDevice dev;dev.address=addr;dev.label=label.empty()?addr:label;dev.profile=profile;dev.state=state;
                out.bluetoothDevices.push_back(dev);
            }
            out.available=true;
        }else if(id==Contract::InputLocks){
            std::string locked;std::vector<std::string> sources;
            if(!text(d->key,locked,10368)||!strings("kilby.sl2.vstr.source.input.name",sources,128,240)||sources.size()%4)return false;
            for(size_t i=0;i<sources.size();i+=4){std::string token=sources[i];for(char& c:token)if(c>='a'&&c<='z')c-=32;
                if(!sourceToken(token))return false;
                out.inputSources.push_back({token,sources[i+2]});}
            size_t at=0;while(at<locked.size()){size_t end=locked.find(',',at);if(end==std::string::npos)end=locked.size();std::string token=locked.substr(at,end-at);if(!sourceToken(token)||out.lockedSources.size()>=128)return false;out.lockedSources.push_back(token);at=end+1;}
            out.available=true;
        }else if(id==Contract::ManualTune){
            std::vector<std::string> channels;if(!strings("kilby.sl2.vstr.get.dvbt.channel.number",channels,256,160))return false;
            for(const auto& c:channels)if(boundedIdentity(c))out.tuningChannels.push_back({c,c});else return false;
            if(ausDvbtTuningProfileReady()&&tuningActionsPresent(true)){
                out.tunerProfile=TunerProfile::AustralianDvbt;
                out.country="AUS";
                out.tunerSource=11;
                out.display="Australian DVB-T";
            }
            out.available=true;
        }else if(id==Contract::AutoTune){
            if(!ausDvbtTuningProfileReady()||!tuningActionsPresent(false))return false;
            out.tunerProfile=TunerProfile::AustralianDvbt;
            out.country="AUS";
            out.tunerSource=11;
            out.display="Australian DVB-T";
            out.available=true;
        }else return false; // Includes PIN/password/challenge storage: no read path.
        return out.available;
    }
    bool readTuningProgress(int& running,int& progress){
        std::lock_guard<std::recursive_mutex> l(gate_);
        running=-1;progress=-1;
        if(!number("kilby.sl2.i32.channel.search.running",running))return false;
        int pct=-1;
        if(abi_.type&&abi_.type(abi_.root,"kilby.sl2.i32.channel.search.overall.progress")==1&&
           number("kilby.sl2.i32.channel.search.overall.progress",pct)&&pct>=0&&pct<=100){
            progress=pct;
        }
        return true;
    }
    bool readAccessPoints(std::vector<native_settings::AccessPoint>& out){
        using namespace native_settings;out.clear();
        std::lock_guard<std::recursive_mutex> l(gate_);
        std::vector<std::string> ssids,bssids;std::vector<int> encrypted,signals;
        if(!strings("kilby.sl2.vstr.network.access-points.ssid",ssids,128,64)||
           !strings("kilby.sl2.vstr.network.access-points.bssid",bssids,128,32)||
           !integers("kilby.sl2.vint32.network.access-points.encrypted",encrypted,128)||
           !integers("kilby.sl2.vint32.network.access-points.signal",signals,128))return false;
        const size_t n=ssids.size();
        if(bssids.size()!=n||encrypted.size()!=n||signals.size()!=n)return false;
        for(size_t i=0;i<n;++i){
            if(ssids[i].empty()||!safeText(ssids[i],32)||bssids[i].size()!=17||!safeText(bssids[i],17))continue;
            bool validMac=true;
            for(size_t j=0;j<17;++j){char c=bssids[i][j];if(j%3==2?c!=':':!((c>='0'&&c<='9')||(c>='a'&&c<='f')||(c>='A'&&c<='F'))){validMac=false;break;}}
            if(!validMac)continue;
            AccessPoint ap;ap.ssid=ssids[i];ap.bssid=bssids[i];ap.security=encrypted[i];ap.signal=signals[i];
            out.push_back(ap);
        }
        return true;
    }
    bool readNetworkState(int& networking,int& ipConfig,int& link,std::string& ip,std::string& ssid){
        std::lock_guard<std::recursive_mutex> l(gate_);
        networking=ipConfig=link=-1;ip.clear();ssid.clear();
        if(!number("kilby.sl2.i32.network.enum.networking",networking))return false;
        number("kilby.sl2.i32.network.enum.ip-config",ipConfig);
        number("kilby.sl2.i32.network.enum.link",link);
        text("kilby.sl2.str.network.ip-address",ip,64);
        text("kilby.sl2.str.network.ssid",ssid,32);
        return true;
    }
    bool readBluetoothPasskey(std::string& code){
        code.clear();
        std::lock_guard<std::recursive_mutex> l(gate_);
        std::vector<std::string> pin;
        if(!strings("kilby.sl2.vstr.bluetooth.pairing.passkey",pin,4,16)||pin.empty())return false;
        if(pin[0].size()!=6||pin[0].find_first_not_of("0123456789")!=std::string::npos)return false;
        code=pin[0];return true;
    }
    // Executes one freshly validated fixed-recipe stage. Admission runs under
    // the shared RPC gate AFTER attachment, immediately before the vendor call.
    // It must atomically reserve in-flight work against ownership revocation,
    // not merely check permission. No arbitrary Step/key overload.
    // setterStatus receives the raw numeric setter send status when one ran.
    template<class Admission>
    bool execute(const native_settings::Request& request,const native_settings::Snapshot& snapshot,
                 uint64_t now,unsigned stage,Tag tag,Admission admit,int* setterStatus=nullptr){
        using namespace native_settings;std::vector<Step> steps;
        const bool allowWifiSecret=request.id==Contract::WifiConnect;
        if(tag.generation!=request.generation||tag.sequence!=request.sequence||tag.stage!=stage||
           (!allowWifiSecret&&request.secretSize)||request.id==Contract::PinConfirm||request.id==Contract::ChangePin||
           !validateRequest(request,snapshot,now)||!recipe(request,steps,&snapshot)||stage>=steps.size())return false;
        const Step& s=steps[stage];if(s.arguments.size()>16)return false;
        for(const auto& a:s.arguments)if(a.size()>10368)return false;
        std::lock_guard<std::recursive_mutex> l(gate_);
        // Zero is a client send result, not backend application/settlement.
        if(s.type==StepType::Integer){Connection c(*this,s.key);if(!abi_.setInteger||!attach(s.key,1,nullptr,c.access)||!admit())return false;const int status=abi_.setInteger(c.access,s.integer);if(setterStatus)*setterStatus=status;return status==0;}
        if(s.type==StepType::String){Connection c(*this,s.key);if(!abi_.setString||s.arguments.size()!=1||!attach(s.key,2,nullptr,c.access)||!admit())return false;abi_.setString(c.access,s.arguments[0]);return true;}
        if(s.type==StepType::SecretString){
            if(!allowWifiSecret||std::strcmp(s.key,"kilby.sl2.str.network.encryption.passphrase")!=0)return false;
            if(request.secretSize>63||(request.secretSize&&!request.secret))return false;
            Connection c(*this,s.key);if(!abi_.setString||!attach(s.key,2,nullptr,c.access)||!admit())return false;
            struct Wiper {
                std::string value;
                ~Wiper(){if(!value.empty()){volatile char* p=&value[0];for(size_t i=0;i<value.size();++i)*p++=0;value.clear();}}
            } pass;
            if(request.secretSize)pass.value.assign(request.secret,request.secretSize);
            abi_.setString(c.access,pass.value);
            return true;
        }
        const bool isSourceAdmission=s.type==StepType::SourceAdmission&&std::strcmp(s.key,"kilby.sl2.action.source.channel.search")==0;
        if((s.type!=StepType::Action&&!isSourceAdmission)||!hasInvoke()||action_)return false;
        // StringThenIntegers remains disabled: textual Argument ABI does not
        // establish the SDK's typed mixed-argument conversion contract.
        action_.reset(new Action);action_->tag=tag;actionKey_=s.key;
        if(!attachObserver(s.key,5,action_.get(),actionAccess_)){disconnectAction();return false;}
        std::vector<lomodelapi::Argument> args;
        if(isSourceAdmission){
            uint64_t wallMs=uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count());
            if(wallMs<=lastAdmissionWallMs_)wallMs=lastAdmissionWallMs_+1;
            lastAdmissionWallMs_=wallMs;
            args.emplace_back(int8_t(0),std::to_string(wallMs));
        }else{
            for(size_t i=0;i<s.arguments.size();++i)args.emplace_back(int8_t(i),s.arguments[i]);
        }
        unsigned requestId=0;
        if(!admit()){disconnectAction();return false;}
        invokeAction(actionAccess_,requestId,args);
        {std::lock_guard<std::mutex> eventLock(action_->mutex);action_->request=requestId;}
        return true; // Submission only. An action result is not settlement.
    }
    // Strictly whitelisted fixed cleanup/pair steps (never arbitrary keys).
    template<class Admission>
    bool executeAuxiliaryStep(const native_settings::Step& s,Tag tag,Admission admit,int* setterStatus=nullptr){
        using namespace native_settings;
        if(!s.key)return false;
        std::lock_guard<std::recursive_mutex> l(gate_);
        const bool isZeroInt=s.type==StepType::Integer&&s.integer==0&&(
            std::strcmp(s.key,"kilby.sl2.i32.network.enum.access-points.search")==0||
            std::strcmp(s.key,"kilby.sl2.i32.channel.search.dialog.manual.open")==0||
            std::strcmp(s.key,"kilby.sl2.i32.servicemode.tunerinfo.enable")==0);
        if(isZeroInt){
            Connection c(*this,s.key);if(!abi_.setInteger||!attach(s.key,1,nullptr,c.access)||!admit())return false;
            const int status=abi_.setInteger(c.access,0);if(setterStatus)*setterStatus=status;return status==0;
        }
        const bool isBtStop=s.type==StepType::Action&&std::strcmp(s.key,"kilby.sl2.action.bluetooth.search.stop")==0&&s.arguments.empty();
        const bool isBtPair=s.type==StepType::Action&&std::strcmp(s.key,"kilby.sl2.action.bluetooth.pair.choose")==0&&s.arguments.size()==1&&(s.arguments[0]=="0"||s.arguments[0]=="1");
        const bool isTuneStop=s.type==StepType::Action&&std::strcmp(s.key,"kilby.sl2.action.channel.search.stop")==0&&s.arguments.empty();
        const bool isTuneFinish=s.type==StepType::Action&&std::strcmp(s.key,"kilby.sl2.action.channel.search.finish")==0&&s.arguments.empty();
        if((!isBtStop&&!isBtPair&&!isTuneStop&&!isTuneFinish)||!hasInvoke()||action_)return false;
        action_.reset(new Action);action_->tag=tag;actionKey_=s.key;
        if(!attachObserver(s.key,5,action_.get(),actionAccess_)){disconnectAction();return false;}
        std::vector<lomodelapi::Argument> args;
        for(size_t i=0;i<s.arguments.size();++i)args.emplace_back(int8_t(i),s.arguments[i]);
        unsigned requestId=0;
        if(!admit()){disconnectAction();return false;}
        invokeAction(actionAccess_,requestId,args);
        {std::lock_guard<std::mutex> eventLock(action_->mutex);action_->request=requestId;}
        return true;
    }
    bool pollAction(Tag tag,Observation& out){
        std::lock_guard<std::recursive_mutex> l(gate_);if(!action_||!(action_->tag==tag))return false;
        std::lock_guard<std::mutex> e(action_->mutex);if(action_->invalid)return false;
        while(!action_->events.empty()){Observation event=action_->events.front();action_->events.pop_front();if(event.request==action_->request&&event.tag==tag){out=event;return true;}}return false;
    }
    // Only after independently observed action settlement, or transport teardown.
    void releaseAction(){std::lock_guard<std::recursive_mutex> l(gate_);disconnectAction();}
};
