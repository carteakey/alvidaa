// SPDX-License-Identifier: MIT
#include "../native_settings_rpc.hpp"
#include "../native_settings_adapter.hpp"
#include "../native_settings_controller.hpp"
#include <cassert>
#include <map>
#include <set>
#include <iostream>
#include <stdexcept>
using namespace native_settings;
static void openCategory(Controller& ui, Category category){
    const auto rows=ui.rows();
    for(size_t i=0;i<rows.size();++i){
        if(rows[i].label==categoryName(category)){ui.activate(i);return;}
    }
    assert(false);
}
// Deterministic host-only pauses, independent of the shared RPC gate.
struct RpcPause {
    std::mutex mutex;std::condition_variable cv;unsigned remaining=0;bool entered=false,released=false;
    void arm(unsigned calls=1){std::lock_guard<std::mutex> l(mutex);remaining=calls;entered=released=false;}
    void hit(){std::unique_lock<std::mutex> l(mutex);if(!remaining||--remaining)return;entered=true;cv.notify_all();cv.wait(l,[&]{return released;});}
    void wait(){std::unique_lock<std::mutex> l(mutex);assert(cv.wait_for(l,std::chrono::seconds(2),[&]{return entered;}));}
    void release(){std::lock_guard<std::mutex> l(mutex);released=true;cv.notify_all();}
};
struct FakeModel;
struct Object {virtual ~Object(){}FakeModel* owner=nullptr;std::string key,text;int value=40,min=0,max=100;std::vector<std::string> vector;std::vector<int> ivector;lomodelapi::Observer* observer=nullptr;};
struct FakeModel {
    std::recursive_mutex gate;std::map<std::string,Object> objects;std::set<std::string> missingKeys;std::vector<std::string> reads,writes;std::vector<lomodelapi::Argument> args;
    RpcPause attachment,setter;bool throwSetter=false;int sendStatus=0,actionError=0;
    bool allowed=true,apply=false,applyPictureMode=false,applyWorkflow=false;unsigned source=1;int lastValue=-1;lomodelapi::ObserverAction* observer=nullptr;
    std::vector<std::vector<std::string>> tableRows;bool tableInvalid=false;int tableCreated=0,tableDestroyed=0;
    struct FakeIter {FakeModel* owner;lomodelapi::ObserverTableIterator* obs;size_t pos;};
    Object& object(const std::string& key){Object& o=objects[key];o.owner=this;o.key=key;return o;}
    static int type(void* root,const std::string& key){auto& m=*static_cast<FakeModel*>(root);if(m.missingKeys.count(key))return 0;if(key.find(".table.")!=std::string::npos)return 6;if(key.find(".action.")!=std::string::npos)return 5;if(key.find(".vstr.")!=std::string::npos)return 4;if(key.find(".vint32.")!=std::string::npos)return 3;if(key.find(".str.")!=std::string::npos)return 2;return 1;}
    static int connect(void* root,const std::string& key,lomodelapi::Observer* observer,void*& access){auto& m=*static_cast<FakeModel*>(root);if(m.missingKeys.count(key))return -1;m.attachment.hit();Object& o=m.object(key);o.observer=observer;access=&o;m.reads.push_back(key);return 0;}
    static void disconnect(void*,const std::string&,lomodelapi::Observer*,void* access){static_cast<Object*>(access)->observer=nullptr;}
    static int integer(void* p){return static_cast<Object*>(p)->value;}
    static int minimum(void* p){return static_cast<Object*>(p)->min;}
    static int maximum(void* p){return static_cast<Object*>(p)->max;}
    static void text(void* p,std::string& s){s=static_cast<Object*>(p)->text;}
    static void size(void* p,int& n){n=int(static_cast<Object*>(p)->vector.size());}
    static void vector(void* p,std::vector<std::string>& v){v=static_cast<Object*>(p)->vector;}
    static void intSize(void* p,int& n){n=int(static_cast<Object*>(p)->ivector.size());}
    static void intVector(void* p,std::vector<int>& v){v=static_cast<Object*>(p)->ivector;}
    static int setInteger(void* p,int n){auto& o=*static_cast<Object*>(p);o.owner->setter.hit();o.owner->writes.push_back(o.key);o.owner->lastValue=n;if(o.owner->throwSetter)throw std::runtime_error("uncertain setter");if(o.owner->sendStatus)return o.owner->sendStatus;if(o.owner->apply)o.value=n;return 0;}
    static void setString(void* p,const std::string& s){auto& o=*static_cast<Object*>(p);o.owner->writes.push_back(o.key);o.text=s;}
    static void* createTableLo(void* p,const lomodelapi::IteratorType&,lomodelapi::ObserverTableIterator* obs,const std::vector<lomodelapi::TableSelection>&,const std::vector<int>&,const std::vector<lomodelapi::TableOrder>&){
        auto& o=*static_cast<Object*>(p);++o.owner->tableCreated;
        auto* it=new FakeIter{o.owner,obs,0};return it;
    }
    static void destroyTableLo(void* p,void* iter){auto& o=*static_cast<Object*>(p);++o.owner->tableDestroyed;delete static_cast<FakeIter*>(iter);}
    static void tableTotalCount(void* iter){
        auto* it=static_cast<FakeIter*>(iter);
        if(it->owner->tableInvalid){it->obs->invalidated();return;}
        it->obs->notifyTotalCount(int(it->owner->tableRows.size()));
    }
    static void tableReadNextRows(void* iter,int count){
        auto* it=static_cast<FakeIter*>(iter);
        if(it->owner->tableInvalid){it->obs->invalidated();return;}
        std::vector<const std::vector<std::string>*> chunk;
        for(int i=0;i<count&&it->pos<it->owner->tableRows.size();++i,++it->pos)chunk.push_back(&it->owner->tableRows[it->pos]);
        it->obs->notifyReadRowChunk(chunk);
    }
    static void invoke(void* p,unsigned& request,const std::vector<lomodelapi::Argument>& args){
        auto& o=*static_cast<Object*>(p);o.owner->args=args;o.owner->writes.push_back(o.key);request=71;
        auto* observer=dynamic_cast<lomodelapi::ObserverAction*>(o.observer);assert(observer);o.owner->observer=observer;
        observer->result(70,{});
        if(o.owner->actionError){observer->error(71,o.owner->actionError);return;}
        if(o.owner->applyPictureMode&&o.key=="kilby.sl2.action.video.set.picture.adjustment"&&!args.empty())
            o.owner->object("kilby.sl2.i32.video.enum.picture.adjustment").value=std::stoi(args[0].value);
        if(o.owner->applyWorkflow){
            if(o.key=="kilby.sl2.action.network.wireless.set"){
                if(!o.owner->object("kilby.sl2.str.network.ssid").text.empty())o.owner->object("kilby.sl2.i32.network.enum.link").value=10;
            }else if(o.key=="kilby.sl2.action.bluetooth.enable")o.owner->object("kilby.sl2.i32.bluetooth.enum.status").value=0;
            else if(o.key=="kilby.sl2.action.bluetooth.disable")o.owner->object("kilby.sl2.i32.bluetooth.enum.status").value=1;
            else if(o.key=="kilby.sl2.action.bluetooth.pair.choose"&&!args.empty()&&args[0].value=="1"){
                auto& devs=o.owner->object("kilby.sl2.vstr.bluetooth.device.list").vector;
                for(size_t i=0;i+3<devs.size();i+=4)if(devs[i+3]=="0")devs[i+3]="1";
                o.owner->object("kilby.sl2.vstr.bluetooth.pairing.passkey").vector.clear();
            }else if(o.key=="kilby.sl2.action.bluetooth.device.delete"&&!args.empty()){
                auto& devs=o.owner->object("kilby.sl2.vstr.bluetooth.device.list").vector;
                std::vector<std::string> kept;
                for(size_t i=0;i+3<devs.size();i+=4)if(devs[i+1]!=args[0].value)kept.insert(kept.end(),devs.begin()+long(i),devs.begin()+long(i+4));
                devs=kept;
            }else if(o.key=="kilby.sl2.action.channel.search.start"){
                o.owner->object("kilby.sl2.i32.channel.search.running").value=1;
            }else if(o.key=="kilby.sl2.action.channel.search.stop"){
                o.owner->object("kilby.sl2.i32.channel.search.running").value=0;
            }else if(o.key=="kilby.sl2.action.source.input.rename"&&args.size()>=2){
                auto& names=o.owner->object("kilby.sl2.vstr.source.input.name").vector;
                for(size_t i=0;i+3<names.size();i+=4)if(names[i]==args[0].value)names[i+2]=args[1].value;
            }else if(o.key=="kilby.sl2.action.servicelist.set.service.attribute"&&args.size()>=3){
                const int code=std::stoi(args[1].value);const bool enable=args[2].value=="1";
                const int dtv=o.owner->object("kilby.sl2.i32.system.current.dtv.standard").value;
                int bit=0;
                if(dtv==3){if(code==16)bit=16;}
                else if(dtv==2){if(code==1)bit=1;else if(code==2)bit=2;else if(code==4)bit=4;}
                else if(dtv==1){if(code==1)bit=32;else if(code==2)bit=64;else if(code==0)bit=128;}
                for(auto& row:o.owner->tableRows){
                    if(row.size()>=7&&row[6]==args[0].value){
                        int attr=std::stoi(row[3]);
                        if(enable)attr|=bit;else attr&=~bit;
                        row[3]=std::to_string(attr);
                    }
                }
            }
        }
        observer->result(71,{}); // synchronous and stale callbacks
    }
    NativeSettingsRpc::Abi abi(){NativeSettingsRpc::Abi a;a.root=this;a.type=type;a.connect=connect;a.disconnect=disconnect;a.integer=integer;a.minimum=minimum;a.maximum=maximum;a.string=text;a.size=size;a.vector=vector;a.intSize=intSize;a.intVector=intVector;a.setInteger=setInteger;a.setString=setString;a.invoke=invoke;a.createTableLo=createTableLo;a.destroyTableLo=destroyTableLo;a.tableTotalCount=tableTotalCount;a.tableReadNextRows=tableReadNextRows;return a;}
    void value(int n){std::lock_guard<std::recursive_mutex> l(gate);object(controls[0].key).value=n;}
    size_t count(){std::lock_guard<std::recursive_mutex> l(gate);return writes.size();}
};
struct Transport:NativeSettingsRpc {
    FakeModel& model;
    explicit Transport(FakeModel& m):NativeSettingsRpc(m.abi(),m.gate),model(m){}
    bool initializeWorker(){return true;}
    bool policy(){std::lock_guard<std::recursive_mutex> l(model.gate);return model.allowed;}
    bool ownership(unsigned& revision){std::lock_guard<std::recursive_mutex> l(model.gate);revision=model.source;return true;}
};
static Snapshot admitted(){Snapshot s;s.available=s.qualified=true;s.revision=1;s.expires=settingsMonotonicMs()+1000;s.minimum=0;s.maximum=100;s.value=40;return s;}
static Request request(Contract id,uint64_t sequence=1){Request r;r.id=id;r.generation=1;r.sequence=sequence;r.revision=1;r.value=41;return r;}
static void transportTests(){
    { // Numeric send failures are not successful submissions.
        FakeModel rejected;Transport transport(rejected);rejected.apply=true;
        Snapshot state=admitted();Request attempt=request(Contract::Volume);
        NativeSettingsRpc::Tag tag;tag.generation=tag.sequence=1;
        for(int status:{-11,-22}){
            rejected.sendStatus=status;
            assert(!transport.execute(attempt,state,settingsMonotonicMs(),0,tag,[]{return true;}));
            assert(rejected.object(controls[0].key).value==40);
        }
        rejected.sendStatus=0;
        assert(transport.execute(attempt,state,settingsMonotonicMs(),0,tag,[]{return true;}));
        // This fixture explicitly applies; production zero alone is not completion.
        assert(rejected.object(controls[0].key).value==41);
    }
    FakeModel model;Transport rpc(model);Snapshot s;
    assert(rpc.read(Contract::Volume,s)&&s.value==40&&s.minimum==0&&s.maximum==100);
    assert(!rpc.read(Contract::ChangePin,s)&&!rpc.read(Contract::PinConfirm,s)&&!rpc.read(Contract::WifiConnect,s));
    model.object("kilby.sl2.str.network.ip-address").text="192.0.2.2";
    assert(rpc.read(Contract::NetworkAddress,s)&&s.display=="192.0.2.2");
    model.object("kilby.sl2.str.network.ip-address").text=std::string(65,'a');assert(!rpc.read(Contract::NetworkAddress,s));
    model.object("kilby.sl2.vstr.get.dvbt.channel.number").vector={"6","7"};
    assert(rpc.read(Contract::ManualTune,s)&&s.tuningChannels.size()==2&&!s.qualified&&s.tunerProfile==TunerProfile::Unqualified);
    model.object("kilby.sl2.vstr.get.dvbt.channel.number").vector.resize(257);assert(!rpc.read(Contract::ManualTune,s));
    s=admitted();Request r=request(Contract::Volume);NativeSettingsRpc::Tag tag;tag.generation=tag.sequence=1;
    unsigned admissions=0;const auto deny=[&]{++admissions;return false;};
    assert(!rpc.execute(r,s,settingsMonotonicMs(),0,tag,deny)&&admissions==1&&model.count()==0);
    assert(rpc.execute(r,s,settingsMonotonicMs(),0,tag,[]{return true;}));assert(model.lastValue==41&&model.writes.back()==controls[0].key);
    tag.sequence=2;assert(!rpc.execute(r,s,settingsMonotonicMs(),0,tag,[]{return true;}));tag.sequence=1;
    r=request(Contract::InputLocks);s.inputSources.push_back({"HDMI1","HDMI 1"});s.lockedSources={"OPAPP"};r.target="HDMI1";r.enabled=true;
    assert(!rpc.execute(r,s,settingsMonotonicMs(),0,tag,deny)&&admissions==2&&model.count()==1);
    assert(rpc.execute(r,s,settingsMonotonicMs(),0,tag,[]{return true;}));assert(model.object(descriptor(r.id)->key).text=="OPAPP,HDMI1");
    r=request(Contract::PictureMode);r.value=2;s.choices={{2,"Cinema"}};
    assert(!rpc.execute(r,s,settingsMonotonicMs(),0,tag,deny)&&admissions==3&&model.count()==2);
    assert(rpc.execute(r,s,settingsMonotonicMs(),0,tag,[]{return true;}));assert(model.args.size()==3);
    assert(model.args[0].value=="2"&&model.args[1].value=="1"&&model.args[2].value=="1");
    for(unsigned i=0;i<3;++i)assert(model.args[i].index==int(i)&&model.args[i].reserved_type==0&&model.args[i].reserved_flags==0);
    NativeSettingsRpc::Observation event;auto stale=tag;stale.stage=1;assert(!rpc.pollAction(stale,event));
    assert(rpc.pollAction(tag,event)&&event.request==71&&!event.error&&event.tag==tag);
    assert(!rpc.pollAction(tag,event));model.observer->error(71,9);assert(rpc.pollAction(tag,event)&&event.error&&event.code==9);
    rpc.releaseAction();
    r=request(Contract::PinConfirm);r.secret=reinterpret_cast<const char*>(1);r.secretSize=4;assert(!rpc.execute(r,s,settingsMonotonicMs(),0,tag,[]{return true;}));
    for(const auto& key:model.reads)assert(key.find("parental.lock.pin")==std::string::npos&&key.find("passphrase")==std::string::npos);
}
typedef NativeSettingsAdapter<Transport> Service;
static Snapshot awaitRead(Service& service,Contract id,uint64_t epoch=1){
    Snapshot s;for(int i=0;i<100;++i){service.ownership(true,epoch);if(service.read(id,s))return s;std::this_thread::sleep_for(std::chrono::milliseconds(5));}assert(false);return s;
}
static Completion awaitCompletion(Service& service,Request r,uint64_t epoch=1){
    Completion c;for(int i=0;i<100;++i){service.ownership(true,epoch);if(service.poll(r.generation,r.sequence,c))return c;std::this_thread::sleep_for(std::chrono::milliseconds(5));}assert(false);return c;
}
static void adapterTests(){
    { // Stock bar: a returned non-zero legacy setter status settles as Failed.
        FakeModel rejected;rejected.sendStatus=-22;Transport transport(rejected);
        RpcQualification qualified;qualified.serializedWorkerReads=qualified.legacyScalarObservedWrites=true;
        Service failed(transport,qualified);Snapshot fresh=awaitRead(failed,Contract::Volume);
        Request attempt=request(Contract::Volume);attempt.revision=fresh.revision;
        assert(failed.submit(attempt,true));
        Completion result=awaitCompletion(failed,attempt);
        assert(result.result==Result::Failed&&result.settled&&result.setterStatus==-22&&rejected.count()==1);
        assert(rejected.object(controls[0].key).value==40);
        assert(failed.ownership(false,2));
    }
    { // Status 0 without the requested getter value inside the window settles as Failed.
        FakeModel unapplied;Transport transport(unapplied);
        RpcQualification qualified;qualified.serializedWorkerReads=qualified.legacyScalarObservedWrites=true;
        Service failed(transport,qualified);Snapshot fresh=awaitRead(failed,Contract::Volume);
        Request attempt=request(Contract::Volume);attempt.revision=fresh.revision;
        assert(failed.submit(attempt,true));Completion result;bool done=false;
        for(int i=0;i<500&&!done;++i){failed.ownership(true,1);done=failed.poll(attempt.generation,attempt.sequence,result);if(!done)std::this_thread::sleep_for(std::chrono::milliseconds(5));}
        assert(done&&result.result==Result::Failed&&result.settled&&result.setterStatus==0&&unapplied.count()==1);
    }
    FakeModel model;Transport rpc(model);RpcQualification q;q.serializedWorkerReads=q.legacyScalarObservedWrites=true;Service service(rpc,q);
    Snapshot s=awaitRead(service,Contract::Volume);assert(s.qualified);
    Snapshot unsupported=awaitRead(service,Contract::Colour);assert(!unsupported.qualified);
    Request r=request(Contract::Volume);r.revision=s.revision;
    assert(!service.submit(r,false));Request invalid=r;invalid.revision++;assert(!service.submit(invalid,true));
    invalid=r;invalid.value=101;assert(!service.submit(invalid,true));
    invalid.secret=reinterpret_cast<const char*>(1);invalid.secretSize=4;assert(!service.submit(invalid,true));
    invalid=r;invalid.id=Contract::WifiConnect;assert(!service.submit(invalid,true));
    assert(service.submit(r,true));assert(!service.submit(r,true));
    for(int i=0;i<100&&!model.count();++i)std::this_thread::sleep_for(std::chrono::milliseconds(5));
    assert(model.count()==1);
    Completion c;assert(!service.poll(9,9,c)&&!service.poll(r.generation,r.sequence,c)); // setter return != success
    model.value(41);c=awaitCompletion(service,r);assert(c.result==Result::Succeeded&&c.settled);
    assert(!service.submit(r,true)); // replay
    s=awaitRead(service,Contract::Volume);r=request(Contract::Volume,2);r.revision=s.revision;r.value=42;
    {std::lock_guard<std::recursive_mutex> l(model.gate);model.allowed=false;}
    assert(service.submit(r,true));c=awaitCompletion(service,r);assert(c.result==Result::Rejected&&model.count()==1);
    {std::lock_guard<std::recursive_mutex> l(model.gate);model.allowed=true;}
    service.ownership(false,2);service.ownership(true,2);Snapshot absent;assert(!service.read(Contract::Volume,absent)); // revoked epoch cannot revive
    s=awaitRead(service,Contract::Volume,3);r=request(Contract::Volume,3);r.revision=s.revision;r.value=43;
    {std::lock_guard<std::recursive_mutex> blockedRpc(model.gate);
     const uint64_t start=settingsMonotonicMs();
     assert(service.submit(r,true));assert(!service.cancel(99,99));assert(!service.cancel(r.generation,r.sequence));
     Completion pending;assert(!service.poll(r.generation,r.sequence,pending));
     assert(settingsMonotonicMs()-start<100); // callbacks cannot wait on the blocked RPC gate
    }
    c=awaitCompletion(service,r,3);assert(c.result==Result::Cancelled);
    s=awaitRead(service,Contract::Volume,3);r=request(Contract::Volume,4);r.revision=s.revision;r.value=44;assert(service.submit(r,true));
    for(int i=0;i<100&&model.count()<2;++i)std::this_thread::sleep_for(std::chrono::milliseconds(5));
    assert(model.count()==2);
    assert(!service.cancel(r.generation,r.sequence));
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    assert(!service.poll(r.generation,r.sequence,c)&&model.count()==2); // old baseline is NOT cancellation
    model.value(44); // authoritative apply observation in this ordered fake only
    for(int i=0;i<100&&model.count()<3;++i){service.ownership(true,3);std::this_thread::sleep_for(std::chrono::milliseconds(5));}
    assert(model.count()==3);
    model.value(41);c=awaitCompletion(service,r,3);assert(c.result==Result::Cancelled&&c.settled);
    s=awaitRead(service,Contract::Volume,3);r=request(Contract::Volume,5);r.revision=s.revision;r.value=45;
    {std::lock_guard<std::recursive_mutex> blockedRpc(model.gate);assert(service.submit(r,true));++model.source;}
    c=awaitCompletion(service,r,3);assert(c.result==Result::Rejected&&model.count()==3); // stale source receipt
    s=awaitRead(service,Contract::Volume,3);r=request(Contract::Volume,6);r.revision=s.revision;r.value=46;
    {std::lock_guard<std::recursive_mutex> blockedRpc(model.gate);assert(service.submit(r,true));service.ownership(false,4);}
    c=awaitCompletion(service,r,5);assert(c.result==Result::Rejected&&model.count()==3); // old epoch cannot authorize work
    service.revoke(100);service.revoke(100);assert(!service.pairChoice(1,1,100,true));
    // New persistent workflows cannot be enabled even with both legacy facts.
    for(const auto& d:descriptors())if(d.legacy<0){Request denied=request(d.id,100);assert(!service.submit(denied,true));}
    // No worker or reads by default; integration retains the nine-control lane.
    Service disabled(rpc);assert(!disabled.enabled());disabled.ownership(true,1);assert(!disabled.read(Contract::Volume,s));
}
static Completion awaitTerminal(Service& service,const Request& r){
    Completion c;for(int i=0;i<100;++i){if(service.poll(r.generation,r.sequence,c))return c;std::this_thread::sleep_for(std::chrono::milliseconds(5));}assert(false);return c;
}
enum class BoundaryLoss {Revoked,StaleEpoch,Cancelled,ExpiredCapability,ExpiredLease};
static void finalAdmissionRejected(BoundaryLoss loss){
    FakeModel model;Transport rpc(model);RpcQualification q;q.serializedWorkerReads=q.legacyScalarObservedWrites=true;Service service(rpc,q);
    const Snapshot s=awaitRead(service,Contract::Volume);Request r=request(Contract::Volume);r.revision=s.revision;
    model.attachment.arm(2); // operation read, then actual setter attachment
    assert(service.submit(r,true));model.attachment.wait();
    const uint64_t start=settingsMonotonicMs();
    switch(loss){
    case BoundaryLoss::Revoked:assert(service.ownership(false,2));break;
    case BoundaryLoss::StaleEpoch:assert(service.ownership(true,2));break;
    case BoundaryLoss::Cancelled:
        assert(!service.cancel(9,9));assert(!service.cancel(r.generation,r.sequence));break;
    case BoundaryLoss::ExpiredCapability:
        std::this_thread::sleep_for(std::chrono::milliseconds(275));
        assert(service.ownership(true,1)); // lease fresh, original capability expired
        break;
    case BoundaryLoss::ExpiredLease:std::this_thread::sleep_for(std::chrono::milliseconds(525));break;
    }
    if(loss!=BoundaryLoss::ExpiredCapability&&loss!=BoundaryLoss::ExpiredLease)assert(settingsMonotonicMs()-start<100);
    Request replacement=r;++replacement.sequence;assert(!service.submit(replacement,true));
    model.attachment.release();
    const Completion c=awaitTerminal(service,r);
    assert(c.settled&&(c.result==Result::Rejected||c.result==Result::Cancelled));
    assert(model.count()==0); // acknowledged revocation must precede ZERO writes
    assert(service.ownership(false,3));
}
static void admittedRevocation(){
    FakeModel model;Transport rpc(model);RpcQualification q;q.serializedWorkerReads=q.legacyScalarObservedWrites=true;Service service(rpc,q);
    Snapshot s=awaitRead(service,Contract::Volume);Request r=request(Contract::Volume);r.revision=s.revision;
    model.setter.arm();assert(service.submit(r,true));model.setter.wait();
    const uint64_t start=settingsMonotonicMs();
    assert(!service.ownership(false,2)); // admitted, but setter has not written yet
    assert(!service.cancel(r.generation,r.sequence));Completion c;assert(!service.poll(r.generation,r.sequence,c));
    Request next=r;++next.sequence;assert(!service.submit(next,true));
    assert(settingsMonotonicMs()-start<100); // no UI callback waits for vendor call
    model.setter.release();assert(model.count()==1);
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    assert(!service.ownership(false,2)&&!service.poll(r.generation,r.sequence,c));
    assert(!service.cancel(r.generation,r.sequence)&&model.count()==1); // no rollback under revoked scope
    assert(!service.ownership(true,3)&&!service.submit(next,true)); // new epoch cannot discard pending work
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
    assert(!service.poll(r.generation,r.sequence,c)&&model.count()==1);
}
static void uncertainSetter(){
    FakeModel model;model.throwSetter=true;Transport rpc(model);RpcQualification q;q.serializedWorkerReads=q.legacyScalarObservedWrites=true;Service service(rpc,q);
    Snapshot s=awaitRead(service,Contract::Volume);Request r=request(Contract::Volume);r.revision=s.revision;
    model.setter.arm();assert(service.submit(r,true));model.setter.wait();model.setter.release();
    assert(model.count()==1);std::this_thread::sleep_for(std::chrono::milliseconds(60));
    Completion c;assert(!service.poll(r.generation,r.sequence,c));
    assert(!service.cancel(r.generation,r.sequence));assert(!service.ownership(false,2));
    Request next=r;++next.sequence;assert(!service.submit(next,true));
}
static void rollbackAdmissionRevoked(){
    FakeModel model;model.apply=true;Transport rpc(model);RpcQualification q;q.serializedWorkerReads=q.legacyScalarObservedWrites=true;Service service(rpc,q);
    Snapshot s=awaitRead(service,Contract::Volume);Request r=request(Contract::Volume);r.revision=s.revision;
    model.setter.arm();assert(service.submit(r,true));model.setter.wait();
    assert(!service.cancel(r.generation,r.sequence));model.attachment.arm(2);model.setter.release();
    model.attachment.wait(); // observed apply, but rollback is not yet admitted
    assert(!service.ownership(false,2));model.attachment.release();
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    Completion c;assert(!service.poll(r.generation,r.sequence,c)&&!service.cancel(r.generation,r.sequence));
    assert(model.count()==1&&!service.ownership(false,2));
}
static void reviewedScalarSurvivesSlowReview(){
    FakeModel model;model.apply=true;Transport rpc(model);RpcQualification q;q.serializedWorkerReads=q.legacyScalarObservedWrites=true;Service service(rpc,q);
    awaitRead(service,Contract::Brightness);
    Controller ui(service.callbacks([](void*,Contract){return true;},nullptr));
    ui.enter(settingsMonotonicMs());
    openCategory(ui,Category::Picture);
    auto rows=ui.rows();size_t row=rows.size();
    for(size_t i=0;i<rows.size();++i)if(rows[i].label=="Brightness"){row=i;break;}
    assert(row<rows.size());
    ui.activate(row);assert(ui.screen()==Controller::Screen::Scalar);
    ui.adjust(1);ui.adjust(1);ui.adjust(1);
    // Spend >1000ms (past a single snapshot TTL) across Scalar and Confirm while ticking.
    for(int i=0;i<24;++i){
        service.ownership(true,1);ui.tick(settingsMonotonicMs());
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }
    ui.activate(1);assert(ui.screen()==Controller::Screen::Confirm);
    for(int i=0;i<24;++i){
        service.ownership(true,1);ui.tick(settingsMonotonicMs());
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }
    ui.activate(0);assert(ui.pending()&&ui.screen()==Controller::Screen::Pending);
    for(int i=0;i<100&&ui.pending();++i){
        service.ownership(true,1);ui.tick(settingsMonotonicMs());
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    assert(!ui.pending()&&model.count()==1&&ui.screen()==Controller::Screen::Message);
    assert(ui.rows()[0].label=="Device confirmed the operation.");
    Snapshot after=awaitRead(service,Contract::Brightness);assert(after.value==43);
    // External change during review must still bump revision and refuse submission.
    ui.activate(0);assert(ui.screen()==Controller::Screen::Items);
    ui.activate(row);assert(ui.screen()==Controller::Screen::Scalar);
    ui.adjust(1);ui.activate(1);assert(ui.screen()==Controller::Screen::Confirm);
    {std::lock_guard<std::recursive_mutex> l(model.gate);model.object("kilby.sl2.i32.video.brightness").value=44;}
    for(int i=0;i<30;++i){
        service.ownership(true,1);ui.tick(settingsMonotonicMs());
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }
    ui.activate(0);assert(!ui.pending()&&model.count()==1&&ui.screen()==Controller::Screen::Message);
    assert(ui.suspend());
}
static void pictureSoundChoicesAndActions(){
    FakeModel model;
    model.object("kilby.sl2.i32.video.enum.picture.adjustment").value=1;
    model.object("kilby.sl2.i32.video.enum.picture.adjustment").min=0;
    model.object("kilby.sl2.i32.video.enum.picture.adjustment").max=11;
    model.object("kilby.sl2.i32.video.hdr.flag").value=0;
    model.object("kilby.sl2.i32.video.hdr.flag").min=0;
    model.object("kilby.sl2.i32.video.hdr.flag").max=3;
    model.object("kilby.sl2.i32.video.colour.intensity").value=50;
    model.object("kilby.sl2.i32.video.hue").min=-50;
    model.object("kilby.sl2.i32.video.hue").max=50;
    model.object("kilby.sl2.i32.video.hue").value=0;
    model.object("kilby.sl2.i32.video.color.space").min=0;
    model.object("kilby.sl2.i32.video.color.space").max=1;
    model.object("kilby.sl2.i32.video.color.space").value=1;
    model.object("kilby.sl2.i32.video.autodimming.video").min=0;
    model.object("kilby.sl2.i32.video.autodimming.video").max=4;
    model.object("kilby.sl2.i32.video.autodimming.video").value=1;
    model.object("kilby.sl2.i32.video.local.dimming.supported").value=0;
    model.object("kilby.sl2.i32.video.enum.low.blue.light.level").min=0;
    model.object("kilby.sl2.i32.video.enum.low.blue.light.level").max=4;
    model.object("kilby.sl2.i32.video.enum.low.blue.light.level").value=0;
    model.object("kilby.sl2.i32.video.low.blue.light.flag").value=2;
    model.object("kilby.sl2.i32.video.overscan").min=0;
    model.object("kilby.sl2.i32.video.overscan").max=1;
    model.object("kilby.sl2.i32.video.overscan").value=1;
    model.object("kilby.sl2.i32.sound.enum.adjust").min=0;
    model.object("kilby.sl2.i32.sound.enum.adjust").max=5;
    model.object("kilby.sl2.i32.sound.enum.adjust").value=0;
    model.object("kilby.sl2.i32.sound.spdif.mode").min=0;
    model.object("kilby.sl2.i32.sound.spdif.mode").max=6;
    model.object("kilby.sl2.i32.sound.spdif.mode").value=3;
    Transport rpc(model);
    // Hardware capability gate: LocalDimming fails closed when supported == 0.
    Snapshot gated;assert(!rpc.read(Contract::LocalDimming,gated));
    model.object("kilby.sl2.i32.video.local.dimming.supported").value=1;
    assert(rpc.read(Contract::LocalDimming,gated)&&gated.choices.size()==4);
    model.object("kilby.sl2.i32.video.local.dimming.supported").value=0;
    // LowBlueLight flag=0 unavailable; flag=1 gives 3 choices; flag=2 gives 5 choices.
    model.object("kilby.sl2.i32.video.low.blue.light.flag").value=0;
    assert(!rpc.read(Contract::LowBlueLight,gated));
    model.object("kilby.sl2.i32.video.low.blue.light.flag").value=1;
    assert(rpc.read(Contract::LowBlueLight,gated)&&gated.choices.size()==3);
    model.object("kilby.sl2.i32.video.low.blue.light.flag").value=2;
    assert(rpc.read(Contract::LowBlueLight,gated)&&gated.choices.size()==5);
    // ColourSpace filtered to model min..max (0..1 -> Auto, Native).
    assert(rpc.read(Contract::ColourSpace,gated)&&gated.choices.size()==2&&gated.choices[1].label=="Native");
    // Unknown HDR flag fails closed.
    model.object("kilby.sl2.i32.video.hdr.flag").value=4;
    assert(!rpc.read(Contract::PictureMode,gated));
    model.object("kilby.sl2.i32.video.hdr.flag").value=0;

    RpcQualification q;
    q.serializedWorkerReads=true;
    q.legacyScalarObservedWrites=true;
    q.pictureSoundScalarObservedWrites=true;
    Service service(rpc,q);

    // PictureMode SDR choices & Action invocation with delayed getter readback.
    Snapshot pm=awaitRead(service,Contract::PictureMode);
    assert(pm.qualified&&pm.choices.size()==8&&pm.choices[0].value==1&&pm.choices[0].label=="Standard");
    Controller ui(service.callbacks([](void*,Contract){return true;},nullptr));
    ui.enter(settingsMonotonicMs());
    openCategory(ui,Category::Picture);
    assert(ui.rows()[0].label=="Picture mode"&&ui.rows()[0].value=="Standard");
    assert(ui.step(0,1)&&ui.pending()); // Standard(1) -> Dynamic(0)
    for(int i=0;i<100&&model.count()==0;++i)std::this_thread::sleep_for(std::chrono::milliseconds(5));
    assert(model.count()==1&&model.writes.back()=="kilby.sl2.action.video.set.picture.adjustment");
    assert(model.args.size()==3&&model.args[0].value=="0"&&model.args[1].value=="1"&&model.args[2].value=="1");
    // Action result alone does NOT settle before getter reflects value 0.
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    service.ownership(true,1);ui.tick(settingsMonotonicMs());assert(ui.pending());
    {std::lock_guard<std::recursive_mutex> l(model.gate);model.object("kilby.sl2.i32.video.enum.picture.adjustment").value=0;}
    for(int i=0;i<100&&ui.pending();++i){service.ownership(true,1);ui.tick(settingsMonotonicMs());std::this_thread::sleep_for(std::chrono::milliseconds(10));}
    assert(!ui.pending()&&ui.takeNotice()=="Picture mode Dynamic"&&ui.rows()[0].value=="Dynamic");

    // PictureMode action error settles immediately as Failed and releases action observer.
    {std::lock_guard<std::recursive_mutex> l(model.gate);model.actionError=-7;}
    assert(ui.step(0,1)&&ui.pending()); // Dynamic(0) -> Cinema Day(3)
    for(int i=0;i<100&&ui.pending();++i){service.ownership(true,1);ui.tick(settingsMonotonicMs());std::this_thread::sleep_for(std::chrono::milliseconds(10));}
    Result stepRes=Result::Pending;int stepStat=0;
    assert(!ui.pending()&&ui.stepResult(stepRes,stepStat)&&stepRes==Result::Failed&&stepStat==-7);
    {std::lock_guard<std::recursive_mutex> l(model.gate);model.actionError=0;model.applyPictureMode=true;}
    // Subsequent write works cleanly after error release (and HDR Dolby Vision choices refresh revision).
    const uint64_t sdrRev=awaitRead(service,Contract::PictureMode).revision;
    {std::lock_guard<std::recursive_mutex> l(model.gate);model.object("kilby.sl2.i32.video.hdr.flag").value=2;model.object("kilby.sl2.i32.video.enum.picture.adjustment").value=3;}
    Snapshot dv;
    for(int i=0;i<100;++i){service.ownership(true,1);if(service.read(Contract::PictureMode,dv)&&dv.revision!=sdrRev)break;std::this_thread::sleep_for(std::chrono::milliseconds(15));}
    assert(dv.revision!=sdrRev&&dv.choices.size()==5&&dv.choices[0].label=="Dolby Vision Bright");

    // Overscan binary toggle wraps on both Left and Right.
    model.apply=true;
    awaitRead(service,Contract::Overscan);
    auto picRows=ui.rows();size_t overscanRow=picRows.size();
    for(size_t i=0;i<picRows.size();++i)if(picRows[i].label=="Overscan"){overscanRow=i;break;}
    assert(overscanRow<picRows.size()&&picRows[overscanRow].value=="On");
    assert(ui.step(overscanRow,1)&&ui.pending());
    for(int i=0;i<100&&ui.pending();++i){service.ownership(true,1);ui.tick(settingsMonotonicMs());std::this_thread::sleep_for(std::chrono::milliseconds(10));}
    assert(!ui.pending()&&ui.takeNotice()=="Overscan Off"&&ui.rows()[overscanRow].value=="Off");

    // SoundMode direct step + reviewed Confirm label formatting.
    awaitRead(service,Contract::SoundMode);
    ui.back();openCategory(ui,Category::Sound);
    auto soundRows=ui.rows();size_t soundModeRow=soundRows.size();
    for(size_t i=0;i<soundRows.size();++i)if(soundRows[i].label=="Sound mode"){soundModeRow=i;break;}
    assert(soundModeRow<soundRows.size()&&soundRows[soundModeRow].value=="Standard");
    assert(ui.step(soundModeRow,1)&&ui.pending());
    for(int i=0;i<100&&ui.pending();++i){service.ownership(true,1);ui.tick(settingsMonotonicMs());std::this_thread::sleep_for(std::chrono::milliseconds(10));}
    assert(!ui.pending()&&ui.takeNotice()=="Sound mode Speech"&&ui.rows()[soundModeRow].value=="Speech");
    ui.activate(soundModeRow);assert(ui.screen()==Controller::Screen::Scalar&&ui.rows()[0].value=="Speech");
    ui.adjust(1);assert(ui.rows()[0].value=="Late Night");
    ui.activate(1);assert(ui.screen()==Controller::Screen::Confirm&&ui.rows()[0].value=="Speech -> Late Night");
    ui.back();ui.back();

    // Colour & Tint sliders are qualified under pictureSoundScalarObservedWrites.
    assert(awaitRead(service,Contract::Colour).qualified);
    assert(awaitRead(service,Contract::Tint).qualified);

    // Non-Picture/Sound contracts and all workflows MUST remain unqualified and refused.
    for(const auto& d:descriptors()){
        if(d.legacy<0&&!pictureSoundScalar(d.id)){
            Request denied=request(d.id,900+unsigned(d.id));
            assert(!service.submit(denied,true));
        }
    }
    assert(ui.suspend());
}
static void systemCecAccessibilityAndReadOnly(){
    FakeModel model;model.apply=true;
    model.object("kilby.sl2.i32.cec.functionality").min=0;model.object("kilby.sl2.i32.cec.functionality").max=1;model.object("kilby.sl2.i32.cec.functionality").value=1;
    model.object("kilby.sl2.i32.basic.settings.enum.dvb.mode.subtitle").min=0;model.object("kilby.sl2.i32.basic.settings.enum.dvb.mode.subtitle").max=2;model.object("kilby.sl2.i32.basic.settings.enum.dvb.mode.subtitle").value=0;
    model.object("kilby.sl2.i32.tvservice.audiodescription.fader.mode").min=0;model.object("kilby.sl2.i32.tvservice.audiodescription.fader.mode").max=4;model.object("kilby.sl2.i32.tvservice.audiodescription.fader.mode").value=2;
    model.object("kilby.sl2.i32.tvservice.audiodescription.volume").min=0;model.object("kilby.sl2.i32.tvservice.audiodescription.volume").max=100;model.object("kilby.sl2.i32.tvservice.audiodescription.volume").value=50;
    model.object("kilby.sl2.i32.tts.rate").min=0;model.object("kilby.sl2.i32.tts.rate").max=4;model.object("kilby.sl2.i32.tts.rate").value=2;
    model.object("kilby.sl2.i32.tts.pitch").min=0;model.object("kilby.sl2.i32.tts.pitch").max=100;model.object("kilby.sl2.i32.tts.pitch").value=30;
    model.object("kilby.sl2.i32.datetime.format").min=0;model.object("kilby.sl2.i32.datetime.format").max=1;model.object("kilby.sl2.i32.datetime.format").value=0;
    model.object("kilby.sl2.i32.datetime.date.pattern").min=0;model.object("kilby.sl2.i32.datetime.date.pattern").max=2;model.object("kilby.sl2.i32.datetime.date.pattern").value=1;
    model.object("kilby.sl2.i32.timerfunctions.auto.sleep").min=0;model.object("kilby.sl2.i32.timerfunctions.auto.sleep").max=2;model.object("kilby.sl2.i32.timerfunctions.auto.sleep").value=0;
    model.object("kilby.sl2.i32.video.game.mode").min=0;model.object("kilby.sl2.i32.video.game.mode").max=1;model.object("kilby.sl2.i32.video.game.mode").value=0;
    model.object("kilby.sl2.i32.video.enum.instant.game.response").min=0;model.object("kilby.sl2.i32.video.enum.instant.game.response").max=2;model.object("kilby.sl2.i32.video.enum.instant.game.response").value=0;
    model.object("kilby.sl2.i32.video.instant.game.response.supported").value=0;
    model.object("kilby.sl2.i32.language.osd").min=0;model.object("kilby.sl2.i32.language.osd").max=76;model.object("kilby.sl2.i32.language.osd").value=1;
    model.object("kilby.sl2.i32.network.enum.link").value=10;
    model.object("kilby.sl2.i32.network.enum.networking").value=2;
    model.object("kilby.sl2.str.network.ssid").text="HomeNet";
    model.object("kilby.sl2.str.hisfactory.show.production.type").text="55U66GAVT";
    model.object("kilby.sl2.str.hisfactory.chip.type").text="MTK9602";
    model.object("kilby.sl2.str.hisfactory.software.show.version").text="V0000.09.09O.P1015";
    Transport rpc(model);
    Snapshot s;
    // InstantGameResponse fails closed when unsupported, exposes min..max choices when supported.
    assert(!rpc.read(Contract::InstantGameResponse,s));
    model.object("kilby.sl2.i32.video.instant.game.response.supported").value=1;
    assert(rpc.read(Contract::InstantGameResponse,s)&&s.choices.size()==3&&s.choices[2].label=="Medium");
    // NetworkStatus and About produce bounded human-readable summaries.
    assert(rpc.read(Contract::NetworkStatus,s)&&s.display=="Wi-Fi (HomeNet): Connected (DHCP)");
    assert(rpc.read(Contract::About,s)&&s.display=="55U66GAVT | MTK9602 | V0000.09.09O.P1015");

    RpcQualification q;
    q.serializedWorkerReads=true;
    q.pictureSoundScalarObservedWrites=true;
    q.systemCecAccessibilityScalarObservedWrites=true;
    Service service(rpc,q);
    assert(awaitRead(service,Contract::CecControl).qualified);
    assert(awaitRead(service,Contract::Subtitles).qualified);
    assert(awaitRead(service,Contract::AudioDescriptionMix).qualified);
    assert(awaitRead(service,Contract::AudioDescriptionVolume).qualified);
    assert(awaitRead(service,Contract::VoiceRate).qualified);
    assert(awaitRead(service,Contract::VoicePitch).qualified);
    assert(awaitRead(service,Contract::TimeFormat).qualified);
    assert(awaitRead(service,Contract::DateFormat).qualified);
    assert(awaitRead(service,Contract::AutoSleep).qualified);
    assert(awaitRead(service,Contract::GameMode).qualified);
    assert(awaitRead(service,Contract::InstantGameResponse).qualified);
    // Language table is populated and clamped by [min, max].
    Snapshot osd=awaitRead(service,Contract::OsdLanguage);
    assert(osd.qualified&&!osd.choices.empty());

    // Step HDMI-CEC control and AutoSleep through Controller.
    Controller ui(service.callbacks([](void*,Contract){return true;},nullptr));
    ui.enter(settingsMonotonicMs());
    openCategory(ui,Category::Inputs);
    auto inRows=ui.rows();
    assert(!inRows.empty()&&inRows[0].label=="HDMI-CEC control"&&inRows[0].value=="On");
    assert(ui.step(0,1)&&ui.pending());
    for(int i=0;i<100&&ui.pending();++i){service.ownership(true,1);ui.tick(settingsMonotonicMs());std::this_thread::sleep_for(std::chrono::milliseconds(10));}
    assert(!ui.pending()&&ui.takeNotice()=="HDMI-CEC control Off"&&ui.rows()[0].value=="Off");
    ui.back();
    openCategory(ui,Category::System);
    auto sysRows=ui.rows();size_t sleepRow=sysRows.size();
    for(size_t i=0;i<sysRows.size();++i)if(sysRows[i].label=="Automatic sleep"){sleepRow=i;break;}
    assert(sleepRow<sysRows.size()&&sysRows[sleepRow].value=="Off");
    assert(ui.step(sleepRow,1)&&ui.pending());
    for(int i=0;i<100&&ui.pending();++i){service.ownership(true,1);ui.tick(settingsMonotonicMs());std::this_thread::sleep_for(std::chrono::milliseconds(10));}
    assert(!ui.pending()&&ui.takeNotice()=="Automatic sleep 3 hours"&&ui.rows()[sleepRow].value=="3 hours");
    assert(ui.suspend());
}
static void workflowAdapterTests(){
    FakeModel model;model.apply=true;model.applyWorkflow=true;
    model.object("kilby.sl2.str.parental.lock.inputSource").text="";
    model.object("kilby.sl2.vstr.source.input.name").vector={"HDMI1","0","HDMI 1","Original","HDMI2","0","HDMI 2","Original"};
    model.object("kilby.sl2.i32.network.enum.networking").value=2;
    model.object("kilby.sl2.i32.network.enum.ip-config").value=0;
    model.object("kilby.sl2.i32.network.enum.link").value=5;
    model.object("kilby.sl2.str.network.ip-address").text="192.0.2.10";
    model.object("kilby.sl2.i32.network.enum.access-points.search").value=2;
    model.object("kilby.sl2.vstr.network.access-points.ssid").vector={"HomeNet","GuestOpen"};
    model.object("kilby.sl2.vstr.network.access-points.bssid").vector={"aa:bb:cc:dd:ee:01","aa:bb:cc:dd:ee:02"};
    model.object("kilby.sl2.vint32.network.access-points.encrypted").ivector={3,0};
    model.object("kilby.sl2.vint32.network.access-points.signal").ivector={85,60};
    model.object("kilby.sl2.vstr.bluetooth.support").vector={"BluetoothSupport","1"};
    model.object("kilby.sl2.i32.bluetooth.enum.status").value=1;
    model.object("kilby.sl2.vstr.bluetooth.device.list").vector={"BT Speaker","00:11:22:33:44:55","5","0","Remote","66:77:88:99:AA:BB","6","1"};
    model.object("kilby.sl2.vstr.bluetooth.pairing.passkey").vector={};
    Transport rpc(model);
    RpcQualification q;
    q.serializedWorkerReads=true;
    q.inputLockWrites=true;
    q.networkWorkflows=true;
    q.bluetoothWorkflows=true;
    q.bluetoothDiscoveryMs=60;
    Service service(rpc,q);

    // 1. InputLocks: lock HDMI1, verify readback, then unlock HDMI1.
    awaitRead(service,Contract::InputLocks);
    Controller ui(service.callbacks([](void*,Contract){return true;},nullptr));
    ui.enter(settingsMonotonicMs());
    openCategory(ui,Category::Inputs);
    auto rows=ui.rows();size_t lockRow=rows.size();
    for(size_t i=0;i<rows.size();++i)if(rows[i].label=="Input locks"){lockRow=i;break;}
    assert(lockRow<rows.size());
    ui.activate(lockRow);assert(ui.screen()==Controller::Screen::ManagedList);
    ui.activate(0);assert(ui.screen()==Controller::Screen::Confirm);
    ui.activate(0);assert(ui.pending());
    for(int i=0;i<100&&ui.pending();++i){service.ownership(true,1);ui.tick(settingsMonotonicMs());std::this_thread::sleep_for(std::chrono::milliseconds(10));}
    assert(!ui.pending()&&model.object("kilby.sl2.str.parental.lock.inputSource").text=="HDMI1");
    ui.back();ui.back();ui.back();

    // 2. Successful NetworkScan -> Controller::Screen::Networks -> WifiConnect with password.
    awaitRead(service,Contract::NetworkScan);awaitRead(service,Contract::WifiConnect);
    openCategory(ui,Category::Network);
    rows=ui.rows();size_t scanRow=rows.size();
    for(size_t i=0;i<rows.size();++i)if(rows[i].label=="Find wireless networks"){scanRow=i;break;}
    assert(scanRow<rows.size());
    ui.activate(scanRow);assert(ui.screen()==Controller::Screen::Confirm);
    ui.activate(0);assert(ui.pending());
    for(int i=0;i<100&&model.object("kilby.sl2.i32.network.enum.access-points.search").value!=1;++i)std::this_thread::sleep_for(std::chrono::milliseconds(5));
    {std::lock_guard<std::recursive_mutex> l(model.gate);model.object("kilby.sl2.i32.network.enum.access-points.search").value=2;}
    for(int i=0;i<100&&ui.pending();++i){service.ownership(true,1);ui.tick(settingsMonotonicMs());std::this_thread::sleep_for(std::chrono::milliseconds(10));}
    assert(!ui.pending()&&ui.screen()==Controller::Screen::Networks&&ui.rows().size()==2&&ui.rows()[0].label=="HomeNet");
    ui.activate(0);assert(ui.screen()==Controller::Screen::NetworkForm);
    // Enter 8-char password "abcdefgh" via Controller keyboard.
    ui.activate(2);assert(ui.screen()==Controller::Screen::Editor);
    for(size_t k=0;k<8;++k)ui.activate(k);
    ui.activate(ui.keyboardSize()-1);assert(ui.screen()==Controller::Screen::NetworkForm);
    awaitRead(service,Contract::WifiConnect);
    ui.activate(4);assert(ui.screen()==Controller::Screen::Confirm);
    ui.activate(0);assert(ui.pending());
    for(int i=0;i<200&&ui.pending();++i){service.ownership(true,1);ui.tick(settingsMonotonicMs());std::this_thread::sleep_for(std::chrono::milliseconds(10));}
    assert(!ui.pending()&&ui.screen()==Controller::Screen::Message&&ui.rows()[0].label=="Device confirmed the operation.");
    assert(model.object("kilby.sl2.str.network.ssid").text=="HomeNet");
    assert(model.object("kilby.sl2.str.network.encryption.passphrase").text=="abcdefgh");
    assert(model.object("kilby.sl2.str.network.bssid").text=="aa:bb:cc:dd:ee:01");

    // 3. Bluetooth: Enable -> Discover -> Pair with 6-digit PairDialog -> Forget through Controller.
    ui.enter(settingsMonotonicMs());
    openCategory(ui,Category::Sound);
    rows=ui.rows();size_t btRow=rows.size();
    for(size_t i=0;i<rows.size();++i)if(rows[i].label=="Bluetooth audio devices"){btRow=i;break;}
    assert(btRow<rows.size());
    awaitRead(service,Contract::Bluetooth);awaitRead(service,Contract::BluetoothEnable);
    ui.activate(btRow);assert(ui.screen()==Controller::Screen::ManagedList);
    // Enable Bluetooth (index 1).
    ui.activate(1);assert(ui.screen()==Controller::Screen::Confirm);
    ui.activate(0);assert(ui.pending());
    for(int i=0;i<100&&ui.pending();++i){service.ownership(true,1);ui.tick(settingsMonotonicMs());std::this_thread::sleep_for(std::chrono::milliseconds(10));}
    assert(!ui.pending()&&model.object("kilby.sl2.i32.bluetooth.enum.status").value==0);
    // Re-enter Bluetooth ManagedList -> Discover devices (index 0) runs search.start -> bounded window -> search.stop.
    ui.enter(settingsMonotonicMs());
    openCategory(ui,Category::Sound);
    awaitRead(service,Contract::Bluetooth);
    rows=ui.rows();btRow=rows.size();
    for(size_t i=0;i<rows.size();++i)if(rows[i].label=="Bluetooth audio devices"){btRow=i;break;}
    assert(btRow<rows.size());
    ui.activate(btRow);assert(ui.screen()==Controller::Screen::ManagedList);
    ui.activate(0);assert(ui.screen()==Controller::Screen::Confirm);
    ui.activate(0);assert(ui.pending());
    for(int i=0;i<200&&ui.pending();++i){service.ownership(true,1);ui.tick(settingsMonotonicMs());std::this_thread::sleep_for(std::chrono::milliseconds(10));}
    assert(!ui.pending()&&ui.screen()==Controller::Screen::ManagedList);
    assert(std::find(model.writes.begin(),model.writes.end(),"kilby.sl2.action.bluetooth.search.stop")!=model.writes.end());
    // Select BT Speaker (index 3 -> Pair), inject 6-digit passkey -> PairDialog -> Codes match -> Paired!
    awaitRead(service,Contract::BluetoothSelect);
    ui.activate(3);assert(ui.screen()==Controller::Screen::ManagedActions);
    ui.activate(0);assert(ui.screen()==Controller::Screen::Confirm);
    ui.activate(0);assert(ui.pending());
    for(int i=0;i<100&&std::find(model.writes.begin(),model.writes.end(),"kilby.sl2.action.bluetooth.device.select")==model.writes.end();++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    {std::lock_guard<std::recursive_mutex> l(model.gate);model.object("kilby.sl2.vstr.bluetooth.pairing.passkey").vector={"482910"};}
    for(int i=0;i<150&&ui.screen()!=Controller::Screen::PairDialog;++i){service.ownership(true,1);ui.tick(settingsMonotonicMs());std::this_thread::sleep_for(std::chrono::milliseconds(10));}
    assert(ui.screen()==Controller::Screen::PairDialog&&ui.rows()[0].value=="482910");
    ui.activate(1); // "Codes match" -> pairChoice(..., true) -> action.bluetooth.pair.choose ["1"]
    for(int i=0;i<150&&ui.pending();++i){service.ownership(true,1);ui.tick(settingsMonotonicMs());std::this_thread::sleep_for(std::chrono::milliseconds(10));}
    assert(!ui.pending()&&ui.screen()==Controller::Screen::ManagedList&&ui.rows()[3].value=="Paired");
    assert(model.object("kilby.sl2.vstr.bluetooth.device.list").vector[3]=="1");
    assert(ui.suspend());

    // 4. Direct adapter checks (monotonic generation >= 100): NetworkScan cancel, WiredDhcp/WiredStatic/WirelessMode, BluetoothDelete.
    Snapshot scanSnap=awaitRead(service,Contract::NetworkScan);assert(scanSnap.qualified);
    Request scanCancel=request(Contract::NetworkScan,10);scanCancel.generation=100;scanCancel.revision=scanSnap.revision;
    assert(service.submit(scanCancel,true));
    for(int i=0;i<100&&model.object("kilby.sl2.i32.network.enum.access-points.search").value!=1;++i)std::this_thread::sleep_for(std::chrono::milliseconds(5));
    assert(model.object("kilby.sl2.i32.network.enum.access-points.search").value==1);
    assert(!service.cancel(scanCancel.generation,scanCancel.sequence));
    Completion c=awaitCompletion(service,scanCancel);
    assert(c.result==Result::Cancelled&&c.settled&&model.object("kilby.sl2.i32.network.enum.access-points.search").value==0);

    Snapshot netSnap=awaitRead(service,Contract::WiredDhcp);
    Request wired=request(Contract::WiredDhcp,20);wired.generation=101;wired.revision=netSnap.revision;
    assert(service.submit(wired,true));
    c=awaitCompletion(service,wired);assert(c.result==Result::Succeeded&&model.object("kilby.sl2.i32.network.enum.networking").value==1);
    netSnap=awaitRead(service,Contract::WiredStatic);
    Request statReq=request(Contract::WiredStatic,21);statReq.generation=102;statReq.revision=netSnap.revision;
    statReq.network.address="192.0.2.50";statReq.network.mask="255.255.255.0";statReq.network.gateway="192.0.2.1";statReq.network.dns1="1.1.1.1";statReq.network.dns2="8.8.8.8";
    assert(service.submit(statReq,true));
    c=awaitCompletion(service,statReq);assert(c.result==Result::Succeeded&&model.object("kilby.sl2.i32.network.enum.ip-config").value==1&&model.object("kilby.sl2.str.network.ip-address").text=="192.0.2.50");
    netSnap=awaitRead(service,Contract::WirelessMode);
    Request wless=request(Contract::WirelessMode,22);wless.generation=103;wless.revision=netSnap.revision;
    assert(service.submit(wless,true));
    c=awaitCompletion(service,wless);assert(c.result==Result::Succeeded&&model.object("kilby.sl2.i32.network.enum.networking").value==2);

    Snapshot btSnap=awaitRead(service,Contract::BluetoothDelete);
    Request forget=request(Contract::BluetoothDelete,40);forget.generation=104;forget.revision=btSnap.revision;forget.target="00:11:22:33:44:55";forget.expectedState=1;
    assert(service.submit(forget,true));
    c=awaitCompletion(service,forget);assert(c.result==Result::Succeeded&&model.object("kilby.sl2.vstr.bluetooth.device.list").vector.size()==4);

    // 5. PIN, Tuning, ChannelEdit, SoftwareUpdate, FactoryReset remain strictly refused.
    for(auto blocked:{Contract::PinConfirm,Contract::ChangePin,Contract::ManualTune,Contract::AutoTune,Contract::ChannelEdit,Contract::ChannelAttributeSet,Contract::SoftwareUpdate,Contract::FactoryReset}){
        Request denied=request(blocked,500+unsigned(blocked));denied.generation=200;
        assert(!service.submit(denied,true));
    }
}
static void capabilityDiscoveryTests(){
    auto hasLabel=[](const std::vector<ViewRow>& rows,const std::string& label){
        for(const auto& r:rows)if(r.label==label)return true;
        return false;
    };
    auto hasChoice=[](const Snapshot& s,const std::string& label){
        for(const auto& c:s.choices)if(c.label==label)return true;
        return false;
    };

    // Model A: 55A7KAU-like profile (no local dimming, no overscan, no Filmmaker/PC/IMAX,
    // no TTS voice guide, missing BlockUnrated key, Wi-Fi-only networking capability [0,2],
    // DTS certified, eARC + headphone + Bluetooth supported).
    {
        FakeModel model;
        model.object("kilby.sl2.i32.video.hdr.flag").value=0;
        model.object("kilby.sl2.i32.video.enum.picture.adjustment").value=1;
        model.object("kilby.sl2.i32.video.filmmaker.mode.supported").value=0;
        model.object("kilby.sl2.i32.video.pc.mode.support.flag").value=0;
        model.object("kilby.sl2.i32.video.imax.mode.support.flag").value=0;
        model.object("kilby.sl2.i32.video.dolby.iq.mode.support.flag").value=0;
        model.object("kilby.sl2.i32.video.dolby.dark.ui.hide.flag").value=0;
        model.object("kilby.sl2.i32.video.local.dimming.supported").value=0;
        model.object("kilby.sl2.i32.video.overscan.supported").value=0;
        model.object("kilby.sl2.i32.video.low.blue.light.flag").value=2;
        model.object("kilby.sl2.i32.video.color.space.supported").value=1;
        model.object("kilby.sl2.i32.video.gamma.supported").value=2;
        model.object("kilby.sl2.i32.video.instant.game.response.supported").value=1;
        model.object("kilby.sl2.i32.sound.dts.cert.ver").value=3;
        model.object("kilby.sl2.i32.sound.headphone.supported").value=1;
        model.object("kilby.sl2.i32.cec.earc.support").value=1;
        model.object("kilby.sl2.i32.app.setting.tts.support").value=0;
        model.object("kilby.sl2.vint32.network.networking.capability").ivector={0,2};
        model.object("kilby.sl2.i32.network.enum.networking").value=2;
        model.object("kilby.sl2.i32.network.enum.link").value=5;
        model.object("kilby.sl2.vstr.bluetooth.support").vector={"BluetoothSupport","1"};
        model.object("kilby.sl2.i32.bluetooth.enum.status").value=0;
        model.missingKeys.insert("kilby.sl2.i32.parental.lock.unrated");

        Transport rpc(model);
        Snapshot s;
        assert(rpc.read(Contract::PictureMode,s)&&s.choices.size()==6);
        assert(!hasChoice(s,"Filmmaker")&&!hasChoice(s,"PC")&&hasChoice(s,"Cinema Night"));
        assert(rpc.read(Contract::DigitalAudioOut,s)&&hasChoice(s,"DTS Surround"));
        assert(rpc.read(Contract::Gamma,s)&&s.choices.size()==10);
        assert(rpc.read(Contract::LowBlueLight,s)&&s.choices.size()==5);
        assert(!rpc.supported(Contract::LocalDimming)&&!rpc.supported(Contract::Overscan));
        assert(!rpc.supported(Contract::VoiceGuide)&&!rpc.supported(Contract::VoiceRate));
        assert(!rpc.supported(Contract::BlockUnrated));
        assert(!rpc.supported(Contract::WiredDhcp)&&!rpc.supported(Contract::WiredStatic));
        assert(rpc.supported(Contract::NetworkScan)&&rpc.supported(Contract::WifiConnect));
        assert(rpc.supported(Contract::Bluetooth));

        // Eager capability sweep automatically hides unsupported items across categories.
        RpcQualification q;
        q.serializedWorkerReads=true;
        q.eagerCapabilityDiscovery=true;
        Service service(rpc,q);
        service.ownership(true,1);
        for(int i=0;i<150;++i){
            service.ownership(true,1);
            Snapshot probe;
            if(!service.read(Contract::LocalDimming,probe)&&probe.unsupported&&
               !service.read(Contract::VoiceGuide,probe)&&probe.unsupported&&
               !service.read(Contract::WiredDhcp,probe)&&probe.unsupported&&
               !service.read(Contract::BlockUnrated,probe)&&probe.unsupported)break;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        Controller ui(service.callbacks([](void*,Contract){return true;},nullptr));
        ui.enter(settingsMonotonicMs());
        openCategory(ui,Category::Picture);
        auto picRows=ui.rows();
        assert(hasLabel(picRows,"Picture mode")&&hasLabel(picRows,"Backlight")&&hasLabel(picRows,"HDMI gamma"));
        assert(!hasLabel(picRows,"Local dimming")&&!hasLabel(picRows,"Overscan"));

        ui.back();openCategory(ui,Category::Accessibility);
        auto accRows=ui.rows();
        assert(hasLabel(accRows,"High contrast menus")&&!hasLabel(accRows,"Voice guide")&&!hasLabel(accRows,"Voice guide rate"));

        ui.back();openCategory(ui,Category::Network);
        auto netRows=ui.rows();
        assert(hasLabel(netRows,"Find wireless networks")&&hasLabel(netRows,"Wireless setup"));
        assert(!hasLabel(netRows,"Ethernet (automatic)")&&!hasLabel(netRows,"Ethernet (manual IPv4)"));

        ui.back();openCategory(ui,Category::Parental);
        auto parRows=ui.rows();
        assert(hasLabel(parRows,"Age restriction")&&!hasLabel(parRows,"Block unrated programmes"));

        ui.back();openCategory(ui,Category::Support);
        auto supRows=ui.rows();
        assert(hasLabel(supRows,"Device information")&&!hasLabel(supRows,"Software update")&&!hasLabel(supRows,"Factory reset / reboot"));
        assert(ui.suspend());
    }

    // Model B: High-end OLED/IMAX + TTS + Dolby Vision IQ (dark hidden) + basic 4-step Gamma +
    // 3-step LowBlueLight + NO DTS + NO eARC + NO Headphone + NO Bluetooth + Dual Ethernet/Wi-Fi
    // currently on Ethernet (WifiConnect stays supported even while Ethernet is active!).
    {
        FakeModel model;
        model.object("kilby.sl2.i32.video.hdr.flag").value=1;
        model.object("kilby.sl2.i32.video.enum.picture.adjustment").value=10;
        model.object("kilby.sl2.i32.video.filmmaker.mode.supported").value=1;
        model.object("kilby.sl2.i32.video.imax.mode.support.flag").value=1;
        model.object("kilby.sl2.i32.video.dolby.iq.mode.support.flag").value=1;
        model.object("kilby.sl2.i32.video.dolby.dark.ui.hide.flag").value=1;
        model.object("kilby.sl2.i32.video.local.dimming.supported").value=1;
        model.object("kilby.sl2.i32.video.overscan.supported").value=1;
        model.object("kilby.sl2.i32.video.low.blue.light.flag").value=1;
        model.object("kilby.sl2.i32.video.color.space.supported").value=1;
        model.object("kilby.sl2.i32.video.gamma.supported").value=1;
        model.object("kilby.sl2.i32.video.instant.game.response.supported").value=1;
        model.object("kilby.sl2.i32.sound.dts.cert.ver").value=0;
        model.object("kilby.sl2.i32.sound.headphone.supported").value=0;
        model.object("kilby.sl2.i32.cec.earc.support").value=0;
        model.object("kilby.sl2.i32.app.setting.tts.support").value=1;
        model.object("kilby.sl2.vint32.network.networking.capability").ivector={0,1,2};
        model.object("kilby.sl2.i32.network.enum.networking").value=1; // Ethernet active right now
        model.object("kilby.sl2.vstr.bluetooth.support").vector={"BluetoothSupport","0"};
        model.object("kilby.sl2.i32.bluetooth.enum.status").value=1;

        Transport rpc(model);
        Snapshot s;
        assert(rpc.read(Contract::PictureMode,s)&&hasChoice(s,"Filmmaker")&&hasChoice(s,"IMAX Cinema"));
        model.object("kilby.sl2.i32.video.hdr.flag").value=2;
        model.object("kilby.sl2.i32.video.enum.picture.adjustment").value=14;
        assert(rpc.read(Contract::PictureMode,s)&&hasChoice(s,"Dolby Vision IQ")&&!hasChoice(s,"Dolby Vision Dark")&&!hasChoice(s,"Dolby Vision Bright"));
        assert(rpc.read(Contract::Gamma,s)&&s.choices.size()==4);
        assert(rpc.read(Contract::LowBlueLight,s)&&s.choices.size()==3);
        assert(rpc.read(Contract::DigitalAudioOut,s)&&!hasChoice(s,"DTS Surround"));
        assert(rpc.supported(Contract::LocalDimming)&&rpc.supported(Contract::Overscan)&&rpc.supported(Contract::VoiceGuide));
        assert(!rpc.supported(Contract::SurroundSound)&&!rpc.supported(Contract::DialogClarity)&&!rpc.supported(Contract::BassBoost)&&!rpc.supported(Contract::TruVolume));
        assert(!rpc.supported(Contract::HeadphoneVolume)&&!rpc.supported(Contract::HdmiEarc)&&!rpc.supported(Contract::Bluetooth));
        // WifiConnect stays supported on dual-interface hardware even while Ethernet is currently active.
        assert(rpc.supported(Contract::WifiConnect)&&rpc.supported(Contract::WiredDhcp)&&rpc.supported(Contract::WiredStatic));

        // Lazy dynamic filtering via Controller::tick() when eagerCapabilityDiscovery=false.
        RpcQualification q;
        q.serializedWorkerReads=true;
        Service service(rpc,q);
        service.ownership(true,1);
        Controller ui(service.callbacks([](void*,Contract){return true;},nullptr));
        ui.enter(settingsMonotonicMs());
        openCategory(ui,Category::Sound);
        // Before worker finishes probing, Sound has rows; ticking dynamically hides unsupported DTS/Headphone/Bluetooth rows.
        bool changed=false;
        for(int i=0;i<400;++i){
            service.ownership(true,1);
            if(ui.tick(settingsMonotonicMs()))changed=true;
            auto rows=ui.rows();
            if(!hasLabel(rows,"Bluetooth audio devices")&&!hasLabel(rows,"Headphone volume")&&
               !hasLabel(rows,"HDMI eARC")&&!hasLabel(rows,"Surround sound")&&
               !hasLabel(rows,"Dialogue clarity")&&!hasLabel(rows,"Bass boost")&&
               !hasLabel(rows,"TruVolume"))break;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        assert(changed);
        auto soundRows=ui.rows();
        assert(hasLabel(soundRows,"Volume")&&hasLabel(soundRows,"Sound mode")&&hasLabel(soundRows,"Digital audio output"));
        assert(!hasLabel(soundRows,"Bluetooth audio devices")&&!hasLabel(soundRows,"Headphone volume")&&!hasLabel(soundRows,"HDMI eARC"));
        assert(!hasLabel(soundRows,"Surround sound")&&!hasLabel(soundRows,"Dialogue clarity")&&!hasLabel(soundRows,"Bass boost")&&!hasLabel(soundRows,"TruVolume"));
        assert(ui.suspend());
    }
}
static void remainingSettingsAndTuningTests(){
    auto hasChoice=[](const Snapshot& s,int value,const std::string& label){
        for(const auto& c:s.choices)if(c.value==value&&c.label==label)return true;
        return false;
    };
    auto findRow=[](const std::vector<ViewRow>& rows,const std::string& label)->size_t{
        for(size_t i=0;i<rows.size();++i)if(rows[i].label==label)return i;
        return rows.size();
    };

    // 1. All new scalars, MEMC bitmask, Dolby Atmos cert gate, AudioOutput BT/range gate,
    //    Language/Timezone/ParentalAge builders, AgeRelated ATSC gate, ParentalLock ReadOnly.
    {
        FakeModel model;model.apply=true;model.applyWorkflow=true;
        model.object("kilby.sl2.i32.sound.speaker.arc.mode").min=0;model.object("kilby.sl2.i32.sound.speaker.arc.mode").max=4;model.object("kilby.sl2.i32.sound.speaker.arc.mode").value=1;
        model.object("kilby.sl2.vstr.bluetooth.support").vector={"BluetoothSupport","1"};
        model.object("kilby.sl2.i32.sound.dolby.atmos").min=0;model.object("kilby.sl2.i32.sound.dolby.atmos").max=1;model.object("kilby.sl2.i32.sound.dolby.atmos").value=1;
        model.object("kilby.sl2.str.sound.dolby.cert.version").text="Dolby MS12 Multistream Decoder with Atmos(no HE AAC)";
        model.object("kilby.sl2.i32.sound.wallmount").min=0;model.object("kilby.sl2.i32.sound.wallmount").max=1;model.object("kilby.sl2.i32.sound.wallmount").value=0;
        model.object("kilby.sl2.i32.sound.wallmount.supported").value=1;
        model.object("kilby.sl2.i32.video.enum.hdmi.signal.format").min=0;model.object("kilby.sl2.i32.video.enum.hdmi.signal.format").max=2;model.object("kilby.sl2.i32.video.enum.hdmi.signal.format").value=1;
        model.object("kilby.sl2.i32.video.hdmi.range").min=0;model.object("kilby.sl2.i32.video.hdmi.range").max=2;model.object("kilby.sl2.i32.video.hdmi.range").value=0;
        model.object("kilby.sl2.i32.video.hdmidynamic.range.supported").value=1;
        model.object("kilby.sl2.i32.video.enum.memc").min=0;model.object("kilby.sl2.i32.video.enum.memc").max=5;model.object("kilby.sl2.i32.video.enum.memc").value=4;
        model.object("kilby.sl2.i32.video.smooth.motion.supported").value=191; // 128 | bits 0..5
        model.object("kilby.sl2.i32.video.motion.clearness").min=0;model.object("kilby.sl2.i32.video.motion.clearness").max=1;model.object("kilby.sl2.i32.video.motion.clearness").value=0;
        model.object("kilby.sl2.i32.video.motion.clearness.supported").value=0; // hidden on 55A7KAU
        model.object("kilby.sl2.i32.language.osd").min=0;model.object("kilby.sl2.i32.language.osd").max=76;model.object("kilby.sl2.i32.language.osd").value=1;
        model.object("kilby.sl2.i32.language.subtitle.favoured").min=-6;model.object("kilby.sl2.i32.language.subtitle.favoured").max=76;model.object("kilby.sl2.i32.language.subtitle.favoured").value=1;
        model.object("kilby.sl2.i32.datetime.timezone.id").min=-43200;model.object("kilby.sl2.i32.datetime.timezone.id").max=50400;model.object("kilby.sl2.i32.datetime.timezone.id").value=36000;
        model.object("kilby.sl2.i32.datetime.daylight.saving.time").min=0;model.object("kilby.sl2.i32.datetime.daylight.saving.time").max=2;model.object("kilby.sl2.i32.datetime.daylight.saving.time").value=2;
        model.object("kilby.sl2.i32.timerfunctions.hotelmode.sleep.timer").min=0;model.object("kilby.sl2.i32.timerfunctions.hotelmode.sleep.timer").max=120;model.object("kilby.sl2.i32.timerfunctions.hotelmode.sleep.timer").value=0;
        model.object("kilby.sl2.i32.system.nosignal.autostandby").min=0;model.object("kilby.sl2.i32.system.nosignal.autostandby").max=1;model.object("kilby.sl2.i32.system.nosignal.autostandby").value=1;
        model.object("kilby.sl2.i32.system.pwr.standby.mode").min=0;model.object("kilby.sl2.i32.system.pwr.standby.mode").max=3;model.object("kilby.sl2.i32.system.pwr.standby.mode").value=1;
        model.object("kilby.sl2.i32.hisfactory.power.manager.mode").min=0;model.object("kilby.sl2.i32.hisfactory.power.manager.mode").max=2;model.object("kilby.sl2.i32.hisfactory.power.manager.mode").value=1;
        model.object("kilby.sl2.system.power.indicator").min=-1;model.object("kilby.sl2.system.power.indicator").max=3;model.object("kilby.sl2.system.power.indicator").value=1;
        model.object("kilby.sl2.i32.basic.settings.menu.delay.disappear").min=0;model.object("kilby.sl2.i32.basic.settings.menu.delay.disappear").max=600;model.object("kilby.sl2.i32.basic.settings.menu.delay.disappear").value=60;
        model.object("kilby.sl2.i32.system.screensaver.time").min=0;model.object("kilby.sl2.i32.system.screensaver.time").max=3;model.object("kilby.sl2.i32.system.screensaver.time").value=2;
        model.object("kilby.sl2.i32.system.audio.only").min=0;model.object("kilby.sl2.i32.system.audio.only").max=1;model.object("kilby.sl2.i32.system.audio.only").value=0;
        model.object("kilby.sl2.i32.parental.lock.switch.mode").value=0;
        model.object("kilby.sl2.i32.parental.lock.age").min=1;model.object("kilby.sl2.i32.parental.lock.age").max=20;model.object("kilby.sl2.i32.parental.lock.age").value=18;
        model.object("kilby.sl2.i32.parental.lock.unrated").min=0;model.object("kilby.sl2.i32.parental.lock.unrated").max=1;model.object("kilby.sl2.i32.parental.lock.unrated").value=0;
        model.object("kilby.sl2.i32.parental.lock.age-related").min=0;model.object("kilby.sl2.i32.parental.lock.age-related").max=2;model.object("kilby.sl2.i32.parental.lock.age-related").value=0;
        model.object("kilby.sl2.i32.system.current.dtv.standard").value=3; // DVB

        Transport rpc(model);
        Snapshot s;
        // AudioOutput: [0..4] excludes WiSA (5), includes Bluetooth Speaker (4) when BT supported.
        assert(rpc.read(Contract::AudioOutput,s)&&hasChoice(s,1,"TV Speaker")&&hasChoice(s,4,"Bluetooth Speaker")&&!hasChoice(s,5,"WiSA Speaker"));
        model.object("kilby.sl2.vstr.bluetooth.support").vector={"BluetoothSupport","0"};
        assert(rpc.read(Contract::AudioOutput,s)&&!hasChoice(s,4,"Bluetooth Speaker"));
        // DolbyAtmos cert string gate.
        assert(rpc.supported(Contract::DolbyAtmos)&&rpc.read(Contract::DolbyAtmos,s)&&s.choices.size()==2);
        model.object("kilby.sl2.str.sound.dolby.cert.version").text="Dolby Digital Plus";
        assert(!rpc.supported(Contract::DolbyAtmos)&&!rpc.read(Contract::DolbyAtmos,s));
        // UltraSmoothMotion bitmask filtering.
        assert(rpc.read(Contract::UltraSmoothMotion,s)&&s.choices.size()==6);
        model.object("kilby.sl2.i32.video.smooth.motion.supported").value=128|(1<<0)|(1<<4)|(1<<5);
        assert(rpc.read(Contract::UltraSmoothMotion,s)&&s.choices.size()==3&&hasChoice(s,0,"Off")&&hasChoice(s,4,"Standard")&&hasChoice(s,5,"Smooth"));
        model.object("kilby.sl2.i32.video.smooth.motion.supported").value=0;
        assert(!rpc.supported(Contract::UltraSmoothMotion)&&!rpc.read(Contract::UltraSmoothMotion,s));
        // ClearMotion hidden when supported=0, HdmiFormat clamped to [0..2].
        assert(!rpc.supported(Contract::ClearMotion));
        assert(rpc.read(Contract::HdmiFormat,s)&&s.choices.size()==3&&!hasChoice(s,3,"Enhanced (144Hz/240Hz)"));
        // Language tables clamped to [min..max].
        assert(rpc.read(Contract::OsdLanguage,s)&&hasChoice(s,1,"English")&&!hasChoice(s,77,"Korean")&&!hasChoice(s,-4,"Multiple languages"));
        assert(rpc.read(Contract::SubtitleLanguage,s)&&hasChoice(s,-4,"Multiple languages")&&hasChoice(s,1,"English"));
        // TimeZone dynamic UTC offsets.
        assert(rpc.read(Contract::TimeZone,s)&&hasChoice(s,36000,"UTC+10:00")&&hasChoice(s,34200,"UTC+9:30")&&hasChoice(s,-18000,"UTC-5:00")&&hasChoice(s,20700,"UTC+5:45"));
        // ParentalAge DVB vs ISDB, AgeRelated ATSC gate, ParentalLock ReadOnly.
        assert(rpc.read(Contract::ParentalAge,s)&&hasChoice(s,18,"18 years")&&hasChoice(s,20,"Lock all"));
        assert(rpc.supported(Contract::AgeRelated));
        model.object("kilby.sl2.i32.system.current.dtv.standard").value=1; // ATSC hides AgeRelated
        assert(!rpc.supported(Contract::AgeRelated));
        model.object("kilby.sl2.i32.system.current.dtv.standard").value=2; // ISDB
        model.object("kilby.sl2.i32.parental.lock.age").value=4;
        assert(rpc.read(Contract::ParentalAge,s)&&hasChoice(s,4,"Below 14"));
        assert(rpc.read(Contract::ParentalLock,s)&&s.display=="Off");

        // 2. ResetPicture & ResetSound workflows through Controller + NativeSettingsAdapter.
        RpcQualification q;
        q.serializedWorkerReads=true;
        q.pictureSoundScalarObservedWrites=true;
        q.systemCecAccessibilityScalarObservedWrites=true;
        q.resetWorkflows=true;
        Service service(rpc,q);
        Controller ui(service.callbacks([](void*,Contract){return true;},nullptr));
        ui.enter(settingsMonotonicMs());
        openCategory(ui,Category::Picture);
        awaitRead(service,Contract::ResetPicture);
        size_t rpRow=findRow(ui.rows(),"Reset picture settings");
        assert(rpRow<ui.rows().size());
        ui.activate(rpRow);assert(ui.screen()==Controller::Screen::Confirm&&ui.rows()[0].value=="Defaults");
        ui.activate(0);assert(ui.pending());
        for(int i=0;i<100&&ui.pending();++i){service.ownership(true,1);ui.tick(settingsMonotonicMs());std::this_thread::sleep_for(std::chrono::milliseconds(5));}
        assert(!ui.pending()&&ui.screen()==Controller::Screen::Message&&ui.rows()[0].label=="Device confirmed the operation.");
        assert(model.writes.back()=="kilby.sl2.action.video.reset.picture.settings"&&model.args.size()==1&&model.args[0].value=="1");

        ui.enter(settingsMonotonicMs());
        openCategory(ui,Category::Sound);
        awaitRead(service,Contract::ResetSound);
        size_t rsRow=findRow(ui.rows(),"Reset sound settings");
        assert(rsRow<ui.rows().size());
        ui.activate(rsRow);assert(ui.screen()==Controller::Screen::Confirm&&ui.rows()[0].value=="Defaults");
        ui.activate(0);assert(ui.pending());
        for(int i=0;i<100&&ui.pending();++i){service.ownership(true,1);ui.tick(settingsMonotonicMs());std::this_thread::sleep_for(std::chrono::milliseconds(5));}
        assert(!ui.pending()&&ui.screen()==Controller::Screen::Message);
        assert(model.writes.back()=="kilby.sl2.action.sound.setting.reset"&&model.args.empty());
        assert(ui.suspend());
    }

    // 3. ManualTune & AutoTune full staged lifecycle, SourceAdmission barrier,
    //    live progress reporting, and cancel cleanup.
    {
        FakeModel model;model.apply=true;model.applyWorkflow=true;
        model.object("kilby.sl2.i32.channel.search.tuner.support").value=1;
        model.object("kilby.sl2.i32.basic.settings.tvset.location").value=1; // AUS
        model.object("kilby.sl2.i32.channel.search.source").value=11; // DVB-T
        model.object("kilby.sl2.i32.channel.search.running").value=0;
        model.object("kilby.sl2.i32.channel.search.overall.progress").value=0;
        model.object("kilby.sl2.i32.channel.search.dialog.manual.open").value=0;
        model.object("kilby.sl2.i32.servicemode.tunerinfo.enable").value=0;
        model.object("kilby.sl2.vstr.get.dvbt.channel.number").vector={"6","7","8"};

        Transport rpc(model);
        assert(rpc.supported(Contract::ManualTune)&&rpc.supported(Contract::AutoTune));
        Snapshot ms,as;
        assert(rpc.read(Contract::ManualTune,ms)&&ms.tunerProfile==TunerProfile::AustralianDvbt&&ms.country=="AUS"&&ms.tunerSource==11&&ms.tuningChannels.size()==3);
        assert(rpc.read(Contract::AutoTune,as)&&as.tunerProfile==TunerProfile::AustralianDvbt&&as.country=="AUS"&&as.tunerSource==11);

        RpcQualification q;
        q.serializedWorkerReads=true;
        q.tuningWorkflows=true;
        q.tuningGraceMs=40;
        Service service(rpc,q);
        Controller ui(service.callbacks([](void*,Contract){return true;},nullptr));
        ui.enter(settingsMonotonicMs());
        openCategory(ui,Category::Channels);
        awaitRead(service,Contract::ManualTune);
        size_t mtRow=findRow(ui.rows(),"Manual tuning");
        assert(mtRow<ui.rows().size());
        ui.activate(mtRow);assert(ui.screen()==Controller::Screen::TuneForm);
        ui.adjust(1); // "6" -> "7"
        assert(ui.rows()[1].value=="7");
        ui.activate(2);assert(ui.screen()==Controller::Screen::Confirm);
        ui.activate(0);assert(ui.pending());
        // Wait until channel.search.start sets running=1, then inject progress=45 and verify UI message.
        for(int i=0;i<150&&model.object("kilby.sl2.i32.channel.search.running").value!=1;++i){
            service.ownership(true,1);ui.tick(settingsMonotonicMs());std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        assert(model.object("kilby.sl2.i32.channel.search.running").value==1);
        assert(model.object("kilby.sl2.str.current.dvbt.channel.number").text=="7");
        assert(model.object("kilby.sl2.i32.channel.search.dialog.manual.open").value==1);
        assert(model.object("kilby.sl2.i32.servicemode.tunerinfo.enable").value==1);
        {std::lock_guard<std::recursive_mutex> l(model.gate);model.object("kilby.sl2.i32.channel.search.overall.progress").value=45;}
        bool sawProgress=false;
        for(int i=0;i<80&&!sawProgress;++i){
            service.ownership(true,1);ui.tick(settingsMonotonicMs());
            if(ui.rows()[0].label=="Operation in progress: 45%")sawProgress=true;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        assert(sawProgress);
        // Simulate scan finishing naturally -> channel.search.finish + restore manual flags to 0.
        {std::lock_guard<std::recursive_mutex> l(model.gate);model.object("kilby.sl2.i32.channel.search.running").value=0;}
        for(int i=0;i<150&&ui.pending();++i){service.ownership(true,1);ui.tick(settingsMonotonicMs());std::this_thread::sleep_for(std::chrono::milliseconds(5));}
        assert(!ui.pending()&&ui.screen()==Controller::Screen::Message&&ui.rows()[0].label=="Device confirmed the operation.");
        assert(model.object("kilby.sl2.i32.channel.search.dialog.manual.open").value==0);
        assert(model.object("kilby.sl2.i32.servicemode.tunerinfo.enable").value==0);
        assert(std::find(model.writes.begin(),model.writes.end(),"kilby.sl2.action.source.channel.search")!=model.writes.end());
        assert(std::find(model.writes.begin(),model.writes.end(),"kilby.sl2.action.channel.search.network.set")!=model.writes.end());
        assert(std::find(model.writes.begin(),model.writes.end(),"kilby.sl2.action.channel.search.finish")!=model.writes.end());

        // AutoTune cancel path: channel.search.stop -> AwaitScanStopped -> channel.search.finish -> Cancelled!
        model.writes.clear();
        ui.enter(settingsMonotonicMs());
        openCategory(ui,Category::Channels);
        awaitRead(service,Contract::AutoTune);
        size_t atRow=findRow(ui.rows(),"Automatic tuning");
        assert(atRow<ui.rows().size());
        ui.activate(atRow);assert(ui.screen()==Controller::Screen::TuneForm);
        ui.activate(1);assert(ui.screen()==Controller::Screen::Confirm);
        ui.activate(0);assert(ui.pending());
        for(int i=0;i<150&&model.object("kilby.sl2.i32.channel.search.running").value!=1;++i){
            service.ownership(true,1);ui.tick(settingsMonotonicMs());std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        assert(model.object("kilby.sl2.i32.channel.search.running").value==1);
        assert(!ui.cancel()); // waits for stop+finish cleanup
        for(int i=0;i<150&&ui.pending();++i){service.ownership(true,1);ui.tick(settingsMonotonicMs());std::this_thread::sleep_for(std::chrono::milliseconds(5));}
        assert(!ui.pending()&&ui.screen()==Controller::Screen::Message&&ui.rows()[0].label=="Device confirmed cancellation and cleanup.");
        assert(model.object("kilby.sl2.i32.channel.search.running").value==0);
        assert(std::find(model.writes.begin(),model.writes.end(),"kilby.sl2.action.channel.search.stop")!=model.writes.end());
        assert(std::find(model.writes.begin(),model.writes.end(),"kilby.sl2.action.channel.search.finish")!=model.writes.end());

        // SourceAdmission error barrier: NO subsequent tuning step executes when SourceAdmission fails!
        model.writes.clear();
        model.actionError=7;
        Snapshot atSnap=awaitRead(service,Contract::AutoTune);
        Request failReq=request(Contract::AutoTune,99);failReq.generation=50;failReq.revision=atSnap.revision;failReq.tunerProfile=TunerProfile::AustralianDvbt;
        assert(service.submit(failReq,true));
        Completion failComp=awaitCompletion(service,failReq);
        assert(failComp.result==Result::Failed&&failComp.settled);
        assert(model.writes.size()==1&&model.writes[0]=="kilby.sl2.action.source.channel.search");
        assert(ui.suspend());
    }
}
static void waitFreshTests(){
    FakeModel model;model.apply=true;
    model.object("kilby.sl2.i32.sound.main.volume").value=15;
    model.object("kilby.sl2.i32.sound.main.mute").value=0;
    model.object("kilby.sl2.i32.sound.main.mute").max=1;
    Transport rpc(model);
    RpcQualification q;q.serializedWorkerReads=true;q.legacyScalarObservedWrites=true;
    Service service(rpc,q);
    // Wait until worker is ready (ownership without eager sweep leaves cache cold).
    service.ownership(true,1);
    for(int i=0;i<100;++i){
        service.ownership(true,1);
        if(service.waitFresh(Contract::Volume,50))break;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    // Mute is still cold; a raw read would miss, waitFresh warms it for first-press stepContract.
    Snapshot s;
    assert(!service.read(Contract::Mute,s));
    service.ownership(true,1);
    assert(service.waitFresh(Contract::Mute,300));
    Controller ui(service.callbacks([](void*,Contract){return true;},nullptr));
    ui.tick(settingsMonotonicMs());
    assert(ui.stepContract(Contract::Mute,1));
    assert(ui.pending());
    for(int i=0;i<100&&ui.pending();++i){
        service.ownership(true,1);
        ui.tick(settingsMonotonicMs());
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    assert(!ui.pending()&&model.object("kilby.sl2.i32.sound.main.mute").value==1);
    assert(ui.takeNotice()=="Mute On");
    // Revoked ownership returns false immediately without blocking.
    assert(ui.suspend());
    assert(service.ownership(false,2));
    assert(!service.waitFresh(Contract::Volume,300));
}
static void stepInPlaceAndBluetoothWarmTests(){
    FakeModel model;model.apply=true;
    model.object("kilby.sl2.i32.video.brightness").value=50;
    model.object("kilby.sl2.vstr.bluetooth.support").vector={"BluetoothSupport","1"};
    model.object("kilby.sl2.i32.bluetooth.enum.status").value=1;
    model.object("kilby.sl2.vstr.bluetooth.device.list").vector={"BT Speaker","00:11:22:33:44:55","5","0"};
    model.object("kilby.sl2.vstr.bluetooth.pairing.passkey").vector={};
    Transport rpc(model);
    model.object("kilby.sl2.vstr.bluetooth.device.list").vector={R"([{"deviceName":"Gamepad","deviceAddr":"00:11:22:33:44:77","deviceType":7,"deviceStatus":"2"}])"};
    Snapshot jsonDevices;assert(rpc.read(Contract::Bluetooth,jsonDevices)&&jsonDevices.bluetoothDevices.size()==1);
    assert(jsonDevices.bluetoothDevices[0].profile==7&&jsonDevices.bluetoothDevices[0].state==2);
    model.object("kilby.sl2.vstr.bluetooth.device.list").vector={"BT Speaker","00:11:22:33:44:55","5","0"};
    RpcQualification q;
    q.serializedWorkerReads=true;
    q.legacyScalarObservedWrites=true;
    q.bluetoothWorkflows=true;
    q.bluetoothDiscoveryMs=50;
    Service service(rpc,q);
    // 1. Stepping a scalar from Screen::Items stays on Screen::Items while pending (no Pending flicker).
    awaitRead(service,Contract::Brightness);
    Controller ui(service.callbacks([](void*,Contract){return true;},nullptr));
    ui.enter(settingsMonotonicMs());
    openCategory(ui,Category::Picture);
    auto rows=ui.rows();size_t brRow=rows.size();
    for(size_t i=0;i<rows.size();++i)if(rows[i].label=="Brightness"){brRow=i;break;}
    assert(brRow<rows.size());
    assert(ui.step(brRow,1));
    assert(ui.pending()&&ui.screen()==Controller::Screen::Items);
    for(int i=0;i<100&&ui.pending();++i){
        service.ownership(true,1);ui.tick(settingsMonotonicMs());
        assert(ui.screen()==Controller::Screen::Items);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    assert(!ui.pending()&&ui.screen()==Controller::Screen::Items&&model.object("kilby.sl2.i32.video.brightness").value==51);
    assert(ui.takeNotice()=="Brightness 51");
    // 2. Opening Bluetooth warms BluetoothEnable/Disable via mirror and tick() keeps ManagedList warm >1.2s without manual awaits.
    awaitRead(service,Contract::Bluetooth);
    ui.enter(settingsMonotonicMs());
    openCategory(ui,Category::Sound);
    rows=ui.rows();size_t btRow=rows.size();
    for(size_t i=0;i<rows.size();++i)if(rows[i].label=="Bluetooth audio devices"){btRow=i;break;}
    assert(btRow<rows.size());
    ui.activate(btRow);assert(ui.screen()==Controller::Screen::ManagedList);
    for(int i=0;i<50;++i){
        service.ownership(true,1);ui.tick(settingsMonotonicMs());
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }
    // Enable Bluetooth (internal sub-contract) reaches Confirm without any manual awaitRead(BluetoothEnable).
    ui.activate(1);assert(ui.screen()==Controller::Screen::Confirm);
    ui.back();assert(ui.screen()==Controller::Screen::ManagedList);
    // Discover devices reaches Confirm and completes cleanly after >1.2s on ManagedList.
    ui.activate(0);assert(ui.screen()==Controller::Screen::Confirm);
    ui.activate(0);assert(ui.pending());
    for(int i=0;i<200&&ui.pending();++i){
        service.ownership(true,1);ui.tick(settingsMonotonicMs());
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    assert(!ui.pending()&&ui.screen()==Controller::Screen::ManagedList);
    assert(ui.suspend());
}
static void lane4ExtendedFeaturesTests(){
    // 1. Table iterator ChannelEdit + ChannelAttributeSet (DVB & ATSC), empty table, and invalidated fail-closed.
    {
        FakeModel model;model.apply=true;model.applyWorkflow=true;
        model.object("kilby.sl2.i32.system.current.dtv.standard").value=3; // DVB
        model.tableRows={{"7","7HD","1","0","100","1","uid-7"},{"9","9HD","1","16","101","2","uid-9"}};
        Transport rpc(model);
        Snapshot cs;
        assert(rpc.supported(Contract::ChannelEdit)&&rpc.read(Contract::ChannelEdit,cs));
        assert(cs.channels.size()==2&&cs.channels[0].uid=="uid-7"&&!cs.channels[0].locked&&cs.channels[1].locked);
        assert(model.tableCreated==model.tableDestroyed&&model.tableCreated>=1);

        // Empty table returns cleanly with 0 channels.
        model.tableRows.clear();
        assert(rpc.read(Contract::ChannelEdit,cs)&&cs.channels.empty());
        assert(model.tableCreated==model.tableDestroyed);

        // Invalidated iterator fails closed without leaking iterator.
        model.tableInvalid=true;
        assert(!rpc.read(Contract::ChannelEdit,cs));
        assert(model.tableCreated==model.tableDestroyed);
        model.tableInvalid=false;

        // End-to-end ChannelAttributeSet through Adapter + Controller (ATSC supports Lock, Skip, Favourite).
        model.object("kilby.sl2.i32.system.current.dtv.standard").value=1; // ATSC
        model.tableRows={{"2","CBS","1","0","200","1","atsc-2"}};
        RpcQualification q;q.serializedWorkerReads=true;q.channelEditWorkflows=true;
        Service service(rpc,q);
        Controller ui(service.callbacks([](void*,Contract){return true;},nullptr));
        awaitRead(service,Contract::ChannelEdit);
        ui.enter(settingsMonotonicMs());
        openCategory(ui,Category::Channels);
        auto rows=ui.rows();size_t chRow=rows.size();
        for(size_t i=0;i<rows.size();++i)if(rows[i].label=="Channel list / favourites"){chRow=i;break;}
        assert(chRow<rows.size());
        ui.activate(chRow);assert(ui.screen()==Controller::Screen::ManagedList&&ui.rows().size()==1);
        ui.activate(0);assert(ui.screen()==Controller::Screen::ManagedActions&&ui.rows().size()==3);
        ui.activate(2); // Add favourite -> Confirm
        assert(ui.screen()==Controller::Screen::Confirm);
        ui.activate(0);assert(ui.pending());
        for(int i=0;i<150&&ui.pending();++i){service.ownership(true,1);ui.tick(settingsMonotonicMs());std::this_thread::sleep_for(std::chrono::milliseconds(5));}
        assert(!ui.pending()&&ui.screen()==Controller::Screen::ManagedList&&ui.rows()[0].value=="Favourite");
        assert(model.writes.back()=="kilby.sl2.action.servicelist.set.service.attribute");
        assert(model.args.size()==3&&model.args[0].value=="atsc-2"&&model.args[1].value=="0"&&model.args[2].value=="1");
        assert(ui.suspend());
    }

    // 2. InputRename end-to-end through Adapter + Controller (readback verified + 18-char cap).
    {
        FakeModel model;model.apply=true;model.applyWorkflow=true;
        model.object("kilby.sl2.vstr.source.input.name").vector={"HDMI1","1","Console","5","HDMI2","0","","5"};
        Transport rpc(model);
        RpcQualification q;q.serializedWorkerReads=true;q.inputRenameWorkflows=true;
        Service service(rpc,q);
        Controller ui(service.callbacks([](void*,Contract){return true;},nullptr));
        awaitRead(service,Contract::InputRename);
        ui.enter(settingsMonotonicMs());
        openCategory(ui,Category::Inputs);
        auto rows=ui.rows();size_t renRow=rows.size();
        for(size_t i=0;i<rows.size();++i)if(rows[i].label=="Rename inputs"){renRow=i;break;}
        assert(renRow<rows.size());
        ui.activate(renRow);assert(ui.screen()==Controller::Screen::ManagedList&&ui.rows().size()==2);
        assert(ui.rows()[0].label=="HDMI1"&&ui.rows()[0].value=="Console"&&ui.rows()[1].value=="(default)");
        ui.activate(1); // Edit HDMI2
        assert(ui.screen()==Controller::Screen::Editor);
        for(char c:std::string("AppleTV")){auto pos=ui.keyboard().find(c);assert(pos!=std::string::npos);ui.activate(pos);}
        ui.activate(ui.keyboardSize()-1); // DONE -> Confirm
        assert(ui.screen()==Controller::Screen::Confirm&&ui.rows()[0].value=="AppleTV");
        ui.activate(0);assert(ui.pending());
        for(int i=0;i<150&&ui.pending();++i){service.ownership(true,1);ui.tick(settingsMonotonicMs());std::this_thread::sleep_for(std::chrono::milliseconds(5));}
        assert(!ui.pending()&&ui.screen()==Controller::Screen::ManagedList&&ui.rows()[1].value=="AppleTV");
        assert(model.writes.back()=="kilby.sl2.action.source.input.rename"&&model.args.size()==2&&model.args[0].value=="HDMI2"&&model.args[1].value=="AppleTV");
        assert(ui.suspend());
    }

    // 3. Pro/niche sub-menus: 5-band vs 7-band EQ, 20pt vs 10pt WB, Color Tuner, and resets.
    {
        FakeModel model;model.apply=true;model.applyWorkflow=true;
        model.object("kilby.sl2.i32.sound.equalizer.band.sum").value=7;
        model.object("kilby.sl2.i32.sound.equalizer.freq.100hz").min=-10;model.object("kilby.sl2.i32.sound.equalizer.freq.100hz").max=10;model.object("kilby.sl2.i32.sound.equalizer.freq.100hz").value=2;
        model.object("kilby.sl2.i32.video.20point.wb.enable").min=0;model.object("kilby.sl2.i32.video.20point.wb.enable").max=1;model.object("kilby.sl2.i32.video.20point.wb.enable").value=1;
        model.object("kilby.sl2.i32.video.20point.wb.level").min=0;model.object("kilby.sl2.i32.video.20point.wb.level").max=19;model.object("kilby.sl2.i32.video.20point.wb.level").value=5;
        model.object("kilby.sl2.i32.video.tuner.color").min=0;model.object("kilby.sl2.i32.video.tuner.color").max=6;model.object("kilby.sl2.i32.video.tuner.color").value=0;
        Transport rpc(model);
        Snapshot s;
        // 7-band active -> 5-band hidden.
        assert(rpc.supported(Contract::Eq7Band100Hz)&&!rpc.supported(Contract::Eq5Band120Hz));
        assert(rpc.read(Contract::Eq7Band100Hz,s)&&s.value==2);
        // Switch band.sum=5 -> 5-band active, 7-band hidden.
        model.object("kilby.sl2.i32.sound.equalizer.band.sum").value=5;
        assert(rpc.supported(Contract::Eq5Band120Hz)&&!rpc.supported(Contract::Eq7Band100Hz));
        // 20-point WB present -> 10-point WB hidden.
        assert(rpc.supported(Contract::Wb20ptEnable)&&rpc.supported(Contract::ResetWhiteBalance20pt));
        assert(!rpc.supported(Contract::Wb10ptEnable)&&!rpc.supported(Contract::ResetWhiteBalance10pt));
        assert(rpc.read(Contract::Wb20ptLevel,s)&&s.choices.size()==20&&s.choices[0].label=="5%"&&s.choices[19].label=="100%");
        assert(rpc.read(Contract::ColorTunerColor,s)&&s.choices.size()==7&&s.choices[6].label=="Flesh Tone");
        // Hide 20-point WB key -> 10-point WB exposed.
        model.missingKeys.insert("kilby.sl2.i32.video.20point.wb.enable");
        assert(!rpc.supported(Contract::Wb20ptEnable)&&rpc.supported(Contract::Wb10ptEnable)&&rpc.supported(Contract::ResetWhiteBalance10pt));
        // ResetEqualizer & ResetColorTuner execute cleanly.
        RpcQualification q;q.serializedWorkerReads=true;q.resetWorkflows=true;
        Service service(rpc,q);
        Snapshot eqR=awaitRead(service,Contract::ResetEqualizer);
        Request rEq=request(Contract::ResetEqualizer,1);rEq.generation=7;rEq.revision=eqR.revision;
        assert(service.submit(rEq,true));
        Completion cEq=awaitCompletion(service,rEq);
        assert(cEq.result==Result::Succeeded&&model.writes.back()=="kilby.sl2.action.sound.reset.equalizer");
        Snapshot ctR=awaitRead(service,Contract::ResetColorTuner);
        Request rCt=request(Contract::ResetColorTuner,2);rCt.generation=7;rCt.revision=ctR.revision;
        assert(service.submit(rCt,true));
        Completion cCt=awaitCompletion(service,rCt);
        assert(cCt.result==Result::Succeeded&&model.writes.back()=="kilby.sl2.action.video.reset.colour.tuner");
        // Parental PIN remains strictly refused even with all other qualifications enabled.
        q.inputRenameWorkflows=q.channelEditWorkflows=q.tuningWorkflows=q.bluetoothWorkflows=q.networkWorkflows=true;
        Service serviceAll(rpc,q);
        Request pinReq=request(Contract::PinConfirm,1);pinReq.generation=9;pinReq.secret="1234";pinReq.secretSize=4;
        assert(!serviceAll.submit(pinReq,true));
        Request chgPin=request(Contract::ChangePin,2);chgPin.generation=9;chgPin.secret="5678";chgPin.secretSize=4;
        assert(!serviceAll.submit(chgPin,true));
    }

    // 4. Non-Australian tuning profiles: DVB-T, DVB-C, DVB-S, ATSC Antenna/Cable, ISDB-T.
    {
        FakeModel model;
        model.object("kilby.sl2.i32.channel.search.tuner.support").value=1;
        model.object("kilby.sl2.i32.basic.settings.tvset.location").value=99; // non-AUS
        model.object("kilby.sl2.vstr.get.dvbt.channel.number").vector={"21","22"};
        model.object("kilby.sl2.vint32.get.sbtvd.channel.number").ivector={14,15,16};
        Transport rpc(model);
        Snapshot ms,as;
        // Generic DVB-T (source 11, non-AUS)
        model.object("kilby.sl2.i32.channel.search.source").value=11;
        assert(rpc.supported(Contract::ManualTune)&&rpc.read(Contract::ManualTune,ms)&&ms.tunerProfile==TunerProfile::DvbTerrestrial&&ms.tuningChannels.size()==2);
        // DVB-C (source 12) & DVB-S (source 13): AutoTune only, ManualTune unsupported.
        model.object("kilby.sl2.i32.channel.search.source").value=12;
        assert(!rpc.supported(Contract::ManualTune)&&rpc.supported(Contract::AutoTune)&&rpc.read(Contract::AutoTune,as)&&as.tunerProfile==TunerProfile::DvbCable);
        model.object("kilby.sl2.i32.channel.search.source").value=13;
        assert(!rpc.supported(Contract::ManualTune)&&rpc.supported(Contract::AutoTune)&&rpc.read(Contract::AutoTune,as)&&as.tunerProfile==TunerProfile::DvbSatellite);
        // ATSC Antenna (source 15) -> channels 2..69 (68 channels)
        model.object("kilby.sl2.i32.channel.search.source").value=15;
        assert(rpc.supported(Contract::ManualTune)&&rpc.read(Contract::ManualTune,ms)&&ms.tunerProfile==TunerProfile::AtscAntenna&&ms.tuningChannels.size()==68&&ms.tuningChannels.front().id=="2"&&ms.tuningChannels.back().id=="69");
        // ATSC Cable (source 16) -> channels 1..135 (135 channels)
        model.object("kilby.sl2.i32.channel.search.source").value=16;
        assert(rpc.supported(Contract::ManualTune)&&rpc.read(Contract::ManualTune,ms)&&ms.tunerProfile==TunerProfile::AtscCable&&ms.tuningChannels.size()==135&&ms.tuningChannels.front().id=="1"&&ms.tuningChannels.back().id=="135");
        // ISDB-T (source 19) -> vint32 channel list
        model.object("kilby.sl2.i32.channel.search.source").value=19;
        assert(rpc.supported(Contract::ManualTune)&&rpc.read(Contract::ManualTune,ms)&&ms.tunerProfile==TunerProfile::IsdbTerrestrial&&ms.tuningChannels.size()==3&&ms.tuningChannels[0].id=="14");
        // Verify ATSC ManualTune recipe uses frequency + start(["1"]).
        Request rAtsc=request(Contract::ManualTune,1);rAtsc.tunerProfile=TunerProfile::AtscAntenna;rAtsc.target="25";
        ms.tunerProfile=TunerProfile::AtscAntenna;ms.tunerSource=15;ms.tuningChannels={{"25","Ch 25"}};
        std::vector<Step> plan;
        assert(recipe(rAtsc,plan,&ms)&&plan.size()==5);
        assert(std::string(plan[3].key)=="kilby.sl2.i32.search.frequency"&&plan[3].integer==25);
        assert(std::string(plan[4].key)=="kilby.sl2.action.channel.search.start"&&plan[4].arguments==std::vector<std::string>({"1"}));
    }
}
int main(){
    (void)&native_model_check; // Header-only vendor probe is linked, never executed by this host fixture.
    transportTests();adapterTests();
    for(auto loss:{BoundaryLoss::Revoked,BoundaryLoss::StaleEpoch,BoundaryLoss::Cancelled,BoundaryLoss::ExpiredCapability,BoundaryLoss::ExpiredLease})finalAdmissionRejected(loss);
    admittedRevocation();uncertainSetter();rollbackAdmissionRevoked();
    reviewedScalarSurvivesSlowReview();
    pictureSoundChoicesAndActions();
    systemCecAccessibilityAndReadOnly();
    workflowAdapterTests();
    capabilityDiscoveryTests();
    remainingSettingsAndTuningTests();
    waitFreshTests();
    stepInPlaceAndBluetoothWarmTests();
    lane4ExtendedFeaturesTests();
    std::cout<<"adapter RPC: final-boundary admission, nonblocking revocation, expiry/cancel, rollback scope, uncertain setter, scalars, native workflows, capability discovery, resets, tuning profiles, table channels, input rename, EQ/WB/CMS, waitFresh and pass2 regressions passed\n";
}
